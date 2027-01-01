/* Cheetah "Rosetta" tier 1 runtime: the translation cache, the background translator, apply-on-quit.
 *
 * Included by rt_interp.c (so it shares the interpreter and rt_core statics). i386 Cheetah builds only.
 *
 * Life of an app:
 *   launch      the cache file for this app (/private/var/tmp/ppcx/<app>.ptx) is loaded; misses in rt_call look
 *               there (content-addressed: a region matches wherever the same instruction words are) before the
 *               interpreter runs anything
 *   while open  every function the interpreter enters is queued; a background native thread translates it to
 *               i386 code (xlat_emit.c) and writes progress to /private/var/tmp/ppcx/status (the menu-bar badge)
 *   quit        the regions translated this run are merged with the loaded ones into <app>.ptx.new, synced and
 *               renamed over <app>.ptx: the next launch runs them natively
 *
 * /etc/ppcx.off turns tiers 0 and 1 off; /etc/ppcx.nolive keeps this run's translations for the next launch only
 * (by default they are also installed as soon as they are made).
 */
#include "xlat_emit.c"

#include "../cheetah/translate/ptx.h"	/* the cache format, shared with tenlives-translate */
#define XREC_OFFS(r) ((const int32_t *)((const struct xrec *)(r) + 1))
#define XREC_NATIVE(r) ((const uint32_t *)(XREC_OFFS(r) + (r)->n))
#define XREC_REL(r) ((const struct xe_reloc *)(XREC_NATIVE(r) + (r)->n))
#define XREC_CODE(r) ((const uint8_t *)(XREC_REL(r) + (r)->nrel))

struct xinst { uint32_t A; const struct xrec *rec; uint8_t *code; };	/* a region installed at guest address A */

static int xlat_on, xlat_live, xlat_stop, xlat_pid;
static void (*rt_xlat_find_quiet(uint32_t A))(void);
static char xlat_app[64], xlat_path[160];
static uint32_t xlat_helper[XH_COUNT];

/* ------------------------------------------------------------------ hashing */
static uint32_t fnv(uint32_t h, uint32_t v) {
    for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFF; h *= 16777619u; }
    return h;
}
static uint32_t xkey(uint32_t A, uint32_t k) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < k; i++) h = fnv(h, L32(A + 4 * i));
    return h ^ (k * 0x9E3779B9u);
}
static uint32_t xfull(const struct xrec *r, uint32_t A) {
    uint32_t h = 2166136261u;
    const int32_t *o = XREC_OFFS(r);
    for (uint32_t i = 0; i < r->n; i++) { h = fnv(h, (uint32_t)o[i]); h = fnv(h, L32(A + (uint32_t)o[i])); }
    return h;
}

/* Is the code at A the one this record was made from? The record can be longer than what is there: a function that begins the same but is shorter, near
 * the end of a small plug-in, and the comparison ran off the end of the app's memory (Jan 1, 2027: iTunes 1.1.1, added after the installation, quit while it
 * loaded its plug-ins). Memory that is not there = another function. Nothing is done here that a jump out of the middle would leave half done. */
static int xsame(const struct xrec *r, uint32_t A) {
    jmp_buf pj, *const outer = C.probe_jmp;
    if (_setjmp(pj)) {
        static int said;
        C.probe_jmp = outer;
        if (said < 4) { said++; rt_log("[ppcx] %08x is not the saved function of %u instructions: the app's memory ends before that\n", A, r->n); }
        return 0;
    }
    C.probe_jmp = &pj; __asm__ volatile ("" ::: "memory");
    uint32_t h = xfull(r, A); __asm__ volatile ("" ::: "memory");
    C.probe_jmp = outer;
    return h == r->fullhash;
}
/* the key of the first k instructions at A; 0: there are not that many (the first one is there, and with it the rest of its page) */
static int xkey_at(uint32_t A, uint32_t k, uint32_t *key) {
    if ((A & 4095) + 4 * k <= 4096) { *key = xkey(A, k); return 1; }
    jmp_buf pj, *const outer = C.probe_jmp;
    if (_setjmp(pj)) { C.probe_jmp = outer; return 0; }
    C.probe_jmp = &pj; __asm__ volatile ("" ::: "memory");
    uint32_t h = xkey(A, k); __asm__ volatile ("" ::: "memory");
    C.probe_jmp = outer;
    *key = h;
    return 1;
}

