/* WebBridge page model: node tree + a forgiving HTML parser (the parts of the HTML 5 algorithm that real pages need:
 * implied end tags, void elements, raw text, stray end tags, <template>). */
#include "wb_dom.h"

int sb_add(sbuf *b, const void *d, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 256; while (c < b->n + n + 1) c += c / 2 + 64;
        char *q = realloc(b->p, c); if (!q) return -1;
        b->p = q; b->cap = c;
    }
    memcpy(b->p + b->n, d, n); b->n += n; b->p[b->n] = 0; return 0;
}
int sb_str(sbuf *b, const char *s) { return sb_add(b, s, strlen(s)); }
int sb_ch(sbuf *b, int c) { char x = (char)c; return sb_add(b, &x, 1); }

/* ------------------------------------------------------------------ names */
static struct iname { struct iname *next; char s[1]; } *itab[4096];
const char *intern(const char *s, size_t n) {
    uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 16777619u;
    struct iname **p = &itab[(h ^ h >> 13) & 4095];
    for (struct iname *e = *p; e; e = e->next) if (!strncmp(e->s, s, n) && !e->s[n]) return e->s;
    struct iname *e = malloc(sizeof *e + n); memcpy(e->s, s, n); e->s[n] = 0; e->next = *p; *p = e; return e->s;
}
const char *intern_lc(const char *s, size_t n) {
    char b[128]; if (n > 127) n = 127;
    for (size_t i = 0; i < n; i++) b[i] = (char)wb_tolower((unsigned char)s[i]);
    return intern(b, n);
}
#define T(x) ({ static const char *t_; t_ ? t_ : (t_ = intern(x, sizeof x - 1)); })

