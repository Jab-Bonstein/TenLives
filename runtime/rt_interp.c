/* Cheetah "Rosetta" tier 0: a PowerPC interpreter for code that has no translation.
 *
 * Included at the end of rt_core.c (it shares lookup(), rt_cfm_redirect and the CPU state C). Every instruction's
 * semantics mirror tools/recomp/ppc.py exactly (tools/interp_test checks this instruction by instruction), and
 * control flow mirrors translate.py's emit_func: a call is rt_call + the CHECKRET return check, blr returns from
 * the host frame with C.ret set, and a jump to code that has a translation is a tail call into it. So translated
 * and interpreted code call each other freely, in both directions, on the same host stack.
 *
 * Entry points:
 *   rt_interp(pc)     run guest code at pc as if calling a translated function there (returns when it returns)
 *   rt_interp_op(..)  one non-branch instruction (also used by the native translator for rare instructions)
 */

#ifndef TINYLIBC
#include <fcntl.h>
#endif
#include <stddef.h>

/* tier 1 (native translation, rt_xlat.c) needs translated code's cpu_t at the stack base: i386 Cheetah builds */
#if defined(RT_THREADS) && defined(__i386__) && defined(TINYLIBC) && !defined(RT_NO_XLAT)
#define RT_XLAT 1
static void (*rt_xlat_find(uint32_t A))(void);
static void rt_xlat_note(uint32_t pc);
static void xlat_init(int argc, char **argv);
static void rt_xlat_exit(void);
static volatile uint32_t xlat_gen;
#else
#define xlat_gen 0u
#endif

int rt_interp_disabled;			/* /etc/ppcx.off: misses are fatal again, as before tier 0 */
static uint32_t interp_force_mod;
static int interp_trace;	/* CHEETAH_INTERP_TRACE=N: log the first N interpreted instructions */	/* test harness: CHEETAH_INTERP_FORCE=N interprets 1/N of translated functions */

/* ------------------------------------------------------------------ one instruction */
#define IR(n) C.r[n]
#define IRA0(n) ((n) ? C.r[n] : 0u)

static inline uint32_t i_mask32(uint32_t mb, uint32_t me) {
    uint32_t a = 0xFFFFFFFFu >> mb, b = me == 31 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> (me + 1));
    return mb <= me ? (a & b) : (a | b);
}
static inline uint32_t i_fxm_mask(uint32_t fxm) {
    uint32_t m = 0;
    for (int k = 0; k < 8; k++) if (fxm & (0x80u >> k)) m |= 0xFu << (28 - 4 * k);
    return m;
}

static int interp_fp(uint32_t pc, uint32_t w, uint32_t op) {
    uint32_t rD = (w >> 21) & 31, rA = (w >> 16) & 31, rB = (w >> 11) & 31, rC = (w >> 6) & 31, rc = w & 1;
    uint32_t xo5 = (w >> 1) & 31, xo10 = (w >> 1) & 0x3FF;
    int single = op == 59;
    double a = C.f[rA].d, b = C.f[rB].d, c = C.f[rC].d, r;
    int arith = xo5 == 18 || xo5 == 20 || xo5 == 21 || xo5 == 25 || xo5 == 28 || xo5 == 29 || xo5 == 30 ||
                xo5 == 31 || xo5 == 22;
    if (arith && !(op == 63 && (xo10 == 0 || xo10 == 32))) {
        switch (xo5) {
        case 18: r = single ? (double)(float)(a / b) : a / b; break;
        case 20: r = single ? (double)(float)(a - b) : a - b; break;
        case 21: r = single ? (double)(float)(a + b) : a + b; break;
        case 25: r = single ? (double)(float)(a * c) : a * c; break;
        case 29: r = single ? (double)(float)(FMA(a, c, b)) : FMA(a, c, b); break;
        case 28: r = single ? (double)(float)(FMA(a, c, -b)) : FMA(a, c, -b); break;
        case 31: r = single ? (double)(float)(-FMA(a, c, b)) : -FMA(a, c, b); break;
        case 30: r = single ? (double)(float)(-FMA(a, c, -b)) : -FMA(a, c, -b); break;
        default: r = single ? (double)(float)(SQRT(b)) : SQRT(b); break;
        }
        C.f[rD].d = r;
    } else if (xo5 == 23 && op == 63) C.f[rD].d = (a >= 0.0) ? c : b;
    else if (xo5 == 24) C.f[rD].d = (double)(float)(1.0 / b);
    else if (xo5 == 26 && op == 63) C.f[rD].d = 1.0 / SQRT(b);
    else if (op == 59) { rt_illegal(pc, w); return 1; }
    else switch (xo10) {
    case 0: case 32: FCMP(rD >> 2, a, b); break;
    case 12: C.f[rD].d = (double)(float)b; break;
    case 14: case 15: C.f[rD].u = 0xFFF8000000000000ull | (uint32_t)rt_fctiw(b, xo10 == 15); break;
    case 72: C.f[rD].u = C.f[rB].u; break;
    case 40: C.f[rD].u = C.f[rB].u ^ 0x8000000000000000ull; break;
    case 264: C.f[rD].u = C.f[rB].u & 0x7FFFFFFFFFFFFFFFull; break;
    case 136: C.f[rD].u = C.f[rB].u | 0x8000000000000000ull; break;
    case 583: C.f[rD].u = 0xFFF8000000000000ull | C.fpscr; break;
    case 711: { uint32_t m = i_fxm_mask((w >> 17) & 0xFF); rt_set_fpscr((C.fpscr & ~m) | ((uint32_t)C.f[rB].u & m)); break; }
    case 134: { uint32_t sh = 28 - 4 * (rD >> 2), val = (w >> 12) & 0xF;
        rt_set_fpscr((C.fpscr & ~(0xFu << sh)) | (val << sh)); break; }
    case 38: rt_set_fpscr(C.fpscr | (0x80000000u >> rD)); break;
    case 70: rt_set_fpscr(C.fpscr & ~(0x80000000u >> rD)); break;
    case 64: SET_CRF(rD >> 2, (C.fpscr >> (28 - 4 * (rA >> 2))) & 0xF); break;
    default: rt_illegal(pc, w); return 1;
    }
    if (rc) C.cr = (C.cr & 0xF0FFFFFFu);
    return 0;
}

