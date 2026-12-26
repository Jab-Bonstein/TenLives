/* wb_image.c -- any image format -> one IE 5 can show. IE 5 (Mac) shows JPEG, GIF and PNG (with real alpha); everything
 * else is decoded here and re-encoded: WebP (libwebp, BSD), SVG (nanosvg, zlib), BMP / TGA / PSD / PNM / PIC (stb_image,
 * public domain). Opaque results become JPEG, transparent ones PNG (stb_image_write, public domain). */
#include "wb_sys.h"
#include <math.h>
#include "webp/decode.h"
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#define STBI_ONLY_PSD
#define STBI_ONLY_PNM
#define STBI_ONLY_PIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvg.h"
#include "nanosvgrast.h"
/* kept in shape and centred unless the drawing says otherwise (nanosvg would stretch it) */
static NSVGimage *svg_parse(char *txt) {
    char *a = strstr(txt, "<svg"), *z = a ? strchr(a, '>') : 0, *p = a ? strstr(a, "preserveAspectRatio") : 0; if (!a || !z || (p && p < z)) return nsvgParse(txt, "px", 96.0f);
    size_t n = strlen(txt), at = (size_t)(a - txt) + 4; static const char k[] = " preserveAspectRatio=\"xMidYMid meet\""; char *t = malloc(n + sizeof k); if (!t) return 0; memcpy(t, txt, at); memcpy(t + at, k, sizeof k - 1); strcpy(t + at + sizeof k - 1, txt + at); NSVGimage *i = nsvgParse(t, "px", 96.0f); free(t); return i;
}

int wb_png_or_jpeg(const unsigned char *rgba, int w, int h, unsigned char **out, size_t *outn, const char **ct);

static int ci_has(const char *s, const char *needle) {
    size_t n = strlen(needle);
    for (; *s; s++) { size_t i = 0; while (i < n && s[i] && ((s[i] | 32) == (needle[i] | 32))) i++; if (i == n) return 1; }
    return 0;
}

/* the formats IE 5 shows itself */
int wb_image_native(const char *ct) {
    return ci_has(ct, "image/jpeg") || ci_has(ct, "image/jpg") || ci_has(ct, "image/pjpeg") || ci_has(ct, "image/gif") ||
           ci_has(ct, "image/png") || ci_has(ct, "image/x-icon") || ci_has(ct, "image/vnd.microsoft.icon");
}

/* 0: *out (malloc'd) holds a JPEG or PNG, *outct its type; -1: not decodable here */
int wb_image_transcode(const unsigned char *in, size_t n, const char *ct, unsigned char **out, size_t *outn, const char **outct,
                       char *what, size_t wn) {
    unsigned char *rgba = 0; int w = 0, h = 0, free_kind = 0;
    if (n >= 12 && !memcmp(in, "RIFF", 4) && !memcmp(in + 8, "WEBP", 4)) {
        rgba = WebPDecodeRGBA(in, n, &w, &h); free_kind = 1;
        snprintf(what, wn, "WebP");
    } else if (ci_has(ct, "svg") || (n > 5 && (!memcmp(in, "<svg", 4) || !memcmp(in, "<?xml", 5)))) {
        char *txt = malloc(n + 1);
        if (!txt) return -1;
        memcpy(txt, in, n); txt[n] = 0;
        NSVGimage *img = svg_parse(txt);
        free(txt);
        if (!img) return -1;
        float sw = img->width > 0 ? img->width : 300, sh = img->height > 0 ? img->height : 150, sc = 1.0f;
        if (sw > 1600 || sh > 1600) sc = 1600.0f / (sw > sh ? sw : sh);
        w = (int)(sw * sc + 0.5f); h = (int)(sh * sc + 0.5f);
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        NSVGrasterizer *r = nsvgCreateRasterizer();
        rgba = r ? malloc((size_t)w * h * 4) : 0;
        if (rgba) nsvgRasterize(r, img, 0, 0, sc, rgba, w, h, w * 4);
        if (r) nsvgDeleteRasterizer(r);
        nsvgDelete(img);
        free_kind = 2;
        snprintf(what, wn, "SVG");
    } else {
        int comp = 0;
        rgba = stbi_load_from_memory(in, (int)n, &w, &h, &comp, 4);
        free_kind = 3;
        snprintf(what, wn, "image (%s)", ct[0] ? ct : "unknown type");
    }
    if (!rgba || w <= 0 || h <= 0) { if (rgba) { if (free_kind == 1) WebPFree(rgba); else free(rgba); } return -1; }
    int e = wb_png_or_jpeg(rgba, w, h, out, outn, outct);
    if (free_kind == 1) WebPFree(rgba); else if (free_kind == 3) stbi_image_free(rgba); else free(rgba);
    size_t l = strlen(what); snprintf(what + l, wn - l, " %dx%d", w, h);
    return e;
}

