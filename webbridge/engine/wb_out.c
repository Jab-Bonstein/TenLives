/* The page tree written for Internet Explorer 5: HTML 4 with finished styles (wb_css.c works out the look of every element),
 * hidden parts left out, flex / grid rows as tables or inline runs, wrappers without effect dropped, text in Windows
 * Latin 1 (what IE 5 takes "iso-8859-1" to mean, so typographic quotes and dashes survive). */
#include <stdarg.h>
#include "wb_css.h"
#define T(x) ({ static const char *t_; t_ ? t_ : (t_ = intern(x, sizeof x - 1)); })
#define SP(c) wb_isspace((unsigned char)(c))
#define V(l, p) ((l)->s.v[p])

enum { D_INLINE, D_BLOCK, D_NONE, D_FLEX, D_GRID, D_TABLE, D_LISTITEM };
typedef struct lay { style s; int disp, inl, text, imgs, blocks, links; double px; struct lay *pe[2];	/* ::before, ::after */ } lay;	/* inl: inline-level box; text: visible characters below */
typedef struct { const node *n; int pre; double px; uint32_t fg, bg, pfg;	/* pfg: the text colour around a link */ int bold, ital, center; int avail; const char *link; int inl; int intable; int deco_none, nowrap; } ctx;

static int lay_on;	/* wb_layout.c draws the page: boxes keep their real places, so fewer guesses about what is hidden */
static css *C; static sbuf *O; static const outopt *G; static sbuf classes; static struct cls { char *s; int id; } *ctab; static int nctab, cctab, cls0; int wb_page_id, wb_part;	/* the page being laid out (keep_new, wb_page.c); 1: only its insides, for the page that is there (put_part, wb_layout.c) */
static const char **refs; static int nrefs; static int pend_space, at_start;

static int in_set(const char *t, const char *set) { size_t l = strlen(t); for (const char *p = set; (p = strstr(p, t)); p++) if (p[-1] == ' ' && p[l] == ' ') return 1; return 0; }
static int ua_block(const char *t) { return in_set(t, " address article aside blockquote body center dd details dialog dir div dl dt fieldset figcaption figure footer form frameset h1 h2 h3 h4 h5 h6 header hgroup hr html legend main menu nav ol optgroup option p pre search section summary ul "); }
static int ua_none(const char *t) { return in_set(t, " head script style template meta link title base noembed param source track datalist area noframes canvas object embed iframe audio math map portal "); }
static int bold_tag(const char *t) { return in_set(t, " b strong h1 h2 h3 h4 h5 h6 th summary "); }

/* ------------------------------------------------------------------ URLs */
void url_resolve(const char *base, const char *ref, sbuf *o) {
    while (SP(*ref)) ref++; size_t rl = strlen(ref); while (rl && SP(ref[rl - 1])) rl--;
    const char *c = ref; while ((*c | 32) >= 'a' && (*c | 32) <= 'z') c++;
    if (*c == ':' && c > ref) { sb_add(o, ref, rl); return; }
    const char *bs = strstr(base, "://"); const char *host = bs ? bs + 3 : base; const char *path = host; while (*path && *path != '/' && *path != '?' && *path != '#') path++;
    if (rl > 1 && ref[0] == '/' && ref[1] == '/') { sb_add(o, base, (size_t)(host - 2 - base)); sb_add(o, ref, rl); return; }
    const char *pe = path; while (*pe && *pe != '?' && *pe != '#') pe++;
    if (ref[0] == '/') { sb_add(o, base, (size_t)(path - base)); }
    else if (ref[0] == '#') { const char *h = path; while (*h && *h != '#') h++; sb_add(o, base, (size_t)(h - base)); sb_add(o, ref, rl); return; }
    else if (ref[0] == '?') { sb_add(o, base, (size_t)(pe - base)); sb_add(o, ref, rl); return; }
    else if (!rl) { const char *h = path; while (*h && *h != '#') h++; sb_add(o, base, (size_t)(h - base)); return; }
    char *tmp = malloc((size_t)(pe - path) + rl + 3); size_t n = 0;
    if (ref[0] != '/') { const char *d = pe; while (d > path && d[-1] != '/') d--; memcpy(tmp, path, (size_t)(d - path)); n = (size_t)(d - path); if (!n) tmp[n++] = '/'; sb_add(o, base, (size_t)(path - base)); }
    memcpy(tmp + n, ref, rl); n += rl; tmp[n] = 0;
    char *q = tmp; while (*q && *q != '?' && *q != '#') q++; size_t pl = (size_t)(q - tmp), w = 0;		/* dot segments, path part only */
    for (size_t i = 0; i < pl; ) {
        if (tmp[i] == '/' && i + 1 < pl && tmp[i + 1] == '.' && (i + 2 == pl || tmp[i + 2] == '/')) { i += 2; if (i == pl) tmp[w++] = '/'; continue; }
        if (tmp[i] == '/' && i + 2 < pl && tmp[i + 1] == '.' && tmp[i + 2] == '.' && (i + 3 == pl || tmp[i + 3] == '/')) { while (w && tmp[--w] != '/') {} i += 3; if (i == pl) tmp[w++] = '/'; continue; }
        tmp[w++] = tmp[i++];
    }
    sb_add(o, tmp, w); sb_add(o, tmp + pl, n - pl); free(tmp);
}
static void esc_attr(const char *s) { for (; *s; s++) { unsigned char c = (unsigned char)*s; if (c == '"') sb_str(O, "%22"); else if (c == '&') sb_str(O, "&amp;"); else if (c == '<') sb_str(O, "%3C"); else if (c == '>') sb_str(O, "%3E"); else if (c == ' ') sb_str(O, "%20"); else if (c < 32) {} else if (c >= 0x80) { char h[8]; snprintf(h, sizeof h, "%%%02X", c); sb_str(O, h); } else sb_ch(O, c); } }
static void put_url(const char *u) {	/* absolute, https -> http (every request comes back through WebBridge) */
    sbuf a = {0}; url_resolve(G->base, u, &a); const char *p = a.p ? a.p : ""; if (!strncmp(p, "https://", 8)) { sb_str(O, "http://"); p += 8; } esc_attr(p); free(a.p);
}

