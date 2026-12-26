/* cache.inc: which guest register is in which machine register at the moment.
 * Values are loaded when they are needed and written back only when somebody could look: before a call, a return, a jump to a place where
 * the value is still used. A compare is kept back until the branch that wants it, so "cmpwi / beq" becomes "cmp / je". */
enum { O_NONE, O_HOST, O_GUEST, O_IMM };
typedef struct { u8 kind, h, g; u32 v; } Opnd;
typedef struct { u8 on, field, kind, eqmod; Opnd a, b; u32 saved; } Pend;	/* kind 0 signed, 1 unsigned, 2 floating point; eqmod: "cror eq,gt,eq" (1) or "cror eq,lt,eq" (2) after it */
#define NPEND 2
typedef struct { u8 valid; int8_t g[8]; int8_t f[8]; } LState;			/* at a label: machine register -> guest register (-1 none), all of them also in the CPU state */

enum { E_GOTO, E_TAIL, E_RTCALL, E_BADJUMP };
enum { COLD_BADRET, COLD_EDGE, COLD_CONFORM, COLD_SP, COLD_DIV, COLD_FCTIW, COLD_TRAP };
typedef struct { u8 kind; u32 in, back; u32 x, y; LState from; } Cold;

typedef struct {
    const World *W; const Fn *f; Out *o; Asm a;
    u32 n, i, end; u32 *w; Inf *inf; s32 *tix; u8 *leader, *lca; u64 *lg; u32 *lf, *lc; LState *st; u32 cap;
    int8_t at[NG]; u64 hold[8], dirty, known; u32 cv[NG]; u8 pin, ref[8];
    int8_t fat[32]; u32 xhold[8], fdirty; u8 xpin, xref[8];
    Pend p[NPEND];
    Cold *cold; u32 ncold, coldcap; u32 ret_lab;
    int region, fpcc, exact;
} G;

static void die(G *g, const char *why) {
    fprintf(stderr, "gen: %s at %08x (function %08x, instruction %08x)\n", why, g->f->pc[g->i], g->f->entry[0], g->w[g->i]); exit(1);
}
#define ALLOC 0xCF				/* eax ecx edx ebx esi edi */
#define BYTEREG 0x0F
static const u8 order[6] = { EAX, EDX, ECX, EBX, ESI, EDI };
static inline EA gmem(int r) { return cpu(r == LR ? O_LR : r == CTR ? O_CTR : O_R + 4u * (u32)r); }
static inline EA fmem(int f) { return cpu(O_F + 8u * (u32)f); }

static inline u64 live_in(G *g, u32 k) { return g->inf[k].ug | (g->lg[k] & ~g->inf[k].dg); }
static inline u32 flive_in(G *g, u32 k) { return g->inf[k].uf | (g->lf[k] & ~g->inf[k].df); }
static inline u32 clive_in(G *g, u32 k) { return g->inf[k].uc | (g->lc[k] & ~g->inf[k].dc); }
static inline int calive_in(G *g, u32 k) { return g->inf[k].ca & CA_USE ? 1 : g->inf[k].ca & CA_DEF ? 0 : g->lca[k]; }

/* how far away the next instruction is that reads guest register r (from its machine register: a call reads the CPU state) */
static int next_use(G *g, int r) {
    u64 b = G1(r); u32 e = g->i + 40 < g->end ? g->i + 40 : g->end;
    for (u32 k = g->i + 1; k < e; k++) { const Inf *f = &g->inf[k]; if (f->ug & b) return f->spill ? 90 : (int)(k - g->i); if (f->dg & b) return 1000; if (f->spill) return 90; }
    return 80;
}
static int fnext_use(G *g, int r) {
    u32 b = F1(r); u32 e = g->i + 40 < g->end ? g->i + 40 : g->end;
    for (u32 k = g->i + 1; k < e; k++) { const Inf *f = &g->inf[k]; if (f->uf & b) return f->spill ? 90 : (int)(k - g->i); if (f->df & b) return 1000; if (f->spill) return 90; }
    return 80;
}

