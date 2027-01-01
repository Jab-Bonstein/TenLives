/* tenlives-translate -- translates a whole PowerPC app before it opens (Cheetah x86, native i386; also builds on this Mac).
 *
 *   tenlives-translate <app executable>        (run by ppcx-launch / LaunchCFMApp, see rt_xlat.c xlat_ahead())
 *
 * The runtime's own background translator (rt_xlat.c) only knows the code the app has reached so far. This program
 * reads the app's files instead -- the executable plus every PowerPC library and plug-in inside its bundle -- so the
 * amount of work is known from the start: that is what makes a real progress bar and time estimate possible.
 *
 * Output: /private/var/tmp/ppcx/<App>.ptx (the cache rt_xlat.c loads; same code generator, same format) and <App>.done
 * ("this version of the app is translated": its size and date). Progress goes to /private/var/tmp/ppcx/progress, which
 * tenlives-menus turns into the "Translating" window. SIGUSR1 (the window's Open Now button) = save what is there, stop.
 */
#include "xlate_sys.h"
#define RT_THREADS
#include "../../runtime/rt.h"
#undef C
#include "../../runtime/xlat_emit.c"
#include "ptx.h"

/* ------------------------------------------------------------------ files */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }

static uint8_t *read_file(const char *path, uint32_t *len) {
    int fd = open(path, O_RDONLY, 0);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) || st.st_size < 64 || st.st_size > (200 << 20)) { close(fd); return 0; }
    uint8_t *b = big_alloc((size_t)st.st_size);
    long got = 0;
    while (b && got < (long)st.st_size) { long n = read(fd, b + got, (size_t)(st.st_size - got)); if (n <= 0) break; got += n; }
    close(fd);
    if (!b || got != (long)st.st_size) return 0;
    *len = (uint32_t)st.st_size;
    return b;
}

/* ------------------------------------------------------------------ code sections of all files */
struct image { const uint8_t *f; uint32_t len; };
struct sect {
    uint32_t addr, n;			/* guest address of the first word, words */
    const uint8_t *p;
    uint8_t *flags;			/* per word: F_* */
    int image;
};
enum { F_COVERED = 1, F_ENTRY = 2, F_DONE = 4, F_DATA = 8, F_TABLE = 16, F_FIRST = 32 };
#define MAXSECT 512
static struct sect S[MAXSECT];
static int ns, nimages;
static uint32_t total_words;

static struct sect *cur;		/* the section being translated; others of the same image are looked up */
static struct sect *sect_of(int image, uint32_t a) {
    if (cur && cur->image == image && a - cur->addr < 4 * cur->n) return cur;
    for (int i = 0; i < ns; i++) if (S[i].image == image && a - S[i].addr < 4 * S[i].n) return &S[i];
    return 0;
}
static uint32_t rd(void *ctx, uint32_t a, int *ok) {
    (void)ctx;
    struct sect *s = sect_of(cur->image, a);
    if (!s || (a & 3)) { *ok = 0; return 0; }
    *ok = 1; return be32(s->p + (a - s->addr));
}
static void add_sect(int image, uint32_t addr, const uint8_t *p, uint32_t bytes) {
    if (ns >= MAXSECT || bytes < 16) return;
    struct sect *s = &S[ns];
    s->addr = addr; s->n = bytes / 4; s->p = p; s->image = image;
    s->flags = big_alloc(s->n);
    if (!s->flags) return;
    ns++; total_words += s->n;
}
static void entry(int image, uint32_t a) {
    if (a & 3) return;
    struct sect *s = sect_of(image, a);
    if (s) s->flags[(a - s->addr) / 4] |= F_ENTRY;
}

