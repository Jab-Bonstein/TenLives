#include "wb_css.h"
#include <math.h>
#define T(x) ({ static const char *t_; t_ ? t_ : (t_ = intern(x, sizeof x - 1)); })
#define SP(c) wb_isspace((unsigned char)(c))
int css_strict; double css_rem = 16; static int pe_on; int css_vw = 800, css_mw = 1130;	/* css_mw: the width media queries see (desktop layouts; their columns are fitted to css_vw) */

/* ================================================================== selectors */
enum { S_TAG, S_ID, S_CLASS, S_ATTR, S_NOT, S_IS, S_HAS, S_NTH, S_NTHLAST, S_NTHTYPE, S_NTHLASTTYPE, S_EMPTY, S_ROOT, S_CHECKED, S_DISABLED, S_ENABLED, S_LINK, S_HOST, S_SCOPE, S_NEVER, S_ONLY, S_ONLYTYPE, S_SLOTTED, S_BEFORE, S_AFTER, S_DEFINED };
/* custom elements a script has defined; the others are ":not(:defined)" */
static const char *defd[400]; static int ndefd; void css_defined(const char *tag) { if (!tag) { ndefd = 0; return; } const char *t = intern(tag, strlen(tag)); for (int i = 0; i < ndefd; i++) if (defd[i] == t) return; static int at; if (ndefd < 400) defd[ndefd++] = t; else defd[at++ % 400] = t; }
static int is_defined(const node *n) { if (!strchr(n->tag, '-')) return 1; for (int i = 0; i < ndefd; i++) if (defd[i] == n->tag) return 1; return 0; }
typedef struct simple { struct simple *next; int k, a, b; char op, ci; const char *name; char *val; sel *sub; } simple;
typedef struct comp { struct comp *left; char comb; simple *s; } comp;		/* right to left */
struct sel { sel *next; comp *c; uint32_t spec; };

static size_t ident(const char *s, const char *e, sbuf *o) {	/* CSS identifier with escapes; returns bytes used */
    const char *p = s; o->n = 0; if (o->p) o->p[0] = 0;
    while (p < e) {
        unsigned char c = (unsigned char)*p;
        if (wb_isdigit(c) || (c | 32) >= 'a' && (c | 32) <= 'z' || c == '-' || c == '_' || c >= 0x80) { sb_ch(o, c); p++; }
        else if (c == '\\' && p + 1 < e) {
            p++; unsigned v = 0; int k = 0;
            for (; k < 6 && p < e; k++, p++) { int d = wb_tolower((unsigned char)*p); if (d >= '0' && d <= '9') v = v * 16 + (unsigned)(d - '0'); else if (d >= 'a' && d <= 'f') v = v * 16 + (unsigned)(d - 'a' + 10); else break; }
            if (k) { if (p < e && SP(*p)) p++; if (v && v < 128) sb_ch(o, (int)v); else { char t[16], u[8]; int m = snprintf(t, sizeof t, "&#%u;", v); size_t w = ent_decode(t, (size_t)m, u); sb_add(o, u, w); } } else sb_ch(o, *p++);
        } else break;
    }
    return (size_t)(p - s);
}
static const char *close_par(const char *p, const char *e) {	/* p after '(' -> the matching ')' */
    int d = 1; char q = 0;
    for (; p < e; p++) { if (q) { if (*p == '\\') p++; else if (*p == q) q = 0; } else if (*p == '\\') p++; else if (*p == '"' || *p == '\'') q = *p; else if (*p == '(') d++; else if (*p == ')' && !--d) return p; }
    return e;
}
static void nth(const char *s, const char *e, int *a, int *b) {
    char t[32]; size_t k = 0; for (; s < e && k < 31; s++) if (!SP(*s)) t[k++] = (char)wb_tolower((unsigned char)*s); t[k] = 0;
    if (!strcmp(t, "odd")) { *a = 2; *b = 1; return; } if (!strcmp(t, "even")) { *a = 2; *b = 0; return; }
    char *n = 0; for (char *p = t; *p; p++) if (*p == 'n') { n = p; break; }
    if (!n) { *a = 0; *b = atoi(t[0] == '+' ? t + 1 : t); return; }
    *n = 0; *a = !t[0] || !strcmp(t, "+") ? 1 : !strcmp(t, "-") ? -1 : atoi(t[0] == '+' ? t + 1 : t); *b = n[1] ? atoi(n[1] == '+' ? n + 2 : n + 1) : 0;
}
static uint32_t max_spec(const sel *s) { uint32_t m = 0; for (; s; s = s->next) if (s->spec > m) m = s->spec; return m; }
static void simple_free(simple *s) { while (s) { simple *x = s->next; free(s->val); sel_free(s->sub); free(s); s = x; } }
static void comp_free(comp *c) { while (c) { comp *x = c->left; simple_free(c->s); free(c); c = x; } }
void sel_free(sel *s) { while (s) { sel *x = s->next; comp_free(s->c); free(s); s = x; } }

static comp *parse_complex(const char **pp, const char *e, uint32_t *spec, int *bad) {
    const char *p = *pp; comp *cur = 0; char comb = 0; sbuf id = {0}; *spec = 0; *bad = 0;
    for (;;) {
        int sp = 0; while (p < e && SP(*p)) { p++; sp = 1; }
        if (p >= e || *p == ',') break;
        if (*p == '>' || *p == '+' || *p == '~') { comb = *p++; if (!cur) { cur = calloc(1, sizeof *cur); simple *x = calloc(1, sizeof *x); x->k = S_SCOPE; cur->s = x; } continue; }
        if (cur && !comb) { if (!sp) { *bad = 1; break; } comb = ' '; }
        comp *c = calloc(1, sizeof *c); c->left = cur; c->comb = comb; comb = 0; cur = c; simple **t = &c->s;
        const char *st = p;
        while (p < e && !SP(*p) && *p != ',' && *p != '>' && *p != '+' && *p != '~') {
            simple *x = calloc(1, sizeof *x);
            if (*p == '*') { p++; if (p < e && *p == '|') p++; free(x); st = p; continue; }
            if (*p == '#') { p++; p += ident(p, e, &id); x->k = S_ID; x->val = strdup(id.p ? id.p : ""); *spec += 0x10000; }
            else if (*p == '.') { p++; p += ident(p, e, &id); x->k = S_CLASS; x->val = strdup(id.p ? id.p : ""); x->b = (int)strlen(x->val); x->a = (int)str_hash(x->val, (size_t)x->b); *spec += 0x100; }
            else if (*p == '[') {
                p++; while (p < e && SP(*p)) p++;
                p += ident(p, e, &id); if (p < e && *p == '|' && p + 1 < e && p[1] != '=') { p++; p += ident(p, e, &id); }
                x->k = S_ATTR; x->name = intern_lc(id.p ? id.p : "", id.n); *spec += 0x100;
                while (p < e && SP(*p)) p++;
                if (p < e && *p != ']') {
                    if (*p != '=') { x->op = *p++; } else x->op = '=';
                    if (p < e && *p == '=') p++;
                    while (p < e && SP(*p)) p++;
                    if (p < e && (*p == '"' || *p == '\'')) { char q = *p++; id.n = 0; if (id.p) id.p[0] = 0; while (p < e && *p != q) { if (*p == '\\' && p + 1 < e) p++; sb_ch(&id, *p++); } if (p < e) p++; } else p += ident(p, e, &id);
                    x->val = strdup(id.n ? id.p : ""); while (p < e && SP(*p)) p++;
                    if (p < e && (*p | 32) == 'i') { x->ci = 1; p++; }
                }
                while (p < e && *p != ']') p++; if (p < e) p++;
            } else if (*p == ':') {
                int el = p + 1 < e && p[1] == ':'; p += el ? 2 : 1; size_t k = ident(p, e, &id); p += k; const char *n = id.p ? id.p : "";
                const char *as = 0, *ae = 0; if (p < e && *p == '(') { as = p + 1; ae = close_par(as, e); p = ae < e ? ae + 1 : e; }
                *spec += el ? 1 : 0x100;
                #define IS(x) (!strcmp(n, x))
                if (el && IS("slotted") && as) { x->k = S_SLOTTED; x->sub = sel_parse(as, (size_t)(ae - as)); }
                else if (IS("before")) x->k = S_BEFORE; else if (IS("after")) x->k = S_AFTER; else if (el || IS("first-letter") || IS("first-line")) x->k = S_NEVER;
                else if (IS("not") && as) { x->k = S_NOT; x->sub = sel_parse(as, (size_t)(ae - as)); *spec += max_spec(x->sub) - 0x100; }
                else if ((IS("is") || IS("matches") || IS("any") || IS("-webkit-any") || IS("where")) && as) { x->k = S_IS; x->sub = sel_parse(as, (size_t)(ae - as)); *spec -= 0x100; if (!IS("where")) *spec += max_spec(x->sub); }
                else if (IS("has") && as) { x->k = S_HAS; x->sub = sel_parse(as, (size_t)(ae - as)); *spec += max_spec(x->sub) - 0x100; }
                else if (IS("first-child")) { x->k = S_NTH; x->b = 1; } else if (IS("last-child")) { x->k = S_NTHLAST; x->b = 1; }
                else if (IS("first-of-type")) { x->k = S_NTHTYPE; x->b = 1; } else if (IS("last-of-type")) { x->k = S_NTHLASTTYPE; x->b = 1; }
                else if (IS("only-child")) x->k = S_ONLY; else if (IS("only-of-type")) x->k = S_ONLYTYPE;
                else if (as && (IS("nth-child") || IS("nth-last-child") || IS("nth-of-type") || IS("nth-last-of-type"))) { x->k = IS("nth-child") ? S_NTH : IS("nth-last-child") ? S_NTHLAST : IS("nth-of-type") ? S_NTHTYPE : S_NTHLASTTYPE; nth(as, ae, &x->a, &x->b); }
                else if (IS("empty")) x->k = S_EMPTY; else if (IS("root")) x->k = S_ROOT; else if (IS("checked")) x->k = S_CHECKED;
                else if (IS("disabled")) x->k = S_DISABLED; else if (IS("enabled")) x->k = S_ENABLED; else if (IS("link") || IS("any-link")) x->k = S_LINK;
                else if (IS("host")) { x->k = S_HOST; if (as) x->sub = sel_parse(as, (size_t)(ae - as)); } else if (IS("host-context")) x->k = S_NEVER; else if (IS("scope")) x->k = S_SCOPE;
                else if (IS("defined")) x->k = S_DEFINED;
                else x->k = S_NEVER;
            } else { size_t k = ident(p, e, &id); if (!k) { *bad = 1; free(x); break; } p += k; if (p < e && *p == '|') { p++; free(x); continue; } x->k = S_TAG; x->name = intern_lc(id.p, id.n); *spec += 1; }
            *t = x; t = &x->next;
        }
        (void)st; if (*bad) break;
    }
    *pp = p; free(id.p); if (!cur || comb) *bad = 1; return cur;
}
sel *sel_parse(const char *s, size_t n) {
    const char *p = s, *e = s + n; sel *h = 0, **t = &h;
    while (p < e) {
        uint32_t sp; int bad; comp *c = parse_complex(&p, e, &sp, &bad);
        if (bad) { comp_free(c); int d = 0; while (p < e && (*p != ',' || d)) { if (*p == '(' || *p == '[') d++; else if ((*p == ')' || *p == ']') && d) d--; p++; } }
        else { sel *x = calloc(1, sizeof *x); x->c = c; x->spec = sp; *t = x; t = &x->next; }
        if (p < e && *p == ',') p++;
    }
    return h;
}
static node *el_prev(const node *n) { node *k = n->prev; while (k && k->type != N_ELEMENT) k = k->prev; return k; }
static node *el_next(const node *n) { node *k = n->next; while (k && k->type != N_ELEMENT) k = k->next; return k; }
static int idx(const node *n, int last, int type) { int i = 1; for (const node *k = last ? el_next(n) : el_prev(n); k; k = last ? el_next(k) : el_prev(k)) if (!type || k->tag == n->tag) i++; return i; }
static int nth_ok(int a, int b, int i) { if (!a) return i == b; int d = i - b; return d % a == 0 && d / a >= 0; }
static int lc_eq(const char *a, const char *b, size_t n) { for (size_t i = 0; i < n; i++) if (wb_tolower((unsigned char)a[i]) != wb_tolower((unsigned char)b[i])) return 0; return 1; }
static const node *scope_el;	/* what :scope is, inside @scope */
static int match_simple(const simple *s, const node *n, const node *scope) {
    switch (s->k) {
    case S_TAG: return n->tag == s->name;
    case S_ID: { const char *v = attr_get(n, T("id")); return v && !strcmp(v, s->val); }
    case S_CLASS: return has_class_h(n, s->val, (size_t)s->b, (uint32_t)s->a);
    case S_ATTR: {
        const char *v = attr_get(n, s->name); if (!v) return 0; if (!s->op) return 1;
        size_t vl = strlen(v), l = strlen(s->val);
        #define EQ(a, b, n) (s->ci ? lc_eq(a, b, n) : !memcmp(a, b, n))
        switch (s->op) {
        case '=': return vl == l && EQ(v, s->val, l);
        case '^': return l && vl >= l && EQ(v, s->val, l);
        case '$': return l && vl >= l && EQ(v + vl - l, s->val, l);
        case '*': if (!l) return 0; for (size_t i = 0; i + l <= vl; i++) if (EQ(v + i, s->val, l)) return 1; return 0;
        case '|': return vl >= l && EQ(v, s->val, l) && (vl == l || v[l] == '-');
        case '~': while (*v) { while (SP(*v)) v++; const char *e = v; while (*e && !SP(*e)) e++; if (l && (size_t)(e - v) == l && EQ(v, s->val, l)) return 1; v = e; } return 0;
        } return 0; }
    case S_NOT: return !s->sub || !sel_match(s->sub, n, scope, 0);
    case S_IS: return s->sub && sel_match(s->sub, n, scope, 0);
    case S_HAS: for (node *k = n->first; k; k = node_next(k, n)) if (k->type == N_ELEMENT && s->sub && sel_match(s->sub, k, n, 0)) return 1; return 0;
    case S_NTH: return nth_ok(s->a, s->b, idx(n, 0, 0)); case S_NTHLAST: return nth_ok(s->a, s->b, idx(n, 1, 0));
    case S_NTHTYPE: return nth_ok(s->a, s->b, idx(n, 0, 1)); case S_NTHLASTTYPE: return nth_ok(s->a, s->b, idx(n, 1, 1));
    case S_ONLY: return !el_prev(n) && !el_next(n); case S_ONLYTYPE: return idx(n, 0, 1) == 1 && idx(n, 1, 1) == 1;
    case S_EMPTY: for (node *k = n->first; k; k = k->next) if (k->type == N_ELEMENT || (k->type == N_TEXT && k->text && k->text[0])) return 0; return 1;
    case S_ROOT: return n->parent && n->parent->type == N_DOC;
    case S_CHECKED: return attr_get(n, T("checked")) || attr_get(n, T("selected"));
    case S_DISABLED: return attr_get(n, T("disabled")) != 0; case S_ENABLED: return !attr_get(n, T("disabled")) && (n->tag == T("input") || n->tag == T("button") || n->tag == T("select") || n->tag == T("textarea"));
    case S_DEFINED: return is_defined(n);
    case S_LINK: return n->tag == T("a") && attr_get(n, T("href"));
    case S_HOST: return scope && n->content == scope && (!s->sub || sel_match(s->sub, n, 0, 0));
    case S_SCOPE: if (scope_el) return n == scope_el; return scope ? n == scope : n->parent && n->parent->type == N_DOC;
    case S_SLOTTED: return 0; case S_BEFORE: case S_AFTER: return pe_on;
    }
    return 0;
}
static int match_comp(const comp *c, const node *n, const node *scope) {
    for (const simple *s = c->s; s; s = s->next) if (!match_simple(s, n, scope)) return 0;
    if (!c->left) return 1;
    const node *k;
    switch (c->comb) {
    case '>': k = n->parent; if (k && k->type == N_FRAGMENT && k->is_shadow) k = k->js; return k && k->type == N_ELEMENT && match_comp(c->left, k, scope);
    case '+': k = el_prev(n); return k && match_comp(c->left, k, scope);
    case '~': for (k = el_prev(n); k; k = el_prev(k)) if (match_comp(c->left, k, scope)) return 1; return 0;
    default: for (k = n->parent; k; k = k->parent) if (k->type == N_ELEMENT && match_comp(c->left, k, scope)) return 1; return 0;
    }
}
int sel_match(const sel *s, const node *n, const node *scope, uint32_t *spec) {
    int hit = 0; for (; s; s = s->next) if ((!hit || (spec && s->spec > *spec)) && match_comp(s->c, n, scope)) { hit = 1; if (!spec) return 1; *spec = s->spec; } return hit;
}