/* A photo far wider than the screen (CDNs send 2400 px to "retina" browsers): decode, scale down with an area average,
 * re-encode. IE 5 then downloads and decodes a fraction of it. 0 and *out set: smaller JPEG; -1: keep the original. */
int wb_image_shrink_jpeg(const unsigned char *in, size_t n, int max_w, unsigned char **out, size_t *outn, char *what, size_t wn) {
    int w = 0, h = 0, comp = 0;
    if (n < 4 || in[0] != 0xFF || in[1] != 0xD8) return -1;
    if (!stbi_info_from_memory(in, (int)n, &w, &h, &comp) || w <= max_w || (long)w * h > 16000000L) return -1;	/* 64 MB decoded: Cheetah RAM */
    unsigned char *src = stbi_load_from_memory(in, (int)n, &w, &h, &comp, 4);
    if (!src) return -1;
    int nw = max_w, nh = (int)((long)h * max_w / w); if (nh < 1) nh = 1;
    unsigned char *dst = malloc((size_t)nw * nh * 4);
    if (!dst) { stbi_image_free(src); return -1; }
    for (int y = 0; y < nh; y++) {
        int y0 = (int)((long)y * h / nh), y1 = (int)((long)(y + 1) * h / nh); if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < nw; x++) {
            int x0 = (int)((long)x * w / nw), x1 = (int)((long)(x + 1) * w / nw); if (x1 <= x0) x1 = x0 + 1;
            unsigned long acc[4] = {0, 0, 0, 0}, cnt = 0;
            for (int yy = y0; yy < y1; yy++) {
                const unsigned char *r = src + ((size_t)yy * w + x0) * 4;
                for (int xx = x0; xx < x1; xx++, r += 4) { acc[0] += r[0]; acc[1] += r[1]; acc[2] += r[2]; cnt++; }
            }
            unsigned char *d = dst + ((size_t)y * nw + x) * 4;
            d[0] = (unsigned char)(acc[0] / cnt); d[1] = (unsigned char)(acc[1] / cnt); d[2] = (unsigned char)(acc[2] / cnt); d[3] = 255;
        }
    }
    stbi_image_free(src);
    const char *ct;
    int e = wb_png_or_jpeg(dst, nw, nh, out, outn, &ct);
    free(dst);
    if (e || *outn >= n) { if (!e) free(*out); return -1; }
    snprintf(what, wn, "JPEG %dx%d -> %dx%d", w, h, nw, nh);
    return 0;
}

static void svg_raster(NSVGimage *img, float ox, float oy, float sc, unsigned char *d, int w, int h);
/* A picture at the size the page shows it (w x h, 0: unknown): decoded whatever its format, cut to that shape, scaled down
 * with an area average, re-encoded. IE 5 then has a few KB to decode instead of a few hundred. -1: IE can take it as it is.
 * w below 0: the page does not say the size, IE will show it at its own; it must not be wider than -w (its column) */