/* ------------------------------------------------------------------ the index of loaded regions */
static struct ptx_ent *xidx;		/* open addressing by key; off 0 = free slot */
static uint32_t xidx_cap;
static const uint8_t *xfile;		/* the mapped .ptx */
static uint32_t xfile_len, xfile_count;
static void xidx_add(uint32_t key, uint32_t off) {
    uint32_t h = key % xidx_cap;
    while (xidx[h].off) h = (h + 1) % xidx_cap;
    xidx[h].key = key; xidx[h].off = off;
}

/* installed copies: A -> xinst (never freed: code may be running) */
static struct xinst **xins;
static uint32_t xins_cap = 131072, xins_n;	/* a big app runs tens of thousands of functions */
static volatile int xins_lock;
/* executable memory for installed translations (bump allocator; code is never freed: it may be running) */
static uint8_t *xcode_cur, *xcode_end;
static uint8_t *xlat_code_alloc(uint32_t n) {	/* called with xins_lock held */
    n = (n + 15) & ~15u;
    if (xcode_cur + n > xcode_end) {
        uint32_t chunk = n > (1u << 20) ? n : (1u << 20);
        uint8_t *p = mmap(0, chunk, 7 /* PROT_READ|PROT_WRITE|PROT_EXEC */, 0x1002 /* MAP_ANON|MAP_PRIVATE */, -1, 0);
        if (p == (uint8_t *)-1) return 0;
        xcode_cur = p; xcode_end = p + chunk;
    }
    uint8_t *r = xcode_cur; xcode_cur += n;
    return r;
}
static void (*xlat_install(const struct xrec *r, uint32_t A))(void) {
    RT_LOCK(xins_lock);
    uint32_t h = (A >> 2) % xins_cap;
    for (uint32_t i = 0; i < xins_cap; i++, h = (h + 1) % xins_cap) {
        struct xinst *e = xins[h];
        if (!e) break;
        if (e->A == A && e->rec == r) { __sync_lock_release(&xins_lock); return (void (*)(void))(uintptr_t)e->code; }
    }
    if (xins_n * 2 >= xins_cap) { __sync_lock_release(&xins_lock); return 0; }	/* full: stay interpreted */
    struct xinst *e = malloc(sizeof *e);
    uint8_t *code = xlat_code_alloc(r->codelen);
    if (!e || !code) { __sync_lock_release(&xins_lock); return 0; }
    __builtin_memcpy(code, XREC_CODE(r), r->codelen);
    const struct xe_reloc *rel = XREC_REL(r);
    for (uint32_t i = 0; i < r->nrel; i++) {
        uint32_t v;
        if (rel[i].kind == XR_GPC) v = A + (uint32_t)rel[i].val;
        else if (rel[i].kind == XR_HELPER) v = xlat_helper[rel[i].arg];
        else v = (uint32_t)(uintptr_t)e;
        __builtin_memcpy(code + rel[i].off, &v, 4);
    }
    e->A = A; e->rec = r; e->code = code;
    xins[h] = e; xins_n++;
    __sync_lock_release(&xins_lock);
    return (void (*)(void))(uintptr_t)code;
}

/* translations made during this run (live mode): same lookup, filled by the worker */
#define XLIVE_CAP 32768u
static const struct xrec *volatile xlive[XLIVE_CAP];
static uint32_t xlive_n;

static const struct xrec *xlat_match(const struct xrec *const volatile *tab, uint32_t cap, uint32_t A, uint32_t w0) {
    for (uint32_t k = 4; k >= 1; k--) {
        uint32_t key, h;
        if (!xkey_at(A, k, &key)) continue;
        h = key % cap;
        for (uint32_t i = 0; i < cap; i++, h = (h + 1) % cap) {
            const struct xrec *r = tab[h];
            if (!r) break;
            if (r->key != key || r->k != k || r->entry_word != w0) continue;
            if (xsame(r, A)) return r;
        }
    }
    return 0;
}