/* ================================================================== sheets */
typedef struct decl { struct decl *next; short p; char imp; const char *var, *val; } decl;	/* p -1: custom property var */
typedef struct rule { sel s; decl *d; const node *scope; uint32_t order; struct rule *hnext; uint64_t need; short pe, layer; const struct cq *cq; } rule;	/* need: the own bits its ancestors must have */	/* one complex selector per rule */
#define NB 1024
struct css { struct ffdef *ff; rule *b[NB]; rule *any; rule *pb[NB], *pany; int npe;	/* p..: rules for ::before / ::after */ struct { const char *name; short up, rank; } *ly; int nly, cly, layer, lydirty;	/* cascade layers; 0: none */ uint32_t order; char *arena; size_t an, ac; struct vent { const char *name, *val; int depth; } *vars; int nv, cv, depth; decl **dl; int ndl, cdl; struct cq *cq, *cqall;	/* the @container one is in; all of them */ struct { const node *n; int depth; const char *name; } *ct; int nct, cct; struct { const char *name, *val; int noinh; } *pi; int npi, cpi;	/* @property */ int rvl;	/* "revert-layer" is used */ };
css *css_new(void) { return calloc(1, sizeof(css)); }
static char *sdup(css *c, const char *s, size_t n) {	/* strings live as long as the css (blocks chained at the front) */
    if (c->an + n + 1 > c->ac) { size_t z = n + 1 > 65000 ? n + 1 : 65000; char *b = malloc(z + sizeof(char *)); *(char **)b = c->arena; c->arena = b; c->an = 0; c->ac = z; }
    char *p = c->arena + sizeof(char *) + c->an; memcpy(p, s, n); p[n] = 0; c->an += n + 1; return p;
}
static struct cq *cq_next(struct cq *q);
void css_free(css *c) {
    for (int i = 0; i <= NB; i++) for (rule *r = i < NB ? c->b[i] : c->any, *x; r; r = x) { x = r->hnext; comp_free(r->s.c); free(r); }
    for (int i = 0; i <= NB; i++) for (rule *r = i < NB ? c->pb[i] : c->pany, *x; r; r = x) { x = r->hnext; comp_free(r->s.c); free(r); }
    for (int i = 0; i < c->ndl; i++) for (decl *d = c->dl[i], *x; d; d = x) { x = d->next; free(d); }
    while (c->arena) { char *x = *(char **)c->arena; free(c->arena); c->arena = x; }
    free(c->vars); free(c->dl); free(c->ly); for (struct cq *q = c->cqall, *x; q; q = x) { x = cq_next(q); free(q); } free(c->ct); free(c->pi); free(c);
}
static const struct { const char *n; short p; } props[] = {
    {"display", P_DISPLAY}, {"color", P_COLOR}, {"background-color", P_BGCOLOR}, {"font-size", P_FONTSIZE}, {"font-weight", P_FONTWEIGHT}, {"font-style", P_FONTSTYLE},
    {"font-family", P_FONTFAMILY}, {"text-align", P_TEXTALIGN}, {"text-decoration", P_TEXTDECO}, {"text-decoration-line", P_TEXTDECO}, {"text-transform", P_TEXTTRANSFORM},
    {"white-space", P_WHITESPACE}, {"vertical-align", P_VALIGN}, {"width", P_WIDTH}, {"max-width", P_MAXWIDTH}, {"inline-size", P_WIDTH}, {"max-inline-size", P_MAXWIDTH}, {"height", P_HEIGHT},
    {"margin-top", P_MT}, {"margin-right", P_MR}, {"margin-bottom", P_MB}, {"margin-left", P_ML}, {"margin-block-start", P_MT}, {"margin-block-end", P_MB}, {"margin-inline-start", P_ML}, {"margin-inline-end", P_MR},
    {"padding-top", P_PT}, {"padding-right", P_PR}, {"padding-bottom", P_PB}, {"padding-left", P_PL}, {"padding-block-start", P_PT}, {"padding-block-end", P_PB}, {"padding-inline-start", P_PL}, {"padding-inline-end", P_PR},
    {"border-top", P_BT}, {"border-right", P_BR}, {"border-bottom", P_BB}, {"border-left", P_BL}, {"float", P_FLOAT}, {"clear", P_CLEAR}, {"position", P_POSITION}, {"left", P_LEFT}, {"top", P_TOP},
    {"visibility", P_VISIBILITY}, {"opacity", P_OPACITY}, {"overflow", P_OVERFLOW}, {"overflow-x", P_OVERFLOW}, {"clip", P_CLIP}, {"clip-path", P_CLIP}, {"list-style-type", P_LISTSTYLE}, {"list-style", P_LISTSTYLE},
    {"flex-direction", P_FLEXDIR}, {"flex-flow", P_FLEXDIR}, {"flex-wrap", P_FLEXWRAP}, {"grid-template-columns", P_GRIDCOLS}, {"flex", P_FLEX}, {"grid-column", P_GRIDCOL}, {"order", P_ORDER}, {"content-visibility", P_CONTENTVIS},
    {"background-image", P_BGIMAGE}, {"transform", P_TRANSFORM}, {"translate", P_TRANSFORM}, {"scale", P_SCALE}, {"transform-origin", P_TORIGIN}, {"right", P_RIGHT}, {"max-height", P_MAXHEIGHT}, {"max-block-size", P_MAXHEIGHT}, {"grid-area", P_GRIDAREA}, {"grid-template-areas", P_AREAS},
    {"border-top-width", P_BTW}, {"border-right-width", P_BRW}, {"border-bottom-width", P_BBW}, {"border-left-width", P_BLW}, {"border-top-style", P_BTS}, {"border-right-style", P_BRS}, {"border-bottom-style", P_BBS}, {"border-left-style", P_BLS},
    {"border-top-color", P_BTC}, {"border-right-color", P_BRC}, {"border-bottom-color", P_BBC}, {"border-left-color", P_BLC}, {"border-block-start", P_BT}, {"border-block-end", P_BB}, {"border-inline-start", P_BL}, {"border-inline-end", P_BR},
    {"border-top-left-radius", P_RTL}, {"border-top-right-radius", P_RTR}, {"border-bottom-right-radius", P_RBR}, {"border-bottom-left-radius", P_RBL}, {"border-start-start-radius", P_RTL}, {"border-start-end-radius", P_RTR}, {"border-end-end-radius", P_RBR}, {"border-end-start-radius", P_RBL},
    {"min-width", P_MINW}, {"min-inline-size", P_MINW}, {"min-height", P_MINH}, {"min-block-size", P_MINH}, {"block-size", P_HEIGHT}, {"line-height", P_LH}, {"justify-content", P_JC}, {"align-items", P_AI}, {"align-self", P_AS}, {"justify-items", P_JI}, {"justify-self", P_JS}, {"align-content", P_AC},
    {"column-count", P_COLCOUNT}, {"-webkit-column-count", P_COLCOUNT}, {"column-width", P_COLWIDTH}, {"-webkit-column-width", P_COLWIDTH}, {"row-gap", P_ROWGAP}, {"grid-row-gap", P_ROWGAP}, {"column-gap", P_COLGAP}, {"grid-column-gap", P_COLGAP}, {"flex-grow", P_GROW}, {"flex-shrink", P_SHRINK}, {"flex-basis", P_BASIS}, {"box-sizing", P_BOXSIZING}, {"bottom", P_BOTTOM}, {"z-index", P_ZINDEX}, {"object-fit", P_OBJFIT},
    {"inset-inline-start", P_LEFT}, {"inset-inline-end", P_RIGHT}, {"inset-block-start", P_TOP}, {"inset-block-end", P_BOTTOM}, {"background-size", P_BGSIZE}, {"background-position", P_BGPOS}, {"background-repeat", P_BGREPEAT}, {"grid-template-rows", P_GRIDROWS}, {"grid-row", P_GRIDROW}, {"grid-auto-flow", P_AUTOFLOW}, {"grid-auto-rows", P_AUTOROWS},
    {"aspect-ratio", P_ASPECT}, {"letter-spacing", P_LETTERSP}, {"-webkit-line-clamp", P_CLAMP}, {"line-clamp", P_CLAMP}, {"text-overflow", P_TEXTOVER}, {"word-break", P_WORDBREAK}, {"overflow-wrap", P_OWRAP}, {"word-wrap", P_OWRAP}, {"overflow-y", P_OVERFLOWY}, {"border-collapse", P_BORDERCOLLAPSE}, {"border-spacing", P_BORDERSPACING}, {"fill", P_FILL}, {"stroke", P_STROKE}, {"stroke-width", P_STROKEW}, {"content", P_CONTENT}, {"mask-image", P_MASK}, {"-webkit-mask-image", P_MASK}, {"mask", P_MASK}, {"-webkit-mask", P_MASK}, {"mask-size", P_MASKSIZE}, {"-webkit-mask-size", P_MASKSIZE},
    {"border-start-start-radius", P_RTL}, {"border-start-end-radius", P_RTR}, {"border-end-end-radius", P_RBR}, {"border-end-start-radius", P_RBL}, {"inset-block-start", P_TOP}, {"inset-block-end", P_BOTTOM}, {"inline-size", P_WIDTH}, {"block-size", P_HEIGHT}, {"max-inline-size", P_MAXWIDTH}, {"min-inline-size", P_MINW}, {"min-block-size", P_MINH},
    {"all", P_ALLP}, {"container", P_CTYPE}, {"container-type", P_CTYPE}, {"container-name", P_CNAME}, {"text-indent", P_TINDENT}, {"background-clip", P_BGCLIP}, {"-webkit-background-clip", P_BGCLIP}, {"-webkit-text-fill-color", P_TFILL}, {"table-layout", P_TLAYOUT}, {"grid-auto-columns", P_AUTOCOLS},
    {"background-position-x", P_BGPX}, {"background-position-y", P_BGPY}, {"box-shadow", P_SHADOW}, {"-webkit-box-shadow", P_SHADOW}, {"grid-column-start", P_GCS}, {"grid-column-end", P_GCE}, {"grid-row-start", P_GRS}, {"grid-row-end", P_GRE},
    {"border-inline-start-width", P_BLW}, {"border-inline-end-width", P_BRW}, {"border-block-start-width", P_BTW}, {"border-block-end-width", P_BBW}, {"border-inline-start-style", P_BLS}, {"border-inline-end-style", P_BRS}, {"border-block-start-style", P_BTS}, {"border-block-end-style", P_BBS},
    {"border-inline-start-color", P_BLC}, {"border-inline-end-color", P_BRC}, {"border-block-start-color", P_BTC}, {"border-block-end-color", P_BBC}, {0, 0} };
