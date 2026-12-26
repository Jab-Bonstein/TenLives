#ifndef WB_FONTS_H
#define WB_FONTS_H
#include <stddef.h>
#include <stdint.h>
typedef struct wfile { uint32_t id; int state; uint8_t *d; size_t n; char *url, *ref; long used; int map; struct wfile *next; } wfile;	/* state 0 on its way, 1 here, 2 no use, 3 only on disk */
wfile *wbf_open(const char *url, const char *ref); int wbf_wait(int ms); void wbf_tidy(void); wfile *wbf_find(uint32_t id);
int wt_can(void); extern int late_fonts;	/* wb_text.c: is there anything to draw them with; how many were not here when the page was laid out */
/* a site's own font, from an @font-face rule */
typedef struct ffdef { const char *fam, *src; int wlo, whi, ital, nr; uint32_t *r; struct ffdef *next; } ffdef;	/* r: nr pairs of first, last letter; 0: all */
#endif