/* ------------------------------------------------------------------ tree */
static void cc_drop(node *n);
static char *dupn(const char *s, size_t n) { char *p = malloc(n + 1); memcpy(p, s, n); p[n] = 0; return p; }
node *node_new(int type, const char *tag) { node *n = calloc(1, sizeof *n); n->type = type; n->tag = tag; n->ncls = -1; return n; }
void node_remove(node *n) {
    node *p = n->parent; if (!p) return;
    if (n->prev) n->prev->next = n->next; else p->first = n->next;
    if (n->next) n->next->prev = n->prev; else p->last = n->prev;
    n->parent = n->prev = n->next = 0;
}
void node_insert(node *p, node *n, node *before) {
    if (n->type == N_FRAGMENT && !n->is_shadow) { while (n->first) { node *c = n->first; node_remove(c); node_insert(p, c, before); } return; }
    for (node *a = p; a; a = a->parent) if (a == n) return;	/* never a cycle */
    node_remove(n); n->parent = p; n->next = before;
    if (before) { n->prev = before->prev; before->prev = n; } else { n->prev = p->last; p->last = n; }
    if (n->prev) n->prev->next = n; else p->first = n;
}
void node_free(node *n) {
    if (!n) return;
    node_remove(n);
    node *c; while ((c = n->first)) { if (c->refs) node_remove(c); else node_free(c); }
    if (n->refs) return;
    if (n->content) { if (n->content->refs) n->content->is_shadow = 0; else node_free(n->content); }
    for (attr *a = n->attrs, *x; a; a = x) { x = a->next; free(a->val); free(a); }
    free(n->cls); free(n->text); free(n);
}
const char *attr_get(const node *n, const char *name) { for (attr *a = n->attrs; a; a = a->next) if (a->name == name) return a->val; return 0; }
const char *attr_gets(const node *n, const char *name) { return attr_get(n, intern_lc(name, strlen(name))); }
void attr_set(node *n, const char *name, const char *val) {
    const char *in = intern_lc(name, strlen(name)); attr **p = &n->attrs; if (n->ncls >= 0) cc_drop(n);
    for (; *p; p = &(*p)->next) if ((*p)->name == in) { char *v = dupn(val, strlen(val)); free((*p)->val); (*p)->val = v; return; }
    attr *a = calloc(1, sizeof *a); a->name = in; a->val = dupn(val, strlen(val)); *p = a;
}
void attr_del(node *n, const char *name) {
    const char *in = intern_lc(name, strlen(name)); if (n->ncls >= 0) cc_drop(n);
    for (attr **p = &n->attrs; *p; p = &(*p)->next) if ((*p)->name == in) { attr *a = *p; *p = a->next; free(a->val); free(a); return; }
}
node *node_clone(const node *n, int deep) {
    node *c = node_new(n->type, n->tag); c->flags = n->flags; if (n->text) c->text = dupn(n->text, strlen(n->text));
    attr **t = &c->attrs; for (attr *a = n->attrs; a; a = a->next) { *t = calloc(1, sizeof **t); (*t)->name = a->name; (*t)->val = dupn(a->val, strlen(a->val)); t = &(*t)->next; }
    if (deep) for (node *k = n->first; k; k = k->next) node_insert(c, node_clone(k, 1), 0);
    if (n->content && !n->content->is_shadow) c->content = node_clone(n->content, 1);
    return c;
}
node *node_next(const node *n, const node *root) {
    if (n->first) return n->first;
    while (n != root) { if (n->next) return n->next; n = n->parent; if (!n) return 0; }
    return 0;
}
uint32_t str_hash(const char *s, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 16777619u; return h; }
static void cc_drop(node *n) { free(n->cls); n->cls = 0; n->ncls = -1; }
void node_cc(node *n) {
    cc_drop(n); n->ncls = 0; n->own = n->tag ? HBIT(str_hash(n->tag, strlen(n->tag))) : 0;
    const char *id = attr_get(n, T("id")), *v = attr_get(n, T("class")); if (id) n->own |= HBIT(str_hash(id, strlen(id))); if (!v) return;
    int k = 0; for (const char *p = v; *p; ) { while (wb_isspace((unsigned char)*p)) p++; if (*p) k++; while (*p && !wb_isspace((unsigned char)*p)) p++; }
    if (!k) return; n->cls = malloc((size_t)k * sizeof *n->cls);
    for (const char *p = v; *p; ) { while (wb_isspace((unsigned char)*p)) p++; const char *e = p; while (*e && !wb_isspace((unsigned char)*e)) e++;
        if (e > p) { struct clsent *c = &n->cls[n->ncls++]; c->h = str_hash(p, (size_t)(e - p)); c->off = (uint32_t)(p - v); c->len = (uint32_t)(e - p); n->own |= HBIT(c->h); } p = e; }
}
int has_class_h(const node *n, const char *cls, size_t l, uint32_t h) {
    if (!(node_ready(n)->own & HBIT(h))) return 0;
    for (int i = 0; i < n->ncls; i++) if (n->cls[i].h == h && n->cls[i].len == l && !memcmp(attr_get(n, T("class")) + n->cls[i].off, cls, l)) return 1;
    return 0;
}
int has_class(const node *n, const char *cls, size_t l) { return has_class_h(n, cls, l, str_hash(cls, l)); }
void node_text(const node *n, sbuf *out) { for (const node *k = n; k; k = node_next(k, n)) if (k->type == N_TEXT && k->text) sb_str(out, k->text); }
node *doc_find(node *doc, const char *tag) { for (node *k = doc; k; k = node_next(k, doc)) if (k->type == N_ELEMENT && k->tag == tag) return k; return 0; }

