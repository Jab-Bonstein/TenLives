/* Cheetah "Rosetta" tier 1: PowerPC -> i386 machine code, on the device itself (no compiler there).
 *
 * A region is the code reachable from one entry point through b/bc (calls are not followed: they go through
 * rt_call like everywhere else). Each PowerPC instruction becomes i386 code operating on the same cpu_t as
 * translated and interpreted code; the common integer instructions are emitted inline, everything else calls
 * rt_interp_op (the interpreter's instruction routine, differential-tested against the recompiler). Branches
 * inside the region are native jumps, calls/returns/tail calls follow translate.py's conventions exactly
 * (C.ret + return check), so all three tiers call each other freely.
 *
 * The emitted code is position independent with respect to the guest: every guest address it contains is
 * recorded as a relocation relative to the entry point, and every runtime helper as a helper relocation, so
 * a region saved in the cache is reused wherever the same code is loaded (CFM fragments move between launches).
 *
 * This file is pure: it reads PowerPC words through xe->rd() and writes bytes into a buffer. It is compiled
 * into the runtime (rt_xlat.c) and into the host test harness (tools/xlat_test).
 */

#define XE_MAX_INSNS 6000
#define XE_MAX_SPAN 0x40000u

enum { XH_OP, XH_CALL, XH_TAIL, XH_BCTR, XH_SC, XH_CR0, XH_COUNT };	/* runtime helpers the code calls */
enum { XR_HELPER = 1, XR_GPC = 2, XR_REGION = 3 };			/* relocation kinds */

struct xe_reloc { uint32_t off; uint16_t kind, arg; int32_t val; };	/* patch imm32 at off */

struct xe {
    /* inputs */
    uint32_t entry;
    uint32_t (*rd)(void *ctx, uint32_t addr, int *ok);	/* read a guest word; *ok = 0 if unreadable */
    void *ctx;
    unsigned off_r, off_cr, off_lr, off_ctr, off_xer, off_ret;	/* cpu_t field offsets */
    uint32_t cpu_mask;					/* esp & cpu_mask = &C */
    /* outputs */
    uint8_t *code; uint32_t cap, len;
    struct xe_reloc *rel; uint32_t nrel, relcap;
    uint32_t *pcs; uint32_t *native; uint32_t n;		/* sorted guest pcs in the region, native offset of each */
    uint32_t *calls; uint32_t ncalls, callcap;		/* direct call targets seen (for the background queue) */
    int overflow;
    uint32_t maxn;					/* most instructions in a region (0: XE_MAX_INSNS); pcs / native sized for it */
    /* optional (tenlives-translate, which sees whole files): the i-th case of the switch ending in the bctr at pc (0: no
     * more), and "is another function's start" -- a jump there leaves the region instead of copying that function */
    uint32_t (*cases)(void *ctx, uint32_t pc, uint32_t i);
    int (*other_fn)(void *ctx, uint32_t pc);
    /* scratch */
    struct xe_fix { uint32_t at; uint32_t target; } *fix; uint32_t nfix, fixcap;
    uint32_t epilogue;
};

/* ------------------------------------------------------------------ discovery */
static int xe_has(const struct xe *x, uint32_t pc) {
    uint32_t lo = 0, hi = x->n;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (x->pcs[m] == pc) return 1; if (x->pcs[m] < pc) lo = m + 1; else hi = m; }
    return 0;
}
static int xe_index(const struct xe *x, uint32_t pc) {
    uint32_t lo = 0, hi = x->n;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (x->pcs[m] == pc) return (int)m; if (x->pcs[m] < pc) lo = m + 1; else hi = m; }
    return -1;
}
static void xe_sort(uint32_t *v, uint32_t n) {	/* shell sort (the tiny libc has no qsort) */
    static const uint32_t gaps[] = { 4001, 1750, 701, 301, 132, 57, 23, 10, 4, 1 };
    for (int g = 0; g < 10; g++) {
        uint32_t gap = gaps[g];
        for (uint32_t i = gap; i < n; i++) {
            uint32_t t = v[i], j = i;
            for (; j >= gap && v[j - gap] > t; j -= gap) v[j] = v[j - gap];
            v[j] = t;
        }
    }
}

