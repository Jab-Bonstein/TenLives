/* prog.c: a program with all it loads: memory, imports, and which functions there are. The rules (and their order, where it matters) are those of
 * translate.py; `tx plan` writes what comes out and the plans of the two are compared byte for byte. */
#include <stdio.h>
#include <pthread.h>
#include "tx.h"
#include "ppcinfo.h"
#define LINKED(w) ((w) & 1)
static inline s32 sx16(u32 v) { return (int16_t)v; }
enum { HOSTCALL = 0xFFFE0000u, MISSING_FIRST = 0x400 };

Lib *libs; u32 nlibs;
static struct { u32 lo, hi, k; } *ranges; static u32 nranges;
static int cmp_range(const void *a, const void *b) { const u32 *x = a, *y = b; return x[0] < y[0] ? -1 : x[0] > y[0]; }
void libs_index(void) { free(ranges); ranges = NULL; nranges = 0; u32 cap = 0; for (u32 k = 0; k < nlibs; k++) for (u32 i = 0; i < libs[k].im->nrng; i++) { __typeof__(*ranges) r = { libs[k].im->rng[2 * i], libs[k].im->rng[2 * i + 1], k }; PUSH(ranges, nranges, cap, r); } qsort(ranges, nranges, sizeof *ranges, cmp_range); }
Lib *lib_at(u32 a) { u32 lo = 0, hi = nranges; while (lo < hi) { u32 m = (lo + hi) / 2; if (ranges[m].lo <= a) lo = m + 1; else hi = m; } return lo && a < ranges[lo - 1].hi ? &libs[ranges[lo - 1].k] : NULL; }

/* ---- what is loaded ---- */
Prog *prog_new(const char *sysroot, const char *name) { Prog *P = xcalloc(1, sizeof *P); P->sysroot = sysroot; P->name = name; P->next_bundle = 0x60000000; return P; }
static void by_add(Prog *P, const char *name, u32 at) { __typeof__(*P->by) e = { name, at }; for (u32 k = 0; k < P->nby; k++) if (!strcmp(P->by[k].name, name)) { P->by[k].at = at; return; } PUSH(P->by, P->nby, P->bycap, e); }
void prog_add(Prog *P, Img *m) { PImg q = { .im = m }; PUSH(P->im, P->nim, P->imcap, q); by_add(P, m->load, P->nim - 1); }
static const u32 RESERVED[][2] = { { 0, 0x10000000 }, { 0x30000000, 0x48000000 }, { 0x58000000, 0x70000000 }, { 0x9F000000, 0 } };
static u32 free_slide(Prog *P, Img *m) {
    u32 lo = ~0u; for (u32 k = 0; k < m->nseg; k++) if (m->seg[k].vs && m->seg[k].vm < lo) lo = m->seg[k].vm;
    for (u32 to = 0x10000000; to < 0x9F000000; to += 0x100000) {
        s32 dummy = 0; (void)dummy; int64_t d = (int64_t)to - lo; int ok = 1;
        for (u32 k = 0; k < m->nseg && ok; k++) if (m->seg[k].vs) {
            int64_t a = m->seg[k].vm + d, b = a + m->seg[k].vs; if (b > 1ll << 32) ok = 0;
            for (int q = 0; q < 4 && ok; q++) { int64_t x = RESERVED[q][0], y = RESERVED[q][1] ? RESERVED[q][1] : 1ll << 32; if (a < y && x < b) ok = 0; }
            for (u32 i = 0; i < P->nim && ok; i++) if (P->im[i].im != m) for (u32 q = 0; q < P->im[i].im->nseg; q++) { Seg *s = &P->im[i].im->seg[q]; if (s->vs && a < (int64_t)s->vm + s->vs && s->vm < b) { ok = 0; break; } }
        }
        if (ok) return (u32)d;
    }
    die("%s: no room for %s", P->name, m->path);
}
u32 prog_load(Prog *P, const char *name, int exe) {
    for (u32 k = 0; k < P->nby; k++) if (!strcmp(P->by[k].name, name)) return P->by[k].at;
    Img *m = img_open(P->sysroot, name); if (!m) { by_add(P, name, ~0u); return ~0u; }
    name = m->load;
    if (m->filetype == 8 && m->nseg && !m->seg[0].vm) {
        u32 top = 0; for (u32 k = 0; k < m->nseg; k++) if (m->seg[k].vm + m->seg[k].vs > top) top = m->seg[k].vm + m->seg[k].vs;
        m = img_slid(m, P->next_bundle); P->next_bundle = (P->next_bundle + top + 0xFFFFF) & ~0xFFFFFu;
    } else if (m->nseg && !exe) {
        int clash = 0; for (u32 i = 0; i < P->nim && !clash; i++) for (u32 q = 0; q < P->im[i].im->nseg; q++) for (u32 k = 0; k < m->nseg; k++) { Seg *s = &P->im[i].im->seg[q], *t = &m->seg[k]; if (s->vs && t->vs && s->vm < (u64)t->vm + t->vs && t->vm < (u64)s->vm + s->vs) clash = 1; }
        if (clash) m = img_slid(m, free_slide(P, m));
    }
    u32 at = P->nim; by_add(P, name, at); if (m->install) by_add(P, m->install, at); PImg q = { .im = m }; PUSH(P->im, P->nim, P->imcap, q);
    u32 *dep = xmalloc((m->ndylib + 1) * 4); for (u32 k = 0; k < m->ndylib; k++) dep[k] = prog_load(P, m->dylib[k], 0);
    P->im[at].dep = dep; P->im[at].ndep = m->ndylib; return at;
}