static void unmap(G *g, int r) { int h = g->at[r]; if (h >= 0) { g->hold[h] &= ~G1(r); g->at[r] = -1; } g->known &= ~G1(r); g->dirty &= ~G1(r); }
static void flush1(G *g, int r) {
    if (!(g->dirty & G1(r))) return;
    if (g->at[r] >= 0) mov_mr(&g->a, gmem(r), g->at[r]); else mov_mi(&g->a, gmem(r), g->cv[r]);
    g->dirty &= ~G1(r);
}
static void flush(G *g, u64 which) { for (u64 m = g->dirty & which; m; m &= m - 1) flush1(g, __builtin_ctzll(m)); }
static void drop_all(G *g) {
    memset(g->at, -1, sizeof g->at); memset(g->hold, 0, sizeof g->hold); g->dirty = g->known = 0; memset(g->ref, 0, sizeof g->ref); g->pin = 0;
    memset(g->fat, -1, sizeof g->fat); memset(g->xhold, 0, sizeof g->xhold); g->fdirty = 0; memset(g->xref, 0, sizeof g->xref); g->xpin = 0;
    memset(g->p, 0, sizeof g->p); g->a.flags_host = -1; g->a.cf = 0;
}

/* a compare that was kept back refers to machine registers; when one is wanted for something else and the guest register it came from still has the
 * value, the compare refers to that one's place in the CPU state from then on */
static int unref(G *g, int h) {
    for (int k = 0; k < NPEND; k++) if (g->p[k].on && g->p[k].kind != 2) for (int s = 0; s < 2; s++) {
        Opnd *o = s ? &g->p[k].b : &g->p[k].a;
        if (o->kind != O_HOST || o->h != h) continue;
        if (!g->hold[h]) return 0;
        int r = __builtin_ctzll(g->hold[h]); flush1(g, r); *o = (Opnd){ O_GUEST, 0, (u8)r, 0 }; g->ref[h]--;
    }
    return 1;
}
static int alloc(G *g, u32 allowed) {
    allowed &= ALLOC;
    for (int k = 0; k < 6; k++) { int h = order[k]; if (allowed >> h & 1 && !g->hold[h] && !g->ref[h] && !(g->pin >> h & 1)) { g->pin |= 1 << h; return h; } }
    int best = -1, far = -1;
    for (int k = 0; k < 6; k++) {
        int h = order[k]; if (!(allowed >> h & 1) || g->pin >> h & 1 || (g->ref[h] && !g->hold[h])) continue;
        int near = 2000; for (u64 m = g->hold[h]; m; m &= m - 1) { int r = __builtin_ctzll(m), d = next_use(g, r); if (g->known & G1(r) && d < 1000) d += 200; if (d < near) near = d; }
        if (g->ref[h]) near = near > 1 ? 1 : near;
        if (near > far) { far = near; best = h; }
    }
    if (best < 0) {			/* only registers that a waiting compare needs, or pinned ones: move one of the former out of the way if the caller wants this very register */
        die(g, "out of registers");
    }
    if (!unref(g, best)) die(g, "a compare lost its register");
    for (u64 m = g->hold[best]; m; m &= m - 1) {
        int r = __builtin_ctzll(m), c = !!(g->known & G1(r)); u64 alive = g->lg[g->i] | g->inf[g->i].ug;
        if (c) { g->at[r] = -1; continue; }		/* a known number stays known */
        if (alive & G1(r)) flush1(g, r);
        g->at[r] = -1; g->dirty &= ~G1(r);
    }
    g->hold[best] = 0; g->pin |= 1 << best; return best;
}
static int temp(G *g) { return alloc(g, ALLOC); }
static void let_go(G *g, int h) { g->pin &= ~(1 << h); }

/* guest register r in a machine register, for reading */
static int R_in(G *g, int r, u32 allowed) {
    int h = g->at[r];
    if (h >= 0 && allowed >> h & 1) { g->pin |= 1 << h; return h; }
    int n = alloc(g, allowed);
    if (h >= 0) { mov_rr(&g->a, n, h); return n; }				/* a copy in the kind of register that was asked for */
    if (g->known & G1(r)) mov_ri(&g->a, n, g->cv[r]); else mov_rm(&g->a, n, gmem(r));
    g->at[r] = n; g->hold[n] = G1(r); return n;
}
static int R(G *g, int r) { return R_in(g, r, ALLOC); }
static inline int is_known(G *g, int r) { return !!(g->known & G1(r)); }

