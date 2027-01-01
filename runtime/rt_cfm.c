/* CFM / PEF support for translated programs.
 *
 * A CFM application runs inside LaunchCFMApp: the real Code Fragment Manager (translated CarbonCore) maps each
 * PEF container (the app, CFMSupport/CarbonLib, the app's private libraries) wherever it likes, relocates the
 * data sections and resolves imports itself. tools/recomp/translate_cfm.py translated every container's code
 * section at a fixed address T (its bytes sit in the image at T) and listed them in pef_table.h. PEF code is
 * position independent, so a call into CFM's copy at B+x runs the translation of T+x.
 *
 * rt_cfm_redirect(addr): addr has no translation. If it lies in a PEF code section CFM loaded, return T+x.
 * B is found by content: the words at addr are searched for in each container's T copy, and a candidate B is
 * accepted when 64 words sampled across [B, B+size) equal the T copy (reads are fault-safe).
 *
 * rt_cfm_glue(addr): small run-time generated stubs (CFM<->Mach-O glue made by NewXXXUPP / CFM bridges, branch
 * islands) are not translatable ahead of time: interpret straight-line code ending in bctr/b/blr.
 */
#include "rt.h"
#include <string.h>

void rt_log(const char *fmt, ...);

struct rt_pef { uint32_t base, size; const char *name; };
#ifdef RT_TX
#define PEF_TABLE rt_prog.pef
#define NPEF rt_prog.npef
#define NPEF_MAX 512	/* link.c checks it */
#elif __has_include("pef_table.h")
#include "pef_table.h"          /* static const struct rt_pef PEF_TABLE[] = {...}; */
#define NPEF (sizeof(PEF_TABLE) / sizeof(PEF_TABLE[0]))
#else
static const struct rt_pef PEF_TABLE[1] = {{0, 0, 0}};
#define NPEF 0
#endif
#ifndef NPEF_MAX
#define NPEF_MAX (NPEF ? NPEF : 1)
#endif

/* where CFM loaded each container (B), 0 = nowhere yet. Several: a program may load the same one again somewhere else, as iTunes does with
 * its MP3 encoder (once for the Preferences window, once to convert): only the first address was known, the second copy was interpreted
 * and converting took as long as playing (Dec 23). The latest is at [0]. */
#define NAT 4
static uint32_t loaded_at[NPEF_MAX][NAT];
static uint32_t load_base(unsigned k, uint32_t a) {	/* the B that a lies in, or 0 */
    for (int j = 0; j < NAT; j++) { uint32_t B = loaded_at[k][j]; if (B && a >= B && a - B < PEF_TABLE[k].size) return B; }
    return 0;
}

/* fault-safe 32-bit read; returns 0 on success */
static int probe32(uint32_t a, uint32_t *out) {
    jmp_buf pj;
    if (_setjmp(pj)) return -1;	/* the handler has cleared C.probe_jmp */
    C.probe_jmp = &pj; __asm__ volatile ("" ::: "memory");
    uint32_t v = L32(a); __asm__ volatile ("" ::: "memory");
    C.probe_jmp = 0;
    *out = v;
    return 0;
}

/* Sample ~64 words across [B, B+size) against the translated copy. A few differing words are tolerated (code the
 * loader or a patch changed in memory); an unreadable page is not. Failures are logged once per container. */
static uint8_t verify_logged[NPEF_MAX];
static int verify(unsigned k, uint32_t B) {
    const struct rt_pef *p = &PEF_TABLE[k];
    uint32_t step = (p->size / 64) & ~3u;
    if (!step) step = 4;
    unsigned n = 0, bad = 0, faults = 0;
    uint32_t first_o = 0, first_m = 0, first_t = 0;
    for (uint32_t o = 0; o + 4 <= p->size; o += step) {
        uint32_t v;
        n++;
        if (probe32(B + o, &v)) { faults++; if (!first_o) first_o = o; break; }	/* one is enough: each costs a signal */
        if (v != L32(p->base + o)) { if (!bad) { first_o = o; first_m = v; first_t = L32(p->base + o); } bad++; }
    }
    int ok = !faults && bad * 16 <= n;	/* at least ~94% equal */
    if (!ok || bad) {
        if (!verify_logged[k]++)
            rt_log("[cfm] %s candidate at %08x: %u/%u sampled words differ, %u unreadable (first at +%x: memory %08x, "
                   "translation %08x)%s\n", p->name, B, bad, n, faults, first_o, first_m, first_t, ok ? " -- accepted" : "");
    }
    return ok;
}

