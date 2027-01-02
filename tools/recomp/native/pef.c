/* pef.c: containers of the Code Fragment Manager (Internet Explorer, StuffIt, CarbonLib ...), as pef.py and translate_cfm.py read them. */
#include <dirent.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "tx.h"
static _Thread_local jmp_buf bad;				/* a damaged container, or the letters "Joy!peff" inside something else */
typedef struct { const u8 *d; size_t n; } Raw;
static const u8 *at(Raw r, size_t o, size_t n) { if (o > r.n || n > r.n - o) longjmp(bad, 1); return r.d + o; }
static u32 r32(Raw r, size_t o) { return be32(at(r, o, 4)); }
static u32 r16(Raw r, size_t o) { return be16(at(r, o, 2)); }
typedef struct { u32 total, clen, coff; u8 kind, align; u32 addr; u8 *mem; } PS;

static u32 varint(Raw r, size_t *i) { u32 v = 0; for (;;) { u8 b = *at(r, (*i)++, 1); v = v << 7 | (b & 127); if (!(b & 128)) return v; } }
static void unpack(Raw r, u8 *out, u32 size) {
    size_t i = 0; u64 o = 0;
#define OUT(p, n) do { const u8 *p_ = (p); for (u32 k_ = 0; k_ < (n); k_++, o++) if (o < size) out[o] = p_[k_]; } while (0)
    while (i < r.n) {
        u8 b = r.d[i++]; u32 op = b >> 5, c = b & 31; if (!c) c = varint(r, &i); if (o > size + 0x1000000ull) longjmp(bad, 1);
        if (op == 0) o += c;
        else if (op == 1) { u32 n = c <= r.n - i ? c : (u32)(r.n - i); OUT(r.d + i, n); i += c; if (i > r.n) i = r.n; }
        else if (op == 2) { u32 rep = varint(r, &i); const u8 *p = at(r, i, c); i += c; for (u32 k = 0; k <= rep; k++) OUT(p, c); }
        else if (op == 3 || op == 4) {
            u32 cu = varint(r, &i), rep = varint(r, &i); const u8 *p = NULL; if (op == 3) { p = at(r, i, c); i += c; }
            for (u32 k = 0; k < rep; k++) { if (p) OUT(p, c); else o += c; const u8 *q = at(r, i, cu); i += cu; OUT(q, cu); }
            if (p) OUT(p, c); else o += c;
        } else longjmp(bad, 1);
    }
}
typedef struct { const u8 *ins; u32 n; u8 *buf; u32 size; u32 addr, C, D; const PS *ps; u32 nps; u32 *start, nstart; } Rl;
static u32 sec_at(const Rl *s, u32 k) { return k < s->nps && s->ps[k].mem ? s->ps[k].addr : 0; }
static void add(Rl *s, u32 v) { if (s->size >= 4 && s->addr <= s->size - 4) wbe32(s->buf + s->addr, be32(s->buf + s->addr) + v); }
static u32 run(Rl *s, u32 i);
static void again(Rl *s, u32 i, u32 blk, u32 rep) { u32 k = 0; while (k < s->nstart && s->start[k] != i) k++; if (k == s->nstart || k < blk) longjmp(bad, 1); for (u32 r = 0; r < rep; r++) for (u32 j = k - blk; j < k; j++) run(s, s->start[j]); }
static u32 run(Rl *s, u32 i) {					/* one relocation instruction; imports are 0 here */
    if (i >= s->n) longjmp(bad, 1); u32 w = be16(s->ins + 2 * i), x = i + 1 < s->n ? be16(s->ins + 2 * i + 2) : 0;
    if (w >> 14 == 0) { s->addr += 4 * (w >> 6 & 255); for (u32 k = 0; k < (w & 63); k++) { add(s, s->D); s->addr += 4; } return 1; }
    if (w >> 13 == 2) {
        u32 sub = w >> 9 & 15, n = (w & 0x1FF) + 1;
        for (u32 k = 0; k < n; k++) switch (sub) {
            case 0: add(s, s->C); s->addr += 4; break; case 1: add(s, s->D); s->addr += 4; break;
            case 2: add(s, s->C); s->addr += 4; add(s, s->D); s->addr += 8; break; case 3: add(s, s->C); s->addr += 4; add(s, s->D); s->addr += 4; break;
            case 4: add(s, s->D); s->addr += 8; break; case 5: s->addr += 4; break; default: longjmp(bad, 1); }
        return 1;
    }
    if (w >> 13 == 3) { u32 sub = w >> 9 & 15, k = w & 0x1FF; if (sub == 0) s->addr += 4; else if (sub == 1) s->C = sec_at(s, k); else if (sub == 2) s->D = sec_at(s, k); else if (sub == 3) { add(s, sec_at(s, k)); s->addr += 4; } else longjmp(bad, 1); return 1; }
    if (w >> 12 == 8) { s->addr += (w & 0xFFF) + 1; return 1; }
    if (w >> 12 == 9) { again(s, i, (w >> 8 & 15) + 1, (w & 255) + 1); return 1; }
    switch (w >> 10) {
    case 0x28: s->addr = (w & 0x3FF) << 16 | x; return 2;
    case 0x29: s->addr += 4; return 2;
    case 0x2C: again(s, i, (w >> 6 & 15) + 1, (w & 63) << 16 | x); return 2;
    case 0x2D: { u32 sub = w >> 6 & 15, k = (w & 63) << 16 | x; if (sub == 0) { add(s, sec_at(s, k)); s->addr += 4; } else if (sub == 1) s->C = sec_at(s, k); else if (sub == 2) s->D = sec_at(s, k); return 2; }
    }
    longjmp(bad, 1);
}
static const char *const KIND[] = { "__code", "__data", "__pidata", "__const", "__loader", "__debug", "__execdata", "__exception", "__traceback" };
Img *img_pef(const char *path, const char *load, const u8 *raw, size_t n, u32 base, u32 *top) {
    static _Thread_local PS ps[64]; memset(ps, 0, sizeof ps); u32 *volatile starts = NULL; Img *volatile keep = NULL;
    if (setjmp(bad)) { free(starts); return NULL; }
    Raw r = { raw, n }; if (memcmp(at(r, 0, 12), "Joy!peffpwpc", 12)) return NULL; u32 ns = r16(r, 32), ld = ~0u; if (ns > 64) return NULL;
    u32 addr = base, code = 0;
    for (u32 k = 0; k < ns; k++) {
        size_t o = 40 + 28 * k; at(r, o, 28); ps[k] = (PS){ .total = r32(r, o + 8), .clen = r32(r, o + 16), .coff = r32(r, o + 20), .kind = r.d[o + 24], .align = r.d[o + 26] };
        if (ps[k].kind == 4 && ld == ~0u) ld = k; if (ps[k].kind == 4 || ps[k].kind == 5 || ps[k].kind == 7 || ps[k].kind == 8) continue;
        u32 al = ps[k].align > 4 ? 1u << ps[k].align : 16; if (ps[k].total > 0x8000000) return NULL; addr = (addr + al - 1) & ~(al - 1); ps[k].addr = addr; addr += ps[k].total > 4 ? ps[k].total : 4;
        ps[k].mem = xcalloc(ps[k].total + 4, 1); size_t c0 = ps[k].coff < n ? ps[k].coff : n, cn = ps[k].clen < n - c0 ? ps[k].clen : n - c0;
        if (ps[k].kind == 2) unpack((Raw){ raw + c0, cn }, ps[k].mem, ps[k].total); else memcpy(ps[k].mem, raw + c0, cn < ps[k].total ? cn : ps[k].total);
        if ((ps[k].kind == 0 || ps[k].kind == 6) && ps[k].total) code++;
    }
    Img *m = xcalloc(1, sizeof *m); keep = m; m->pef = 1; m->path = xstrdup(path); m->load = xstrdup(load); const char *sl = strrchr(m->path, '/'); m->base_name = sl ? sl + 1 : m->path; m->filetype = 8; m->base = base;
    m->root = xmalloc(16); u32 rc = 0; *top = addr;
    if (ld != ~0u) {
        Raw L = { at(r, ps[ld].coff, ps[ld].clen), ps[ld].clen }; u32 nlib = r32(L, 24), nimp = r32(L, 28), nrel = r32(L, 32), rins = r32(L, 36), hash = r32(L, 44), hp = r32(L, 48), nex = r32(L, 52); if (hp > 24) longjmp(bad, 1);
        size_t rh = 56 + 24ull * nlib + 4ull * nimp;
        for (u32 q = 0; q < nrel; q++) {
            u32 k = r16(L, rh + 12 * q), cnt = r32(L, rh + 12 * q + 4), first = r32(L, rh + 12 * q + 8); if (k >= ns || !ps[k].mem) continue;
            Rl s = { .ins = at(L, (size_t)rins + first, 2ull * cnt), .n = cnt, .buf = ps[k].mem, .size = ps[k].total, .ps = ps, .nps = ns }; s.C = sec_at(&s, 0); s.D = sec_at(&s, 1); starts = s.start = xmalloc(cnt * 4 + 4);
            for (u32 i = 0; i < cnt; ) { s.start[s.nstart++] = i; i += run(&s, i); } free(starts); starts = NULL;
        }
#define ROOT(x) PUSH(m->root, m->nroot, rc, x)
#define TV(k, off) do { u32 k_ = (k), o_ = (off); if (k_ < ns && ps[k_].mem) { if (ps[k_].kind == 0) ROOT(ps[k_].addr + o_); else if ((u64)o_ + 4 <= ps[k_].total) { u32 t_ = be32(ps[k_].mem + o_); if (t_) ROOT(t_); } } } while (0)
        for (int q = 0; q < 3; q++) { s32 k = (s32)r32(L, 8 * q); if (k >= 0) TV((u32)k, r32(L, 8 * q + 4)); }
        size_t keys = (size_t)hash + (4ull << hp), sy = keys + 4ull * nex;
        for (u32 q = 0; q < nex; q++) { u32 cn = r32(L, sy + 10ull * q), v = r32(L, sy + 10ull * q + 4), k = r16(L, sy + 10ull * q + 8); if (k >= ns || !ps[k].mem) continue; if (cn >> 24 == 2) TV(k, v); else if (!(cn >> 24) && ps[k].kind == 0) ROOT(ps[k].addr + v); }
    }
    if (!code) return NULL;
    m->seg = xcalloc(ns + 1, sizeof(Seg)); m->sec = xcalloc(ns + 1, sizeof(Sec)); m->rng = xmalloc(ns * 8 + 8); size_t len = 0; for (u32 k = 0; k < ns; k++) if (ps[k].mem) len += ps[k].total; u8 *d = xmalloc(len); m->n = 0;
    for (u32 k = 0; k < ns; k++) if (ps[k].mem) {
        Seg *s = &m->seg[m->nseg]; snprintf(s->name, sizeof s->name, "__PEF%u", k); s->vm = ps[k].addr; s->vs = s->fs = ps[k].total; s->off = (u32)m->n; s->prot = ps[k].kind == 0 ? 5 : 3; s->s0 = m->nseg; s->ns = 1; memcpy(d + m->n, ps[k].mem, s->fs); m->n += s->fs;
        Sec *c = &m->sec[m->nseg++]; strcpy(c->seg, s->name); snprintf(c->name, sizeof c->name, "%s", ps[k].kind < 9 ? KIND[ps[k].kind] : "__other"); c->addr = s->vm; c->size = s->vs; c->code = ps[k].kind == 0 || ps[k].kind == 6; if (c->code && c->size) { m->rng[2 * m->nrng] = c->addr; m->rng[2 * m->nrng++ + 1] = c->addr + c->size; } free(ps[k].mem);
    }
    m->nsec = m->nseg; m->d = d; m->nroot = sort_uniq(m->root, m->nroot); return m;
}