/* nobody needs what register h holds after this instruction (values that are still wanted later but not soon are written back first) */
static int can_have(G *g, int h) {
    if (g->ref[h]) return 0;
    u64 after = g->lg[g->i] & ~g->inf[g->i].dg;
    for (u64 m = g->hold[h] & after; m; m &= m - 1) { int r = __builtin_ctzll(m); if (next_use(g, r) < 80) return 0; }
    return 1;
}
static void have(G *g, int h) {
    u64 after = g->lg[g->i] & ~g->inf[g->i].dg;
    for (u64 m = g->hold[h]; m; m &= m - 1) { int r = __builtin_ctzll(m); if (after & G1(r) && !(g->known & G1(r))) flush1(g, r); g->at[r] = -1; if (!(after & G1(r))) g->dirty &= ~G1(r), g->known &= ~G1(r); }
    g->hold[h] = 0;
}
/* the value of r in a register that may be overwritten */
static int take(G *g, int r, u32 allowed) {
    int h = g->at[r];
    if (h >= 0 && allowed >> h & 1 && !(g->pin >> h & 1) && can_have(g, h)) { have(g, h); g->pin |= 1 << h; return h; }	/* pinned: another operand of this instruction */
    if (h >= 0) g->pin |= 1 << h;
    int n = alloc(g, allowed);
    if (g->known & G1(r)) mov_ri(&g->a, n, g->cv[r]); else if (h >= 0) mov_rr(&g->a, n, h); else mov_rm(&g->a, n, gmem(r));
    return n;
}
/* where the result for r goes when one instruction reads its operands and writes the result: an operand's register will do if it is not needed again */
static int dst(G *g, int r, u32 allowed, u32 operands) {
    for (int k = 0; k < 6; k++) { int h = order[k]; if (operands >> h & 1 && allowed >> h & 1 && can_have(g, h)) { have(g, h); g->pin |= 1 << h; return h; } }
    (void)r; return alloc(g, allowed);
}
static void set(G *g, int r, int h) { unmap(g, r); if (g->hold[h]) die(g, "result in a register that is in use"); g->hold[h] = G1(r); g->at[r] = (int8_t)h; g->dirty |= G1(r); }
static void set_const(G *g, int r, u32 v) { unmap(g, r); g->known |= G1(r); g->cv[r] = v; g->dirty |= G1(r); }
static void set_copy(G *g, int d, int s) {				/* mr */
    if (d == s) return;
    if (is_known(g, s) && g->at[s] < 0) { set_const(g, d, g->cv[s]); return; }
    int h = R(g, s), k = is_known(g, s); u32 v = g->cv[s];
    unmap(g, d); g->at[d] = (int8_t)h; g->hold[h] |= G1(d); g->dirty |= G1(d); if (k) { g->known |= G1(d); g->cv[d] = v; }
}
/* everything out of machine register h, for the instructions that insist on eax, ecx or edx */
static void vacate(G *g, int h) {
    if (g->ref[h] || g->hold[h]) {
        if (!g->ref[h]) {
            int soon = !!(g->hold[h] & g->inf[g->i].ug); for (u64 m = g->hold[h]; m; m &= m - 1) if (next_use(g, __builtin_ctzll(m)) < 20) soon = 1;	/* an operand of this very instruction is needed, too */
            if (!soon && !(g->pin >> h & 1)) { u8 keep = g->pin; have(g, h); g->pin = keep | 1 << h; return; }
        }
        int was = g->pin >> h & 1; g->pin |= 1 << h; int n = alloc(g, ALLOC);
        mov_rr(&g->a, n, h);
        for (u64 m = g->hold[h]; m; m &= m - 1) g->at[__builtin_ctzll(m)] = (int8_t)n;
        g->hold[n] = g->hold[h]; g->hold[h] = 0; g->ref[n] = g->ref[h]; g->ref[h] = 0;
        for (int k = 0; k < NPEND; k++) if (g->p[k].on && g->p[k].kind != 2) { if (g->p[k].a.kind == O_HOST && g->p[k].a.h == h) g->p[k].a.h = n; if (g->p[k].b.kind == O_HOST && g->p[k].b.h == h) g->p[k].b.h = n; }
        if (!was) let_go(g, n);
    }
    g->pin |= 1 << h;
}