int wb_image_fit(const unsigned char *in, size_t n, const char *ct, int w, int h, unsigned char **out, size_t *outn, const char **outct) {
    int iw = 0, ih = 0, comp = 0, native = 0, cap = w < 0; if (cap) w = -w; unsigned char *px = 0;
    if (n > 6 && !memcmp(in, "GIF8", 4) && !(cap && stbi_info_from_memory(in, (int)n, &iw, &ih, &comp) && iw > w)) return -1;
    if (ci_has(ct, "svg") || (n > 5 && (!memcmp(in, "<svg", 4) || !memcmp(in, "<?xml", 5)))) {
        char *txt = malloc(n + 1); if (!txt) return -1; memcpy(txt, in, n); txt[n] = 0; NSVGimage *img = svg_parse(txt); free(txt); if (!img) return -1;
        float sw = img->width > 0 ? img->width : 300, sh = img->height > 0 ? img->height : 150, sc = w > 0 ? w / sw : h > 0 ? h / sh : 1.0f; if (sw * sc > 1200) sc = 1200 / sw; if (sh * sc > 1200) sc = 1200 / sh;
        iw = (int)(sw * sc + 0.5f); ih = (int)(sh * sc + 0.5f); if (iw < 1) iw = 1; if (ih < 1) ih = 1; px = calloc((size_t)iw * ih, 4); if (px) svg_raster(img, 0, 0, sc, px, iw, ih); nsvgDelete(img); if (!px) return -1;
        int e = wb_png_or_jpeg(px, iw, ih, out, outn, outct); free(px); return e;
    }
    if (n >= 12 && !memcmp(in, "RIFF", 4) && !memcmp(in + 8, "WEBP", 4)) { if (!WebPGetInfo(in, n, &iw, &ih) || (long)iw * ih > 24000000L) return -1; unsigned char *q = WebPDecodeRGBA(in, n, &iw, &ih); if (!q) return -1; px = malloc((size_t)iw * ih * 4); if (px) memcpy(px, q, (size_t)iw * ih * 4); WebPFree(q); }
    else {
        if (!stbi_info_from_memory(in, (int)n, &iw, &ih, &comp) || (long)iw * ih > 24000000L) return -1; native = wb_image_native(ct) || in[0] == 0xff || in[0] == 0x89;
        if (cap && iw > w) ; else { if (native && n < 60000 && (!w || iw <= w * 2)) return -1; if (native && w && iw <= w + w / 4 && n < 200000) return -1; }
        px = stbi_load_from_memory(in, (int)n, &iw, &ih, &comp, 4);
    }
    if (!px) return -1; int cx = 0, cy = 0, cw = iw, ch = ih, nw = iw, nh = ih;
    if (w > 0 && h > 0) { if ((long)cw * h > (long)ch * w) { int z = (int)((long)ch * w / h); if (z < cw * 95 / 100) { cx = (cw - z) / 2; cw = z; } } else { int z = (int)((long)cw * h / w); if (z < ch * 95 / 100) { cy = (ch - z) / 2; ch = z; } } }	/* object-fit: cover */
    if (w > 0 && cw > w) { nw = w; nh = h > 0 ? h : (int)((long)ch * w / cw); } else { nw = cw; nh = ch; } if (nh < 1) nh = 1; if (nw < 1) nw = 1;
    unsigned char *d = malloc((size_t)nw * nh * 4); if (!d) { free(px); return -1; }
    for (int y = 0; y < nh; y++) { int y0 = (int)((long)y * ch / nh), y1 = (int)((long)(y + 1) * ch / nh); if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < nw; x++) { int x0 = (int)((long)x * cw / nw), x1 = (int)((long)(x + 1) * cw / nw); if (x1 <= x0) x1 = x0 + 1; unsigned a[4] = {0}, k = 0;
            for (int yy = y0; yy < y1; yy++) { const unsigned char *s = px + ((size_t)(yy + cy) * iw + x0 + cx) * 4; for (int xx = x0; xx < x1; xx++, s += 4) { unsigned al = s[3]; a[0] += s[0] * al; a[1] += s[1] * al; a[2] += s[2] * al; a[3] += al; k++; } }
            unsigned char *o = d + ((size_t)y * nw + x) * 4; if (a[3]) { o[0] = (unsigned char)(a[0] / a[3]); o[1] = (unsigned char)(a[1] / a[3]); o[2] = (unsigned char)(a[2] / a[3]); } else o[0] = o[1] = o[2] = 255; o[3] = (unsigned char)(a[3] / k); } }
    free(px); int e = wb_png_or_jpeg(d, nw, nh, out, outn, outct); free(d); if (!e && native && *outn >= n && !(cap && iw > w)) { free(*out); return -1; } return e;
}