/* ------------------------------------------------------------------ text: UTF-8 -> Windows Latin 1 + HTML escapes */
static void put_cp(unsigned c, int attr) {
    static const unsigned short hi[32] = {0x20ac,0,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,0x2c6,0x2030,0x160,0x2039,0x152,0,0x17d,0,0,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0,0x17e,0x178};
    if (c == '<') { sb_str(O, "&lt;"); return; } if (c == '>') { sb_str(O, "&gt;"); return; } if (c == '&') { sb_str(O, "&amp;"); return; } if (c == '"' && attr) { sb_str(O, "&quot;"); return; }
    if (c == 0xa0) { sb_str(O, "&nbsp;"); return; } if (c == 0xad) return; if (c < 0x80 || (c > 0xa0 && c < 0x100)) { sb_ch(O, (int)c); return; }
    for (int i = 0; i < 32; i++) if (hi[i] == c) { sb_ch(O, 0x80 + i); return; }
    const char *r = "";
    if (c == 0x2010 || c == 0x2011 || c == 0x2212 || c == 0x2015) r = "-"; else if (c >= 0x2000 && c <= 0x200a || c == 0x202f || c == 0x205f || c == 0x3000) r = " "; else if (c == 0x2032 || c == 0x2bc) r = "'"; else if (c == 0x2033) r = "\"";
    else if (c == 0x2190) r = "&lt;-"; else if (c == 0x2192 || c == 0x279c || c == 0x2794) r = "-&gt;"; else if (c == 0x2191) r = "^"; else if (c == 0x2193) r = "v"; else if (c == 0x25cf || c == 0x25cb || c == 0x25aa || c == 0x2219 || c == 0x22c5 || c == 0x2027) { sb_ch(O, 0xb7); return; }
    else if (c == 0x203a || c == 0x276f || c == 0x232a) { sb_ch(O, 0xbb); return; } else if (c == 0x2605 || c == 0x2606 || c == 0x2b50) r = "*"; else if (c == 0x2713 || c == 0x2714 || c == 0x2705) r = "+"; else if (c == 0x2715 || c == 0x2716 || c == 0x274c || c == 0x2717) r = "x";
    else if (c == 0x2264) r = "&lt;="; else if (c == 0x2265) r = "&gt;="; else if (c == 0x2260) r = "!="; else if (c == 0x2261) r = "="; else if (c == 0x2248) r = "~"; else if (c == 0x2153) r = "1/3"; else if (c == 0xfb01) r = "fi"; else if (c == 0xfb02) r = "fl";
    else if (c >= 0x100 && c < 0x180) { static const char fold[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs"; sb_ch(O, fold[c - 0x100]); return; }
    else if (c == 0x219 || c == 0x21b) r = c == 0x219 ? "s" : "t"; else if (c >= 0x1ea0 && c <= 0x1ef9) { static const char *v = "AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEeEeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy"; sb_ch(O, v[c - 0x1ea0]); return; }
    else if (c < 0x2000 || (c >= 0x3040 && c < 0xe000) || (c >= 0xf900 && c < 0xfe00)) r = "?";	/* another script; symbols and emoji vanish */
    sb_str(O, r);
}
static unsigned get_cp(const char **pp) { const unsigned char *p = (const unsigned char *)*pp; unsigned c = *p++; int k = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (c >= 0x80 && !k) c = '?'; else if (k) { c &= 0x3f >> k; while (k-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f); } *pp = (const char *)p; return c; }
static void put_attr_text(const char *s) { while (*s) put_cp(get_cp(&s), 1); }
static int vis_len(const char *s) { int n = 0, sp = 1; for (; *s; s++) { if (((unsigned char)*s & 0xc0) == 0x80) continue; if (SP(*s)) { if (!sp) n++; sp = 1; } else { n++; sp = 0; } } return n; }

/* ------------------------------------------------------------------ pass 1: styles */
static double font_px(const char *v, double par) {
    static const struct { const char *n; double p; } k[] = {{"medium",16},{"small",13},{"x-small",10},{"xx-small",9},{"large",18},{"x-large",24},{"xx-large",32}};
    if (!strcmp(v, "smaller")) return par * 0.83; if (!strcmp(v, "larger")) return par * 1.2; for (int i = 0; i < 7; i++) if (!strcmp(k[i].n, v)) return k[i].p;
    int ok; double x = css_px(v, par, par, &ok); return ok && (x > 0 || (lay_on && x == 0)) ? x : par;
}
static int is_zero(const char *v) { int ok; double x = v ? css_px(v, 16, 100, &ok) : 1; return v && ok && x <= 1 && x >= -1; }
static node *slot_fill(const node *slot, const node *host) {	/* first child of host assigned to this slot */
    const char *nm = attr_get(slot, T("name")); if (!nm) nm = "";
    for (node *k = host->first; k; k = k->next) { if (k->type == N_TEXT) { if (!nm[0] && k->text && vis_len(k->text)) return k; continue; } if (k->type != N_ELEMENT) continue; const char *s = attr_get(k, T("slot")); if (!strcmp(s ? s : "", nm)) return k; }
    return 0;
}
static int slot_takes(const node *slot, const node *k) { const char *nm = attr_get(slot, T("name")); if (!nm) nm = ""; if (k->type == N_TEXT) return !nm[0]; const char *s = k->type == N_ELEMENT ? attr_get(k, T("slot")) : 0; return k->type == N_ELEMENT && !strcmp(s ? s : "", nm); }
static const node *host_of(const node *n) { while (n && !(n->type == N_FRAGMENT && n->is_shadow)) n = n->parent; return n ? n->js : 0; }
/* children as rendered: a shadow root's instead of the element's own, a slot's assigned nodes */
static const node *kid_first(const node *n, const node **slot) { *slot = 0; if (n->content && n->content->is_shadow) return n->content->first; if (n->tag == T("slot")) { const node *h = host_of(n); node *f = h ? slot_fill(n, h) : 0; if (f) { *slot = n; return f; } } return n->first; }
static const node *kid_next(const node *k, const node *slot) { k = k->next; if (slot) while (k && !slot_takes(slot, k)) k = k->next; return k; }
#define EACH_KID(k, n) for (const node *sl_, *k = kid_first(n, &sl_); k; k = kid_next(k, sl_))

/* an inline <svg> worth showing (a logo or a picture, not an icon): its size on the page */
static int svg_size(const node *n, const lay *l, int *w, int *h) {
    const char *v; int ok; double a = 0, b = 0, z, vw = 0, vh = 0; if ((v = attr_get(n, T("viewbox")))) { int k = 0; const char *p = v; char t[24]; while (*p && k < 4) { while (SP(*p) || *p == ',') p++; int j = 0; while (*p && !SP(*p) && *p != ',' && j < 23) t[j++] = *p++; t[j] = 0; z = css_px(t, 1, 1, &ok); if (k == 2) vw = z; if (k == 3) vh = z; k++; } }
    if ((v = V(l, P_WIDTH)) || (v = attr_get(n, T("width")))) { z = css_px(v, l->px, 0, &ok); if (ok) a = z; } if ((v = V(l, P_HEIGHT)) || (v = attr_get(n, T("height")))) { z = css_px(v, l->px, 0, &ok); if (ok) b = z; }
    if (a < 1 && b < 1) {	/* only its drawing size (Google's icons are drawn 960 x 960): it fills the box around it, whose size counts */
        const node *q = n; for (int up = 0; up < 6 && a < 1 && b < 1; up++) { q = q->parent; if (q && q->type == N_FRAGMENT) q = q->is_shadow ? q->js : 0; if (!q || !q->aux) break; const lay *m = q->aux; if ((v = V(m, P_WIDTH))) { z = css_px(v, m->px, 0, &ok); if (ok) a = z; } if ((v = V(m, P_HEIGHT))) { z = css_px(v, m->px, 0, &ok); if (ok) b = z; } }
        if (a >= 1 && b >= 1 && vw > 0 && vh > 0) { if (a * vh > b * vw) a = b * vw / vh; else b = a * vh / vw; }
        if (a < 1 && b < 1) { if (vw <= vh * 1.3 && vh <= vw * 1.3) return 0; a = vw; b = vh; }	/* square and no size anywhere: an icon */
    }
    if (a < 1 && b < 1) { a = vw; b = vh; } else if (a < 1 && vh > 0) a = b * vw / vh; else if (b < 1 && vw > 0) b = a * vh / vw;
    if (a > 400) { b = b * 400 / a; a = 400; } *w = (int)(a + 0.5); *h = (int)(b + 0.5); if (*w < 44 || *h < 10 || *h > 400) return 0;
    for (const node *k = n->first; k; k = node_next(k, n)) if (k->tag == T("path") || k->tag == T("g") || k->tag == T("polygon")) return 1; return 0;
}
static void lay_free(const node *n) { if (n->aux) { free(((lay *)n->aux)->pe[0]); free(((lay *)n->aux)->pe[1]); free(n->aux); ((node *)n)->aux = 0; } EACH_KID(k, n) if (k->type == N_ELEMENT && k->aux) lay_free(k); }
/* "inert": a closed menu, or everything behind a pop-up (TikTok's whole page); the second is still what the page shows */
static int page_len; static int seen_len(const node *n) { int c = 0; if (ua_none(n->tag ? n->tag : "")) return 0; for (const node *k = n->first; k; k = k->next) c += k->type == N_TEXT ? (k->text ? vis_len(k->text) : 0) : k->type == N_ELEMENT ? seen_len(k) : 0; return c; }
static int most_of_page(const node *n) { return seen_len(n) > page_len / 3; }
/* a <noscript> that repeats the picture right before it, for browsers without scripts (Apple's front page: every logo twice) */
static const node *first_img(const node *n) { if (n->tag == T("img")) return n; for (const node *k = n->first; k; k = node_next(k, n)) if (k->type == N_ELEMENT && k->tag == T("img")) return k; return 0; }
static const char *any_src(const node *i) { static const char *an[] = {"src", "data-src", "data-lazy-src", "data-original", 0}; for (int k = 0; an[k]; k++) { const char *v = attr_gets(i, an[k]); if (v && *v && strncmp(v, "data:", 5)) return v; } return 0; }
static int same_picture(const node *n) {
    const node *p = n->prev; while (p && (p->type != N_ELEMENT || p->tag == T("script") || p->tag == T("style"))) p = p->prev; if (!p) return 0;
    const node *a = first_img(p), *b = first_img(n); if (!a || !b) return 0; const char *x = any_src(a), *y = any_src(b); return x && y && !strcmp(x, y);
}
/* a clip shape that leaves nothing to see (text for screen readers): rect() without an area, inset(50%) and more, a polygon
 * whose corners are all one point. Flat polygons and inset(0 100% 0 0) are left alone: pages animate those open */
static int clip_empty(const char *v) {
    double n[32]; int k = 0; const char *p = strstr(v, "rect("), *q = strstr(v, "polygon("), *i = strstr(v, "inset("); if (i) p = 0; if (!p && !q && !i) return 0; if (strstr(v, "calc") || strstr(v, "auto") || strstr(v, "xywh")) return 0;
    for (const char *s = p ? p + 5 : q ? q + 8 : i + 6; *s && *s != ')' && *s != 'r' && k < 32;) {
        int neg = *s == '-'; if ((*s < '0' || *s > '9') && *s != '.' && !neg) { s++; continue; } if (neg) s++; double z = 0, f = 1; while (*s >= '0' && *s <= '9') z = z * 10 + (*s++ - '0'); if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) z += (*s - '0') * (f /= 10);
        n[k++] = neg ? -z : z; if (i && *s != '%' && z) return 0; while ((*s >= 'a' && *s <= 'z') || *s == '%') s++;
    }
    if (i) return k && n[0] >= 50 && (k < 3 || n[2] >= 50); if (p) return k == 4 && (n[2] <= n[0] || n[1] <= n[3]);
    for (int j = 2; j < k; j++) if (n[j] != n[j & 1]) return 0; return k >= 2;
}
static void compute(const node *n, double ppx, const node *scope, int depth) {
    lay *l = calloc(1, sizeof *l); ((node *)n)->aux = l; css_style(C, n, scope, &l->s); if (lay_on) { const node *pa = n->parent; if (pa && pa->type == N_FRAGMENT && pa->is_shadow) pa = pa->js; const lay *pl = pa && pa->type == N_ELEMENT ? pa->aux : 0; for (int i = 0; i < P_N; i++) if (l->s.v[i] && !strcmp(l->s.v[i], "inherit") && i != P_COLOR && i != P_FONTSIZE && i != P_FONTWEIGHT && i != P_FONTSTYLE && i != P_FONTFAMILY && i != P_LH && i != P_TEXTALIGN && i != P_TEXTTRANSFORM && i != P_LETTERSP && i != P_WHITESPACE && i != P_LISTSTYLE && i != P_VISIBILITY && i != P_OWRAP && i != P_WORDBREAK && i != P_TINDENT && i != P_TFILL) { l->s.v[i] = pl ? pl->s.v[i] : 0; if (!l->s.v[i]) l->s.v[i] = i == P_TEXTDECO ? "none" : i >= P_MT && i <= P_PL ? "0" : i == P_BGCOLOR ? "transparent" : i == P_WIDTH || i == P_HEIGHT ? "auto" : 0; } }
    if (lay_on && !ua_none(n->tag)) for (int i = 0; i < 2; i++) { style ps; if (css_pseudo(C, n, scope, i, &ps)) { l->pe[i] = calloc(1, sizeof(lay)); l->pe[i]->s = ps; } } const char *t = n->tag, *d = V(l, P_DISPLAY);
    l->px = V(l, P_FONTSIZE) ? font_px(V(l, P_FONTSIZE), ppx) : t == T("h1") ? ppx * 2 : t == T("h2") ? ppx * 1.5 : t == T("h3") ? ppx * 1.17 : t == T("h5") ? ppx * 0.83 : t == T("h6") ? ppx * 0.67 : t == T("small") || t == T("sub") || t == T("sup") ? ppx * 0.83 : t == T("html") ? 16 : lay_on && (t == T("button") || t == T("input") || t == T("select") || t == T("textarea")) ? 13.333 : ppx; if (t == T("html") && lay_on) css_rem = l->px;
    l->disp = ua_none(t) ? D_NONE : t == T("table") ? D_TABLE : t == T("li") ? D_LISTITEM : ua_block(t) ? D_BLOCK : D_INLINE; l->inl = l->disp == D_INLINE;
    if (d && l->disp != D_NONE) {
        if (strstr(d, "none")) l->disp = D_NONE; else if (strstr(d, "flex")) { l->disp = D_FLEX; l->inl = !strncmp(d, "inline", 6); } else if (strstr(d, "grid")) { l->disp = D_GRID; l->inl = !strncmp(d, "inline", 6); }
        else if (!strncmp(d, "inline", 6)) { l->disp = D_INLINE; l->inl = 1; } else if (strstr(d, "contents")) { l->disp = D_INLINE; l->inl = 1; } else if (!strcmp(d, "block") || strstr(d, "flow-root")) { l->disp = t == T("table") ? D_TABLE : D_BLOCK; l->inl = 0; } else if (strstr(d, "list-item")) { l->disp = D_LISTITEM; l->inl = 0; }
    }
    const char *v;
    if (l->disp != D_NONE) {
        int abs = (v = V(l, P_POSITION)) && (strstr(v, "absolute") || strstr(v, "fixed")); const char *id = attr_get(n, T("id")), *cl = attr_get(n, T("class"));
        if (attr_get(n, T("hidden")) && !(d && strcmp(d, "none"))) l->disp = D_NONE;
        else if (t == T("dialog") && !attr_get(n, T("open")) && !(lay_on && d)) l->disp = D_NONE;
        else if (t == T("noscript") && G->css == 0) l->disp = D_NONE;
        else if (t == T("noscript") && same_picture(n)) l->disp = D_NONE;
        else if ((v = V(l, P_VISIBILITY)) && strstr(v, "hidden") && (!lay_on || abs)) l->disp = D_NONE;
        else if ((v = V(l, P_CONTENTVIS)) && strstr(v, "hidden")) l->disp = D_NONE;
        else if ((v = V(l, P_CLIP)) && clip_empty(v)) l->disp = D_NONE;
        else if (!lay_on && V(l, P_OVERFLOW) && !strstr(V(l, P_OVERFLOW), "visible") && (is_zero(V(l, P_HEIGHT)) || is_zero(V(l, P_MAXHEIGHT)) || is_zero(V(l, P_WIDTH)) || is_zero(V(l, P_MAXWIDTH))) && t != T("body") && t != T("html")) l->disp = D_NONE;
        else if (abs && (v = V(l, P_TRANSFORM)) && (strstr(v, "-100%") || strstr(v, "(100%") || strstr(v, "-110%") || strstr(v, "scale(0)") || strstr(v, "scaleY(0)") || strstr(v, "100vw") || !strncmp(v, "100%", 4))) l->disp = D_NONE;	/* a drawer slid off the screen */
        else if (!lay_on && abs && (((v = V(l, P_LEFT)) && (!strcmp(v, "100%") || !strcmp(v, "100vw"))) || ((v = V(l, P_RIGHT)) && (!strcmp(v, "100%") || (v[0] == '-' && strlen(v) > 4))) || ((v = V(l, P_TOP)) && !strcmp(v, "100vh")))) l->disp = D_NONE;
        else if (!lay_on && abs && attr_gets(n, "aria-hidden") && !strcmp(attr_gets(n, "aria-hidden"), "true") && t != T("img")) l->disp = D_NONE;
        else if (attr_gets(n, "inert") && !most_of_page(n)) l->disp = D_NONE;
        else if (t == T("a") && (v = attr_get(n, T("href"))) && v[0] == '#' && v[1]) { sbuf b = {0}; node_text(n, &b); const char *p = b.p ? b.p : ""; while (SP(*p)) p++; if (!strncmp(p, "Skip ", 5) || !strncmp(p, "Jump to", 7) || !strncmp(p, "skip ", 5) || !strncmp(p, "Passer ", 7) || !strncmp(p, "Aller au", 8)) l->disp = D_NONE; free(b.p); }
        else if (!lay_on && abs && ((v = V(l, P_LEFT)) && v[0] == '-' && strlen(v) > 4)) l->disp = D_NONE;
        else if (!lay_on && abs && ((v = V(l, P_TOP)) && v[0] == '-' && strlen(v) > 4)) l->disp = D_NONE;
        else if (abs && strstr(V(l, P_POSITION), "fixed")) { const char *w[] = {id, cl}; for (int i = 0; i < 2; i++) if (w[i] && (strstr(w[i], "cookie") || strstr(w[i], "Cookie") || strstr(w[i], "consent") || strstr(w[i], "Consent") || strstr(w[i], "gdpr") || strstr(w[i], "onetrust") || strstr(w[i], "modal") || strstr(w[i], "overlay"))) l->disp = D_NONE; }
    }
    if (l->disp != D_NONE && t == T("svg") && !lay_on) { int w, h; if (svg_size(n, l, &w, &h)) l->imgs++; else l->disp = D_NONE; css_leave(C); return; }
    if (l->disp != D_NONE && depth < 400) {
        const node *sc = scope; if (n->content && n->content->is_shadow) sc = n->content;
        EACH_KID(k, n) {
            if (k->type == N_TEXT) { if (k->text) l->text += vis_len(k->text); continue; }
            if (k->type != N_ELEMENT || k->aux) continue;
            compute(k, l->px, sl_ ? 0 : sc, depth + 1); lay *c = k->aux;
            if (c->disp == D_NONE) continue;
            l->text += c->text; l->imgs += c->imgs; l->links += c->links; l->blocks += c->blocks + !c->inl;
        }
        if (t == T("details") && !attr_get(n, T("open")) && l->links > 8 && l->text < l->links * 40) {	/* a folded menu: its title only */
            l->text = l->imgs = l->links = l->blocks = 0; EACH_KID(k, n) if (k->type == N_ELEMENT && k->aux) { lay *c = k->aux; if (k->tag == T("summary")) { l->text += c->text; l->blocks++; } else c->disp = D_NONE; } else if (k->type == N_TEXT && k->text) l->text += vis_len(k->text); }
        if (t == T("img") || t == T("video") || t == T("picture")) l->imgs++; if (t == T("a")) l->links++; if (t == T("input") || t == T("select") || t == T("textarea") || t == T("hr")) l->text += 8;
    }
    css_leave(C);
}

/* ------------------------------------------------------------------ pass 2: output */
static int cls_id(const char *s) { for (int i = 0; i < nctab; i++) if (!strcmp(ctab[i].s, s)) return cls0 + i; if (nctab == cctab) { cctab = cctab ? cctab * 2 : 128; ctab = realloc(ctab, (size_t)cctab * sizeof *ctab); } ctab[nctab].s = strdup(s); char b[24]; snprintf(b, sizeof b, ".a%d{", cls0 + nctab); sb_str(&classes, b); sb_str(&classes, s); sb_str(&classes, "}\n"); return cls0 + nctab++; }
static double lum(uint32_t c) { return (0.3 * (c >> 16 & 255) + 0.59 * (c >> 8 & 255) + 0.11 * (c & 255)) / 255; }
static void nl(void) { sb_ch(O, '\n'); pend_space = 0; at_start = 1; }
static void add(sbuf *b, const char *f, ...) { char t[200]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); sb_str(b, t); }
static void border(sbuf *b, const char *side, const char *v) {
    uint32_t c = 0xcccccc; int w = 0, have = 0; const char *st = 0; const char *p = v;
    while (*p) { while (SP(*p)) p++; const char *q = p; int d = 0; while (*q && (d || !SP(*q))) { if (*q == '(') d++; if (*q == ')') d--; q++; } char t[80]; size_t l = (size_t)(q - p) < 79 ? (size_t)(q - p) : 79; memcpy(t, p, l); t[l] = 0; p = q; uint32_t x; int ok, r;
        if (!strcmp(t, "none") || !strcmp(t, "hidden")) return; if (!strcmp(t, "solid") || !strcmp(t, "dashed") || !strcmp(t, "dotted") || !strcmp(t, "double")) st = "solid"; else if (!strcmp(t, "thin")) w = 1; else if (!strcmp(t, "medium") || !strcmp(t, "thick")) w = 2;
        else if ((r = css_color(t, &x))) { if (r == 2) return; c = x; have = 1; } else { double z = css_px(t, 16, 0, &ok); if (ok) { if (z <= 0) return; w = z < 1 ? 1 : z > 4 ? 4 : (int)(z + 0.5); } } }
    (void)have; if (st && w) add(b, "border%s:%dpx solid #%06x;", side, w, (unsigned)c);
}
/* the style attributes this element adds to what it inherits; updates *x for its children */
static void own_style(const node *n, const lay *l, ctx *x, sbuf *b, int block) {
    const char *t = n->tag, *v; uint32_t c; int ok; double z;
    int r = (v = V(l, P_BGCOLOR)) ? css_color(v, &c) : 0; if (r == 1 && c != x->bg) { add(b, "background-color:#%06x;", (unsigned)c); x->bg = c; }
    int isa = t == T("a"); uint32_t want = x->fg; int set = 0; if ((v = V(l, P_COLOR))) { if (!strcmp(v, "inherit")) { want = x->pfg; set = 1; } else if (css_color(v, &c) == 1) { want = c; set = 1; } }
    if (isa && !set && lum(x->bg) < 0.45) set = 1;
    if (lum(want) - lum(x->bg) < 0.25 && lum(want) - lum(x->bg) > -0.25) { uint32_t f = lum(x->bg) > 0.5 ? 0x222222 : 0xffffff; if (f != want) { want = f; set = 1; } }
    if (set && (want != x->fg || isa)) add(b, "color:#%06x;", (unsigned)want); x->fg = want;
    double px = l->px < 10 ? 10 : l->px > 34 ? 34 : l->px; int ipx = (int)(px + 0.5), pp = (int)(x->px + 0.5); int uah = in_set(t, " h1 h2 h3 h4 h5 h6 "); if (ipx != pp || (uah && V(l, P_FONTSIZE))) add(b, "font-size:%dpx;", ipx); x->px = px;
    if ((v = V(l, P_FONTWEIGHT))) { int w = !strncmp(v, "bold", 4) ? 700 : !strcmp(v, "normal") ? 400 : atoi(v); if (w) { int bo = w >= 600; if (bo != (x->bold || bold_tag(t))) add(b, "font-weight:%s;", bo ? "bold" : "normal"); x->bold = bo; } } else if (bold_tag(t)) x->bold = 1;
    if ((v = V(l, P_FONTSTYLE))) { int i = strstr(v, "italic") || strstr(v, "oblique"); if (i != x->ital || in_set(t, " i em cite dfn var address ")) add(b, "font-style:%s;", i ? "italic" : "normal"); x->ital = i; }
    if ((v = V(l, P_FONTFAMILY)) && !in_set(t, " code pre kbd samp tt ") && (strstr(v, "mono") || strstr(v, "Courier") || strstr(v, "Menlo") || strstr(v, "Consolas"))) sb_str(b, "font-family:Monaco,monospace;");
    if ((v = V(l, P_TEXTDECO)) && (isa || strstr(v, "line-through") || strstr(v, "underline"))) { int no = !strncmp(v, "none", 4); if (!no) add(b, "text-decoration:%s;", strstr(v, "line-through") ? "line-through" : "underline"); else if (isa) sb_str(b, "text-decoration:none;"); if (isa) x->deco_none = no; }
    if ((v = V(l, P_TEXTTRANSFORM)) && (!strcmp(v, "uppercase") || !strcmp(v, "lowercase") || !strcmp(v, "capitalize") || !strcmp(v, "none"))) add(b, "text-transform:%s;", v);
    if ((v = V(l, P_WHITESPACE))) { int pre = !strncmp(v, "pre", 3) && strcmp(v, "pre-line"); if (pre != x->pre) add(b, "white-space:%s;", pre ? "pre" : "normal"); x->pre = pre; }
    if ((v = V(l, P_TEXTALIGN)) && block) { const char *a = !strcmp(v, "center") || !strcmp(v, "-webkit-center") ? "center" : !strcmp(v, "right") || !strcmp(v, "end") ? "right" : "left"; add(b, "text-align:%s;", a); x->center = a[0] == 'c'; }
    if (!block && t != T("img")) { if (r == 1 || V(l, P_BT)) { if ((v = V(l, P_PL)) && (z = css_px(v, px, 0, &ok), ok) && z >= 2) add(b, "padding:0 %dpx;", z > 12 ? 12 : (int)z); } return; }
    static const struct { int p; const char *n; int max; } box[] = {{P_MT, "margin-top", 28}, {P_MB, "margin-bottom", 28}, {P_PT, "padding-top", 20}, {P_PB, "padding-bottom", 20}, {P_PL, "padding-left", 24}, {P_PR, "padding-right", 24}, {P_ML, "margin-left", 32}, {P_MR, "margin-right", 32}};
    int uam = in_set(t, " p h1 h2 h3 h4 h5 h6 ul ol dl blockquote pre body dd menu "); int aut = (v = V(l, P_ML)) && !strcmp(v, "auto") && (v = V(l, P_MR)) && !strcmp(v, "auto");
    for (int i = 0; i < 8; i++) if ((v = V(l, box[i].p))) { z = css_px(v, px, 0, &ok); if (!ok) continue; if (z < 0) z = 0; if (z > box[i].max) z = box[i].max; if (z >= 1 || uam) { add(b, "%s:%dpx;", box[i].n, (int)(z + 0.5)); if (i >= 4) x->avail -= (int)z; } }
    const char *bv[4] = {V(l, P_BT), V(l, P_BR), V(l, P_BB), V(l, P_BL)}; if (bv[0] && bv[0] == bv[1] && bv[0] == bv[2] && bv[0] == bv[3]) border(b, "", bv[0]); else { static const char *sd[] = {"-top", "-right", "-bottom", "-left"}; for (int i = 0; i < 4; i++) if (bv[i]) border(b, sd[i], bv[i]); }
    if (t == T("img")) return;
    double w = 0; if ((v = V(l, P_WIDTH))) { z = css_px(v, px, x->avail, &ok); if (ok && z > 20) w = z; } if ((v = V(l, P_MAXWIDTH))) { z = css_px(v, px, x->avail, &ok); if (ok && z > 100 && (!w || z < w)) w = z; }
    const char *fl = V(l, P_FLOAT); int side = fl && (!strcmp(fl, "left") || !strcmp(fl, "right"));
    if (w && w < x->avail - 8 && w >= 60 && !x->intable) { if (side) { add(b, "float:%s;width:%dpx;", fl, (int)w); x->avail = (int)w; } else if (aut) { add(b, "width:%dpx;margin-left:auto;margin-right:auto;", (int)w); x->avail = (int)w; } }
    if ((v = V(l, P_CLEAR)) && strcmp(v, "none")) sb_str(b, "clear:both;");
    if ((v = V(l, P_LISTSTYLE)) && strstr(v, "none")) sb_str(b, "list-style-type:none;");
}
static void open_tag(const char *tag, const node *n, const sbuf *st) {
    sb_ch(O, '<'); sb_str(O, tag); if (st && st->n) { char c[16]; snprintf(c, sizeof c, " class=a%d", cls_id(st->p)); sb_str(O, c); }
    const char *id = n ? attr_get(n, T("id")) : 0; if (!id && n && n->tag == T("a")) id = attr_get(n, T("name")); if (id) for (int i = 0; i < nrefs; i++) if (!strcmp(refs[i], id)) { sb_str(O, " id=\""); put_attr_text(id); sb_ch(O, '"'); break; }
}
static void flush_space(void) { if (pend_space && !at_start) sb_ch(O, ' '); pend_space = 0; at_start = 0; }
static void link_open(ctx *x) { if (x->link) { sb_str(O, "<a href=\""); put_url(x->link); sb_ch(O, '"'); char b[80]; snprintf(b, sizeof b, "%scolor:#%06x;", x->deco_none ? "text-decoration:none;" : "", (unsigned)x->fg); char c[16]; snprintf(c, sizeof c, " class=a%d", cls_id(b)); sb_str(O, c); sb_ch(O, '>'); } }
static void out_text(const char *s, ctx *x) {
    if (x->pre) { link_open(x); at_start = 0; while (*s) put_cp(get_cp(&s), 0); if (x->link) sb_str(O, "</a>"); return; }
    const char *p = s; while (SP(*p)) p++; if (!*p) { if (*s) pend_space = 1; return; }
    if (p > s) pend_space = 1; flush_space(); link_open(x);
    while (*p) { if (SP(*p)) { while (SP(*p)) p++; if (!*p) { pend_space = 1; break; } sb_ch(O, *s == 1 ? ' ' : ' '); } else put_cp(get_cp(&p), 0); }
    if (x->link) sb_str(O, "</a>");
}
static void out_kids(const node *n, ctx *x);
static void out_el(const node *n, ctx *px);