/* Collect reachable instructions: follow fallthrough and b/bc targets within [entry - span, entry + span]. */
static int xe_discover(struct xe *x, uint32_t *work, uint32_t workcap) {
    uint32_t nw = 0, n = 0;
    work[nw++] = x->entry;
    /* visited set: open addressing over 2*cap slots kept in x->native temporarily */
    uint32_t maxn = x->maxn ? x->maxn : XE_MAX_INSNS, hcap = 2 * maxn + 1;
    uint32_t *seen = x->native;
    for (uint32_t i = 0; i < hcap; i++) seen[i] = 1;	/* 1 = empty (never a pc: unaligned) */
    while (nw) {
        uint32_t pc = work[--nw];
        for (;;) {
            if (pc - (x->entry - XE_MAX_SPAN) > 2 * XE_MAX_SPAN) break;
            uint32_t h = (pc >> 2) % hcap;
            while (seen[h] != 1 && seen[h] != pc) h = (h + 1) % hcap;
            if (seen[h] == pc) break;
            if (n >= maxn) { x->overflow = 1; break; }
            int ok; uint32_t w = x->rd(x->ctx, pc, &ok);
            if (!ok) break;
            seen[h] = pc; x->pcs[n++] = pc;
            uint32_t op = w >> 26, nxt = pc + 4;
            if (op == 18) {					/* b, bl */
                uint32_t t = ((w & 2) ? 0u : pc) + (uint32_t)((int32_t)(w << 6) >> 6 & ~3);
                if (w & 1) { if (x->ncalls < x->callcap) x->calls[x->ncalls++] = t; pc = nxt; continue; }
                if (x->other_fn && t != x->entry && x->other_fn(x->ctx, t)) break;
                pc = t; continue;
            }
            if (op == 16) {					/* bc */
                uint32_t t = ((w & 2) ? 0u : pc) + (uint32_t)(int32_t)(int16_t)(w & 0xFFFC);
                if (w & 1) { if (x->ncalls < x->callcap && t != nxt) x->calls[x->ncalls++] = t; pc = nxt; continue; }
                if (nw < workcap) work[nw++] = t;
                if (((w >> 21) & 0x14) == 0x14) break;		/* branch always */
                pc = nxt; continue;
            }
            if (op == 19) {
                uint32_t xo = (w >> 1) & 0x3FF, bo = (w >> 21) & 31;
                if ((xo == 16 || xo == 528) && !(w & 1) && (bo & 0x14) == 0x14) {	/* blr / bctr always */
                    uint32_t t;
                    if (xo == 528 && x->cases) for (uint32_t i = 0; nw < workcap && (t = x->cases(x->ctx, pc, i)); i++) work[nw++] = t;
                    break;
                }
            }
            if (op == 17) { if (nw < workcap) work[nw++] = pc + 8; }	/* sc: error return skips one */
            if ((op == 3 || (op == 31 && ((w >> 1) & 0x3FF) == 4)) && ((w >> 21) & 31) == 31) break;	/* trap */
            pc = nxt;
        }
    }
    xe_sort(x->pcs, n);
    x->n = n;
    return n ? 0 : -1;
}

/* ------------------------------------------------------------------ byte emission */
static void xb(struct xe *x, uint8_t b) { if (x->len < x->cap) x->code[x->len] = b; else x->overflow = 1; x->len++; }
static void x32(struct xe *x, uint32_t v) { xb(x, v); xb(x, v >> 8); xb(x, v >> 16); xb(x, v >> 24); }
static void xrel(struct xe *x, uint16_t kind, uint16_t arg, int32_t val) {	/* relocation at current position */
    if (x->nrel < x->relcap) { struct xe_reloc *r = &x->rel[x->nrel++]; r->off = x->len; r->kind = kind; r->arg = arg; r->val = val; }
    else x->overflow = 1;
}
static void x32gpc(struct xe *x, uint32_t gpc) { xrel(x, XR_GPC, 0, (int32_t)(gpc - x->entry)); x32(x, gpc); }

enum { EAX = 0, ECX = 1, EDX = 2, EBX = 3, ESP = 4, EBP = 5, ESI = 6, EDI = 7 };