static void add_macho(const uint8_t *f, uint32_t len) {
    if (len >= 8 && be32(f) == 0xCAFEBABEu) {
        uint32_t n = be32(f + 4), i;
        for (i = 0; i < n && n < 32 && 8 + 20 * (i + 1) <= len; i++) {
            const uint8_t *a = f + 8 + 20 * i;
            if (be32(a) == 18 && be32(a + 8) < len && be32(a + 12) <= len - be32(a + 8)) { len = be32(a + 12); f += be32(a + 8); break; }
        }
        if (i >= n || n >= 32) return;
    }
    if (len < 28 || be32(f) != 0xFEEDFACEu || be32(f + 4) != 18) return;
    int im = nimages++, first = ns;
    uint32_t nc = be32(f + 16), off = 28;
    for (uint32_t i = 0; i < nc && off + 8 <= len; i++) {			/* code sections */
        const uint8_t *c = f + off; uint32_t cmd = be32(c), sz = be32(c + 4);
        if (sz < 8 || off + sz > len) break;
        if (cmd == 1) for (uint32_t k = 0; k < be32(c + 48) && 56 + 68 * (k + 1) <= sz; k++) {
            const uint8_t *s = c + 56 + 68 * k;
            uint32_t addr = be32(s + 32), size = be32(s + 36), fo = be32(s + 40), fl = be32(s + 56);
            int text = !strncmp((const char *)s, "__text", 16) || (fl & 0xFF) == 8 /* stubs */ || (fl & 0x80000400u);
            if (text && fo < len && size <= len - fo && !(addr & 3)) add_sect(im, addr, f + fo, size);
        }
        off += sz;
    }
    if (ns == first) return;
    off = 28;
    for (uint32_t i = 0; i < nc && off + 8 <= len; i++) {			/* where functions start */
        const uint8_t *c = f + off; uint32_t cmd = be32(c), sz = be32(c + 4);
        if (sz < 8 || off + sz > len) break;
        if (cmd == 5 && be32(c + 8) == 1) entry(im, be32(c + 16));
        if (cmd == 0x11) entry(im, be32(c + 8));
        if (cmd == 2) {
            uint32_t so = be32(c + 8), n = be32(c + 12);
            for (uint32_t k = 0; k < n && so + 12 * (k + 1) <= len; k++) {
                const uint8_t *y = f + so + 12 * k;
                if (!(y[4] & 0xE0) && (y[4] & 0x0E) == 0x0E) entry(im, be32(y + 8));
            }
        }
        if (cmd == 1) for (uint32_t k = 0; k < be32(c + 48) && 56 + 68 * (k + 1) <= sz; k++) {
            const uint8_t *s = c + 56 + 68 * k;
            uint32_t addr = be32(s + 32), size = be32(s + 36), fo = be32(s + 40), t = be32(s + 56) & 0xFF;
            if (t == 1 || fo >= len || size > len - fo || (addr & 3) || !strncmp((const char *)s, "__text", 16)) continue;
            for (uint32_t q = 0; q + 4 <= size; q += 4) {			/* pointers to code: tables, ObjC methods */
                uint32_t v = be32(f + fo + q);
                if (!(v & 3)) entry(im, v);
            }
            if (t == 8 && be32(s + 64)) for (uint32_t q = 0; q < size; q += be32(s + 64)) entry(im, addr + q);
        }
        off += sz;
    }
}

/* a CFM container (PEF): sections are numbered, code sections get made-up addresses 0x01000000 apart */
static void add_pef(const uint8_t *f, uint32_t len) {
    if (len < 40 || be32(f) != 0x4A6F7921u /* Joy! */ || be32(f + 4) != 0x70656666u || be32(f + 8) != 0x70777063u /* pwpc */) return;
    int im = nimages++;
    uint32_t n = be16(f + 32);
    for (uint32_t i = 0; i < n && 40 + 28 * (i + 1) <= len; i++) {
        const uint8_t *s = f + 40 + 28 * i;
        uint32_t size = be32(s + 12), packed = be32(s + 16), fo = be32(s + 20); uint8_t kind = s[24];
        if (size > packed) size = packed;
        if ((kind == 0 || kind == 6 /* executable data */) && fo < len && size <= len - fo) add_sect(im, 0x01000000u * (i + 1), f + fo, size);
    }
}

static void add_file(const char *path) {
    uint32_t len; uint8_t *f = read_file(path, &len);
    if (!f) return;
    uint32_t m = be32(f);
    int before = ns;
    if (m == 0xCAFEBABEu || m == 0xFEEDFACEu) add_macho(f, len);
    else for (uint32_t o = 0; o + 40 <= len; o += 16)			/* several containers can share a data fork */
        if (be32(f + o) == 0x4A6F7921u) add_pef(f + o, len - o);
    if (ns == before) big_free(f, len);
}
static int has_code(const char *path) {
    int fd = open(path, O_RDONLY, 0); uint8_t h[8];
    if (fd < 0) return 0;
    long n = read(fd, h, 8); close(fd);
    return n == 8 && (be32(h) == 0xCAFEBABEu || be32(h) == 0xFEEDFACEu || be32(h) == 0x4A6F7921u);
}
/* a shared library (a PEF without a main routine: no app of its own) */
static int is_shlb(const char *path) {
    int fd = open(path, O_RDONLY, 0); uint8_t h[512], m[4]; int r = 0;
    if (fd < 0) return 0;
    long n = read(fd, h, sizeof h);
    if (n >= 40 && be32(h) == 0x4A6F7921u && be32(h + 8) == 0x70777063u)
        for (uint32_t i = 0; i < be16(h + 32) && 40 + 28 * (i + 1) <= (uint32_t)n; i++)
            if (h[40 + 28 * i + 24] == 4 && lseek(fd, be32(h + 40 + 28 * i + 20), 0) >= 0 && read(fd, m, 4) == 4) { r = be32(m) == 0xFFFFFFFFu; break; }
    close(fd);
    return r;
}
static int walk_libs, walk_left = 1500;	/* only shared libraries; files looked at, at most */
static char *walk_skip;		/* the executable itself (already added) */
static void walk(const char *dir, int depth) {
    DIR *d = open_dir(dir);
    if (!d) return;
    struct dirent *e; char p[1024];
    while ((e = readdir(d)) && walk_left-- > 0) {
        if (e->d_name[0] == '.') continue;
        if (strlen(dir) + strlen(e->d_name) + 2 > sizeof p) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st)) continue;
        if ((st.st_mode & 0170000) == 0040000) { if (depth < (walk_libs ? 3 : 9)) walk(p, depth + 1); }
        else if ((st.st_mode & 0170000) == 0100000 && st.st_size >= 256 && strcmp(p, walk_skip) && (walk_libs ? is_shlb(p) : has_code(p))) add_file(p);
    }
    closedir(d);
}