/* ---- floating point: xmm0-6 hold guest registers, xmm7 is always free for a moment ---- */
#define XT 7
static void funmap(G *g, int f) { int x = g->fat[f]; if (x >= 0) { g->xhold[x] &= ~F1(f); g->fat[f] = -1; } g->fdirty &= ~F1(f); }
static void fflush1(G *g, int f) { if (g->fdirty & F1(f)) { movsd_mr(&g->a, fmem(f), g->fat[f]); g->fdirty &= ~F1(f); } }
static void fflush_(G *g, u32 which) { for (u32 m = g->fdirty & which; m; m &= m - 1) fflush1(g, __builtin_ctz(m)); }
static int xunref(G *g, int x) {
    for (int k = 0; k < NPEND; k++) if (g->p[k].on && g->p[k].kind == 2) for (int s = 0; s < 2; s++) {
        Opnd *o = s ? &g->p[k].b : &g->p[k].a;
        if (o->kind != O_HOST || o->h != x) continue;
        if (!g->xhold[x]) return 0;
        int f = __builtin_ctz(g->xhold[x]); fflush1(g, f); *o = (Opnd){ O_GUEST, 0, (u8)f, 0 }; g->xref[x]--;
    }
    return 1;
}
static int xalloc(G *g) {
    for (int x = 0; x < 7; x++) if (!g->xhold[x] && !g->xref[x] && !(g->xpin >> x & 1)) { g->xpin |= 1 << x; return x; }
    int best = -1, far = -1;
    for (int x = 0; x < 7; x++) {
        if (g->xpin >> x & 1 || (g->xref[x] && !g->xhold[x])) continue;
        int near = 2000; for (u32 m = g->xhold[x]; m; m &= m - 1) { int d = fnext_use(g, __builtin_ctz(m)); if (d < near) near = d; }
        if (g->xref[x] && near > 1) near = 1;
        if (near > far) { far = near; best = x; }
    }
    if (best < 0 || !xunref(g, best)) die(g, "out of floating point registers");
    u32 alive = g->lf[g->i] | g->inf[g->i].uf;
    for (u32 m = g->xhold[best]; m; m &= m - 1) { int f = __builtin_ctz(m); if (alive & F1(f)) fflush1(g, f); g->fat[f] = -1; g->fdirty &= ~F1(f); }
    g->xhold[best] = 0; g->xpin |= 1 << best; return best;
}
static int X(G *g, int f) {
    int x = g->fat[f]; if (x >= 0) { g->xpin |= 1 << x; return x; }
    x = xalloc(g); movsd_rm(&g->a, x, fmem(f)); g->fat[f] = (int8_t)x; g->xhold[x] = F1(f); return x;
}
static int xcan_have(G *g, int x) {
    if (g->xref[x]) return 0;
    for (u32 m = g->xhold[x] & g->lf[g->i] & ~g->inf[g->i].df; m; m &= m - 1) if (fnext_use(g, __builtin_ctz(m)) < 80) return 0;
    return 1;
}
static void xhave(G *g, int x) {
    u32 after = g->lf[g->i] & ~g->inf[g->i].df;
    for (u32 m = g->xhold[x]; m; m &= m - 1) { int f = __builtin_ctz(m); if (after & F1(f)) fflush1(g, f); g->fat[f] = -1; g->fdirty &= ~F1(f); }
    g->xhold[x] = 0;
}
static int xtake(G *g, int f) {
    int x = g->fat[f];
    if (x >= 0 && !(g->xpin >> x & 1) && xcan_have(g, x)) { xhave(g, x); g->xpin |= 1 << x; return x; }
    if (x >= 0) { g->xpin |= 1 << x; int n = xalloc(g); movapd(&g->a, n, x); return n; }
    x = xalloc(g); movsd_rm(&g->a, x, fmem(f)); return x;
}
static int xdst(G *g, u32 operands) { for (int x = 0; x < 7; x++) if (operands >> x & 1 && xcan_have(g, x)) { xhave(g, x); g->xpin |= 1 << x; return x; } return xalloc(g); }
static void xset(G *g, int f, int x) { funmap(g, f); if (g->xhold[x]) die(g, "floating point result in a register that is in use"); g->xhold[x] = F1(f); g->fat[f] = (int8_t)x; g->fdirty |= F1(f); }