/* the same lookup in the saved file: only records whose key matches are touched (each may be a page-in) */
static const struct xrec *xlat_match_file(uint32_t A, uint32_t w0) {
    for (uint32_t k = 4; k >= 1; k--) {
        uint32_t key, h;
        if (!xkey_at(A, k, &key)) continue;
        h = key % xidx_cap;
        for (uint32_t i = 0; i < xidx_cap; i++, h = (h + 1) % xidx_cap) {
            if (!xidx[h].off) break;
            if (xidx[h].key != key) continue;
            const struct xrec *r = (const struct xrec *)(xfile + xidx[h].off);
            if (r->key != key || r->k != k || r->entry_word != w0 || r->size > xfile_len - xidx[h].off) continue;
            if (xsame(r, A)) return r;
        }
    }
    return 0;
}

/* rt_call / interpreter: a translation for guest code at A, or 0 */
static void (*rt_xlat_find(uint32_t A))(void) {
    if (!xlat_on) return 0;
    uint32_t w0 = L32(A);
    const struct xrec *r = xidx_cap ? xlat_match_file(A, w0) : 0;
    int cached = r != 0;
    if (!r && xlat_live && xlive_n) r = xlat_match(xlive, XLIVE_CAP, A, w0);
    if (!r) return 0;
    void (*fn)(void) = xlat_install(r, A);
    if (fn) {
        static int logged;
        if (logged++ < 16) rt_log("[ppcx] running %08x natively (%s translation, %u instructions)\n", A, cached ? "saved" : "new", r->n);
    }
    return fn;
}
static void (*rt_xlat_find_quiet(uint32_t A))(void) {	/* already translated (saved or this run)? */
    uint32_t w0 = L32(A);
    if (xidx_cap && xlat_match_file(A, w0)) return (void (*)(void))1;
    if (xlive_n && xlat_match(xlive, XLIVE_CAP, A, w0)) return (void (*)(void))1;
    return 0;
}

/* ------------------------------------------------------------------ helpers called by translated code */
static int rt_x_op(uint32_t pc, uint32_t w) { return rt_interp_op(pc, w); }
static int rt_x_call(uint32_t t, uint32_t nxt, uint32_t pc) { int r = interp_call(t & ~3u, nxt, pc); if (r == 2) { C.sj_region = 1; r = 0; } return r; }
/* a jump out of the region: the region returns, rt_call's loop goes on at t (see I_JUMP) */
static void rt_x_tail(uint32_t t) { t &= ~3u; if (!C.sj_region) C.tail_pc = t; else if (interp_is_native(t)) rt_call(t); else rt_interp(t); }
static int rt_x_sc(uint32_t pc) { return rt_sc(pc); }
static uint32_t rt_x_bctr(struct xinst *e, uint32_t A) {
    uint32_t t = C.ctr & ~3u;
    if (t == (C.lr & ~3u)) { C.ret = C.lr; return 0; }
    const struct xrec *r = e->rec;
    int32_t off = (int32_t)(t - A);
    const int32_t *o = XREC_OFFS(r);
    uint32_t lo = 0, hi = r->n;
    while (lo < hi) {
        uint32_t m = (lo + hi) / 2;
        if (o[m] == off) return (uint32_t)(uintptr_t)(e->code + XREC_NATIVE(r)[m]);
        if (o[m] < off) lo = m + 1; else hi = m;
    }
    rt_x_tail(t);
    return 0;
}

/* ------------------------------------------------------------------ this run's new regions */
static struct xrec **xnew;		/* this run's regions, each its own allocation (live lookups point into them) */
static uint32_t xnew_len, xnew_cap, xnew_count;	/* bytes, slots, regions */
static volatile int xnew_lock;

/* queue of interpreted entries (any thread pushes, the worker pops) */
#define XQ 8192
static uint32_t xq[XQ];
static volatile uint32_t xq_head, xq_tail;
static volatile int xq_lock;
static volatile uint32_t xq_total, xq_done;
/* discovered (not yet run) call targets: translated when the run queue is empty -- the whole app over time */
#define XD 65536
static uint32_t xd[XD], xd_seen[2 * XD];
static uint32_t xd_head, xd_tail;		/* worker thread only */
static volatile int xlat_spawned;
static void xlat_spawn(void);
static void rt_xlat_note(uint32_t pc) {
    if (!xlat_on) return;
    RT_LOCK(xq_lock);
    if (xq_head - xq_tail < XQ) { xq[xq_head % XQ] = pc; xq_head++; xq_total++; }
    __sync_lock_release(&xq_lock);
    if (!xlat_spawned && __sync_bool_compare_and_swap(&xlat_spawned, 0, 1)) xlat_spawn();
}
static int xd_mark(uint32_t pc) {		/* 1 if new */
    uint32_t h = (pc >> 2) * 2654435761u;
    for (uint32_t i = 0; i < 64; i++) {
        uint32_t *s = &xd_seen[(h + i) % (2 * XD)];
        if (*s == pc) return 0;
        if (!*s) { *s = pc; return 1; }
    }
    return 0;
}