static decl *mk(decl **t, int p, int imp, const char *v) { decl *d = calloc(1, sizeof *d); d->p = (short)p; d->imp = (char)imp; d->val = v; *t = d; return d; }
static int is_box(const char *n, size_t l, const char *w) { return strlen(w) == l && !memcmp(n, w, l); }
static int bad_value(const char *nm, const char *v, size_t l) {
    if (l > 2 && v[l - 2] == '\\' && (v[l - 1] == '9' || v[l - 1] == '0')) return 1; if (v[0] == '-' && ((v[1] | 32) >= 'a' && (v[1] | 32) <= 'z') && strncmp(v, "-webkit-", 8) && strncmp(v, "-apple-", 7) && strncmp(nm, "font", 4)) return 1;
    static const char *const sz[] = {"width", "height", "min-width", "max-width", "min-height", "max-height", "font-size", "top", "left", "right", "bottom", "letter-spacing", "margin-top", "margin-right", "margin-bottom", "margin-left", "padding-top", "padding-right", "padding-bottom", "padding-left", 0};
    for (int i = 0; sz[i]; i++) if (!strcmp(sz[i], nm)) { const char *p = v; int nz = 0; if (*p == '-' || *p == '+') p++; while (wb_isdigit((unsigned char)*p) || *p == '.') { if (*p > '0') nz = 1; p++; } return nz && !*p; } return 0;	/* a bare number is no length */
}
static decl *parse_decls(css *c, const char *p, const char *e) {
    decl *h = 0, **t = &h;
    while (p < e) {
        while (p < e && (SP(*p) || *p == ';')) p++;
        const char *ns = p; while (p < e && *p != ':' && *p != ';' && *p != '{') p++;
        if (p >= e || *p != ':') { if (p < e) p++; continue; }
        const char *ne = p; while (ne > ns && SP(ne[-1])) ne--;
        const char *vs = ++p; int d = 0; char q = 0;
        for (; p < e; p++) { if (q) { if (*p == '\\') p++; else if (*p == q) q = 0; } else if (*p == '\\') p++; else if (*p == '"' || *p == '\'') q = *p; else if (*p == '(' || *p == '{' || *p == '[') d++; else if ((*p == ')' || *p == '}' || *p == ']') && d) d--; else if (*p == ';' && !d) break; }
        const char *ve = p < e ? p : e; while (vs < ve && SP(*vs)) vs++; while (ve > vs && SP(ve[-1])) ve--;
        int imp = 0; if (ve - vs > 10 && lc_eq(ve - 9, "important", 9)) { const char *x = ve - 9; while (x > vs && SP(x[-1])) x--; if (x > vs && x[-1] == '!') { imp = 1; ve = x - 1; while (ve > vs && SP(ve[-1])) ve--; } }
        size_t nl = (size_t)(ne - ns), vl = (size_t)(ve - vs); if ((!vl && !(nl > 2 && ns[0] == '-' && ns[1] == '-')) || vl > 6000) continue;
        if (nl > 2 && ns[0] == '-' && ns[1] == '-') { decl *x = mk(t, -1, imp, sdup(c, vs, vl)); x->var = intern(ns, nl); t = &x->next; continue; }
        char nm[40]; if (nl > 39) continue; for (size_t i = 0; i < nl; i++) nm[i] = (char)wb_tolower((unsigned char)ns[i]); nm[nl] = 0;
        int side[4] = {0}, base = -1;
        if (is_box(nm, nl, "margin")) base = P_MT; else if (is_box(nm, nl, "padding")) base = P_PT; else if (is_box(nm, nl, "border-width")) base = P_BTW; else if (is_box(nm, nl, "border-style")) base = P_BTS; else if (is_box(nm, nl, "border-color")) base = P_BTC; else if (is_box(nm, nl, "border-radius")) base = P_RTL; else if (is_box(nm, nl, "inset")) base = -2;
        if (base >= 0 || base == -2) {	/* 1-4 values */
            static const int ins[4] = {P_TOP, P_RIGHT, P_BOTTOM, P_LEFT};
            const char *w[4]; size_t wl[4]; int k = 0; const char *x = vs;
            while (x < ve && k < 4) { while (x < ve && SP(*x)) x++; if (x < ve && *x == '/') break; const char *s = x; int dd = 0; while (x < ve && (dd || !SP(*x))) { if (*x == '(') dd++; if (*x == ')') dd--; x++; } if (x > s) { w[k] = s; wl[k++] = (size_t)(x - s); } }
            if (!k) continue; static const char map[5][4] = {{0}, {0,0,0,0}, {0,1,0,1}, {0,1,2,1}, {0,1,2,3}};
            for (int i = 0; i < 4; i++) t = &mk(t, base == -2 ? ins[i] : base + i, imp, sdup(c, w[(int)map[k][i]], wl[(int)map[k][i]]))->next;
            continue;
        }
        (void)side; const char *v = sdup(c, vs, vl);
        if (vl == 12 && !strcmp(v, "revert-layer")) c->rvl = 1; if (bad_value(nm, v, vl)) continue;	/* other browsers' values and mistakes: the line before stands */
        if (!strcmp(nm, "columns") || !strcmp(nm, "-webkit-columns")) { const char *x = v; while (*x) { while (SP(*x)) x++; const char *s = x; while (*x && !SP(*x)) x++; if (x == s) break; const char *w = sdup(c, s, (size_t)(x - s)), *q = w; while (wb_isdigit((unsigned char)*q)) q++; if (!strcmp(w, "auto")) continue; t = &mk(t, *q ? P_COLWIDTH : P_COLCOUNT, imp, w)->next; } continue; }
        { static const struct { const char *n; short a, b; } two[] = { {"inset-inline", P_LEFT, P_RIGHT}, {"inset-block", P_TOP, P_BOTTOM}, {"border-inline-width", P_BLW, P_BRW}, {"border-block-width", P_BTW, P_BBW}, {"border-inline-style", P_BLS, P_BRS}, {"border-block-style", P_BTS, P_BBS}, {"border-inline-color", P_BLC, P_BRC}, {"border-block-color", P_BTC, P_BBC}, {"border-inline", P_BL, P_BR}, {"border-block", P_BT, P_BB}, {0, 0, 0} }; int hit = 0;
            for (int i = 0; two[i].n; i++) if (!strcmp(two[i].n, nm)) { hit = 1; if (i >= 8) { t = &mk(t, two[i].a, imp, v)->next; t = &mk(t, two[i].b, imp, v)->next; break; } const char *b = v; int dd = 0; while (*b && (dd || !SP(*b))) { if (*b == '(') dd++; if (*b == ')') dd--; b++; } const char *s2 = *b ? b + 1 : v, *s1 = *b ? sdup(c, v, (size_t)(b - v)) : v; t = &mk(t, two[i].a, imp, s1)->next; t = &mk(t, two[i].b, imp, s2)->next; break; } if (hit) continue; }
        if (!strcmp(nm, "margin-block") || !strcmp(nm, "margin-inline") || !strcmp(nm, "padding-block") || !strcmp(nm, "padding-inline")) {
            const char *b = v; int dd = 0; while (*b && (dd || !SP(*b))) { if (*b == '(') dd++; if (*b == ')') dd--; b++; } const char *s2 = *b ? b + 1 : v; const char *s1 = sdup(c, v, (size_t)(b - v)); int pb = nm[0] == 'm' ? P_MT : P_PT, in = nm[nl - 1] == 'e';
            t = &mk(t, pb + (in ? 3 : 0), imp, s1)->next; t = &mk(t, pb + (in ? 1 : 2), imp, s2)->next; continue; }
        if (!strcmp(nm, "gap") || !strcmp(nm, "grid-gap") || !strcmp(nm, "place-items") || !strcmp(nm, "place-content") || !strcmp(nm, "place-self")) {	/* rows [columns] */
            const char *b = v; int dd = 0; while (*b && (dd || !SP(*b))) { if (*b == '(') dd++; if (*b == ')') dd--; b++; } const char *s2 = *b ? b + 1 : v, *s1 = *b ? sdup(c, v, (size_t)(b - v)) : v; int g = strstr(nm, "gap") != 0, it = nm[6] == 'i', co = nm[6] == 'c';
            t = &mk(t, g ? P_ROWGAP : it ? P_AI : co ? P_AC : P_AS, imp, s1)->next; t = &mk(t, g ? P_COLGAP : it ? P_JI : co ? P_JC : P_JS, imp, s2)->next; continue; }
        if ((!strcmp(nm, "text-wrap") || !strcmp(nm, "text-wrap-mode"))) { if (!strcmp(v, "nowrap")) t = &mk(t, P_WHITESPACE, imp, v)->next; continue; }
        if (!strcmp(nm, "flex-flow") && strstr(v, "wrap")) t = &mk(t, P_FLEXWRAP, imp, strstr(v, "nowrap") ? "nowrap" : "wrap")->next;
        if (!strcmp(nm, "background-image")) t = &mk(t, P_BG, imp, v)->next;
        if (!strcmp(nm, "overflow")) { const char *b = v; while (*b && !SP(*b)) b++; t = &mk(t, P_OVERFLOWY, imp, *b ? b + 1 : v)->next; }
        if (!strcmp(nm, "grid-template") || !strcmp(nm, "grid")) {	/* rows / columns, or "area strings" [sizes] / columns */
            const char *sl = 0; int dd = 0; char qq = 0; for (const char *x = v; *x; x++) { if (qq) { if (*x == qq) qq = 0; } else if (*x == '"' || *x == '\'') qq = *x; else if (*x == '(') dd++; else if (*x == ')') dd--; else if (*x == '/' && !dd) sl = x; }
            if (sl) { const char *z = sl + 1; while (SP(*z)) z++; t = &mk(t, P_GRIDCOLS, imp, z)->next; } if (strchr(v, '"') || strchr(v, '\'')) t = &mk(t, P_AREAS, imp, sl ? sdup(c, v, (size_t)(sl - v)) : v)->next; else if (sl) t = &mk(t, P_GRIDROWS, imp, sdup(c, v, (size_t)(sl - v)))->next; continue; }
        if (!strcmp(nm, "border")) { for (int i = 0; i < 4; i++) t = &mk(t, P_BT + i, imp, v)->next; continue; }
        if (!strcmp(nm, "background")) { t = &mk(t, P_BGCOLOR, imp, v)->next; t = &mk(t, P_BG, imp, v)->next; t = &mk(t, P_BGSIZE, imp, "initial")->next; t = &mk(t, P_BGPOS, imp, "initial")->next; t = &mk(t, P_BGREPEAT, imp, "initial")->next; t = &mk(t, P_BGCLIP, imp, "initial")->next; t = &mk(t, P_BGPX, imp, "initial")->next; t = &mk(t, P_BGPY, imp, "initial")->next; continue; }
        if (!strcmp(nm, "font") && strstr(v, "var(")) { t = &mk(t, P_FONT, imp, v)->next; continue; }	/* known once the variable is */
        if (!strcmp(nm, "font") && (!strcmp(v, "inherit") || !strcmp(v, "unset") || !strcmp(v, "initial"))) { static const short fp[] = {P_FONTSIZE, P_FONTWEIGHT, P_FONTSTYLE, P_FONTFAMILY, P_LH}; for (int i = 0; i < 5; i++) t = &mk(t, fp[i], imp, v)->next; continue; }
        if (!strcmp(nm, "font")) {	/* [style weight stretch] size[/line] family */
            const char *x = v, *wt = "400", *st = "normal", *sz = 0, *lh = "normal", *fam = 0; while (*x) { while (SP(*x)) x++; if (!*x) break; const char *s = x; int dd = 0; while (*x && (dd || (!SP(*x) && *x != '/'))) { if (*x == '(') dd++; if (*x == ')') dd--; x++; } const char *w = sdup(c, s, (size_t)(x - s)); const char *q = w; while (wb_isdigit((unsigned char)*q)) q++;
                if (!strcmp(w, "bold") || !strcmp(w, "bolder") || !strcmp(w, "lighter") || (!*q && q > w)) wt = w; else if (!strcmp(w, "italic") || !strcmp(w, "oblique")) st = "italic"; else if (wb_isdigit((unsigned char)*w) || *w == '.' || !strncmp(w, "calc(", 5) || !strncmp(w, "clamp(", 6) || !strncmp(w, "min(", 4) || !strncmp(w, "max(", 4) || !strcmp(w, "small") || !strcmp(w, "medium") || !strcmp(w, "large") || !strcmp(w, "larger") || !strcmp(w, "smaller") || !strncmp(w, "x-", 2) || !strncmp(w, "xx-", 3)) {
                    sz = w; while (SP(*x)) x++; if (*x == '/') { x++; while (SP(*x)) x++; s = x; dd = 0; while (*x && (dd || !SP(*x))) { if (*x == '(') dd++; if (*x == ')') dd--; x++; } lh = sdup(c, s, (size_t)(x - s)); } while (SP(*x)) x++; if (*x) fam = x; break; } else if (*x == '/') x++; }
            if (!sz || !fam) continue; t = &mk(t, P_FONTWEIGHT, imp, wt)->next; t = &mk(t, P_FONTSTYLE, imp, st)->next; t = &mk(t, P_FONTSIZE, imp, sz)->next; t = &mk(t, P_LH, imp, lh)->next; t = &mk(t, P_FONTFAMILY, imp, fam)->next;
            continue; }
        for (int i = 0; props[i].n; i++) if (!strcmp(props[i].n, nm)) { t = &mk(t, props[i].p, imp, v)->next; break; }
    }
    return h;
}
static double len_px(const char *v) { int ok; double r = css_rem; css_rem = 16; double x = css_px(v, 16, css_vw, &ok); css_rem = r; return ok ? x : 0; }
/* conditions of @media (0), @supports (1) and @container (2). W, H: the window or the container */
static const char *close_par(const char *p, const char *e);
static double cond_num(const char *v, double W) { double z = len_px(v); if (z == 0 && strchr(v, '%')) z = W; return z; }
static int feature(const char *s, const char *e, int kind, double W, double H) {
    char f[260]; size_t n = 0; while (s < e && SP(*s)) s++; while (e > s && SP(e[-1])) e--; for (; s < e && n < 259; s++) f[n++] = (char)wb_tolower((unsigned char)*s); f[n] = 0;
    if (kind == 1) { static const char *const no[] = {"-moz-", "-ms-", "-o-", "touch-callout", "subgrid", "masonry", "grid-lanes", "timeline", "animation-range", "view-transition", "anchor", "position-area", "inset-area", "position-try", "field-sizing", "interpolate-size", "apple-system-body", "-webkit-hyphens", "paint(", "text-box", "corner-shape", "calc-size", "backdrop-filter", "font-tech", "font-format", "container-type:scroll", "scroll-state", "overflow:overlay", 0}; for (int i = 0; no[i]; i++) if (strstr(f, no[i])) return 0; return strchr(f, ':') != 0; }
    char *c = strchr(f, ':'), *o = 0; for (char *q = f; *q; q++) if (*q == '<' || *q == '>' || (*q == '=' && !c)) { o = q; break; } int dev = strstr(f, "device-") != 0; (void)dev;
    #define HAS(x) (strstr(f, x) != 0)
    if (kind == 2 && f[0] == '-' && f[1] == '-') return 0;
    if (HAS("resolution") || HAS("pixel-ratio")) { const char *v = c ? c + 1 : o ? o + 1 : "0"; while (*v && !wb_isdigit((unsigned char)*v) && *v != '.') v++; double x = 0, k = 0.1; while (wb_isdigit((unsigned char)*v)) x = x * 10 + (*v++ - '0'); if (*v == '.') for (v++; wb_isdigit((unsigned char)*v); v++, k /= 10) x += (*v - '0') * k; if (!strncmp(v, "dpi", 3)) x /= 96; if (HAS("min") || (o && *o == '>')) return 1 >= x - 0.001; if (HAS("max") || (o && *o == '<')) return 1 <= x + 0.001; return x > 0.999 && x < 1.001; }
    if (HAS("aspect-ratio")) { if (!c) return 1; double a = atoi(c + 1), b = 1; const char *sl = strchr(c, '/'); if (sl) b = atoi(sl + 1); if (b <= 0) b = 1; double r = H > 0 ? W / H : 1; return HAS("min-") ? r >= a / b : HAS("max-") ? r <= a / b : 0; }
    int wd = HAS("width") || HAS("inline-size"), hd = !wd && (HAS("height") || HAS("block-size"));
    if (wd || hd) { double D = wd ? W : H; if (!o) { if (!c) return D > 0; double v = cond_num(c + 1, D); return HAS("min-") ? D >= v - 0.01 : HAS("max-") ? D <= v + 0.01 : D == v; }
        char *w = strstr(f, wd ? (HAS("width") ? "width" : "inline-size") : HAS("height") ? "height" : "block-size"); int ok = 1; for (char *q = f; *q; q++) { if (*q != '<' && *q != '>' && *q != '=') continue; char op = *q; int eq = op == '=' || q[1] == '='; char t[90]; if (q < w) { size_t l = (size_t)(q - f) < 89 ? (size_t)(q - f) : 89; memcpy(t, f, l); t[l] = 0; double v = cond_num(t, D); ok = ok && (op == '<' ? (eq ? v <= D : v < D) : op == '>' ? (eq ? v >= D : v > D) : v == D); } else { const char *r = q + (op != '=' && q[1] == '=' ? 2 : 1); double v = cond_num(r, D); ok = ok && (op == '<' ? (eq ? D <= v : D < v) : op == '>' ? (eq ? D >= v : D > v) : v == D); } if (q[1] == '=') q++; } return ok; }
    if (HAS("orientation")) return HAS("landscape") == (W >= H); if (kind == 2) return 0;
    if (HAS("prefers-color-scheme")) return HAS("light"); if (HAS("prefers-reduced-motion")) return HAS("reduce)") || (c && strstr(c, "reduce")) || !c; if (HAS("prefers-") || HAS("forced-colors") || HAS("inverted-colors")) return c && (strstr(c, "none") || strstr(c, "no-pref")); if (HAS("hover")) return !c || !strstr(c, "none"); if (HAS("pointer")) return !c || strstr(c, "fine") != 0;
    if (HAS("scripting")) return c && strstr(c, "enabled") != 0; if (HAS("display-mode")) return c && strstr(c, "browser") != 0; if (HAS("update")) return c && strstr(c, "fast") != 0; if (HAS("dynamic-range")) return HAS("standard"); if (HAS("color-gamut")) return HAS("srgb"); if (HAS("monochrome") || HAS("grid") || HAS("-moz-") || HAS("-ms-")) return 0; return HAS("color") || HAS("transform") || HAS("overflow");
}
static int cond(const char *s, const char *e, int kind, double W, double H) {
    int have = 0, res = 1, op = 0, neg = 0, all = 0;
    while (s < e) { while (s < e && SP(*s)) s++; if (s >= e) break; int v;
        if (*s == '(') { const char *z = close_par(s + 1, e), *a = s + 1; while (a < z && SP(*a)) a++; int nest = a < z && (*a == '(' || (z - a > 4 && !memcmp(a, "not", 3) && (SP(a[3]) || a[3] == '(')) || (z - a > 9 && !memcmp(a, "selector(", 9))); v = nest ? cond(a, z, kind, W, H) : feature(a, z, kind, W, H); s = z < e ? z + 1 : e; }
        else { const char *w = s; while (s < e && !SP(*s) && *s != '(') s++; size_t l = (size_t)(s - w); if (!l) { s++; continue; } char k[24]; size_t m = l < 23 ? l : 23; for (size_t i = 0; i < m; i++) k[i] = (char)wb_tolower((unsigned char)w[i]); k[m] = 0;
            if (!strcmp(k, "and")) { op = 1; continue; } if (!strcmp(k, "or")) { op = 2; continue; } if (!strcmp(k, "not")) { neg = 1; continue; } if (!strcmp(k, "only")) continue;
            if (s < e && *s == '(') { const char *z = close_par(s + 1, e); v = kind == 1 && !strcmp(k, "selector") && !memchr(s, '-', (size_t)(z - s)); s = z < e ? z + 1 : e; }
            else { v = !strcmp(k, "screen") || !strcmp(k, "all"); if (neg) { all = 1; neg = 0; } } }
        if (neg) { v = !v; neg = 0; } if (!have) res = v; else res = op == 2 ? res || v : res && v; have = 1; }
    return all ? !res : res;
}
static int media_ok(const char *s, const char *e) {	/* would a modern screen css_mw wide, light mode, mouse, match? */
    for (const char *p = s; p < e; ) { const char *q = p; int d = 0; while (q < e && (*q != ',' || d)) { if (*q == '(') d++; if (*q == ')') d--; q++; } if (cond(p, q, 0, css_mw, 600)) return 1; p = q + 1; }	/* comma: any */
    return 0;
}
/* ---- containers: a rule in @container waits for the size of an element. The first time round that is a guess; wb_layout.c tells us, and asks whether to do the page again */
typedef struct cq { struct cq *up, *all; const char *name, *s, *e; sel *root, *lim; int scoped; } cq;	/* scoped: @scope (root) to (lim) */
static struct cwe { const node *n; double w; } *cwt; static int ncw, ccw; typedef struct { const node *n; const cq *q; int res; } cqe; static cqe *cql; static int ncql, ccql;
static struct cwe *cw_slot(const node *n) { size_t h = ((size_t)n >> 4) * 2654435761u; for (;; h++) { struct cwe *x = &cwt[h & (size_t)(ccw - 1)]; if (!x->n || x->n == n) return x; } }
void css_cw_reset(void) { free(cwt); cwt = 0; ncw = ccw = 0; ncql = 0; }
void css_cw_set(const node *n, double w) { if (ncw * 2 >= ccw) { struct cwe *o = cwt; int k = ccw; ccw = ccw ? ccw * 2 : 256; cwt = calloc((size_t)ccw, sizeof *cwt); for (int i = 0; i < k; i++) if (o[i].n) *cw_slot(o[i].n) = o[i]; free(o); } struct cwe *x = cw_slot(n); if (!x->n) { x->n = n; ncw++; } x->w = w; }
static double cw_of(const node *n) { if (ccw) { struct cwe *x = cw_slot(n); if (x->n) return x->w; } return css_mw; }
int css_cq_changed(void) { int c = 0; for (int i = 0; i < ncql && !c; i++) if (!cql[i].q) { int d = (int)cw_of(cql[i].n) - cql[i].res; c = d > 2 || d < -2; } else c = cond(cql[i].q->s, cql[i].q->e, 2, cw_of(cql[i].n), 600) != cql[i].res; ncql = 0; return c; }
static const char *skip_block(const char *p, const char *e) {	/* p after '{' -> its '}' */
    int d = 1; char q = 0;
    for (; p < e; p++) { if (q) { if (*p == '\\') p++; else if (*p == q || *p == '\n') q = 0; } else if (*p == '/' && p + 1 < e && p[1] == '*') { p += 2; while (p + 1 < e && !(p[0] == '*' && p[1] == '/')) p++; p++; } else if (*p == '\\') p++; else if (*p == '"' || *p == '\'') q = *p; else if (*p == '{') d++; else if (*p == '}' && !--d) return p; }
    return e;
}
static uint32_t phash(const char *s) { uint32_t h = 5381; while (*s) h = h * 33 ^ (unsigned char)*s++; return h % NB; }
static int not_defined(const sel *s) { for (; s; s = s->next) for (const comp *q = s->c; q; q = q->left) for (const simple *z = q->s; z; z = z->next) if (z->k == S_NOT && z->sub && z->sub->c && z->sub->c->s && z->sub->c->s->k == S_DEFINED) return 1; return 0; }
static void add_rule(css *c, sel *s, decl *d, const node *scope) {
    if (not_defined(s)) for (decl *x = d; x; x = x->next) if ((x->p == P_DISPLAY && !strcmp(x->val, "none")) || (x->p == P_VISIBILITY && !strcmp(x->val, "hidden")) || (x->p == P_OPACITY && atof(x->val) < 0.1)) { x->p = P_ZINDEX; x->val = "auto"; }	/* "hidden until the script comes": ours may never come */
    if (c->ndl == c->cdl) { c->cdl = c->cdl ? c->cdl * 2 : 256; c->dl = realloc(c->dl, (size_t)c->cdl * sizeof *c->dl); } c->dl[c->ndl++] = d;
    for (sel *x; s; s = x) {
        x = s->next; int never = 0, pe = 0; const char *key = 0; int kk = 9;
        for (simple *q = s->c->s; q; q = q->next) { if (q->k == S_NEVER) never = 1; if (q->k == S_BEFORE) pe = 1; if (q->k == S_AFTER) pe = 2; if (q->k == S_ID) { key = q->val; kk = 0; } else if (q->k == S_CLASS && kk > 1) { key = q->val; kk = 1; } else if (q->k == S_TAG && kk > 2) { key = q->name; kk = 2; } }
        for (comp *q = s->c->left; q && !never; q = q->left) for (simple *z = q->s; z; z = z->next) if (z->k == S_NEVER) never = 1;
        if (never) { comp_free(s->c); free(s); continue; }
        rule *r = calloc(1, sizeof *r); r->s.c = s->c; r->s.spec = s->spec; r->d = d; r->scope = scope; r->order = c->order++; r->pe = (short)pe; r->layer = (short)c->layer; r->cq = c->cq; free(s); if (pe) c->npe++;
        for (comp *q = r->s.c; q->left; q = q->left) if (q->comb != '+' && q->comb != '~') for (simple *z = q->left->s; z; z = z->next) { if (z->k == S_TAG) r->need |= HBIT(str_hash(z->name, strlen(z->name))); else if (z->k == S_ID) r->need |= HBIT(str_hash(z->val, strlen(z->val))); else if (z->k == S_CLASS) r->need |= HBIT(z->a); }
        rule **b = pe ? (key ? &c->pb[phash(key)] : &c->pany) : key ? &c->b[phash(key)] : &c->any; r->hnext = *b; *b = r;
    }
}
/* @layer a.b: its number (made when new) under layer `up` */
static int layer_of(css *c, const char *s, const char *e, int up) {
    while (s < e && SP(*s)) s++; while (e > s && SP(e[-1])) e--; if (!c->nly) { c->cly = 16; c->ly = calloc(16, sizeof *c->ly); c->nly = 1; }
    do { const char *q = s; while (q < e && *q != '.') q++; const char *nm = q > s ? intern(s, (size_t)(q - s)) : 0; int i = nm ? 1 : c->nly; while (i < c->nly && !(c->ly[i].name == nm && c->ly[i].up == up)) i++;
        if (i == c->nly) { if (c->nly > 2000) return up; if (c->nly == c->cly) { c->cly *= 2; c->ly = realloc(c->ly, (size_t)c->cly * sizeof *c->ly); } c->ly[i].name = nm; c->ly[i].up = (short)up; c->ly[i].rank = 0; c->nly++; c->lydirty = 1; } up = i; s = q + 1; } while (s < e); return up;
}
static void layer_rank(css *c, int up, int *k) { for (int i = 1; i < c->nly; i++) if (c->ly[i].up == up) layer_rank(c, i, k); c->ly[up].rank = (short)(*k)++; }	/* a layer's own rules win over the layers in it; no layer wins over all */
static void bare(css *c, const char *s, const char *e, const node *scope, const char *parent, size_t pn) {	/* declarations straight inside a nested @media: the parent rule's */
    decl *dl = parse_decls(c, s, e); if (!dl) return; sel *sl = sel_parse(parent, pn); if (sl) add_rule(c, sl, dl, scope); else for (decl *x; dl; dl = x) { x = dl->next; free(dl); }
}
/* @font-face: a font of the site's own */
#include "wb_fonts.h"
const ffdef *css_faces(css *c) { return c->ff; }
static void font_face(css *c, const char *p, const char *e) {
    ffdef d; memset(&d, 0, sizeof d); d.wlo = d.whi = 400; const char *best = 0; size_t bl = 0; int br = 0; uint32_t rg[2 * 160]; int nr = 0;
    while (p < e) { while (p < e && (SP(*p) || *p == ';')) p++; if (p + 1 < e && *p == '/' && p[1] == '*') { p += 2; while (p + 1 < e && !(*p == '*' && p[1] == '/')) p++; p += 2; continue; } const char *n = p; while (p < e && *p != ':' && *p != ';') p++; if (p >= e || *p == ';') continue; const char *ne = p; while (ne > n && SP(ne[-1])) ne--; const char *v = ++p; char q = 0; int k = 0; for (; p < e; p++) { if (q) { if (*p == q) q = 0; } else if (*p == '"' || *p == '\'') q = *p; else if (*p == '(') k++; else if (*p == ')') k--; else if (*p == ';' && k <= 0) break; } const char *ve = p; while (v < ve && SP(*v)) v++; while (ve > v && SP(ve[-1])) ve--;
        size_t nl = (size_t)(ne - n); char b[120]; size_t l = (size_t)(ve - v) < 119 ? (size_t)(ve - v) : 119; for (size_t i = 0; i < l; i++) b[i] = (char)wb_tolower((unsigned char)v[i]); b[l] = 0;
        #define IS(x) (nl == sizeof x - 1 && lc_eq(n, x, sizeof x - 1))
        if (IS("font-family")) { char *s = b; if (*s == '"' || *s == '\'') s++; size_t z = strlen(s); while (z && (s[z - 1] == '"' || s[z - 1] == '\'' || SP(s[z - 1]))) z--; d.fam = sdup(c, s, z); }
        else if (IS("font-style")) d.ital = strstr(b, "italic") || strstr(b, "oblique");
        else if (IS("font-weight")) { char *s = b; int w[2] = {0, 0}; for (int i = 0; i < 2 && *s; i++) { while (SP(*s)) s++; w[i] = !strncmp(s, "bold", 4) ? 700 : !strncmp(s, "normal", 6) ? 400 : atoi(s); while (*s && !SP(*s)) s++; } if (w[0] > 0) { d.wlo = w[0]; d.whi = w[1] >= w[0] ? w[1] : w[0]; } }
        else if (IS("unicode-range")) { for (const char *s = v; s < ve; ) { while (s < ve && *s != '+') s++; if (s >= ve) break; s++; uint32_t a = 0, z = 0; int any = 0; while (s < ve) { int h = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (*s | 32) - 'a' + 10 : *s == '?' ? 0 : -1; if (h < 0) break; int j = *s == '?'; a = a * 16 + (uint32_t)h; z = z * 16 + (uint32_t)(j ? 15 : h); any = 1; s++; } if (!any) continue; if (s < ve && *s == '-') { s++; z = 0; while (s < ve) { int h = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (*s | 32) - 'a' + 10 : -1; if (h < 0) break; z = z * 16 + (uint32_t)h; s++; } } if (nr < 160) { rg[2 * nr] = a; rg[2 * nr++ + 1] = z; } } }
        else if (IS("src")) { for (const char *s = v; s < ve; ) { const char *x = s; char qq = 0; int kk = 0; for (; x < ve; x++) { if (qq) { if (*x == qq) qq = 0; } else if (*x == '"' || *x == '\'') qq = *x; else if (*x == '(') kk++; else if (*x == ')') kk--; else if (*x == ',' && kk <= 0) break; }
                while (s < x && SP(*s)) s++; if ((size_t)(x - s) > 6 && lc_eq(s, "url(", 4)) { const char *u = s + 4; while (u < x && (SP(*u) || *u == '"' || *u == '\'')) u++; const char *z = u; while (z < x && *z != '"' && *z != '\'' && *z != ')') z++; char t[90]; size_t tl = 0; for (const char *w = z; w < x && tl < 89; w++) t[tl++] = (char)wb_tolower((unsigned char)*w); t[tl] = 0; char *fm = strstr(t, "format("); char ue[12] = ""; { const char *w = u; const char *dot = 0; if (lc_eq(u, "data:", 5)) { char dt[60]; size_t dl = (size_t)(z - u) < 59 ? (size_t)(z - u) : 59; memcpy(dt, u, dl); dt[dl] = 0; snprintf(ue, sizeof ue, "%s", strstr(dt, "woff2") ? "woff2" : strstr(dt, "svg") ? "svg" : "woff"); } else { for (; w < z && *w != '?' && *w != '#'; w++) if (*w == '.') dot = w; if (dot) { size_t dl = (size_t)(w - dot - 1) < 11 ? (size_t)(w - dot - 1) : 11; for (size_t i = 0; i < dl; i++) ue[i] = (char)wb_tolower((unsigned char)dot[1 + i]); ue[dl] = 0; } } }
                    int r = fm ? (strstr(fm, "woff2") ? 4 : strstr(fm, "woff") ? 3 : strstr(fm, "truetype") || strstr(fm, "opentype") ? 2 : 0) : !strcmp(ue, "woff2") ? 4 : !strcmp(ue, "woff") ? 3 : !strcmp(ue, "eot") || !strcmp(ue, "svg") ? 0 : 2; if (r > br && z > u) { br = r; best = u; bl = (size_t)(z - u); } }
                s = x + 1; } }
    }
    if (!d.fam || !best) return; d.src = sdup(c, best, bl); if (nr) { char *z = sdup(c, "", 0); (void)z; size_t by = (size_t)nr * 8; char *m = sdup(c, (const char *)rg, by + 8); m += (4 - ((size_t)m & 3)) & 3; memcpy(m, rg, by); d.r = (uint32_t *)m; d.nr = nr; }
    char *m = sdup(c, (const char *)&d, sizeof d + 8); m += (8 - ((size_t)m & 7)) & 7; memcpy(m, &d, sizeof d); ffdef *f = (ffdef *)m; f->next = c->ff; c->ff = f;
}
static void sheet(css *c, const char *p, const char *e, const node *scope, const char *parent, size_t pn, int depth) {
    const char *ds = 0;
    while (p < e) {
        while (p < e && (SP(*p) || *p == '}' || *p == ';')) p++;
        if (p + 1 < e && p[0] == '/' && p[1] == '*') { p += 2; while (p + 1 < e && !(p[0] == '*' && p[1] == '/')) p++; p += 2; continue; }
        if (p + 3 < e && !memcmp(p, "<!--", 4)) { p += 4; continue; } if (p + 2 < e && !memcmp(p, "-->", 3)) { p += 3; continue; }
        if (p >= e) break;
        const char *s = p; char q = 0; int d = 0;
        for (; p < e; p++) { if (q) { if (*p == '\\') p++; else if (*p == q || *p == '\n') q = 0; } else if (*p == '\\') p++; else if (*p == '"' || *p == '\'') q = *p; else if (*p == '/' && p + 1 < e && p[1] == '*') { p += 2; while (p + 1 < e && !(p[0] == '*' && p[1] == '/')) p++; p++; } else if (*p == '(') d++; else if (*p == ')') d--; else if (*p == '{' || (*p == ';' && d <= 0)) break; }
        if (pn && *s != '@' && (p >= e || *p == ';')) { if (!ds) ds = s; if (p < e) p++; continue; } if (ds) { bare(c, ds, s, scope, parent, pn); ds = 0; }
        if (p >= e) break; if (*p == ';') { if ((size_t)(p - s) > 7 && lc_eq(s, "@layer", 6)) for (const char *x = s + 6; x < p; ) { const char *y = x; while (y < p && *y != ',') y++; layer_of(c, x, y, c->layer); x = y + 1; } p++; continue; }
        const char *pe = p, *bs = p + 1, *be = skip_block(bs, e); p = be < e ? be + 1 : e; if (depth > 12) continue;
        if (*s == '@') {
            #define AT(x) ((size_t)(pe - s) >= sizeof x - 1 && lc_eq(s, x, sizeof x - 1))
            if (AT("@media")) { if (media_ok(s + 6, pe)) sheet(c, bs, be, scope, parent, pn, depth + 1); }
            else if (AT("@supports")) { if (cond(s + 9, pe, 1, 0, 0)) sheet(c, bs, be, scope, parent, pn, depth + 1); }
            else if (AT("@layer")) { int was = c->layer; c->layer = layer_of(c, s + 6, pe, was); sheet(c, bs, be, scope, parent, pn, depth + 1); c->layer = was; }
            else if (AT("@font-face")) font_face(c, bs, be);
            else if (AT("@starting")) { }
            else if (AT("@scope")) { const char *w = s + 6; while (w < pe && SP(*w)) w++; cq *q = calloc(1, sizeof *q); q->up = c->cq; q->all = c->cqall; c->cqall = q; q->scoped = 1; if (w < pe && *w == '(') { const char *z = close_par(w + 1, pe); q->root = sel_parse(w + 1, (size_t)(z - w - 1)); w = z < pe ? z + 1 : pe; } while (w < pe && SP(*w)) w++; if (w + 2 < pe && lc_eq(w, "to", 2)) { while (w < pe && *w != '(') w++; if (w < pe) { const char *z = close_par(w + 1, pe); q->lim = sel_parse(w + 1, (size_t)(z - w - 1)); } } c->cq = q; sheet(c, bs, be, scope, parent, pn, depth + 1); c->cq = q->up; }
            else if (AT("@container")) { const char *w = s + 10; while (w < pe && SP(*w)) w++; const char *a = w; while (w < pe && !SP(*w) && *w != '(') w++; size_t l = (size_t)(w - a); int fn = w < pe && *w == '('; if (!l || fn || (l == 3 && !memcmp(a, "not", 3))) { w = a; l = 0; } cq *q = calloc(1, sizeof *q); q->up = c->cq; q->all = c->cqall; c->cqall = q; if (l) q->name = intern(a, l); q->s = sdup(c, w, (size_t)(pe - w)); q->e = q->s + (pe - w); c->cq = q; sheet(c, bs, be, scope, parent, pn, depth + 1); c->cq = q->up; }
            else if (AT("@property")) { const char *a = s + 9; while (a < pe && SP(*a)) a++; const char *z = a; while (z < pe && !SP(*z)) z++; if (z - a > 2) { char b[400]; size_t l = (size_t)(be - bs) < 399 ? (size_t)(be - bs) : 399; memcpy(b, bs, l); b[l] = 0; char *iv = strstr(b, "initial-value"), *ih = strstr(b, "inherits"); if (c->npi == c->cpi) { c->cpi = c->cpi ? c->cpi * 2 : 64; c->pi = realloc(c->pi, (size_t)c->cpi * sizeof *c->pi); } int k = 0; while (k < c->npi && c->pi[k].name != intern(a, (size_t)(z - a))) k++; if (k == c->npi) c->npi++; c->pi[k].name = intern(a, (size_t)(z - a)); c->pi[k].noinh = ih && strstr(ih, "false") && strstr(ih, "false") - ih < 14; c->pi[k].val = 0; if (iv && (iv = strchr(iv, ':'))) { iv++; while (SP(*iv)) iv++; size_t m = strcspn(iv, ";}"); while (m && SP(iv[m - 1])) m--; if (m) c->pi[k].val = sdup(c, iv, m); } } }
            continue;
        }
        while (pe > s && SP(pe[-1])) pe--;
        sbuf full = {0};				/* nesting: & = the parent rule */
        if (pn) { sbuf par = {0}; sb_str(&par, ":is("); sb_add(&par, parent, pn); sb_str(&par, ")"); int amp = memchr(s, '&', (size_t)(pe - s)) != 0; if (!amp) { sb_add(&full, par.p, par.n); sb_ch(&full, ' '); } for (const char *x = s; x < pe; x++) if (*x == '&') sb_add(&full, par.p, par.n); else sb_ch(&full, *x); free(par.p); } else sb_add(&full, s, (size_t)(pe - s));
        const char *own = be; { int dd = 0; char qq = 0; const char *last = bs; for (const char *x = bs; x < be; x++) { if (qq) { if (*x == '\\') x++; else if (*x == qq) qq = 0; } else if (*x == '\\') x++; else if (*x == '"' || *x == '\'') qq = *x; else if (*x == '(') dd++; else if (*x == ')') dd--; else if (*x == ';' && dd <= 0) last = x + 1; else if (*x == '{' && dd <= 0) { own = last; break; } } }
        decl *dl = parse_decls(c, bs, own);
        if (dl) { sel *sl = sel_parse(full.p, full.n); if (sl) add_rule(c, sl, dl, scope); else for (decl *x; dl; dl = x) { x = dl->next; free(dl); } }
        if (own < be) sheet(c, own, be, scope, full.p, full.n, depth + 1);
        free(full.p);
    }
    if (ds) bare(c, ds, e, scope, parent, pn);
}
void css_sheet(css *c, const char *t, size_t n, const node *scope) {	/* without its comments: they may hold anything */
    char *b = malloc(n + 1); if (!b) return; size_t k = 0; char q = 0; for (size_t i = 0; i < n; i++) { char x = t[i]; if (x == '\\' && i + 1 < n) { b[k++] = x; b[k++] = t[++i]; continue; } if (q) { if (x == q || x == '\n') q = 0; } else if (x == '"' || x == '\'') q = x; else if (x == '/' && i + 1 < n && t[i + 1] == '*') { i += 2; while (i + 1 < n && !(t[i] == '*' && t[i + 1] == '/')) i++; i++; b[k++] = ' '; continue; } b[k++] = x; }
    b[k] = 0; sheet(c, b, b + k, scope, 0, 0, 0); free(b);
}

