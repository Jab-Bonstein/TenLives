/* image.c: Mach-O files as macho.py reads them (segments, symbols, relocations), and PEF containers as pef.py does. */
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "tx.h"

void die(const char *fmt, ...) { va_list ap; va_start(ap, fmt); fputs("tx: ", stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr); va_end(ap); exit(1); }
void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) die("out of memory"); return p; }
void *xcalloc(size_t n, size_t s) { void *p = calloc(n ? n : 1, s); if (!p) die("out of memory"); return p; }
void *xrealloc(void *o, size_t n) { void *p = realloc(o, n ? n : 1); if (!p) die("out of memory"); return p; }
char *xstrdup(const char *s) { size_t n = strlen(s) + 1; return memcpy(xmalloc(n), s, n); }
int cmp_u32(const void *a, const void *b) { u32 x = *(const u32 *)a, y = *(const u32 *)b; return x < y ? -1 : x > y; }
u32 sort_uniq(u32 *v, u32 n) { if (!n) return 0; qsort(v, n, 4, cmp_u32); u32 k = 1; for (u32 i = 1; i < n; i++) if (v[i] != v[k - 1]) v[k++] = v[i]; return k; }

/* ---- names ---- */
#define SHARDS 64
static struct { pthread_mutex_t m; u32 *id, *hash; u32 n, cap; } shard[SHARDS]; static pthread_once_t once = PTHREAD_ONCE_INIT;
static struct { const char *s; } *nm[4096]; static atomic_uint nnames;	/* 65536 in each */
static pthread_mutex_t nmlock = PTHREAD_MUTEX_INITIALIZER;
u32 *name_rank, *name_byrank;
static void start(void) { for (int k = 0; k < SHARDS; k++) pthread_mutex_init(&shard[k].m, NULL); }
const char *name_str(u32 id) { return nm[id >> 16][id & 65535].s; }
u32 name_count(void) { return nnames; }
u32 name_id(const char *s, size_t len) {
    pthread_once(&once, start); u32 h = 2166136261u; for (size_t k = 0; k < len; k++) h = (h ^ (u8)s[k]) * 16777619u; h ^= h >> 15; u32 q = h % SHARDS;
    pthread_mutex_lock(&shard[q].m);
    if ((shard[q].n + 1) * 2 > shard[q].cap) {
        u32 nc = shard[q].cap ? shard[q].cap * 2 : 1024, *id = xmalloc(nc * 4), *ha = xmalloc(nc * 4); memset(id, 255, nc * 4);
        for (u32 k = 0; k < shard[q].cap; k++) if (shard[q].id[k] != ~0u) { u32 i = (shard[q].hash[k] / SHARDS) & (nc - 1); while (id[i] != ~0u) i = (i + 1) & (nc - 1); id[i] = shard[q].id[k]; ha[i] = shard[q].hash[k]; }
        free(shard[q].id); free(shard[q].hash); shard[q].id = id; shard[q].hash = ha; shard[q].cap = nc;
    }
    u32 m = shard[q].cap - 1, i = (h / SHARDS) & m;
    for (; shard[q].id[i] != ~0u; i = (i + 1) & m) if (shard[q].hash[i] == h) { const char *o = name_str(shard[q].id[i]); if (!strncmp(o, s, len) && !o[len]) { u32 r = shard[q].id[i]; pthread_mutex_unlock(&shard[q].m); return r; } }
    u32 r = atomic_fetch_add(&nnames, 1); if (r >> 16 >= 4096) die("too many names");
    if (!nm[r >> 16]) { pthread_mutex_lock(&nmlock); if (!nm[r >> 16]) { void *p = xcalloc(65536, sizeof(char *)); __sync_synchronize(); nm[r >> 16] = p; } pthread_mutex_unlock(&nmlock); }
    nm[r >> 16][r & 65535].s = s;				/* s stays where it is: in the mapped file */
    shard[q].id[i] = r; shard[q].hash[i] = h; shard[q].n++; pthread_mutex_unlock(&shard[q].m); return r;
}
static int by_name(const void *a, const void *b) { return strcmp(name_str(*(const u32 *)a), name_str(*(const u32 *)b)); }
void names_rank(void) {
    u32 n = nnames; free(name_rank); free(name_byrank); name_rank = xmalloc(n * 4); name_byrank = xmalloc(n * 4); for (u32 k = 0; k < n; k++) name_byrank[k] = k;
    qsort(name_byrank, n, 4, by_name); for (u32 k = 0; k < n; k++) name_rank[name_byrank[k]] = k;
}