/* ------------------------------------------------------------------ is this an instruction? (data sits between functions) */
static int plausible(uint32_t w) {
    static const uint64_t ops =	/* primary opcodes PowerPC 32-bit code uses (4 = AltiVec) */
        1ull << 3 | 1ull << 4 | 1ull << 7 | 1ull << 8 | 1ull << 10 | 1ull << 11 | 1ull << 12 | 1ull << 13 | 1ull << 14 | 1ull << 15 |
        1ull << 16 | 1ull << 17 | 1ull << 18 | 1ull << 19 | 1ull << 20 | 1ull << 21 | 1ull << 23 | 0x3Full << 24 | 1ull << 31 |
        0xFFFFFFull << 32 /* loads and stores 32-55 */ | 1ull << 59 | 1ull << 63;
    return (int)(ops >> (w >> 26) & 1);
}

/* ------------------------------------------------------------------ output */
#define MAXREC 400000u
static uint8_t *out; static uint32_t outcap, outlen, nrec;
static struct ptx_ent *ents;
static uint32_t fnv(uint32_t h, uint32_t v) { for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFF; h *= 16777619u; } return h; }

/* the record rt_xlat.c's xlat_one() makes for the same region */
static int record(struct xe *x) {
    uint32_t A = x->entry, k = 0; int ok;
    { int i = xe_index(x, A); while (i >= 0 && (uint32_t)i < x->n && k < 4 && x->pcs[i] == A + 4 * k) { k++; i++; } }
    if (!k) return -1;
    uint32_t sz = (uint32_t)sizeof(struct xrec) + 8 * x->n + (uint32_t)sizeof(struct xe_reloc) * x->nrel + x->len;
    sz = (sz + 3) & ~3u;
    if (outlen + sz + 8 * (nrec + 1) > outcap || nrec >= MAXREC) return -2;
    ents[nrec].off = outlen;
    struct xrec *r = (struct xrec *)(out + outlen);
    memset(r, 0, sizeof *r);
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < k; i++) h = fnv(h, rd(0, A + 4 * i, &ok));
    ents[nrec].key = h ^ (k * 0x9E3779B9u);
    r->size = sz; r->k = k; r->key = h ^ (k * 0x9E3779B9u); r->n = x->n; r->nrel = x->nrel; r->codelen = x->len; r->entry_word = rd(0, A, &ok);
    int32_t *o = (int32_t *)(r + 1);
    for (uint32_t i = 0; i < x->n; i++) o[i] = (int32_t)(x->pcs[i] - A);
    uint32_t *nat = (uint32_t *)(o + x->n);
    for (uint32_t i = 0; i < x->n; i++) nat[i] = x->native[i];
    struct xe_reloc *rel = (struct xe_reloc *)(nat + x->n);
    memcpy(rel, x->rel, sizeof *rel * x->nrel);
    uint8_t *code = (uint8_t *)(rel + x->nrel);
    memcpy(code, x->code, x->len);
    for (uint32_t i = 0; i < x->nrel; i++) if (rel[i].kind == XR_GPC) memcpy(code + rel[i].off, &rel[i].val, 4);
    h = 2166136261u;
    for (uint32_t i = 0; i < x->n; i++) { h = fnv(h, (uint32_t)o[i]); h = fnv(h, rd(0, x->pcs[i], &ok)); }
    r->fullhash = h;
    outlen += sz; nrec++;
    return 0;
}


/* ------------------------------------------------------------------ the app's icon, for the window
 * An 'icns' (a bundle's .icns file, or a resource of a single-file app), or an old ICN# + icl8 pair. Written to
 * PPCX_DIR/icon as "TLIC", w, h, premultiplied ARGB words: 48 x 48 from the big sizes, 32 x 32 as it is. */