/* ------------------------------------------------------------------ character references */
static size_t put_utf8(char *o, unsigned c) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xc0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xe0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xf0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63)); o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63)); return 4;
}
static const struct { const char *n; unsigned short c; } ents[] = {
    {"amp",38},{"lt",60},{"gt",62},{"quot",34},{"apos",39},{"nbsp",160},{"iexcl",161},{"cent",162},{"pound",163},{"curren",164},{"yen",165},{"sect",167},
    {"uml",168},{"copy",169},{"ordf",170},{"laquo",171},{"not",172},{"shy",173},{"reg",174},{"macr",175},{"deg",176},{"plusmn",177},{"sup2",178},{"sup3",179},
    {"acute",180},{"micro",181},{"para",182},{"middot",183},{"cedil",184},{"sup1",185},{"ordm",186},{"raquo",187},{"frac14",188},{"frac12",189},{"frac34",190},
    {"iquest",191},{"Agrave",192},{"Aacute",193},{"Acirc",194},{"Atilde",195},{"Auml",196},{"Aring",197},{"AElig",198},{"Ccedil",199},{"Egrave",200},
    {"Eacute",201},{"Ecirc",202},{"Euml",203},{"Igrave",204},{"Iacute",205},{"Icirc",206},{"Iuml",207},{"ETH",208},{"Ntilde",209},{"Ograve",210},{"Oacute",211},
    {"Ocirc",212},{"Otilde",213},{"Ouml",214},{"times",215},{"Oslash",216},{"Ugrave",217},{"Uacute",218},{"Ucirc",219},{"Uuml",220},{"Yacute",221},{"szlig",223},
    {"agrave",224},{"aacute",225},{"acirc",226},{"atilde",227},{"auml",228},{"aring",229},{"aelig",230},{"ccedil",231},{"egrave",232},{"eacute",233},{"ecirc",234},
    {"euml",235},{"igrave",236},{"iacute",237},{"icirc",238},{"iuml",239},{"eth",240},{"ntilde",241},{"ograve",242},{"oacute",243},{"ocirc",244},{"otilde",245},
    {"ouml",246},{"divide",247},{"oslash",248},{"ugrave",249},{"uacute",250},{"ucirc",251},{"uuml",252},{"yacute",253},{"yuml",255},{"OElig",338},{"oelig",339},
    {"ndash",8211},{"mdash",8212},{"lsquo",8216},{"rsquo",8217},{"sbquo",8218},{"ldquo",8220},{"rdquo",8221},{"bdquo",8222},{"bull",8226},{"hellip",8230},
    {"prime",8242},{"lsaquo",8249},{"rsaquo",8250},{"euro",8364},{"trade",8482},{"larr",8592},{"uarr",8593},{"rarr",8594},{"darr",8595},{"minus",8722},
    {"ensp",8194},{"emsp",8195},{"thinsp",8201},{"zwnj",8204},{"zwj",8205},{"times",215},{"check",10003},{"star",9734},{"starf",9733},{"rsquor",8217},{"colon",58},
    {"comma",44},{"period",46},{"lpar",40},{"rpar",41},{"num",35},{"excl",33},{"quest",63},{"sol",47},{"lbrack",91},{"rbrack",93},{"NewLine",10},{"Tab",9},{0,0} };
#include "wb_ents.h"
size_t ent_decode(const char *s, size_t n, char *o) {
    size_t w = 0;
    for (size_t i = 0; i < n; ) {
        if (s[i] != '&') { o[w++] = s[i++]; continue; }
        size_t j = i + 1; unsigned c = 0; int ok = 0;
        if (j < n && s[j] == '#') {
            j++; int hex = j < n && (s[j] | 32) == 'x'; if (hex) j++;
            size_t st = j;
            for (; j < n && j < st + 8; j++) { int d = wb_tolower((unsigned char)s[j]);
                if (d >= '0' && d <= '9') c = c * (hex ? 16 : 10) + (unsigned)(d - '0'); else if (hex && d >= 'a' && d <= 'f') c = c * 16 + (unsigned)(d - 'a' + 10); else break; }
            ok = j > st; if (ok && j < n && s[j] == ';') j++;
            static const unsigned short w1252[32] = {8364,129,8218,402,8222,8230,8224,8225,710,8240,352,8249,338,141,381,143,144,8216,8217,8220,8221,8226,8211,8212,732,8482,353,8250,339,157,382,376};
            if (c >= 128 && c < 160) c = w1252[c - 128];
            if (!c || c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) c = 0xfffd;
        } else {
            while (j < n && j < i + 34 && ((s[j] | 32) >= 'a' && (s[j] | 32) <= 'z' || wb_isdigit((unsigned char)s[j]))) j++;
            if (j < n && s[j] == ';') { for (int k = 0; ents[k].n; k++) if (strlen(ents[k].n) == j - i - 1 && !memcmp(ents[k].n, s + i + 1, j - i - 1)) { c = ents[k].c; ok = 1; break; }
                if (!ok) { int lo = 0, hi = (int)(sizeof ents_all / sizeof *ents_all) - 1; size_t l = j - i - 1; while (lo <= hi) { int m = (lo + hi) / 2, d = strncmp(ents_all[m].n, s + i + 1, l); if (!d && ents_all[m].n[l]) d = 1; if (!d) { c = ents_all[m].c; ok = 1; break; } if (d < 0) lo = m + 1; else hi = m - 1; } }
                j++; }
            else if (j > i + 1 && (j >= n || s[j] != '=')) for (int k = 0; ents[k].n; k++) if ((ents[k].c >= 160 || k < 4) && ents[k].c < 256 && strlen(ents[k].n) == j - i - 1 && !memcmp(ents[k].n, s + i + 1, j - i - 1)) { c = ents[k].c; ok = 1; break; }	/* &copy 2026: the old names may do without the ; */
        }
        if (ok) { w += put_utf8(o + w, c); i = j; } else o[w++] = s[i++];
    }
    o[w] = 0; return w;
}

