/* wb_webp.c -- the encoding half of image transcoding for IE 5 (decoders: wb_image.c): stb_image_write's JPEG / PNG
 * writers (public domain), plus a qsort for tinylibc. */
#include "wb_sys.h"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

struct jbuf { unsigned char *p; size_t n, cap; int err; };
static void jput(void *ctx, void *data, int size) {
    struct jbuf *b = ctx;
    if (b->err || size <= 0) return;
    if (b->n + (size_t)size > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 65536;
        while (c < b->n + (size_t)size) c *= 2;
        unsigned char *q = realloc(b->p, c);
        if (!q) { b->err = 1; return; }
        b->p = q; b->cap = c;
    }
    memcpy(b->p + b->n, data, (size_t)size); b->n += (size_t)size;
}

/* RGBA -> PNG when any pixel is transparent (IE 5 Mac draws PNG alpha), else JPEG (smaller). 0 ok, -1 failed */
int wb_png_or_jpeg(const unsigned char *rgba, int w, int h, unsigned char **out, size_t *outn, const char **ct) {
    int alpha = 0;
    for (long i = 0; i < (long)w * h && !alpha; i++) if (rgba[4 * i + 3] != 255) alpha = 1;
    struct jbuf b = {0};
    int ok;
    if (alpha) { ok = stbi_write_png_to_func(jput, &b, w, h, 4, rgba, w * 4); *ct = "image/png"; }
    else {
        unsigned char *rgb = malloc((size_t)w * h * 3);
        if (!rgb) return -1;
        for (long i = 0; i < (long)w * h; i++) { rgb[3 * i] = rgba[4 * i]; rgb[3 * i + 1] = rgba[4 * i + 1]; rgb[3 * i + 2] = rgba[4 * i + 2]; }
        ok = stbi_write_jpg_to_func(jput, &b, w, h, 3, rgb, 85);
        free(rgb);
        *ct = "image/jpeg";
    }
    if (!ok || b.err || !b.n) { free(b.p); return -1; }
    *out = b.p; *outn = b.n;
    return 0;
}

/* always PNG: flat colours must match the page's exactly */
int wb_png(const unsigned char *rgba, int w, int h, unsigned char **out, size_t *outn) {
    int alpha = 0; for (long i = 0; i < (long)w * h && !alpha; i++) if (rgba[4 * i + 3] != 255) alpha = 1; struct jbuf b = {0}; int ok; stbi_write_png_compression_level = 5;
    if (alpha) ok = stbi_write_png_to_func(jput, &b, w, h, 4, rgba, w * 4);
    else { unsigned char *rgb = malloc((size_t)w * h * 3); if (!rgb) return -1; for (long i = 0; i < (long)w * h; i++) { rgb[3 * i] = rgba[4 * i]; rgb[3 * i + 1] = rgba[4 * i + 1]; rgb[3 * i + 2] = rgba[4 * i + 2]; } ok = stbi_write_png_to_func(jput, &b, w, h, 3, rgb, w * 3); free(rgb); }
    if (!ok || b.err || !b.n) { free(b.p); return -1; } *out = b.p; *outn = b.n; return 0;
}

#ifdef CHEETAH
/* tinylibc has no qsort (libwebp's palette sorting): a shell sort over byte-swapped elements */
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    unsigned char *a = base, tmp[64];
    if (sz > sizeof tmp) return;
    for (size_t gap = n / 2; gap > 0; gap /= 2)
        for (size_t i = gap; i < n; i++) {
            memcpy(tmp, a + i * sz, sz);
            size_t j = i;
            while (j >= gap && cmp(a + (j - gap) * sz, tmp) > 0) { memcpy(a + j * sz, a + (j - gap) * sz, sz); j -= gap; }
            memcpy(a + j * sz, tmp, sz);
        }
}
#endif