/* ================================================================== cascade */
static const char *var_get(css *c, const char *name) { int k = 0; while (k < c->npi && c->pi[k].name != name) k++; int own = k < c->npi && c->pi[k].noinh; for (int i = c->nv - 1; i >= 0; i--) { if (own && c->vars[i].depth != c->depth) break; if (c->vars[i].name == name) return c->vars[i].val; } return k < c->npi ? c->pi[k].val : 0; }
static int wb_isalnum(int c) { return wb_isdigit(c) || ((c | 32) >= 'a' && (c | 32) <= 'z'); }
static const char *resolve_vars(css *c, const char *v, int depth) {
    if (!strstr(v, "var(")) return v; if (depth > 8) return 0;
    sbuf o = {0}; const char *p = v, *e = v + strlen(v);
    while (p < e) {
        const char *x = strstr(p, "var("); if (!x) { sb_str(&o, p); break; }
        sb_add(&o, p, (size_t)(x - p)); const char *a = x + 4, *z = close_par(a, e); while (SP(*a)) a++; const char *n = a; while (n < z && *n != ',' && !SP(*n)) n++;
        const char *val = var_get(c, intern(a, (size_t)(n - a))); if (val && !strcmp(val, "initial")) val = 0; if (val) val = resolve_vars(c, val, depth + 1);
        if (!val) { while (n < z && *n != ',') n++; if (n < z) { n++; while (n < z && SP(*n)) n++; val = resolve_vars(c, sdup(c, n, (size_t)(z - n)), depth + 1); } }
        if (!val) { free(o.p); return 0; }
        if (o.n && *val && (wb_isalnum((unsigned char)o.p[o.n - 1]) || strchr(")\"'%.#", o.p[o.n - 1])) && o.p[o.n - 1] != '#') sb_ch(&o, ' '); sb_str(&o, val); p = z < e ? z + 1 : e; if (p < e && *val && (wb_isalnum((unsigned char)*p) || strchr("\"'.#", *p) || !strncmp(p, "var(", 4))) sb_ch(&o, ' ');	/* two words, not one */
    }
    size_t i0 = 0; while (i0 < o.n && SP(o.p[i0])) i0++; while (o.n > i0 && SP(o.p[o.n - 1])) o.n--; const char *r = sdup(c, o.p ? o.p + i0 : "", o.n - i0); free(o.p); return r;
}
typedef struct { uint64_t key; const decl *d; int pe; } hit;
static struct cq *cq_next(struct cq *q) { for (int i = 0; i < 2; i++) for (sel *k = i ? q->root : q->lim, *x; k; k = x) { x = k->next; comp_free(k->c); free(k); } return q->all; }
static int cq_ok(css *c, const cq *q) { for (; q; q = q->up) { if (q->scoped) continue; int i = c->nct - 1; while (i >= 0 && q->name && !(c->ct[i].name && strstr(c->ct[i].name, q->name))) i--; if (i < 0) return 0; int r = cond(q->s, q->e, 2, cw_of(c->ct[i].n), 600); if (ncql == ccql) { ccql = ccql ? ccql * 2 : 512; cql = realloc(cql, (size_t)ccql * sizeof *cql); } cql[ncql++] = (cqe){c->ct[i].n, q, r}; if (!r) return 0; } return 1; }
/* 5cqi: of the container around the element, known here only */
static const char *cq_units(css *c, const char *v) {
    if (!strstr(v, "cq")) return v; int i = c->nct - 1; double W = i >= 0 ? cw_of(c->ct[i].n) : css_vw; sbuf o = {0}; const char *p = v; int hit = 0;
    while (*p) { if ((wb_isdigit((unsigned char)*p) || (*p == '.' && wb_isdigit((unsigned char)p[1]))) && (p == v || !(wb_isalnum((unsigned char)p[-1]) || p[-1] == '-' && p > v + 1 && wb_isalnum((unsigned char)p[-2])))) { const char *q = p; while (wb_isdigit((unsigned char)*q) || *q == '.') q++; if (q[0] == 'c' && q[1] == 'q' && (q[2] == 'i' || q[2] == 'w' || !strncmp(q + 2, "max", 3) || !strncmp(q + 2, "min", 3))) { char t[40]; snprintf(t, sizeof t, "%.2fpx", atof(p) * W / 100); sb_str(&o, t); p = q + (q[2] == 'm' && (q[3] == 'a' || (q[3] == 'i' && q[4] == 'n')) ? 5 : 3); hit = 1; continue; } sb_add(&o, p, (size_t)(q - p)); p = q; continue; } sb_ch(&o, *p++); }
    if (!hit) { free(o.p); return v; } const char *r = sdup(c, o.p, o.n); free(o.p); if (i >= 0) { if (ncql == ccql) { ccql = ccql ? ccql * 2 : 512; cql = realloc(cql, (size_t)ccql * sizeof *cql); } cql[ncql++] = (cqe){c->ct[i].n, 0, (int)W}; } return r;
}
/* one side of a box property whose variable turned out to hold "8px 16px" */
static const char *side_of(css *c, const char *v, int i) {
    const char *w[4]; size_t wl[4]; int k = 0; for (const char *x = v; *x && k < 4; ) { while (SP(*x)) x++; if (!*x || *x == '/') break; const char *s = x; int d = 0; while (*x && (d || !SP(*x))) { if (*x == '(') d++; if (*x == ')') d--; x++; } w[k] = s; wl[k++] = (size_t)(x - s); } if (k < 2) return v;
    static const char map[5][4] = {{0}, {0,0,0,0}, {0,1,0,1}, {0,1,2,1}, {0,1,2,3}}; return sdup(c, w[(int)map[k][i]], wl[(int)map[k][i]]);
}
static css *tc;
/* inside @scope: is there a root around n, with no limit in between, for which the selector fits? */
static int any_of(const sel *s, const node *n, const node *scope) { for (; s; s = s->next) if (match_comp(s->c, n, scope)) return 1; return 0; }
static int scoped_ok(const rule *r, const cq *q, const node *n) {
    if (!q->root) return match_comp(r->s.c, n, r->scope); const node *was = scope_el; int ok = 0;
    for (const node *k = n; k && k->type == N_ELEMENT && !ok; k = k->parent) { scope_el = was; if (!any_of(q->root, k, r->scope)) continue; scope_el = k; int cut = 0; if (q->lim) for (const node *m = n; m && m != k; m = m->parent) if (any_of(q->lim, m, r->scope)) { cut = 1; break; } if (!cut && match_comp(r->s.c, n, r->scope)) ok = 1; }
    scope_el = was; return ok;
}
static void try_list(rule *r, const node *n, const node *scope, uint64_t up, hit **h, int *nh, int *ch) {
    for (; r; r = r->hnext) {
        if (r->need & ~up) continue;
        if (r->scope != scope && !(r->scope && n->content == r->scope)) continue;
        if (r->s.c && (r->cq && r->cq->scoped ? scoped_ok(r, r->cq, n) : match_comp(r->s.c, n, r->scope)) && (!r->cq || cq_ok(tc, r->cq))) { if (*nh == *ch) { *ch = *ch ? *ch * 2 : 64; *h = realloc(*h, (size_t)*ch * sizeof **h); } (*h)[*nh].key = (uint64_t)(tc->nly ? tc->ly[r->layer].rank : 0) << 52 | (uint64_t)(r->s.spec & 0xffffff) << 28 | r->order; (*h)[*nh].pe = r->pe; (*h)[(*nh)++].d = r->d; }
    }
}
static int cascade(css *c, const node *n, const node *scope, style *out, int pe) {
    static hit *h; static int ch; int nh = 0; memset(out, 0, sizeof *out); if (!pe) c->depth++; rule **B = pe ? c->pb : c->b; tc = c; if (c->lydirty) { int k = 0; layer_rank(c, 0, &k); c->lydirty = 0; } pe_on = pe != 0;
    const char *id = attr_get(n, T("id")), *cl = attr_get(n, T("class"));
    uint64_t up = 0; for (const node *k = n; ; ) { k = k->type == N_FRAGMENT && k->is_shadow ? k->js : k->parent; if (!k) break; if (k->type == N_ELEMENT) up |= node_ready(k)->own; }
    if (id) try_list(B[phash(id)], n, scope, up, &h, &nh, &ch);
    uint32_t seen[40]; int ns = 0; if (id) seen[ns++] = phash(id);
    #define ONCE(b) ({ int dup = 0; for (int i = 0; i < ns; i++) if (seen[i] == (b)) dup = 1; if (!dup && ns < 40) seen[ns++] = (b); !dup; })
    while (cl && *cl) { while (SP(*cl)) cl++; const char *e = cl; while (*e && !SP(*e)) e++; if (e > cl) { char k[200]; size_t l = (size_t)(e - cl) < 199 ? (size_t)(e - cl) : 199; memcpy(k, cl, l); k[l] = 0; uint32_t b = phash(k); if (ONCE(b)) try_list(B[b], n, scope, up, &h, &nh, &ch); } cl = e; }
    { uint32_t b = phash(n->tag); if (ONCE(b)) try_list(B[b], n, scope, up, &h, &nh, &ch); }
    try_list(pe ? c->pany : c->any, n, scope, up, &h, &nh, &ch);
    pe_on = 0; if (pe) { int k = 0; for (int i = 0; i < nh; i++) if (h[i].pe == pe) h[k++] = h[i]; nh = k; if (!nh) return 0; c->depth++; }
    for (int i = 1; i < nh; i++) { hit x = h[i]; int j = i; while (j > 0 && h[j - 1].key > x.key) { h[j] = h[j - 1]; j--; } h[j] = x; }
    const char *inl = pe ? 0 : attr_get(n, T("style")); decl *id_ = inl ? parse_decls(c, inl, inl + strlen(inl)) : 0;
    int v0 = c->nv;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i <= nh; i++) for (const decl *d = i < nh ? h[i].d : id_; d; d = d->next) if (d->p < 0 && d->imp == pass) {
        int k = v0; while (k < c->nv && c->vars[k].name != d->var) k++;
        if (k == c->nv) { if (c->nv == c->cv) { c->cv = c->cv ? c->cv * 2 : 256; c->vars = realloc(c->vars, (size_t)c->cv * sizeof *c->vars); } c->nv++; c->vars[k].name = d->var; c->vars[k].depth = c->depth; } c->vars[k].val = d->val; }
    static style snap; uint64_t lr = ~(uint64_t)0; if (c->rvl) memset(&snap, 0, sizeof snap);
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i <= nh; i++) { if (c->rvl) { uint64_t r = i < nh ? h[i].key >> 52 : 1u << 13; if (r != lr) { snap = *out; lr = r; } } for (const decl *d = i < nh ? h[i].d : id_; d; d = d->next) if (d->p >= 0 && d->imp == pass) {
        const char *v = resolve_vars(c, d->val, 0); if (!v || !*v) continue; { const char *u = cq_units(c, v); if (u != v) v = u; } if (v[0] == 'r' && !strcmp(v, "revert-layer")) { out->v[d->p] = snap.v[d->p]; continue; } if (v[0] == 'r' && !strcmp(v, "revert")) { out->v[d->p] = 0; continue; }
        if (v != d->val && ((d->p >= P_MT && d->p <= P_PL) || (d->p >= P_BTW && d->p <= P_RBL))) v = side_of(c, v, d->p <= P_ML ? d->p - P_MT : d->p <= P_PL ? d->p - P_PT : (d->p - P_BTW) & 3); else if (v != d->val && (d->p == P_TOP || d->p == P_RIGHT || d->p == P_BOTTOM || d->p == P_LEFT)) v = side_of(c, v, d->p == P_TOP ? 0 : d->p == P_RIGHT ? 1 : d->p == P_BOTTOM ? 2 : 3); else if (v != d->val && (d->p == P_ROWGAP || d->p == P_COLGAP)) v = side_of(c, v, d->p == P_COLGAP);
        if (d->p == P_ALLP) { memset(out, 0, sizeof *out); if (v[0] == 'r') continue; static const struct { short p; const char *v; } un[] = { {P_DISPLAY, "inline"}, {P_BGCOLOR, "transparent"}, {P_COLOR, "inherit"}, {P_FONTSIZE, "inherit"}, {P_FONTWEIGHT, "inherit"}, {P_FONTSTYLE, "inherit"}, {P_FONTFAMILY, "inherit"}, {P_LH, "inherit"}, {P_TEXTALIGN, "inherit"}, {P_TEXTTRANSFORM, "inherit"}, {P_LETTERSP, "inherit"}, {P_WHITESPACE, "inherit"}, {P_LISTSTYLE, "inherit"}, {P_TEXTDECO, "none"}, {P_BOXSIZING, "content-box"} };
            for (size_t i = 0; i < sizeof un / sizeof *un; i++) out->v[un[i].p] = un[i].v; for (int i = 0; i < 4; i++) { out->v[P_MT + i] = out->v[P_PT + i] = "0"; out->v[P_BT + i] = "0"; } continue; }
        if (d->p == P_GRIDCOL || d->p == P_GRIDAREA) out->v[P_GCS] = out->v[P_GCE] = 0; if (d->p == P_GRIDROW || d->p == P_GRIDAREA) out->v[P_GRS] = out->v[P_GRE] = 0; if (d->p == P_GRIDAREA) out->v[P_GRIDCOL] = out->v[P_GRIDROW] = 0;
        if (css_strict && (v[0] == 'i' || v[0] == 'u') && (!strcmp(v, "initial") || !strcmp(v, "unset"))) { const char *z = d->p >= P_MT && d->p <= P_PL ? "0" : d->p >= P_BT && d->p <= P_BL ? "0" : d->p == P_DISPLAY ? "inline" : d->p == P_BGCOLOR ? "transparent" : d->p == P_TEXTDECO ? "none" : d->p == P_VALIGN ? "baseline" : d->p == P_TLAYOUT || d->p == P_WIDTH || d->p == P_HEIGHT ? "auto" : 0; if (z) { if (d->p >= P_BT && d->p <= P_BL) { int i = d->p - P_BT; out->v[P_BTW + i] = out->v[P_BTS + i] = out->v[P_BTC + i] = 0; } out->v[d->p] = z; continue; } }
        if (d->p == P_COLOR && (!strcmp(v, "inherit") || !strcmp(v, "currentcolor") || !strcmp(v, "currentColor") || !strcmp(v, "unset"))) { out->v[P_COLOR] = "inherit"; continue; }	/* a link in its text's colour */
        if (!strcmp(v, "inherit") || !strcmp(v, "initial") || !strcmp(v, "unset")) {	/* what comes down from the parent anyway beats the tag's own look */
            int down = css_strict && (d->p == P_FONTSIZE || d->p == P_FONTWEIGHT || d->p == P_FONTSTYLE || d->p == P_FONTFAMILY || d->p == P_LH || d->p == P_TEXTALIGN || d->p == P_TEXTTRANSFORM || d->p == P_LETTERSP || d->p == P_WHITESPACE || d->p == P_LISTSTYLE || d->p == P_VISIBILITY);
            out->v[d->p] = !down ? (css_strict && v[2] == 'h' ? "inherit" : 0) : v[2] != 'i' ? "inherit" : d->p == P_FONTSIZE ? "medium" : d->p == P_FONTWEIGHT ? "400" : d->p == P_TEXTTRANSFORM ? "none" : d->p == P_VISIBILITY ? "visible" : d->p == P_TEXTALIGN ? "left" : d->p == P_FONTFAMILY || d->p == P_LISTSTYLE ? 0 : "normal"; continue; }
        if (d->p >= P_BT && d->p <= P_BL) { int i = d->p - P_BT; out->v[P_BTW + i] = out->v[P_BTS + i] = out->v[P_BTC + i] = 0; }	/* a shorthand resets its parts */
        if (d->p == P_FONT) { sbuf fs = {0}; sb_str(&fs, "font:"); sb_str(&fs, v); for (decl *x = parse_decls(c, fs.p, fs.p + fs.n), *y; x; x = y) { y = x->next; if (x->p >= 0 && x->p != P_FONT) { const char *z = resolve_vars(c, x->val, 0); if (z) out->v[x->p] = z; } free(x); } free(fs.p); continue; }
        if (d->p == P_FLEX) out->v[P_GROW] = out->v[P_SHRINK] = out->v[P_BASIS] = 0;
        if (d->p == P_BGCOLOR && d->val[0] && strstr(v, "url(")) out->v[P_BG] = v; else if (d->p == P_BGCOLOR && d->val[0] && strstr(v, "gradient(")) out->v[P_BG] = v;
        if (d->p == P_BGCOLOR && d->val[0]) { uint32_t rgb; if (!css_color(v, &rgb)) {	/* background shorthand: its colour, or a gradient's first */
            const char *best = 0, *x0 = v; if (css_strict) { int dd = 0; for (const char *q = v; *q; q++) { if (*q == '(') dd++; if (*q == ')') dd--; if (*q == ',' && !dd) x0 = q + 1; } } for (const char *x = x0; *x; ) { while (*x && (SP(*x) || *x == ',' || *x == '(' || *x == ')' || *x == '/')) x++; const char *y = x; int dd = 0; while (*y && (dd || !(SP(*y) || *y == ',' || *y == ')'))) { if (*y == '(') dd++; if (*y == ')') dd--; y++; }
                if (y == x) break; char w[80]; size_t l = (size_t)(y - x) < 79 ? (size_t)(y - x) : 79; memcpy(w, x, l); w[l] = 0; char *g = strstr(w, "gradient("); if (g && css_strict) { x = y; continue; } if (g) { x += (g - w) + 9; continue; } if (!strncmp(w, "url(", 4)) { x = y; continue; } int r = css_color(w, &rgb); if (r == 1) { best = sdup(c, w, l); break; } x = y; }
            if (best) out->v[P_BGCOLOR] = best; else if (css_strict || strstr(v, "none")) out->v[P_BGCOLOR] = "transparent"; if (strstr(v, "url(")) out->v[P_BGIMAGE] = v; continue; } }
        out->v[d->p] = v; } }
    for (decl *x; id_; id_ = x) { x = id_->next; free(id_); }
    if (!pe && out->v[P_CTYPE] && strstr(out->v[P_CTYPE], "size")) { if (c->nct == c->cct) { c->cct = c->cct ? c->cct * 2 : 32; c->ct = realloc(c->ct, (size_t)c->cct * sizeof *c->ct); } c->ct[c->nct].n = n; c->ct[c->nct].depth = c->depth; c->ct[c->nct++].name = strchr(out->v[P_CTYPE], '/') ? out->v[P_CTYPE] : out->v[P_CNAME]; } return 1;
}
void css_style(css *c, const node *n, const node *scope, style *out) { cascade(c, n, scope, out, 0); }
const char *css_name(int p) { for (int i = 0; props[i].n; i++) if (props[i].p == p) return props[i].n; return "?"; }
int css_media(const char *q) { return !q || !*q || media_ok(q, q + strlen(q)); }
int css_pseudo(css *c, const node *n, const node *scope, int which, style *out) { if (!c->npe || !cascade(c, n, scope, out, which + 1)) return 0; css_leave(c); const char *v = out->v[P_CONTENT]; return v && strcmp(v, "none") && strcmp(v, "normal"); }
void css_leave(css *c) { while (c->nv && c->vars[c->nv - 1].depth == c->depth) c->nv--; while (c->nct && c->ct[c->nct - 1].depth == c->depth) c->nct--; c->depth--; }

