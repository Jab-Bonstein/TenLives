/* Letters: which font each one comes from (the site's own fonts first, then the Mac's, the way a current browser on a Mac picks them), how wide
 * it is, and how a line of text is written for Internet Explorer: under the names text/ie_text.c knows. Included by wb_layout.c. */
#include "wb_fonts.h"
#include "../text/wt_font.h"
typedef struct wfont { wfile *f; wt_face *w; int wght, fake; double px, a, d, g; struct wfont *next; } wfont;
typedef struct { wfont *w; int g; float adv; } letter;	/* adv in em */
typedef struct { const ffdef **d; int nd; const char *loc; int wt, fake, icon; } fent;	/* one name of a font-family list */
typedef struct fstk { const char *fams; int wt, ital, n; fent *e; struct fstk *next; } fstk;
typedef struct tf { fstk *s; double px; letter c[0x180]; unsigned char known[0x180]; struct { unsigned cp; letter l; } *more; int nmore, cmore; int as, de, ld, icon; struct tf *next; } tf;
static wfont *wfonts; static fstk *fstks; static tf *tfs[64]; static int tf_gen = 1, wt_on = -1; static const ffdef *f_defs; const ffdef *css_faces(css *c); const char *wb_page_url(void);

/* ---- the Mac's own fonts */
#define LF "/Library/Fonts/"
#define SF "/System/Library/Fonts/"
static const struct { const char *fam; short wt, ital; const char *at; } lfaces[] = {
    {"helvetica", 400, 0, SF "Helvetica.dfont#d0"}, {"helvetica", 700, 0, SF "Helvetica.dfont#d1"}, {"times", 400, 0, SF "Times.dfont#d0"}, {"times", 700, 0, SF "Times.dfont#d1"}, {"times", 700, 1, SF "Times.dfont#d2"}, {"times", 400, 1, SF "Times.dfont#d3"},
    {"courier", 400, 0, SF "Courier.dfont#d0"}, {"courier", 700, 0, SF "Courier.dfont#d1"}, {"lucida grande", 400, 0, SF "LucidaGrande.dfont#d0"}, {"lucida grande", 700, 0, SF "LucidaGrande.dfont#d1"}, {"geneva", 400, 0, SF "Geneva.dfont#d0"}, {"monaco", 400, 0, SF "Monaco.dfont#d0"},
    {"helvetica neue", 100, 0, LF "HelveticaNeue.dfont#d0"}, {"helvetica neue", 100, 1, LF "HelveticaNeue.dfont#d1"}, {"helvetica neue", 300, 0, LF "HelveticaNeue.dfont#d2"}, {"helvetica neue", 300, 1, LF "HelveticaNeue.dfont#d5"}, {"helvetica neue", 400, 0, LF "HelveticaNeue.dfont#d8"}, {"helvetica neue", 400, 1, LF "HelveticaNeue.dfont#d6"}, {"helvetica neue", 700, 0, LF "HelveticaNeue.dfont#d4"}, {"helvetica neue", 700, 1, LF "HelveticaNeue.dfont#d7"},
    {"helvetica neue condensed", 700, 0, LF "HelveticaNeue.dfont#d9"}, {"helvetica neue condensed", 900, 0, LF "HelveticaNeue.dfont#d3"},
    {"arial", 400, 0, LF "Arial#r0"}, {"arial", 700, 0, LF "Arial#r1"}, {"arial", 400, 1, LF "Arial#r2"}, {"arial", 700, 1, LF "Arial#r3"}, {"arial black", 900, 0, LF "Arial Black#r0"}, {"arial narrow", 400, 0, LF "Arial Narrow#r0"}, {"arial narrow", 700, 0, LF "Arial Narrow#r1"}, {"arial narrow", 400, 1, LF "Arial Narrow#r2"}, {"arial narrow", 700, 1, LF "Arial Narrow#r3"}, {"arial rounded mt bold", 700, 0, LF "Arial Rounded Bold#r0"},
    {"verdana", 400, 0, LF "Verdana#r0"}, {"verdana", 700, 0, LF "Verdana#r1"}, {"verdana", 400, 1, LF "Verdana#r2"}, {"verdana", 700, 1, LF "Verdana#r3"}, {"georgia", 400, 0, LF "Georgia#r0"}, {"georgia", 700, 0, LF "Georgia#r1"}, {"georgia", 400, 1, LF "Georgia#r2"}, {"georgia", 700, 1, LF "Georgia#r3"},
    {"times new roman", 400, 0, LF "Times New Roman#r0"}, {"times new roman", 700, 0, LF "Times New Roman#r1"}, {"times new roman", 400, 1, LF "Times New Roman#r2"}, {"times new roman", 700, 1, LF "Times New Roman#r3"}, {"trebuchet ms", 400, 0, LF "Trebuchet MS#r0"}, {"trebuchet ms", 700, 0, LF "Trebuchet MS#r1"}, {"trebuchet ms", 400, 1, LF "Trebuchet MS#r2"}, {"trebuchet ms", 700, 1, LF "Trebuchet MS#r3"},
    {"courier new", 400, 0, LF "Courier New#r0"}, {"courier new", 700, 0, LF "Courier New#r1"}, {"courier new", 400, 1, LF "Courier New#r2"}, {"courier new", 700, 1, LF "Courier New#r3"}, {"comic sans ms", 400, 0, LF "Comic Sans MS#r0"}, {"comic sans ms", 700, 0, LF "Comic Sans MS#r1"},
    {"gill sans", 300, 0, LF "GillSans.dfont#d0"}, {"gill sans", 700, 0, LF "GillSans.dfont#d1"}, {"gill sans", 300, 1, LF "GillSans.dfont#d2"}, {"gill sans", 400, 1, LF "GillSans.dfont#d3"}, {"gill sans", 700, 1, LF "GillSans.dfont#d4"}, {"gill sans", 400, 0, LF "GillSans.dfont#d5"}, {"futura", 500, 0, LF "Futura.dfont#d0"}, {"futura", 500, 1, LF "Futura.dfont#d3"},
    {"optima", 400, 0, LF "Optima.dfont#d0"}, {"optima", 700, 0, LF "Optima.dfont#d1"}, {"optima", 900, 0, LF "Optima.dfont#d2"}, {"optima", 400, 1, LF "Optima.dfont#d3"}, {"optima", 700, 1, LF "Optima.dfont#d4"}, {"didot", 400, 0, LF "Didot.dfont#d0"}, {"didot", 700, 0, LF "Didot.dfont#d1"}, {"didot", 400, 1, LF "Didot.dfont#d2"},
    {"baskerville", 400, 0, LF "Baskerville.dfont#d0"}, {"baskerville", 700, 0, LF "Baskerville.dfont#d1"}, {"baskerville", 400, 1, LF "Baskerville.dfont#d2"}, {"baskerville", 700, 1, LF "Baskerville.dfont#d3"}, {"baskerville", 600, 0, LF "Baskerville.dfont#d4"}, {"baskerville", 600, 1, LF "Baskerville.dfont#d5"},
    {"american typewriter", 400, 0, LF "AmericanTypewriter.dfont#d0"}, {"american typewriter", 300, 0, LF "AmericanTypewriter.dfont#d2"}, {"american typewriter", 700, 0, LF "AmericanTypewriter.dfont#d4"}, {"copperplate", 400, 0, LF "Copperplate.dfont#d0"}, {"copperplate", 300, 0, LF "Copperplate.dfont#d1"}, {"copperplate", 700, 0, LF "Copperplate.dfont#d2"}, {"papyrus", 400, 0, LF "Papyrus.dfont#d0"}, {"marker felt", 400, 0, LF "MarkerFelt.dfont#d0"}, {"marker felt", 700, 0, LF "MarkerFelt.dfont#d1"}, {"zapfino", 400, 0, LF "Zapfino.dfont#d0"}, {"big caslon", 500, 0, LF "BigCaslon.dfont#d0"}, {"herculanum", 400, 0, LF "Herculanum.dfont#d0"}, {"brush script mt", 400, 0, LF "Brush Script#r0"}, {"webdings", 400, 0, LF "Webdings#r0"},
    {"zapf dingbats", 400, 0, SF "ZapfDingbats.dfont#d0"}, {"symbol", 400, 0, SF "Symbol.dfont#d0"}, {"osaka", 400, 0, SF "Osaka.dfont#d0"}, {"hiragino", 300, 0, SF "\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xad\xe3\x82\x99\xe3\x83\x8e\xe8\xa7\x92\xe3\x82\xb3\xe3\x82\x99 Pro W3.otf#o0"}, {"hiragino", 600, 0, SF "\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xad\xe3\x82\x99\xe3\x83\x8e\xe8\xa7\x92\xe3\x82\xb3\xe3\x82\x99 Pro W6.otf#o0"},
    {"hiragino mincho", 300, 0, SF "\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xad\xe3\x82\x99\xe3\x83\x8e\xe6\x98\x8e\xe6\x9c\x9d Pro W3.otf#o0"}, {"hiragino mincho", 600, 0, SF "\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xad\xe3\x82\x99\xe3\x83\x8e\xe6\x98\x8e\xe6\x9c\x9d Pro W6.otf#o0"},
};
#define NLF ((int)(sizeof lfaces / sizeof lfaces[0]))
static const struct { const char *n, *to; } falias[] = {	/* names every Mac answers to today -> what this one has; what a Mac does not have (Segoe UI, Roboto ...) is passed over like there */
    {"sans-serif", "helvetica"}, {"serif", "times"}, {"monospace", "monaco"}, {"-apple-system", "helvetica neue"}, {"blinkmacsystemfont", "helvetica neue"}, {"system-ui", "helvetica neue"}, {"menlo", "monaco"}, {"andale mono", "monaco"}, {"sf mono", "monaco"}, {"-webkit-body", "times"},
    {"sf pro text", "helvetica neue"}, {"sf pro display", "helvetica neue"}, {"sf pro", "helvetica neue"}, {"avenir", "helvetica neue"}, {"avenir next", "helvetica neue"}, {"tahoma", "lucida grande"}, {"impact", "helvetica neue condensed"}, {"palatino", "baskerville"}, {"charter", "georgia"}, {"iowan old style", "baskerville"}, {"cochin", "baskerville"}, {"hoefler text", "baskerville"}, {"helveticaneue", "helvetica neue"}, {"helveticaneue-light", "helvetica neue"}, {"helvetica neue light", "helvetica neue"}, {"arialmt", "arial"}, {"arial unicode ms", "arial"}, {"cursive", "comic sans ms"}, {"fantasy", "papyrus"},
    {"hiragino kaku gothic pro", "hiragino"}, {"hiragino kaku gothic pron", "hiragino"}, {"hiragino sans", "hiragino"}, {"hiragino sans gb", "hiragino"}, {"pingfang sc", "hiragino"}, {"pingfang tc", "hiragino"}, {"pingfang hk", "hiragino"}, {"heiti sc", "hiragino"}, {"hiragino mincho pro", "hiragino mincho"}, {"hiragino mincho pron", "hiragino mincho"}, {"yumincho", "hiragino mincho"}, {"yugothic", "hiragino"},
};
static int wt_far(int want, int ital, int lo, int hi, int it) {	/* how far a face is from what is asked for (CSS Fonts: font matching) */
    int d; if (want >= lo && want <= hi) d = 0; else if (want >= 400 && want <= 500) d = lo > want && lo <= 500 ? lo - want : hi < want ? 1000 + want - hi : 2000 + lo - want; else if (want < 400) d = hi < want ? want - hi : 1000 + lo - want; else d = lo > want ? lo - want : 1000 + want - hi; return d + (!!ital != !!it ? 100000 : 0);
}
/* the fonts of the Mac that made the drive (text/mac_fonts.py), if they were taken along: "name|lowest|highest weight|italic|file" lines, sorted */
static const struct { const char *n, *to; } palias[] = { {"sans-serif", "helvetica"}, {"serif", "times"}, {"monospace", "menlo"}, {"-apple-system", "system font"}, {"blinkmacsystemfont", "system font"}, {"system-ui", "system font"}, {"cursive", "apple chancery"}, {"fantasy", "papyrus"}, {"-webkit-body", "times"},
    {"pingfang sc", "hiragino sans gb"}, {"pingfang tc", "hiragino sans gb"}, {"pingfang hk", "hiragino sans gb"}, {"heiti sc", "hiragino sans gb"}, {"heiti tc", "hiragino sans gb"}, {"hiragino", "hiragino sans"}, {"arial unicode", "arial unicode ms"} };