static int interp_31(uint32_t pc, uint32_t w) {
    uint32_t rD = (w >> 21) & 31, rS = rD, rA = (w >> 16) & 31, rB = (w >> 11) & 31, rc = w & 1;
    uint32_t xo = (w >> 1) & 0x3FF, xo9 = xo & 0x1FF, oe = (xo >> 9) & 1;
    uint32_t a = C.r[rA], b = C.r[rB], s = C.r[rS];
    uint32_t eax = IRA0(rA) + b, eaxu = a + b;
    switch (xo9) {	/* XO-form arithmetic (OE in bit 9) */
    case 266: case 10: case 138: case 40: case 8: case 136: case 104: case 202: case 234: case 200: case 232:
    case 235: case 75: case 11: case 491: case 459: {
        uint32_t r = 0; int ov = 0, hasov = 1;
        switch (xo9) {
        case 266: r = a + b; ov = ((~(a ^ b)) & (a ^ r)) >> 31; break;
        case 10: r = a + b; SET_CA(r < a); ov = ((~(a ^ b)) & (a ^ r)) >> 31; break;
        case 138: { uint64_t t = (uint64_t)a + b + GET_CA(); r = (uint32_t)t; SET_CA(t >> 32); ov = ((~(a ^ b)) & (a ^ r)) >> 31; break; }
        case 40: r = b - a; ov = ((a ^ b) & (b ^ r)) >> 31; break;
        case 8: r = b - a; SET_CA(b >= a); ov = ((a ^ b) & (b ^ r)) >> 31; break;
        case 136: { uint64_t t = (uint64_t)(uint32_t)~a + b + GET_CA(); r = (uint32_t)t; SET_CA(t >> 32); ov = ((a ^ b) & (b ^ r)) >> 31; break; }
        case 104: r = (uint32_t)-(int32_t)a; ov = a == 0x80000000u; break;
        case 202: { uint64_t t = (uint64_t)a + GET_CA(); r = (uint32_t)t; SET_CA(t >> 32); ov = (~a & r) >> 31; break; }
        case 234: { uint64_t t = (uint64_t)a + GET_CA() + 0xFFFFFFFFu; r = (uint32_t)t; SET_CA(t >> 32); ov = (a & ~r) >> 31; break; }
        case 200: { uint64_t t = (uint64_t)(uint32_t)~a + GET_CA(); r = (uint32_t)t; SET_CA(t >> 32); ov = (a & r) >> 31; break; }
        case 232: { uint64_t t = (uint64_t)(uint32_t)~a + GET_CA() + 0xFFFFFFFFu; r = (uint32_t)t; SET_CA(t >> 32); ov = (~a & ~r) >> 31; break; }
        case 235: { int64_t p = (int64_t)(int32_t)a * (int32_t)b; r = (uint32_t)p; ov = p != (int64_t)(int32_t)r; break; }
        case 75: r = (uint32_t)(((int64_t)(int32_t)a * (int32_t)b) >> 32); hasov = 0; break;
        case 11: r = (uint32_t)(((uint64_t)a * b) >> 32); hasov = 0; break;
        case 491: { int32_t x = (int32_t)a, y = (int32_t)b; int bad = (y == 0) || (x == INT32_MIN && y == -1);
            r = bad ? 0u : (uint32_t)(x / y); ov = bad; break; }
        case 459: { int bad = b == 0; r = bad ? 0u : a / b; ov = bad; break; }
        }
        if (oe && hasov) SET_OV(ov);
        C.r[rD] = r;
        if (rc) SET_CR0(r);
        return 0; }
    }
    switch (xo) {
    case 28: C.r[rA] = s & b; goto rec;
    case 60: C.r[rA] = s & ~b; goto rec;
    case 444: C.r[rA] = s | b; goto rec;
    case 412: C.r[rA] = s | ~b; goto rec;
    case 316: C.r[rA] = s ^ b; goto rec;
    case 476: C.r[rA] = ~(s & b); goto rec;
    case 124: C.r[rA] = ~(s | b); goto rec;
    case 284: C.r[rA] = ~(s ^ b); goto rec;
    case 954: C.r[rA] = (uint32_t)(int32_t)(int8_t)s; goto rec;
    case 922: C.r[rA] = (uint32_t)(int32_t)(int16_t)s; goto rec;
    case 26: C.r[rA] = s ? (uint32_t)__builtin_clz(s) : 32u; goto rec;
    case 24: { uint32_t n = b & 63; C.r[rA] = n > 31 ? 0u : s << n; goto rec; }
    case 536: { uint32_t n = b & 63; C.r[rA] = n > 31 ? 0u : s >> n; goto rec; }
    case 792: { uint32_t n = b & 63; int32_t v = (int32_t)s;
        if (n > 31) { C.r[rA] = (uint32_t)(v >> 31); SET_CA(v < 0); }
        else { uint32_t r = (uint32_t)(v >> n); SET_CA(v < 0 && n && ((uint32_t)v & ((1u << n) - 1))); C.r[rA] = r; }
        goto rec; }
    case 824: { uint32_t n = rB, mask = (1u << n) - 1; int32_t v = (int32_t)s;
        SET_CA(v < 0 && ((uint32_t)v & mask)); C.r[rA] = (uint32_t)(v >> n); goto rec; }
    rec: if (rc) SET_CR0(C.r[rA]); return 0;
    case 0: CMP_S(rD >> 2, (int32_t)a, (int32_t)b); return 0;
    case 32: CMP_U(rD >> 2, a, b); return 0;
    case 4: TRAP_IF(rD, a, b, pc); return 0;
    case 19: C.r[rD] = C.cr; return 0;
    case 144: { uint32_t m = i_fxm_mask((w >> 12) & 0xFF); C.cr = (C.cr & ~m) | (s & m); return 0; }
    case 512: SET_CRF(rD >> 2, C.xer >> 28); C.xer &= 0x0FFFFFFFu; return 0;
    case 339: case 467: case 371: {
        uint32_t spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5);
        if (xo == 371 || (xo == 339 && (spr == 268 || spr == 269))) { C.r[rD] = rt_mftb(spr == 269 ? 1 : 0); return 0; }
        if (xo == 339 && spr == 259) { C.r[rD] = C.cthread_self; return 0; }
        uint32_t *p = spr == 1 ? &C.xer : spr == 8 ? &C.lr : spr == 9 ? &C.ctr : spr == 256 ? &C.vrsave : 0;
        if (!p) { rt_illegal(pc, w); return 1; }
        if (xo == 339) C.r[rD] = *p; else *p = s;
        return 0; }
    case 83: rt_illegal(pc, w); return 1;
    case 23: C.r[rD] = L32(eax); return 0;
    case 87: C.r[rD] = L8(eax); return 0;
    case 279: C.r[rD] = L16(eax); return 0;
    case 55: { uint32_t ea = eaxu; C.r[rD] = L32(ea); C.r[rA] = ea; return 0; }
    case 119: { uint32_t ea = eaxu; C.r[rD] = L8(ea); C.r[rA] = ea; return 0; }
    case 311: { uint32_t ea = eaxu; C.r[rD] = L16(ea); C.r[rA] = ea; return 0; }
    case 343: C.r[rD] = (uint32_t)(int32_t)(int16_t)L16(eax); return 0;
    case 375: { uint32_t ea = eaxu; C.r[rD] = (uint32_t)(int32_t)(int16_t)L16(ea); C.r[rA] = ea; return 0; }
    case 151: S32(eax, s); return 0;
    case 215: S8(eax, s); return 0;
    case 407: S16(eax, s); return 0;
    case 183: { uint32_t ea = eaxu; S32(ea, s); C.r[rA] = ea; return 0; }
    case 247: { uint32_t ea = eaxu; S8(ea, s); C.r[rA] = ea; return 0; }
    case 439: { uint32_t ea = eaxu; S16(ea, s); C.r[rA] = ea; return 0; }
    case 534: C.r[rD] = L32LE(eax); return 0;
    case 790: C.r[rD] = L16LE(eax); return 0;
    case 662: S32LE(eax, s); return 0;
    case 918: S16LE(eax, s); return 0;
    case 20: C.r[rD] = rt_lwarx(eax); return 0;
    case 150: { int ok = rt_stwcx(eax, s); SET_CRF(0, (ok ? 2u : 0u) | GET_SO()); return 0; }
    case 597: rt_lswi(rD, IRA0(rA), rB ? rB : 32); return 0;
    case 725: rt_stswi(rS, IRA0(rA), rB ? rB : 32); return 0;
    case 533: rt_lswi(rD, eax, C.xer & 0x7F); return 0;
    case 661: rt_stswi(rS, eax, C.xer & 0x7F); return 0;
    case 535: C.f[rD].d = (double)LF32(eax); return 0;
    case 567: { uint32_t ea = eaxu; C.f[rD].d = (double)LF32(ea); C.r[rA] = ea; return 0; }
    case 599: C.f[rD].u = L64(eax); return 0;
    case 631: { uint32_t ea = eaxu; C.f[rD].u = L64(ea); C.r[rA] = ea; return 0; }
    case 663: SF32(eax, (float)C.f[rS].d); return 0;
    case 695: { uint32_t ea = eaxu; SF32(ea, (float)C.f[rS].d); C.r[rA] = ea; return 0; }
    case 727: S64(eax, C.f[rS].u); return 0;
    case 759: { uint32_t ea = eaxu; S64(ea, C.f[rS].u); C.r[rA] = ea; return 0; }
    case 983: S32(eax, (uint32_t)C.f[rS].u); return 0;
    case 1014: rt_dcbz(eax); return 0;
    case 54: case 86: case 246: case 278: case 470: case 982: case 598: case 854: case 758: case 822: case 342: case 374:
        return 0;	/* dcbst dcbf dcbtst dcbt dcbi icbi sync eieio dcba dss dst dstst */
    case 6: case 38: case 7: case 39: case 71: case 103: case 135: case 167: case 199: case 231: case 359: case 487:
        rt_altivec(pc, w);
    }
    rt_illegal(pc, w);
    return 1;
}

