/* see wt_font.h */
#include "wt_font.h"
#ifndef WT_ENV
#include <stdlib.h>
#include <string.h>
#endif
#define W16(p) ((unsigned)(p)[0] << 8 | (p)[1])
#define I16(p) ((int)(int16_t)W16(p))
#define W32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
#define F214(p) (I16(p) / 16384.0f)
typedef struct { uint32_t o, n; } tab;
typedef struct { float x, y; } pt;
typedef struct { float *v; int n, cap; float cx, cy, sx, sy; int open; } path;	/* flattened: x0 y0 x1 y1 ... */
#define NAX 12
struct wt_face {
    const uint8_t *d; uint32_t n; int fake, upem, ng, nhm, longloc, asc, desc, gap; tab hmtx, loca, glyf, cff, gpos, kern, gvar, hvar, gsub;
    const uint8_t *c4, *c12, *c0, *c6; int sym;
    int nax, var; float nc[NAX];
    struct { uint32_t cs, gs, ls, fdsel, fda; int fdn; } c; int cffok;	/* CFF: offsets of its tables in the file */
    uint32_t klook[24]; int nk; uint32_t llook[24]; int nl;
    struct { uint32_t k; short v; } kc[512];
    float *advc; uint8_t *advh; float trk;
};
static float ab(float x) { return x < 0 ? -x : x; }
static int fl(float x) { int i = (int)x; return (float)i > x ? i - 1 : i; }
static int cl(float x) { int i = (int)x; return (float)i < x ? i + 1 : i; }
static int find_tab(const uint8_t *d, uint32_t n, const char *t, tab *o) {
    o->o = o->n = 0; if (n < 12) return 0; uint32_t b = 0; if (!memcmp(d, "ttcf", 4)) { b = W32(d + 12); if (b + 12 > n) return 0; }
    unsigned nt = W16(d + b + 4); for (unsigned i = 0; i < nt && b + 28 + 16 * i <= n; i++) { const uint8_t *e = d + b + 12 + 16 * i; if (memcmp(e, t, 4)) continue; uint32_t a = W32(e + 8), z = W32(e + 12); if (a >= n) return 0; if (z > n - a) z = n - a; o->o = a; o->n = z; return 1; } return 0;
}
int wt_weight(const uint8_t *d, size_t n, int *ital) { tab o; if (ital) *ital = 0; if (!find_tab(d, (uint32_t)n, "OS/2", &o) || o.n < 64) return 0; if (ital) *ital = (W16(d + o.o + 62) & 0x201) != 0; int w = (int)W16(d + o.o + 4); return w && w < 10 ? w * 100 : w; }
int wt_axis(const uint8_t *d, size_t n, const char *tag, double *lo, double *hi) {
    tab f; if (!find_tab(d, (uint32_t)n, "fvar", &f) || f.n < 16) return 0; const uint8_t *p = d + f.o; unsigned o = W16(p + 4), c = W16(p + 8), z = W16(p + 10);
    for (unsigned i = 0; i < c && o + (i + 1) * z <= f.n; i++) { const uint8_t *a = p + o + i * z; if (!memcmp(a, tag, 4)) { *lo = (int32_t)W32(a + 4) / 65536.0; *hi = (int32_t)W32(a + 12) / 65536.0; return 1; } } return 0;
}
static void axes(wt_face *f, int wght, double opsz) {	/* where this weight and size sit on the font's axes, -1..1 */
    tab t, av; if (!find_tab(f->d, f->n, "fvar", &t) || t.n < 16) return; const uint8_t *p = f->d + t.o; unsigned o = W16(p + 4), c = W16(p + 8), z = W16(p + 10); if (!c || c > NAX) return; f->nax = (int)c;
    const uint8_t *m = 0, *me = 0; if (find_tab(f->d, f->n, "avar", &av) && av.n > 8 && W16(f->d + av.o + 6) == c) { m = f->d + av.o + 8; me = f->d + av.o + av.n; }
    for (unsigned i = 0; i < c && o + (i + 1) * z <= t.n; i++) {
        const uint8_t *a = p + o + i * z; float lo = (int32_t)W32(a + 4) / 65536.0f, df = (int32_t)W32(a + 8) / 65536.0f, hi = (int32_t)W32(a + 12) / 65536.0f, v = df;
        if (!memcmp(a, "wght", 4)) v = (float)wght; if (!memcmp(a, "opsz", 4)) v = (float)opsz; if (v < lo) v = lo; if (v > hi) v = hi;
        float q = v < df ? (df > lo ? (v - df) / (df - lo) : 0) : v > df ? (hi > df ? (v - df) / (hi - df) : 0) : 0;
        if (m && m + 2 <= me) { unsigned k = W16(m); const uint8_t *s = m + 2; if (s + 4 * k <= me) { for (unsigned j = 0; j + 1 < k; j++) { float x0 = F214(s + 4 * j), y0 = F214(s + 4 * j + 2), x1 = F214(s + 4 * j + 4), y1 = F214(s + 4 * j + 6); if (q >= x0 && q <= x1 && x1 > x0) { q = y0 + (y1 - y0) * (q - x0) / (x1 - x0); break; } } } m = s + 4 * k; }
        f->nc[i] = q; if (q) f->var = 1; }
}
/* ---- cmap */
static void pick_cmap(wt_face *f) {
    tab t; if (!find_tab(f->d, f->n, "cmap", &t) || t.n < 4) return; const uint8_t *c = f->d + t.o, *e = c + t.n; unsigned ns = W16(c + 2);
    for (unsigned i = 0; i < ns && c + 12 + 8 * i <= e; i++) { unsigned pl = W16(c + 4 + 8 * i), en = W16(c + 6 + 8 * i); uint32_t o = W32(c + 8 + 8 * i); if (o + 8 > t.n) continue; const uint8_t *s = c + o; unsigned fm = W16(s);
        if (fm == 12 && (pl == 3 || pl == 0)) f->c12 = s; else if (fm == 4 && (pl == 0 || pl == 3)) { if (!f->c4 || (pl == 3 && en == 1)) { f->c4 = s; f->sym = pl == 3 && en == 0; } } else if (pl == 1 && fm == 0) f->c0 = s; else if (pl == 1 && fm == 6) f->c6 = s; }
}
static const uint16_t mac[128] = {0xc4,0xc5,0xc7,0xc9,0xd1,0xd6,0xdc,0xe1,0xe0,0xe2,0xe4,0xe3,0xe5,0xe7,0xe9,0xe8,0xea,0xeb,0xed,0xec,0xee,0xef,0xf1,0xf3,0xf2,0xf4,0xf6,0xf5,0xfa,0xf9,0xfb,0xfc,
    0x2020,0xb0,0xa2,0xa3,0xa7,0x2022,0xb6,0xdf,0xae,0xa9,0x2122,0xb4,0xa8,0x2260,0xc6,0xd8,0x221e,0xb1,0x2264,0x2265,0xa5,0xb5,0x2202,0x2211,0x220f,0x3c0,0x222b,0xaa,0xba,0x3a9,0xe6,0xf8,
    0xbf,0xa1,0xac,0x221a,0x192,0x2248,0x2206,0xab,0xbb,0x2026,0xa0,0xc0,0xc3,0xd5,0x152,0x153,0x2013,0x2014,0x201c,0x201d,0x2018,0x2019,0xf7,0x25ca,0xff,0x178,0x2044,0x20ac,0x2039,0x203a,0xfb01,0xfb02,
    0x2021,0xb7,0x201a,0x201e,0x2030,0xc2,0xca,0xc1,0xcb,0xc8,0xcd,0xce,0xcf,0xcc,0xd3,0xd4,0xf8ff,0xd2,0xda,0xdb,0xd9,0x131,0x2c6,0x2dc,0xaf,0x2d8,0x2d9,0x2da,0xb8,0x2dd,0x2db,0x2c7};