static uint8_t *icon_rle(const uint8_t *p, uint32_t len, int n, uint8_t *o)	/* 24-bit RLE: R, G, B planes */
{
    if (len == (uint32_t)n * 4) { for (int i = 0; i < n; i++) for (int k = 0; k < 3; k++) o[k * n + i] = p[4 * i + 1 + k]; return o; }
    const uint8_t *e = p + len; int i = 0;
    while (i < 3 * n && p < e) {
        int b = *p++;
        if (b & 0x80) { if (p >= e) return 0; for (int c = b - 125; c-- > 0 && i < 3 * n;) o[i++] = *p; p++; }
        else for (int c = b + 1; c-- > 0 && i < 3 * n && p < e;) o[i++] = *p++;
    }
    return i == 3 * n ? o : 0;
}
static uint32_t mac_color(int i)				/* the standard 8-bit Mac palette */
{
    static const uint8_t ramp[10] = { 0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11 };
    if (i == 255) return 0;
    if (i < 215) return (uint32_t)(255 - 51 * (i / 36)) << 16 | (uint32_t)(255 - 51 * (i / 6 % 6)) << 8 | (uint32_t)(255 - 51 * (i % 6));
    i -= 215; uint32_t v = ramp[i % 10];
    return i < 10 ? v << 16 : i < 20 ? v << 8 : i < 30 ? v : v * 0x010101u;
}
static int icon_save(const uint32_t *argb, int w)		/* not premultiplied */
{
    static uint32_t o[64 * 64]; int s = w > 48 ? 48 : w;
    for (int y = 0; y < s; y++) for (int x = 0; x < s; x++) {	/* area average */
        uint32_t a = 0, r = 0, g = 0, b = 0, n = 0;
        int y0 = y * w / s, y1 = ((y + 1) * w + s - 1) / s, x0 = x * w / s, x1 = ((x + 1) * w + s - 1) / s;
        for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) {
            uint32_t p = argb[yy * w + xx], q = p >> 24;
            a += q; r += ((p >> 16) & 255) * q / 255; g += ((p >> 8) & 255) * q / 255; b += (p & 255) * q / 255; n++;
        }
        o[y * s + x] = (a / n) << 24 | (r / n) << 16 | (g / n) << 8 | (b / n);
    }
    char tmp[64]; snprintf(tmp, sizeof tmp, PPCX_DIR "/icon.%d", (int)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644), h[3] = { 0x43494c54, s, s };
    if (fd < 0) return 0;
    int ok = write(fd, h, 12) == 12 && write(fd, o, 4 * s * s) == 4 * s * s;
    close(fd);
    return ok && rename(tmp, PPCX_DIR "/icon") == 0;
}
static int icon_8bit(const uint8_t *icl8, const uint8_t *mask)
{
    static uint32_t px[1024];
    for (int i = 0; i < 1024; i++) px[i] = (mask[i / 8] >> (7 - i % 8) & 1 ? 0xFF000000u : 0) | mac_color(icl8[i]);
    return icon_save(px, 32);
}
static int icon_icns(const uint8_t *f, uint32_t len)
{
    static const struct { uint32_t px, mask; int w; } kinds[3] = { { 0x69743332 /* it32 */, 0x74386D6B, 128 }, { 0x69683332 /* ih32 */, 0x68386D6B, 48 }, { 0x696C3332 /* il32 */, 0x6C386D6B, 32 } };
    static uint8_t planes[3 * 128 * 128]; static uint32_t px[128 * 128];
    if (len < 16 || be32(f) != 0x69636E73u) return 0;
    if (be32(f + 4) < len) len = be32(f + 4);
    const uint8_t *el[5] = { 0 }; uint32_t ell[5] = { 0 };
    for (int k = -1; k < 3; k++) {
        const uint8_t *c = 0, *m = 0; uint32_t cl = 0, ml = 0;
        for (uint32_t o = 8; o + 8 <= len; ) {
            uint32_t t = be32(f + o), n = be32(f + o + 4);
            if (n < 8 || n > len - o) break;
            if (k >= 0 && t == kinds[k].px) { c = f + o + 8; cl = n - 8; }
            if (k >= 0 && t == kinds[k].mask) { m = f + o + 8; ml = n - 8; }
            if (t == 0x69636C38u /* icl8 */) { el[0] = f + o + 8; ell[0] = n - 8; }
            if (t == 0x49434E23u /* ICN# */) { el[1] = f + o + 8; ell[1] = n - 8; }
            o += n;
        }
        if (k < 0) continue;
        int w = kinds[k].w, n = w * w;
        if (!c || !m || ml < (uint32_t)n) continue;
        if (w == 128 && cl > 4) { c += 4; cl -= 4; }
        if (!icon_rle(c, cl, n, planes)) continue;
        for (int i = 0; i < n; i++) px[i] = (uint32_t)m[i] << 24 | (uint32_t)planes[i] << 16 | (uint32_t)planes[n + i] << 8 | planes[2 * n + i];
        return icon_save(px, w);
    }
    return el[0] && el[1] && ell[0] >= 1024 && ell[1] >= 256 ? icon_8bit(el[0], el[1] + 128) : 0;
}
/* resource fork: the resource of a type with the lowest id >= from */
static const uint8_t *resource(const uint8_t *f, uint32_t len, uint32_t type, int id, uint32_t *rl, int *rid)
{
    uint32_t data = be32(f), map = be32(f + 4);
    if (map > len || len - map < 30) return 0;
    uint32_t tl = map + be16(f + map + 24), n, best = 0; int bid = 0x7fffffff;
    if (tl + 2 > len) return 0;
    n = (be16(f + tl) + 1) & 0xFFFF;
    for (uint32_t i = 0; i < n && tl + 2 + 8 * (i + 1) <= len; i++) {
        const uint8_t *t = f + tl + 2 + 8 * i;
        if (be32(t) != type) continue;
        uint32_t cnt = be16(t + 4) + 1, rl0 = tl + be16(t + 6);
        for (uint32_t k = 0; k < cnt && rl0 + 12 * (k + 1) <= len; k++) {
            const uint8_t *r = f + rl0 + 12 * k; int q = (int16_t)be16(r);
            if (id != -1 ? q == id : q >= 128 && q < bid) { bid = q; best = data + (be32(r + 4) & 0xFFFFFF); }
        }
    }
    if (!best || best + 4 > len || be32(f + best) > len - best - 4) return 0;
    *rl = be32(f + best); if (rid) *rid = bid;
    return f + best + 4;
}
static int icon_rsrc(const char *path)
{
    char p[1100]; uint32_t len; uint8_t *f = 0;
    static const char *const tail[3] = { "/rsrc", "/..namedfork/rsrc", "" };	/* "": a .rsrc file */
    for (int i = 0; i < 3 && !f; i++) { snprintf(p, sizeof p, "%s%s", path, tail[i]); f = read_file(p, &len); if (f && i == 2 && be32(f) != 256) { big_free(f, len); f = 0; } }
    if (!f) return 0;
    uint32_t n, m; int id; const uint8_t *r = resource(f, len, 0x69636E73u /* icns */, -1, &n, 0), *q; int ok = 0;
    if (r) ok = icon_icns(r, n);
    if (!ok && (r = resource(f, len, 0x69636C38u /* icl8 */, -1, &n, &id)) && n >= 1024 && (q = resource(f, len, 0x49434E23u /* ICN# */, id, &m, 0)) && m >= 256) ok = icon_8bit(r, q + 128);
    big_free(f, len);
    return ok;
}
static void find_icon(const char *path)
{
    unlink(PPCX_DIR "/icon");
    const char *d = strstr(path, ".app/");
    if (d && (size_t)(d - path) < 900) {
        char dir[1024], p[1400], name[200]; name[0] = 0;
        memcpy(dir, path, (size_t)(d - path) + 4); strcpy(dir + (d - path) + 4, "/Contents/");
        size_t L = strlen(dir); uint32_t len; uint8_t *f;
        strcpy(dir + L, "Info.plist"); f = read_file(dir, &len);
        if (!f) { strcpy(dir + L, "Info-macos.plist"); f = read_file(dir, &len); }
        if (f) for (uint32_t i = 0; i + 40 < len; i++) if (!memcmp(f + i, "CFBundleIconFile", 16)) {	/* <key>..</key><string>X</string> or X = "Y"; */
            uint32_t j = i + 16; size_t n = 0;
            while (j < len && f[j] != '>' && f[j] != '=') j++;			/* the end of </key, or = */
            if (f[j] == '>') { j++; while (j < len && f[j] != '>') j++; }		/* the end of <string */
            j++; while (j < len && (f[j] == ' ' || f[j] == '"' || f[j] == '\t')) j++;
            while (j < len && n < sizeof name - 6 && f[j] != '<' && f[j] != '"' && f[j] != ';' && f[j] != '\n') name[n++] = (char)f[j++];
            name[n] = 0; break;
        }
        strcpy(dir + L, "Resources");
        for (int t = 0; t < 2 && name[0]; t++) {
            snprintf(p, sizeof p, "%s/%s%s", dir, name, t ? ".icns" : ""); f = read_file(p, &len);
            if (f && icon_icns(f, len)) return;
        }
        DIR *dd = open_dir(dir); struct dirent *e;
        while (dd && (e = readdir(dd))) {
            size_t n = strlen(e->d_name);
            if (n < 6 || strcmp(e->d_name + n - 5, ".icns")) continue;
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name); f = read_file(p, &len);
            if (f && icon_icns(f, len)) { closedir(dd); return; }
        }
        if (dd) closedir(dd);
    }
    icon_rsrc(path);
}

