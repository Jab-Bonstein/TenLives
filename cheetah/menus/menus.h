/* TenLives menus helper: shared declarations (menus.c, ttf.c). Builds natively for Cheetah x86 (tinylibc) and for
 * this Mac (HOST_TEST: renders the menus to PNG files instead of talking to the kernel). */
#ifndef MENUS_H
#define MENUS_H
#ifdef HOST_TEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/time.h>
#include <math.h>
#include <signal.h>
#else
#include "wb_sys.h"
void *malloc(size_t); void *calloc(size_t, size_t); void *realloc(void *, size_t); void free(void *);
static inline char *tl_strcat(char *d, const char *s) { char *r = d; while (*d) d++; while ((*d++ = *s++)) {} return r; }
#define strcat tl_strcat
#endif

struct canvas { int w, h; uint32_t *px; };	/* premultiplied ARGB, alpha in the top byte */

static inline void blend(struct canvas *c, int x, int y, uint32_t rgb, int a)
{
	if (x < 0 || y < 0 || x >= c->w || y >= c->h || a <= 0) return;
	if (a > 255) a = 255;
	uint32_t d = c->px[y * c->w + x], k = 255 - a;
	uint32_t r = ((rgb >> 16) & 255) * a / 255 + ((d >> 16) & 255) * k / 255;
	uint32_t g = ((rgb >> 8) & 255) * a / 255 + ((d >> 8) & 255) * k / 255;
	uint32_t b = (rgb & 255) * a / 255 + (d & 255) * k / 255;
	uint32_t al = a + (d >> 24) * k / 255;
	c->px[y * c->w + x] = al << 24 | r << 16 | g << 8 | b;
}

/* sin / cos for drawing arcs (tinylibc has none): range-reduced polynomial, plenty for pixels */
static inline float tsin(float x)
{
	const float PI = 3.14159265f;
	while (x > PI) x -= 2 * PI;
	while (x < -PI) x += 2 * PI;
	if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
	float x2 = x * x;
	return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
}
static inline float tcos(float x) { return tsin(x + 1.57079633f); }

int ttf_load(const char *path);
int ttf_ok(void);
float text_width(const char *s, int size);
void draw_text(struct canvas *cv, float x, int base, const char *s, int size, uint32_t rgb, int alpha);
void fill_poly(struct canvas *cv, const float *pts, int n, uint32_t rgb, int alpha);
#endif