static int gid1(const wt_face *f, unsigned c) {
    const uint8_t *e = f->d + f->n;
    if (f->c12) { const uint8_t *t = f->c12; uint32_t k = W32(t + 12), lo = 0, hi = k; if (t + 16 + 12 * (size_t)k <= e) while (lo < hi) { uint32_t m = (lo + hi) / 2; const uint8_t *g = t + 16 + 12 * m; if (c < W32(g)) hi = m; else if (c > W32(g + 4)) lo = m + 1; else return (int)(W32(g + 8) + c - W32(g)); } if (!f->c4) return 0; }
    if (f->c4 && c < 0x10000) { const uint8_t *t = f->c4; unsigned sc = W16(t + 6) / 2, lo = 0, hi = sc; if (t + 16 + 8 * sc > e) return 0; while (lo < hi) { unsigned m = (lo + hi) / 2; if (W16(t + 14 + 2 * m) < c) lo = m + 1; else hi = m; }
        if (lo < sc) { unsigned st = W16(t + 16 + 2 * sc + 2 * lo); if (c >= st) { unsigned dl = W16(t + 16 + 4 * sc + 2 * lo); const uint8_t *ro = t + 16 + 6 * sc + 2 * lo; unsigned r = W16(ro); if (!r) return (int)((c + dl) & 0xffff); const uint8_t *q = ro + r + 2 * (c - st); if (q + 2 > e) return 0; unsigned g = W16(q); return g ? (int)((g + dl) & 0xffff) : 0; } } return 0; }
    unsigned m = c; if (c >= 128) { m = 0; for (int i = 0; i < 128; i++) if (mac[i] == c) m = 128 + (unsigned)i; if (!m) return 0; }
    if (f->c0 && m < 256) return f->c0[6 + m]; if (f->c6) { unsigned a = W16(f->c6 + 6), n = W16(f->c6 + 8); if (m >= a && m < a + n) return (int)W16(f->c6 + 10 + 2 * (m - a)); } return 0;
}
int wt_gid(const wt_face *f, unsigned c) { int g = gid1(f, c); if (!g && f->sym && c < 256) g = gid1(f, 0xf000 + c); if (!g && c == 0xa0) g = gid1(f, ' '); if (!g && c == 0x2011) g = gid1(f, '-'); return g < f->ng ? g : 0; }
/* ---- variations */
static float vscalar(const wt_face *f, const uint8_t *pk, const uint8_t *s, const uint8_t *e) {
    float r = 1; for (int i = 0; i < f->nax; i++) { float p = F214(pk + 2 * i), v = f->nc[i]; if (!p || v == p) continue; if (s) { float a = F214(s + 2 * i), z = F214(e + 2 * i); if (v <= a || v >= z) return 0; r *= v < p ? (v - a) / (p - a) : (z - v) / (z - p); } else { if (!v || (v < 0) != (p < 0) || ab(v) > ab(p)) return 0; r *= v / p; } } return r;
}
static const uint8_t *vpoints(const uint8_t *p, const uint8_t *e, uint16_t *o, int cap, int *n) {	/* *n -1: every point */
    if (p >= e) { *n = 0; return e; } int c = *p++; if (!c) { *n = -1; return p; } if (c & 0x80) { if (p >= e) { *n = 0; return e; } c = (c & 0x7f) << 8 | *p++; }
    int k = 0, v = 0; while (k < c && p < e) { int r = *p & 0x7f, w = *p & 0x80; p++; for (r++; r && k < c; r--) { if (p + (w ? 2 : 1) > e) { *n = k; return e; } v += w ? (int)W16(p) : *p; p += w ? 2 : 1; if (k < cap) o[k] = (uint16_t)v; k++; } } *n = k < cap ? k : cap; return p;
}
static const uint8_t *vdeltas(const uint8_t *p, const uint8_t *e, float *o, int n) {
    int k = 0; while (k < n && p < e) { int c = *p++, r = (c & 0x3f) + 1; for (; r && k < n; r--) { if (c & 0x80) o[k++] = 0; else if (c & 0x40) { if (p + 2 > e) return e; o[k++] = (float)I16(p); p += 2; } else { if (p >= e) return e; o[k++] = (float)(int8_t)*p++; } } } while (k < n) o[k++] = 0; return p;
}
static void iup(const pt *a, pt *dl, const uint8_t *tc, int s, int e) {	/* the points a variation does not name move with their neighbours */
    int f = -1; for (int i = s; i <= e; i++) if (tc[i]) { f = i; break; } if (f < 0) return; int p = f, n = e - s + 1;
    for (int q = f + 1, k = 0; k < n; k++, q++) { int qi = s + (q - s) % n; if (!tc[qi]) continue;
        for (int ax = 0; ax < 2; ax++) { float c1 = ax ? a[p].y : a[p].x, c2 = ax ? a[qi].y : a[qi].x, d1 = ax ? dl[p].y : dl[p].x, d2 = ax ? dl[qi].y : dl[qi].x;
            for (int j = s + (p + 1 - s) % n; j != qi; j = s + (j + 1 - s) % n) { float c = ax ? a[j].y : a[j].x, d; if (c1 == c2) d = d1 == d2 ? d1 : 0; else { float l = c1 < c2 ? c1 : c2, h = c1 < c2 ? c2 : c1, dlw = c1 < c2 ? d1 : d2, dh = c1 < c2 ? d2 : d1; d = c <= l ? dlw : c >= h ? dh : dlw + (dh - dlw) * (c - l) / (h - l); } if (ax) dl[j].y = d; else dl[j].x = d; } }
        p = qi; }
}
static void gvar(wt_face *f, int g, pt *p, int np, const uint16_t *end, int ne) {	/* np with the 4 phantom points */
    if (!f->var || f->gvar.n < 20) return; const uint8_t *t = f->d + f->gvar.o, *te = t + f->gvar.n; if ((int)W16(t + 4) != f->nax || g >= (int)W16(t + 12)) return; int lng = W16(t + 14) & 1; uint32_t ao = W32(t + 16), so = W32(t + 8); if (t + 20 + (lng ? 4 : 2) * (size_t)(g + 2) > te) return;
    uint32_t a = lng ? W32(t + 20 + 4 * g) : 2 * W16(t + 20 + 2 * g), z = lng ? W32(t + 24 + 4 * g) : 2 * W16(t + 22 + 2 * g); if (z <= a || ao + z > f->gvar.n) return;
    const uint8_t *b = t + ao + a, *be = t + ao + z, *h = b + 4; unsigned cnt = W16(b), doff = W16(b + 2); if (b + doff > be) return; const uint8_t *q = b + doff; int ax2 = 2 * f->nax;
    uint16_t *shp = malloc((size_t)np * 4 + 8), *prv = shp + np; float *dx = malloc((size_t)np * 8), *dy = dx + np; pt *org = malloc((size_t)np * 2 * sizeof(pt)), *dl = org + np; uint8_t *tc = malloc((size_t)np); int nsh = -1; if (!shp || !dx || !org || !tc) goto out; memcpy(org, p, (size_t)np * sizeof(pt));
    if (cnt & 0x8000) q = vpoints(q, be, shp, np, &nsh);
    for (unsigned i = 0; i < (cnt & 0xfff) && h + 4 <= be; i++) {
        unsigned sz = W16(h), ix = W16(h + 2); h += 4; const uint8_t *pk, *s = 0, *e = 0; if (ix & 0x8000) { pk = h; h += ax2; } else { pk = t + so + (ix & 0xfff) * (unsigned)ax2; if (pk + ax2 > te) break; } if (ix & 0x4000) { s = h; e = h + ax2; h += 2 * ax2; } if (h > be) break;
        const uint8_t *r = q; q += sz; if (q > be) break; float sc = vscalar(f, pk, s, e); if (!sc) continue; int n = nsh; const uint16_t *ps = shp; if (ix & 0x2000) { r = vpoints(r, q, prv, np, &n); ps = prv; } int m = n < 0 ? np : n;
        r = vdeltas(r, q, dx, m); vdeltas(r, q, dy, m);
        if (n < 0) { for (int k = 0; k < np; k++) { p[k].x += sc * dx[k]; p[k].y += sc * dy[k]; } continue; }
        memset(dl, 0, (size_t)np * sizeof(pt)); memset(tc, 0, (size_t)np); for (int k = 0; k < n; k++) if (ps[k] < np) { dl[ps[k]].x += dx[k]; dl[ps[k]].y += dy[k]; tc[ps[k]] = 1; }
        for (int k = 0, st = 0; k < ne; k++) { if (end[k] < np - 4 && end[k] >= st) iup(org, dl, tc, st, end[k]); st = end[k] + 1; }
        for (int k = 0; k < np; k++) { p[k].x += sc * dl[k].x; p[k].y += sc * dl[k].y; } }
out: free(shp); free(dx); free(org); free(tc);
}
static float ivs(const wt_face *f, const uint8_t *s, const uint8_t *se, unsigned o, unsigned in) {	/* a delta from an item variation store */
    if (s + 8 > se) return 0; const uint8_t *rl = s + W32(s + 2); unsigned dc = W16(s + 6); if (o >= dc || s + 12 + 4 * o > se || rl + 4 > se) return 0; const uint8_t *v = s + W32(s + 8 + 4 * o); if (v + 6 > se) return 0; unsigned ic = W16(v), wc = W16(v + 2), rc = W16(v + 4), lw = wc & 0x8000; wc &= 0x7fff; if (in >= ic) return 0;
    unsigned big = lw ? 4 : 2, sm = lw ? 2 : 1; const uint8_t *r = v + 6 + 2 * rc + (size_t)in * (wc * big + (rc - wc) * sm); if (r + wc * big + (rc - wc) * sm > se) return 0; float z = 0; unsigned ra = W16(rl);
    for (unsigned i = 0; i < rc; i++) { float d; if (i < wc) { d = lw ? (float)(int32_t)W32(r) : (float)I16(r); r += big; } else { d = lw ? (float)I16(r) : (float)(int8_t)*r; r += sm; } if (!d) continue; const uint8_t *g = rl + 4 + (size_t)W16(v + 6 + 2 * i) * ra * 6; if (g + 6 * ra > se) continue; float k = 1;
        for (unsigned a = 0; a < ra && (int)a < f->nax; a++) { float st = F214(g + 6 * a), pk = F214(g + 6 * a + 2), en = F214(g + 6 * a + 4), c = f->nc[a]; if (!pk || c == pk || (st < 0 && en > 0 && pk == 0)) continue; if (c <= st || c >= en) { k = 0; break; } k *= c < pk ? (c - st) / (pk - st) : (en - c) / (en - pk); } z += k * d; }
    return z;
}
/* ---- outlines */
static void seg(path *p, float x0, float y0, float x1, float y1) { if (p->n + 4 > p->cap) { int c = p->cap ? p->cap * 2 : 512; float *v = realloc(p->v, (size_t)c * sizeof(float)); if (!v) return; p->v = v; p->cap = c; } float *v = p->v + p->n; v[0] = x0; v[1] = y0; v[2] = x1; v[3] = y1; p->n += 4; }
static void line_to(path *p, float x, float y) { seg(p, p->cx, p->cy, x, y); p->cx = x; p->cy = y; }
static void close_(path *p) { if (p->open && (p->cx != p->sx || p->cy != p->sy)) line_to(p, p->sx, p->sy); p->open = 0; }
static void move_to(path *p, float x, float y) { close_(p); p->cx = p->sx = x; p->cy = p->sy = y; p->open = 1; }
static void quad(path *p, float x1, float y1, float x2, float y2, float tol) { float x0 = p->cx, y0 = p->cy, d = ab(x0 - 2 * x1 + x2) + ab(y0 - 2 * y1 + y2); int n = 1; while (n < 16 && d > 4 * tol * (float)(n * n)) n++; for (int i = 1; i < n; i++) { float t = (float)i / (float)n, u = 1 - t; line_to(p, u * u * x0 + 2 * u * t * x1 + t * t * x2, u * u * y0 + 2 * u * t * y1 + t * t * y2); } line_to(p, x2, y2); }
static void cubic(path *p, float x1, float y1, float x2, float y2, float x3, float y3, float tol) { float x0 = p->cx, y0 = p->cy, d = ab(x0 - 2 * x1 + x2) + ab(y0 - 2 * y1 + y2), e = ab(x1 - 2 * x2 + x3) + ab(y1 - 2 * y2 + y3); if (e > d) d = e; int n = 1; while (n < 20 && 3 * d > 4 * tol * (float)(n * n)) n++;
    for (int i = 1; i < n; i++) { float t = (float)i / (float)n, u = 1 - t, a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, g = t * t * t; line_to(p, a * x0 + b * x1 + c * x2 + g * x3, a * y0 + b * y1 + c * y2 + g * y3); } line_to(p, x3, y3); }