/* ------------------------------------------------------------------ progress */
static char app[64], app_title[64];
static uint32_t done_words;
static long long t0, last_status;
static volatile int stop_now;
static void on_usr1(int s) { (void)s; stop_now = 1; }

/* one line: pid, state (run | done | stopped), words done, words in all, ms so far, ms left (-1: not known yet), name */
static void status(const char *state, int force) {
    long long t = now_ms();
    if (!force && t - last_status < 100) return;
    last_status = t;
    long el = (long)(t - t0), left = -1;
    if (done_words && el >= 400) left = (long)((long long)el * (total_words - done_words) / done_words);
    char tmp[64], b[256];
    snprintf(tmp, sizeof tmp, PPCX_DIR "/progress.%d", (int)getpid());
    int n = snprintf(b, sizeof b, "%d\t%s\t%u\t%u\t%ld\t%ld\t%s\n", (int)getpid(), state, done_words, total_words, el, left, app_title);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return;
    write(fd, b, (size_t)n); close(fd);
    rename(tmp, PPCX_DIR "/progress");
}

/* ------------------------------------------------------------------ translate */
#define BIGN 40000u
#define WORKN 8192u
#define RELN 131072u
static uint32_t nfail, nbig;
static void region(struct xe *x, uint32_t *work, uint32_t a) {
    struct sect *s = cur; uint32_t i = (a - s->addr) / 4;
    if (s->flags[i] & F_DONE) return;
    s->flags[i] |= F_DONE;
    x->entry = a;
    static const uint32_t sizes[] = { 400, 6000, BIGN };	/* most functions are small: clearing the big table each time is slow */
    int e = -1, ok;
    for (int k = 0; k < 3; k++) { x->maxn = sizes[k]; e = xe_translate(x, work, WORKN); if (!x->overflow) break; }
    if (e) {
        if (x->overflow) nbig++; else nfail++;
        uint32_t skip = x->overflow ? 1024 : 1;		/* not even BIGN is enough: not one try per word */
        for (uint32_t k = i; k < s->n && k < i + skip; k++) if (!(s->flags[k] & F_COVERED)) { s->flags[k] |= F_COVERED; done_words++; }
        return;
    }
    int bad = 0;
    for (uint32_t k = 0; k < x->n; k++) if (!plausible(rd(0, x->pcs[k], &ok))) { bad = 1; break; }
    if (!bad) bad = record(x) != 0;
    if (bad) { if (!(s->flags[i] & F_COVERED)) { s->flags[i] |= F_COVERED; done_words++; } nfail++; return; }
    for (uint32_t k = 0; k < x->n; k++) {
        struct sect *q = sect_of(s->image, x->pcs[k]);
        uint8_t *f = &q->flags[(x->pcs[k] - q->addr) / 4];
        if (!(*f & F_COVERED)) { *f |= F_COVERED; done_words++; }
    }
}