static uint32_t xrd(void *ctx, uint32_t a, int *ok) { (void)ctx; *ok = 1; return L32(a); }

static int xlat_quiet;	/* a command-line tool: nothing in the menu bar ("chown translated" while one works in Terminal) */
static void xlat_write_status(int final) {
    if (xlat_quiet) return;
    char tmp[200], buf[160];
    snprintf(tmp, sizeof tmp, PPCX_DIR "/status.%d", getpid());
    uint32_t total = xq_total, done = xq_done;
    int pct = total ? (int)((uint64_t)done * 100 / total) : 100;
    struct timeval tv; gettimeofday(&tv, 0);
    int n = snprintf(buf, sizeof buf, "%s\t%d\t%u\t%u\t%ld\t%s\n", xlat_app, pct, done, total, (long)tv.tv_sec,
                     final ? "applied" : "translating");
    int fd = open(tmp, 0x601 /* O_WRONLY|O_CREAT|O_TRUNC */, 0666);
    if (fd < 0) return;
    write(fd, buf, (size_t)n);
    close(fd);
    rename(tmp, PPCX_DIR "/status");
}

extern jmp_buf rt_worker_jb; extern volatile uintptr_t rt_worker_sp; extern volatile uint32_t rt_worker_fault[2];	/* bridge_posix.c */
static volatile int xw_locked;	/* the translator thread holds xnew_lock */
/* translate one entry; returns 1 if a region was added */
static int xlat_one(uint32_t A, struct xe *x, uint32_t *work) {
    if (rt_xlat_find_quiet(A)) return 0;
    x->entry = A;
    int e = xe_translate(x, work, 2048);
    if (e) { static int logged; if (logged++ < 8) rt_log("[ppcx] %08x: not translated (%d)\n", A, e); return 0; }
    /* contiguous prefix from the entry for the key */
    uint32_t k = 0;
    { int i = xe_index(x, A); while (i >= 0 && (uint32_t)i < x->n && k < 4 && x->pcs[i] == A + 4 * k) { k++; i++; } }
    if (!k) return 0;
    uint32_t sz = sizeof(struct xrec) + 8 * x->n + sizeof(struct xe_reloc) * x->nrel + x->len;
    sz = (sz + 3) & ~3u;
    if (xnew_len + sz > (48u << 20)) return 0;	/* cache size cap */
    struct xrec *r = malloc(sz);
    if (!r) return 0;
    r->size = sz; r->k = k; r->key = xkey(A, k); r->n = x->n; r->nrel = x->nrel; r->codelen = x->len; r->entry_word = L32(A);
    int32_t *o = (int32_t *)(r + 1);
    for (uint32_t i = 0; i < x->n; i++) o[i] = (int32_t)(x->pcs[i] - A);
    uint32_t *nat = (uint32_t *)(o + x->n);
    for (uint32_t i = 0; i < x->n; i++) nat[i] = x->native[i];
    struct xe_reloc *rel = (struct xe_reloc *)(nat + x->n);
    __builtin_memcpy(rel, x->rel, sizeof *rel * x->nrel);
    uint8_t *code = (uint8_t *)(rel + x->nrel);
    __builtin_memcpy(code, x->code, x->len);
    for (uint32_t i = 0; i < x->nrel; i++) if (rel[i].kind == XR_GPC) __builtin_memcpy(code + rel[i].off, &rel[i].val, 4);
    r->fullhash = xfull(r, A);
    RT_LOCK(xnew_lock);
    xw_locked = 1;
    if (xnew_count >= xnew_cap) {
        uint32_t nc = xnew_cap ? 2 * xnew_cap : 4096;
        struct xrec **p = realloc(xnew, nc * sizeof *p);
        if (!p) { xw_locked = 0; __sync_lock_release(&xnew_lock); free(r); return 0; }
        xnew = p; xnew_cap = nc;
    }
    xnew[xnew_count++] = r; xnew_len += sz;
    if (xlat_live && xlive_n * 2 < XLIVE_CAP) {
        uint32_t h = r->key % XLIVE_CAP;
        while (xlive[h]) h = (h + 1) % XLIVE_CAP;
        xlive[h] = r; xlive_n++;
        __sync_fetch_and_add(&xlat_gen, 1);
    }
    xw_locked = 0;
    __sync_lock_release(&xnew_lock);
    return 1;
}