/* modrm with [esi + disp] (the cpu_t) */
static void xm_esi(struct xe *x, uint8_t opc_ext_reg, uint32_t disp) {
    if (disp < 128) { xb(x, 0x40 | (opc_ext_reg << 3) | ESI); xb(x, (uint8_t)disp); }
    else { xb(x, 0x80 | (opc_ext_reg << 3) | ESI); x32(x, disp); }
}
static uint32_t RO(struct xe *x, int n) { return x->off_r + 4u * (uint32_t)n; }
static void ld(struct xe *x, int reg, uint32_t disp) { xb(x, 0x8B); xm_esi(x, (uint8_t)reg, disp); }	/* mov reg, [esi+d] */
static void st(struct xe *x, int reg, uint32_t disp) { xb(x, 0x89); xm_esi(x, (uint8_t)reg, disp); }	/* mov [esi+d], reg */
static void ldr(struct xe *x, int reg, int n) { ld(x, reg, RO(x, n)); }
static void str_(struct xe *x, int reg, int n) { st(x, reg, RO(x, n)); }
static void ldr0(struct xe *x, int reg, int n) {	/* (rA|0) */
    if (n) ldr(x, reg, n);
    else { xb(x, 0x31); xb(x, 0xC0 | (reg << 3) | reg); }	/* xor reg, reg */
}
static void movimm(struct xe *x, int reg, uint32_t v) { xb(x, 0xB8 + reg); x32(x, v); }
static void movimm_gpc(struct xe *x, int reg, uint32_t gpc) { xb(x, 0xB8 + reg); x32gpc(x, gpc); }
static void stimm_gpc(struct xe *x, uint32_t disp, uint32_t gpc) { xb(x, 0xC7); xm_esi(x, 0, disp); x32gpc(x, gpc); }
/* alu eax, imm32: 0=add 1=or 4=and 5=sub 6=xor 7=cmp */
static void alu_imm(struct xe *x, int aluop, int reg, uint32_t v) {
    if (reg == EAX) { xb(x, (uint8_t)(0x05 + 8 * aluop)); x32(x, v); }
    else { xb(x, 0x81); xb(x, 0xC0 | (aluop << 3) | reg); x32(x, v); }
}
/* alu reg, [esi+d]: opcodes 03 add, 0B or, 23 and, 2B sub, 33 xor, 3B cmp */
static void alu_mem(struct xe *x, uint8_t opc, int reg, uint32_t disp) { xb(x, opc); xm_esi(x, (uint8_t)reg, disp); }
static void alu_rr(struct xe *x, uint8_t opc, int dst, int src) { xb(x, opc); xb(x, 0xC0 | (dst << 3) | src); }	/* opc reg(dst), r/m(src) */

/* call helper h with up to 3 imm32 args already stored at [esp], [esp+4], [esp+8] */
static void st_arg_imm(struct xe *x, int slot, uint32_t v, int gpc) {
    xb(x, 0xC7); xb(x, slot ? 0x44 : 0x04); xb(x, 0x24); if (slot) xb(x, (uint8_t)(4 * slot));
    if (gpc) x32gpc(x, v); else x32(x, v);
}
static void st_arg_reg(struct xe *x, int slot, int reg) {
    xb(x, 0x89); xb(x, slot ? (0x44 | (reg << 3)) : (0x04 | (reg << 3))); xb(x, 0x24); if (slot) xb(x, (uint8_t)(4 * slot));
}
static void call_helper(struct xe *x, int h) { xb(x, 0xB8); xrel(x, XR_HELPER, (uint16_t)h, 0); x32(x, 0); xb(x, 0xFF); xb(x, 0xD0); }

/* jumps with fixups to guest pcs inside the region (target = guest pc) or to the epilogue (target = 1) */
static void jfix(struct xe *x, uint32_t target) {
    if (x->nfix < x->fixcap) { x->fix[x->nfix].at = x->len; x->fix[x->nfix].target = target; x->nfix++; } else x->overflow = 1;
    x32(x, 0);
}
static void jmp_to(struct xe *x, uint32_t target) { xb(x, 0xE9); jfix(x, target); }
static void jcc_to(struct xe *x, uint8_t cc, uint32_t target) { xb(x, 0x0F); xb(x, 0x80 | cc); jfix(x, target); }
enum { CC_O = 0, CC_B = 2, CC_AE = 3, CC_E = 4, CC_NE = 5, CC_A = 7, CC_L = 0xC, CC_GE = 0xD, CC_G = 0xF };