/* data-landscape-url="https://...jpg": a picture's address under a name of the site's own, which its script would put in src */
static int pic_url(const char *v) {
    if (strncmp(v, "http", 4) && *v != '/') return 0; size_t n = strcspn(v, "?#"); if (n < 8 || n > 1500 || memchr(v, ' ', n)) return 0;
    static const char *const x[] = {".jpg", ".jpeg", ".png", ".webp", ".gif", 0}; for (int i = 0; x[i]; i++) { size_t l = strlen(x[i]); if (n > l) { size_t k = 0; while (k < l && (v[n - l + k] | 32) == (x[i][k] | 32)) k++; if (k == l) return 1; } } return 0;
}
static const char *best_src(const node *n, int want, char *buf, size_t bn) {	/* srcset: the smallest candidate at least `want` wide */
    { const node *pic = n->parent && n->parent->tag == T("picture") ? n->parent : n, *ns = pic->next; while (ns && (ns->type != N_ELEMENT)) ns = ns->next;	/* put there later by a script: the real one is in the <noscript> behind it */
      if (css_strict && ns && ns->tag == T("noscript")) { const char *s = attr_get(n, T("src")); int lazy = !s || !*s || !strncmp(s, "data:", 5); if (pic != n) for (node *k = pic->first; k; k = k->next) if (k->tag == T("source") && attr_get(k, T("srcset")) && !strncmp(attr_get(k, T("srcset")), "data:", 5)) lazy = 1; if (lazy) for (node *k = ns->first; k; k = node_next(k, ns)) if (k->tag == T("img")) return best_src(k, want, buf, bn); } }
    static const char *an[] = {"data-src", "data-lazy-src", "data-original", "data-lazy", "data-image", 0}; const char *src = attr_get(n, T("src")), *ss = attr_get(n, T("srcset"));
    if (!ss) ss = attr_gets(n, "data-srcset"); int bad = !src || !*src || !strncmp(src, "data:", 5) || strstr(src, "blank.gif") || strstr(src, "placeholder") || strstr(src, "spacer");
    if (bad) for (int i = 0; an[i]; i++) { const char *v = attr_gets(n, an[i]); if (v && *v && *v != '{' && *v != '[') { src = v; bad = 0; break; } }
    if (css_strict && n->parent && n->parent->tag == T("picture")) for (node *k = n->parent->first; k && k != n; k = k->next) if (k->tag == T("source")) {	/* the first one this window may use */
        const char *z = attr_get(k, T("srcset")), *ty = attr_get(k, T("type")); if (!z || !*z) z = attr_gets(k, "data-srcset"); if (!z || !*z || !strncmp(z, "data:", 5) || (ty && (strstr(ty, "avif") || strstr(ty, "jxl") || strstr(ty, "heic"))) || !css_media(attr_gets(k, "media"))) continue; ss = z; break; }
    if (!ss && bad && n->parent && n->parent->tag == T("picture")) for (node *k = n->parent->first; k; k = k->next) if (k->tag == T("source") && ((ss = attr_get(k, T("srcset"))) || (ss = attr_gets(k, "data-srcset")))) break;
    if (!ss && bad) for (const attr *a = n->attrs; a; a = a->next) if (a->val && !strncmp(a->name, "data-", 5) && pic_url(a->val)) { src = a->val; bad = 0; break; }
    if (ss && strncmp(ss, "data:", 5)) {
        const char *p = ss, *bs = 0; size_t bl = 0; double bw = 0;
        while (*p) { while (SP(*p) || *p == ',') p++; const char *u = p; while (*p && !SP(*p)) p++; size_t ul = (size_t)(p - u); int comma = ul && u[ul - 1] == ','; if (comma) ul--; double w = 0; if (!comma) { while (SP(*p)) p++; if (wb_isdigit((unsigned char)*p)) { int ok; char t[24]; int k = 0; while (*p && *p != ',' && k < 23) t[k++] = *p++; t[k] = 0; while (k && SP(t[k - 1])) t[--k] = 0; char un = k ? t[k - 1] : 0; if (k) t[k - 1] = 0; w = css_px(t, 1, 1, &ok); if (un == 'x') w *= want; } while (*p && *p != ',') p++; }
            if (!w) w = want; if (ul && (!bs || (bw < want ? w > bw : w >= want && w < bw))) { bs = u; bl = ul; bw = w; } }
        if (bs && bl < bn) { memcpy(buf, bs, bl); buf[bl] = 0; return buf; }
    }
    return bad ? 0 : src;
}
char *wb_svg_url(const char *svg, size_t n, int w, int h, uint32_t bg);	/* keeps the drawing, returns an address for it (malloc'd): wb_page.c */
void wb_img_hint(const char *url, int w, int h);			/* the size a picture is shown at: wb_page.c */
static void out_img(const node *n, const lay *l, ctx *x) {
    int ok, w = 0, h = 0; const char *v; double z;
    if ((v = V(l, P_WIDTH))) { z = css_px(v, l->px, x->avail, &ok); if (ok && z >= 1) w = (int)z; } if ((v = V(l, P_HEIGHT)) && !strchr(v, '%')) { z = css_px(v, l->px, 0, &ok); if (ok && z >= 1) h = (int)z; }
    int aw = (v = attr_get(n, T("width"))) && !strchr(v, '%') ? atoi(v) : 0, ah = (v = attr_get(n, T("height"))) && !strchr(v, '%') ? atoi(v) : 0;
    if (aw == 1 && ah == 1) return;				/* tracking pixels */
    if (!w && !h) { w = aw; h = ah; } else if (w && !h && aw && ah) h = w * ah / aw; else if (h && !w && aw && ah) w = h * aw / ah;
    if ((v = V(l, P_MAXWIDTH))) { z = css_px(v, l->px, x->avail, &ok); if (ok && z >= 8 && w > z) { if (h) h = (int)(h * z / w); w = (int)z; } }
    int lim = x->avail < 40 ? 40 : x->avail > 760 ? 760 : x->avail; if (w > lim) { if (h) h = h * lim / w; w = lim; } if (h > 700) { if (w) w = w * 700 / h; h = 700; }
    char buf[3000]; const char *src = n->tag == T("video") ? attr_get(n, T("poster")) : best_src(n, w ? w : lim, buf, sizeof buf); const char *alt = attr_get(n, T("alt"));
    if (!src || !*src || !strncmp(src, "data:", 5) || !strncmp(src, "blob:", 5)) { if (alt && *alt) out_text(alt, x); return; }
    flush_space(); ctx y = *x; link_open(&y); sb_str(O, "<img src=\""); size_t at = O->n; put_url(src); sbuf u = {0}; sb_add(&u, O->p + at, O->n - at); wb_img_hint(u.p, w ? w : h ? lim : -lim, h); free(u.p); sb_ch(O, '"'); char t[60];
    if (w) { snprintf(t, sizeof t, " width=%d", w); sb_str(O, t); } if (h) { snprintf(t, sizeof t, " height=%d", h); sb_str(O, t); } sb_str(O, " border=0");
    if ((v = V(l, P_FLOAT)) && (!strcmp(v, "left") || !strcmp(v, "right"))) { sb_str(O, " align="); sb_str(O, v); sb_str(O, " hspace=6"); } if (alt && *alt) { sb_str(O, " alt=\""); put_attr_text(alt); sb_ch(O, '"'); } sb_ch(O, '>'); if (x->link) sb_str(O, "</a>");
}
static void out_svg(const node *n, const lay *l, ctx *x) {
    int w, h; if (!svg_size(n, l, &w, &h)) return; sbuf s = {0}; char t[120]; sb_str(&s, "<svg xmlns=\"http://www.w3.org/2000/svg\""); const char *v; snprintf(t, sizeof t, " width=\"%d\" height=\"%d\"", w, h); sb_str(&s, t);
    if ((v = attr_get(n, T("viewbox")))) { sb_str(&s, " viewBox=\""); sb_str(&s, v); sb_ch(&s, '"'); } snprintf(t, sizeof t, "#%06x", (unsigned)x->fg); v = attr_get(n, T("fill")); sb_str(&s, " fill=\""); sb_str(&s, v && strcmp(v, "currentColor") ? v : t); sb_str(&s, "\">");
    sbuf in = {0}; html_serialize(n, &in, 0); for (const char *p = in.p ? in.p : ""; *p; ) { if (!strncmp(p, "currentColor", 12) || !strncmp(p, "currentcolor", 12)) { sb_str(&s, t); p += 12; } else sb_ch(&s, *p++); } sb_str(&s, "</svg>"); free(in.p);
    char *u = wb_svg_url(s.p, s.n, w, h, x->bg); free(s.p); if (!u) return; flush_space(); link_open(x); sb_str(O, "<img src=\""); sb_str(O, u); snprintf(t, sizeof t, "\" width=%d height=%d border=0>", w, h); sb_str(O, t); if (x->link) sb_str(O, "</a>"); free(u);
}
static const node *form_of(const node *n) { while (n && n->tag != T("form")) n = n->parent; return n; }
static void put_val(const char *name, const char *v) { if (v) { sb_ch(O, ' '); sb_str(O, name); sb_str(O, "=\""); put_attr_text(v); sb_ch(O, '"'); } }
static void out_control(const node *n, const lay *l, ctx *x) {
    const char *t = n->tag, *ty = attr_get(n, T("type")); flush_space(); int ok; const char *v; double w = (v = V(l, P_WIDTH)) ? css_px(v, l->px, x->avail, &ok) : 0;
    if (t == T("button")) {
        const node *f = form_of(n); if ((!ty || !strcmp(ty, "submit")) && f) { sbuf b = {0}; node_text(n, &b); const char *al = attr_gets(n, "aria-label"); char lab[64]; int k = 0, sp = 1; for (const char *s = b.p && vis_len(b.p) ? b.p : al ? al : "Go"; *s && k < 62; s++) { if (SP(*s)) { if (!sp) lab[k++] = ' '; sp = 1; } else { lab[k++] = *s; sp = 0; } } lab[k] = 0; sb_str(O, "<input type=submit"); put_val("name", attr_get(n, T("name"))); put_val("value", lab); sb_ch(O, '>'); free(b.p); return; }
        if (l->text > 0 || l->imgs) { ctx y = *x; out_kids(n, &y); pend_space = 1; } return; }
    if (t == T("input")) {
        static const char *keep = " text password hidden submit reset checkbox radio image file "; if (!ty) ty = "text"; char lt[16]; size_t i = 0; for (; ty[i] && i < 15; i++) lt[i] = (char)wb_tolower((unsigned char)ty[i]); lt[i] = 0; const char *k = in_set(lt, keep) ? lt : !strcmp(lt, "button") ? 0 : "text"; if (!k) return;
        sb_str(O, "<input type="); sb_str(O, k); put_val("name", attr_get(n, T("name"))); const char *val = attr_get(n, T("value")); put_val("value", val); if (attr_get(n, T("checked"))) sb_str(O, " checked"); if (!strcmp(k, "image") && attr_get(n, T("src"))) { sb_str(O, " src=\""); put_url(attr_get(n, T("src"))); sb_ch(O, '"'); }
        if (!strcmp(k, "text") || !strcmp(k, "password")) { int sz = w > 60 ? (int)(w / 8) : 28; int lim = x->avail / 9; if (sz > lim) sz = lim; if (sz > 60) sz = 60; if (sz < 4) sz = 4; char b[20]; snprintf(b, sizeof b, " size=%d", sz); sb_str(O, b); put_val("maxlength", attr_get(n, T("maxlength"))); }
        sb_ch(O, '>'); return; }
    if (t == T("textarea")) { sbuf b = {0}; node_text(n, &b); const node *f = form_of(n); int one = f && attr_get(n, T("name")) && (!attr_get(n, T("rows")) || atoi(attr_get(n, T("rows"))) <= 1);
        if (one) { sb_str(O, "<input type=text size=45"); put_val("name", attr_get(n, T("name"))); put_val("value", b.p ? b.p : ""); sb_ch(O, '>'); }	/* Google's search box: Return must submit */
        else { sb_str(O, "<textarea cols=50 rows=5"); put_val("name", attr_get(n, T("name"))); sb_ch(O, '>'); if (b.p) put_attr_text(b.p); sb_str(O, "</textarea>"); } free(b.p); return; }
    sb_str(O, "<select"); put_val("name", attr_get(n, T("name"))); if (attr_get(n, T("multiple"))) sb_str(O, " multiple size=4"); sb_ch(O, '>');
    int cnt = 0; for (node *k = n->first; k && cnt < 400; k = node_next(k, n)) if (k->tag == T("option")) { cnt++; sb_str(O, "<option"); put_val("value", attr_get(k, T("value"))); if (attr_get(k, T("selected"))) sb_str(O, " selected"); sb_ch(O, '>'); sbuf b = {0}; node_text(k, &b); if (b.p) put_attr_text(b.p); free(b.p); }
    sb_str(O, "</select>");
}