static __attribute__((noreturn)) void xlat_worker(void) {
    static struct xe x;
    static uint32_t work[2048];
    static struct xe_reloc rel[16384];
    static struct xe_fix fix[16384];
    static uint32_t calls[256];
    x.cap = 1u << 20; x.code = malloc(x.cap);
    x.pcs = malloc(4 * XE_MAX_INSNS); x.native = malloc(4 * (2 * XE_MAX_INSNS + 1));
    x.rel = rel; x.relcap = 16384; x.fix = fix; x.fixcap = 16384; x.calls = calls; x.callcap = 256;
    x.rd = xrd; x.ctx = 0;
    x.off_r = (unsigned)offsetof(cpu_t, r); x.off_cr = (unsigned)offsetof(cpu_t, cr); x.off_lr = (unsigned)offsetof(cpu_t, lr);
    x.off_ctr = (unsigned)offsetof(cpu_t, ctr); x.off_xer = (unsigned)offsetof(cpu_t, xer); x.off_ret = (unsigned)offsetof(cpu_t, ret);
    x.cpu_mask = ~(uint32_t)(RT_STACK_ALIGN - 1);
    static struct timeval last;			/* static: they survive the longjmp below */
    static uint32_t last_done, faults;
    static volatile uint32_t cur;
    if (_setjmp(rt_worker_jb)) {		/* the code at cur is gone (or half of it): skip it */
        if (xw_locked) { xw_locked = 0; __sync_lock_release(&xnew_lock); }
        if (faults++ < 6) rt_log("[ppcx] %08x: went away while being translated, skipped (signal %u, host eip %08x)\n", cur, rt_worker_fault[0], rt_worker_fault[1]);
        if (faults > 2000) xlat_stop = 1;
        __sync_fetch_and_add(&xq_done, 1);
    }
    { int here; rt_worker_sp = (uintptr_t)&here; }
    for (;;) {
        uint32_t pc = 0;
        RT_LOCK(xq_lock);
        if (xq_tail != xq_head) { pc = xq[xq_tail % XQ]; xq_tail++; }
        __sync_lock_release(&xq_lock);
        int discovered = 0;
        if (!pc && xd_tail != xd_head) { pc = xd[xd_tail % XD]; xd_tail++; discovered = 1; }
        if (pc && !xlat_stop && x.code && x.pcs && x.native) {
            cur = pc;
            if (!discovered) xd_mark(pc);
            x.ncalls = 0;
            xlat_one(pc, &x, work);
            __sync_fetch_and_add(&xq_done, 1);
            for (uint32_t i = 0; i < x.ncalls; i++) {	/* callees: translate them too (no live table lookups here) */
                uint32_t t = x.calls[i];
                if ((t & 3) || t < 0x1000 || t >= 0xc0000000u /* no program memory there: a fault */ || lookup(t) || xd_head - xd_tail >= XD || !xd_mark(t)) continue;
                xd[xd_head % XD] = t; xd_head++;
                __sync_fetch_and_add(&xq_total, 1);
            }
        }
        struct timeval tv; gettimeofday(&tv, 0);
        if (!xlat_stop && xq_done != last_done && (tv.tv_sec != last.tv_sec || (!pc && xq_done == xq_total))) {
            last = tv; last_done = xq_done; xlat_write_status(0);
        }
        if (!pc || xlat_stop) { struct timespec ts = {0, 200000000}; nanosleep(&ts, 0); }
    }
}