/* ---- imports ---- */
typedef struct { u32 *val, *stamp, cap, now; } Global; static _Thread_local Global gl;	/* name -> the first image's value */
static int cmp_exp(Img *m, u32 name) { for (u32 k = 0; k < m->nexp; k++) if (m->sym[m->exp[k]].name == name) return (int)m->exp[k]; return -1; }
static int global(Prog *P, u32 name, u32 *v) { (void)P; if (name < gl.cap && gl.stamp[name] == gl.now) { *v = gl.val[name]; return 1; } return 0; }
static int lookup_in(Prog *P, u32 at, u32 name, int depth, u8 *seen, u32 *v) {
    if (at == ~0u || depth > 4 || seen[at]) return 0; seen[at] = 1; Img *m = P->im[at].im; int e = cmp_exp(m, name);
    if (e >= 0) {
        Sym *s = &m->sym[e]; if ((s->type & 0xE) != N_INDR) { *v = s->value; return 1; }
        const char *r = (const char *)m->d + m->stroff + s->value; u32 rn = name_id(r, strlen(r)); u8 *s2 = xcalloc(P->nim, 1); int ok = lookup_in(P, at, rn, depth + 1, s2, v); free(s2); return ok || global(P, rn, v);
    }
    for (u32 k = 0; k < P->im[at].ndep; k++) if (lookup_in(P, P->im[at].dep[k], name, depth + 1, seen, v)) return 1;
    return 0;
}
static u32 resolve(Prog *P, u32 at, u32 symi) {
    Img *m = P->im[at].im; if (symi >= m->nsym) die("%s: symbol number", m->path); Sym *s = &m->sym[symi]; u32 kind = s->type & 0xE, v; if (kind == N_SECT || kind == N_ABS) return s->value;
    u32 ord = s->desc >> 8;
    if (m->flags & 0x80 && ord >= 1 && ord <= P->im[at].ndep) { u8 *seen = xcalloc(P->nim, 1); int ok = lookup_in(P, P->im[at].dep[ord - 1], s->name, 0, seen, &v); free(seen); if (ok) return v; }
    if (global(P, s->name, &v)) return v;
    u32 k = 0; while (k < P->nmissing && P->missing[k] != s->name) k++; if (k == P->nmissing) PUSH(P->missing, P->nmissing, P->misscap, s->name);
    return HOSTCALL + 4 * (MISSING_FIRST + k);
}
static void w32(Prog *P, Span *sp, u32 n, u32 a, u32 v) {
    for (u32 k = 0; k < n; k++) if (a >= sp[k].vm && a - sp[k].vm < sp[k].size) {
        if (!sp[k].own) { sp[k].own = xcalloc(sp[k].size, 1); memcpy(sp[k].own, sp[k].p, sp[k].have); sp[k].p = sp[k].own; sp[k].have = sp[k].size; }
        wbe32(sp[k].own + (a - sp[k].vm), v); return; }
    die("%s: a relocation outside of the file at %08x", P->name, a);
}
static u32 span_r32(const Span *s, u32 o) { if (o + 4 <= s->have) return be32(s->p + o); u32 v = 0; for (u32 k = 0; k < 4; k++) v = v << 8 | (o + k < s->have ? s->p[o + k] : 0); return v; }
static int cmp_span(const void *a, const void *b) { const Span *x = a, *y = b; return x->vm < y->vm ? -1 : x->vm > y->vm; }
void prog_bind(Prog *P, const u32 *missing, u32 nmissing, int first) {
    u32 nn = name_count(); if (gl.cap < nn) { gl.val = xrealloc(gl.val, nn * 4); gl.stamp = xrealloc(gl.stamp, nn * 4); memset(gl.stamp + gl.cap, 0, (nn - gl.cap) * 4); gl.cap = nn; } gl.now++;
    for (u32 i = 0; i < P->nim; i++) { Img *m = P->im[i].im; for (u32 k = 0; k < m->nexp; k++) { Sym *s = &m->sym[m->exp[k]]; if ((s->type & 0xE) != N_INDR && gl.stamp[s->name] != gl.now) { gl.stamp[s->name] = gl.now; gl.val[s->name] = s->value; } } }
    P->nmissing = 0; for (u32 k = 0; k < nmissing; k++) PUSH(P->missing, P->nmissing, P->misscap, missing[k]);
    u32 total = 0;
    for (u32 i = 0; i < P->nim; i++) {
        PImg *q = &P->im[i]; Img *m = q->im; u32 n = 0, *v = NULL, cap = 0, ns = 0, *st = NULL, scap = 0; total += m->nseg; if (first && i) continue;	/* a library's own ones only: the memory of what it uses is not looked at */
        for (u32 x = 0; x < m->nsec; x++) {
            Sec *s = &m->sec[x]; u32 step = s->type == 8 ? s->r2 : 4; if ((s->type != 6 && s->type != 7 && s->type != 8) || !step) continue;
            for (u32 k = 0; k < s->size / step; k++) { if (s->r1 + k >= m->nind) die("%s: indirect symbols", m->path); u32 e = be32(m->ind + 4 * (s->r1 + k)); if (e >> 30) continue; u32 t = resolve(P, i, e); if (s->type == 8) { PUSH(st, ns, scap, s->addr + k * step); PUSH(st, ns, scap, t); } else PUSH(v, n, cap, t); }
        }
        for (u32 k = 0; k < m->next; k++) { u32 w1 = be32(m->ext + 8 * k + 4); if (be32(m->ext + 8 * k) >> 31) continue; if (!(w1 & 16) || (w1 >> 5 & 3) != 2 || w1 >> 7 & 1) continue; PUSH(v, n, cap, resolve(P, i, w1 >> 8)); }
        q->val = v; q->nval = n; q->stub = st; q->nstub = ns / 2;
        Lib *L = m->lib; PImg *o = !first && L && L->p && L->p != P ? &L->p->im[0] : NULL;	/* (first: a library itself, whose last version goes away) */
        q->shared = o && o->nstub == q->nstub && !memcmp(o->stub, q->stub, q->nstub * 8ull);
        q->same = o && o->nval == n && !memcmp(o->val, v, n * 4ull);
    }
    P->span = xcalloc(total + 1, sizeof(Span)); P->nspan = 0;
    for (u32 i = 0; i < P->nim; i++) {
        PImg *q = &P->im[i]; Img *m = q->im; Span *sp = xcalloc(m->nseg + 1, sizeof(Span)); u32 ns = 0; q->sp = sp;
        if (q->same) { Prog *L = m->lib->p; for (Span *s = L->im[0].sp; s->im; s++) { sp[ns] = *s; sp[ns].own = NULL; sp[ns].img = i; P->span[P->nspan++] = sp[ns++]; } continue; }
        for (u32 k = 0; k < m->nseg; k++) { Seg *s = &m->seg[k]; if (!s->vs) continue; sp[ns++] = (Span){ .vm = s->vm, .size = s->vs > s->fs ? s->vs : s->fs, .have = s->fs, .p = m->d + s->off, .im = m, .seg = k, .img = i }; }
        const u32 *v = q->val; if (first && i) { for (u32 k = 0; k < ns; k++) P->span[P->nspan++] = sp[k]; continue; }
        for (u32 x = 0; x < m->nsec; x++) { Sec *s = &m->sec[x]; if (s->type != 6 && s->type != 7) continue; for (u32 k = 0; k < s->size / 4; k++) { u32 e = be32(m->ind + 4 * (s->r1 + k)); if (e >> 30) continue; w32(P, sp, ns, s->addr + 4 * k, *v++); } }
        for (u32 k = 0; k < m->next; k++) { u32 a = be32(m->ext + 8 * k), w1 = be32(m->ext + 8 * k + 4); if (a >> 31) continue; if (!(w1 & 16) || (w1 >> 5 & 3) != 2 || w1 >> 7 & 1) continue; a += m->base; u32 t = *v++, c = 0; for (u32 j = 0; j < ns; j++) if (a >= sp[j].vm && a - sp[j].vm < sp[j].size - 3) c = span_r32(&sp[j], a - sp[j].vm); if (c == 0 || c == t) w32(P, sp, ns, a, t); }
        for (u32 x = 0; x < m->nsec; x++) if (!strcmp(m->sec[x].seg, "__DATA") && !strcmp(m->sec[x].name, "__dyld")) { if (m->sec[x].size >= 8) { w32(P, sp, ns, m->sec[x].addr, HOSTCALL); w32(P, sp, ns, m->sec[x].addr + 4, HOSTCALL + 4); } break; }
        for (u32 k = 0; k < ns; k++) P->span[P->nspan++] = sp[k];
    }
    qsort(P->span, P->nspan, sizeof(Span), cmp_span);
    for (u32 k = 1; k < P->nspan; k++) if (P->span[k].vm < (u64)P->span[k - 1].vm + P->span[k - 1].size) die("%s: segments overlap (%s, %s)", P->name, P->span[k - 1].im->path, P->span[k].im->path);
}
static Span *span_at(Prog *P, u32 a) {				/* the last one that begins at or before a */
    if (P->last < P->nspan && P->span[P->last].vm <= a && (P->last + 1 == P->nspan || P->span[P->last + 1].vm > a)) return &P->span[P->last];
    u32 lo = 0, hi = P->nspan; while (lo < hi) { u32 m = (lo + hi) / 2; if (P->span[m].vm <= a) lo = m + 1; else hi = m; } if (!lo) return NULL; P->last = lo - 1; return &P->span[lo - 1];
}
u32 prog_r32(Prog *P, u32 a, int *ok) { Span *s = span_at(P, a); if (!s || s->size < 4 || a - s->vm >= s->size - 3) { *ok = 0; return 0; } *ok = 1; return span_r32(s, a - s->vm); }
static inline u32 word(Prog *P, u32 a) { int ok; return prog_r32(P, a, &ok); }