/* ------------------------------------------------------------------ parser */
static const char *t_html, *t_head, *t_body, *t_script, *t_style, *t_template, *t_p, *t_table;
static int in_set(const char *t, const char *set) {	/* set: " a b c " */
    size_t l = strlen(t); for (const char *p = set; (p = strstr(p, t)); p++) if (p[-1] == ' ' && p[l] == ' ') return 1; return 0;
}
static int is_void(const char *t) { return in_set(t, " area base br col embed hr img input link meta param source track wbr keygen basefont bgsound frame "); }
static int closes_p(const char *t) { return in_set(t, " address article aside blockquote center details dialog dir div dl fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 header hgroup hr main menu nav ol p pre section summary table ul "); }
static int head_only(const char *t) { return in_set(t, " base link meta title style script noscript template basefont bgsound "); }

typedef struct { node *root, *cur; int frag; } pstate;
static node *up_to(node *cur, const char *tag, const char *stop) {	/* nearest open element `tag`, not past one in stop */
    for (node *n = cur; n && n->type == N_ELEMENT; n = n->parent) { if (n->tag == tag) return n; if (stop && in_set(n->tag, stop)) return 0; }
    return 0;
}
static void ensure_body(pstate *s) {
    if (s->frag || s->cur->type == N_DOC || s->cur->tag == t_html || s->cur->tag == t_head) {
        if (s->frag) return;
        node *h = doc_find(s->root, t_html); if (!h) { h = node_new(N_ELEMENT, t_html); node_insert(s->root, h, 0); }
        node *b = 0; for (node *k = h->first; k; k = k->next) if (k->tag == t_body) b = k;
        if (!b) { b = node_new(N_ELEMENT, t_body); node_insert(h, b, 0); }
        s->cur = b;
    }
}
static void ensure_head(pstate *s) {
    node *h = doc_find(s->root, t_html); if (!h) { h = node_new(N_ELEMENT, t_html); node_insert(s->root, h, 0); }
    node *d = 0; for (node *k = h->first; k; k = k->next) if (k->tag == t_head) d = k;
    if (!d) { d = node_new(N_ELEMENT, t_head); node_insert(h, d, h->first); }
    s->cur = d;
}
static void add_text(pstate *s, const char *t, size_t n, int raw) {
    if (!n) return;
    if (!s->frag && (s->cur->type == N_DOC || s->cur->tag == t_html || s->cur->tag == t_head)) {
        size_t i = 0; while (i < n && wb_isspace((unsigned char)t[i])) i++;
        if (i == n) return;
        ensure_body(s);
    }
    node *x = node_new(N_TEXT, 0); x->text = malloc(n + 1);
    if (raw) { memcpy(x->text, t, n); x->text[n] = 0; } else ent_decode(t, n, x->text);
    node_insert(s->cur, x, 0);
}
static const char *ci_tag_end(const char *p, const char *end, const char *tag) {	/* "</tag" */
    size_t l = strlen(tag);
    for (; p + l + 2 <= end; p++) {
        p = memchr(p, '<', (size_t)(end - p)); if (!p || p + l + 2 > end) return 0;
        if (p[1] != '/') continue;
        size_t i = 0; while (i < l && wb_tolower((unsigned char)p[2 + i]) == tag[i]) i++;
        if (i == l && (p + l + 2 == end || wb_isspace((unsigned char)p[l + 2]) || p[l + 2] == '>' || p[l + 2] == '/')) return p;
    }
    return 0;
}
static void parse(pstate *s, const char *h, size_t n) {
    const char *p = h, *end = h + n;
    t_html = T("html"); t_head = T("head"); t_body = T("body"); t_script = T("script"); t_style = T("style"); t_template = T("template"); t_p = T("p"); t_table = T("table");
    while (p < end) {
        const char *lt = memchr(p, '<', (size_t)(end - p));
        if (!lt) { add_text(s, p, (size_t)(end - p), 0); break; }
        if (lt > p) add_text(s, p, (size_t)(lt - p), 0);
        p = lt;
        if (p + 1 >= end) break;
        if (p[1] == '!' || p[1] == '?') {
            const char *e;
            if (p + 3 < end && p[2] == '-' && p[3] == '-') {
                for (e = p + 4; e + 2 < end && !(e[0] == '-' && e[1] == '-' && e[2] == '>'); e++) {}
                node *c = node_new(N_COMMENT, 0); size_t cl = e > p + 4 ? (size_t)(e - p - 4) : 0; c->text = dupn(p + 4, cl); node_insert(s->cur, c, 0);
                p = e + 3 <= end ? e + 3 : end; continue;
            }
            e = memchr(p, '>', (size_t)(end - p)); if (!e) e = end;
            if (p[1] == '?' || (e - p > 2 && (p[2] | 32) != 'd' && p[2] != '[')) { const char *b = p[1] == '?' ? p + 1 : p + 2; node *c = node_new(N_COMMENT, 0); c->text = dupn(b, e > b ? (size_t)(e - b) : 0); node_insert(s->cur, c, 0); }	/* <?x>: a comment "?x" (Lit marks its places so) */
            p = e < end ? e + 1 : end; continue;
        }
        if (p[1] == '/') {
            const char *q = p + 2, *ns = q; while (q < end && *q != '>' && !wb_isspace((unsigned char)*q) && *q != '/') q++;
            const char *tag = intern_lc(ns, (size_t)(q - ns)); const char *gt = memchr(q, '>', (size_t)(end - q)); p = gt ? gt + 1 : end;
            if (tag == t_body || tag == t_html) continue;
            if (tag == t_head) { if (!s->frag) { node *hh = doc_find(s->root, t_html); if (hh) s->cur = hh; } continue; }
            node *o = up_to(s->cur, tag, tag == t_p || !closes_p(tag) ? " td th table template " : " template ");
            if (o) { node *par = o->parent; if (o->tag == t_template && 0) {} s->cur = par ? par : s->root; if (!s->frag && s->cur->type == N_DOC) s->cur = doc_find(s->root, t_html); }
            else if (tag == t_p) { ensure_body(s); node_insert(s->cur, node_new(N_ELEMENT, t_p), 0); }
            else if (tag == T("br")) { ensure_body(s); node_insert(s->cur, node_new(N_ELEMENT, tag), 0); }
            /* a template's contents hang off ->content: leaving it means going back to the template's parent */
            if (!o && tag == t_template) { node *f = s->cur; while (f && f->type != N_FRAGMENT) f = f->parent; if (f && f->js) { node *te = f->js; f->js = 0; s->cur = te->parent ? te->parent : s->root; } }
            continue;
        }
        if (!(((p[1] | 32) >= 'a') && ((p[1] | 32) <= 'z'))) { add_text(s, p, 1, 0); p++; continue; }
        const char *q = p + 1, *ns = q; while (q < end && *q != '>' && !wb_isspace((unsigned char)*q) && *q != '/') q++;
        const char *tag = intern_lc(ns, (size_t)(q - ns));
        node *e = node_new(N_ELEMENT, tag); attr **at = &e->attrs; int self = 0;
        while (q < end && *q != '>') {
            while (q < end && (wb_isspace((unsigned char)*q) || *q == '/')) { self = *q == '/'; q++; }
            if (q >= end || *q == '>') break;
            self = 0;
            const char *an = q; if (*q == '=') q++; while (q < end && *q != '=' && *q != '>' && *q != '/' && !wb_isspace((unsigned char)*q)) q++;
            const char *name = intern_lc(an, (size_t)(q - an)); const char *vs = q, *ve = q;
            const char *z = q; while (z < end && wb_isspace((unsigned char)*z)) z++;
            if (z < end && *z == '=') {
                q = z + 1; while (q < end && wb_isspace((unsigned char)*q)) q++;
                if (q < end && (*q == '"' || *q == '\'')) { char qc = *q++; vs = q; ve = memchr(q, qc, (size_t)(end - q)); if (!ve) ve = end; q = ve < end ? ve + 1 : end; }
                else { vs = q; while (q < end && !wb_isspace((unsigned char)*q) && *q != '>') q++; ve = q; }
            }
            if (attr_get(e, name)) continue;
            attr *a = calloc(1, sizeof *a); a->name = name; a->val = malloc((size_t)(ve - vs) + 1); ent_decode(vs, (size_t)(ve - vs), a->val); *at = a; at = &a->next;
        }
        p = q < end ? q + 1 : end;
        if (!s->frag && (tag == t_html || tag == t_body || tag == t_head)) {	/* merge into the one there is */
            if (tag == t_html) { node *x = doc_find(s->root, t_html); if (x) { if (!x->attrs) { x->attrs = e->attrs; e->attrs = 0; } node_free(e); } else node_insert(s->root, e, 0); s->cur = doc_find(s->root, t_html); }
            else if (tag == t_head) { ensure_head(s); if (s->cur && s->cur->tag == t_head && !s->cur->attrs) { s->cur->attrs = e->attrs; e->attrs = 0; } node_free(e); }
            else { node *x = doc_find(s->root, t_body); if (x) { if (!x->attrs) { x->attrs = e->attrs; e->attrs = 0; } node_free(e); s->cur = x; }
                   else { node *hh = doc_find(s->root, t_html); if (!hh) { hh = node_new(N_ELEMENT, t_html); node_insert(s->root, hh, 0); } node_insert(hh, e, 0); s->cur = e; } }
            continue;
        }
        if (!s->frag && (s->cur->type == N_DOC || s->cur->tag == t_html || s->cur->tag == t_head)) {
            node *b = doc_find(s->root, t_body);
            if (head_only(tag) && !b) { if (s->cur->tag != t_head) ensure_head(s); } else ensure_body(s);
        }
        /* implied end tags */
        node *o;
        if (closes_p(tag) && (o = up_to(s->cur, t_p, " td th table button object template caption li dd dt "))) s->cur = o->parent;
        if (tag == T("li")) { if ((o = up_to(s->cur, tag, " ul ol menu template "))) s->cur = o->parent; }
        else if (tag == T("dt") || tag == T("dd")) { if ((o = up_to(s->cur, T("dt"), " dl template ")) || (o = up_to(s->cur, T("dd"), " dl template "))) s->cur = o->parent; }
        else if (tag == T("option")) { if ((o = up_to(s->cur, tag, " select "))) s->cur = o->parent; }
        else if (tag == T("tr")) { if ((o = up_to(s->cur, tag, " table template "))) s->cur = o->parent; }
        else if (tag == T("td") || tag == T("th")) { if ((o = up_to(s->cur, T("td"), " table tr template ")) || (o = up_to(s->cur, T("th"), " table tr template "))) s->cur = o->parent; }
        else if (tag == T("tbody") || tag == T("thead") || tag == T("tfoot")) { if ((o = up_to(s->cur, T("tbody"), " table template ")) || (o = up_to(s->cur, T("thead"), " table template ")) || (o = up_to(s->cur, T("tfoot"), " table template "))) s->cur = o->parent; }
        else if (tag == T("a")) { if ((o = up_to(s->cur, tag, " td th table template "))) s->cur = o->parent; }
        if (s->cur->tag == t_table && (tag == T("tr") || tag == T("td") || tag == T("th"))) { node *b = node_new(N_ELEMENT, T("tbody")); node_insert(s->cur, b, 0); s->cur = b; }	/* what the page left out */
        if ((tag == T("td") || tag == T("th")) && s->cur->tag && in_set(s->cur->tag, " tbody thead tfoot ")) { node *r = node_new(N_ELEMENT, T("tr")); node_insert(s->cur, r, 0); s->cur = r; }
        node_insert(s->cur, e, 0);
        if (tag == t_script || tag == t_style || in_set(tag, " textarea title xmp iframe noembed noframes ")) {
            const char *ce = ci_tag_end(p, end, tag); if (!ce) ce = end;
            if (ce > p) { node *x = node_new(N_TEXT, 0); int raw = tag != T("textarea") && tag != T("title");
                x->text = malloc((size_t)(ce - p) + 1); if (raw) { memcpy(x->text, p, (size_t)(ce - p)); x->text[ce - p] = 0; } else ent_decode(p, (size_t)(ce - p), x->text);
                node_insert(e, x, 0); }
            const char *gt = ce < end ? memchr(ce, '>', (size_t)(end - ce)) : 0; p = gt ? gt + 1 : end;
            if (s->frag && tag == t_script) e->flags |= NF_SCRIPT_DONE;
            continue;
        }
        if (tag == t_template) {
            e->content = node_new(N_FRAGMENT, 0); e->content->js = e; s->cur = e->content;	/* ->js: the way back, cleared at the end tag */
            continue;
        }
        if (is_void(tag) || (self && (up_to(e->parent, T("svg"), 0) || tag == T("svg") || up_to(e->parent, T("math"), 0)))) continue;
        s->cur = e;
    }
    for (node *f = s->cur; f; f = f->parent) if (f->type == N_FRAGMENT && f->js) { node *te = f->js; f->js = 0; f = te; }
}
node *html_parse(const char *h, size_t n) {
    node *d = node_new(N_DOC, 0); pstate s = { d, d, 0 }; parse(&s, h, n);
    ensure_head(&s); s.cur = d; ensure_body(&s); return d;
}
void html_parse_into(node *parent, const char *h, size_t n) { pstate s = { parent, parent, 1 }; parse(&s, h, n); }