/* the target t of a computed jump in the translated function at entry (tools/recomp/selfjump.py), as an address of the
 * translated copy: CFM loaded the container elsewhere and its jump tables hold those addresses. Anything else: t */
uint32_t rt_same(uint32_t t, uint32_t entry) {
    static uint16_t at[64]; unsigned h = (entry >> 4) & 63, k = at[h];
    if (!NPEF) return t;
    if (k >= NPEF || entry < PEF_TABLE[k].base || entry - PEF_TABLE[k].base >= PEF_TABLE[k].size) {
        for (k = 0; k < NPEF; k++) if (entry >= PEF_TABLE[k].base && entry - PEF_TABLE[k].base < PEF_TABLE[k].size) break;
        if (k == NPEF) return t; at[h] = (uint16_t)k;
    }
    uint32_t B = load_base(k, t); if (!B) return t;
    uint32_t to = PEF_TABLE[k].base + (t - B); return L32(t) == L32(to) ? to : t;
}
/* Exceptions of Metrowerks C++ (Internet Explorer, most CFM applications): its library keeps a table of 32 code fragments, 28 bytes each:
 * +0/+4 the list of its functions, +8/+12 where its code begins and ends, +16 data, +20 TOC, and finds the function of every return address
 * on the stack in it. The table holds the addresses CFM loaded the code at, the return addresses are the translated copy's: no throw
 * ever found its catch, and the program quit ("unexpectedly quit" on eBay, Dec 22). Called at the start of that search
 * (tools/recomp/mwcatch.py puts it there): the table gets the translated addresses, so where to resume comes out as one of those too. */
static uint32_t eh_tables[64]; static int eh_ntables;
void rt_eh_frags(uint32_t table) {
    int known = 0; for (int i = 0; i < eh_ntables; i++) if (eh_tables[i] == table) known = 1;
    if (!known && eh_ntables < 64) eh_tables[eh_ntables++] = table;
    for (int i = 0; i < 32; i++) {
        uint32_t f = table + 28u * (uint32_t)i, a = L32(f + 8), z = L32(f + 12); if (!a || z <= a) continue;
        for (unsigned k = 0; k < NPEF; k++) {
            uint32_t B = load_base(k, a); if (!B || B == PEF_TABLE[k].base) continue;
            S32(f + 8, a - B + PEF_TABLE[k].base); S32(f + 12, z - B + PEF_TABLE[k].base);
            rt_log("[eh] exception table of %s: %08x-%08x is %08x here\n", PEF_TABLE[k].name, a, z, a - B + PEF_TABLE[k].base); break;
        }
    }
}
/* the later library keeps the entries in blocks of 32, the next block's address after them (StuffIt Expander and its engines, Dec 23) */
void rt_eh_frag_list(uint32_t head) {
    uint32_t b = L32(head);
    for (int n = 0; b && n < 64; n++) { rt_eh_frags(b); b = L32(b + 896u); }
}
/* the function (its first address) the exception table has around pc; 0: none */
uint32_t rt_eh_func(uint32_t pc) {
    for (int t = 0; t < eh_ntables; t++) for (int i = 0; i < 32; i++) {
        uint32_t f = eh_tables[t] + 28u * (uint32_t)i, a = L32(f + 8); if (!a || pc < a || pc >= L32(f + 12)) continue;
        uint32_t s = L32(f), lo = 0, hi = (L32(f + 4) - s) / 12, o = pc - a;	/* sorted: offset, size (top bit: a flag), what to do */
        while (lo < hi) { uint32_t m = (lo + hi) / 2, e = s + 12 * m, b = L32(e); if (o < b) hi = m; else if (o >= b + (L32(e + 4) & 0x7fffffffu)) lo = m + 1; else return a + b; }
        return 0;
    }
    return 0;
}
/* Which eight instructions in a row occur anywhere in the translated containers: two bits per hash, 8 MB. An app that somebody added has thousands of
 * functions that are in none of them, and each one cost a search through all 4.5 million words. Made once, by the first app that needs it */