/* ---- which code is translated here ---- */
static int cmp_2(const void *a, const void *b) { return cmp_u32(a, b); }
void prog_own(Prog *P, int all) {
    u32 cap = 0, n = 0, c2 = 0, n2 = 0;
    for (u32 i = 0; i < P->nim; i++) {
        PImg *q = &P->im[i]; Img *m = q->im; q->own = all ? !i : !q->shared;
        if (q->shared && !all) for (u32 k = 0; k < P->npatch; k++) for (u32 r = 0; r < m->nrng; r++) if (P->patch[2 * k] >= m->rng[2 * r] && P->patch[2 * k] < m->rng[2 * r + 1]) { q->own = 1; q->shared = 0; }
        for (u32 k = 0; k < m->nsec; k++) if (m->sec[k].code && m->sec[k].size) { PUSH(P->code, n, cap, m->sec[k].addr); PUSH(P->code, n, cap, m->sec[k].addr + m->sec[k].size); }
        if (q->own) for (u32 r = 0; r < 2 * m->nrng; r++) PUSH(P->own, n2, c2, m->rng[r]);
    }
    P->ncode = n / 2; P->nown = n2 / 2; if (P->ncode) qsort(P->code, P->ncode, 8, cmp_2); if (P->nown) qsort(P->own, P->nown, 8, cmp_2);
}
static inline int in(const u32 *v, u32 n, u32 a) { u32 lo = 0, hi = n; while (lo < hi) { u32 m = (lo + hi) / 2; if (v[2 * m] <= a) lo = m + 1; else hi = m; } return lo && a < v[2 * lo - 1]; }

/* ---- looking for functions ---- */
enum { C_NEW, C_OP, C_STOP, C_SC, C_B, C_BC, C_BCLR, C_BCCTR };	/* C_STOP: an instruction that never goes on */
typedef struct { u8 kind[16384]; u16 sr[16384]; u32 own[16384], mark[16384]; } WPage;
typedef struct { u32 *at, *val; u32 n, cap, c2; } Marks1;
typedef struct { u32 *mark, nmark, mcap, *end, nend, ecap; Marks1 reg[32]; } Marks;
struct Work {
    WPage *pg[65536]; u8 cmap[65536]; u32 epoch;
    u32 *run, nrun, runcap, *todo, ntodo, todocap, *bcl, nbcl, bclcap; Tab *tab; u32 ntab, tabcap; u32 *tv, ntv, tvcap;	/* of the function being looked at */
    u32 *par; u32 *call, ncall, callcap, *weak, nweak, weakcap; Marks *marks;	/* one for each span */
    u32 *th, thcap, nth;							/* bctr address -> P->tab */
};
static WPage *wpage(Prog *P, u32 a) { WPage **p = &P->w->pg[a >> 16]; if (!*p) *p = xcalloc(1, sizeof(WPage)); return *p; }
static u8 *flag(Prog *P, u32 a) { Flags **p = &P->fl[a >> 16]; if (!*p) *p = xcalloc(1, sizeof(Flags)); return &(*p)->fl[a >> 2 & 16383]; }
static inline int has(Prog *P, u32 a, int f) { Flags *p = P->fl[a >> 16]; return p && !(a & 3) && p->fl[a >> 2 & 16383] & f; }
static void code_map(Prog *P) {					/* 64 KB pieces: 0 no code, 1 all code, 2 look closer */
    u8 *m = P->w->cmap; for (u32 k = 0; k < P->ncode; k++) { u32 lo = P->code[2 * k], hi = P->code[2 * k + 1] - 1; for (u32 p = lo >> 16; p <= hi >> 16; p++) m[p] = (p << 16) >= lo && (p << 16 | 0xFFFF) <= hi && !m[p] ? 1 : 2; }
}
static inline int in_code(Prog *P, u32 a) { u8 m = P->w->cmap[a >> 16]; return m && !(a & 3) && (m == 1 || in(P->code, P->ncode, a)); }
static inline int owned(Prog *P, u32 a) { return in(P->own, P->nown, a); }