/* Execute one instruction that is not a branch or sc. Returns 0, or 1 if it was illegal (rt_illegal already ran). */
int rt_interp_op(uint32_t pc, uint32_t w) {
    uint32_t op = w >> 26, rD = (w >> 21) & 31, rS = rD, rA = (w >> 16) & 31, rB = (w >> 11) & 31, rC = (w >> 6) & 31;
    uint32_t imm = w & 0xFFFF, rc = w & 1;
    int32_t simm = (int16_t)imm;
    uint32_t uimm = (uint32_t)simm;
    switch (op) {
    case 19: {
        uint32_t xo = (w >> 1) & 0x3FF;
        if (xo == 0) { SET_CRF(rD >> 2, GET_CRF(rA >> 2)); return 0; }
        if (xo == 150) return 0;
        unsigned a = GET_CRB(rA), b = GET_CRB(rB), r;
        switch (xo) {
        case 257: r = a & b; break;
        case 129: r = a & !b; break;
        case 289: r = !(a ^ b); break;
        case 225: r = !(a & b); break;
        case 33: r = !(a | b); break;
        case 449: r = a | b; break;
        case 417: r = a | !b; break;
        case 193: r = a ^ b; break;
        default: rt_illegal(pc, w); return 1;
        }
        SET_CRB(rD, r & 1);
        return 0; }
    case 14: C.r[rD] = IRA0(rA) + uimm; return 0;
    case 15: C.r[rD] = IRA0(rA) + (uimm << 16); return 0;
    case 12: case 13: { uint32_t a = C.r[rA], r = a + uimm; SET_CA(r < a); C.r[rD] = r; if (op == 13) SET_CR0(r); return 0; }
    case 8: { uint32_t a = C.r[rA]; uint64_t t = (uint64_t)(uint32_t)~a + uimm + 1; SET_CA(t >> 32); C.r[rD] = (uint32_t)t; return 0; }
    case 7: C.r[rD] = (uint32_t)((int32_t)C.r[rA] * simm); return 0;
    case 11: CMP_S(rD >> 2, (int32_t)C.r[rA], simm); return 0;
    case 10: CMP_U(rD >> 2, C.r[rA], imm); return 0;
    case 24: C.r[rA] = C.r[rS] | imm; return 0;
    case 25: C.r[rA] = C.r[rS] | (imm << 16); return 0;
    case 26: C.r[rA] = C.r[rS] ^ imm; return 0;
    case 27: C.r[rA] = C.r[rS] ^ (imm << 16); return 0;
    case 28: C.r[rA] = C.r[rS] & imm; SET_CR0(C.r[rA]); return 0;
    case 29: C.r[rA] = C.r[rS] & (imm << 16); SET_CR0(C.r[rA]); return 0;
    case 3: TRAP_IF(rD, C.r[rA], uimm, pc); return 0;
    case 20: case 21: case 23: {
        uint32_t sh = rB, mb = rC, me = (w >> 1) & 31, m = i_mask32(mb, me);
        if (op == 21) C.r[rA] = (sh ? ROTL(C.r[rS], sh) : C.r[rS]) & m;
        else if (op == 20) C.r[rA] = (ROTL(C.r[rS], sh) & m) | (C.r[rA] & ~m);
        else C.r[rA] = ROTL(C.r[rS], C.r[rB] & 31) & m;
        if (rc) SET_CR0(C.r[rA]);
        return 0; }
    case 32: case 34: case 40: case 42: {
        uint32_t ea = (rA == 0 && simm < 0) ? COMMPAGE_EA(uimm) : IRA0(rA) + uimm;
        C.r[rD] = op == 32 ? L32(ea) : op == 34 ? L8(ea) : op == 40 ? L16(ea) : (uint32_t)(int32_t)(int16_t)L16(ea);
        return 0; }
    case 33: case 35: case 41: case 43: {
        uint32_t ea = C.r[rA] + uimm;
        C.r[rD] = op == 33 ? L32(ea) : op == 35 ? L8(ea) : op == 41 ? L16(ea) : (uint32_t)(int32_t)(int16_t)L16(ea);
        C.r[rA] = ea;
        return 0; }
    case 36: S32(IRA0(rA) + uimm, C.r[rS]); return 0;
    case 38: S8(IRA0(rA) + uimm, C.r[rS]); return 0;
    case 44: S16(IRA0(rA) + uimm, C.r[rS]); return 0;
    case 37: case 39: case 45: {
        uint32_t ea = C.r[rA] + uimm;
        if (op == 37 && rA == 1 && rS == 1) SP_PUSH(ea, pc);
        if (op == 37) S32(ea, C.r[rS]); else if (op == 39) S8(ea, C.r[rS]); else S16(ea, C.r[rS]);
        C.r[rA] = ea;
        return 0; }
    case 46: { uint32_t ea = IRA0(rA) + uimm; for (uint32_t k = rD; k < 32; k++, ea += 4) C.r[k] = L32(ea); return 0; }
    case 47: { uint32_t ea = IRA0(rA) + uimm; for (uint32_t k = rS; k < 32; k++, ea += 4) S32(ea, C.r[k]); return 0; }
    case 48: case 49: { uint32_t ea = (op == 49 ? C.r[rA] : IRA0(rA)) + uimm; C.f[rD].d = (double)LF32(ea); if (op == 49) C.r[rA] = ea; return 0; }
    case 50: case 51: { uint32_t ea = (op == 51 ? C.r[rA] : IRA0(rA)) + uimm; C.f[rD].u = L64(ea); if (op == 51) C.r[rA] = ea; return 0; }
    case 52: case 53: { uint32_t ea = (op == 53 ? C.r[rA] : IRA0(rA)) + uimm; SF32(ea, (float)C.f[rS].d); if (op == 53) C.r[rA] = ea; return 0; }
    case 54: case 55: { uint32_t ea = (op == 55 ? C.r[rA] : IRA0(rA)) + uimm; S64(ea, C.f[rS].u); if (op == 55) C.r[rA] = ea; return 0; }
    case 59: case 63: return interp_fp(pc, w, op);
    case 4: rt_altivec(pc, w);
    case 31: return interp_31(pc, w);
    }
    rt_illegal(pc, w);
    return 1;
}