typedef struct { const char *n, *f; short lo, hi; char it; } pface; static pface *pf_; static int npf = -1; static char pf_dir[200];
static void pack_load(void) {
    npf = 0; const char *d = "/Library/TenLives/Fonts"; char p[240];
#ifndef CHEETAH
    d = getenv("WB_MACFONTS") ? getenv("WB_MACFONTS") : "build/macfonts";
#endif
    snprintf(pf_dir, sizeof pf_dir, "%s", d); snprintf(p, sizeof p, "%s/index", d); int fd = open(p, O_RDONLY, 0); if (fd < 0) return; size_t cap = 60000, n = 0; char *b = malloc(cap + 1); long k; while ((k = read(fd, b + n, cap - n)) > 0) { n += (size_t)k; if (n == cap) { cap *= 2; b = realloc(b, cap + 1); } } close(fd); b[n] = 0; int c = 0; for (char *q = b; *q; q++) if (*q == '\n') c++; pf_ = malloc((size_t)(c + 1) * sizeof *pf_);
    for (char *q = b; *q; ) { char *e = strchr(q, '\n'), *a[5]; int i = 0; if (e) *e = 0; for (char *r = q; r && i < 5; r = strchr(r, '|') ? strchr(r, '|') + 1 : 0) a[i++] = r; if (i == 5) { for (int j = 1; j < 5; j++) a[j][-1] = 0; pf_[npf++] = (pface){a[0], a[4], (short)atoi(a[1]), (short)atoi(a[2]), (char)atoi(a[3])}; } if (!e) break; q = e + 1; }
}
static int ent_pack(fent *e, const char *n, int wt, int ital) {
    if (npf < 0) pack_load(); if (!npf) return 0; for (size_t i = 0; i < sizeof palias / sizeof palias[0]; i++) if (!strcmp(palias[i].n, n)) { n = palias[i].to; break; } int lo = 0, hi = npf; while (lo < hi) { int m = (lo + hi) / 2; if (strcmp(pf_[m].n, n) < 0) lo = m + 1; else hi = m; } int b = -1, bd = 1 << 30; for (int i = lo; i < npf && !strcmp(pf_[i].n, n); i++) { int d = wt_far(wt, ital, pf_[i].lo, pf_[i].hi, pf_[i].it); if (d < bd) { bd = d; b = i; } } if (b < 0) return 0;
    memset(e, 0, sizeof *e); size_t ul = strlen(pf_dir) + strlen(pf_[b].f) + 14; char *u = al(ul); snprintf(u, ul, "local:%s/%s#f0", pf_dir, pf_[b].f); e->loc = u; e->wt = wt < pf_[b].lo ? pf_[b].lo : wt > pf_[b].hi ? pf_[b].hi : wt; e->fake = (wt >= 600 && pf_[b].hi < 600 ? 1 : 0) | (ital && !pf_[b].it ? 2 : 0); return 1;
}
static int ent_local(fent *e, const char *n, int wt, int ital) {
    if (ent_pack(e, n, wt, ital)) return 1;
    if (!npf) for (size_t i = 0; i < sizeof falias / sizeof falias[0]; i++) if (!strcmp(falias[i].n, n)) { n = falias[i].to; break; } int b = -1, bd = 1 << 30; for (int i = 0; i < NLF; i++) if (!strcmp(lfaces[i].fam, n)) { int d = wt_far(wt, ital, lfaces[i].wt, lfaces[i].wt, lfaces[i].ital); if (d < bd) { bd = d; b = i; } } if (b < 0) return 0;
    memset(e, 0, sizeof *e); size_t ul = strlen(lfaces[b].at) + 8; char *u = al(ul); snprintf(u, ul, "local:%s", lfaces[b].at); e->loc = u; e->wt = lfaces[b].wt; e->fake = (wt >= 600 && lfaces[b].wt < 600 ? 1 : 0) | (ital && !lfaces[b].ital ? 2 : 0); return 1;
}
static int ent_web(fent *e, const char *n, int wt, int ital) {
    const ffdef *b = 0; int bd = 1 << 30, k = 0; for (const ffdef *d = f_defs; d; d = d->next) if (!strcmp(d->fam, n)) { int z = wt_far(wt, ital, d->wlo, d->whi, d->ital); if (z < bd) { bd = z; b = d; } } if (!b) return 0; for (const ffdef *d = f_defs; d; d = d->next) if (!strcmp(d->fam, n) && d->wlo == b->wlo && d->whi == b->whi && d->ital == b->ital) k++;
    memset(e, 0, sizeof *e); e->d = al((size_t)k * sizeof *e->d); for (const ffdef *d = f_defs; d; d = d->next) if (!strcmp(d->fam, n) && d->wlo == b->wlo && d->whi == b->whi && d->ital == b->ital) e->d[e->nd++] = d;	/* the last rule comes first in the list */
    e->wt = wt < b->wlo ? b->wlo : wt > b->whi ? b->whi : wt; e->fake = (wt >= 600 && b->whi < 600 ? 1 : 0) | (ital && !b->ital ? 2 : 0); e->icon = strstr(n, "icon") || strstr(n, "symbol") || strstr(n, "awesome") || strstr(n, "glyph"); return 1;
}
static fstk *stk_of(const char *fams, int wt, int ital) {
    for (fstk *s = fstks; s; s = s->next) if (s->wt == wt && s->ital == ital && (s->fams == fams || !strcmp(s->fams, fams))) return s; fstk *s = al(sizeof *s); s->fams = fams; s->wt = wt; s->ital = ital; s->next = fstks; fstks = s; s->e = al(24 * sizeof *s->e);
    for (const char *p = fams; *p && s->n < 22; ) { while (SP(*p) || *p == ',') p++; char w[80], q = 0; int k = 0; if (*p == '"' || *p == '\'') q = *p++; while (*p && (q ? *p != q : *p != ',')) { if (k < 79) w[k++] = (char)wb_tolower((unsigned char)*p); p++; } if (q && *p) p++; while (*p && *p != ',') p++; while (k && SP(w[k - 1])) k--; w[k] = 0; if (!k) continue; if (ent_web(&s->e[s->n], w, wt, ital) || ent_local(&s->e[s->n], w, wt, ital)) s->n++; }
    if (ent_local(&s->e[s->n], "times", wt, ital)) s->n++; return s;
}
static wfont *wfont_of(wfile *f, int wght, int fake, double px) {
    double lo, hi; int op = wt_axis(f->d, f->n, "opsz", &lo, &hi); if (!op) px = 0; for (wfont *w = wfonts; w; w = w->next) if (w->f == f && w->wght == wght && w->fake == fake && w->px == px) return w->w ? w : 0;
    wfont *w = calloc(1, sizeof *w); w->f = f; w->wght = wght; w->fake = fake; w->px = px; w->next = wfonts; wfonts = w; w->w = wt_open(f->d, f->n, wght, px, fake); if (!w->w) return 0; wt_vmetrics(w->w, &w->a, &w->d, &w->g); return w;
}
static int in_range(const ffdef *d, unsigned c) { if (!d->nr) return 1; for (int i = 0; i < d->nr; i++) if (c >= d->r[2 * i] && c <= d->r[2 * i + 1]) return 1; return 0; }
static wfile *def_file(const ffdef *d) { if (strncmp(d->src, "data:", 5) && (d->src[0] == '/' || !strstr(d->src, "://"))) { sbuf b = {0}; url_resolve(G->base, d->src, &b); ((ffdef *)d)->src = intern(b.p ? b.p : "", b.n); free(b.p); } return wbf_open(d->src, wb_page_url()); }
static int blank_cp(unsigned c) { return c == 0x200b || c == 0x200c || c == 0x200d || c == 0x200e || c == 0x200f || c == 0x2060 || c == 0xfeff || c == 0xad || (c >= 0xfe00 && c < 0xfe10) || (c >= 0x202a && c < 0x202f) || c < 0x20; }
static letter find_letter(tf *t, unsigned c) {
    letter l = {0, 0, 0}; if (blank_cp(c)) return l; if (c == 0xa0) c = ' '; static const char *const last[] = {"lucida grande", "apple symbols", "zapf dingbats", "hiragino", "hiragino sans gb", "geneva", "osaka", "apple sd gothic neo", "arial unicode ms"}; enum { NL = sizeof last / sizeof last[0] };
    for (int i = 0; i < t->s->n + NL; i++) { fent *e, tmp; if (i < t->s->n) e = &t->s->e[i]; else { if (c >= 0x1f000 || (c >= 0xe000 && c < 0xf900) || (c >= 0x590 && c < 0x1e00 && !(c >= 0x10a0 && c < 0x1200))) break; if (!ent_local(&tmp, last[i - t->s->n], t->s->wt, 0)) continue; e = &tmp; }
        for (int k = 0; k < (e->d ? e->nd : 1); k++) { if (e->d && !in_range(e->d[k], c)) continue; wfile *f = e->d ? def_file(e->d[k]) : wbf_open(e->loc, 0); if (f->state != 1) continue; wfont *w = wfont_of(f, e->wt, e->fake, t->px); if (!w) continue; int g = wt_gid(w->w, c); if (!g) continue; l.w = w; l.g = g; l.adv = (float)wt_adv(w->w, g); return l; } }
    if (c >= 0x2000 && c <= 0x200a) { static const float sw[11] = {.5f, 1, .5f, 1, .333f, .25f, .167f, .556f, .278f, .2f, .1f}; l.adv = sw[c - 0x2000]; } else if (c == 0x202f || c == 0x205f) l.adv = .2f; else if (c < 0x1f000 && !(c >= 0x2600 && c < 0x2c00) && !(c >= 0xe000 && c < 0xf900)) l.adv = .5f; return l;	/* nothing has it: a gap (none for emoji) */
}
static const letter *letter_of(tf *t, unsigned c) {
    if (c < 0x180) { if (!t->known[c]) { t->c[c] = find_letter(t, c); t->known[c] = 1; } return &t->c[c]; } for (int i = 0; i < t->nmore; i++) if (t->more[i].cp == c) { if (i > 4) { typeof(t->more[0]) x = t->more[i]; t->more[i] = t->more[i / 2]; t->more[i / 2] = x; i /= 2; } return &t->more[i].l; }
    if (t->nmore == t->cmore) { t->cmore = t->cmore ? t->cmore * 2 : 16; t->more = realloc(t->more, (size_t)t->cmore * sizeof *t->more); } t->more[t->nmore].cp = c; t->more[t->nmore].l = find_letter(t, c); return &t->more[t->nmore++].l;
}
static void tf_reset(void) { for (int i = 0; i < 64; i++) { for (tf *t = tfs[i], *n; t; t = n) { n = t->next; free(t->more); free(t); } tfs[i] = 0; } tf_gen++; }
static void text_end(void) { tf_reset(); for (wfont *w = wfonts, *n; w; w = n) { n = w->next; if (w->w) wt_close(w->w); free(w); } wfonts = 0; fstks = 0; f_defs = 0; }
static tf *tf_of(const tst *ct) {
    tst *t = (tst *)ct; if (t->tf && t->tfg == tf_gen) return t->tf; double px = R(t->px * 10) / 10.0; if (px > 999) px = 999; unsigned h = ((unsigned)(size_t)t->fams >> 3 ^ (unsigned)t->wt * 7u ^ (unsigned)(px * 10) * 31u ^ (unsigned)t->ital) & 63; fstk *s = stk_of(t->fams, t->wt, t->ital); tf *q; for (q = tfs[h]; q; q = q->next) if (q->s == s && q->px == px) break;
    if (!q) { q = calloc(1, sizeof *q); q->s = s; q->px = px; q->next = tfs[h]; tfs[h] = q; q->icon = s->n && s->e[0].icon; const letter *l = letter_of(q, ' '); wfont *w = l->w; if (w) { q->as = R(w->a * px); q->de = R(w->d * px); q->ld = R(w->g * px); const char *u = w->f->url; if (!strncmp(u, "local:", 6) && (strstr(u, "/Helvetica.") || strstr(u, "/Helvetica-") || strstr(u, "/Times.") || strstr(u, "/Times-") || strstr(u, "/Courier.") || strstr(u, "/Courier-"))) q->as += (int)((q->as + q->de) * 0.15 + 0.5); /* what browsers on a Mac do with these three */ } else { q->as = R(px * 0.8); q->de = R(px * 0.2); } }
    t->tf = q; t->tfg = tf_gen; return q;
}
static double ls_of(const tst *t) { double z = R(t->ls * 20) / 20.0; return z > 24.9 ? 24.9 : z < -24.9 ? -24.9 : z; }
static double cp_w(unsigned c, const tst *t) { if (!wt_on) return old_cp_w(c, t); if (blank_cp(c)) return 0; tf *f = tf_of(t); const letter *l = letter_of(f, c); return l->adv * f->px + (l->w || l->adv ? ls_of(t) : 0); }
/* an icon written as a word ("search"): the picture its font has for it */
static int icon_word(tf *f, const char *s, int n, letter *o) {
    int g[60], k = 0, used = 0; wfont *w = 0; if (!f->icon || n < 2 || n > 59) return 0; for (int i = 0; i < n; i++) { const letter *l = letter_of(f, (unsigned char)s[i]); if (!l->w || (w && l->w != w)) return 0; w = l->w; g[k++] = l->g; } int q = wt_liga(w->w, g, k, &used); if (!q || used != k) return 0; o->w = w; o->g = q; o->adv = (float)wt_adv(w->w, q); return 1;
}
static double txt_w(const char *s, int n, const tst *t) {
    if (!wt_on) return old_txt_w(s, n, t); if (t->px < 1 || t->gone || n < 1) return 0; tf *f = tf_of(t); letter o; if (f->icon && icon_word(f, s, n, &o)) return o.adv * f->px; double w = 0, ls = ls_of(t); const letter *p = 0; const char *e = s + n;
    while (s < e) { unsigned c = get_cp(&s); if (blank_cp(c)) continue; const letter *l = letter_of(f, c); if (p && l->w && p->w == l->w) w += wt_kern(l->w->w, p->g, l->g) * f->px; w += l->adv * f->px + (l->w || l->adv ? ls : 0); p = c == ' ' || c == 0xa0 || !l->w ? 0 : l; if (p && c >= 0x180) { static letter keep[2]; static int kk; kk ^= 1; keep[kk] = *l; p = &keep[kk]; } } return w;
}
/* ---- all fonts the page's letters need, before anything is measured */
static void want_text(const char *s, const tst *t) { if (t->hid || t->gone || t->px < 1) return; tf *f = tf_of(t); while (*s) { unsigned c = get_cp(&s); if (c >= 0x180 || !f->known[c]) letter_of(f, c); } }
static void want_box(box *b) { if (b->kind == K_TEXT && b->txt) want_text(b->txt, b->t); if (b->li) want_text(b->li == 2 ? "0123456789." : "\xe2\x80\xa2", b->t); for (box *k = b->first; k; k = k->next) want_box(k); }
int late_fonts;
int wt_can(void) {
    if (wt_on < 0) {
#ifdef CHEETAH
        wt_on = access("/usr/libexec/webtext", 4) == 0;
#else
        wt_on = !getenv("WB_NOWT");
#endif
    } return wt_on;
}
static void fonts_want(box *root) {
    late_fonts = 0; if (!wt_can()) return; wbf_tidy(); f_defs = css_faces(C); want_box(root);
}
static void fonts_wait(box *root, long long t0) {	/* what is still missing after that long is left out */
    if (!wt_on) return; for (int i = 0; i < 3; i++) { long long l = t0 + (i ? 3300 : 2600) - now_ms_out(); int k = wbf_wait(l > 0 ? (int)l : 1); tf_reset(); want_box(root); if (k || !wbf_wait(0)) break; } tf_reset(); want_box(root); late_fonts = wbf_wait(0);
}