#define CFM_BITS 26
#define CFM_M 0x9E3779B1u
#define CFM_M8 (CFM_M2 * CFM_M2 * CFM_M2 * CFM_M2)
#define CFM_M2 (CFM_M * CFM_M)
static uint32_t *cfm_bits; static volatile int cfm_bits_state; static volatile unsigned cfm_searches;
static inline uint32_t cfm_bit1(uint32_t h) { h ^= h >> 15; h *= 0x85EBCA6Bu; return (h ^ h >> 13) >> (32 - CFM_BITS); }
static inline uint32_t cfm_bit2(uint32_t h) { h ^= h >> 13; h *= 0xC2B2AE35u; return (h ^ h >> 16) >> (32 - CFM_BITS); }
static void cfm_bits_make(void) {
    if (!__sync_bool_compare_and_swap(&cfm_bits_state, 0, 1)) return;	/* another thread makes it: search the long way meanwhile */
    uint32_t *m = mmap(0, 1u << (CFM_BITS - 3), 3, 0x1002 /* MAP_ANON|MAP_PRIVATE */, -1, 0), n = 0;
    if (m == (uint32_t *)-1) return;
    for (unsigned k = 0; k < NPEF; k++) {
        const struct rt_pef *p = &PEF_TABLE[k]; if (p->size < 32) continue;
        uint32_t h = 0;
        for (uint32_t o = 0; o < 28; o += 4) h = h * CFM_M + L32(p->base + o);
        for (uint32_t o = 0; o + 32 <= p->size; o += 4, n++) {	/* h: the eight words at o */
            h = h * CFM_M + L32(p->base + o + 28) - (o ? L32(p->base + o - 4) * CFM_M8 : 0);
            uint32_t b = cfm_bit1(h), c = cfm_bit2(h);
            m[b >> 5] |= 1u << (b & 31); m[c >> 5] |= 1u << (c & 31);
        }
    }
    cfm_bits = m; __sync_synchronize(); cfm_bits_state = 2;
    rt_log("[cfm] list of the %u known places made\n", n);
}
static int cfm_maybe(const uint32_t w[8]) {	/* 0: these eight words are nowhere in the containers */
    if (cfm_bits_state == 0 && ++cfm_searches > 16) cfm_bits_make();
    if (cfm_bits_state != 2) return 1;
    uint32_t h = 0; for (int i = 0; i < 8; i++) h = h * CFM_M + w[i];
    uint32_t b = cfm_bit1(h), c = cfm_bit2(h);
    return (cfm_bits[b >> 5] >> (b & 31) & 1) && (cfm_bits[c >> 5] >> (c & 31) & 1);
}
uint32_t rt_cfm_redirect(uint32_t addr) {
    if (!NPEF || (addr & 3)) return 0;
    for (unsigned k = 0; k < NPEF; k++) {
        uint32_t B = load_base(k, addr);
        if (B) {
            /* the container may have been unloaded and its memory reused for other code (boot 40: iTunes freed a
             * resource container, the heap put the iPod plug-in there, and its calls ran iTunes' DSP code): only
             * trust the remembered address while the words there still match the translated copy */
            uint32_t t = PEF_TABLE[k].base + (addr - B), v0, v1;
            if (!probe32(addr, &v0) && !probe32(addr + 4, &v1) && v0 == L32(t) && v1 == L32(t + 4)) return t;
            rt_log("[cfm] %s no longer at %08x (memory reused at %08x); searching again\n", PEF_TABLE[k].name, B, addr);
            for (int j = 0; j < NAT; j++) if (loaded_at[k][j] == B) loaded_at[k][j] = 0;
            break;
        }
    }
    uint32_t w[8];
    for (int i = 0; i < 8; i++)
        if (probe32(addr + 4 * i, &w[i])) return 0;
    /* a zero word is never the start of PowerPC code; zero runs are everywhere in the translated containers, and
     * searching for them hung iTunes in a beachball for minutes (boot 30): fail fast so the caller's FATAL shows it */
    if (!w[0]) return 0;
    /* addresses already searched and not found (run-time glue, UPPs called per event or per control draw): a full
     * search compares ~4.5M words, ~10 ms on a 2011 MacBook, and iTunes took a minute to open (boot 33). Keyed by
     * address and its first two words, so code written there later is searched again. */
    static struct { uint32_t addr, w0, w1; } miss[2048];
    unsigned h = (addr >> 2) & 2047;
    if (miss[h].addr == addr && miss[h].w0 == w[0] && miss[h].w1 == w[1]) return 0;
    for (unsigned k = cfm_maybe(w) ? 0 : NPEF; k < NPEF; k++) {
        const struct rt_pef *p = &PEF_TABLE[k];
        if (p->size < 32) continue;
        for (uint32_t o = 0; o + 32 <= p->size; o += 4) {
            if (L32(p->base + o) != w[0]) continue;
            int i = 1;
            while (i < 8 && L32(p->base + o + 4 * i) == w[i]) i++;
            if (i < 8) continue;
            uint32_t B = addr - o;
            if (B == p->base || !verify(k, B)) continue;
            for (int j = NAT - 1; j > 0; j--) loaded_at[k][j] = loaded_at[k][j - 1];
            loaded_at[k][0] = B;
            rt_log("[cfm] %s code loaded at %08x (translated at %08x, %u bytes)\n", p->name, B, p->base, p->size);
            return p->base + o;
        }
    }
    miss[h].w0 = w[0]; miss[h].w1 = w[1]; miss[h].addr = addr;
    return 0;
}