/* local forward jump (rel8) patched later */
static uint32_t jcc8(struct xe *x, uint8_t cc) { xb(x, 0x70 | cc); xb(x, 0); return x->len; }
static uint32_t jmp8(struct xe *x) { xb(x, 0xEB); xb(x, 0); return x->len; }
static void here8(struct xe *x, uint32_t after) { int32_t d = (int32_t)(x->len - after); if (after <= x->cap && d < 128) x->code[after - 1] = (uint8_t)d; else x->overflow = 1; }

/* CR field n := (eax ? cmp) ... after a cmp instruction the flags are set; signed or unsigned */
static void set_crf_from_flags(struct xe *x, int n, int is_signed) {
    /* edx = LT(8) / GT(4) / EQ(2) */
    movimm(x, EDX, 8);
    uint32_t a = jcc8(x, is_signed ? CC_L : CC_B);
    movimm(x, EDX, 4);
    uint32_t b = jcc8(x, is_signed ? CC_G : CC_A);
    movimm(x, EDX, 2);
    here8(x, a); here8(x, b);
    ld(x, ECX, x->off_xer); xb(x, 0xC1); xb(x, 0xE9); xb(x, 31);	/* ecx = SO */
    alu_rr(x, 0x0B, EDX, ECX);						/* or edx, ecx */
    int sh = 28 - 4 * n;
    if (sh) { xb(x, 0xC1); xb(x, 0xE2); xb(x, (uint8_t)sh); }		/* shl edx, sh */
    ld(x, ECX, x->off_cr);
    alu_imm(x, 4, ECX, ~(0xFu << sh));
    alu_rr(x, 0x0B, ECX, EDX);
    st(x, ECX, x->off_cr);
}
static void cr0_eax(struct xe *x) { xb(x, 0x85); xb(x, 0xC0); set_crf_from_flags(x, 0, 1); }	/* test eax,eax */

/* load/store with byte swap; address in eax, value in/out ecx */
static void ld32_at_eax(struct xe *x, int dst) { xb(x, 0x8B); xb(x, (uint8_t)(dst << 3)); xb(x, 0x0F); xb(x, (uint8_t)(0xC8 + dst)); }	/* mov dst,[eax]; bswap */
static void ldu8_at_eax(struct xe *x, int dst) { xb(x, 0x0F); xb(x, 0xB6); xb(x, (uint8_t)(dst << 3)); }	/* movzx dst, byte [eax] */
static void ld16_at_eax(struct xe *x, int dst, int sign) {
    xb(x, 0x0F); xb(x, 0xB7); xb(x, (uint8_t)(dst << 3));		/* movzx dst, word [eax] */
    xb(x, 0x66); xb(x, 0xC1); xb(x, (uint8_t)(0xC0 | dst)); xb(x, 8);	/* rol dx16, 8 */
    xb(x, 0x0F); xb(x, sign ? 0xBF : 0xB7); xb(x, (uint8_t)(0xC0 | (dst << 3) | dst));	/* movsx/movzx dst, dst16 */
}
static void st32_at_eax(struct xe *x, int src) { xb(x, 0x0F); xb(x, (uint8_t)(0xC8 + src)); xb(x, 0x89); xb(x, (uint8_t)(src << 3)); }	/* bswap src; mov [eax],src */
static void st8_at_eax(struct xe *x) { xb(x, 0x88); xb(x, 0x08); }	/* mov [eax], cl */
static void st16_at_eax(struct xe *x) { xb(x, 0x66); xb(x, 0xC1); xb(x, 0xC1); xb(x, 8); xb(x, 0x66); xb(x, 0x89); xb(x, 0x08); }	/* rol cx,8; mov [eax],cx */

/* ------------------------------------------------------------------ one instruction */
static void emit_op_helper(struct xe *x, uint32_t pc, uint32_t w) {	/* rt_interp_op(pc, w); nonzero: return */
    st_arg_imm(x, 0, pc, 1);
    st_arg_imm(x, 1, w, 0);
    call_helper(x, XH_OP);
    xb(x, 0x85); xb(x, 0xC0);
    jcc_to(x, CC_NE, 1);
}