static int pic_reg_after(Prog *P, u32 bcl) {
    for (u32 k = 1; k < 9; k++) { int ok; u32 w = prog_r32(P, bcl + 4 * k, &ok); if (!ok) return -1; if ((w & 0xFC1FFFFF) == 0x7C0802A6) return w >> 21 & 31; if (w >> 26 == 16 || w >> 26 == 18 || w >> 26 == 19) return -1; }
    return -1;
}
static void gives(Marks *m, u32 r, u32 at, u32 v) { Marks1 *t = &m->reg[r]; if (t->n && t->at[t->n - 1] == at) return; if (t->n == t->cap) { t->cap = t->cap ? t->cap * 2 : 64; t->at = xrealloc(t->at, t->cap * 4); t->val = xrealloc(t->val, t->cap * 4); } t->at[t->n] = at; t->val[t->n++] = v; }
/* the places in a segment where a register gets the address of the code around it: translate.py pic_marks() */
static Marks *pic_marks(Prog *P, u32 s) {
    Marks *m = &P->w->marks[s]; if (m->mark) return m; Span *sp = &P->span[s]; u32 base = sp->vm;
    m->mark = xmalloc(256); m->mcap = 64;
    for (u32 o = 0; o + 4 <= sp->have; o += 4) { u32 w = be32(sp->p + o); if (w == 0x429F0005 || (w & 0xFC1FFFFF) == 0x7C0802A6 || (w & 0xFFE0FFFF) == 0x7D806378) PUSH(m->mark, m->nmark, m->mcap, base + o); }
    for (u32 i = 0; i < m->nmark; i++) {
        u32 p = m->mark[i], w = word(P, p);
        if (w == 0x429F0005) { int r = pic_reg_after(P, p); if (r >= 0) gives(m, (u32)r, p, p + 4); }
        else if ((w & 0xFC1FFFFF) == 0x7C0802A6) {
            u32 r = w >> 21 & 31;
            if (!r) { if ((int64_t)(i ? m->mark[i - 1] : base) < (int64_t)p - 48) PUSH(m->end, m->nend, m->ecap, p); }
            else for (u32 k = 1; k < 7; k++) { int ok; u32 q = prog_r32(P, p - 4 * k, &ok); if (!ok) break; if (q >> 26 == 18 && q & 1) { gives(m, r, p, p - 4 * k + 4); break; } if (q >> 26 == 16 || q >> 26 == 18 || q >> 26 == 19) break; }
        } else { u32 q = p; for (int k = 0; k < 12; k++) { int ok; if (prog_r32(P, q, &ok) == 0x7C0802A6) { gives(m, w >> 16 & 31, p, q); gives(m, 12, p, q); break; } q -= 4; } }
    }
    return m;
}
static u32 upto(const u32 *v, u32 n, u32 a) { u32 lo = 0, hi = n; while (lo < hi) { u32 m = (lo + hi) / 2; if (v[m] <= a) lo = m + 1; else hi = m; } return lo; }	/* how many are <= a */
typedef struct { u32 v[32], a[32][2]; u32 set; u8 na[32]; u32 aset; } Vals;	/* values of registers; a: the two operands of an add that gave it */
static void pic_before(Prog *P, u32 at, Vals *V) {
    int64_t p = (int64_t)at - 4, lo = (int64_t)at - 0x8000, seen = -1;
    while (p > lo && p >= 0) {
        Span *s = span_at(P, (u32)p); if (!s || p >= (int64_t)s->vm + s->size - 3) return; u32 base = s->vm; Marks *m = pic_marks(P, (u32)(s - P->span));
        u32 i = upto(m->mark, m->nmark, (u32)p); if (i && seen >= 0 && m->mark[i - 1] < seen - 48) return;
        u32 j = upto(m->end, m->nend, (u32)p); int64_t stop = j && m->end[j - 1] > lo ? m->end[j - 1] : j ? lo : lo > 0 ? lo : 0;
        for (u32 r = 0; r < 32; r++) { Marks1 *t = &m->reg[r]; if (!t->n || V->set >> r & 1) continue; u32 k = upto(t->at, t->n, (u32)p); if (k && (int64_t)t->at[k - 1] > stop) { V->v[r] = t->val[k - 1]; V->set |= 1u << r; } }
        if (stop >= base || (!i && base <= lo)) return;
        for (u32 k = 0; k < i; k++) if (word(P, m->mark[k]) == 0x7C0802A6) { seen = m->mark[k]; break; }
        p = (int64_t)base - 4;
    }
}
static int dest_reg(u32 w) {
    u32 op = w >> 26, d = w >> 21 & 31, a = w >> 16 & 31;
    if ((op >= 20 && op <= 29) && op != 22) return (int)a;
    if (op == 7 || op == 8 || (op >= 12 && op <= 15) || (op >= 32 && op <= 35) || (op >= 40 && op <= 43) || op == 46) return (int)d;
    if (op != 31) return -1;
    switch (w >> 1 & 0x3FF) {
    case 28: case 60: case 444: case 412: case 316: case 476: case 124: case 284: case 954: case 922: case 26: case 24: case 536: case 792: case 824: return (int)a;
    case 151: case 215: case 407: case 183: case 247: case 439: case 662: case 918: case 150: case 663: case 695: case 727: case 759: case 983: case 725: case 661:
    case 0: case 32: case 4: case 144: case 467: case 54: case 86: case 246: case 278: case 470: case 982: case 598: case 854: case 1014: return -1;
    }
    return (int)d;
}
/* the targets of a jump table that ends in mtctr / bctr at a (gcc 3.3 and earlier, position independent) */
static u32 jump_table(Prog *P, u32 a) {
    struct Work *W = P->w; Vals V; V.set = V.aset = 0; memset(V.na, 0, 32);
    for (u32 k = 0; k < W->nbcl; k++) { int r = pic_reg_after(P, W->bcl[k]); if (r >= 0) { V.v[r] = W->bcl[k] + 4; V.set |= 1u << r; } }
    pic_before(P, a, &V); u32 pv[32], ps = V.set; memcpy(pv, V.v, sizeof pv);
    u32 sw[16]; int n = 0; for (u32 k = 1; k <= 16; k++) { int ok; u32 w = prog_r32(P, a - 4 * k, &ok); if (!ok) break; sw[n++] = w; }
    int64_t bound = -1, lr = -1; int src = -1;
#define SET(r, val) do { V.v[r] = (val); V.set |= 1u << (r); } while (0)
#define UNSET(r) (V.set &= ~(1u << (r)))
#define KNOWN(r) (V.set >> (r) & 1)
    for (int q = n - 1; q >= 0; q--) {
        u32 w = sw[q], ad = a - 4 * (u32)(q + 1), op = w >> 26, d = w >> 21 & 31, ra = w >> 16 & 31, rb = w >> 11 & 31, xo = w >> 1 & 0x3FF;
        if (w == 0x429F0005) { lr = ad + 4; continue; }
        if ((w & 0xFC1FFFFF) == 0x7C0802A6) { if (lr >= 0) SET(d, (u32)lr); else if (ps >> d & 1) SET(d, pv[d]); else UNSET(d); continue; }
        if ((w & 0xFC1FFFFF) == 0x7C0803A6) { lr = -1; continue; }
        if (op == 10) bound = w & 0xFFFF;
        else if (op == 15 || op == 14) { if (ra && !KNOWN(ra)) UNSET(d); else SET(d, (ra ? V.v[ra] : 0) + (op == 15 ? w << 16 : (u32)sx16(w))); }
        else if (op == 24) { if (KNOWN(d)) SET(ra, V.v[d] | (w & 0xFFFF)); else UNSET(ra); }
        else if (op == 31 && xo == 467 && (ra | rb << 5) == 9) src = (int)d;
        else if (op == 31 && xo == 444 && d == rb) {
            if (KNOWN(d)) SET(ra, V.v[d]); else UNSET(ra);
            if (V.aset >> d & 1) { V.na[ra] = V.na[d]; memmove(V.a[ra], V.a[d], 8); V.aset |= 1u << ra; } else V.aset &= ~(1u << ra);
        } else if (op == 31 && xo == 266) { u32 t[2]; u8 c = 0; if (KNOWN(ra)) t[c++] = V.v[ra]; if (KNOWN(rb)) t[c++] = V.v[rb]; memcpy(V.a[d], t, 8); V.na[d] = c; V.aset |= 1u << d; UNSET(d); }
        else { int t = dest_reg(w); if (t >= 0) { UNSET(t); V.aset &= ~(1u << t); } }
    }
    if (src < 0 || bound > 4096 || !(V.aset >> src & 1) || !V.na[src]) return 0;
    u32 tb = V.a[src][V.na[src] - 1], limit = bound >= 0 ? (u32)bound + 1 : 512, first = W->ntv;
    for (u32 k = 0; k < limit; k++) {
        int ok; if (((u64)tb + 4ull * k) >> 32) break; u32 e = prog_r32(P, tb + 4 * k, &ok); if (!ok) break; u32 t = tb + e;
        if (!in_code(P, t) || (bound < 0 && (t > a ? t - a : a - t) > 0x10000)) { if (bound >= 0) { W->ntv = first; return 0; } break; }
        PUSH(W->tv, W->ntv, W->tvcap, t);
    }
    return W->ntv - first;
}
static u8 classify(u32 w) { switch (ppc_kind(w)) { case K_B: return C_B; case K_BC: return C_BC; case K_BCLR: return C_BCLR; case K_BCCTR: return C_BCCTR; case K_SC: return C_SC; case K_BAD: return C_STOP; case K_TRAP: return is_trap_always(w) ? C_STOP : C_OP; } return C_OP; }
/* everything a function entered at e runs through; round: how far the list of certain functions was then */
static void discover(Prog *P, u32 e, u32 round, int again) {
    struct Work *W = P->w; u32 ep = ++W->epoch; W->nrun = W->ntodo = W->nbcl = W->ntab = W->ntv = 0; PUSH(W->todo, W->ntodo, W->todocap, e);
    while (W->ntodo) {
        u32 a = W->todo[--W->ntodo], from = a; WPage *pg = NULL; Flags *fl = NULL; u32 cur = ~0u; Span *sp = NULL;
        for (;;) {
            if (a >> 16 != cur) { cur = a >> 16; pg = W->pg[cur]; fl = P->fl[cur]; }
            u32 i = a >> 2 & 16383;
            if (pg && pg->mark[i] == ep) break;
            if (a != e && fl && fl->fl[i] & F_STRONG && pg && pg->sr[i] <= round) break;
            u8 kind = pg ? pg->kind[i] : C_NEW;
            if (!sp || a < sp->vm || a - sp->vm >= sp->size) sp = span_at(P, a);
            if (kind == C_NEW) {
                if (!in_code(P, a)) break;
                if (!owned(P, a)) { if (!again) PUSH(P->ext, P->next, P->extcap, a); break; }
                if (!pg) pg = wpage(P, a);
                kind = pg->kind[i] = classify(span_r32(sp, a - sp->vm));
            }
            pg->mark[i] = ep; u32 nxt = a + 4;
            if (kind == C_OP) { a = nxt; continue; }
            if (kind == C_STOP) { a = nxt; break; }
            u32 w = span_r32(sp, a - sp->vm); int always = (w >> 21 & 0x14) == 0x14;
            if (kind == C_SC) { PUSH(W->todo, W->ntodo, W->todocap, a + 8); a = nxt; continue; }
            if (kind == C_B || kind == C_BC) {
                u32 t = ppc_target(a, w);
                if (LINKED(w)) { if (t == nxt) { if (kind == C_BC) PUSH(W->bcl, W->nbcl, W->bclcap, a); } else if (!again && in_code(P, t)) PUSH(W->call, W->ncall, W->callcap, t); a = nxt; continue; }
                if (in_code(P, t)) PUSH(W->todo, W->ntodo, W->todocap, t);
                a = nxt; if (kind == C_B || always) break; continue;
            }
            if (LINKED(w) || !always) { a = nxt; continue; }
            if (kind == C_BCCTR) { u32 f = W->ntv, n = jump_table(P, a); if (n) { Tab t = { a, e, f, n }; PUSH(W->tab, W->ntab, W->tabcap, t); for (u32 k = 0; k < n; k++) PUSH(W->todo, W->ntodo, W->todocap, W->tv[f + k]); } else if (!again) P->unresolved++; }
            a = nxt; break;
        }
        if (a != from) { PUSH(W->run, W->nrun, W->runcap, from); PUSH(W->run, W->nrun, W->runcap, a); }
    }
    if (W->nrun > 2) qsort(W->run, W->nrun / 2, 8, cmp_2);
}
/* code addresses the function puts together with lis / addis / addi / ori: maybe functions somebody calls through a pointer */
static void computed(Prog *P, u32 e) {
    struct Work *W = P->w; u32 v[32], set = 1u << 12, pic = 1u << 12; v[12] = e;
    for (u32 r = 0; r < W->nrun; r += 2) {
        Span *s = span_at(P, W->run[r]);
        for (u32 a = W->run[r]; a < W->run[r + 1]; a += 4) {
            u32 w = span_r32(s, a - s->vm), op = w >> 26, d = w >> 21 & 31, ra = w >> 16 & 31;
            switch (op) {
            case 14: case 15: {
                if (ra && !(set >> ra & 1)) { set &= ~(1u << d); continue; }
                u32 x = (ra ? v[ra] : 0) + (op == 15 ? w << 16 : (u32)sx16(w)); v[d] = x; set |= 1u << d; pic &= ~(1u << d);
            found: if (in_code(P, x) && !(P->fl[x >> 16] && P->fl[x >> 16]->fl[x >> 2 & 16383] & (F_FUNC | F_STRONG))) { WPage *g = W->pg[x >> 16]; if (!g || g->mark[x >> 2 & 16383] != W->epoch) PUSH(W->weak, W->nweak, W->weakcap, x); }
                continue;
            case 24: if (set >> d & 1) { x = v[d] | (w & 0xFFFF); v[ra] = x; set |= 1u << ra; pic &= ~(1u << ra); goto found; } set &= ~(1u << ra); continue; }
            case 16: if (w & 1 && ppc_target(a, w) == a + 4) { int g = pic_reg_after(P, a); if (g >= 0) { v[g] = a + 4; set |= 1u << g; pic |= 1u << g; } } continue;
            case 31: { u32 xo = w >> 1 & 0x3FF;
                if (xo == 444 && d == (w >> 11 & 31)) { if (set >> d & 1) { v[ra] = v[d]; set |= 1u << ra; if (pic >> d & 1) pic |= 1u << ra; else pic &= ~(1u << ra); } else set &= ~(1u << ra); continue; }
                if (xo == 339 && ra == 8 && set >> d & 1 && pic >> d & 1) continue; }
            }
            int t = dest_reg(w); if (t >= 0) set &= ~(1u << t);
        }
    }
}
static u32 root_of(u32 *par, u32 x) { while (par[x] != x) { par[x] = par[par[x]]; x = par[x]; } return x; }
static void keep_table(Prog *P, const Tab *t) {			/* for a bctr that several entries reach: the table the last of them saw */
    struct Work *W = P->w;
    if ((W->nth + 1) * 2 > W->thcap) { u32 oc = W->thcap, *o = W->th; W->thcap = oc ? oc * 2 : 256; W->th = xmalloc(W->thcap * 4); memset(W->th, 255, W->thcap * 4); for (u32 k = 0; k < oc; k++) if (o[k] != ~0u) { u32 i = P->tab[o[k]].at * 2654435761u >> 9 & (W->thcap - 1); while (W->th[i] != ~0u) i = (i + 1) & (W->thcap - 1); W->th[i] = o[k]; } free(o); }
    u32 i = t->at * 2654435761u >> 9 & (W->thcap - 1); while (W->th[i] != ~0u && P->tab[W->th[i]].at != t->at) i = (i + 1) & (W->thcap - 1);
    const u32 *src = W->tv + t->first;
    if (W->th[i] != ~0u) { Tab *o = &P->tab[W->th[i]]; if (o->e >= t->e) return; o->e = t->e; if (o->n == t->n && !memcmp(P->tabv + o->first, src, t->n * 4)) return; o->first = P->ntabv; o->n = t->n; }
    else { Tab x = *t; x.first = P->ntabv; W->th[i] = P->ntab; W->nth++; PUSH(P->tab, P->ntab, P->tabcap, x); }
    for (u32 k = 0; k < t->n; k++) PUSH(P->tabv, P->ntabv, P->tabvcap, src[k]);
}
static void roots(Prog *P, u32 **strong, u32 *ns, u32 **weak, u32 *nw) {
    u32 c1 = 0, c2 = 0;
#define ST(x) PUSH(*strong, *ns, c1, x)
#define WK(x) PUSH(*weak, *nw, c2, x)
    for (u32 i = 0; i < P->nim; i++) {
        PImg *q = &P->im[i]; Img *m = q->im;
        for (u32 k = 0; k < q->nstub && (q->own || !P->im[0].im->lib); k++) { u32 t = q->stub[2 * k + 1]; if (in_code(P, t) && (q->own || owned(P, t))) ST(t); if (q->own) ST(q->stub[2 * k]); }	/* (a program can bind a library's stubs to its own functions) */
        if (!q->own) continue;
        for (u32 k = 0; k < m->nsym; k++) { Sym *s = &m->sym[k]; if (!(s->type & 0xE0) && (s->type & 0xE) == N_SECT && s->sect && s->sect <= m->nsec && m->sec[s->sect - 1].code && in_code(P, s->value)) ST(s->value); }
        if (m->has_entry && m->entry) ST(m->entry); if (m->has_init && m->init) ST(m->init); for (u32 k = 0; k < m->nroot; k++) if (in_code(P, m->root[k])) ST(m->root[k]);
        for (u32 k = 0; k < m->nsec; k++) {
            Sec *s = &m->sec[k];
            if (s->type == 9 || s->type == 10) for (u32 j = 0; j < s->size / 4; j++) { u32 v = word(P, s->addr + 4 * j); if (v && in_code(P, v)) ST(v); }
            if (!strcmp(s->name, "__exception_tab")) for (u32 j = 0; j + 4 <= s->size; j += 4) { u32 v = s->addr + j + word(P, s->addr + j); if (!(v & 3) && in_code(P, v)) WK(v); }
        }
    }
    for (u32 x = 0; x < P->nspan; x++) {				/* words that look like the address of code: function pointers, tables of methods */
        Span *sp = &P->span[x]; if (!P->im[sp->img].own) continue; Img *m = sp->im; Seg *g = &m->seg[sp->seg];
        for (u32 k = g->s0; k < g->s0 + g->ns; k++) { Sec *s = &m->sec[k]; if (s->code || s->type == 1 || s->type == 0xC || !strcmp(s->seg, "__LINKEDIT") || s->size < 4) continue; u32 o = s->addr - sp->vm;
            for (u32 j = 0; j + 4 <= s->size && o + j + 4 <= sp->have; j += 4) { u32 v = be32(sp->p + o + j); if (v & 3 || !P->w->cmap[v >> 16]) continue; if (in_code(P, v)) WK(v); } }
    }
    for (u32 k = 0; k < P->nextra; k++) WK(P->extra[k]);
}
static u32 split(Prog *P, u32 *v, u32 n) { u32 k = 0; for (u32 i = 0; i < n; i++) if (owned(P, v[i])) v[k++] = v[i]; else PUSH(P->ext, P->next, P->extcap, v[i]); return k; }	/* the others' ones to P->ext */
void prog_discover(Prog *P) {
    struct Work *W = P->w = xcalloc(1, sizeof *W); W->marks = xcalloc(P->nspan + 1, sizeof(Marks)); code_map(P);
    u32 n = 0; for (u32 i = 0; i < P->nim; i++) if (P->im[i].own) n += P->im[i].nstub; P->stub = xmalloc((n + 1) * 8);
    for (u32 i = 0; i < P->nim; i++) if (P->im[i].own) { memcpy(P->stub + 2 * P->nstub, P->im[i].stub, P->im[i].nstub * 8ull); P->nstub += P->im[i].nstub; } qsort(P->stub, P->nstub, 8, cmp_2);
    for (u32 k = 0; k < P->nstub; k++) if (!(P->stub[2 * k] & 3)) *flag(P, P->stub[2 * k]) |= F_STUB;
    u32 *st = NULL, nst = 0, *wk = NULL, nwk = 0; roots(P, &st, &nst, &wk, &nwk); nst = split(P, st, nst); nwk = split(P, wk, nwk);
    nst = sort_uniq(st, nst); for (u32 k = 0; k < nst; k++) { if (st[k] & 3) die("%s: a function at %08x", P->name, st[k]); *flag(P, st[k]) |= F_STRONG; wpage(P, st[k]); }
    u32 *pend = NULL, np = 0, pcap = 0; for (u32 k = 0; k < nst; k++) PUSH(pend, np, pcap, st[k]); for (u32 k = 0; k < nwk; k++) if (!has(P, wk[k], F_STRONG)) PUSH(pend, np, pcap, wk[k]); np = sort_uniq(pend, np);
    free(st); free(wk); u32 parcap = 0;
    for (u32 round = 0; np; round++) {
        W->ncall = W->nweak = 0; if (round > 65000) die("%s: no end", P->name);
        for (u32 k = 0; k < np; k++) {
            u32 e = pend[k]; if (has(P, e, F_FUNC)) continue; if (e & 3) die("%s: a function at %08x", P->name, e);
            u32 f = P->nfunc; if (f == P->funccap) { P->funccap = f ? f * 2 : 1024; P->func = xrealloc(P->func, P->funccap * 4); P->fround = xrealloc(P->fround, P->funccap * 2); } P->func[f] = e; P->fround[f] = (u16)round; P->nfunc++; *flag(P, e) |= F_FUNC;
            if (parcap < P->nfunc) { parcap = P->funccap; W->par = xrealloc(W->par, parcap * 4); } W->par[f] = f;
            discover(P, e, round, 0); computed(P, e); for (u32 q = 0; q < W->ntab; q++) keep_table(P, &W->tab[q]);
            u32 r = f;						/* who else has these instructions? */
            for (u32 q = 0; q < W->nrun; q += 2) { u32 last = ~0u; for (u32 a = W->run[q]; a < W->run[q + 1]; a += 4) { u32 *o = &W->pg[a >> 16]->own[a >> 2 & 16383]; if (!*o) { *o = f + 1; continue; } if (*o == last) continue; last = *o; u32 x = root_of(W->par, *o - 1); r = root_of(W->par, f); if (x != r) { if (P->func[x] < P->func[r]) W->par[r] = x; else W->par[x] = r; } } }
        }
        W->ncall = split(P, W->call, W->ncall); W->nweak = split(P, W->weak, W->nweak); np = 0;
        W->ncall = sort_uniq(W->call, W->ncall);
        for (u32 k = 0; k < W->ncall; k++) { u32 a = W->call[k]; if (has(P, a, F_FUNC | F_STRONG)) continue; *flag(P, a) |= F_STRONG; wpage(P, a)->sr[a >> 2 & 16383] = (u16)(round + 1); PUSH(pend, np, pcap, a); }
        for (u32 k = 0; k < W->nweak; k++) if (!has(P, W->weak[k], F_FUNC)) PUSH(pend, np, pcap, W->weak[k]);
        np = sort_uniq(pend, np);
    }
    free(pend);
    static const char *const SJ[] = { "_setjmp", "__setjmp", "_sigsetjmp" }, *const LJ[] = { "_longjmp", "__longjmp", "_siglongjmp" }; u32 cs = 0, cl = 0;
    for (u32 i = 0; i < P->nim; i++) for (int k = 0; k < 3; k++) for (int l = 0; l < 2; l++) { Img *m = P->im[i].im; const char *s = l ? LJ[k] : SJ[k]; int e = cmp_exp(m, name_id(s, strlen(s))); if (e < 0 || (m->sym[e].type & 0xE) != N_SECT) continue; u32 v = m->sym[e].value; if (l) PUSH(P->lj, P->nlj, cl, v); else PUSH(P->sj, P->nsj, cs, v); }
    P->nsj = sort_uniq(P->sj, P->nsj); P->nlj = sort_uniq(P->lj, P->nlj);
    for (int l = 0; l < 2; l++) for (u32 k = 0; k < (l ? P->nlj : P->nsj); k++) { u32 a = (l ? P->lj : P->sj)[k]; *flag(P, a) |= l ? F_LONGJ : F_SETJ; for (u32 q = a; q < a + 0x200; q += 4) *flag(P, q) |= F_NEARJ; }
    for (u32 k = 0; k < P->npatch; k++) *flag(P, P->patch[2 * k]) |= F_PATCH;
}

