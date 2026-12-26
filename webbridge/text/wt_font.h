/* wt_font: reads a font file (TrueType or CFF outlines, variable ones too), gives letter widths, kerning and smooth pictures of letters.
 * One source for both sides: WebBridge lays pages out with it, the add-on inside Internet Explorer measures and draws with it. */
#ifndef WT_FONT_H
#define WT_FONT_H
#include <stddef.h>
#include <stdint.h>
typedef struct wt_face wt_face;
typedef struct { int w, h, l, t; uint8_t *a; } wt_bm;	/* w x h coverage; its left edge is l pixels right of the pen, its top t pixels above the baseline */
/* d stays the caller's; wght (100..900) and opsz (px) only matter for variable fonts; fake: 1 = thicken, 2 = slant */
wt_face *wt_open(const uint8_t *d, size_t n, int wght, double opsz, int fake);
void wt_close(wt_face *f);
int wt_gid(const wt_face *f, unsigned cp);			/* 0: the font has no such letter */
double wt_adv(wt_face *f, int gid);				/* in em */
double wt_kern(wt_face *f, int g1, int g2);			/* in em */
int wt_liga(wt_face *f, const int *g, int n, int *used);	/* the glyph a run of letters turns into (icon fonts); 0: none */
void wt_vmetrics(const wt_face *f, double *asc, double *desc, double *gap);	/* in em, all positive */
int wt_draw(wt_face *f, int gid, double px, double subx, double suby, wt_bm *o);	/* o->a is malloc'ed (0 for a blank letter); 0: fine */
int wt_weight(const uint8_t *d, size_t n, int *ital);		/* 100..900 from OS/2, 0 if unknown */
int wt_axis(const uint8_t *d, size_t n, const char *tag, double *lo, double *hi);
#endif