static int hadv(const wt_face *f, int g, int *lsb) { if (!f->nhm || f->hmtx.n < 4) return 0; const uint8_t *h = f->d + f->hmtx.o; int k = g < f->nhm ? g : f->nhm - 1; if ((uint32_t)(4 * k + 4) > f->hmtx.n) return 0; if (lsb) { uint32_t o = g < f->nhm ? (uint32_t)(4 * g + 2) : (uint32_t)(4 * f->nhm + 2 * (g - f->nhm)); *lsb = o + 2 <= f->hmtx.n ? I16(h + o) : 0; } return (int)W16(h + 4 * k); }
static int tt_glyph(wt_face *f, int g, path *out, const float *m, float tol, int depth, float *adv) {
    int lsb = 0, aw = hadv(f, g, &lsb); if (adv) *adv = (float)aw; if (g < 0 || g >= f->ng || depth > 6 || !f->loca.n || !f->glyf.n) return -1; const uint8_t *l = f->d + f->loca.o; if ((uint32_t)(f->longloc ? 4 : 2) * (uint32_t)(g + 2) > f->loca.n) return -1;
    uint32_t a = f->longloc ? W32(l + 4 * g) : 2 * W16(l + 2 * g), z = f->longloc ? W32(l + 4 * g + 4) : 2 * W16(l + 2 * g + 2); if (z > f->glyf.n) z = f->glyf.n; const uint8_t *p = f->d + f->glyf.o + a, *e = f->d + f->glyf.o + z; int nc = z > a + 10 ? I16(p) : 0, xmin = z > a + 10 ? I16(p + 2) : lsb;
    pt ph[4] = {{(float)(xmin - lsb), 0}, {(float)(xmin - lsb + aw), 0}, {0, 0}, {0, 0}};
    if (nc == 0) { if (f->var) gvar(f, g, ph, 4, 0, 0); if (adv) *adv = ph[1].x - ph[0].x; return 0; }
    p += 10;
    if (nc > 0) {
        if (p + 2 * nc + 2 > e) return -1; int np = (int)W16(p + 2 * nc - 2) + 1; uint16_t *end = malloc((size_t)nc * 2); pt *v = malloc((size_t)(np + 4) * sizeof(pt)); uint8_t *fg = malloc((size_t)np + 1); if (!end || !v || !fg) { free(end); free(v); free(fg); return -1; }
        for (int i = 0; i < nc; i++) end[i] = (uint16_t)W16(p + 2 * i); p += 2 * nc; p += 2 + W16(p); int bad = 0;
        for (int i = 0; i < np; ) { if (p >= e) { bad = 1; break; } uint8_t c = *p++; fg[i++] = c; if (c & 8) { if (p >= e) { bad = 1; break; } int r = *p++; while (r-- && i < np) fg[i++] = c; } }
        int x = 0, y = 0; for (int i = 0; i < np && !bad; i++) { if (fg[i] & 2) { if (p >= e) { bad = 1; break; } int d = *p++; x += fg[i] & 16 ? d : -d; } else if (!(fg[i] & 16)) { if (p + 2 > e) { bad = 1; break; } x += I16(p); p += 2; } v[i].x = (float)x; }
        for (int i = 0; i < np && !bad; i++) { if (fg[i] & 4) { if (p >= e) { bad = 1; break; } int d = *p++; y += fg[i] & 32 ? d : -d; } else if (!(fg[i] & 32)) { if (p + 2 > e) { bad = 1; break; } y += I16(p); p += 2; } v[i].y = (float)y; }
        if (bad) { free(end); free(v); free(fg); return -1; } memcpy(v + np, ph, sizeof ph); if (f->var) gvar(f, g, v, np + 4, end, nc); if (adv) *adv = v[np + 1].x - v[np].x; float ox = v[np].x;
        if (out) for (int c = 0, s = 0; c < nc; c++) { int en = end[c], n = en - s + 1; if (en >= np || n < 2) { s = en + 1; continue; }
#define PX(i) (m[0] * (v[s + (i) % n].x - ox) + m[2] * v[s + (i) % n].y + m[4])
#define PY(i) (m[1] * (v[s + (i) % n].x - ox) + m[3] * v[s + (i) % n].y + m[5])
#define ON(i) (fg[s + (i) % n] & 1)
            int st = 0; while (st < n && !ON(st)) st++; float sx, sy; if (st == n) { st = 0; sx = (PX(0) + PX(n - 1)) / 2; sy = (PY(0) + PY(n - 1)) / 2; move_to(out, sx, sy); st = -1; } else { sx = PX(st); sy = PY(st); move_to(out, sx, sy); }
            int k = st + 1, last = st + n; if (st == -1) last = n - 1; for (; k <= last; k++) { if (ON(k)) { line_to(out, PX(k), PY(k)); continue; } float nx, ny; int nk = k; if (k == last) { nx = sx; ny = sy; } else if (ON(k + 1)) { nx = PX(k + 1); ny = PY(k + 1); nk = k + 1; } else { nx = (PX(k) + PX(k + 1)) / 2; ny = (PY(k) + PY(k + 1)) / 2; } quad(out, PX(k), PY(k), nx, ny, tol); k = nk; }
            close_(out); s = en + 1; }
        free(end); free(v); free(fg); return 0; }
    /* put together from other letters */
    const uint8_t *q = p; int nk = 0, fl_; do { if (q + 4 > e) return -1; fl_ = (int)W16(q); q += 4 + (fl_ & 1 ? 4 : 2) + (fl_ & 8 ? 2 : fl_ & 0x40 ? 4 : fl_ & 0x80 ? 8 : 0); nk++; } while (fl_ & 0x20);
    pt *cv = malloc((size_t)(nk + 4) * sizeof(pt)); if (!cv) return -1; memset(cv, 0, (size_t)nk * sizeof(pt)); memcpy(cv + nk, ph, sizeof ph); if (f->var) gvar(f, g, cv, nk + 4, 0, 0); if (adv) *adv = cv[nk + 1].x - cv[nk].x;
    if (out) for (int i = 0; i < nk && p + 4 <= e; i++) { int w = (int)W16(p), gi = (int)W16(p + 2); p += 4; float dx = 0, dy = 0, t[4] = {1, 0, 0, 1}; if (w & 1) { if (w & 2) { dx = (float)I16(p); dy = (float)I16(p + 2); } p += 4; } else { if (w & 2) { dx = (float)(int8_t)p[0]; dy = (float)(int8_t)p[1]; } p += 2; }
        if (w & 8) { t[0] = t[3] = F214(p); p += 2; } else if (w & 0x40) { t[0] = F214(p); t[3] = F214(p + 2); p += 4; } else if (w & 0x80) { t[0] = F214(p); t[1] = F214(p + 2); t[2] = F214(p + 4); t[3] = F214(p + 6); p += 8; } dx += cv[i].x - cv[nk].x; dy += cv[i].y;
        float k[6] = {m[0] * t[0] + m[2] * t[1], m[1] * t[0] + m[3] * t[1], m[0] * t[2] + m[2] * t[3], m[1] * t[2] + m[3] * t[3], m[0] * dx + m[2] * dy + m[4], m[1] * dx + m[3] * dy + m[5]}; tt_glyph(f, gi, out, k, tol, depth + 1, 0); }
    free(cv); return 0;
}
/* ---- CFF */
typedef struct { uint32_t n, off, data, end; int sz; } idx;	/* an INDEX: count, where its offsets and its data are */
static int idx_at(const wt_face *f, uint32_t o, idx *x) { x->n = 0; if (o + 2 > f->n) return -1; x->n = W16(f->d + o); if (!x->n) { x->end = o + 2; return 0; } x->sz = f->d[o + 2]; if (x->sz < 1 || x->sz > 4) return -1; x->off = o + 3; x->data = x->off + (x->n + 1) * (uint32_t)x->sz - 1; if (x->data >= f->n) return -1; uint32_t v = 0; for (int i = 0; i < x->sz; i++) v = v << 8 | f->d[x->off + x->n * (uint32_t)x->sz + (uint32_t)i]; x->end = x->data + v; return x->end > f->n ? -1 : 0; }
static int idx_get(const wt_face *f, const idx *x, uint32_t i, uint32_t *a, uint32_t *z) { if (i >= x->n) return -1; uint32_t v = 0, w = 0; for (int k = 0; k < x->sz; k++) { v = v << 8 | f->d[x->off + i * (uint32_t)x->sz + (uint32_t)k]; w = w << 8 | f->d[x->off + (i + 1) * (uint32_t)x->sz + (uint32_t)k]; } *a = x->data + v; *z = x->data + w; return *z > f->n || *a > *z ? -1 : 0; }
static int dict(const wt_face *f, uint32_t a, uint32_t z, int op, double *o, int cap) {	/* the numbers in front of op (12 x: 1200 + x) */
    double s[48]; int n = 0; const uint8_t *d = f->d; while (a < z) { int b = d[a++]; if (b <= 21) { int k = b; if (b == 12 && a < z) k = 1200 + d[a++]; if (k == op) { for (int i = 0; i < n && i < cap; i++) o[i] = s[i]; return n; } n = 0; continue; } double v = 0;
        if (b == 28) { v = I16(d + a); a += 2; } else if (b == 29) { v = (int32_t)W32(d + a); a += 4; } else if (b == 30) { double fr = 0; int neg = 0, ex = 0, es = 1, st = 0, end = 0; while (a < z && !end) { int by = d[a++]; for (int h = 0; h < 2 && !end; h++) { int q = h ? by & 15 : by >> 4; if (q < 10) { if (st == 0) v = v * 10 + q; else if (st == 1) { fr /= 10; v += q * fr; } else ex = ex * 10 + q; } else if (q == 10) { st = 1; fr = 1; } else if (q == 11) st = 2; else if (q == 12) { st = 2; es = -1; } else if (q == 14) neg = 1; else if (q == 15) end = 1; } } while (ex-- > 0) v = es > 0 ? v * 10 : v / 10; if (neg) v = -v; }
        else if (b >= 32 && b <= 246) v = b - 139; else if (b >= 247 && b <= 250) v = (b - 247) * 256 + d[a++] + 108; else if (b >= 251 && b <= 254) v = -(b - 251) * 256 - d[a++] - 108; if (n < 48) s[n++] = v; } return 0;
}
static void cff_open(wt_face *f) {
    uint32_t b = f->cff.o; if (f->cff.n < 8) return; idx nm, td, st, gs; if (idx_at(f, b + f->d[b + 2], &nm) || idx_at(f, nm.end, &td) || idx_at(f, td.end, &st) || idx_at(f, st.end, &gs)) return; uint32_t a, z; if (idx_get(f, &td, 0, &a, &z)) return; double v[8] = {0}; if (dict(f, a, z, 17, v, 1) < 1) return; f->c.cs = b + (uint32_t)v[0]; f->c.gs = st.end;
    if (dict(f, a, z, 18, v, 2) == 2) { uint32_t pa = b + (uint32_t)v[1], pz = pa + (uint32_t)v[0]; double s[1]; if (pz <= f->n && dict(f, pa, pz, 19, s, 1) == 1) f->c.ls = pa + (uint32_t)s[0]; } if (dict(f, a, z, 1236, v, 1) == 1) f->c.fda = b + (uint32_t)v[0]; if (dict(f, a, z, 1237, v, 1) == 1) f->c.fdsel = b + (uint32_t)v[0]; f->cffok = 1;
}
static uint32_t cff_lsub(wt_face *f, int g) {
    if (!f->c.fda || !f->c.fdsel) return f->c.ls; const uint8_t *s = f->d + f->c.fdsel; int fd = 0; if (s[0] == 0) fd = s[1 + g]; else if (s[0] == 3) { unsigned n = W16(s + 1); for (unsigned i = 0; i < n; i++) if (g >= (int)W16(s + 3 + 3 * i) && g < (int)W16(s + 6 + 3 * i)) { fd = s[5 + 3 * i]; break; } }
    idx x; uint32_t a, z; double v[2], r[1]; if (idx_at(f, f->c.fda, &x) || idx_get(f, &x, (uint32_t)fd, &a, &z) || dict(f, a, z, 18, v, 2) != 2) return 0; uint32_t pa = f->cff.o + (uint32_t)v[1], pz = pa + (uint32_t)v[0]; return pz <= f->n && dict(f, pa, pz, 19, r, 1) == 1 ? pa + (uint32_t)r[0] : 0;
}
typedef struct { wt_face *f; path *p; const float *m; float tol, s[64], x, y; int n, hints, wdone, ops; idx gs, ls; int hasls; } cs;
static void cm(cs *c, float dx, float dy) { c->x += dx; c->y += dy; move_to(c->p, c->m[0] * c->x + c->m[2] * c->y + c->m[4], c->m[1] * c->x + c->m[3] * c->y + c->m[5]); }
static void cln(cs *c, float dx, float dy) { c->x += dx; c->y += dy; line_to(c->p, c->m[0] * c->x + c->m[2] * c->y + c->m[4], c->m[1] * c->x + c->m[3] * c->y + c->m[5]); }
static void ccv(cs *c, float a, float b, float d, float e, float g, float h) { float x1 = c->x + a, y1 = c->y + b, x2 = x1 + d, y2 = y1 + e; c->x = x2 + g; c->y = y2 + h; const float *m = c->m; cubic(c->p, m[0] * x1 + m[2] * y1 + m[4], m[1] * x1 + m[3] * y1 + m[5], m[0] * x2 + m[2] * y2 + m[4], m[1] * x2 + m[3] * y2 + m[5], m[0] * c->x + m[2] * c->y + m[4], m[1] * c->x + m[3] * c->y + m[5], c->tol); }
static int cs_run(cs *c, uint32_t a, uint32_t z, int depth) {	/* 1: endchar */
    const uint8_t *d = c->f->d; float *s = c->s; if (depth > 10) return 1;
    while (a < z) { if (++c->ops > 40000) return 1; int b = d[a++];
        if (b >= 32 || b == 28) { float v; if (b == 28) { v = (float)I16(d + a); a += 2; } else if (b <= 246) v = (float)(b - 139); else if (b <= 250) v = (float)((b - 247) * 256 + d[a++] + 108); else if (b <= 254) v = (float)(-(b - 251) * 256 - d[a++] - 108); else { v = (int32_t)W32(d + a) / 65536.0f; a += 4; } if (c->n < 63) s[c->n++] = v; continue; }
        int n = c->n, i = 0;
        switch (b) {
        case 1: case 3: case 18: case 23: c->hints += n / 2; c->wdone = 1; break;
        case 19: case 20: c->hints += n / 2; c->wdone = 1; a += (uint32_t)(c->hints + 7) / 8; break;
        case 21: i = n > 2 && !c->wdone ? 1 : 0; c->wdone = 1; if (n - i >= 2) cm(c, s[n - 2], s[n - 1]); break;
        case 22: c->wdone = 1; if (n) cm(c, s[n - 1], 0); break;
        case 4: c->wdone = 1; if (n) cm(c, 0, s[n - 1]); break;
        case 5: for (; i + 1 < n; i += 2) cln(c, s[i], s[i + 1]); break;
        case 6: case 7: { int h = b == 6; for (; i < n; i++, h = !h) cln(c, h ? s[i] : 0, h ? 0 : s[i]); break; }
        case 8: for (; i + 5 < n; i += 6) ccv(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]); break;
        case 24: for (; i + 7 < n; i += 6) ccv(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]); if (i + 1 < n) cln(c, s[i], s[i + 1]); break;
        case 25: for (; i + 7 < n; i += 2) cln(c, s[i], s[i + 1]); if (i + 5 < n) ccv(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]); break;
        case 26: { float x = 0; if (n & 1) x = s[i++]; for (; i + 3 < n; i += 4, x = 0) ccv(c, x, s[i], s[i + 1], s[i + 2], 0, s[i + 3]); break; }
        case 27: { float y = 0; if (n & 1) y = s[i++]; for (; i + 3 < n; i += 4, y = 0) ccv(c, s[i], y, s[i + 1], s[i + 2], s[i + 3], 0); break; }
        case 30: case 31: { int h = b == 31; for (; i + 3 < n; i += 4, h = !h) { float l = n - i == 5 ? s[i + 4] : 0; if (h) ccv(c, s[i], 0, s[i + 1], s[i + 2], l, s[i + 3]); else ccv(c, 0, s[i], s[i + 1], s[i + 2], s[i + 3], l); } break; }
        case 10: case 29: { idx *x = b == 10 ? &c->ls : &c->gs; if (!n || (b == 10 && !c->hasls)) return 1; int bias = x->n < 1240 ? 107 : x->n < 33900 ? 1131 : 32768; int k = (int)s[--c->n] + bias; uint32_t sa, sz; if (k < 0 || idx_get(c->f, x, (uint32_t)k, &sa, &sz)) return 1; if (cs_run(c, sa, sz, depth + 1)) return 1; continue; }
        case 11: return 0;
        case 14: close_(c->p); return 1;
        case 12: { int o = d[a++]; if (o == 35 && n >= 12) { ccv(c, s[0], s[1], s[2], s[3], s[4], s[5]); ccv(c, s[6], s[7], s[8], s[9], s[10], s[11]); } else if (o == 34 && n >= 7) { ccv(c, s[0], 0, s[1], s[2], s[3], 0); ccv(c, s[4], 0, s[5], -s[2], s[6], 0); } else if (o == 36 && n >= 9) { ccv(c, s[0], s[1], s[2], s[3], s[4], 0); ccv(c, s[5], 0, s[6], s[7], s[8], -(s[1] + s[3] + s[7])); }
            else if (o == 37 && n >= 11) { float dx = s[0] + s[2] + s[4] + s[6] + s[8], dy = s[1] + s[3] + s[5] + s[7] + s[9]; ccv(c, s[0], s[1], s[2], s[3], s[4], s[5]); if (ab(dx) > ab(dy)) ccv(c, s[6], s[7], s[8], s[9], s[10], -dy); else ccv(c, s[6], s[7], s[8], s[9], -dx, s[10]); } break; }
        default: break; }
        c->n = 0; }
    return 0;
}
static int cff_glyph(wt_face *f, int g, path *p, const float *m, float tol) { cs c; memset(&c, 0, sizeof c); c.f = f; c.p = p; c.m = m; c.tol = tol; idx x; uint32_t a, z, l; if (idx_at(f, f->c.cs, &x) || idx_get(f, &x, (uint32_t)g, &a, &z) || idx_at(f, f->c.gs, &c.gs)) return -1; if ((l = cff_lsub(f, g))) c.hasls = !idx_at(f, l, &c.ls); cs_run(&c, a, z, 0); close_(p); return 0; }
/* ---- GPOS / GSUB: which lookups a feature uses */
static int feat(const wt_face *f, tab t, const char *a, const char *b, uint32_t *o, int cap) {
    if (t.n < 10) return 0; const uint8_t *g = f->d + t.o, *e = g + t.n, *fl_ = g + W16(g + 6), *ll = g + W16(g + 8); if (fl_ + 2 > e || ll + 2 > e) return 0; unsigned n = W16(fl_), nl = W16(ll); int k = 0;
    for (unsigned i = 0; i < n && fl_ + 8 + 6 * i <= e; i++) { const uint8_t *r = fl_ + 2 + 6 * i; if (memcmp(r, a, 4) && (!b || memcmp(r, b, 4))) continue; const uint8_t *q = fl_ + W16(r + 4); if (q + 4 > e) continue; unsigned c = W16(q + 2); for (unsigned j = 0; j < c && q + 6 + 2 * j <= e; j++) { unsigned li = W16(q + 4 + 2 * j); if (li >= nl || ll + 4 + 2 * li > e) continue; uint32_t lo = (uint32_t)(ll - f->d) + W16(ll + 2 + 2 * li); if (lo + 6 > f->n) continue; int dup = 0; for (int z = 0; z < k; z++) if (o[z] == lo) dup = 1; if (!dup && k < cap) o[k++] = lo; } }
    for (int i = 1; i < k; i++) for (int j = i; j && o[j] < o[j - 1]; j--) { uint32_t z = o[j]; o[j] = o[j - 1]; o[j - 1] = z; } return k;
}
static int covered(const uint8_t *c, const uint8_t *e, int g) { if (c + 4 > e) return -1; unsigned fm = W16(c), n = W16(c + 2), lo = 0, hi = n; if (fm == 1) { if (c + 4 + 2 * n > e) return -1; while (lo < hi) { unsigned m = (lo + hi) / 2; int v = (int)W16(c + 4 + 2 * m); if (v == g) return (int)m; if (v < g) lo = m + 1; else hi = m; } } else if (fm == 2) { if (c + 4 + 6 * n > e) return -1; while (lo < hi) { unsigned m = (lo + hi) / 2; const uint8_t *r = c + 4 + 6 * m; if (g < (int)W16(r)) hi = m; else if (g > (int)W16(r + 2)) lo = m + 1; else return (int)W16(r + 4) + g - (int)W16(r); } } return -1; }
static int class_of(const uint8_t *c, const uint8_t *e, int g) { if (c + 4 > e) return 0; unsigned fm = W16(c); if (fm == 1) { int s = (int)W16(c + 2), n = (int)W16(c + 4); return g >= s && g < s + n && c + 8 + 2 * (g - s) <= e ? (int)W16(c + 6 + 2 * (g - s)) : 0; } if (fm == 2) { unsigned lo = 0, hi = W16(c + 2); if (c + 4 + 6 * hi > e) return 0; while (lo < hi) { unsigned m = (lo + hi) / 2; const uint8_t *r = c + 4 + 6 * m; if (g < (int)W16(r)) hi = m; else if (g > (int)W16(r + 2)) lo = m + 1; else return (int)W16(r + 4); } } return 0; }
static int bits(unsigned v) { int n = 0; for (; v; v &= v - 1) n++; return n; }
static int kern_raw(wt_face *f, int a, int b) {
    const uint8_t *e = f->d + f->n; int z = 0;
    for (int i = 0; i < f->nk; i++) { const uint8_t *l = f->d + f->klook[i]; unsigned ty = W16(l), n = W16(l + 4); for (unsigned j = 0; j < n && l + 8 + 2 * j <= e; j++) { const uint8_t *s = l + W16(l + 6 + 2 * j); unsigned t = ty; if (s + 10 > e) continue; if (t == 9) { t = W16(s + 2); s += W32(s + 4); if (s + 10 > e || s < f->d) continue; } if (t != 2) continue;
            int cv = covered(s + W16(s + 2), e, a); if (cv < 0) continue; unsigned v1 = W16(s + 4), v2 = W16(s + 6); int xo = 2 * bits(v1 & 3), rs = 2 * (bits(v1) + bits(v2));
            if (W16(s) == 1) { if (cv >= (int)W16(s + 8) || s + 12 + 2 * cv > e) continue; const uint8_t *p = s + W16(s + 10 + 2 * cv); if (p + 2 > e) continue; unsigned lo = 0, hi = W16(p); int hit = 0; if (p + 2 + hi * (unsigned)(2 + rs) > e) continue; while (lo < hi) { unsigned m = (lo + hi) / 2; const uint8_t *r = p + 2 + m * (unsigned)(2 + rs); int g = (int)W16(r); if (g == b) { if (v1 & 4) z += I16(r + 2 + xo); hit = 1; break; } if (g < b) lo = m + 1; else hi = m; } if (hit) break; }
            else if (W16(s) == 2 && s + 16 <= e) { int c1 = class_of(s + W16(s + 8), e, a), c2 = class_of(s + W16(s + 10), e, b), n1 = (int)W16(s + 12), n2 = (int)W16(s + 14); if (c1 >= n1 || c2 >= n2) continue; const uint8_t *r = s + 16 + (c1 * n2 + c2) * rs; if (r + rs > e) continue; if (v1 & 4) z += I16(r + xo); break; } } }
    if (!f->nk && f->kern.n > 18) { const uint8_t *k = f->d + f->kern.o; if (W32(k) == 0x10000) {	/* Apple's layout: pair lists (format 0), not the vertical ones */
            unsigned nt = W32(k + 4); int v = 0; k += 8; for (unsigned i = 0; i < nt && k + 16 <= e; i++) { uint32_t ln = W32(k), lo = 0, hi = W16(k + 8), key = (uint32_t)a << 16 | (uint32_t)b; if (!(k[4] & 0xe0) && k[5] == 0 && k + 16 + 6 * hi <= e) while (lo < hi) { uint32_t m = (lo + hi) / 2, x = W32(k + 16 + 6 * m); if (x == key) { v += (int16_t)W16(k + 20 + 6 * m); break; } if (x < key) lo = m + 1; else hi = m; } if (ln < 16) break; k += ln; } return v; }
        if (W16(k) == 0) { unsigned nt = W16(k + 2); k += 4; for (unsigned i = 0; i < nt && k + 14 <= e; i++) { unsigned ln = W16(k + 2), cov = W16(k + 4); if ((cov >> 8) == 0 && (cov & 1)) { uint32_t lo = 0, hi = W16(k + 6), key = (uint32_t)a << 16 | (uint32_t)b; if (k + 14 + 6 * hi <= e) while (lo < hi) { uint32_t m = (lo + hi) / 2, v = W32(k + 14 + 6 * m); if (v == key) return I16(k + 18 + 6 * m); if (v < key) lo = m + 1; else hi = m; } } k += ln; } } }
    return z;
}
double wt_kern(wt_face *f, int a, int b) { if ((!f->nk && !f->kern.n) || !a || !b) return 0; uint32_t k = (uint32_t)a << 16 | (uint32_t)b, h = (k * 2654435761u) >> 23; if (f->kc[h].k != k) { f->kc[h].v = (short)kern_raw(f, a, b); f->kc[h].k = k; } return (double)f->kc[h].v / f->upem; }
int wt_liga(wt_face *f, const int *g, int n, int *used) {
    const uint8_t *e = f->d + f->n; for (int i = 0; i < f->nl; i++) { const uint8_t *l = f->d + f->llook[i]; unsigned ty = W16(l), c = W16(l + 4); for (unsigned j = 0; j < c && l + 8 + 2 * j <= e; j++) { const uint8_t *s = l + W16(l + 6 + 2 * j); unsigned t = ty; if (s + 8 > e) continue; if (t == 7) { t = W16(s + 2); s += W32(s + 4); if (s + 8 > e) continue; } if (t != 4) continue; int cv = covered(s + W16(s + 2), e, g[0]); if (cv < 0 || cv >= (int)W16(s + 4) || s + 8 + 2 * cv > e) continue; const uint8_t *q = s + W16(s + 6 + 2 * cv); if (q + 2 > e) continue; unsigned m = W16(q); int best = 0, bl = 0;
            for (unsigned k = 0; k < m && q + 4 + 2 * k <= e; k++) { const uint8_t *r = q + W16(q + 2 + 2 * k); if (r + 4 > e) continue; int cc = (int)W16(r + 2); if (cc > n || cc <= bl || r + 4 + 2 * (cc - 1) > e) continue; int x = 1; while (x < cc && (int)W16(r + 4 + 2 * (x - 1)) == g[x]) x++; if (x == cc) { best = (int)W16(r); bl = cc; } } if (best) { *used = bl; return best; } } } return 0;
}
/* ---- */
wt_face *wt_open(const uint8_t *d, size_t n, int wght, double opsz, int fake) {
    tab h, hh, mx, o2; if (n > 0x7fffffff || !find_tab(d, (uint32_t)n, "head", &h) || h.n < 54 || !find_tab(d, (uint32_t)n, "hhea", &hh) || hh.n < 36 || !find_tab(d, (uint32_t)n, "maxp", &mx) || mx.n < 6) return 0;
    wt_face *f = malloc(sizeof *f); if (!f) return 0; memset(f, 0, sizeof *f); f->d = d; f->n = (uint32_t)n; f->fake = fake; f->upem = (int)W16(d + h.o + 18); f->longloc = (int)W16(d + h.o + 50); f->ng = (int)W16(d + mx.o + 4); f->nhm = (int)W16(d + hh.o + 34); if (!f->upem || !f->ng) { free(f); return 0; }
    f->asc = I16(d + hh.o + 4); f->desc = -I16(d + hh.o + 6); f->gap = I16(d + hh.o + 8); if (find_tab(d, f->n, "OS/2", &o2) && o2.n >= 78) { const uint8_t *q = d + o2.o; if ((W16(q + 62) & 0x80) || (!f->asc && !f->desc)) { f->asc = I16(q + 68); f->desc = -I16(q + 70); f->gap = I16(q + 72); } if (!f->asc && !f->desc) { f->asc = (int)W16(q + 74); f->desc = (int)W16(q + 76); } }
    find_tab(d, f->n, "hmtx", &f->hmtx); find_tab(d, f->n, "loca", &f->loca); find_tab(d, f->n, "glyf", &f->glyf); if (find_tab(d, f->n, "CFF ", &f->cff)) cff_open(f); find_tab(d, f->n, "GPOS", &f->gpos); find_tab(d, f->n, "GSUB", &f->gsub); find_tab(d, f->n, "kern", &f->kern); find_tab(d, f->n, "gvar", &f->gvar); find_tab(d, f->n, "HVAR", &f->hvar);
    { tab t; if (opsz > 0 && find_tab(d, f->n, "trak", &t) && t.n > 20) { const uint8_t *b = d + t.o, *e = b + t.n; unsigned h = W16(b + 6); if (h && b + h + 8 <= e) { unsigned nt = W16(b + h), ns = W16(b + h + 2); uint32_t so = W32(b + h + 4); for (unsigned i = 0; i < nt && b + h + 16 + 8 * i <= e; i++) if (!W32(b + h + 8 + 8 * i)) { const uint8_t *v = b + W16(b + h + 14 + 8 * i), *z = b + so; if (!ns || v + 2 * ns > e || z + 4 * ns > e) break;	/* San Francisco: how much closer or wider at which size */
        #define SZ(k) ((double)(int32_t)W32(z + 4 * (k)) / 65536)
        #define VL(k) ((double)(int16_t)W16(v + 2 * (k)))
        unsigned k = 0; while (k < ns && SZ(k) < opsz) k++; double q = k == 0 ? VL(0) : k == ns ? VL(ns - 1) : VL(k - 1) + (VL(k) - VL(k - 1)) * (opsz - SZ(k - 1)) / (SZ(k) - SZ(k - 1)); f->trk = (float)(q / f->upem); break; } } } }
    pick_cmap(f); axes(f, wght, opsz); f->nk = feat(f, f->gpos, "kern", 0, f->klook, 24); f->nl = feat(f, f->gsub, "liga", "rlig", f->llook, 24);
    f->advc = malloc((size_t)f->ng * sizeof(float)); f->advh = malloc((size_t)f->ng); if (!f->advc || !f->advh) { wt_close(f); return 0; } memset(f->advh, 0, (size_t)f->ng); return f;
}
void wt_close(wt_face *f) { if (f) { free(f->advc); free(f->advh); free(f); } }
double wt_adv(wt_face *f, int g) {
    if (g < 0 || g >= f->ng) return 0; if (f->advh[g]) return f->advc[g]; float a = (float)hadv(f, g, 0);
    if (f->var) { if (f->hvar.n > 20) { const uint8_t *t = f->d + f->hvar.o, *e = t + f->hvar.n; uint32_t so = W32(t + 4), mo = W32(t + 8); unsigned o = 0, in = (unsigned)g; if (mo && t + mo + 4 <= e) { const uint8_t *m = t + mo; unsigned ef = m[1]; uint32_t mc = m[0] ? W32(m + 2) : W16(m + 2); const uint8_t *q = m + (m[0] ? 6 : 4); int sz = (int)((ef >> 4 & 3) + 1), ib = (int)(ef & 15) + 1; uint32_t k = (uint32_t)g < mc ? (uint32_t)g : mc ? mc - 1 : 0, v = 0; if (q + (k + 1) * (uint32_t)sz <= e) for (int i = 0; i < sz; i++) v = v << 8 | q[k * (uint32_t)sz + (uint32_t)i]; o = v >> ib; in = v & ((1u << ib) - 1); } if (so && so < f->hvar.n) a += ivs(f, t + so, e, o, in); }
        else if (f->gvar.n) tt_glyph(f, g, 0, 0, 1, 0, &a); }
    f->advc[g] = a / (float)f->upem + f->trk; f->advh[g] = 1; return f->advc[g];
}
void wt_vmetrics(const wt_face *f, double *a, double *d, double *g) { *a = (double)f->asc / f->upem; *d = (double)f->desc / f->upem; *g = (double)f->gap / f->upem; }
/* ---- pictures: exact area coverage, summed along each row */
static void edge_(float *a, int w, int h, float x0, float y0, float x1, float y1) {
    if (y0 == y1) return; float dir = 1; if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; } float k = (x1 - x0) / (y1 - y0), x = x0; int ys = fl(y0), ye = cl(y1); if (ys < 0) { x -= y0 * k; y0 = 0; ys = 0; } if (ye > h) ye = h;
    for (int y = ys; y < ye; y++) { float t0 = y0 > (float)y ? y0 : (float)y, t1 = y1 < (float)(y + 1) ? y1 : (float)(y + 1), dy = t1 - t0; if (dy <= 0) continue; float xn = x + k * dy, d = dy * dir, xa = x < xn ? x : xn, xb = x < xn ? xn : x; if (xa < 0) xa = 0; if (xb < 0) xb = 0; if (xb > (float)(w - 2)) xb = (float)(w - 2); if (xa > xb) xa = xb; float *r = a + y * w; int i = fl(xa), j = cl(xb);
        if (j <= i + 1) { float m = .5f * (xa + xb) - (float)i; r[i] += d - d * m; r[i + 1] += d * m; }
        else { float s = 1 / (xb - xa), f0 = xa - (float)i, a0 = .5f * s * (1 - f0) * (1 - f0), f1 = xb - (float)j + 1, am = .5f * s * f1 * f1; r[i] += d * a0; if (j == i + 2) r[i + 1] += d * (1 - a0 - am); else { float a1 = s * (1.5f - f0); r[i + 1] += d * (a1 - a0); for (int q = i + 2; q < j - 1; q++) r[q] += d * s; float a2 = a1 + (float)(j - i - 3) * s; r[j - 1] += d * (1 - a2 - am); } r[j] += d * am; } x = xn; }
}
int wt_draw(wt_face *f, int g, double px, double subx, double suby, wt_bm *o) {
    memset(o, 0, sizeof *o); float s = (float)(px / f->upem), m[6] = {s, 0, f->fake & 2 ? s * 0.2126f : 0, -s, (float)subx, (float)suby}; path p; memset(&p, 0, sizeof p); if (f->cffok) cff_glyph(f, g, &p, m, 0.05f); else tt_glyph(f, g, &p, m, 0.05f, 0, 0); if (!p.n) { free(p.v); return 0; }
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f; for (int i = 0; i < p.n; i += 2) { float x = p.v[i], y = p.v[i + 1]; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; } float th = f->fake & 1 ? (float)px / 28 : 0; int l = fl(x0), t = fl(y0), w = cl(x1 + th) - l + 3, h = cl(y1) - t + 1; if (w < 1 || h < 1 || w > 2000 || h > 2000) { free(p.v); return -1; }
    float *a = malloc((size_t)w * (size_t)h * sizeof(float)); uint8_t *b = malloc((size_t)w * (size_t)h); if (!a || !b) { free(a); free(b); free(p.v); return -1; } memset(b, 0, (size_t)w * (size_t)h);
    for (int pass = 0; pass < (th > 0 ? 2 : 1); pass++) { memset(a, 0, (size_t)w * (size_t)h * sizeof(float)); float ox = (float)l - (pass ? th : 0); for (int i = 0; i < p.n; i += 4) edge_(a, w, h, p.v[i] - ox, p.v[i + 1] - (float)t, p.v[i + 2] - ox, p.v[i + 3] - (float)t);
        for (int y = 0; y < h; y++) { float c = 0; for (int x = 0; x < w; x++) { c += a[y * w + x]; float v = ab(c); if (v > 1) v = 1; int q = (int)(v * 255 + .5f); if (q > b[y * w + x]) b[y * w + x] = (uint8_t)q; } } }
    free(a); free(p.v); o->a = b; o->w = w; o->h = h; o->l = l; o->t = -t; return 0;
}