/* ------------------------------------------------------------------ load, save */
/* everybody may write in the folder: a program of root's only uses a file that root made */
static int xlat_trusted(void) {
    struct stat st;
    return geteuid() != 0 || lstat(xlat_path, &st) != 0 || ((st.st_mode & 0170000) == 0100000 && st.st_uid == 0);
}
static void xlat_load(void) {
    int fd = xlat_trusted() ? open(xlat_path, 0) : -1;
    if (fd < 0) return;
    struct stat st; struct ptx_head h;
    if (fstat(fd, &st) || st.st_size < (long)sizeof h || st.st_size > (long)(2 * PTX_MAX - 1) || read(fd, &h, sizeof h) != sizeof h) { close(fd); return; }
    uint32_t len = (uint32_t)st.st_size;
    if (h.magic != PTX_MAGIC || h.version != PTX_VERSION) { rt_log("[ppcx] %s: other translator version, ignored\n", xlat_path); close(fd); return; }
    if (!h.count || h.index > len || h.count > (len - h.index) / sizeof(struct ptx_ent) || (h.index & 3)) { close(fd); return; }
    uint8_t *m = mmap(0, len, 1 /* PROT_READ */, 2 /* MAP_PRIVATE */, fd, 0);
    close(fd);
    if (m == (uint8_t *)-1) { rt_log("[ppcx] %s: cannot be mapped\n", xlat_path); return; }
    xidx = calloc(2 * h.count + 64, sizeof *xidx);
    if (!xidx) { munmap(m, len); return; }
    xidx_cap = 2 * h.count + 64;
    xfile = m; xfile_len = len;
    const struct ptx_ent *e = (const struct ptx_ent *)(m + h.index);
    for (uint32_t i = 0; i < h.count; i++)
        if (e[i].off >= sizeof h && !(e[i].off & 3) && e[i].off <= len - sizeof(struct xrec)) { xidx_add(e[i].key, e[i].off); xfile_count++; }
    rt_log("[ppcx] %s: %u translated regions, %u KB\n", xlat_path, xfile_count, len >> 10);
}

/* write all of b */
static int xlat_put(int fd, const void *b, uint32_t n) {
    const uint8_t *p = b;
    while (n) { long w = write(fd, p, n > (1u << 20) ? (1u << 20) : n); if (w <= 0) return 0; p += w; n -= (uint32_t)w; }
    return 1;
}

/* exit: append this run's regions to the app's file (the "apply"); see ptx.h for the order that keeps it whole */
static void rt_xlat_exit(void) {
    if (!xlat_on || xlat_stop || getpid() != xlat_pid) return;	/* a forked child does not apply */
    xlat_stop = 1;
    RT_LOCK(xnew_lock);
    if (!xnew_count) { __sync_lock_release(&xnew_lock); return; }	/* nothing new: leave the status file (another app's) */
    int fd = !xlat_trusted() ? -1 : open(xlat_path, 0x222 /* O_RDWR|O_CREAT|O_EXLOCK: another copy of the app may be quitting too */, 0644);
    if (fd >= 0) {
        struct stat st; struct ptx_head h = { 0 };
        uint32_t len = 0, old = 0;
        struct ptx_ent *e = 0;
        int ok = fstat(fd, &st) == 0;
        if (ok) len = (uint32_t)st.st_size;
        if (ok && len >= sizeof h && read(fd, &h, sizeof h) == sizeof h && h.magic == PTX_MAGIC && h.version == PTX_VERSION &&
            h.index <= len && h.count <= (len - h.index) / sizeof *e) old = h.count;
        else { len = sizeof h; }						/* new file, or another version's: start over */
        e = malloc((old + xnew_count) * sizeof *e);
        ok = ok && e && len < PTX_MAX;
        if (ok && old) ok = lseek(fd, h.index, 0) == h.index && read(fd, e, old * sizeof *e) == (long)(old * sizeof *e);
        len = (len + 3) & ~3u;
        if (ok) ok = lseek(fd, len, 0) == len;
        for (uint32_t i = 0; ok && i < xnew_count; i++) {
            ok = xlat_put(fd, xnew[i], xnew[i]->size);
            e[old + i].key = xnew[i]->key; e[old + i].off = len; len += xnew[i]->size;
        }
        if (ok) ok = xlat_put(fd, e, (old + xnew_count) * sizeof *e) && fsync(fd) == 0;
        if (ok) {
            struct ptx_head nh = { PTX_MAGIC, PTX_VERSION, old + xnew_count, len };
            ok = lseek(fd, 0, 0) == 0 && write(fd, &nh, sizeof nh) == sizeof nh;
        }
        close(fd);
        if (ok) {
            rt_log("[ppcx] applied: %u new translated regions for %s (%u in all)\n", xnew_count, xlat_app, old + xnew_count);
            xlat_write_status(1);
        }
    }
    __sync_lock_release(&xnew_lock);
}