/* ---- the plan: functions whose bodies overlap become one (translate.py plan_regions) ---- */
static int cmp_tab(const void *a, const void *b) { return cmp_u32(a, b); }
static int cmp_fn(const void *a, const void *b) { return cmp_u32(((const Fn *)a)->entry, ((const Fn *)b)->entry); }
static void give_tables(Prog *P, Fn *f, const Tab *v, u32 n, const u32 *tv, u32 *fill) {	/* tables of f, targets sorted and each once, behind each other in P->pool */
    f->tab = &P->ftab[P->nftab]; f->ntab = n; f->tabv = P->pool;
    for (u32 k = 0; k < n; k++) { u32 *o = P->pool + *fill; memcpy(o, tv + v[k].first, v[k].n * 4); u32 c = sort_uniq(o, v[k].n); P->ftab[P->nftab++] = (struct tx_table){ v[k].at, *fill, c }; *fill += c; }
}
void prog_plan(Prog *P) {
    struct Work *W = P->w; u32 nf = P->nfunc, *grp = xcalloc(nf + 1, 4), *cnt = xcalloc(nf + 1, 4), *ents = xcalloc(nf + 1, 4); u64 pcs = 0;
    for (u32 k = 0; k < nf; k++) { grp[k] = root_of(W->par, k); ents[grp[k]]++; }
    for (u32 p = 0; p < 65536; p++) if (W->pg[p]) for (u32 i = 0; i < 16384; i++) if (W->pg[p]->own[i]) { cnt[grp[W->pg[p]->own[i] - 1]]++; pcs++; }
    u8 *apart = xcalloc(nf + 1, 1); for (u32 k = 0; k < nf; k++) if (ents[grp[k]] > 1 && has(P, P->func[k], F_NEARJ)) apart[grp[k]] = 1;	/* setjmp and longjmp: every entry for itself */
    u64 more = 0; u32 mt = 0, mtv = 0; for (u32 k = 0; k < nf; k++) if (apart[grp[k]]) { discover(P, P->func[k], P->fround[k], 1); for (u32 q = 0; q < W->nrun; q += 2) more += (W->run[q + 1] - W->run[q]) / 4; mt += W->ntab; mtv += W->ntv; }
    P->ftab = xcalloc(P->ntab + mt + 1, sizeof *P->ftab); P->pool = xmalloc((pcs + more + nf + P->ntabv + mtv + 1) * 4); u32 fill = 0, *slot = xcalloc(nf + 1, 4);
    P->fn = xcalloc(nf + 1, sizeof(Fn));
    for (u32 k = 0; k < nf; k++) if (grp[k] == k && !apart[k]) { Fn *f = &P->fn[P->nfn]; slot[k] = P->nfn++; f->entry = P->pool + fill; fill += ents[k]; f->pc = P->pool + fill; fill += cnt[k]; }
    for (u32 k = 0; k < nf; k++) if (!apart[grp[k]]) { Fn *f = &P->fn[slot[grp[k]]]; f->entry[f->ne++] = P->func[k]; }
    for (u32 p = 0; p < 65536; p++) if (W->pg[p]) for (u32 i = 0; i < 16384; i++) if (W->pg[p]->own[i]) { u32 g = grp[W->pg[p]->own[i] - 1]; if (apart[g]) continue; Fn *f = &P->fn[slot[g]]; f->pc[f->n++] = p << 16 | i << 2; }
    qsort(P->tab, P->ntab, sizeof(Tab), cmp_tab); u32 *by = xmalloc((P->ntab + 1) * 4), *tc = xcalloc(P->nfn + 2, 4);
    for (u32 k = 0; k < P->ntab; k++) { u32 a = P->tab[k].at, g = grp[W->pg[a >> 16]->own[a >> 2 & 16383] - 1]; by[k] = apart[g] ? ~0u : slot[g]; if (by[k] != ~0u) tc[by[k] + 1]++; }
    for (u32 k = 0; k < P->nfn; k++) tc[k + 1] += tc[k]; Tab *tt = xmalloc((P->ntab + 1) * sizeof(Tab)); u32 *pos = xmalloc((P->nfn + 1) * 4); memcpy(pos, tc, (P->nfn + 1) * 4);
    for (u32 k = 0; k < P->ntab; k++) if (by[k] != ~0u) tt[pos[by[k]]++] = P->tab[k];
    for (u32 k = 0; k < P->nfn; k++) { Fn *f = &P->fn[k]; f->ne = sort_uniq(f->entry, f->ne); give_tables(P, f, tt + tc[k], tc[k + 1] - tc[k], P->tabv, &fill); }
    for (u32 k = 0; k < nf; k++) if (apart[grp[k]]) {
        discover(P, P->func[k], P->fround[k], 1); Fn *f = &P->fn[P->nfn++]; f->entry = P->pool + fill; f->entry[0] = P->func[k]; f->ne = 1; fill++; f->pc = P->pool + fill;
        for (u32 q = 0; q < W->nrun; q += 2) for (u32 a = W->run[q]; a < W->run[q + 1]; a += 4) f->pc[f->n++] = a; fill += f->n; qsort(W->tab, W->ntab, sizeof(Tab), cmp_tab); give_tables(P, f, W->tab, W->ntab, W->tv, &fill);
    }
    qsort(P->fn, P->nfn, sizeof(Fn), cmp_fn); P->insns = pcs + more; qsort(P->func, P->nfunc, 4, cmp_u32);
    free(grp); free(cnt); free(ents); free(apart); free(slot); free(by); free(tc); free(tt); free(pos); free(P->tab); free(P->tabv); P->tab = NULL; P->tabv = NULL;
    for (u32 p = 0; p < 65536; p++) free(W->pg[p]); for (u32 k = 0; k < P->nspan; k++) { Marks *m = &W->marks[k]; free(m->mark); free(m->end); for (int r = 0; r < 32; r++) { free(m->reg[r].at); free(m->reg[r].val); } }
    free(W->marks); free(W->run); free(W->todo); free(W->bcl); free(W->tab); free(W->tv); free(W->par); free(W->call); free(W->weak); free(W->th); free(W); P->w = NULL;
}
void prog_free(Prog *P) {
    for (u32 i = 0; i < P->nim; i++) { PImg *q = &P->im[i]; free(q->dep); free(q->stub); free(q->val); if (q->sp) for (u32 k = 0; q->sp[k].im; k++) free(q->sp[k].own); free(q->sp); }
    for (u32 p = 0; p < 65536; p++) free(P->fl[p]);
    free(P->im); free(P->by); free(P->span); free(P->code); free(P->own); free(P->missing); free(P->stub); free(P->extra); free(P->func); free(P->fround); free(P->ext); free(P->sj); free(P->lj); free(P->fn); free(P->pool); free(P->ftab); free(P->uses); free(P);
}