/* flex / grid containers */
typedef struct { const node *n; const lay *l; int w; int span; } fitem;
static void out_item(const fitem *it, ctx *x);
static int parse_cols(const char *v, int avail, int *w, int max) {	/* grid-template-columns -> widths (0 = share) */
    int n = 0; const char *p = v;
    while (*p && n < max) {
        while (SP(*p) || *p == ']') p++; if (*p == '[') { while (*p && *p != ']') p++; continue; } if (!*p) break; const char *q = p; int d = 0; while (*q && (d || !SP(*q))) { if (*q == '(') d++; if (*q == ')') d--; q++; }
        char t[200]; size_t l = (size_t)(q - p) < 199 ? (size_t)(q - p) : 199; memcpy(t, p, l); t[l] = 0; p = q; int ok;
        if (!strncmp(t, "repeat(", 7)) { char *c = strchr(t, ','); if (!c) return 0; *c++ = 0; size_t cl = strlen(c); if (cl && c[cl - 1] == ')') c[cl - 1] = 0; int k = atoi(t + 7);
            if (!k) { double mn = 200; char *m = strstr(c, "minmax("); if (m) { char *e = strchr(m, ','); if (e) *e = 0; double z = css_px(m + 7, 16, avail, &ok); if (ok && z > 20) mn = z; } else { double z = css_px(c, 16, avail, &ok); if (ok && z > 20) mn = z; } k = (int)(avail / mn); if (k < 1) k = 1; for (int i = 0; i < k && n < max; i++) w[n++] = 0; }
            else { int sub[24]; int sn = parse_cols(c, avail, sub, 24); for (int i = 0; i < k; i++) for (int j = 0; j < sn && n < max; j++) w[n++] = sub[j]; } }
        else { double z = css_px(t, 16, avail, &ok); if (strstr(t, "minmax(")) { ok = 0; } w[n++] = ok && z > 1 ? (int)z : 0; }
    }
    return n;
}
/* grid-template-areas: the named boxes as one table (each area once, with its column and row span) */
static int out_areas(const char *v, const char *cols, fitem *it, int k, ctx *x) {
    enum { MR = 14, MC = 12 }; char g[MR][MC][32]; int r = 0, nc = 0; memset(g, 0, sizeof g);
    for (const char *p = v; *p && r < MR; p++) if (*p == '"' || *p == '\'') { char q = *p++; int c = 0; while (*p && *p != q) { while (SP(*p)) p++; int j = 0; char w[32]; while (*p && *p != q && !SP(*p)) { if (j < 31) w[j++] = *p; p++; } w[j] = 0; if (j && c < MC) strcpy(g[r][c++], w); } if (c > nc) nc = c; r++; if (!*p) break; }
    if (nc < 2 || !r) return 0; int placed = 0; char *done = calloc(1, (size_t)k + 1); int cw[MC] = {0}; int cn = cols ? parse_cols(cols, x->avail, cw, MC) : 0; if (cn != nc) memset(cw, 0, sizeof cw);
    for (int i = 0; i < k; i++) if (it[i].l && V(it[i].l, P_GRIDAREA)) for (int a = 0; a < r; a++) for (int b = 0; b < nc; b++) if (!strcmp(g[a][b], V(it[i].l, P_GRIDAREA))) { placed++; a = r; break; }
    if (placed < 2) { free(done); return 0; } int sum = 0, un = 0; for (int i = 0; i < nc; i++) { sum += cw[i]; un += !cw[i]; }
    pend_space = 0; sb_str(O, "<table border=0 cellspacing=0 cellpadding=4 width=\"100%\">"); char seen[MR][MC]; memset(seen, 0, sizeof seen);
    for (int a = 0; a < r; a++) {
        int any = 0; for (int b = 0; b < nc; b++) for (int i = 0; i < k; i++) if (it[i].l && V(it[i].l, P_GRIDAREA) && !strcmp(V(it[i].l, P_GRIDAREA), g[a][b])) any = 1; if (!any) { continue; }
        sb_str(O, "<tr valign=top>"); for (int b = 0; b < nc; b++) { if (seen[a][b]) continue; int cs = 1, rs = 1; while (b + cs < nc && !strcmp(g[a][b + cs], g[a][b]) && !seen[a][b + cs]) cs++; while (a + rs < r && !strcmp(g[a + rs][b], g[a][b]) && strcmp(g[a][b], ".")) rs++; for (int i = 0; i < rs; i++) for (int j = 0; j < cs; j++) seen[a + i][b + j] = 1;
            int wd = 0, fx = 1; for (int j = 0; j < cs; j++) { if (!cw[b + j]) fx = 0; wd += cw[b + j] ? cw[b + j] : un ? (x->avail - sum) / un : x->avail / nc; } if (wd < 60) wd = 60; char t[80]; sb_str(O, "<td"); if (cs > 1) { snprintf(t, sizeof t, " colspan=%d", cs); sb_str(O, t); } if (rs > 1) { snprintf(t, sizeof t, " rowspan=%d", rs); sb_str(O, t); } if (fx) { snprintf(t, sizeof t, " width=%d", wd); sb_str(O, t); } sb_ch(O, '>'); at_start = 1;
            for (int i = 0; i < k; i++) if (!done[i] && it[i].l && V(it[i].l, P_GRIDAREA) && !strcmp(V(it[i].l, P_GRIDAREA), g[a][b])) { ctx y = *x; y.avail = wd - 8; y.intable = 1; y.inl = 0; out_item(&it[i], &y); done[i] = 1; } sb_str(O, "</td>"); at_start = 1; pend_space = 0; }
        sb_str(O, "</tr>"); nl(); }
    sb_str(O, "</table>"); nl(); for (int i = 0; i < k; i++) if (!done[i]) { ctx y = *x; out_item(&it[i], &y); } free(done); return 1;
}
static void out_item(const fitem *it, ctx *x) { if (it->n->type == N_TEXT) out_text(it->n->text, x); else out_el(it->n, x); }
static void out_flex(const node *n, const lay *l, ctx *x) {
    fitem *it = 0; int k = 0, cap = 0, small = 1, tot = 0;
    EACH_KID(c, n) { const lay *cl = 0; if (c->type == N_TEXT) { if (!c->text || !vis_len(c->text)) continue; } else { if (c->type != N_ELEMENT || !(cl = c->aux) || cl->disp == D_NONE || (!cl->text && !cl->imgs && !cl->links)) continue; const char *ps = V(cl, P_POSITION); if (ps && strstr(ps, "absolute") && !cl->text && !cl->imgs) continue; }
        if (k == cap) { cap = cap ? cap * 2 : 16; it = realloc(it, (size_t)cap * sizeof *it); } memset(&it[k], 0, sizeof *it); it[k].n = c; it[k].l = cl; it[k].span = 1; int tx = cl ? cl->text : vis_len(c->text); tot += tx; if (tx > 40 || (cl && (cl->imgs > 1 || cl->blocks > 5 || (cl->imgs && tx > 12)))) small = 0; k++; }
    const char *fd = V(l, P_FLEXDIR), *fw = V(l, P_FLEXWRAP), *v; int ok, col = l->disp == D_FLEX && fd && strstr(fd, "column");
    if (l->disp == D_GRID && V(l, P_AREAS) && k > 1 && out_areas(V(l, P_AREAS), V(l, P_GRIDCOLS), it, k, x)) { free(it); return; }
    if (l->disp == D_GRID && !V(l, P_GRIDCOLS)) col = 1;
    if (l->disp == D_GRID) for (int i = 1; i < k; i++) if (it[i].l && it[i - 1].l && V(it[i].l, P_GRIDAREA) && V(it[i - 1].l, P_GRIDAREA) && !strcmp(V(it[i].l, P_GRIDAREA), V(it[i - 1].l, P_GRIDAREA))) col = 1;	/* layers in one cell: words over a picture */
    if (k < 2 || col) { for (int i = 0; i < k; i++) { ctx y = *x; out_item(&it[i], &y); if (l->disp == D_FLEX || col) { if (!it[i].l || it[i].l->inl) { if (i + 1 < k) { sb_str(O, "<br>"); nl(); } } } } free(it); return; }
    if (small && k > 1) {			/* menus, buttons, bylines: a run on one line */
        for (int i = 0; i < k; i++) { ctx y = *x; y.inl = 1; if (i) { pend_space = 0; sb_str(O, " &nbsp;"); at_start = 0; pend_space = 1; } out_item(&it[i], &y); } free(it); return; }
    int cw[24] = {0}, nc = 0;
    if (l->disp == D_GRID) nc = parse_cols(V(l, P_GRIDCOLS), x->avail, cw, 24);
    else {
        int wide = 0; for (int i = 0; i < k; i++) { const lay *c = it[i].l; double z = 0; if (c) { if ((v = V(c, P_WIDTH))) { z = css_px(v, c->px, x->avail, &ok); if (!ok) z = 0; } if (!z && (v = V(c, P_FLEX))) { const char *b = strrchr(v, ' '); if (b && (strchr(b, 'p') || strchr(b, '%') || strchr(b, 'e'))) { z = css_px(b + 1, c->px, x->avail, &ok); if (!ok) z = 0; } } if (z >= x->avail * 0.95) { z = 0; wide++; } } it[i].w = z > 24 ? (int)z : 0; }
        int wrap = (fw && strstr(fw, "wrap") && !strstr(fw, "nowrap")) || (fd && strstr(fd, " wrap"));
        if (wide == k && wrap) nc = 1; else if (!wrap && k <= 6) nc = k; else { int iw = 0; for (int i = 0; i < k; i++) if (it[i].w > iw) iw = it[i].w; if (!iw) iw = 200; nc = x->avail / iw; if (nc > k) nc = k; }
        if (nc >= 1 && nc <= 24) for (int i = 0; i < nc && i < k; i++) cw[i] = it[i].w;
    }
    if (nc > 24) nc = 24; while (nc > 1 && x->avail / nc < 90) { nc--; if (l->disp == D_FLEX && nc < k) memset(cw, 0, sizeof cw); }
    if (nc < 2) { for (int i = 0; i < k; i++) { ctx y = *x; out_item(&it[i], &y); if (i + 1 < k && (!it[i].l || it[i].l->inl)) { sb_str(O, "<br>"); nl(); } } free(it); return; }
    int sum = 0, un = 0; for (int i = 0; i < nc; i++) { sum += cw[i]; un += !cw[i]; } if (sum > x->avail) { for (int i = 0; i < nc; i++) cw[i] = cw[i] * x->avail / sum; sum = x->avail; }
    pend_space = 0; sb_str(O, "<table border=0 cellspacing=0 cellpadding=4 width=\"100%\">"); int c = 0;
    for (int i = 0; i < k; i++) {
        int span = 1; if (it[i].l && l->disp == D_GRID && (v = V(it[i].l, P_GRIDCOL))) { char *s = strstr(v, "span "); if (s) span = atoi(s + 5); else if (strstr(v, "-1")) span = nc; else { const char *sl = strchr(v, '/'); if (sl && atoi(v) && atoi(sl + 1) > atoi(v)) span = atoi(sl + 1) - atoi(v); } if (span < 1) span = 1; if (span > nc) span = nc; }
        if (c && c + span > nc) { sb_str(O, "</tr>"); c = 0; } if (!c) sb_str(O, "<tr valign=top>"); int wd = 0; for (int j = 0; j < span; j++) wd += cw[c + j] ? cw[c + j] : un ? (x->avail - sum) / un : x->avail / nc;
        char t[80]; sb_str(O, "<td"); if (span > 1) { snprintf(t, sizeof t, " colspan=%d", span); sb_str(O, t); } if (cw[c] && span == 1) { snprintf(t, sizeof t, " width=%d", cw[c]); sb_str(O, t); } else if (l->disp == D_GRID && !sum && span == 1) { snprintf(t, sizeof t, " width=\"%d%%\"", 100 / nc); sb_str(O, t); } sb_ch(O, '>');
        ctx y = *x; y.avail = wd - 8 < 40 ? 40 : wd - 8; y.intable = 1; y.inl = 0; char cc[120]; (void)cc; at_start = 1; pend_space = 0; out_item(&it[i], &y); sb_str(O, "</td>"); c += span; if (c >= nc) { sb_str(O, "</tr>"); nl(); c = 0; }
    }
    if (c) sb_str(O, "</tr>"); sb_str(O, "</table>"); nl(); free(it);
}
static void out_kids(const node *n, ctx *x) { const lay *l = n->aux; if (l && (l->disp == D_FLEX || l->disp == D_GRID)) { out_flex(n, l, x); return; } EACH_KID(k, n) if (k->type == N_TEXT) { if (k->text) out_text(k->text, x); } else if (k->type == N_ELEMENT) { ctx y = *x; out_el(k, &y); } }