/* gcc switch: "bctr" followed by a table of (case - table) offsets */
static uint32_t switch_words(struct sect *s, uint32_t i) {
    uint32_t base = s->addr + 4 * i, k = i;
    for (; k < s->n && k < i + 2048; k++) {
        int32_t d = (int32_t)be32(s->p + 4 * k);
        if (d == 0 || (d & 3) || d < -0x40000 || d > 0x40000) break;
        uint32_t t = base + (uint32_t)d;
        if (t - s->addr >= 4 * s->n || !plausible(be32(s->p + (t - s->addr)))) break;
    }
    return k - i;
}
static int terminator(uint32_t w) { return (w & 0xFC000001u) == 0x48000000u || w == 0x4E800020u || w == 0x4E800420u; }
/* the cases of the switch at this bctr, for the region being made: the table's (gcc), or -- the table is in the data
 * (MrC, CodeWarrior) -- every block of the rest of the function that nothing falls into */
static uint32_t cases(void *ctx, uint32_t pc, uint32_t i) {
    static uint32_t at, from; static struct sect *s0; (void)ctx;
    struct sect *s = sect_of(cur->image, pc);
    if (!s) return 0;
    uint32_t k = (pc - s->addr) / 4 + 1;
    if (k < s->n && s->flags[k] & F_TABLE) {
        if (k + i >= s->n || !(s->flags[k + i] & F_TABLE) || (i && s->flags[k + i] & F_FIRST)) return 0;
        return s->addr + 4 * k + be32(s->p + 4 * (k + i));
    }
    if (!i || at != pc || s0 != s) { at = pc; s0 = s; from = k; }
    for (uint32_t j = from; j < s->n && j < k + 20000; j++) {
        if (s->flags[j] & (F_DATA | F_ENTRY) || !plausible(be32(s->p + 4 * j))) break;
        if (terminator(be32(s->p + 4 * j - 4))) { from = j + 1; return s->addr + 4 * j; }
    }
    from = s->n; return 0;
}
static int other_fn(void *ctx, uint32_t a) {
    (void)ctx; struct sect *s = sect_of(cur->image, a);
    return s && (s->flags[(a - s->addr) / 4] & F_ENTRY);
}