/* A CFM app quitting by itself (exit from ExitToShell, no crash): log the guest call chain, each frame mapped to the
 * container and offset it lies in, so the caller of quit can be found (IE quit right after its splash, boot 24). */
void rt_cfm_exit_frames(int status) {
    if (!NPEF) return;
    rt_log("[cfm] exit(%d) from lr %08x; guest frames:\n", status, C.lr);
    uint32_t sp = C.r[1];
    for (int i = 0; i < 24 && sp && sp < 0xC0000000u; i++) {
        uint32_t lr, next;
        if (probe32(sp + 8, &lr) || probe32(sp, &next)) break;
        const char *in = "";
        uint32_t off = 0, t = 0;
        for (unsigned k = 0; k < NPEF; k++) {
            uint32_t B = load_base(k, lr);
            if (B) { in = PEF_TABLE[k].name; off = lr - B; t = PEF_TABLE[k].base + off; break; }
        }
        if (*in) rt_log("[cfm]   %08x  %s+%x (T %08x)\n", lr, in, off, t);
        else rt_log("[cfm]   %08x\n", lr);
        if (next <= sp) break;
        sp = next;
    }
}

/* --------------------------------------------------------------- glue interpreter */
static uint32_t spr_get(unsigned spr) {
    if (spr == 8) return C.lr;
    if (spr == 9) return C.ctr;
    if (spr == 1) return C.xer;
    if (spr == 256) return C.vrsave;
    return 0xdeadbeef;
}

/* Interpret at most 32 simple instructions starting at addr. Returns the address control transfers to (the
 * caller dispatches it as a tail call), or 0 if an instruction isn't supported (nothing is reported then; the
 * caller's FATAL prints the words). */
