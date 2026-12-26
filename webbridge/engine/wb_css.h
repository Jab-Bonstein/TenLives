/* Selectors (also querySelector) and the cascade: the final style of each element, worked out here instead of in IE 5. */
#ifndef WB_CSS_H
#define WB_CSS_H
#include "wb_dom.h"
typedef struct sel sel;				/* a parsed selector list */
sel *sel_parse(const char *s, size_t n);	/* 0: nothing usable */
void sel_free(sel *s);
int sel_match(const sel *s, const node *n, const node *scope, uint32_t *spec);	/* spec: highest specificity that matched */

enum { P_DISPLAY, P_COLOR, P_BGCOLOR, P_FONTSIZE, P_FONTWEIGHT, P_FONTSTYLE, P_FONTFAMILY, P_TEXTALIGN, P_TEXTDECO, P_TEXTTRANSFORM, P_WHITESPACE,
       P_VALIGN, P_WIDTH, P_MAXWIDTH, P_HEIGHT, P_MT, P_MR, P_MB, P_ML, P_PT, P_PR, P_PB, P_PL, P_BT, P_BR, P_BB, P_BL, P_FLOAT, P_CLEAR, P_POSITION, P_LEFT, P_TOP,
       P_VISIBILITY, P_OPACITY, P_OVERFLOW, P_CLIP, P_LISTSTYLE, P_FLEXDIR, P_FLEXWRAP, P_GRIDCOLS, P_FLEX, P_GRIDCOL, P_ORDER, P_CONTENTVIS, P_BGIMAGE, P_TRANSFORM, P_RIGHT, P_MAXHEIGHT, P_GRIDAREA, P_AREAS,
       /* the ones the real layout (wb_layout.c) needs on top. Border longhands: 4 sides each, in the order top right bottom left */
       P_BTW, P_BRW, P_BBW, P_BLW, P_BTS, P_BRS, P_BBS, P_BLS, P_BTC, P_BRC, P_BBC, P_BLC, P_RTL, P_RTR, P_RBR, P_RBL,
       P_MINW, P_MINH, P_LH, P_JC, P_AI, P_AS, P_JI, P_JS, P_AC, P_ROWGAP, P_COLGAP, P_GROW, P_SHRINK, P_BASIS, P_BOXSIZING, P_BOTTOM, P_ZINDEX, P_OBJFIT,
       P_BG, P_BGSIZE, P_BGPOS, P_BGREPEAT, P_GRIDROWS, P_GRIDROW, P_AUTOFLOW, P_AUTOROWS, P_ASPECT, P_LETTERSP, P_CLAMP, P_TEXTOVER, P_WORDBREAK, P_OVERFLOWY, P_BORDERCOLLAPSE, P_BORDERSPACING, P_FILL, P_STROKE, P_STROKEW, P_CONTENT, P_FONT, P_MASK, P_MASKSIZE,
       P_ALLP, P_CTYPE, P_CNAME, P_TINDENT, P_BGCLIP, P_TFILL, P_TLAYOUT, P_AUTOCOLS, P_BGPX, P_BGPY, P_SHADOW, P_GCS, P_GCE, P_GRS, P_GRE, P_OWRAP, P_COLCOUNT, P_COLWIDTH, P_SCALE, P_TORIGIN, P_N };
typedef struct { const char *v[P_N]; } style;	/* specified values (var() resolved); 0 = not set on this element */

typedef struct css css;
css *css_new(void);
void css_sheet(css *c, const char *text, size_t n, const node *scope);	/* scope: a shadow root, or 0 for the document */
void css_style(css *c, const node *n, const node *scope, style *out);	/* cascade for n; pushes its custom properties */
int css_pseudo(css *c, const node *n, const node *scope, int which, style *out);	/* ::before 0 / ::after 1, right after css_style(n): 1 if there is one */
const char *css_name(int prop);	/* for listings */
void css_defined(const char *tag);	/* a custom element has got its script; 0: a new page */
int css_media(const char *query);
void css_cw_reset(void); void css_cw_set(const node *n, double w); int css_cq_changed(void);	/* @container: how wide the containers came out, and whether that changes what applied */
/* does this media query match? */
extern int css_strict; extern double css_rem;	/* the letter size of <html> */		/* for the real layout: a gradient is not a background colour */
void css_leave(css *c);						/* after n's subtree: pops them */
void css_free(css *c);
extern double css_alpha; extern uint32_t css_raw;	/* after css_color returned 1: the colour before it was blended onto white, and how solid it is */
int css_color(const char *v, uint32_t *rgb);	/* 1 ok, 2 transparent, 0 not a color; alpha blended onto white */
double css_px(const char *v, double em, double pct, int *ok);	/* a length in px; pct: what 100% means */
extern int css_vw, css_mw;					/* the window width media queries and vw units see */
#endif