/* ================================================================== values */
static double num(const char **p) {
    const char *s = *p; double v = 0, f = 0.1; int neg = 0; if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (wb_isdigit((unsigned char)*s)) v = v * 10 + (*s++ - '0'); if (*s == '.') { s++; while (wb_isdigit((unsigned char)*s)) { v += (*s++ - '0') * f; f /= 10; } }
    if ((*s | 32) == 'e' && (wb_isdigit((unsigned char)s[1]) || s[1] == '-')) { s++; int n = *s == '-'; if (n) s++; int x = 0; while (wb_isdigit((unsigned char)*s)) x = x * 10 + (*s++ - '0'); while (x-- > 0) v = n ? v / 10 : v * 10; }
    *p = s; return neg ? -v : v;
}
static double calc(const char **p, double em, double pct, int *ok);
static double calc_atom(const char **p, double em, double pct, int *ok) {
    const char *s = *p; while (SP(*s)) s++; double v = 0;
    if (*s == '(' || !strncmp(s, "calc(", 5)) { s = strchr(s, '(') + 1; v = calc(&s, em, pct, ok); while (SP(*s)) s++; if (*s == ')') s++; }
    else if (!strncmp(s, "min(", 4) || !strncmp(s, "max(", 4) || !strncmp(s, "clamp(", 6)) {
        char k = s[1] == 'i' ? 'm' : s[1] == 'a' ? 'M' : 'c'; s = strchr(s, '(') + 1; double a[3] = {0}; int n = 0;
        for (;;) { double x = calc(&s, em, pct, ok); if (n < 3) a[n++] = x; else if (k == 'm' ? x < a[0] : x > a[0]) a[0] = x; while (SP(*s)) s++; if (*s != ',') break; s++; } if (*s == ')') s++;
        if (k == 'c') v = a[1] < a[0] ? a[0] : a[1] > a[2] ? a[2] : a[1]; else { v = a[0]; for (int i = 1; i < n; i++) if (k == 'm' ? a[i] < v : a[i] > v) v = a[i]; } }
    else if (!strncmp(s, "env(", 4)) { int d = 0; s += 3; do { if (*s == '(') d++; else if (*s == ')') d--; s++; } while (*s && d); }	/* the notch's margins: none here */
    else if (wb_isdigit((unsigned char)*s) || *s == '.' || *s == '-' || *s == '+') {
        v = num(&s); char u[8]; int k = 0; while (k < 7 && ((*s | 32) >= 'a' && (*s | 32) <= 'z' || *s == '%')) u[k++] = (char)wb_tolower((unsigned char)*s++); u[k] = 0;
        if (!u[0] || !strcmp(u, "px")) {} else if (!strcmp(u, "em")) v *= em; else if (!strcmp(u, "rem")) v *= css_rem; else if (!strcmp(u, "%")) v = v * pct / 100; else if (!strcmp(u, "vw") || !strcmp(u, "dvw") || !strcmp(u, "vmax") || !strcmp(u, "cqw") || !strcmp(u, "cqi") || !strcmp(u, "cqmax") || !strcmp(u, "vi") || !strcmp(u, "svw") || !strcmp(u, "lvw") || !strcmp(u, "dvi") || !strcmp(u, "svi") || !strcmp(u, "lvi")) v = v * css_vw / 100;
        else if (!strcmp(u, "vh") || !strcmp(u, "dvh") || !strcmp(u, "svh") || !strcmp(u, "lvh") || !strcmp(u, "vmin") || !strcmp(u, "vb") || !strcmp(u, "dvb") || !strcmp(u, "svb") || !strcmp(u, "lvb") || !strcmp(u, "cqh") || !strcmp(u, "cqb") || !strcmp(u, "cqmin")) v = v * 6; else if (!strcmp(u, "pt")) v = v * 4 / 3; else if (!strcmp(u, "ch")) v *= em * 0.556; else if (!strcmp(u, "ex")) v *= em * 0.52; else if (!strcmp(u, "lh")) v *= em * 1.2; else if (!strcmp(u, "rlh")) v *= css_rem * 1.5; else if (!strcmp(u, "in")) v *= 96; else if (!strcmp(u, "cm")) v *= 37.8; else if (!strcmp(u, "mm")) v *= 3.78; else *ok = 0; }
    else *ok = 0;
    *p = s; return v;
}
static double calc_mul(const char **p, double em, double pct, int *ok) { double v = calc_atom(p, em, pct, ok); for (;;) { const char *s = *p; while (SP(*s)) s++; if (*s == '*') { s++; v *= calc_atom(&s, em, pct, ok); } else if (*s == '/') { s++; double d = calc_atom(&s, em, pct, ok); v = d ? v / d : 0; } else return v; *p = s; if (!*ok) return v; } }
static double calc(const char **p, double em, double pct, int *ok) { double v = calc_mul(p, em, pct, ok); for (;;) { const char *s = *p; while (SP(*s)) s++; if (*s == '+' || *s == '-') { char o = *s++; double d = calc_mul(&s, em, pct, ok); v = o == '+' ? v + d : v - d; } else return v; *p = s; if (!*ok) return v; } }
double css_px(const char *v, double em, double pct, int *ok) { const char *p = v; *ok = 1; double x = calc_atom(&p, em, pct, ok); while (SP(*p)) p++; if (*p) *ok = 0; return x; }