/* ---- Mach-O ---- */
static void copy16(char *d, const u8 *s) { memcpy(d, s, 16); d[16] = 0; }
static int cmp_pair(const void *a, const void *b) { const u32 *x = a, *y = b; return x[0] != y[0] ? (x[0] < y[0] ? -1 : 1) : x[1] < y[1] ? -1 : x[1] > y[1]; }
static void code_ranges(Img *m) {
    m->rng = xmalloc((m->nsec * 2 + 2) * 4); u32 n = 0;
    for (u32 k = 0; k < m->nsec; k++) { Sec *s = &m->sec[k]; if (s->size && (s->code || s->type == 8)) { m->rng[2 * n] = s->addr; m->rng[2 * n + 1] = s->addr + s->size; n++; } }
    qsort(m->rng, n, 8, cmp_pair); u32 k = 0; for (u32 i = 0; i < n; i++) if (!i || memcmp(m->rng + 2 * i, m->rng + 2 * (k - 1), 8)) { memmove(m->rng + 2 * k, m->rng + 2 * i, 8); k++; } m->nrng = k;
}
static const char *parse(Img *m) {				/* what is wrong with it, or NULL */
    const u8 *d = m->d; size_t n = m->n; if (n < 28 || be32(d) != 0xFEEDFACE || be32(d + 4) != 18) return "not a PowerPC Mach-O file";
    m->filetype = be32(d + 12); u32 nc = be32(d + 16); m->flags = be32(d + 24); size_t off = 28; const u8 *dy = NULL; u32 nsyms = 0;
    for (u32 k = 0, o = 28; k < nc && o + 8 <= n; k++) { if (be32(d + o) == 1) { m->nseg++; m->nsec += be32(d + o + 48); } if (be32(d + o) == 0xC || be32(d + o) == 0x80000018) m->ndylib++; if (be32(d + o + 4) < 8) return "load commands"; o += be32(d + o + 4); }
    m->seg = xcalloc(m->nseg + 1, sizeof(Seg)); m->sec = xcalloc(m->nsec + 1, sizeof(Sec)); m->dylib = xcalloc(m->ndylib + 1, sizeof(char *)); m->nseg = m->nsec = m->ndylib = 0;
    for (u32 k = 0; k < nc; k++) {
        if (off + 8 > n) return "load commands"; const u8 *c = d + off; u32 cmd = be32(c), size = be32(c + 4); if (off + size > n) return "load commands";
        if (cmd == 1) {
            Seg *s = &m->seg[m->nseg++]; copy16(s->name, c + 8); s->vm = be32(c + 24); s->vs = be32(c + 28); s->off = be32(c + 32); s->fs = be32(c + 36); s->prot = (int)be32(c + 44); s->s0 = m->nsec; s->ns = be32(c + 48);
            if (56 + 68ull * s->ns > size || (u64)s->off + s->fs > n) return "a segment";
            for (u32 i = 0; i < s->ns; i++) {
                const u8 *r = c + 56 + 68 * i; Sec *q = &m->sec[m->nsec++]; copy16(q->name, r); copy16(q->seg, r + 16); q->addr = be32(r + 32); q->size = be32(r + 36); q->off = be32(r + 40); q->flags = be32(r + 56); q->r1 = be32(r + 60); q->r2 = be32(r + 64);
                q->type = q->flags & 255; q->code = !!(q->flags & 0x80000400u);
            }
        } else if (cmd == 0xC || cmd == 0xD || cmd == 0x80000018) {
            char *s = strndup((const char *)c + be32(c + 8), size - be32(c + 8)); if (cmd == 0xD) m->install = s; else m->dylib[m->ndylib++] = s;
        } else if (cmd == 2) { m->symoff = be32(c + 8); nsyms = be32(c + 12); m->stroff = be32(c + 16); m->strsize = be32(c + 20); }
        else if (cmd == 0xB) dy = c + 8;
        else if (cmd == 5 && be32(c + 8) == 1) { m->entry = be32(c + 16); m->has_entry = 1; }
        else if (cmd == 0x11) { m->init = be32(c + 8); m->has_init = 1; }
        off += size;
    }
    if (dy) { u32 v[18]; for (int k = 0; k < 18; k++) v[k] = be32(dy + 4 * k); m->ind = d + v[12]; m->nind = v[13]; m->ext = d + v[14]; m->next = v[15]; m->loc = d + v[16]; m->nloc = v[17]; if ((u64)v[12] + 4ull * v[13] > n || (u64)v[14] + 8ull * v[15] > n || (u64)v[16] + 8ull * v[17] > n) return "relocations"; }
    m->base = m->nseg ? m->seg[0].vm : 0; if (m->flags & 0x20) for (u32 k = 0; k < m->nseg; k++) if (m->seg[k].prot & 2) { m->base = m->seg[k].vm; break; }
    if ((u64)m->symoff + 12ull * nsyms > n || (u64)m->stroff + m->strsize > n) return "symbols";
    m->sym = xcalloc(nsyms + 1, sizeof(Sym)); m->nsym = nsyms; const char *st = (const char *)d + m->stroff; u32 ne = 0;
    u32 empty = name_id("", 0);
    for (u32 k = 0; k < nsyms; k++) {
        const u8 *r = d + m->symoff + 12 * k; Sym *s = &m->sym[k]; u32 x = be32(r); s->type = r[4]; s->sect = r[5]; s->desc = be16(r + 6); s->value = be32(r + 8);
        if (s->type & 0xE0) { s->name = empty; continue; }	/* for debuggers: nobody asks for its name */
        if (x >= m->strsize && x) return "symbol names"; s->name = x ? name_id(st + x, strnlen(st + x, m->strsize - x)) : empty;
        u32 kind = s->type & 0xE; if (s->type & 1 && ((kind == N_SECT || kind == N_ABS) ? !(s->type & 0x10) : kind == N_INDR)) ne++;
    }
    m->exp = xmalloc((ne + 1) * 4); u32 cap = 16; while (cap < ne * 2) cap *= 2; u32 *h = xmalloc(cap * 4); memset(h, 255, cap * 4);
    for (u32 k = 0; k < nsyms; k++) {
        Sym *s = &m->sym[k]; u32 kind = s->type & 0xE; if (s->type & 0xE0 || !(s->type & 1) || !((kind == N_SECT || kind == N_ABS) ? !(s->type & 0x10) : kind == N_INDR)) continue;
        u32 i = s->name * 2654435761u >> 7 & (cap - 1); while (h[i] != ~0u && h[i] != s->name) i = (i + 1) & (cap - 1); if (h[i] == ~0u) { h[i] = s->name; m->exp[m->nexp++] = k; }
    }
    free(h); code_ranges(m); return NULL;
}
static const u8 *thin(const u8 *d, size_t *n) {
    if (*n >= 8 && be32(d) == 0xCAFEBABE) for (u32 k = 0, c = be32(d + 4); k < c && 28 + 20ull * k <= *n; k++) if (be32(d + 8 + 20 * k) == 18) { u32 o = be32(d + 16 + 20 * k), s = be32(d + 20 + 20 * k); if ((u64)o + s > *n) return NULL; *n = s; return d + o; }
    return d;
}
const char *lib_path(const char *sysroot, const char *name, char *buf, size_t n) { while (*name == '/') name++; snprintf(buf, n, "%s/%s", sysroot, name); return buf; }