/* ------------------------------------------------------------------ where control goes next */
/* A guest address that runs natively: a translated function (directly, or through CFM's load-address mapping),
 * the commpage or a host call. Cached per target, validated by the first code word there (code can be unloaded
 * and the memory reused) and a check word, so racing threads at worst miss the cache. */
static void (*interp_native_fn(uint32_t t))(void);
struct interp_nc { uint32_t addr, w0, fn, check; };
static struct interp_nc interp_ncache[4096];
#define NC_NONE 1u		/* "no translation": fn value 1 */

static int interp_forced(uint32_t t) {
    if (!interp_force_mod) return 0;
    uint32_t h = t * 2654435761u;
    return (h >> 7) % interp_force_mod == 0;
}

static void (*interp_native_fn(uint32_t t))(void) {
    if (interp_forced(t)) return 0;
    void (*fn)(void) = lookup(t);
    if (fn) return fn;
    if (t >= HOSTCALL_BASE) return 0;	/* commpage / hostcall: rt_call handles them (interp_is_native) */
    uint32_t w0 = L32(t);
    struct interp_nc *e = &interp_ncache[(t >> 2) & 4095];
    struct interp_nc v = *e;
    uint32_t gen = xlat_gen;
    if (v.addr == t && v.w0 == w0 && v.check == (v.addr ^ v.w0 ^ v.fn ^ 0x5a17c3e1u ^ gen))
        return v.fn == NC_NONE ? 0 : (void (*)(void))(uintptr_t)v.fn;
    uint32_t tt = rt_cfm_redirect(t);
    fn = tt ? lookup(tt) : 0;
#ifdef RT_XLAT
    if (!fn) fn = rt_xlat_find(t);
#endif
    v.addr = t; v.w0 = w0; v.fn = fn ? (uint32_t)(uintptr_t)fn : NC_NONE; v.check = v.addr ^ v.w0 ^ v.fn ^ 0x5a17c3e1u ^ gen;
    *e = v;
    return fn;
}
static inline int interp_is_native(uint32_t t) {
    return t >= HOSTCALL_BASE || interp_native_fn(t) != 0;
}