/* ---- what the generator asks ---- */
static u32 w_word(void *c, u32 a) { return word(c, a); }
static int w_known(void *c, u32 a) { Prog *P = c; if (has(P, a, F_FUNC)) return 1; Lib *L = lib_at(a); return L && L->p && L->p != P && (!P->uses || P->uses[L - libs]) && has(L->p, a, F_FUNC); }
static int w_strong(void *c, u32 a) { return has(c, a, F_STRONG); }
static u32 *pair(u32 *v, u32 n, u32 a) { u32 lo = 0, hi = n; while (lo < hi) { u32 m = (lo + hi) / 2; if (v[2 * m] < a) lo = m + 1; else hi = m; } return lo < n && v[2 * lo] == a ? &v[2 * lo] : NULL; }
static u32 w_stub(void *c, u32 a) { Prog *P = c; if (!has(P, a, F_STUB)) return a; return pair(P->stub, P->nstub, a)[1]; }
static int w_jmp(void *c, u32 a) { return has(c, a, F_SETJ) ? 1 : has(c, a, F_LONGJ) ? 2 : 0; }
static int w_near(void *c, u32 a) { return has(c, a, F_NEARJ); }
static int w_patch(void *c, u32 a, u32 *to) { Prog *P = c; if (!has(P, a, F_PATCH)) return 0; *to = pair(P->patch, P->npatch, a)[1]; return *to == 1 ? 3 : *to ? 2 : 1; }	/* 1: the statement can end the function */
/* Metrowerks C++ looks a return address up in a table of code fragments (tools/recomp/mwcatch.py has the story): the function that does it, by its instructions */
_Thread_local const Fn *prog_fn;
static int has_all(const u32 *w, u32 n, const u32 *need, int k) { for (int q = 0; q < k; q++) { u32 i = 0; while (i < n && w[i] != need[q]) i++; if (i == n) return 0; } return 1; }
static int w_ehfrags(void *c, u32 a, u32 *off) {
    (void)a; const Fn *f = prog_fn; if (!f || f->ne > 1 || f->n < 6 || f->n > 4096) return 0; static _Thread_local u32 w[4096]; u32 n = f->n, all = 0; for (u32 k = 0; k < n; k++) { w[k] = word(c, f->pc[k]); all |= w[k] == 0x80040008 || w[k] == 0x80050008; } if (!all) return 0;
    static const u32 one[] = { 0x80040008, 0x8004000C, 0x7C832378, 0x80040024, 0x3884001C }, list[] = { 0x80050008, 0x8005000C, 0x80050024, 0x38A5001C, 0x80840380 };
    if (has_all(w, n, one, 5)) for (u32 k = 0; k < n && k < 24; k++) if (w[k] >> 16 == 0x3882) { *off = (u32)(int16_t)w[k]; return 1; }
    if (has_all(w, n, list, 5)) { int was = 0; for (u32 k = 0; k < n && k < 100; k++) if (w[k] >> 26 == 32 && (w[k] >> 16 & 31) == 2) { int r4 = w[k] >> 16 == 0x8082; if (r4 && was) { *off = (u32)(int16_t)w[k]; return 2; } was = r4; } }
    return 0;
}
int prog_ehfrags(Prog *P, u32 a, u32 *off) { return w_ehfrags(P, a, off); }
World prog_world(Prog *P) { return (World){ .ehfrags = w_ehfrags, .word = w_word, .known = w_known, .strong = w_strong, .stub = w_stub, .jmpkind = w_jmp, .near_jmp = w_near, .patch = P->npatch ? w_patch : NULL, .ctx = P }; }