/* A traceback table (MrC, CodeWarrior and Metrowerks code: after each function, a zero word, then its description and
 * name). Marks it as data and the function it belongs to as an entry. */
static uint32_t traceback(struct sect *s, uint32_t k) {
    const uint8_t *t = s->p + 4 * k, *end = s->p + 4 * s->n, *p = t + 12;
    if (p > end || t[4] != 0 || t[5] > 13) return 0;
    if (!(t[6] & 0x20)) return 0;					/* no function length: cannot be checked */
    if (t[10] || t[11] >> 1) p += 4;					/* parameters */
    if (p + 4 > end) return 0;
    uint32_t off = be32(p); p += 4;
    if ((off & 3) || off < 4 || off > 4 * k) return 0;
    if (t[7] & 0x80) p += 4;
    if (t[6] & 0x08) { if (p + 4 > end) return 0; uint32_t c = be32(p); if (c > 64) return 0; p += 4 + 4 * c; }
    if (t[7] & 0x40) { if (p + 2 > end) return 0; p += 2 + be16(p); }
    if (t[7] & 0x20) p++;
    if (p > end) return 0;
    uint32_t words = (uint32_t)(p - t + 3) / 4;
    if (k + words > s->n) words = s->n - k;
    if (!plausible(be32(t - off))) return 0;
    s->flags[k - off / 4] |= F_ENTRY;
    for (uint32_t i = 0; i < words; i++) { s->flags[k + i] |= F_DATA; s->flags[k + i] &= (uint8_t)~F_ENTRY; }
    return words;
}
/* code nobody calls directly: a straight run of instructions up to a return or jump, not into the next known function */
static int gap_is_code(struct sect *s, uint32_t k) {
    for (uint32_t j = k; j < s->n && j < k + 4000; j++) {
        uint32_t w = be32(s->p + 4 * j);
        if ((s->flags[j] & F_DATA) || (j > k && (s->flags[j] & F_ENTRY)) || !plausible(w)) return 0;
        if (terminator(w) || (s->flags[j] & F_COVERED)) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *path = argv[1];
    mkdir(PPCX_DIR, 0777); chmod(PPCX_DIR, 0777);
    ptx_app_name(path, app, sizeof app);
    snprintf(app_title, sizeof app_title, "%s", app);
    for (char *p = app_title; *p; p++) if (*p == '_') *p = ' ';
    { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_usr1; sigaction(SIGUSR1, &sa, 0); }
    t0 = now_ms();
    struct stat st;
    if (stat(path, &st)) return 1;
    find_icon(path);
    walk_skip = (char *)path;
    add_file(path);
    { const char *d = strstr(path, ".app/"); char b[1024];
      if (d && (size_t)(d - path) + 5 < sizeof b) { memcpy(b, path, (size_t)(d - path) + 4); b[d - path + 4] = 0; walk(b, 0); }
      else if (!d && strrchr(path, '/') && strlen(path) < sizeof b) {	/* an app that is one file (CFM): the libraries in its own folder */
          strcpy(b, path); *strrchr(b, '/') = 0;
          const char *l = strrchr(b, '/'); l = l ? l + 1 : b;
          if (*l && *l != '.' && strcmp(l, "Applications") && strcmp(l, "Applications (Mac OS 9)") && strcmp(l, "Desktop") && strcmp(l, "Documents") && strcmp(l, "Utilities") && strcmp(l, "tmp")) { walk_libs = 1; walk(b, 0); }
      } }
    if (!ns) return 1;
    long long tr = now_ms(); uint32_t ntb = 0;
    for (int i = 0; i < ns; i++) {					/* direct calls and switch tables */
        struct sect *s = cur = &S[i];
        for (uint32_t k = 0; k < s->n; k++) {
            uint32_t w = be32(s->p + 4 * k), a = s->addr + 4 * k;
            if ((w & 0xFC000003u) == 0x48000001u) { uint32_t t = a + (uint32_t)((int32_t)(w << 6) >> 6 & ~3); struct sect *q = sect_of(s->image, t); if (q && plausible(be32(q->p + (t - q->addr)))) q->flags[(t - q->addr) / 4] |= F_ENTRY; }
            if (w == 0x4E800420u) {
                uint32_t n = switch_words(s, k + 1);
                for (uint32_t j = 0; j < n; j++) s->flags[k + 1 + j] |= F_DATA | F_TABLE | (j ? 0 : F_FIRST);
                k += n; continue;
            }
            /* CodeWarrior exception pads ("b over; 0; 0x000n0040; lwz r2,20(r1); b handler"), after many calls: reached only
             * when a C++ exception is thrown -- left to the interpreter (they made 3/4 of some caches) */
            if (!w && k + 3 < s->n && (be32(s->p + 4 * k + 4) & 0xFFF0FFFFu) == 0x00000040u && be32(s->p + 4 * k + 8) == 0x80410014u) {
                for (int j = 0; j < 4; j++) s->flags[k + j] |= F_DATA;
                k += 3; continue;
            }
            if (!w && k) { uint32_t n = traceback(s, k); if (n) { k += n - 1; ntb++; } }
        }
    }
    outcap = PTX_MAX; out = big_alloc(outcap); ents = big_alloc(MAXREC * sizeof *ents);
    static struct xe x; static uint32_t work[WORKN], calls[256]; static struct xe_reloc rel[RELN]; static struct xe_fix fix[RELN];
    static uint32_t pcs[BIGN], nat[2 * BIGN + 1];
    x.cap = 4u << 20; x.code = big_alloc(x.cap);
    if (!out || !ents || !x.code) return 1;
    x.pcs = pcs; x.native = nat; x.rel = rel; x.relcap = RELN; x.fix = fix; x.fixcap = RELN; x.calls = calls; x.callcap = 256;
    x.rd = rd; x.cases = cases; x.other_fn = other_fn;
    x.off_r = PTX_OFF_R; x.off_cr = PTX_OFF_CR; x.off_lr = PTX_OFF_LR; x.off_ctr = PTX_OFF_CTR; x.off_xer = PTX_OFF_XER; x.off_ret = PTX_OFF_RET;
    x.cpu_mask = PTX_CPU_MASK;
    outlen = sizeof(struct ptx_head);
    status("run", 1);
    uint32_t nent = 0, ngap = 0;
    for (int i = 0; i < ns && !stop_now; i++) {
        struct sect *s = cur = &S[i];
        for (uint32_t k = 0; k < s->n && !stop_now; k++) {
            if (s->flags[k] & F_ENTRY && !(s->flags[k] & F_DATA)) { region(&x, work, s->addr + 4 * k); nent++; }
            else if (!(s->flags[k] & F_COVERED)) {			/* never called directly: a method, a callback -- or data */
                uint32_t w = be32(s->p + 4 * k);
                int start = w && gap_is_code(s, k);
                if (start) { region(&x, work, s->addr + 4 * k); ngap++; }
                else { s->flags[k] |= F_COVERED; done_words++; }
            }
            if (!(k & 63)) status("run", 0);
        }
    }
    long long t1 = now_ms();
    { struct ptx_head h = { PTX_MAGIC, PTX_VERSION, nrec, outlen }; memcpy(out, &h, sizeof h); memcpy(out + outlen, ents, 8 * nrec); outlen += 8 * nrec; }
    char ptx[200], tmp[210];
    snprintf(ptx, sizeof ptx, PPCX_DIR "/%s.ptx", app); snprintf(tmp, sizeof tmp, "%s.%d", ptx, (int)getpid());
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0644), good = 0;
    if (fd >= 0) {
        uint32_t w = 0; long n;
        while (w < outlen && (n = write(fd, out + w, outlen - w > (1u << 20) ? (1u << 20) : outlen - w)) > 0) w += (uint32_t)n;
        good = w == outlen && fsync(fd) == 0;
        close(fd);
    }
    if (good) good = rename(tmp, ptx) == 0; else unlink(tmp);
    if (good && !stop_now) ptx_mark_done(app, &st);
    if (!stop_now) done_words = total_words;
    status(stop_now ? "stopped" : "done", 1);
    fprintf(stdout, "%s: %d files, %u words, %u regions (%u known starts, %u found, %u name tables), %u too big, %u not code, %u KB; read %d ms, translate %d ms, save %d ms\n",
           app, nimages, total_words, nrec, nent, ngap, ntb, nbig, nfail, outlen >> 10, (int)(tr - t0), (int)(t1 - tr), (int)(now_ms() - t1));
    return good ? 0 : 1;
}