/* ---- the carry bit: in the carry flag between an addc and the adde that follows, else a byte of the function's own ---- */
static void save_ca(G *g) { if (g->a.cf) { setcc_m(&g->a, g->a.cf == 1 ? CC_B : CC_AE, slot(CA_SLOT)); g->a.cf = 0; } }
static void ca_to_cf(G *g, int inverted) {			/* now in the flag: as it is, or inverted (what sbb wants) */
    int want = inverted ? 2 : 1;
    if (!g->a.cf) { if (inverted) alu_m8i(&g->a, CMP, slot(CA_SLOT), 1); else alu_m8i(&g->a, ADD, slot(CA_SLOT), 0xFF); }
    else if (g->a.cf != want) b1(&g->a, 0xF5);
    g->a.cf = 0;
}
static void ca_to_xer(G *g, int t) { save_ca(g); movx_rm(&g->a, 0xB6, t, slot(CA_SLOT)); shift_ri(&g->a, SHL, t, 29); alu_mi(&g->a, AND, cpu(O_XER), ~0x20000000u); alu_mr(&g->a, OR, cpu(O_XER), t); }
static void ca_from_xer(G *g) { b1(&g->a, 0xF6); m_ea(&g->a, 0, cpu(O_XER + 3)); b1(&g->a, 0x20); nofl(&g->a); setcc_m(&g->a, CC_NE, slot(CA_SLOT)); }

/* ---- compares that wait for their branch ---- */
static void punref(G *g, Pend *p) {
    if (p->a.kind == O_HOST) { if (p->kind == 2) g->xref[p->a.h]--; else g->ref[p->a.h]--; }
    if (p->b.kind == O_HOST) { if (p->kind == 2) g->xref[p->b.h]--; else g->ref[p->b.h]--; }
    p->on = 0;
}
/* write the compare; swap: the other way round (the condition has to be turned as well) */
static void emit_cmp(G *g, Pend *p, int swap) {
    Asm *a = &g->a; Opnd x = swap ? p->b : p->a, y = swap ? p->a : p->b;
    save_ca(g);
    if (p->kind == 2) {
        int h = XT; if (x.kind == O_HOST) h = x.h; else movsd_rm(a, XT, fmem(x.g));
        if (y.kind == O_HOST) ucomisd(a, h, y.h); else ucomisd_m(a, h, fmem(y.g));
        return;
    }
    if (x.kind == O_HOST) {
        if (y.kind == O_HOST) alu_rr(a, CMP, x.h, y.h);
        else if (y.kind == O_GUEST) alu_rm(a, CMP, x.h, gmem(y.g));
        else if (!y.v) test_rr(a, x.h, x.h); else alu_ri(a, CMP, x.h, y.v);
    } else {
        if (y.kind == O_HOST) alu_mr(a, CMP, gmem(x.g), y.h);
        else if (y.kind == O_IMM) alu_mi(a, CMP, gmem(x.g), y.v);
        else { u8 k = g->pin; int h = R(g, x.g); alu_rm(a, CMP, h, gmem(y.g)); g->pin = k; }
    }
}
static void materialize(G *g, Pend *p, u32 bits) {
    Asm *a = &g->a; bits &= FLD(p->field) & ~p->saved; if (!bits) return;
    save_ca(g);
    int sh = 28 - 4 * p->field; u32 b = bits >> sh; u8 keep = g->pin;
    if (p->kind < 2 && !p->eqmod && (b == 8 || b == 4 || b == 2) && !g->exact) {
        int t = alloc(g, BYTEREG), cc = b == 2 ? CC_E : p->kind ? (b == 8 ? CC_B : CC_A) : (b == 8 ? CC_L : CC_G);
        emit_cmp(g, p, 0); setcc_r(a, cc, t); movx_rr(a, 0xB6, t, t); shift_ri(a, SHL, t, sh + (b == 8 ? 3 : b == 4 ? 2 : 1));
        alu_mi(a, AND, cpu(O_CR), ~bits); alu_mr(a, OR, cpu(O_CR), t); p->saved |= bits;
    } else {
        int t = temp(g), u = temp(g);
        emit_cmp(g, p, 0); mov_ri(a, t, 2u << sh);
        mov_ri(a, u, 8u << sh); cmov(a, p->kind ? CC_B : CC_L, t, u); mov_ri(a, u, 4u << sh); cmov(a, p->kind ? CC_A : CC_G, t, u);
        if (p->kind == 2) { mov_ri(a, u, 1u << sh); cmov(a, CC_P, t, u); }
        else if (b & 1) { mov_rm(a, u, cpu(O_XER)); alu_ri(a, AND, u, 0x80000000u); shift_ri(a, SHR, u, 31 - sh); alu_rr(a, OR, t, u); }
        if (p->kind == 2 && g->fpcc) { mov_rr(a, u, t); if (sh > 12) shift_ri(a, SHR, u, sh - 12); else shift_ri(a, SHL, u, 12 - sh); alu_mi(a, AND, cpu(O_FPSCR), ~0xF000u); alu_mr(a, OR, cpu(O_FPSCR), u); }
        if (p->eqmod) { u32 l = newlabel(a); test_ri(a, t, (p->eqmod == 1 ? 4u : 8u) << sh); jump(a, CC_E, l); alu_ri(a, OR, t, 2u << sh); place(a, l); }
        alu_mi(a, AND, cpu(O_CR), ~FLD(p->field)); alu_mr(a, OR, cpu(O_CR), t); p->saved = FLD(p->field) & ~(b & 1 || p->kind == 2 ? 0u : 1u << sh);
    }
    g->pin = keep;
}
static void mat_all(G *g, u32 bits) { for (int k = 0; k < NPEND; k++) if (g->p[k].on) materialize(g, &g->p[k], bits); }
static void drop_pend(G *g, u32 bits) { for (int k = 0; k < NPEND; k++) if (g->p[k].on && FLD(g->p[k].field) & bits) punref(g, &g->p[k]); }
static Pend *pend_of(G *g, u32 field) { for (int k = 0; k < NPEND; k++) if (g->p[k].on && g->p[k].field == field) return &g->p[k]; return NULL; }
static Pend *new_pend(G *g, u32 field, int kind) {
    Pend *p = NULL; for (int k = 0; k < NPEND; k++) if (!g->p[k].on) { p = &g->p[k]; break; }
    if (!p) die(g, "too many waiting compares");
    *p = (Pend){ .on = 1, .field = (u8)field, .kind = (u8)kind }; return p;
}
static Opnd ohost(G *g, int h) { g->ref[h]++; return (Opnd){ O_HOST, (u8)h, 0, 0 }; }
static Opnd xhost(G *g, int x) { g->xref[x]++; return (Opnd){ O_HOST, (u8)x, 0, 0 }; }
static Opnd oimm(u32 v) { return (Opnd){ O_IMM, 0, 0, v }; }