/* ------------------------------------------------------------------ profile: what ran interpreted */
static uint32_t interp_seen[8192];
static unsigned interp_nseen, interp_logged;
uint32_t rt_interp_count;		/* functions entered interpreted this run */
static void interp_note_entry(uint32_t pc) {
    uint32_t h = (pc >> 2) * 2654435761u;
    for (unsigned i = 0; i < 16; i++) {
        uint32_t *s = &interp_seen[(h + i) & 8191];
        if (*s == pc) return;
        if (!*s) {
            if (!__sync_bool_compare_and_swap(s, 0, pc)) { if (*s == pc) return; continue; }
            __sync_fetch_and_add(&interp_nseen, 1);
            __sync_fetch_and_add(&rt_interp_count, 1);
            if (interp_logged < 64) {
                interp_logged++;
                rt_log("[ppcx] running untranslated code at %08x (lr %08x) in the interpreter\n", pc, C.lr);
            }
#ifdef RT_XLAT
            rt_xlat_note(pc);
#endif
            return;
        }
    }
}

/* ------------------------------------------------------------------ the interpreter loop */
static inline int bc_taken(uint32_t bo, uint32_t bi) {
    int ok = 1;
    if (!(bo & 0x04)) { --C.ctr; ok = (bo & 0x02) ? C.ctr == 0 : C.ctr != 0; }
    if (!(bo & 0x10)) ok = ok && (GET_CRB(bi) == ((bo >> 3) & 1u));
    return ok;
}
static uint32_t interp_sj[4], interp_lj[4];	/* setjmp / longjmp family entry points (as translate.py jmp_family) */
static int interp_near_jmp(uint32_t pc) {
    for (int i = 0; i < 4; i++) if ((interp_sj[i] && pc - interp_sj[i] < 0x200) || (interp_lj[i] && pc - interp_lj[i] < 0x200)) return 1;
    return 0;
}
static int interp_is_sj(uint32_t t) { for (int i = 0; i < 4; i++) if (interp_sj[i] && t == interp_sj[i]) return 1; return 0; }
static int interp_is_lj(uint32_t t) { for (int i = 0; i < 4; i++) if (interp_lj[i] && t == interp_lj[i]) return 1; return 0; }
/* Where a call really goes: symbol stubs (mflr/bcl/mflr/addis/mtlr/lwz/mtctr/bctr) and CFM cross-TOC glue
 * (lwz r12; stw r2; lwz r0,0(r12); lwz r2,4(r12); mtctr r0; bctr) dry-run on a copy of the registers: loads read
 * memory, stores are skipped, nothing else is touched. Returns t itself when it is not such a sequence. */