/* a branch to t: inside the region a jump, else a tail call (rt_x_tail) */
static void emit_goto(struct xe *x, uint32_t t) {
    if (xe_has(x, t)) { jmp_to(x, t); return; }
    st_arg_imm(x, 0, t, 1);
    call_helper(x, XH_TAIL);
    jmp_to(x, 1);
}
/* the call sequence: rt_x_call(t, nxt, pc) -> nonzero: this frame is stale, return */
static void emit_call(struct xe *x, uint32_t t, int t_in_reg, uint32_t nxt, uint32_t pc) {
    if (t_in_reg) st_arg_reg(x, 0, EAX); else st_arg_imm(x, 0, t, 1);
    st_arg_imm(x, 1, nxt, 1);
    st_arg_imm(x, 2, pc, 1);
    call_helper(x, XH_CALL);
    xb(x, 0x85); xb(x, 0xC0);
    jcc_to(x, CC_NE, 1);
}

/* branch condition: jumps to `taken` label when the condition holds, falls through otherwise.
 * Mirrors bc_taken(): decrement CTR first if BO says so. Returns 1 if the branch is unconditional. */
static int emit_cond(struct xe *x, uint32_t bo, uint32_t bi, uint32_t *notaken_fix, int *nnot) {
    *nnot = 0;
    if (!(bo & 0x04)) {
        xb(x, 0xFF); xm_esi(x, 1, x->off_ctr);			/* dec dword [ctr] */
        /* bo&2: taken iff ctr == 0  -> if ctr != 0 jump not-taken */
        xb(x, 0x0F); xb(x, 0x80 | ((bo & 0x02) ? CC_NE : CC_E)); notaken_fix[(*nnot)++] = x->len; x32(x, 0);
    }
    if (!(bo & 0x10)) {
        xb(x, 0xF7); xm_esi(x, 0, x->off_cr); x32(x, 1u << (31 - bi));	/* test dword [cr], bit */
        int want = (bo >> 3) & 1;					/* taken iff bit == want */
        xb(x, 0x0F); xb(x, 0x80 | (want ? CC_E : CC_NE)); notaken_fix[(*nnot)++] = x->len; x32(x, 0);
    }
    return (bo & 0x14) == 0x14;
}
static void patch_here32(struct xe *x, uint32_t at) {	/* rel32 at `at` jumps to current position */
    int32_t d = (int32_t)(x->len - (at + 4));
    if (at + 4 <= x->cap) { x->code[at] = d; x->code[at + 1] = d >> 8; x->code[at + 2] = d >> 16; x->code[at + 3] = d >> 24; }
}