typedef struct { char *key; Img *m; } Ent; static Ent *cache; static u32 ncache, capcache; static pthread_mutex_t clock_ = PTHREAD_MUTEX_INITIALIZER;
static u32 slot_of(const char *k) { u32 h = 5381; for (const char *p = k; *p; p++) h = h * 33 ^ (u8)*p; h ^= h >> 13; u32 i = h & (capcache - 1); while (cache[i].key && strcmp(cache[i].key, k)) i = (i + 1) & (capcache - 1); return i; }
static int cached(const char *key, Img **m) { pthread_mutex_lock(&clock_); int r = 0; if (capcache) { u32 i = slot_of(key); if (cache[i].key) { *m = cache[i].m; r = 1; } } pthread_mutex_unlock(&clock_); return r; }
static Img *remember(const char *key, Img *m) {
    pthread_mutex_lock(&clock_);
    if ((ncache + 1) * 2 > capcache) { Ent *o = cache; u32 oc = capcache; capcache = oc ? oc * 2 : 4096; cache = xcalloc(capcache, sizeof(Ent)); for (u32 k = 0; k < oc; k++) if (o[k].key) cache[slot_of(o[k].key)] = o[k]; free(o); }
    u32 i = slot_of(key); if (!cache[i].key) { cache[i].key = xstrdup(key); cache[i].m = m; ncache++; } m = cache[i].m; pthread_mutex_unlock(&clock_); return m;
}
static const char *tail(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
Img *img_open(const char *sysroot, const char *name) {
    char p[2048]; lib_path(sysroot, name, p, sizeof p); Img *m; if (cached(p, &m)) return m;
    int fd = open(p, O_RDONLY); struct stat st; if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || !st.st_size) { if (fd >= 0) close(fd); return remember(p, NULL); }
    const u8 *d = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); if (d == MAP_FAILED) die("%s: cannot be mapped", p);
    m = xcalloc(1, sizeof *m); m->n = (size_t)st.st_size; m->d = thin(d, &m->n); m->path = xstrdup(p); m->load = xstrdup(name); m->base_name = tail(m->path); if (!m->d) die("%s: damaged", p);
    const char *e = parse(m); if (e) die("%s: %s", p, e); return remember(p, m);
}
/* the image as dyld would have moved it by delta: macho.py slide() */
Img *img_slid(Img *m, u32 delta) {
    char key[2100]; snprintf(key, sizeof key, "%s@%x", m->path, delta); Img *r; if (cached(key, &r)) return r;
    u8 *d = xmalloc(m->n); memcpy(d, m->d, m->n);
    #define FOFF(a, o) do { o = ~(size_t)0; for (u32 q_ = 0; q_ < m->nseg; q_++) if (m->seg[q_].vm <= (a) && (a) - m->seg[q_].vm < m->seg[q_].fs) { o = m->seg[q_].off + (size_t)((a) - m->seg[q_].vm); break; } } while (0)
    for (u32 i = 0; i < m->nloc; ) {
        u32 w0 = be32(m->loc + 8 * i), w1 = be32(m->loc + 8 * i + 4), type, len, pcrel, ra; size_t o;
        if (w0 >> 31) { type = w0 >> 24 & 15; len = w0 >> 28 & 3; pcrel = w0 >> 30 & 1; ra = w0 & 0xFFFFFF; } else { ra = w0; type = w1 & 15; len = w1 >> 5 & 3; pcrel = w1 >> 7 & 1; }
        int paired = (type >= 4 && type <= 8) || type == 10 || type == 11 || type == 12 || type == 14 || type == 15;
        u32 at = m->base + ra; FOFF(at, o);
        if (o != ~(size_t)0 && !pcrel) {
            if ((type == 0 || type == 9) && len == 2) wbe32(d + o, be32(d + o) + delta);
            else if (type >= 4 && type <= 7 && i + 1 < m->nloc) {
                u32 other = be32(m->loc + 8 * (i + 1)) & 0xFFFF, ins = be32(d + o);
                if (type == 4 || type == 6) { u32 full = ((ins & 0xFFFF) << 16) + (other < 0x8000 || type == 4 ? other : other - 0x10000), nw = full + delta, hi = type == 4 ? nw >> 16 : (nw + 0x8000) >> 16; wbe32(d + o, (ins & 0xFFFF0000) | (hi & 0xFFFF)); }
                else { u32 nw = ((other << 16) | (ins & 0xFFFF)) + delta, mask = type == 5 ? 0xFFFF : 0xFFFC; wbe32(d + o, (ins & ~mask) | (nw & mask)); }
            }
        }
        i += paired ? 2 : 1;
    }
    for (u32 q = 0; q < m->nsec; q++) if (m->sec[q].type == 6 || m->sec[q].type == 7) for (u32 k = 0; k < m->sec[q].size / 4; k++) {
        u32 e = m->sec[q].r1 + k < m->nind ? be32(m->ind + 4 * (m->sec[q].r1 + k)) : 0; if (e >> 30 != 2) continue; size_t o; u32 at = m->sec[q].addr + 4 * k; FOFF(at, o); if (o != ~(size_t)0 && be32(d + o)) wbe32(d + o, be32(d + o) + delta); }
    u32 nc = be32(d + 16); size_t off = 28;
    for (u32 k = 0; k < nc; k++) { u32 cmd = be32(d + off); if (cmd == 1) { wbe32(d + off + 24, be32(d + off + 24) + delta); for (u32 q = 0, c = be32(d + off + 48); q < c; q++) { size_t so = off + 56 + 68 * q + 32; wbe32(d + so, be32(d + so) + delta); } } else if (cmd == 0x11) wbe32(d + off + 8, be32(d + off + 8) + delta); off += be32(d + off + 4); }
    for (u32 k = 0; k < m->nsym; k++) { size_t o = m->symoff + 12 * (size_t)k; if ((d[o + 4] & 0xE) == N_SECT && !(d[o + 4] & 0xE0)) wbe32(d + o + 8, be32(d + o + 8) + delta); }
    r = xcalloc(1, sizeof *r); r->d = d; r->n = m->n; r->path = m->path; r->load = m->load; r->base_name = m->base_name; const char *e = parse(r); if (e) die("%s moved: %s", m->path, e); return remember(key, r);
}