static uint32_t interp_stub_target(uint32_t t) {
    uint32_t r[32], lr = C.lr, ctr = C.ctr, pc = t;
    __builtin_memcpy(r, C.r, sizeof r);
    for (int n = 0; n < 12; n++, pc += 4) {
        uint32_t w = L32(pc), op = w >> 26, rD = (w >> 21) & 31, rA = (w >> 16) & 31;
        int32_t simm = (int16_t)(w & 0xFFFF);
        uint32_t a0 = rA ? r[rA] : 0;
        switch (op) {
        case 14: r[rD] = a0 + (uint32_t)simm; continue;
        case 15: r[rD] = a0 + ((w & 0xFFFF) << 16); continue;
        case 32: r[rD] = L32(a0 + (uint32_t)simm); continue;
        case 33: r[rA] += (uint32_t)simm; r[rD] = L32(r[rA]); continue;
        case 36: continue;				/* stw: skipped */
        case 16: if (w == 0x429f0005u) { lr = pc + 4; continue; } return t;	/* bcl 20,31,$+4 */
        case 18: if (w & 1) return t; return ((w & 2) ? 0u : pc) + (uint32_t)((int32_t)(w << 6) >> 6 & ~3);
        case 19: if (w == 0x4e800420u) return ctr & ~3u; return t;	/* bctr */
        case 31: {
            uint32_t xo = (w >> 1) & 0x3FF, spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5);
            if (xo == 339 && spr == 8) { r[rD] = lr; continue; }
            if (xo == 467 && spr == 8) { lr = r[rD]; continue; }
            if (xo == 467 && spr == 9) { ctr = r[rD]; continue; }
            if (xo == 444 && !(w & 1)) { r[rA] = r[rD] | r[(w >> 11) & 31]; continue; }
            return t; }
        default: return t;
        }
    }
    return t;
}
/* a call, as translate.py's call(): setjmp anchors a host setjmp in this frame, longjmp goes back to it */
static __attribute__((noinline)) int interp_call(uint32_t t, uint32_t nxt, uint32_t pc) {
    if ((interp_sj[0] | interp_lj[0]) && t < HOSTCALL_BASE && !interp_near_jmp(pc)) {	/* returns 0, 1 = unwinding, 2 = a setjmp is anchored here */	/* a host call (dyld's functions) has no code to read */
        /* what t really calls, cached by target and its first word (stubs are rebound in place: CFM glue) */
        static struct { uint32_t t, w0, rt; } sc[1024];
        uint32_t w0 = L32(t), h = (t >> 2) & 1023, rt;
        if (sc[h].t == t && sc[h].w0 == w0) rt = sc[h].rt;
        else { rt = interp_stub_target(t); sc[h].t = 0; sc[h].w0 = w0; sc[h].rt = rt; sc[h].t = t; }
        if (interp_is_sj(rt)) {
            if (_setjmp(*rt_jmpslot(C.r[3])) == 0) { rt_call(t); if (C.ret != nxt && rt_badret(nxt)) return 1; }
            else C.ret = nxt;
            return 2;
        }
        if (interp_is_lj(rt)) {
            uint32_t jb = C.r[3];
            rt_call(t);
            rt_try_longjmp(jb);
            if (C.ret != nxt && rt_badret(nxt)) return 1;
            return 0;
        }
    }
    rt_call(t);
    if (__builtin_expect(C.ret != nxt, 0) && rt_badret(nxt)) return 1;
    return 0;
}
#define I_CALL(t, nxt) do { int _r = interp_call((t) & ~3u, (nxt), pc); if (_r) { if (_r == 1) return; anchored = 1; } } while (0)
/* a branch: to code with a translation it is a tail call (as translate.py's edge()), otherwise keep interpreting. The tail call is made by the
 * loop in rt_call, after this frame is gone (Dec 23): a loop with a switch, its cases translated one by one while it runs, went from the
 * interpreter into a case and back 7,000 times, each time one host frame deeper -> "native stack overflow" (Sherlock's indexer, IE's
 * image threads). A frame that holds a setjmp has to stay: there it is a call, as before. */