static void out_el(const node *n, ctx *x) {
    const lay *l = n->aux; if (!l || l->disp == D_NONE) return; const char *t = n->tag, *v; if (O->n > 1400000) return;
    if (t == T("br")) { sb_str(O, "<br>"); nl(); return; } if (t == T("hr")) { sb_str(O, "<hr size=1 noshade>"); nl(); return; } if (t == T("wbr")) return;
    if (t == T("img") || t == T("video")) { out_img(n, l, x); return; } if (t == T("svg")) { out_svg(n, l, x); return; }
    if (t == T("input") || t == T("button") || t == T("select") || t == T("textarea")) { out_control(n, l, x); return; }
    if (!l->text && !l->imgs && t != T("form") && !in_set(t, " table tbody thead tfoot tr td th colgroup col ")) { if (t == T("a") && attr_get(n, T("name"))) {} else { EACH_KID(k, n) if (k->type == N_TEXT) pend_space = 1; if (attr_get(n, T("id"))) for (int i = 0; i < nrefs; i++) if (!strcmp(refs[i], attr_get(n, T("id")))) { sb_str(O, "<a name=\""); put_attr_text(refs[i]); sb_str(O, "\"></a>"); break; } return; } }
    sbuf st = {0}; ctx y = *x; y.pfg = x->fg; int block = !l->inl && !x->inl; const char *tag = 0; int link = 0;
    if (t == T("a")) { const char *h = attr_get(n, T("href")); if (h && *h && strncmp(h, "javascript:", 11) && !x->link) { if (l->blocks || l->disp == D_FLEX || l->disp == D_GRID) { y.link = h; } else link = 1; } if (!V(l, P_COLOR) && (link || y.link)) y.fg = lum(x->bg) < 0.4 ? 0x99ccff : 0x0033cc; }
    own_style(n, l, &y, &st, block);
    if (in_set(t, " table tbody thead tfoot tr td th caption colgroup col ")) {
        if (t == T("colgroup") || t == T("col")) return; pend_space = 0; if (t == T("table")) { sb_str(&st, ""); } if (x->link) { y.link = x->link; }
        open_tag(t, n, &st); static const char *keep[] = {"colspan", "rowspan", "align", "valign", "width", "cellpadding", "cellspacing", "border", "bgcolor", "nowrap", 0}; for (int i = 0; keep[i]; i++) if ((v = attr_gets(n, keep[i]))) put_val(keep[i], v);
        int bord = 0; if (t == T("table") && !attr_gets(n, "border") && (v = V(l, P_BT)) && strstr(v, "solid")) bord = 1; if (t == T("table") && !attr_gets(n, "cellpadding")) sb_str(O, " cellpadding=3"); (void)bord; if (t == T("tr") && !attr_gets(n, "valign")) sb_str(O, " valign=top"); sb_ch(O, '>'); at_start = 1;
        if (t == T("td") || t == T("th")) { int nk = 0; for (node *k = n->parent ? n->parent->first : 0; k; k = k->next) nk += k->type == N_ELEMENT; if ((v = V(l, P_WIDTH))) { int ok; double z = css_px(v, l->px, x->avail, &ok); if (ok && z > 20 && z < x->avail) y.avail = (int)z; } else if (nk > 1) y.avail = x->avail / nk < 80 ? 80 : x->avail / nk; y.intable = 1; y.inl = 0; if (t == T("th")) y.bold = 1; }
        out_kids(n, &y); sb_str(O, "</"); sb_str(O, t); sb_ch(O, '>'); if (t != T("td") && t != T("th")) nl(); else { at_start = 1; pend_space = 0; } free(st.p); return;
    }
    if (block) {
        tag = in_set(t, " p h1 h2 h3 h4 h5 h6 ul ol li dl dt dd pre blockquote form center address fieldset ") ? t : "div";
        if (t == T("li") && !(n->parent && (n->parent->tag == T("ul") || n->parent->tag == T("ol") || n->parent->tag == T("menu")))) tag = "div"; if ((t == T("p") || in_set(t, " h1 h2 h3 h4 h5 h6 ")) && l->blocks) tag = "div";
        if (x->link && tag != t) {} pend_space = 0;
        int plain = 0; if (tag[0] == 'd' && tag[1] == 'i' && !st.n && l->disp != D_FLEX && l->disp != D_GRID) { plain = 1; EACH_KID(k, n) { if (k->type == N_TEXT && k->text && vis_len(k->text)) plain = 0; if (k->type == N_ELEMENT && k->aux && ((lay *)k->aux)->disp != D_NONE && ((lay *)k->aux)->inl && (((lay *)k->aux)->text || ((lay *)k->aux)->imgs)) plain = 0; } }
        if (plain) { out_kids(n, &y); free(st.p); return; }
        open_tag(tag, n, &st); if (t == T("form")) { const char *a = attr_get(n, T("action")); sb_str(O, " action=\""); put_url(a ? a : ""); sb_ch(O, '"'); put_val("method", attr_get(n, T("method"))); } if (t == T("ol")) put_val("start", attr_get(n, T("start"))); if ((v = attr_get(n, T("align")))) put_val("align", v);
        sb_ch(O, '>'); at_start = 1; if (t == T("pre")) y.pre = 1; if (t == T("ul") || t == T("ol") || t == T("dd") || t == T("blockquote")) y.avail -= 36; if (t == T("blockquote")) y.avail -= 36; y.inl = 0;
        out_kids(n, &y); sb_str(O, "</"); sb_str(O, tag); sb_ch(O, '>'); nl(); free(st.p); return;
    }
    if (link) { { int ok; if ((v = V(l, P_ML)) && css_px(v, l->px, 0, &ok) >= 3 && ok) pend_space = 1; } flush_space(); if (st.n || 1) open_tag("a", n, &st); sb_str(O, " href=\""); const char *h = attr_get(n, T("href")); if (h[0] == '#') esc_attr(h); else put_url(h); sb_ch(O, '"'); const char *tt = attr_get(n, T("title")); if (tt && *tt && !l->text) put_val("title", tt); sb_ch(O, '>'); int as = at_start; at_start = 0; (void)as; out_kids(n, &y); sb_str(O, "</a>"); { int ok; if (((v = V(l, P_MR)) && css_px(v, l->px, 0, &ok) >= 3 && ok) || ((v = V(l, P_PR)) && css_px(v, l->px, 0, &ok) >= 3 && ok) || ((v = V(l, P_DISPLAY)) && !strncmp(v, "inline-", 7))) pend_space = 1; } free(st.p); return; }
    { int ok; double z = 0; const int mp[4] = {P_ML, P_PL, P_MR, P_PR}; for (int i = 0; i < 2; i++) if ((v = V(l, mp[i]))) { z = css_px(v, l->px, 0, &ok); if (ok && z >= 3) pend_space = 1; } }
    tag = in_set(t, " b i u s em strong small big sub sup code kbd samp tt cite var q strike font ") ? t : 0; if (!tag && st.n) tag = "span";
    if (l->inl && l->blocks == 0 && tag) flush_space();
    if (tag) { open_tag(tag, n, &st); sb_ch(O, '>'); } y.inl = x->inl; out_kids(n, &y); if (tag) { sb_str(O, "</"); sb_str(O, tag); sb_ch(O, '>'); }
    { int ok; if (((v = V(l, P_MR)) && css_px(v, l->px, 0, &ok) >= 3 && ok) || ((v = V(l, P_PR)) && css_px(v, l->px, 0, &ok) >= 3 && ok) || l->disp == D_FLEX || (l->disp == D_INLINE && (v = V(l, P_DISPLAY)) && !strcmp(v, "inline-block"))) pend_space = 1; }
    free(st.p);
}