static int emit_insn(struct xe *x, uint32_t pc, uint32_t w) {
    uint32_t op = w >> 26, rD = (w >> 21) & 31, rS = rD, rA = (w >> 16) & 31, rB = (w >> 11) & 31, rc = w & 1;
    uint32_t imm = w & 0xFFFF, uimm = (uint32_t)(int32_t)(int16_t)imm, nxt = pc + 4;
    switch (op) {
    case 18: {
        uint32_t t = ((w & 2) ? 0u : pc) + (uint32_t)((int32_t)(w << 6) >> 6 & ~3);
        if (w & 1) { stimm_gpc(x, x->off_lr, nxt); if (t != nxt) emit_call(x, t, 0, nxt, pc); return 0; }
        emit_goto(x, t); return 1; }
    case 16: {
        uint32_t bo = (w >> 21) & 31, bi = (w >> 16) & 31, nf[2]; int nn;
        uint32_t t = ((w & 2) ? 0u : pc) + (uint32_t)(int32_t)(int16_t)(w & 0xFFFC);
        if (w & 1) {
            /* C.lr = nxt happens after the CTR decrement, before the condition: same as the interpreter */
            if (!(bo & 0x04)) {
                xb(x, 0xFF); xm_esi(x, 1, x->off_ctr);
                ld(x, EDX, x->off_ctr);			/* remember ctr==0 in edx before anything else */
                stimm_gpc(x, x->off_lr, nxt);
                xb(x, 0x85); xb(x, 0xD2);			/* test edx, edx */
                xb(x, 0x0F); xb(x, 0x80 | ((bo & 0x02) ? CC_NE : CC_E)); nf[0] = x->len; x32(x, 0); nn = 1;
                if (!(bo & 0x10)) {
                    xb(x, 0xF7); xm_esi(x, 0, x->off_cr); x32(x, 1u << (31 - bi));
                    xb(x, 0x0F); xb(x, 0x80 | (((bo >> 3) & 1) ? CC_E : CC_NE)); nf[nn++] = x->len; x32(x, 0);
                }
            } else {
                stimm_gpc(x, x->off_lr, nxt);
                emit_cond(x, bo, bi, nf, &nn);
            }
            if (t != nxt) emit_call(x, t, 0, nxt, pc);
            for (int i = 0; i < nn; i++) patch_here32(x, nf[i]);
            return 0;
        }
        int always = emit_cond(x, bo, bi, nf, &nn);
        emit_goto(x, t);
        for (int i = 0; i < nn; i++) patch_here32(x, nf[i]);
        return always; }
    case 17:	/* sc: rt_sc(pc) nonzero -> pc+8 */
        st_arg_imm(x, 0, pc, 1); call_helper(x, XH_SC);
        xb(x, 0x85); xb(x, 0xC0);
        if (xe_has(x, pc + 8)) jcc_to(x, CC_NE, pc + 8);
        else { uint32_t a = jcc8(x, CC_E); emit_goto(x, pc + 8); here8(x, a); }
        return 0;
    case 19: {
        uint32_t xo = (w >> 1) & 0x3FF;
        if (xo == 16 || xo == 528) {
            uint32_t bo = (w >> 21) & 31, bi = (w >> 16) & 31, nf[2]; int nn;
            int always = emit_cond(x, bo, bi, nf, &nn);
            if (xo == 16) {
                if (w & 1) { ld(x, EAX, x->off_lr); stimm_gpc(x, x->off_lr, nxt); emit_call(x, 0, 1, nxt, pc); }
                else { ld(x, EAX, x->off_lr); st(x, EAX, x->off_ret); jmp_to(x, 1); }
            } else {
                if (w & 1) { stimm_gpc(x, x->off_lr, nxt); ld(x, EAX, x->off_ctr); emit_call(x, 0, 1, nxt, pc); }
                else {	/* rt_x_bctr(region, entry): 0 = return; else native address to jump to */
                    xb(x, 0xC7); xb(x, 0x04); xb(x, 0x24); xrel(x, XR_REGION, 0, 0); x32(x, 0);
                    st_arg_imm(x, 1, x->entry, 1);
                    call_helper(x, XH_BCTR);
                    xb(x, 0x85); xb(x, 0xC0); jcc_to(x, CC_E, 1);
                    xb(x, 0xFF); xb(x, 0xE0);			/* jmp eax */
                }
            }
            for (int i = 0; i < nn; i++) patch_here32(x, nf[i]);
            return always && !(w & 1);
        }
        emit_op_helper(x, pc, w); return 0; }
    case 14: case 15:	/* addi / addis */
        ldr0(x, EAX, (int)rA);
        { uint32_t v = op == 14 ? uimm : (imm << 16); if (v) alu_imm(x, 0, EAX, v); }
        str_(x, EAX, (int)rD); return 0;
    case 24: case 25: case 26: case 27: case 28: case 29: {	/* ori oris xori xoris andi. andis. */
        uint32_t v = (op & 1) ? imm << 16 : imm;
        int aluop = op <= 25 ? 1 : op <= 27 ? 6 : 4;
        if (op <= 27 && v == 0 && rA == rS) return 0;	/* nop */
        ldr(x, EAX, (int)rS); if (op >= 28 || v) alu_imm(x, aluop, EAX, v); str_(x, EAX, (int)rA);
        if (op >= 28) cr0_eax(x);
        return 0; }
    case 21: {	/* rlwinm */
        uint32_t sh = rB, mb = (w >> 6) & 31, me = (w >> 1) & 31, m;
        { uint32_t a = 0xFFFFFFFFu >> mb, b = me == 31 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> (me + 1)); m = mb <= me ? (a & b) : (a | b); }
        ldr(x, EAX, (int)rS);
        if (sh) { xb(x, 0xC1); xb(x, 0xC0); xb(x, (uint8_t)sh); }	/* rol eax, sh */
        if (m != 0xFFFFFFFFu) alu_imm(x, 4, EAX, m);
        str_(x, EAX, (int)rA);
        if (rc) cr0_eax(x);
        return 0; }
    case 10: case 11:	/* cmpli / cmpi */
        ldr(x, EAX, (int)rA); alu_imm(x, 7, EAX, op == 11 ? uimm : imm);
        set_crf_from_flags(x, (int)(rD >> 2), op == 11); return 0;
    case 32: case 33: case 34: case 35: case 40: case 41: case 42: case 43:	/* lwz lwzu lbz lbzu lhz lhzu lha lhau */
        if ((op & 1) == 0 && rA == 0 && (int32_t)uimm < 0) { emit_op_helper(x, pc, w); return 0; }	/* commpage */
        if ((op & 1) && (rA == 0 || rA == rD)) { emit_op_helper(x, pc, w); return 0; }
        if (op & 1) ldr(x, EAX, (int)rA); else ldr0(x, EAX, (int)rA);
        if (uimm) alu_imm(x, 0, EAX, uimm);
        if (op <= 33) ld32_at_eax(x, ECX); else if (op <= 35) ldu8_at_eax(x, ECX); else ld16_at_eax(x, ECX, op >= 42);
        str_(x, ECX, (int)rD);
        if (op & 1) str_(x, EAX, (int)rA);
        return 0;
    case 36: case 37: case 38: case 39: case 44: case 45:	/* stw stwu stb stbu sth sthu */
        if ((op & 1) && rA == 0) { emit_op_helper(x, pc, w); return 0; }
        if (op == 37 && rA == 1 && rS == 1) { emit_op_helper(x, pc, w); return 0; }	/* frame push: keep the stack check */
        if (op & 1) ldr(x, EAX, (int)rA); else ldr0(x, EAX, (int)rA);
        if (uimm) alu_imm(x, 0, EAX, uimm);
        ldr(x, ECX, (int)rS);
        if (op & 1) str_(x, EAX, (int)rA);	/* update first: rS == rA stores the old value (loaded above) */
        if (op <= 37) st32_at_eax(x, ECX); else if (op <= 39) st8_at_eax(x); else st16_at_eax(x);
        return 0;
    case 31: {
        uint32_t xo = (w >> 1) & 0x3FF;
        switch (xo) {
        case 266: case 40:	/* add subf (no OE) */
            if (xo == 266) { ldr(x, EAX, (int)rA); alu_mem(x, 0x03, EAX, RO(x, (int)rB)); }
            else { ldr(x, EAX, (int)rB); alu_mem(x, 0x2B, EAX, RO(x, (int)rA)); }
            str_(x, EAX, (int)rD); if (rc) cr0_eax(x); return 0;
        case 104:	/* neg */
            ldr(x, EAX, (int)rA); xb(x, 0xF7); xb(x, 0xD8); str_(x, EAX, (int)rD); if (rc) cr0_eax(x); return 0;
        case 235:	/* mullw */
            ldr(x, EAX, (int)rA); xb(x, 0x0F); xb(x, 0xAF); xm_esi(x, EAX, RO(x, (int)rB)); str_(x, EAX, (int)rD); if (rc) cr0_eax(x); return 0;
        case 28: case 60: case 444: case 412: case 316: case 476: case 124: case 284: {
            ldr(x, EAX, (int)rS);
            if (xo == 28 || xo == 444 || xo == 316 || xo == 476 || xo == 124 || xo == 284) {
                uint8_t o = (xo == 28 || xo == 476) ? 0x23 : (xo == 444 || xo == 124) ? 0x0B : 0x33;
                if (!(xo == 444 && rS == rB)) alu_mem(x, o, EAX, RO(x, (int)rB));
                if (xo >= 124 && xo != 316 && xo != 444) { xb(x, 0xF7); xb(x, 0xD0); }	/* not eax: nand nor eqv */
            } else {	/* andc orc: s op ~b */
                ldr(x, ECX, (int)rB); xb(x, 0xF7); xb(x, 0xD1);
                alu_rr(x, xo == 60 ? 0x23 : 0x0B, EAX, ECX);
            }
            str_(x, EAX, (int)rA); if (rc) cr0_eax(x); return 0; }
        case 954: case 922:	/* extsb extsh */
            ldr(x, EAX, (int)rS); xb(x, 0x0F); xb(x, xo == 954 ? 0xBE : 0xBF); xb(x, 0xC0);
            str_(x, EAX, (int)rA); if (rc) cr0_eax(x); return 0;
        case 24: case 536: {	/* slw srw: shift count 0..63, >31 gives 0 */
            ldr(x, ECX, (int)rB); alu_imm(x, 4, ECX, 63);
            ldr(x, EAX, (int)rS);
            alu_imm(x, 7, ECX, 31); uint32_t a = jcc8(x, CC_A);
            xb(x, 0xD3); xb(x, xo == 24 ? 0xE0 : 0xE8);	/* shl/shr eax, cl */
            uint32_t b = jmp8(x); here8(x, a);
            xb(x, 0x31); xb(x, 0xC0);			/* xor eax, eax */
            here8(x, b);
            str_(x, EAX, (int)rA); if (rc) cr0_eax(x); return 0; }
        case 0: case 32:	/* cmp cmpl */
            ldr(x, EAX, (int)rA); alu_mem(x, 0x3B, EAX, RO(x, (int)rB));
            set_crf_from_flags(x, (int)(rD >> 2), xo == 0); return 0;
        case 23: case 87: case 279: case 343: case 151: case 215: case 407: {	/* lwzx lbzx lhzx lhax stwx stbx sthx */
            ldr0(x, EAX, (int)rA); alu_mem(x, 0x03, EAX, RO(x, (int)rB));
            if (xo == 23) ld32_at_eax(x, ECX); else if (xo == 87) ldu8_at_eax(x, ECX); else if (xo == 279 || xo == 343) ld16_at_eax(x, ECX, xo == 343);
            if (xo == 23 || xo == 87 || xo == 279 || xo == 343) { str_(x, ECX, (int)rD); return 0; }
            ldr(x, ECX, (int)rS);
            if (xo == 151) st32_at_eax(x, ECX); else if (xo == 215) st8_at_eax(x); else st16_at_eax(x);
            return 0; }
        case 339: case 467: {
            uint32_t spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5);
            uint32_t off = spr == 8 ? x->off_lr : spr == 9 ? x->off_ctr : 0;
            if (!off) break;
            if (xo == 339) { ld(x, EAX, off); str_(x, EAX, (int)rD); }
            else { ldr(x, EAX, (int)rS); st(x, EAX, off); }
            return 0; }
        case 19:	/* mfcr */
            ld(x, EAX, x->off_cr); str_(x, EAX, (int)rD); return 0;
        case 4:
            if (rD == 31) { emit_op_helper(x, pc, w); jmp_to(x, 1); return 1; }
            break;
        }
        emit_op_helper(x, pc, w); return 0; }
    case 3:
        emit_op_helper(x, pc, w);
        if (rD == 31) { jmp_to(x, 1); return 1; }
        return 0;
    }
    emit_op_helper(x, pc, w);
    return 0;
}