#define I_JUMP(t) do { uint32_t _t = (t); if (interp_is_native(_t)) { if (anchored) rt_call(_t); else C.tail_pc = _t; return; } pc = _t; goto next; } while (0)
/* bctr to the address in LR is a return (CFM glue: mtctr r0 after mflr), as rt_cfm_glue treats it */
#define I_JUMP_CTR(t) do { uint32_t _c = (t); if (_c == (C.lr & ~3u)) { C.ret = C.lr; return; } I_JUMP(_c); } while (0)

static void interp_run(uint32_t pc) {
    int anchored = 0;
    interp_note_entry(pc);
    for (;;) {
    next:;
        uint32_t w = L32(pc), op = w >> 26, nxt = pc + 4;
        if (__builtin_expect(interp_trace, 0) && interp_trace-- > 0) rt_log("[trace] %08x %08x r1 %08x r3 %08x lr %08x ctr %08x cr %08x\n", pc, w, C.r[1], C.r[3], C.lr, C.ctr, C.cr);
        switch (op) {
        case 18: {	/* b / bl */
            uint32_t t = (((w & 2) ? 0u : pc) + (uint32_t)((int32_t)(w << 6) >> 6 & ~3)) ;
            if (w & 1) { C.lr = nxt; if (t != nxt) I_CALL(t, nxt); pc = nxt; continue; }
            I_JUMP(t); }
        case 16: {	/* bc */
            uint32_t bo = (w >> 21) & 31, bi = (w >> 16) & 31;
            uint32_t t = ((w & 2) ? 0u : pc) + (uint32_t)(int32_t)(int16_t)(w & 0xFFFC);
            int taken = bc_taken(bo, bi);
            if (w & 1) { C.lr = nxt; if (taken && t != nxt) I_CALL(t, nxt); pc = nxt; continue; }
            if (taken) I_JUMP(t);
            pc = nxt; continue; }
        case 17:	/* sc */
            pc = rt_sc(pc) ? pc + 8 : nxt;
            continue;
        case 19: {
            uint32_t xo = (w >> 1) & 0x3FF;
            if (xo == 16 || xo == 528) {
                uint32_t bo = (w >> 21) & 31, bi = (w >> 16) & 31;
                int taken = bc_taken(bo, bi);
                if (xo == 16) {	/* bclr */
                    if (w & 1) { if (taken) { uint32_t t = C.lr; C.lr = nxt; I_CALL(t, nxt); } pc = nxt; continue; }
                    if (taken) { C.ret = C.lr; return; }
                    pc = nxt; continue;
                }
                /* bcctr */
                if (w & 1) { if (taken) { C.lr = nxt; I_CALL(C.ctr, nxt); } pc = nxt; continue; }
                if (taken) I_JUMP_CTR(C.ctr & ~3u);
                pc = nxt; continue;
            }
            break; }
        case 3: case 31:
            if ((op == 3 || ((w >> 1) & 0x3FF) == 4) && ((w >> 21) & 31) == 31) {	/* trap always: ends the function */
                rt_interp_op(pc, w);
                return;
            }
            break;
        }
        if (rt_interp_op(pc, w)) return;
        pc = nxt;
    }
}