#include "wb_layout.c"

void out_page(node *doc, const outopt *o, sbuf *out) {
    C = (css *)o->css; G = o; sbuf body = {0}; O = &body; css_vw = o->width ? o->width : 800; classes.n = 0; nctab = 0; { static int turn; cls0 = wb_part ? 5000 * (1 + turn++ % 100) : 0; } FF_NEW; nrefs = 0; refs = 0; int cr = 0; pend_space = 0; at_start = 1;
    for (node *k = doc; k; k = node_next(k, doc)) if (k->tag == T("a")) { const char *h = attr_get(k, T("href")); if (h && h[0] == '#' && h[1]) { if (nrefs == cr) { cr = cr ? cr * 2 : 64; refs = realloc(refs, (size_t)cr * sizeof *refs); } if (nrefs < 3000) refs[nrefs++] = h + 1; } }
    node *html = doc_find(doc, T("html")), *b = doc_find(doc, T("body")), *ti = doc_find(doc, T("title")); page_len = b ? seen_len(b) : 0; css_rem = 16; lay_on = css_strict = !o->old; if (lay_on) css_cw_reset(); compute(html, 16, 0, 0);
    if (lay_on) { for (int i = 0; !out_layout(doc, html, b, ti, out, i >= 2); i++) { lay_free(html); css_rem = 16; compute(html, 16, 0, 0); } lay_on = 0; lay_free(html); for (int i = 0; i < nctab; i++) free(ctab[i].s); free(refs); return; }
    ctx x; memset(&x, 0, sizeof x); x.px = 16; x.bg = 0xffffff; x.fg = 0; x.avail = css_vw - 30; sbuf hs = {0}, bs = {0}; const char *ff = 0;
    if (html->aux) { lay *l = html->aux; if (l->disp != D_NONE) own_style(html, l, &x, &hs, 0); ff = V(l, P_FONTFAMILY); }
    if (b && b->aux) { lay *l = b->aux; if (V(l, P_FONTFAMILY)) ff = V(l, P_FONTFAMILY); l->disp = l->disp == D_NONE ? D_BLOCK : l->disp; own_style(b, l, &x, &bs, 1); }
    int serif = !ff || ((strstr(ff, "erif") && !strstr(ff, "ans-serif") && !strstr(ff, "ans serif")) || strstr(ff, "Georgia") || strstr(ff, "Times"));
    x.avail = css_vw - 30; if (b) out_kids(b, &x);
    O = out; char t[200]; sb_str(O, "<html><head><meta http-equiv=\"Content-Type\" content=\"text/html; charset=iso-8859-1\">\n<title>");
    if (ti) { sbuf tb = {0}; node_text(ti, &tb); const char *p = tb.p ? tb.p : ""; while (SP(*p)) p++; put_attr_text(p); free(tb.p); } sb_str(O, "</title>\n<style type=\"text/css\">\nbody,td,th{font-family:");
    sb_str(O, serif ? "Times,serif" : "\"Lucida Grande\",Geneva,Arial,sans-serif"); snprintf(t, sizeof t, ";font-size:%dpx;}\nbody{margin:8px;", (int)(x.px + 0.5)); sb_str(O, t);
    uint32_t bg = x.bg; snprintf(t, sizeof t, "background-color:#%06x;color:#%06x;%s}\n", (unsigned)bg, (unsigned)x.fg, x.center ? "text-align:center;" : ""); sb_str(O, t); if (classes.p) sb_add(O, classes.p, classes.n);
    snprintf(t, sizeof t, "</style></head>\n<body bgcolor=\"#%06x\">\n", (unsigned)bg); sb_str(O, t); if (body.p) sb_add(O, body.p, body.n); sb_str(O, "\n</body></html>\n");
    lay_free(html); for (int i = 0; i < nctab; i++) free(ctab[i].s); free(refs); free(body.p); free(hs.p); free(bs.p);
}