/* ------------------------------------------------------------------ for the real layout (engine/wb_layout.c) */
int wb_png(const unsigned char *rgba, int w, int h, unsigned char **out, size_t *outn);
static int is_svg(const unsigned char *in, size_t n, const char *ct) { if (ci_has(ct, "svg")) return 1; size_t i = 0; while (i < n && in[i] <= ' ') i++; return n > i + 5 && (!memcmp(in + i, "<svg", 4) || !memcmp(in + i, "<?xml", 5)); }
static double svg_num(const char *p) { while (*p == ' ' || *p == '"' || *p == '\'' || *p == '=') p++; double v = 0, f = 0.1; int any = 0; while (*p >= '0' && *p <= '9') { v = v * 10 + (*p++ - '0'); any = 1; } if (*p == '.') for (p++; *p >= '0' && *p <= '9'; p++) { v += (*p - '0') * f; f /= 10; any = 1; } while (*p == ' ') p++; return any && *p != '%' ? v : 0; }
/* how large a picture is by itself. 0: unknown */
int wb_image_size(const unsigned char *in, size_t n, const char *ct, int *w, int *h) {
    int comp; *w = *h = 0; if (n > 10 && !memcmp(in, "GIF8", 4)) { *w = in[6] | in[7] << 8; *h = in[8] | in[9] << 8; return *w > 0 && *h > 0; }
    if (n >= 12 && !memcmp(in, "RIFF", 4) && !memcmp(in + 8, "WEBP", 4)) return WebPGetInfo(in, n, w, h) != 0;
    if (is_svg(in, n, ct)) { char t[1500]; size_t l = 0, i = 0; while (i + 4 < n && memcmp(in + i, "<svg", 4)) i++; for (i += 4; i < n && in[i] != '>' && l < sizeof t - 1; i++) t[l++] = in[i] < ' ' ? ' ' : (char)in[i]; t[l] = 0; double a = 0, b = 0, vw = 0, vh = 0; char *p = strstr(t, " width"); if (p) a = svg_num(p + 6); p = strstr(t, " height"); if (p) b = svg_num(p + 7); p = strstr(t, "viewBox"); if (!p) p = strstr(t, "viewbox"); if (p) { p += 7; while (*p == ' ' || *p == '=' || *p == '"' || *p == '\'') p++; for (int k = 0; k < 4 && *p; k++) { double z = 0; while (*p == ' ' || *p == ',') p++; if (*p == '-') p++; z = svg_num(p); while (*p && *p != ' ' && *p != ',' && *p != '"' && *p != '\'') p++; if (k == 2) vw = z; if (k == 3) vh = z; } }
        if (a <= 0 && b <= 0) { a = vw; b = vh; } else if (a <= 0 && vh > 0) a = b * vw / vh; else if (b <= 0 && vw > 0) b = a * vh / vw; *w = (int)(a + 0.5); *h = (int)(b + 0.5); return *w > 0 && *h > 0; }
    return stbi_info_from_memory(in, (int)n, w, h, &comp) && *w > 0 && *h > 0;
}
/* resampling, one direction: every new pixel is a weighted sum (a tent as wide as the scale asks). px: RGBA, colours times alpha */
static void resample1(const unsigned char *s, int sn, int ss, unsigned char *d, int dn, int ds, int lines, int sl, int dl) {
    long k = ((long)sn << 12) / dn, sup = k > 4096 ? k : 4096; int mx = (int)((2 * sup) >> 12) + 3; int *w = malloc(sizeof(int) * (size_t)mx); if (!w) return;
    for (int i = 0; i < dn; i++) { long c = (long)(((long long)(2 * i + 1) * sn << 11) / dn); int a = (int)((c - sup) >> 12), b = (int)((c + sup) >> 12), n = 0; if (a < 0) a = 0; if (b > sn - 1) b = sn - 1; long t = 0; for (int j = a; j <= b && n < mx; j++) { long q = ((long)j << 12) + 2048 - c; if (q < 0) q = -q; long z = sup > q ? (sup - q) * 256 / (sup >> 4) : 0; w[n++] = (int)z; t += z; } if (t < 1) { w[0] = 4096; n = 1; t = 4096; } long left = 65536; for (int j = 0; j < n; j++) { w[j] = (int)((long long)w[j] * 65536 / t); left -= w[j]; } w[n / 2] += (int)left;
        for (int l = 0; l < lines; l++) { const unsigned char *p = s + (size_t)l * sl + (size_t)a * ss; unsigned r = 32768, g = 32768, u = 32768, al = 32768; for (int j = 0; j < n; j++, p += ss) { unsigned z = (unsigned)w[j]; r += p[0] * z; g += p[1] * z; u += p[2] * z; al += p[3] * z; } unsigned char *o = d + (size_t)l * dl + (size_t)i * ds; o[0] = (unsigned char)(r >> 16); o[1] = (unsigned char)(g >> 16); o[2] = (unsigned char)(u >> 16); o[3] = (unsigned char)(al >> 16); } }
    free(w);
}
static float corner_cov(float x, float y, float w, float h, const float *r) {	/* how much of the pixel at x, y is inside a box with round corners */
    int i = y < h / 2 ? (x < w / 2 ? 0 : 1) : x < w / 2 ? 3 : 2; float q = r[i], ex = x < w - x ? x : w - x, ey = y < h - y ? y : h - y; if (ex >= q || ey >= q) { float e = ex < ey ? ex : ey; e += 0.5f; return e < 0 ? 0 : e > 1 ? 1 : e; } float dx = q - ex, dy = q - ey, d = q - sqrtf(dx * dx + dy * dy) + 0.5f; return d < 0 ? 0 : d > 1 ? 1 : d;
}
static void svg_raster1(NSVGimage *img, float ox, float oy, float sc, unsigned char *d, int w, int h);
/* the page writer (wb_layout.c, svg_cut) puts what is cut out in shapes named wbcN and the cutter after them, wbmN or wblN (a mask: its brightness) */
static void svg_raster(NSVGimage *img, float ox, float oy, float sc, unsigned char *d, int w, int h) {
    int any = 0; for (NSVGshape *s = img->shapes; s; s = s->next) if (!strncmp(s->id, "wbc", 3)) any = 1; if (!any) { svg_raster1(img, ox, oy, sc, d, w, h); return; }
    size_t np = (size_t)w * h; unsigned char *a = calloc(np, 4), *m = calloc(np, 4); NSVGimage part = *img;
    for (NSVGshape *s = img->shapes; a && m && s; ) { int cut = !strncmp(s->id, "wbc", 3), stray = !strncmp(s->id, "wbm", 3) || !strncmp(s->id, "wbl", 3); NSVGshape *e = s; while (e->next && (cut || stray ? !strcmp(e->next->id, s->id) : strncmp(e->next->id, "wbc", 3) != 0)) e = e->next; NSVGshape *n = e->next;
        if (!stray) { e->next = 0; part.shapes = s; memset(a, 0, np * 4); svg_raster1(&part, ox, oy, sc, a, w, h); e->next = n; }
        if (cut) { int lum = n && !strncmp(n->id, "wbl", 3); if (n && (lum || !strncmp(n->id, "wbm", 3)) && !strcmp(n->id + 3, s->id + 3)) { e = n; while (e->next && !strcmp(e->next->id, n->id)) e = e->next; NSVGshape *n2 = e->next; e->next = 0; part.shapes = n; memset(m, 0, np * 4); svg_raster1(&part, ox, oy, sc, m, w, h); e->next = n2; n = n2; for (size_t i = 0; i < np; i++) { unsigned z = m[i * 4 + 3]; if (lum) z = z * (m[i * 4] * 77u + m[i * 4 + 1] * 151u + m[i * 4 + 2] * 28u) / 65280u; a[i * 4 + 3] = (unsigned char)(a[i * 4 + 3] * z / 255); } } }
        if (!stray) for (size_t i = 0; i < np; i++) { unsigned char *q = d + i * 4, *p = a + i * 4; unsigned pa = p[3], qa = q[3] * (255 - pa) / 255, t = pa + qa; if (!pa) continue; for (int c = 0; c < 3; c++) q[c] = (unsigned char)((p[c] * pa + q[c] * qa + t / 2) / t); q[3] = (unsigned char)t; }
        s = n; }
    free(a); free(m);
}
static void svg_raster1(NSVGimage *img, float ox, float oy, float sc, unsigned char *d, int w, int h) {
    int k = (long)w * h <= 40000 ? 4 : (long)w * h <= 250000 ? 2 : 1; NSVGrasterizer *q = nsvgCreateRasterizer(); if (!q) return; if (k == 1) { nsvgRasterize(q, img, ox, oy, sc, d, w, h, w * 4); nsvgDeleteRasterizer(q); return; }
    unsigned char *b = calloc((size_t)w * h * k * k, 4); if (b) { nsvgRasterize(q, img, ox * k, oy * k, sc * k, b, w * k, h * k, w * k * 4); for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { unsigned a[4] = {0}; for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) { const unsigned char *p = b + ((size_t)(y * k + j) * w * k + x * k + i) * 4; unsigned z = p[3]; a[0] += p[0] * z; a[1] += p[1] * z; a[2] += p[2] * z; a[3] += z; } unsigned char *o = d + ((size_t)y * w + x) * 4; if (a[3]) { o[0] = (unsigned char)(a[0] / a[3]); o[1] = (unsigned char)(a[1] / a[3]); o[2] = (unsigned char)(a[2] / a[3]); } o[3] = (unsigned char)(a[3] / (unsigned)(k * k)); } free(b); } nsvgDeleteRasterizer(q);
}
/* a picture exactly as a box shows it: w x h, fit 0 stretched 1 cover 2 contain, corner radius r over the colour under. -1: as it is */
int wb_image_view(const unsigned char *in, size_t n, const char *ct, int w, int h, int fit, int r, unsigned under, long tint, const int *k, unsigned char **out, size_t *outn, const char **outct) {	/* k: only the part x, y, w, h of it */
    int iw = 0, ih = 0, comp = 0; unsigned char *px = 0, *d; if (!k && n > 6 && !memcmp(in, "GIF8", 4)) return -1; int native = in[0] == 0xff || in[0] == 0x89; if (n < 4) return -1; if (w < 1 || h < 1) { if (native) return -1; if (!wb_image_size(in, n, ct, &w, &h)) return -1; fit = 0; } if ((long)w * h > 6000000L) return -1;
    d = calloc((size_t)w * h, 4); if (!d) return -1;
    if (is_svg(in, n, ct)) { char *txt = malloc(n + 1); if (!txt) { free(d); return -1; } memcpy(txt, in, n); txt[n] = 0; NSVGimage *img = svg_parse(txt); free(txt); if (!img) { free(d); return -1; } float sw = img->width > 0 ? img->width : w, sh = img->height > 0 ? img->height : h, a = w / sw, b = h / sh, sc = fit == 1 ? (a > b ? a : b) : a < b ? a : b; svg_raster(img, (w - sw * sc) / 2, (h - sh * sc) / 2, sc, d, w, h); nsvgDelete(img); }
    else {
        int webp = n >= 12 && !memcmp(in, "RIFF", 4) && !memcmp(in + 8, "WEBP", 4); if (webp ? !WebPGetInfo(in, n, &iw, &ih) : !stbi_info_from_memory(in, (int)n, &iw, &ih, &comp)) { free(d); return -1; } if ((long)iw * ih > 24000000L || iw < 1 || ih < 1) { free(d); return -1; }
        int same = !fit || ((long)iw * h - (long)ih * w < (long)iw * h / 40 && (long)ih * w - (long)iw * h < (long)iw * h / 40); if (!k && native && !r && tint < 0 && same && ((iw == w && ih == h) || (iw <= w * 5 / 4 && iw >= w * 9 / 10 && n < 150000))) { free(d); return -1; }
        px = webp ? WebPDecodeRGBA(in, n, &iw, &ih) : stbi_load_from_memory(in, (int)n, &iw, &ih, &comp, 4); if (!px) { free(d); return -1; }
        int sx = 0, sy = 0, sw = iw, sh = ih, dx = 0, dy = 0, dw = w, dh = h; if (fit == 1 && !same) { if ((long)iw * h > (long)ih * w) { sw = (int)((long)ih * w / h); if (sw < 1) sw = 1; sx = (iw - sw) / 2; } else { sh = (int)((long)iw * h / w); if (sh < 1) sh = 1; sy = (ih - sh) / 2; } } else if (fit == 2 && !same) { if ((long)iw * h > (long)ih * w) { dh = (int)((long)ih * w / iw); if (dh < 1) dh = 1; dy = (h - dh) / 2; } else { dw = (int)((long)iw * h / ih); if (dw < 1) dw = 1; dx = (w - dw) / 2; } }
        int al = webp || comp == 4 || comp == 2; if (al) for (long i = 0; i < (long)iw * ih; i++) { unsigned a = px[4 * i + 3]; if (a != 255) { px[4 * i] = (unsigned char)(px[4 * i] * a / 255); px[4 * i + 1] = (unsigned char)(px[4 * i + 1] * a / 255); px[4 * i + 2] = (unsigned char)(px[4 * i + 2] * a / 255); } }
        unsigned char *m = malloc((size_t)dw * sh * 4); if (m) { resample1(px + ((size_t)sy * iw + sx) * 4, sw, 4, m, dw, 4, sh, iw * 4, dw * 4); resample1(m, sh, dw * 4, d + ((size_t)dy * w + dx) * 4, dh, w * 4, dw, 4, 4); free(m); } if (webp) WebPFree(px); else stbi_image_free(px);
        if (al || dw < w || dh < h) for (long i = 0; i < (long)w * h; i++) { unsigned a = d[4 * i + 3]; if (a && a != 255) for (int k = 0; k < 3; k++) { unsigned z = d[4 * i + k] * 255u / a; d[4 * i + k] = (unsigned char)(z > 255 ? 255 : z); } }
    }
    if (tint >= 0) for (long i = 0; i < (long)w * h; i++) { d[4 * i] = (unsigned char)(tint >> 16); d[4 * i + 1] = (unsigned char)(tint >> 8); d[4 * i + 2] = (unsigned char)tint; }
    if (r > 0) { float rr[4] = {(float)r, (float)r, (float)r, (float)r}; int u[3] = {(int)(under >> 16 & 255), (int)(under >> 8 & 255), (int)(under & 255)}; if (r > w / 2 || r > h / 2) rr[0] = rr[1] = rr[2] = rr[3] = (w < h ? w : h) / 2.0f; for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { unsigned char *p = d + ((size_t)y * w + x) * 4; int c = 256; if ((x < r || x >= w - r) && (y < r || y >= h - r)) c = (int)(corner_cov(x + 0.5f, y + 0.5f, (float)w, (float)h, rr) * 256); if (under >> 24) { p[3] = (unsigned char)(p[3] * (c > 256 ? 256 : c) >> 8); continue; } int a = p[3] * c / 255; if (a < 256) { if (a > 256) a = 256; for (int k = 0; k < 3; k++) p[k] = (unsigned char)((p[k] * a + u[k] * (256 - a)) >> 8); p[3] = 255; } } }
    if (k && k[0] >= 0 && k[1] >= 0 && k[0] < w && k[1] < h && k[2] > 0 && k[3] > 0) { int cw = k[2] < w - k[0] ? k[2] : w - k[0], ch = k[3] < h - k[1] ? k[3] : h - k[1]; if (cw < w || ch < h) for (int y = 0; y < ch; y++) memmove(d + (size_t)y * cw * 4, d + ((size_t)(y + k[1]) * w + k[0]) * 4, (size_t)cw * 4); w = cw; h = ch; }
    int e = wb_png_or_jpeg(d, w, h, out, outn, outct); free(d); return e;
}
/* a box drawn from its description in the address: WxH.r0.r1.r2.r3.colour.alpha.border.bordercolour.x.y.w.h[_angle_pos,rrggbbaa...].png */
static unsigned rd_num(const char **p, int base) { unsigned v = 0; for (;; (*p)++) { int c = **p, d = c >= '0' && c <= '9' ? c - '0' : base == 16 && c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) break; v = v * (unsigned)base + (unsigned)d; } return v; }
int wb_box_draw(const char *p, unsigned char **out, size_t *outn) {
    int W = (int)rd_num(&p, 10), H, r[4], fa, bw, cx, cy, cw, ch; unsigned fc, bc; if (*p++ != 'x') return -1; H = (int)rd_num(&p, 10); for (int i = 0; i < 4; i++) { if (*p++ != '.') return -1; r[i] = (int)rd_num(&p, 10); } if (*p++ != '.') return -1; fc = rd_num(&p, 16); if (*p++ != '.') return -1; fa = (int)rd_num(&p, 10); if (*p++ != '.') return -1; bw = (int)rd_num(&p, 10); if (*p++ != '.') return -1; bc = rd_num(&p, 16);
    int *v[4] = {&cx, &cy, &cw, &ch}; for (int i = 0; i < 4; i++) { if (*p++ != '.') return -1; *v[i] = (int)rd_num(&p, 10); } if (W < 1 || H < 1 || cw < 1 || ch < 1 || (long)cw * ch > 2000000L) return -1; int ang = -1, ns = 0; struct { float p, c[4]; } st[12]; if (*p == '_') { p++; ang = (int)rd_num(&p, 10); while (*p == '_' && ns < 12) { p++; st[ns].p = rd_num(&p, 10) / 100.0f; if (*p == ',') p++; unsigned c = rd_num(&p, 16); st[ns].c[3] = (c & 255) / 255.0f; st[ns].c[0] = (c >> 24 & 255) * st[ns].c[3]; st[ns].c[1] = (c >> 16 & 255) * st[ns].c[3]; st[ns].c[2] = (c >> 8 & 255) * st[ns].c[3]; ns++; } if (ns < 2) return -1; }
    unsigned char *d = malloc((size_t)cw * ch * 4); if (!d) return -1; float ro[4], ri[4]; for (int i = 0; i < 4; i++) { ro[i] = (float)r[i]; ri[i] = r[i] > bw ? (float)(r[i] - bw) : 0; } float sa = 0, ca = 0, L = 1; if (ns && ang < 360) { float t = ang * 3.14159265f / 180; sa = sinf(t); ca = cosf(t); L = fabsf(W * sa) + fabsf(H * ca); if (L < 1) L = 1; } float f0[4] = {(fc >> 16 & 255) * (fa / 255.0f), (fc >> 8 & 255) * (fa / 255.0f), (fc & 255) * (fa / 255.0f), fa / 255.0f}, b0[3] = {(float)(bc >> 16 & 255), (float)(bc >> 8 & 255), (float)(bc & 255)};
    for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) { float X = x + cx + 0.5f, Y = y + cy + 0.5f, co = corner_cov(X, Y, (float)W, (float)H, ro), ci = bw ? (X < bw || Y < bw || X > W - bw || Y > H - bw ? 0 : corner_cov(X - bw, Y - bw, (float)(W - 2 * bw), (float)(H - 2 * bw), ri)) : 1, f[4]; for (int k = 0; k < 4; k++) f[k] = f0[k];
        if (ns) { float t; if (ang < 360) t = ((X - W / 2.0f) * sa - (Y - H / 2.0f) * ca) / L + 0.5f; else { float a = (X - W / 2.0f) / (W / 2.0f), b = (Y - H / 2.0f) / (H / 2.0f); t = sqrtf((a * a + b * b) / 2); } int i = 0; while (i < ns - 1 && t > st[i + 1].p) i++; float z = i >= ns - 1 ? 1 : st[i + 1].p > st[i].p ? (t - st[i].p) / (st[i + 1].p - st[i].p) : 1; if (i >= ns - 1) i = ns - 2; if (z < 0) z = 0; if (z > 1) z = 1; for (int k = 0; k < 4; k++) f[k] = st[i].c[k] + (st[i + 1].c[k] - st[i].c[k]) * z; }
        float wb = co * (1 - ci), wf = co * ci, A = wb + wf * f[3]; unsigned char *o = d + ((size_t)y * cw + x) * 4; if (A < 0.003f) { o[0] = o[1] = o[2] = o[3] = 0; continue; } for (int k = 0; k < 3; k++) { float z = (b0[k] * wb + f[k] * wf) / A + 0.5f; o[k] = (unsigned char)(z > 255 ? 255 : z); } o[3] = (unsigned char)(A * 255 + 0.5f > 255 ? 255 : A * 255 + 0.5f); }
    int e = wb_png(d, cw, ch, out, outn); free(d); return e;
}