/* interpret from pc until the function returns, tail calls included */
void rt_interp(uint32_t pc) {
    interp_run(pc);
    while (C.tail_pc) { uint32_t t = C.tail_pc; C.tail_pc = 0; rt_call(t); }
}

/* ------------------------------------------------------------------ hooks for the runtime */
static int interp_atoi(const char *p) { int v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); return v; }
static void interp_init(int argc, char **argv) {
#ifdef TINYLIBC
    extern int access(const char *, int);
#endif
    static const char *sjn[] = {"_setjmp", "__setjmp", "_sigsetjmp"}, *ljn[] = {"_longjmp", "__longjmp", "_siglongjmp"};
    for (int i = 0, n = 0; i < 3; i++) { uint32_t a = find_export(sjn[i]); if (a) interp_sj[n++] = a; }
    for (int i = 0, n = 0; i < 3; i++) { uint32_t a = find_export(ljn[i]); if (a) interp_lj[n++] = a; }
    if (access("/etc/ppcx.off", 0) == 0) { rt_interp_disabled = 1; rt_log("[ppcx] /etc/ppcx.off: interpreter disabled\n"); }
    const char *tr = getenv("CHEETAH_INTERP_TRACE");
    if (tr && *tr) interp_trace = interp_atoi(tr);
    const char *f = getenv("CHEETAH_INTERP_FORCE");
    if (f && *f) { interp_force_mod = (uint32_t)interp_atoi(f); rt_log("[ppcx] test mode: interpreting 1/%u of translated functions\n", interp_force_mod); }
#ifdef RT_XLAT
    xlat_init(argc, argv);
#else
    (void)argc; (void)argv;
#endif
}
void rt_ppcx_exit(void) {
#ifdef RT_XLAT
    rt_xlat_exit();
#endif
}

#ifdef RT_XLAT
#include "rt_xlat.c"
#endif