u32 *read_hex(const char *path, u32 *n) { FILE *f = fopen(path, "r"); u32 *v = NULL, cap = 0, x; *n = 0; if (!f) return NULL; char w[64]; while (fscanf(f, "%63s", w) == 1) { char *e; x = (u32)strtoul(w, &e, 16); if (!*e) PUSH(v, *n, cap, x); } fclose(f); return v; }

void prog_dump(Prog *P, const char *path) {
    FILE *f = fopen(path, "wb"); if (!f) die("cannot write %s", path);
#define W1(x) do { u32 x_ = (x); fwrite(&x_, 4, 1, f); } while (0)
    W1(0x54585031); u32 *v = NULL, n = 0, cap = 0; for (u32 k = 0; k < P->nfunc; k++) PUSH(v, n, cap, P->func[k]);
    if (P->im[0].im->lib) for (u32 k = 0; k < P->next; k++) PUSH(v, n, cap, P->ext[k]); else for (u32 i = 0; i < P->nim; i++) if (P->im[i].shared) { Prog *L = P->im[i].im->lib->p; for (u32 k = 0; k < L->nfunc; k++) PUSH(v, n, cap, L->func[k]); }
    n = sort_uniq(v, n); W1(n); fwrite(v, 4, n, f); n = 0; for (u32 p = 0; p < 65536; p++) if (P->fl[p]) for (u32 i = 0; i < 16384; i++) if (P->fl[p]->fl[i] & F_STRONG) PUSH(v, n, cap, p << 16 | i << 2); W1(n); fwrite(v, 4, n, f);
    W1(P->nsj); fwrite(P->sj, 4, P->nsj, f); W1(P->nlj); fwrite(P->lj, 4, P->nlj, f);
    n = 0; for (u32 i = 0; i < P->nim; i++) for (u32 k = 0; k < 2 * P->im[i].nstub; k++) PUSH(v, n, cap, P->im[i].stub[k]); qsort(v, n / 2, 8, cmp_2); W1(n / 2); fwrite(v, 4, n, f);
    W1(P->npatch); fwrite(P->patch, 4, P->npatch * 2, f); W1(P->nfn);
    for (u32 k = 0; k < P->nfn; k++) { Fn *g = &P->fn[k]; W1(g->ne); fwrite(g->entry, 4, g->ne, f); W1(g->n); fwrite(g->pc, 4, g->n, f); for (u32 q = 0; q < g->n; q++) W1(word(P, g->pc[q])); W1(g->ntab); for (u32 q = 0; q < g->ntab; q++) { W1(g->tab[q].at); W1(g->tab[q].n); fwrite(g->tabv + g->tab[q].first, 4, g->tab[q].n, f); } }
    fclose(f); free(v);
}