/* ---- a line of text for Internet Explorer: one placed piece per font */
static int plain_cp(unsigned c) { static unsigned char is[0x100]; static int done; if (!done) { done = 1; for (int i = 0x20; i < 0x7f; i++) is[i] = 1; for (int i = 0; i < 128; i++) if (macroman[i] > 0xa0 && macroman[i] < 0x100 && macroman[i] != 0xad) is[macroman[i]] = 1; } if (c < 0x100) return is[c]; return c == 0x2022 || (c >= 0x201c && c <= 0x201e) || c == 0x2018 || c == 0x2019 || c == 0x201a || c == 0x2013 || c == 0x2014 || c == 0x2026 || c == 0x2122 || c == 0x2020 || c == 0x2021 || c == 0x2030 || c == 0x2039 || c == 0x203a || c == 0x152 || c == 0x153 || c == 0x178 || c == 0x192; }
typedef struct { wfont *w; unsigned base; double x, x1; sbuf s; int sp; } trun;
#ifdef CHEETAH
#define FF_NEW ((void)0)
#endif
#ifndef CHEETAH
static struct { uint32_t id; int bold; } ff_out[200]; static int nff_out;
#define FF_NEW (nff_out = 0)
static void ff_use(uint32_t id, int bold) { for (int i = 0; i < nff_out; i++) if (ff_out[i].id == id && ff_out[i].bold == bold) return; if (nff_out == 200) return; ff_out[nff_out].id = id; ff_out[nff_out++].bold = bold; char c[200]; snprintf(c, sizeof c, "@font-face{font-family:wt%08x%s;src:url(/__wb/font/%08x);font-weight:%s;}\n", (unsigned)id, bold ? "b" : "", (unsigned)id, bold ? "400" : "1 1000"); sb_str(&classes, c); }
#endif
static void run_out(trun *r, const tst *t, uint32_t col, double base, double px, int dots) {
    if (!r->s.p || !r->w) { free(r->s.p); memset(r, 0, sizeof *r); return; } char c[400], p[120]; int as = R(r->w->a * px), de = R(r->w->d * px), id, fp = R(px) < 8 ? 8 : R(px); const char *dec = t->deco == 1 ? "underline" : t->deco == 2 ? "line-through" : "none"; (void)dots;
#ifdef CHEETAH
    snprintf(c, sizeof c, "position:absolute;white-space:nowrap;font-family:wt%08x%03d%1d%04d%03d%05x,%s;font-size:%dpx;line-height:%dpx;color:#%06x;text-decoration:%s;%s%s", (unsigned)r->w->f->id, r->w->wght, r->w->fake & 3, R(px * 10), R(ls_of(t) * 20) + 500, r->base, f_css[t->fam], fp, as + de, (unsigned)col, dec, t->bold ? "font-weight:bold;" : "", t->ital ? "font-style:italic;" : "");
#else
    ff_use(r->w->f->id, r->w->fake & 1); (void)fp; snprintf(c, sizeof c, "position:absolute;white-space:nowrap;font-family:wt%08x%s,%s;font-size:%.1fpx;line-height:%dpx;color:#%06x;text-decoration:%s;font-weight:%d;%s", (unsigned)r->w->f->id, r->w->fake & 1 ? "b" : "", f_css[t->fam], px, as + de, (unsigned)col, dec, r->w->fake & 1 ? 700 : r->w->wght, r->w->fake & 2 ? "font-style:italic;" : ""); if (ls_of(t)) { char k[40]; snprintf(k, sizeof k, "letter-spacing:%.2fpx;", ls_of(t)); strncat(c, k, sizeof c - strlen(c) - 1); }
#endif
    id = cls_id(c); snprintf(p, sizeof p, " style=\"left:%dpx;top:%dpx%s\"", R(r->x), R(base) - as, r->x1 + 60 > css_vw && r->x1 <= css_vw + 3 ? ";margin-right:-90px" : ""); int lk = has_link(t); if (lk) open_link(t, id, p); else { snprintf(c, sizeof c, "<span class=a%d%s>", id, p); sb_str(O, c); } sb_add(O, r->s.p, r->s.n); sb_str(O, lk ? "</a>\n" : "</span>\n"); npieces++; free(r->s.p); memset(r, 0, sizeof *r);
}
static void run_ch(trun *r, wfont *w, unsigned base, unsigned c, double x, double x1, const tst *t, uint32_t col, double by, double px, int last) {
    if (c == ' ' && r->w) { w = r->w; base = r->base; } if (r->w && (r->w != w || (r->base != base && !(r->s.n && base == ~0u)))) run_out(r, t, col, by, px, 0); if (!r->w) { r->w = w; r->base = base; r->x = x; r->sp = 1; }
    sbuf *o = O; O = &r->s; if (c == ' ') { if (r->sp || last) sb_str(O, "&nbsp;"); else sb_ch(O, ' '); r->sp = 1; } else {
#ifdef CHEETAH
        put_cp(base ? 0x21 + c - base : c, 0);
#else
        char h[12]; if (c < 0x80) put_cp(c, 0); else { snprintf(h, sizeof h, "&#x%x;", c); sb_str(O, h); }
#endif
        r->sp = 0; } O = o; r->x1 = x1;
}
static void text_out(const tst *t, const char *s, int n, double x, double base, uint32_t col, int cut) {
    tf *f = tf_of(t); trun r; memset(&r, 0, sizeof r); double z = 0, ls = ls_of(t), px = f->px; letter ic, pv = {0, 0, 0};
    if (f->icon && icon_word(f, s, n, &ic)) {
#ifdef CHEETAH
        unsigned b = 0x80000u + (unsigned)(ic.g / 94 * 94); run_ch(&r, ic.w, b, b + (unsigned)(ic.g % 94), x, x + ic.adv * px, t, col, base, px, 0);
#else
        for (int i = 0; i < n; i++) run_ch(&r, ic.w, 0, (unsigned char)s[i], x, x + ic.adv * px, t, col, base, px, 0);
#endif
        run_out(&r, t, col, base, px, 0); return; }
    if (f->icon && !(f->s->e[0].d && letter_of(f, ' ')->w)) { int any = 0; for (const char *q = s, *e = s + n; q < e; ) { const letter *l = letter_of(f, get_cp(&q)); if (l->w && strncmp(l->w->f->url, "local:", 6)) any = 1; } if (!any) return; }	/* the icon font did not come: better nothing than letters */
    const char *e = s + n; while (s < e || cut) { unsigned c = s < e ? get_cp(&s) : 0x2026; if (s >= e && c == 0x2026 && cut) cut = 0; if (blank_cp(c)) continue; if (c == 0xa0 || (c >= 0x2000 && c <= 0x200a) || c == 0x202f || c == 0x3000) { const letter *q = letter_of(f, c); if (q->adv > 0 && !q->w) { z += q->adv * px + ls; pv.w = 0; run_out(&r, t, col, base, px, 0); continue; } c = ' '; }
        letter l = *letter_of(f, c); if (pv.w && l.w == pv.w) z += wt_kern(l.w->w, pv.g, l.g) * px; double a = l.adv * px + (l.w || l.adv ? ls : 0); if (!l.w) { run_out(&r, t, col, base, px, 0); z += a; pv.w = 0; continue; } unsigned b = plain_cp(c) ? 0 : c / 94 * 94;
#ifndef CHEETAH
        b = 0;
#endif
        run_ch(&r, l.w, b, c, x + z, x + z + a, t, col, base, px, s >= e && !cut); z += a; pv = l; if (c == ' ') pv.w = 0; }
    run_out(&r, t, col, base, px, 0);
}
/* where a word ends that starts at p; *br: the line may break after it. Chinese and Japanese may break after every letter */
static int cjk(unsigned c) { return (c >= 0x2e80 && c < 0xa4d0) || (c >= 0xac00 && c < 0xd7a4) || (c >= 0xf900 && c < 0xfb00) || (c >= 0xff00 && c < 0xffe7) || (c >= 0x20000 && c < 0x40000); }
static int no_start(unsigned c) { return c == 0x3001 || c == 0x3002 || c == 0xff0c || c == 0xff0e || c == 0xff01 || c == 0xff1f || c == 0xff1a || c == 0xff1b || c == 0xff09 || (c >= 0x3009 && c <= 0x3011 && (c & 1)) || c == 0x3015 || c == 0x30fc || c == 0x2019 || c == 0x201d || c == ')' || c == ',' || c == '.' || c == '!' || c == '?'; }
static const char *word_end(const char *p, int nw, int *br) {
    const char *q = p; *br = 0; while (*q && *q != ' ' && *q != '\n') { const char *x = q; unsigned c = get_cp(&x); int k = !nw && c >= 0x2e80 && cjk(c); if (k && q > p) { if (!no_start(c)) { *br = 1; return q; } } q = x; if (k && *q && *q != ' ' && *q != '\n') { unsigned d = get_cp(&x); if (!no_start(d)) { *br = 1; return q; } continue; } if (k) { *br = 1; return q; } if (c == '-' && !nw && *q && *q != ' ') break; } if (q > p && q[-1] == '-' && !nw) *br = 1; return q;
}