/* before an instruction that writes registers: a compare may still need their old values */
static void before_defs(G *g, u64 dg, u32 df) {
    for (int k = 0; k < NPEND; k++) {
        Pend *p = &g->p[k]; if (!p->on) continue;
        for (int s = 0; s < 2; s++) {
            Opnd *o = s ? &p->b : &p->a;
            if (p->kind != 2 && o->kind == O_GUEST && dg >> o->g & 1) { int h = R(g, o->g); let_go(g, h); *o = ohost(g, h); }
            if (p->kind == 2 && o->kind == O_GUEST && df >> o->g & 1) { int x = X(g, o->g); g->xpin &= ~(1 << x); *o = xhost(g, x); }
        }
    }
    for (;;) {						/* registers that only compares hold on to: two at most */
        int n = 0, x = 0; for (int h = 0; h < 8; h++) { n += g->ref[h] && !(g->hold[h] & ~dg); x += g->xref[h] && !(g->xhold[h] & ~df); }
        if (n <= 2 && x <= 2) return;
        Pend *p = NULL;
        for (int k = 0; k < NPEND && !p; k++) if (g->p[k].on) for (int s = 0; s < 2; s++) {
            Opnd *o = s ? &g->p[k].b : &g->p[k].a;
            if (o->kind == O_HOST && (g->p[k].kind == 2 ? x > 2 && !(g->xhold[o->h] & ~df) : n > 2 && !(g->hold[o->h] & ~dg))) p = &g->p[k];
        }
        if (!p) return;
        materialize(g, p, clive_in(g, g->i) | g->lc[g->i]); punref(g, p);
    }
}