uint32_t rt_cfm_glue(uint32_t addr, uint32_t words_out[8]) {
    uint32_t pc = addr;
    for (int n = 0; n < 32; n++, pc += 4) {
        uint32_t in;
        if (probe32(pc, &in)) return 0;
        if (n < 8 && words_out) words_out[n] = in;
        unsigned op = in >> 26, rD = (in >> 21) & 31, rA = (in >> 16) & 31, rB = (in >> 11) & 31;
        int32_t simm = (int16_t)(in & 0xffff);
        uint32_t uimm = in & 0xffff;
        uint32_t a0 = rA ? C.r[rA] : 0;
        switch (op) {
        case 14: C.r[rD] = a0 + simm; continue;                               /* addi / li */
        case 15: C.r[rD] = a0 + ((uint32_t)uimm << 16); continue;            /* addis / lis */
        case 24: C.r[rA] = C.r[rD] | uimm; continue;                          /* ori (rS=rD field) */
        case 25: C.r[rA] = C.r[rD] | (uimm << 16); continue;                  /* oris */
        case 32: C.r[rD] = L32(a0 + simm); continue;                          /* lwz */
        case 33: C.r[rD] = L32(C.r[rA] + simm); C.r[rA] += simm; continue;    /* lwzu */
        case 36: S32(a0 + simm, C.r[rD]); continue;                           /* stw */
        case 37: S32(C.r[rA] + simm, C.r[rD]); C.r[rA] += simm; continue;     /* stwu */
        case 18: {                                                             /* b / ba / bl */
            int32_t li = (int32_t)(in << 6) >> 6 & ~3;
            uint32_t t = (in & 2) ? (uint32_t)li : pc + li;
            if (in & 1) return 0;                                              /* bl: not glue */
            return t;
        }
        case 19:
            if ((in & 0x7fe) == (528 << 1) && (in >> 21 & 0x14) == 0x14) { if (in & 1) return 0; return C.ctr & ~3u; }  /* bctr */
            if ((in & 0x7fe) == (16 << 1) && (in >> 21 & 0x14) == 0x14) { if (in & 1) return 0; return C.lr & ~3u; }    /* blr */
            return 0;
        case 31: {
            unsigned xo = (in >> 1) & 0x3ff;
            unsigned spr = ((in >> 16) & 31) | (((in >> 11) & 31) << 5);
            if (xo == 467) {                                                   /* mtspr */
                if (spr == 8) C.lr = C.r[rD]; else if (spr == 9) C.ctr = C.r[rD]; else return 0;
                continue;
            }
            if (xo == 339) { C.r[rD] = spr_get(spr); continue; }               /* mfspr */
            if (xo == 444 && !(in & 1)) { C.r[rA] = C.r[rD] | C.r[rB]; continue; }   /* or / mr */
            if (xo == 23) { C.r[rD] = L32(a0 + C.r[rB]); continue; }            /* lwzx */
            if (xo == 266 && !(in & 1)) { C.r[rD] = C.r[rA] + C.r[rB]; continue; }   /* add */
            return 0;
        }
        case 21: {                                                             /* rlwinm (no Rc) */
            if (in & 1) return 0;
            unsigned sh = rB, mb = (in >> 6) & 31, me = (in >> 1) & 31;
            uint32_t m = mb <= me ? ((0xffffffffu >> mb) & (0xffffffffu << (31 - me)))
                                  : ((0xffffffffu >> mb) | (0xffffffffu << (31 - me)));
            C.r[rA] = ROTL(C.r[rD], sh) & m;
            continue;
        }
        default:
            return 0;
        }
    }
    return 0;
}

#if !__has_include("pef_table.h") || !__has_include("ipod_plugin.c")	/* (the release has no iTunes: it comes without the ipod_ files) */
/* programs without CFM support have no iTunes iPod plug-in (runtime/ipod_plugin.c is linked into LaunchCFMApp) */
uint32_t rt_ipod_entry(int which) { (void)which; return (uint32_t)-1; }
#endif