#ifdef CHEETAH
/* tinylibc's math is minimal: what nanosvg needs, on the x87 */
static double x87_1(double x, int op) {
    double r;
    switch (op) {
    case 0: __asm__("fsin" : "=t"(r) : "0"(x)); break;
    case 1: __asm__("fcos" : "=t"(r) : "0"(x)); break;
    default: __asm__("fptan; fstp %%st(0)" : "=t"(r) : "0"(x)); break;
    }
    return r;
}
double sin(double x) { return x87_1(x, 0); }
double cos(double x) { return x87_1(x, 1); }
double tan(double x) { return x87_1(x, 2); }
double atan2(double y, double x) { double r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
double fabs(double x) { return x < 0 ? -x : x; }
double floor(double x) { double t = trunc(x); return t > x ? t - 1 : t; }
double ceil(double x) { double t = trunc(x); return t < x ? t + 1 : t; }
double fmod(double x, double y) { double r; __asm__("1: fprem; fnstsw %%ax; testb $4, %%ah; jnz 1b; fstp %%st(1)" : "=t"(r) : "0"(x), "u"(y) : "ax", "cc", "st(1)"); return r; }
double acos(double x) { return atan2(sqrt(1 - x * x), x); }
double round(double x) { return x < 0 ? -floor(-x + 0.5) : floor(x + 0.5); }
double pow(double b, double e) {		/* b^e = 2^(e*log2 b), b > 0; integer exponents exactly */
    if (e == (int)e && e >= 0 && e < 64) { double r = 1; for (int i = 0; i < (int)e; i++) r *= b; return r; }
    if (b <= 0) return 0;
    double r;
    __asm__("fyl2x; fld %%st(0); frndint; fsub %%st, %%st(1); fxch; f2xm1; fld1; faddp; fscale; fstp %%st(1)"
            : "=t"(r) : "0"(b), "u"(e) : "st(1)");
    return r;
}
float sinf(float x) { volatile double d = x; d = sin(d); return (float)d; }
float cosf(float x) { volatile double d = x; d = cos(d); return (float)d; }
float tanf(float x) { volatile double d = x; d = tan(d); return (float)d; }
float atan2f(float y, float x) { volatile double d = y; d = atan2(d, x); return (float)d; }
float acosf(float x) { volatile double d = x; d = acos(d); return (float)d; }
float fabsf(float x) { return x < 0 ? -x : x; }
float floorf(float x) { volatile double d = x; d = floor(d); return (float)d; }
float ceilf(float x) { volatile double d = x; d = ceil(d); return (float)d; }
float fmodf(float x, float y) { volatile double d = x; d = fmod(d, y); return (float)d; }
float roundf(float x) { volatile double d = x; d = round(d); return (float)d; }
float sqrtf(float x) { volatile double d = x; d = sqrt(d); return (float)d; }
float powf(float b, float e) { volatile double d = b; d = pow(d, e); return (float)d; }
#endif

#ifdef CHEETAH
#include <stdarg.h>
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
long long strtoll(const char *s, char **end, int base) {
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    int neg = 0; if (*s == '-' || *s == '+') neg = *s++ == '-';
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 32) == 'x') { s += 2; base = 16; }
    if (!base) base = 10;
    long long v = 0; int d;
    while ((d = hexv((unsigned char)*s)) >= 0 && d < base) { v = v * base + d; s++; }
    if (end) *end = (char *)s;
    return neg ? -v : v;
}
long strtol(const char *s, char **end, int base) { return (long)strtoll(s, end, base); }
int fseek(FILE *f, long o, int w) { return -1; }
long ftell(FILE *f) { return -1; }
unsigned long fread(void *p, unsigned long s, unsigned long n, FILE *f) { return 0; }
/* %d %u %x with an optional width, spaces match any run of white space, other characters literally */
int sscanf(const char *s, const char *f, ...) {
    va_list ap; va_start(ap, f); int got = 0;
    while (*f) {
        if (*f == ' ') { while (*s == ' ' || *s == '\t') s++; f++; continue; }
        if (*f != '%') { if (*s != *f) break; s++; f++; continue; }
        f++; int width = 0; while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
        char conv = *f++; int base = conv == 'x' ? 16 : 10;
        if (conv != 'd' && conv != 'u' && conv != 'x') break;
        while (*s == ' ') s++;
        int neg = 0; if (conv == 'd' && (*s == '-' || *s == '+')) neg = *s++ == '-';
        long v = 0; int n = 0, d;
        while ((!width || n < width) && (d = hexv((unsigned char)*s)) >= 0 && d < base) { v = v * base + d; s++; n++; }
        if (!n) break;
        if (conv == 'd') *va_arg(ap, int *) = neg ? -(int)v : (int)v; else *va_arg(ap, unsigned *) = (unsigned)v;
        got++;
    }
    va_end(ap);
    return got;
}
#endif