/* ------------------------------------------------------------------ plain serializer (innerHTML) */
static void esc(sbuf *o, const char *t, int in_attr) {
    const char *s = t; for (; *t; t++) { const char *r = *t == '&' ? "&amp;" : *t == '<' && !in_attr ? "&lt;" : *t == '>' && !in_attr ? "&gt;" : *t == '"' && in_attr ? "&quot;" : 0;
        if (r) { sb_add(o, s, (size_t)(t - s)); sb_str(o, r); s = t + 1; } }
    sb_add(o, s, (size_t)(t - s));
}
void html_serialize(const node *n, sbuf *o, int outer) {
    if (n->type == N_TEXT) { if (!n->text) return; if (n->parent && n->parent->tag && in_set(n->parent->tag, " script style xmp iframe noembed noframes ")) sb_str(o, n->text); else esc(o, n->text, 0); return; }
    if (n->type == N_COMMENT) { sb_str(o, "<!--"); sb_str(o, n->text ? n->text : ""); sb_str(o, "-->"); return; }
    if (n->type == N_ELEMENT && outer) { sb_ch(o, '<'); sb_str(o, n->tag); for (attr *a = n->attrs; a; a = a->next) { sb_ch(o, ' '); sb_str(o, a->name); sb_str(o, "=\""); esc(o, a->val, 1); sb_ch(o, '"'); } sb_ch(o, '>'); }
    if (n->content && !n->content->is_shadow) html_serialize(n->content, o, 0);
    for (node *k = n->first; k; k = k->next) html_serialize(k, o, 1);
    if (n->type == N_ELEMENT && outer && !is_void(n->tag)) { sb_str(o, "</"); sb_str(o, n->tag); sb_ch(o, '>'); }
}