extern int rt_spawn_native_thread(void (*fn)(void));
static int xlat_whole;		/* a PowerPC app (not one of the system's translated programs) */
/* First launch of this version of the app: tenlives-translate translates all of it before it starts, with the
 * "Translating" window (tenlives-menus) showing how far it is. Anything that goes wrong there: the app simply starts
 * as before (interpreter + background translator). */
static void xlat_ahead(const char *path) {
    static const char tool[] = "/usr/libexec/tenlives-translate";
    struct stat st;
    const char *base = strrchr(path, '/'); base = base ? base + 1 : path;
    for (unsigned k = 0; k < NPEF; k++) {	/* Internet Explorer, iTunes, ...: translated with the system, nothing to do */
        const char *n = PEF_TABLE[k].name; size_t l = 0;
        if (!n) continue;
        while (n[l] && n[l] != '#') l++;
        if (l && !strncmp(n, base, l) && !base[l]) return;
    }
    if (access("/etc/ppcx.noahead", 0) == 0 || access(tool, 1) || stat(path, &st) || ptx_is_done(xlat_app, &st)) return;
    rt_log("[ppcx] %s: translating all of it first\n", xlat_app);
    pid_t p = fork();
    if (p == 0) {
        char *av[] = { (char *)tool, (char *)path, 0 }, *ev[] = { 0 };
        execve(tool, av, ev);
        _exit(127);
    }
    int stt = -1;
    if (p > 0) while (wait4(p, &stt, 0, 0) < 0 && errno == 4 /* EINTR */) {}
    rt_log("[ppcx] %s: translator ended (%x)\n", xlat_app, (unsigned)stt);
}
static void xlat_init(int argc, char **argv) {
    if (rt_interp_disabled) return;
    xlat_helper[XH_OP] = (uint32_t)(uintptr_t)rt_x_op;
    xlat_helper[XH_CALL] = (uint32_t)(uintptr_t)rt_x_call;
    xlat_helper[XH_TAIL] = (uint32_t)(uintptr_t)rt_x_tail;
    xlat_helper[XH_BCTR] = (uint32_t)(uintptr_t)rt_x_bctr;
    xlat_helper[XH_SC] = (uint32_t)(uintptr_t)rt_x_sc;
    xins = calloc(xins_cap, sizeof *xins);
    if (!xins) return;
    /* the app: LaunchCFMApp runs CFM apps (argv[1] is the app), everything else is itself */
    const char *p = rt_exec_path ? rt_exec_path : (argc > 0 ? argv[0] : "app");
    { const char *b = strrchr(p, '/'); b = b ? b + 1 : p;
      if (!strncmp(b, "LaunchCFMApp", 12) && argc > 1 && argv[1]) { p = argv[1]; xlat_whole = 1; }
      /* only real apps: a PowerPC command-line tool (ls, grep) just starts, without a window */
      if (ppcx_app) for (const char *q = p; *q; q++) if (!strncmp(q, ".app/", 5)) { xlat_whole = 1; break; } }
    { int app = xlat_whole; for (const char *q = p; *q && !app; q++) app = !strncmp(q, ".app/", 5); xlat_quiet = !app; }
    ptx_app_name(p, xlat_app, sizeof xlat_app);
    /* every user's apps are kept there. Without the chmod the folder was 755: root's own programs (loginwindow) make it first, and mkdir takes the umask off.
     * No app that somebody added after the installation could be saved: translated again at every start, and its functions interpreted (Jan 1, 2027) */
    mkdir(PPCX_DIR, 0777); chmod(PPCX_DIR, 0777);
    snprintf(xlat_path, sizeof xlat_path, PPCX_DIR "/%s.ptx", xlat_app);
    xlat_live = access("/etc/ppcx.nolive", 0) != 0;	/* default: translations also speed up the run that made them */
    if (xlat_whole) xlat_ahead(p);
    xlat_load();
    xlat_on = 1; xlat_pid = getpid();
}
static void xlat_spawn(void) {	/* the first interpreted function starts the background translator */
    if (getpid() != xlat_pid) { xlat_on = 0; return; }	/* forked child: no worker, interpreter only */
    if (rt_spawn_native_thread(xlat_worker)) { rt_log("[ppcx] no background translator thread\n"); xlat_on = 0; return; }
    rt_log("[ppcx] background translator started for %s (cache %s)\n", xlat_app, xlat_path);
}
