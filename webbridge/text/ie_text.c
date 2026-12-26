/* ie_text: the text of web pages in Internet Explorer, drawn from the page's own fonts with smooth edges and exact spacing.
 * WebBridge names its fonts wtIIIIIIIIWWWFSSSSLLLBBBBB (all fixed width):  I: the font file /private/var/tmp/.wtfonts/IIIIIIII (hex)
 *   W: weight 100-900   F: 1 thicken, 2 slant   S: size in 1/10 px   L: letter spacing in 1/20 px + 500   B: hex; not 0: byte 0x21 + k is letter B + k (0x80000 + N: the font's picture number N + k)
 * IE asks the system for a font of that name and gets a number of ours (13000 and up); text measured or drawn while such a font is set is
 * measured and drawn here. Everything else goes to the system as before. Loaded by the launcher (runtime/rt_addon.h). */
#include "rt.h"
#include "tiny_all.h"
#include "rt_addon.h"
static const struct rt_addon *A;
#undef malloc
#undef free
#undef realloc
void *memcpy(void *d, const void *s, size_t n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { char *a = d; while (n--) *a++ = (char)c; return d; }
int memcmp(const void *x, const void *y, size_t n) { const unsigned char *a = x, *b = y; for (; n; n--, a++, b++) if (*a != *b) return *a - *b; return 0; }
static void *x_alloc(size_t n) { size_t *p = A->alloc(n + 16); if (!p) return 0; *p = n; return p + 4; }
static void x_free(void *p) { if (p) A->free_((size_t *)p - 4); }
static void *x_realloc(void *p, size_t n) { void *q = x_alloc(n); if (q && p) { size_t o = ((size_t *)p - 4)[0]; memcpy(q, p, o < n ? o : n); x_free(p); } return q; }
#define malloc x_alloc
#define free x_free
#define realloc x_realloc
#define WT_ENV
#include "wt_font.c"
#define F0 13000
#define NST 3000
static int RD(double x) { return x < 0 ? -(int)(0.5 - x) : (int)(x + 0.5); }

/* ---- font files and styles */
typedef struct file { uint32_t id; uint8_t *d; size_t n; struct file *next; } file;
typedef struct gc { uint32_t key; wt_bm b; struct gc *next; } gc;
typedef struct { char name[32]; uint32_t id, base; int wght, fake, nogood; double px, ls; wt_face *f; int asc, desc, lead; gc *h[64]; float w[256]; short g[256]; uint32_t used; } sty;
static file *files; static sty *st[NST]; static int nst; static uint32_t tick, cache_n, open_n;
static file *file_of(uint32_t id) {
    for (file *f = files; f; f = f->next) if (f->id == id) return f; char p[48] = "/private/var/tmp/.wtfonts/"; int k = 26; for (int i = 28; i >= 0; i -= 4) p[k++] = "0123456789abcdef"[id >> i & 15]; p[k] = 0;
    int fd = A->open_(p, O_RDONLY); if (fd < 0) return 0; long long n = A->size(fd); if (n < 100 || n > 24000000) { A->close_(fd); return 0; } uint8_t *d = A->version >= 2 ? A->map(fd, (size_t)n) : 0; if (d) { A->close_(fd); file *f = malloc(sizeof *f); f->id = id; f->d = d; f->n = (size_t)n; f->next = files; files = f; return f; } d = malloc((size_t)n); size_t g = 0; while (d && g < (size_t)n) { long r = A->read_(fd, d + g, (size_t)n - g); if (r <= 0) break; g += (size_t)r; } A->close_(fd); if (!d || g < (size_t)n) { free(d); return 0; }
    file *f = malloc(sizeof *f); f->id = id; f->d = d; f->n = g; f->next = files; files = f; return f;
}
static void drop_pictures(sty *s) { for (int i = 0; i < 64; i++) { for (gc *g = s->h[i], *n; g; g = n) { n = g->next; free(g->b.a); free(g); } s->h[i] = 0; } }
static sty *ready(int fnum) {	/* the style behind a font number, its font open */
    int i = fnum - F0; if (i < 0 || i >= nst) return 0; sty *s = st[i]; s->used = ++tick; if (s->f || s->nogood) return s->f ? s : 0;
    if (open_n > 160) { for (int k = 0; k < nst; k++) if (st[k]->f && st[k]->used + 400 < tick) { drop_pictures(st[k]); wt_close(st[k]->f); st[k]->f = 0; open_n--; } }
    file *f = file_of(s->id); s->f = f ? wt_open(f->d, f->n, s->wght, s->px, s->fake) : 0; if (!s->f) { s->nogood = 1; return 0; } open_n++;
    double a, d, g; wt_vmetrics(s->f, &a, &d, &g); s->asc = RD(a * s->px); s->desc = RD(d * s->px); s->lead = RD(g * s->px);
    for (int c = 0; c < 256; c++) { unsigned u = c < 128 ? (unsigned)c : mac[c - 128]; if (s->base && c > 0x20 && c < 0x7f) u = s->base + (unsigned)c - 0x21; int q = c < 32 ? 0 : s->base >= 0x80000u && c > 0x20 && c < 0x7f ? (int)(s->base - 0x80000u) + c - 0x21 : wt_gid(s->f, u); s->g[c] = (short)q; s->w[c] = c < 32 ? 0 : (float)(wt_adv(s->f, q) * s->px + s->ls); }
    return s;
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static int num(const uint8_t *p, int n, int b, uint32_t *o) { uint32_t v = 0; for (int i = 0; i < n; i++) { int h = hexv(p[i]); if (h < 0 || h >= b) return 0; v = v * (uint32_t)b + (uint32_t)h; } *o = v; return 1; }
static int by_name(const uint8_t *p) {	/* a Pascal string -> our font number, 0: not one of ours */
    if (p[0] != 26 || (p[1] | 32) != 'w' || (p[2] | 32) != 't') return 0; uint32_t id, w, f, s, l, b; if (!num(p + 3, 8, 16, &id) || !num(p + 11, 3, 10, &w) || !num(p + 14, 1, 10, &f) || !num(p + 15, 4, 10, &s) || !num(p + 19, 3, 10, &l) || !num(p + 22, 5, 16, &b)) return 0;
    char k[32]; for (int i = 0; i < 26; i++) k[i] = (char)(p[1 + i] >= 'A' && p[1 + i] <= 'Z' ? p[1 + i] | 32 : p[1 + i]); k[26] = 0; for (int i = nst - 1; i >= 0; i--) if (!memcmp(st[i]->name, k, 26)) return st[i]->nogood ? 0 : F0 + i;
    if (nst >= NST) return 0; if (!file_of(id)) return 0; sty *z = malloc(sizeof *z); if (!z) return 0; memset(z, 0, sizeof *z); memcpy(z->name, k, 27); z->id = id; z->wght = (int)w; z->fake = (int)f; z->px = s / 10.0; z->ls = ((int)l - 500) / 20.0; z->base = b; st[nst++] = z; return ready(F0 + nst - 1) ? F0 + nst - 1 : 0;
}
static double width(sty *s, const uint8_t *t, int n, double sp) { double w = 0; int p = 0; for (int i = 0; i < n; i++) { int c = t[i], g = s->g[c]; if (p) w += wt_kern(s->f, p, g) * s->px; w += s->w[c]; if (c == ' ') w += sp; p = c == ' ' ? 0 : g; } return w; }
static gc *picture(sty *s, int g, int q) {	/* q: quarter pixels to the right */
    uint32_t k = (uint32_t)g << 2 | (uint32_t)q; gc **h = &s->h[(k ^ k >> 6) & 63]; for (gc *p = *h; p; p = p->next) if (p->key == k) return p;
    if (cache_n > 9000) { for (int i = 0; i < nst; i++) if (st[i] != s) drop_pictures(st[i]); cache_n = 0; } gc *p = malloc(sizeof *p); if (!p) return 0; memset(p, 0, sizeof *p); p->key = k; wt_draw(s->f, g, s->px, q / 4.0, 0, &p->b); p->next = *h; *h = p; cache_n++; return p;
}

/* ---- calls into the system */
enum { F_GetPort, F_GetPortTextFont, F_GetPortTextFace, F_GetPortPenLocation, F_MoveTo, F_GetPortForeColor, F_GetPortPixMap, F_GetPixBaseAddr, F_GetPortVisibleRegion, F_GetPortClipRegion, F_NewRgn, F_SectRgn, F_GetWindowFromPort, F_LockPortBits, F_UnlockPortBits, F_QDAddRectToDirtyRegion, F_GetPortSpExtra, F_N };
static const char *const fn_[F_N] = {"_GetPort", "_GetPortTextFont", "_GetPortTextFace", "_GetPortPenLocation", "_MoveTo", "_GetPortForeColor", "_GetPortPixMap", "_GetPixBaseAddr", "_GetPortVisibleRegion", "_GetPortClipRegion", "_NewRgn", "_SectRgn", "_GetWindowFromPort", "_LockPortBits", "_UnlockPortBits", "_QDAddRectToDirtyRegion", "_GetPortSpExtra"};
static uint32_t fa[F_N];
static uint32_t sys(int f, uint32_t a, uint32_t b, uint32_t c) { C.r[3] = a; C.r[4] = b; C.r[5] = c; C.lr = 0x50u; if (!fa[f]) return 0; A->call(fa[f]); return C.r[3]; }
/* what a caller expects back: everything else is his to lose in a call */
typedef struct { uint32_t r[32], lr, ctr, cr, xer; } regs;
static void keep(regs *s) { cpu_t *c = &C; for (int i = 0; i < 32; i++) s->r[i] = c->r[i]; s->lr = c->lr; s->ctr = c->ctr; s->cr = c->cr; s->xer = c->xer; }
static void restore(const regs *s) { cpu_t *c = &C; for (int i = 0; i < 32; i++) c->r[i] = s->r[i]; c->lr = s->lr; c->ctr = s->ctr; c->cr = s->cr; c->xer = s->xer; }
#define SYS_BEGIN regs sv_; keep(&sv_); C.r[1] = (C.r[1] - 768) & ~15u; uint32_t tmp = C.r[1] + 128; S32(C.r[1], sv_.r[1])
#define SYS_END restore(&sv_)
#define BACK(v) do { C.r[3] = (uint32_t)(v); C.ret = C.lr; return; } while (0)
static uint32_t cur_port(uint32_t tmp) { sys(F_GetPort, tmp, 0, 0); return L32(tmp); }
/* is one of our fonts set in the current port? */
static sty *cur(void) { SYS_BEGIN; uint32_t p = cur_port(tmp); int f = p ? (int)(int16_t)sys(F_GetPortTextFont, p, 0, 0) : 0; SYS_END; return f >= F0 && f < F0 + nst ? ready(f) : 0; }

/* ---- drawing */
typedef struct { uint8_t *base; int rb, bits, l, t, r, b; uint32_t rgn; } dst;	/* l t r b: the pixels' rectangle in the port's coordinates */
/* the part of [x0, x1) on row y that is inside the region; calls f for each piece */
static int rgn_spans(uint32_t rp, int y, int x0, int x1, int (*o)[2], int cap) {
    int sz = (int)L16(rp), t = (int16_t)L16(rp + 2), l = (int16_t)L16(rp + 4), b = (int16_t)L16(rp + 6), r = (int16_t)L16(rp + 8), n = 0; if (y < t || y >= b) return 0; if (x0 < l) x0 = l; if (x1 > r) x1 = r; if (x0 >= x1) return 0; if (sz <= 10) { o[0][0] = x0; o[0][1] = x1; return 1; }
    /* rows of "y, x x x ..., 0x7fff": every x turns inside to outside or back from that row down */
    static int e[512]; int ne = 0; uint32_t p = rp + 10, z = rp + (uint32_t)sz; while (p + 2 <= z) { int ry = (int16_t)L16(p); p += 2; if (ry == 0x7fff || ry > y) break; while (p + 2 <= z) { int x = (int16_t)L16(p); p += 2; if (x == 0x7fff) break; int i = 0; while (i < ne && e[i] < x) i++; if (i < ne && e[i] == x) { for (int k = i; k + 1 < ne; k++) e[k] = e[k + 1]; ne--; } else if (ne < 512) { for (int k = ne; k > i; k--) e[k] = e[k - 1]; e[i] = x; ne++; } } }
    for (int i = 0; i + 1 < ne && n < cap; i += 2) { int a = e[i] > x0 ? e[i] : x0, c = e[i + 1] < x1 ? e[i + 1] : x1; if (a < c) { o[n][0] = a; o[n][1] = c; n++; } } return n;
}
static uint8_t lut[2][256];	/* how dark: like the letters of a present-day Mac */
static void lut_make(void) {	/* v^0.72 and v^0.88 by square roots: x^(1/2), x^(1/4), x^(1/8) ... */
    for (int k = 0; k < 2; k++) { int e = k ? 225 : 184; for (int i = 0; i < 256; i++) { double x = i / 255.0, r = 1, q = x; for (int b = 0; b < 8; b++) { q = __builtin_sqrt(q); if (e & (128 >> b)) r *= q; } lut[k][i] = (uint8_t)(i ? r * 255 + .5 : 0); } }
}
static void put(dst *d, int x, int y, int n, const uint8_t *a, int solid, uint32_t col) {	/* n pixels from (x, y): coverage a, or all of them */
    const uint8_t *lt = lut[((col >> 16 & 255) * 3 + (col >> 8 & 255) * 6 + (col & 255)) > 1500]; int cr = col >> 16 & 255, cg = col >> 8 & 255, cb = col & 255; uint8_t *p = d->base + (y - d->t) * d->rb + (x - d->l) * (d->bits / 8);
    for (int i = 0; i < n; i++, p += d->bits / 8) { int v = solid ? 255 : lt[a[i]]; if (!v) continue;
        if (d->bits == 32) { if (v == 255) { p[1] = (uint8_t)cr; p[2] = (uint8_t)cg; p[3] = (uint8_t)cb; } else { p[1] = (uint8_t)(p[1] + ((cr - p[1]) * v + 127) / 255); p[2] = (uint8_t)(p[2] + ((cg - p[2]) * v + 127) / 255); p[3] = (uint8_t)(p[3] + ((cb - p[3]) * v + 127) / 255); } }
        else { int w = p[0] << 8 | p[1], r = (w >> 10 & 31) * 255 / 31, g = (w >> 5 & 31) * 255 / 31, b = (w & 31) * 255 / 31; r += (cr - r) * v / 255; g += (cg - g) * v / 255; b += (cb - b) * v / 255; w = (w & 0x8000) | (r * 31 + 127) / 255 << 10 | (g * 31 + 127) / 255 << 5 | (b * 31 + 127) / 255; p[0] = (uint8_t)(w >> 8); p[1] = (uint8_t)w; } }
}
static void row(dst *d, int x, int y, int n, const uint8_t *a, int solid, uint32_t col) { int sp[24][2]; if (y < d->t || y >= d->b) return; int x0 = x < d->l ? d->l : x, x1 = x + n > d->r ? d->r : x + n; if (x0 >= x1) return; int k = rgn_spans(d->rgn, y, x0, x1, sp, 24); for (int i = 0; i < k; i++) put(d, sp[i][0], y, sp[i][1] - sp[i][0], a ? a + (sp[i][0] - x) : 0, solid, col); }
static int logged;
static double draw(sty *s, const uint8_t *t, int n) {	/* at the pen; moves it */
    static uint32_t rv, rc; double w = 0; SYS_BEGIN; uint32_t port = cur_port(tmp); if (!rv) { rv = sys(F_NewRgn, 0, 0, 0); rc = sys(F_NewRgn, 0, 0, 0); }
    sys(F_GetPortPenLocation, port, tmp + 8, 0); int py = (int16_t)L16(tmp + 8), px = (int16_t)L16(tmp + 10), face = (int)(sys(F_GetPortTextFace, port, 0, 0) & 255); sys(F_GetPortForeColor, port, tmp + 16, 0); uint32_t col = L8(tmp + 16) << 16 | L8(tmp + 18) << 8 | L8(tmp + 20); double sp = (int32_t)sys(F_GetPortSpExtra, port, 0, 0) / 65536.0; if (sp > 200 || sp < -200) sp = 0;
    uint32_t win = sys(F_GetWindowFromPort, port, 0, 0); if (win) sys(F_LockPortBits, port, 0, 0); uint32_t pmh = sys(F_GetPortPixMap, port, 0, 0), pm = pmh ? L32(pmh) : 0; uint32_t base = pmh ? sys(F_GetPixBaseAddr, pmh, 0, 0) : 0;
    sys(F_GetPortVisibleRegion, port, rv, 0); sys(F_GetPortClipRegion, port, rc, 0); sys(F_SectRgn, rv, rc, rc); pm = pmh ? L32(pmh) : 0; dst d; memset(&d, 0, sizeof d);
    if (pm) { d.base = HP(base); d.rb = (int)(L16(pm + 4) & 0x3fff); d.t = (int16_t)L16(pm + 6); d.l = (int16_t)L16(pm + 8); d.b = (int16_t)L16(pm + 10); d.r = (int16_t)L16(pm + 12); d.bits = (int)L16(pm + 32); d.rgn = L32(rc); }
    if (logged < 6) { logged++; A->log("[text] draw %d bytes at %d,%d in port %08x (window %08x): pixels %08x, %d a row, %d bits, %d,%d-%d,%d; region %d bytes; colour %06x face %d; %s\n", n, px, py, port, win, base, d.rb, d.bits, d.l, d.t, d.r, d.b, d.rgn ? (int)L16(d.rgn) : 0, col, face, s->name); }
    int ok = pm && base && (d.bits == 32 || d.bits == 16) && d.rgn; double x = px; int pg = 0;
    for (int i = 0; i < n; i++) { int c = t[i], g = s->g[c]; if (pg) x += wt_kern(s->f, pg, g) * s->px; pg = c == ' ' ? 0 : g;
        if (ok && c > 32 && g) { double q = x + 0.125; int xi = (int)q; if (xi > q) xi--; int fq = (int)((q - xi) * 4); gc *p = picture(s, g, fq & 3); if (p && p->b.a) for (int y = 0; y < p->b.h; y++) row(&d, xi + p->b.l, py - p->b.t + y, p->b.w, p->b.a + y * p->b.w, 0, col); }
        x += s->w[c]; if (c == ' ') x += sp; }
    w = x - px; int wi = RD(w); if (ok && (face & 4)) { int th = RD(s->px / 15); if (th < 1) th = 1; int y0 = py + (RD(s->px * 0.1) > 1 ? RD(s->px * 0.1) : 1); for (int y = 0; y < th; y++) row(&d, px, y0 + y, wi, 0, 1, col); }
    if (win) { sys(F_UnlockPortBits, port, 0, 0); S16(tmp + 24, (uint32_t)(py - s->asc - 2)); S16(tmp + 26, (uint32_t)(px - 2)); S16(tmp + 28, (uint32_t)(py + s->desc + 2)); S16(tmp + 30, (uint32_t)(px + wi + 3)); sys(F_QDAddRectToDirtyRegion, port, tmp + 24, 0); }
    sys(F_MoveTo, (uint32_t)(px + wi), (uint32_t)py, 0); SYS_END; return w;
}

/* ---- the calls we take over */
#define OVERS X(CopyMask) X(CopyDeepMask) X(GetFNum) X(GetFontName) X(FontToScript) X(FontScript) X(GetFontInfo) X(FontMetrics) X(TextWidth) X(CharWidth) X(StringWidth) X(DrawText) X(DrawChar) X(StdText) X(PixelToChar) X(CharToPixel) X(IsOutline) X(OutlineMetrics) X(DrawJustified) X(VisibleLength) X(PortionLine) X(TruncText) X(StyledLineBreak) X(OTInetStringToAddress)
#define X(n) O_##n,
enum { OVERS O_N };
#undef X
#define X(n) "_" #n,
static const char *const on[O_N] = { OVERS };
#undef X
static void (*orig[O_N])(void); static uint32_t oa[O_N]; static uint8_t told[O_N];
#define PASS(k) do { if (A->version >= 3) A->enter(orig[k]); else orig[k](); return; } while (0)
static void note(int k) { if (!told[k]) { told[k] = 1; A->log("[text] %s with a page font (r3-r8 %08x %08x %08x %08x %08x %08x, lr %08x)\n", on[k] + 1, C.r[3], C.r[4], C.r[5], C.r[6], C.r[7], C.r[8], C.lr); } }
static void h_GetFNum(void) { uint32_t np = C.r[3], o = C.r[4]; if (np && L8(np) == 26 && (L8(np + 1) | 32) == 'w') { int f = by_name(HP(np)); static int k; if (k < 12) { k++; A->log("[text] font %.26s -> %d\n", (const char *)HP(np + 1), f); } S16(o, (uint32_t)f); BACK(0); } PASS(O_GetFNum); }
static void h_GetFontName(void) { int f = (int16_t)C.r[3]; if (f >= F0 && f < F0 + nst) { uint32_t o = C.r[4]; S8(o, 26); memcpy(HP(o + 1), st[f - F0]->name, 26); BACK(0); } PASS(O_GetFontName); }
static void h_FontToScript(void) { int f = (int16_t)C.r[3]; if (f >= F0 && f < F0 + nst) BACK(0); PASS(O_FontToScript); }
static void h_FontScript(void) { if (cur()) BACK(0); PASS(O_FontScript); }
static void h_GetFontInfo(void) { sty *s = cur(); if (!s) PASS(O_GetFontInfo); note(O_GetFontInfo); uint32_t o = C.r[3]; S16(o, (uint32_t)s->asc); S16(o + 2, (uint32_t)s->desc); S16(o + 4, (uint32_t)RD(s->px * 1.2)); S16(o + 6, 0); BACK(0); }
static void h_FontMetrics(void) { sty *s = cur(); if (!s) PASS(O_FontMetrics); note(O_FontMetrics); uint32_t o = C.r[3]; S32(o, (uint32_t)s->asc << 16); S32(o + 4, (uint32_t)s->desc << 16); S32(o + 8, 0); S32(o + 12, (uint32_t)RD(s->px * 1.2) << 16); S32(o + 16, 0); BACK(0); }
static void h_TextWidth(void) { sty *s = cur(); if (!s) PASS(O_TextWidth); note(O_TextWidth); BACK((int16_t)RD(width(s, HP(C.r[3]) + (int16_t)C.r[4], (int16_t)C.r[5], 0))); }
static void h_CharWidth(void) { sty *s = cur(); if (!s) PASS(O_CharWidth); note(O_CharWidth); BACK((int16_t)RD(s->w[C.r[3] & 255])); }
static void h_StringWidth(void) { sty *s = cur(); if (!s) PASS(O_StringWidth); note(O_StringWidth); BACK((int16_t)RD(width(s, HP(C.r[3]) + 1, *HP(C.r[3]), 0))); }
#ifdef MASKTEST
static void masktest(void);
#else
#define masktest() ((void)0)
#endif
static void h_DrawText(void) { masktest(); sty *s = cur(); if (!s) PASS(O_DrawText); note(O_DrawText); draw(s, HP(C.r[3]) + (int16_t)C.r[4], (int16_t)C.r[5]); BACK(0); }
static void h_DrawChar(void) { sty *s = cur(); if (!s) PASS(O_DrawChar); note(O_DrawChar); uint8_t c = (uint8_t)C.r[3]; draw(s, &c, 1); BACK(0); }
static void h_StdText(void) { sty *s = cur(); if (!s) PASS(O_StdText); note(O_StdText); draw(s, HP(C.r[4]), (int16_t)C.r[3]); BACK(0); }
static void h_PixelToChar(void) {	/* (text, length, slop, pixel width, *leading edge, *width left, ...) -> where a click lands */
    sty *s = cur(); if (!s) PASS(O_PixelToChar); note(O_PixelToChar); const uint8_t *t = HP(C.r[3]); int n = (int)C.r[4], p = 0; double w = (int32_t)C.r[6] / 65536.0, x = 0; uint32_t le = C.r[7], wr = C.r[8]; for (int i = 0; i < n; i++) { int g = s->g[t[i]]; double k = p ? wt_kern(s->f, p, g) * s->px : 0, a = s->w[t[i]] + k; if (w < x + a) { int lead = w < x + a / 2; if (le) S8(le, (uint32_t)lead); if (wr) S32(wr, 0xffffffffu); BACK(lead ? i : i + 1); } x += a; p = t[i] == ' ' ? 0 : g; }
    if (le) S8(le, 0); if (wr) S32(wr, (uint32_t)(int32_t)((w - x) * 65536)); BACK(n);
}
static void h_CharToPixel(void) { sty *s = cur(); if (!s) PASS(O_CharToPixel); note(O_CharToPixel); int o = (int)C.r[6], n = (int)C.r[4]; BACK((int16_t)RD(width(s, HP(C.r[3]), o < n ? o : n, 0))); }
static void h_IsOutline(void) { if (cur()) BACK(1); PASS(O_IsOutline); }
static void h_DrawJustified(void) { sty *s = cur(); if (!s) PASS(O_DrawJustified); note(O_DrawJustified); draw(s, HP(C.r[3]), (int)C.r[4]); BACK(0); }
static void h_VisibleLength(void) { sty *s = cur(); if (!s) PASS(O_VisibleLength); int n = (int)C.r[4]; while (n > 0 && *HP(C.r[3] + (uint32_t)n - 1) == ' ') n--; BACK(n); }
static void h_OutlineMetrics(void) { if (cur()) note(O_OutlineMetrics); PASS(O_OutlineMetrics); }
static void h_PortionLine(void) { if (cur()) note(O_PortionLine); PASS(O_PortionLine); }
static void h_StyledLineBreak(void) {	/* (text, length, start, end, flags, *room left (Fixed), *first run on the line? -> where the line ends) -> 0 after a word, 1 inside one, 2 the run fits */
    sty *s = cur(); if (!s) PASS(O_StyledLineBreak); note(O_StyledLineBreak); const uint8_t *t = HP(C.r[3]); int i = (int)C.r[5], b = i, e = (int)C.r[6], last = -1, p = 0; uint32_t wr = C.r[8], of = C.r[9]; if (e > (int)C.r[4]) e = (int)C.r[4];
    double room_ = (int32_t)L32(wr) / 65536.0, x = 0; int first = L32(of) != 0;
    for (; i < e; i++) { int c = t[i]; if (c == 13 || c == 10) { S32(of, (uint32_t)(i + 1)); BACK(0); } int g = s->g[c]; double a = s->w[c] + (p ? wt_kern(s->f, p, g) * s->px : 0);
        if (c != ' ' && c != 9 && x + a > room_ + 0.5) { if (last > b) { S32(of, (uint32_t)last); BACK(0); } if (!first) { S32(of, (uint32_t)b); BACK(0); } S32(of, (uint32_t)(i > b ? i : b + 1)); BACK(1); }
        x += a; p = c == ' ' ? 0 : g; if (c == ' ' || c == 9 || (c == '-' && i > b && t[i - 1] != ' ')) last = i + 1; }
    S32(of, (uint32_t)e); S32(wr, (uint32_t)(int32_t)((room_ - x) * 65536)); BACK(2);
}
static void h_TruncText(void) { if (cur()) note(O_TruncText); PASS(O_TruncText); }
/* Words typed in the address bar. IE takes one word for the name of a computer, and sends several to Microsoft's search page, gone for years: "The specified
 * server could not be found". Both names are given this Mac's own address, where WebBridge turns them into a search (wb_serve.c: words_of) */
static void h_OTInetStringToAddress(void) {	/* (service, name, *answer) */
    static const char here[] = "127.0.0.1", *const gone[] = { "home.microsoft.com", "ie.search.msn.com", "auto.search.msn.com", "localhost" }; uint32_t a = C.r[4]; const char *n = a ? (const char *)HP(a) : 0; int l = 0, dot = 0; if (!n) PASS(O_OTInetStringToAddress); while (l < 255 && n[l]) dot |= n[l++] == '.' ;
    int k = 0; for (; k < 4; k++) { int i = 0; while (gone[k][i] && (n[i] >= 'A' && n[i] <= 'Z' ? n[i] + 32 : n[i]) == gone[k][i]) i++; if (!gone[k][i] && !n[i]) break; }
    if (l && l < 255 && (k < 3 || (k == 4 && !dot))) { C.r[4] = (uint32_t)(uintptr_t)here; static int t; if (t < 8) { t++; A->log("[text] words in the address bar: to WebBridge\n"); } } PASS(O_OTInetStringToAddress);
}
/* The system's libraries call one another directly, past the launcher's table (text fields: TextEdit -> DrawText). So the machine code of each
 * function gets a jump to ours at its very start; its first instructions move to a piece of memory from which the rest is reached. */
__asm__(".text\n_ie_sc:\n popl %ecx\n movl (%esp), %eax\n lcall $0x2b, $0\n pushl %ecx\n jnc 1f\n movl $-1, %eax\n1: ret\n");
long ie_sc(long n, long a, long b, long c);
__asm__(".text\n_ie_err:\n popl %ecx\n movl (%esp), %eax\n lcall $0x2b, $0\n pushl %ecx\n jc 1f\n xorl %eax, %eax\n1: ret\n");
long ie_err(long n, long a, long b, long c);			/* a system call: 0 or its error number */
/* Dec 24: the first launch on a new system "unexpectedly quit" in QuickDraw's _Merge32Msk (called from CopyMask): it read past the end of the mask's
 * memory, in the middle of a row of 204 bytes. Why IE has such a mask is not known yet (the log line below will tell its size). Only the rows that are there are drawn.
 * Is there memory? utimes() copies 16 bytes from the address first (14 = there is none), then does not find the file. */
static int there(uint32_t a) { return a >= 4096 && ie_err(138, (long)(uintptr_t)"/private/var/tmp/.wt-none/x", (long)(a & ~15u), 0) != 14; }
static int rows_there(uint32_t bits, uint32_t rect, const char *who) {	/* how many of the rectangle's rows can be read (from the top), of a BitMap, a PixMap or a port */
    int t = (int16_t)L16(rect), b = (int16_t)L16(rect + 4), r = (int16_t)L16(rect + 6), n = b - t; if (n <= 0) return n; if (!there(bits)) return 0;
    uint32_t rb = L16(bits + 4); if ((rb & 0xc000) == 0xc000) { uint32_t h = L32(bits); if (!there(h) || !there(L32(h))) return n; bits = L32(h); rb = L16(bits + 4); }
    uint32_t base = L32(bits); int depth = rb & 0x8000 ? L16(bits + 32) : 1, bt = (int16_t)L16(bits + 6), bl = (int16_t)L16(bits + 8); rb &= 0x3fff; if (!base || !rb || t < bt || depth < 1 || depth > 32) return n;
    uint32_t w = (uint32_t)((r - bl) * depth + 7) / 8; if (r <= bl || w > rb) w = rb;
#define ROW(k) there(base + (uint32_t)(t - bt + (k)) * rb + w - 1)
    if (ROW(n - 1)) return n; int lo = 0, hi = n - 1; while (lo < hi) { int m = (lo + hi) / 2; if (ROW(m)) lo = m + 1; else hi = m; }
    static int said; if (said++ < 20) A->log("[pictures] %s: %d of %d rows are there (rows %d-%d of %d-%d, %d bytes each, %d bits, at %08x)\n", who, lo, n, t, b, bt, (int16_t)L16(bits + 10), rb, depth, base);
    return lo;
}
static void masked(int which) {	/* (picture, mask, destination, three rectangles, ...) */
    uint32_t q[3] = { C.r[6], C.r[7], C.r[8] }; static int16_t cut[3][4]; int n[3], k;
    for (int i = 0; i < 3; i++) if (!there(q[i])) PASS(which); for (int i = 0; i < 3; i++) n[i] = (int16_t)L16(q[i] + 4) - (int16_t)L16(q[i]);
    int a = rows_there(C.r[3], q[0], "picture"), b = rows_there(C.r[4], q[1], "mask"); if (a == n[0] && b == n[1]) PASS(which);
    k = a < b ? a : b; if (k <= 0 || n[0] != n[1] || n[1] != n[2]) { C.ret = C.lr; return; }
    for (int i = 0; i < 3; i++) { uint32_t to = (uint32_t)(uintptr_t)cut[i]; S32(to, L32(q[i])); S32(to + 4, L32(q[i] + 4)); S16(to + 4, (uint16_t)(L16(q[i]) + k)); C.r[6 + i] = to; } PASS(which);
}
#ifdef MASKTEST
static uint32_t gcall(const char *n, int c, const uint32_t *a) { uint32_t f = A->find(n); if (!f) { A->log("[masktest] no %s\n", n); return 0; } for (int i = 0; i < c; i++) C.r[3 + i] = a[i]; A->call(f); return C.r[3]; }
static void pix(uint8_t *m, uint32_t base, int rb, int w, int h, int d, uint32_t tab) {
    uint32_t p = (uint32_t)(uintptr_t)m; memset(m, 0, 52); S32(p, base); S16(p + 4, (uint16_t)(rb | 0x8000)); S16(p + 10, (uint16_t)h); S16(p + 12, (uint16_t)w); S32(p + 22, 0x480000); S32(p + 26, 0x480000);
    if (d == 32) S16(p + 30, 16); S16(p + 32, (uint16_t)d); S16(p + 34, d == 32 ? 3 : 1); S16(p + 36, 8); S32(p + 42, tab);
}
static void masktest(void) {	/* a 201 x 20 picture; its mask's memory ends in row 10, 108 bytes into the row, as in the crash */
    static int done; if (done++) return; cpu_t keep = C; C.r[1] = (C.r[1] - 2048) & ~15u; enum { W = 201, H = 20 }; static uint8_t ps[52], pm[52], pd[52]; static uint32_t rc[2];
    uint8_t *s = A->alloc(W * 4 * H), *d = A->alloc(W * 4 * H), *b = A->alloc(65536); uint32_t end = ((uint32_t)(uintptr_t)b + 32768) & ~4095u, m = end - 10 * 204 - 108; for (int i = 0; i < W * 4 * H; i++) { s[i] = 0x55; d[i] = 0; }
    memset((void *)(uintptr_t)m, 0xff, end - m); uint32_t g[1] = { 40 }, tab = gcall("_GetCTable", 1, g); pix(ps, (uint32_t)(uintptr_t)s, W * 4, W, H, 32, 0); pix(pd, (uint32_t)(uintptr_t)d, W * 4, W, H, 32, 0); pix(pm, m, 204, W, H, 8, tab);
    uint32_t r = (uint32_t)(uintptr_t)rc; S32(r, 0); S16(r + 4, H); S16(r + 6, W); uint32_t a[6] = { (uint32_t)(uintptr_t)ps, (uint32_t)(uintptr_t)pm, (uint32_t)(uintptr_t)pd, r, r, r };
    long e = ie_err(74, (long)end, 4096, 0); A->log("[masktest] page after the mask closed (%d): readable %d, before it %d\n", (int)e, there(end), there(end - 16)); gcall("_CopyMask", 6, a);
    int rows = 0; for (int y = 0; y < H; y++) { int n = 0; for (int x = 0; x < W * 4; x++) n += d[y * W * 4 + x] != 0; rows += n > W * 2; } ie_err(74, (long)end, 4096, 7); A->log("[masktest] still alive; %d rows drawn (10 expected)\n", rows);
    memset(d, 0, W * 4 * H); memset((void *)(uintptr_t)m, 0xff, 204 * H); gcall("_CopyMask", 6, a); rows = 0; for (int y = 0; y < H; y++) { int n = 0; for (int x = 0; x < W * 4; x++) n += d[y * W * 4 + x] != 0; rows += n > W * 2; } A->log("[masktest] whole mask: %d rows drawn (20 expected)\n", rows);
    A->free_(s); A->free_(d); A->free_(b); C = keep;
}
#endif
static void h_CopyMask(void) { masked(O_CopyMask); }
static void h_CopyDeepMask(void) { masked(O_CopyDeepMask); }
static int modrm(const uint8_t *p) { int m = p[0] >> 6, r = p[0] & 7, n = 1; if (m == 3) return 1; if (r == 4) { if (m == 0 && (p[1] & 7) == 5) n += 4; n++; } if (m == 0 && r == 5) n += 4; return n + (m == 1 ? 1 : m == 2 ? 4 : 0); }
static int ilen(const uint8_t *p) {	/* bytes of an instruction that may be moved; 0: not one of the usual ones */
    int k = 0; while (p[k] == 0x66 || p[k] == 0xf2 || p[k] == 0xf3) k++; uint8_t o = p[k]; int imm = k && p[0] == 0x66 ? 2 : 4;
    if (o >= 0x50 && o <= 0x5f) return k + 1; if (o == 0x90) return k + 1; if (o >= 0xb8 && o <= 0xbf) return k + 1 + imm; if (o >= 0xa0 && o <= 0xa3) return k + 5; if (o == 0x68) return k + 5; if (o == 0x6a) return k + 2;
    if (o < 0x40 && (o & 7) < 4) return k + 1 + modrm(p + k + 1); if (o >= 0x84 && o <= 0x8d && o != 0x8c) return k + 1 + modrm(p + k + 1); if (o == 0x80 || o == 0x83 || o == 0xc6 || o == 0xc0 || o == 0xc1) return k + 2 + modrm(p + k + 1); if (o == 0x81 || o == 0xc7) return k + 1 + imm + modrm(p + k + 1);
    if (o == 0x0f) { uint8_t q = p[k + 1]; if ((q >= 0x10 && q <= 0x17) || (q >= 0x28 && q <= 0x2f) || (q >= 0x51 && q <= 0x6f) || q == 0x7e || q == 0x7f || (q >= 0xb6 && q <= 0xb7) || q == 0xbe || q == 0xbf || q == 0xd6 || q == 0xef) return k + 2 + modrm(p + k + 2); if (q >= 0xc8 && q <= 0xcf) return k + 2; } return 0;
}
static uint8_t *room; static int room_n;
static void (*patch(void (*f)(void), void (*to)(void)))(void) {	/* from now on f is to; back comes the old f. 0: it was left alone */
    uint8_t *p = (uint8_t *)(uintptr_t)f; int n = 0; while (n < 5) { int l = ilen(p + n); if (!l) return 0; n += l; } if (!room) room = A->alloc(4096); if (!room || room_n + n + 5 > 4096) return 0;
    long pg = (long)((uintptr_t)p & ~4095u); if (ie_sc(74 /* mprotect */, pg, 8192, 7) == -1) return 0; uint8_t *q = room + room_n; room_n += (n + 5 + 15) & ~15; memcpy(q, p, (size_t)n); q[n] = 0xe9; *(int32_t *)(q + n + 1) = (int32_t)(p + n - (q + n + 5));
    p[0] = 0xe9; *(int32_t *)(p + 1) = (int32_t)((uint8_t *)(uintptr_t)to - (p + 5)); return (void (*)(void))(uintptr_t)q;
}
int start(const struct rt_addon *a) {
    if (a->version < 1) return 0; A = a; lut_make(); for (int i = 0; i < F_N; i++) { fa[i] = a->find(fn_[i]); if (!fa[i]) a->log("[text] no %s\n", fn_[i]); }
    if (!fa[F_GetPort] || !fa[F_GetPortTextFont] || !fa[F_GetPortPixMap] || !fa[F_GetPixBaseAddr] || !fa[F_NewRgn] || !fa[F_MoveTo]) return 0;
    static void (*const h[O_N])(void) = {
#define X(n) h_##n,
        OVERS
#undef X
    }; int n = 0; for (int i = 0; i < O_N; i++) { oa[i] = a->find(on[i]); if (!oa[i]) { a->log("[text] no %s\n", on[i]); continue; } orig[i] = a->orig(oa[i]); if (!orig[i]) continue; void (*o)(void) = patch(orig[i], h[i]); if (o) orig[i] = o; else { const uint8_t *b = (const uint8_t *)(uintptr_t)orig[i]; a->log("[text] %s: %02x %02x %02x %02x %02x %02x %02x %02x: not at its start\n", on[i] + 1, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]); a->over(oa[i], h[i]); } n++; } return n;
}