static const struct { const char *n; uint32_t c; } names[] = { {"white",0xffffff},{"black",0},{"red",0xff0000},{"blue",0x0000ff},{"green",0x008000},{"gray",0x808080},{"grey",0x808080},{"silver",0xc0c0c0},{"maroon",0x800000},{"yellow",0xffff00},{"olive",0x808000},{"lime",0x00ff00},{"aqua",0x00ffff},{"cyan",0x00ffff},{"teal",0x008080},{"navy",0x000080},{"fuchsia",0xff00ff},{"magenta",0xff00ff},{"purple",0x800080},{"orange",0xffa500},{"gold",0xffd700},{"pink",0xffc0cb},{"brown",0xa52a2a},{"crimson",0xdc143c},{"tomato",0xff6347},{"coral",0xff7f50},{"salmon",0xfa8072},{"beige",0xf5f5dc},{"ivory",0xfffff0},{"whitesmoke",0xf5f5f5},{"lightgray",0xd3d3d3},{"lightgrey",0xd3d3d3},{"darkgray",0xa9a9a9},{"darkgrey",0xa9a9a9},{"dimgray",0x696969},{"dimgrey",0x696969},{"gainsboro",0xdcdcdc},{"steelblue",0x4682b4},{"royalblue",0x4169e1},{"dodgerblue",0x1e90ff},{"skyblue",0x87ceeb},{"lightblue",0xadd8e6},{"darkblue",0x00008b},{"midnightblue",0x191970},{"slategray",0x708090},{"darkslategray",0x2f4f4f},{"indigo",0x4b0082},{"violet",0xee82ee},{"darkred",0x8b0000},{"firebrick",0xb22222},{"darkgreen",0x006400},{"forestgreen",0x228b22},{"seagreen",0x2e8b57},{"lightgreen",0x90ee90},{"khaki",0xf0e68c},{"tan",0xd2b48c},{"chocolate",0xd2691e},{"snow",0xfffafa},{"aliceblue",0xf0f8ff},{"lavender",0xe6e6fa},{"linen",0xfaf0e6},{"rebeccapurple",0x663399},{"canvas",0xffffff},{"canvastext",0},{0,0} };
double css_alpha = 1; uint32_t css_raw;
static uint32_t mix(double r, double g, double b, double a) { css_alpha = a > 1 ? 1 : a; css_raw = (uint32_t)((int)(r < 0 ? 0 : r > 255 ? 255 : r + 0.5) << 16 | (int)(g < 0 ? 0 : g > 255 ? 255 : g + 0.5) << 8 | (int)(b < 0 ? 0 : b > 255 ? 255 : b + 0.5)); int c[3]; double v[3] = {r, g, b}; for (int i = 0; i < 3; i++) { double x = v[i] * a + 255 * (1 - a); c[i] = x < 0 ? 0 : x > 255 ? 255 : (int)(x + 0.5); } return (uint32_t)(c[0] << 16 | c[1] << 8 | c[2]); }
static double hue(double p, double q, double t) { if (t < 0) t += 1; if (t > 1) t -= 1; return t < 1.0 / 6 ? p + (q - p) * 6 * t : t < 0.5 ? q : t < 2.0 / 3 ? p + (q - p) * (2.0 / 3 - t) * 6 : p; }
int css_color(const char *v, uint32_t *rgb) {
    while (SP(*v)) v++;
    if (*v == '#') { uint32_t x = 0; int n = 0; for (v++; n < 8; n++, v++) { int d = wb_tolower((unsigned char)*v); if (d >= '0' && d <= '9') x = x << 4 | (uint32_t)(d - '0'); else if (d >= 'a' && d <= 'f') x = x << 4 | (uint32_t)(d - 'a' + 10); else break; } double a = 1;
        while (SP(*v)) v++; if (*v) return 0;
        if (n == 4) { a = (x & 15) / 15.0; x >>= 4; n = 3; } else if (n == 8) { a = (x & 255) / 255.0; x >>= 8; n = 6; }
        if (n == 3) x = (x >> 8 & 15) * 0x110000 | (x >> 4 & 15) * 0x1100 | (x & 15) * 0x11; else if (n != 6) return 0;
        if (a < 0.03) return 2; *rgb = mix(x >> 16 & 255, x >> 8 & 255, x & 255, a); return 1; }
    int hsl = !strncmp(v, "hsl", 3);
    if (!strncmp(v, "rgb", 3) || hsl) { const char *p = strchr(v, '('); if (!p) return 0; p++; double a[4] = {0, 0, 0, 1}; int n = 0;
        while (*p && *p != ')' && n < 4) { while (SP(*p) || *p == ',' || *p == '/') p++; if (!(wb_isdigit((unsigned char)*p) || *p == '.' || *p == '-')) { if (!strncmp(p, "none", 4)) { p += 4; n++; continue; } return 0; } double x = num(&p); if (*p == '%') { p++; x = n == 3 ? x / 100 : hsl ? x / 100 : x * 2.55; } else if (!strncmp(p, "deg", 3)) p += 3; a[n++] = x; }
        if (n < 3) return 0; if (*p == ')') p++; while (SP(*p)) p++; if (*p) return 0; if (a[3] < 0.03) return 2;
        if (hsl) { double h = a[0] / 360, s = a[1], l = a[2]; while (h < 0) h += 1; while (h > 1) h -= 1; double q = l < 0.5 ? l * (1 + s) : l + s - l * s, pp = 2 * l - q; a[0] = 255 * hue(pp, q, h + 1.0 / 3); a[1] = 255 * hue(pp, q, h); a[2] = 255 * hue(pp, q, h - 1.0 / 3); }
        *rgb = mix(a[0], a[1], a[2], a[3]); return 1; }
    if (!strncmp(v, "ok", 2) || !strncmp(v, "color(", 6) || !strncmp(v, "lab(", 4) || !strncmp(v, "lch(", 4)) {
        const char *p = strchr(v, '('); if (!p) return 0; int kind = !strncmp(v, "oklch", 5) ? 0 : !strncmp(v, "oklab", 5) ? 1 : !strncmp(v, "lch", 3) ? 2 : !strncmp(v, "lab", 3) ? 3 : 4; p++; if (kind == 4) while (*p && !SP(*p)) p++; double a[4] = {0, 0, 0, 1}; int n = 0;
        while (*p && *p != ')' && n < 4) { while (SP(*p) || *p == '/' || *p == ',') p++; if (!strncmp(p, "none", 4)) { p += 4; n++; continue; } if (!(wb_isdigit((unsigned char)*p) || *p == '.' || *p == '-')) return 0; double x = num(&p); if (*p == '%') { p++; x /= 100; if (n < 3 && kind < 2 && n) x *= 0.4; if (kind == 2 || kind == 3) x *= n ? 125 : 100; if (n == 3) x = x > 1 ? x / 100 : x; } else while ((*p | 32) >= 'a' && (*p | 32) <= 'z') p++; a[n++] = x; } if (n < 3) return 0; if (a[3] < 0.03) return 2;
        double r[3]; if (kind == 4) { for (int i = 0; i < 3; i++) r[i] = a[i] * 255; } else { double L = a[0], A = a[1], B = a[2]; if (kind == 0 || kind == 2) { double h = a[2] * 3.14159265358979 / 180; A = a[1] * cos(h); B = a[1] * sin(h); } if (kind >= 2) { L = L / 100 * 0.94 + 0.05; A /= 330; B /= 330; }
            double l = L + 0.3963377774 * A + 0.2158037573 * B, m = L - 0.1055613458 * A - 0.0638541728 * B, z = L - 0.0894841775 * A - 1.2914855480 * B; l = l * l * l; m = m * m * m; z = z * z * z; r[0] = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * z; r[1] = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * z; r[2] = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * z; for (int i = 0; i < 3; i++) { double x = r[i] < 0 ? 0 : r[i] > 1 ? 1 : r[i]; r[i] = 255 * (x <= 0.0031308 ? 12.92 * x : 1.055 * pow(x, 1 / 2.4) - 0.055); } }
        *rgb = mix(r[0], r[1], r[2], a[3]); return 1; }
    if (!strncmp(v, "color-mix(", 10)) { const char *p = strchr(v, ','); if (!p) return 0; double sh[2] = {-1, -1}; uint32_t cc[2] = {0, 0}; double al[2] = {0, 0}; for (int i = 0; i < 2; i++) { if (*p == ',') p++; while (SP(*p)) p++; char b[120]; int k = 0, d = 0; while (*p && (d || (*p != ',' && *p != ')')) && k < 119) { if (*p == '(') d++; if (*p == ')') d--; b[k++] = *p++; } b[k] = 0; while (k && SP(b[k - 1])) b[--k] = 0; if (k && b[k - 1] == '%') { int j = k - 1; while (j && !SP(b[j - 1])) j--; const char *q = b + j; sh[i] = num(&q) / 100; while (j && SP(b[j - 1])) j--; b[j] = 0; } uint32_t x; int r = css_color(b, &x); if (!r) return 0; if (r == 1) { cc[i] = css_raw; al[i] = css_alpha; } }
        if (sh[0] < 0 && sh[1] < 0) sh[0] = sh[1] = 0.5; else if (sh[0] < 0) sh[0] = 1 - sh[1]; else if (sh[1] < 0) sh[1] = 1 - sh[0]; double A = al[0] * sh[0] + al[1] * sh[1]; if (A < 0.03) return 2; double r[3]; for (int i = 0; i < 3; i++) r[i] = ((cc[0] >> (16 - 8 * i) & 255) * al[0] * sh[0] + (cc[1] >> (16 - 8 * i) & 255) * al[1] * sh[1]) / A; *rgb = mix(r[0], r[1], r[2], A); return 1; }
    if (!strncmp(v, "transparent", 11) && (!v[11] || SP(v[11]))) return 2;
    if (!strncmp(v, "light-dark(", 11)) { char b[64]; const char *p = v + 11; int k = 0, d = 0; while (*p && k < 63 && (d || *p != ',')) { if (*p == '(') d++; if (*p == ')') d--; b[k++] = *p++; } b[k] = 0; return css_color(b, rgb); }
    char b[24]; int k = 0; while (v[k] && k < 23 && (v[k] | 32) >= 'a' && (v[k] | 32) <= 'z') { b[k] = (char)wb_tolower((unsigned char)v[k]); k++; } b[k] = 0; if (v[k] && !SP(v[k])) return 0;
    for (int i = 0; names[i].n; i++) if (!strcmp(names[i].n, b)) { *rgb = css_raw = names[i].c; css_alpha = 1; return 1; }
    return 0;
}