/* ------------------------------------------------------------------ the region */
/* Returns 0 on success. On success x->code[0..len) is the function, x->pcs/native the label map. */
static int xe_translate(struct xe *x, uint32_t *work, uint32_t workcap) {
    x->len = x->nrel = x->nfix = x->ncalls = 0; x->overflow = 0;
    if (xe_discover(x, work, workcap)) return -1;
    if (x->overflow) return -2;
    /* prologue: push ebp/ebx/esi/edi; sub esp,28; esi = esp & mask (the cpu_t) */
    xb(x, 0x55); xb(x, 0x53); xb(x, 0x56); xb(x, 0x57);
    xb(x, 0x83); xb(x, 0xEC); xb(x, 28);
    xb(x, 0x89); xb(x, 0xE6);
    alu_imm(x, 4, ESI, x->cpu_mask);
    jmp_to(x, x->entry);
    for (uint32_t i = 0; i < x->n; i++) {
        uint32_t pc = x->pcs[i];
        x->native[i] = x->len;
        int ok; uint32_t w = x->rd(x->ctx, pc, &ok);
        int ends = emit_insn(x, pc, w);
        if (!ends && (i + 1 >= x->n || x->pcs[i + 1] != pc + 4)) emit_goto(x, pc + 4);	/* falls out of the region */
        if (x->overflow) return -3;
    }
    /* epilogue */
    x->epilogue = x->len;
    xb(x, 0x83); xb(x, 0xC4); xb(x, 28);
    xb(x, 0x5F); xb(x, 0x5E); xb(x, 0x5B); xb(x, 0x5D); xb(x, 0xC3);
    if (x->overflow) return -3;
    for (uint32_t i = 0; i < x->nfix; i++) {
        uint32_t t = x->fix[i].target, dest;
        if (t == 1) dest = x->epilogue;
        else { int k = xe_index(x, t); if (k < 0) return -4; dest = x->native[k]; }
        int32_t d = (int32_t)(dest - (x->fix[i].at + 4));
        uint8_t *p = x->code + x->fix[i].at; p[0] = d; p[1] = d >> 8; p[2] = d >> 16; p[3] = d >> 24;
    }
    return 0;
}