/* ---- all containers of a file, behind the ones before; then of all files in a folder ---- */
static u32 next_base; u32 npef; Img **pefs; char **pefname; static u32 pcap, pcap2;
static const u8 *find(const u8 *d, size_t n) { const u8 *p = memmem(d, n, "Joy!peffpwpc", 12); return p; }
static int slurp(const char *p, const u8 **d, size_t *n) {
    int fd = open(p, O_RDONLY); struct stat st; if (fd < 0) return 0; if (fstat(fd, &st) || !S_ISREG(st.st_mode) || !st.st_size) { close(fd); return 0; } *n = (size_t)st.st_size;
    void *m = mmap(NULL, *n, PROT_READ, MAP_PRIVATE, fd, 0); if (m == MAP_FAILED) { u8 *b = xmalloc(*n); size_t g = 0; ssize_t k; while (g < *n && (k = pread(fd, b + g, *n - g, (off_t)g)) > 0) g += (size_t)k; *n = g; m = b; } close(fd); *d = m; return 1;
}
static void one(const char *sysroot, const char *name) {	/* name: "/Applications/..." */
    char p[2048], nm[2100]; lib_path(sysroot, name, p, sizeof p); const u8 *d; size_t n; if (!slurp(p, &d, &n)) return; const u8 *q = d;
    for (u32 k = 0; k < npef; k++) if (!strncmp(pefname[k], name, strlen(name)) && (!pefname[k][strlen(name)] || pefname[k][strlen(name)] == '#')) return;
    while ((q = find(q, n - (size_t)(q - d)))) {
        size_t off = (size_t)(q - d); if (off) snprintf(nm, sizeof nm, "pef:%s#%zx", name, off); else snprintf(nm, sizeof nm, "pef:%s", name); u32 top;
        Img *m = img_pef(p, nm, q, n - off, next_base, &top); q += 4; if (!m) continue; if (top > 0x60000000) die("containers do not fit below 0x60000000 (%s)", name);
        PUSH(pefs, npef, pcap, m); npef--; PUSH(pefname, npef, pcap2, xstrdup(nm + 4)); next_base = (top + 0xFFFF) & ~0xFFFFu;
    }
}
static int by_nm(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void folder(const char *sysroot, const char *name) {
    char p[2048]; lib_path(sysroot, name, p, sizeof p); DIR *dd = opendir(p); if (!dd) return; char **f = NULL, **s = NULL; u32 nf = 0, cf = 0, nd = 0, cd = 0; struct dirent *e;
    while ((e = readdir(dd))) { if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue; char q[4096]; struct stat st; snprintf(q, sizeof q, "%s/%s", p, e->d_name); if (lstat(q, &st)) continue; if (S_ISDIR(st.st_mode)) PUSH(s, nd, cd, xstrdup(e->d_name)); else if (S_ISREG(st.st_mode)) PUSH(f, nf, cf, xstrdup(e->d_name)); }
    closedir(dd); if (nf) qsort(f, nf, sizeof *f, by_nm); if (nd) qsort(s, nd, sizeof *s, by_nm); char q[4200];
    for (u32 k = 0; k < nf; k++) {
        const u8 *d; size_t n; snprintf(q, sizeof q, "%s/%s", p, f[k]);
        if (slurp(q, &d, &n)) { int yes = (n >= 8 && !memcmp(d, "Joy!peff", 8)) || (n < 64u << 20 && find(d, n)); if (!munmap((void *)d, n)) {} if (yes) { snprintf(q, sizeof q, "%s/%s", name, f[k]); one(sysroot, q); } }
        snprintf(q, sizeof q, "%s/%s/..namedfork/rsrc", p, f[k]); if (slurp(q, &d, &n)) { int yes = !!find(d, n < 64u << 20 ? n : 64u << 20); snprintf(q, sizeof q, "%s/%s/..namedfork/rsrc", name, f[k]); if (yes) one(sysroot, q); }
        free(f[k]);
    }
    for (u32 k = 0; k < nd; k++) { snprintf(q, sizeof q, "%s/%s", name, s[k]); folder(sysroot, q); free(s[k]); } free(f); free(s);
}
void pef_collect(const char *sysroot, const char *list) {	/* list: lines "file PATH" or "folder PATH" */
    FILE *f = fopen(list, "r"); if (!f) die("cannot read %s", list); char l[2048]; next_base = 0x58000000; while (fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; if (!strncmp(l, "file ", 5)) one(sysroot, l + 5); else if (!strncmp(l, "folder ", 7)) folder(sysroot, l + 7); } fclose(f);
}
/* a container that a program which is not LaunchCFMApp loads (QuickTime Player: QuickTimePowerPlug, which decodes and mixes its sound). Named in the program's .libs;
 * without it the runtime interprets every calculation with fractions in there, and the sound stutters on slower Macs (Jan 2, 2027). */
int pef_add(Prog *P, const char *name, u32 *base) {
    char p[2048], nm[2100]; lib_path(P->sysroot, name, p, sizeof p); const u8 *d; size_t n; int got = 0; if (!slurp(p, &d, &n)) return 0; if (n < 12 || memcmp(d, "Joy!peffpwpc", 12)) { munmap((void *)d, n); return 0; }
    for (const u8 *q = d; (q = find(q, n - (size_t)(q - d))); q += 4) {
        size_t off = (size_t)(q - d); if (off) snprintf(nm, sizeof nm, "pef:%s#%zx", name, off); else snprintf(nm, sizeof nm, "pef:%s", name); u32 top;
        Img *m = img_pef(p, nm, q, n - off, *base, &top); if (!m) continue; if (top > 0x60000000) die("%s: containers do not fit below 0x60000000 (%s)", P->name, name); *base = (top + 0xFFFF) & ~0xFFFFu; prog_add(P, m); got++;
    }
    return got;
}
/* the frameworks CFM programs reach through CFMSupport/BridgeLibraries */
u32 pef_bridges(const char *sysroot, char ***out) {
    char p[2048]; lib_path(sysroot, "/System/Library/CFMSupport/BridgeLibraries", p, sizeof p); DIR *dd = opendir(p); char **f = NULL; u32 nf = 0, cf = 0, n = 0, cap = 0; *out = NULL; if (!dd) return 0; struct dirent *e; while ((e = readdir(dd))) if (e->d_name[0] != '.') PUSH(f, nf, cf, xstrdup(e->d_name)); closedir(dd); if (nf) qsort(f, nf, sizeof *f, by_nm);
    for (u32 k = 0; k < nf; k++) {
        char q[4096]; snprintf(q, sizeof q, "%s/%s", p, f[k]); const u8 *d; size_t len; if (!slurp(q, &d, &len)) continue;
        for (size_t i = 0; i < len; ) { size_t j = i; while (j < len && d[j]) j++; if (j - i < 1000 && ((j - i > 8 && !memcmp(d + i, "/System/", 8)) || (j - i > 5 && !memcmp(d + i, "/usr/", 5)))) { char s[1024]; memcpy(s, d + i, j - i); s[j - i] = 0; Img *m = img_open(sysroot, s); if (m) { const char *w = m->install ? m->install : s; u32 x = 0; while (x < n && strcmp((*out)[x], w)) x++; if (x == n) PUSH(*out, n, cap, xstrdup(w)); } } i = j + 1; }
    }
    return n;
}
