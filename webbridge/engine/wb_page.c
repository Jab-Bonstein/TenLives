/* Pages and pictures: what came from the web -> what IE 5 gets. Included by webbridge.c. */
int wb_image_fit(const unsigned char *in, size_t n, const char *ct, int w, int h, unsigned char **out, size_t *outn, const char **outct);

int wb_image_view(const unsigned char *in, size_t n, const char *ct, int w, int h, int fit, int r, unsigned under, long tint, const int *k, unsigned char **out, size_t *outn, const char **outct);
int wb_image_size(const unsigned char *in, size_t n, const char *ct, int *w, int *h); int wb_box_draw(const char *p, unsigned char **out, size_t *outn);

/* ------------------------------------------------------------------ pictures */
static char *img_key(const char *url) { const char *p = strstr(url, "://"); p = p ? p + 3 : url; size_t l = strcspn(p, "#"); return dupl(p, l); }	/* http and https alike */
typedef struct imgjob { char *url; cent *e; char *ref; int no, page, hot; struct imgjob *next; } imgjob;	/* e stays where it is as long as it has no state */
/* Whose turn: the pictures somebody waits for (the browser has only 4 connections: they stand still until these are here), then those of
 * the newest page from the top down. All at once took 3.5 s for the first picture over Wi-Fi, and began at the bottom (Dec 22). */
static int fetching, fetch_hot, img_no, img_page; enum { MAX_FETCH = 12, MAX_AHEAD = 5, MAX_BESIDE = 2 };	/* in all; nobody waits yet; beside one somebody waits for */
static imgjob *img_q;
static void img_load(cent *e, const char *url, const char *ref) {	/* fills in e */
    char *u = dupl(url, strlen(url)); resp_t r; char ex[2300]; snprintf(ex, sizeof ex, "Accept: image/jpeg,image/png,image/gif,image/webp;q=0.8,image/svg+xml,*/*;q=0.5\r\n%s%.2000s%s", ref ? "Referer: " : "", ref ? ref : "", ref ? "\r\n" : "");
    int bad = fetch_url("GET", &u, ex, 0, 0, &r, -1, 1); free(u); if (bad) { cache_done(e, 2, 502, "", 0, 0, 20); return; }
    int shown = r.status == 200 || (r.status >= 400 && r.status < 500 && !ci_ncmp(r.ct, "image/", 6));	/* browsers show the picture that comes with a "not found" (DuckDuckGo's stand-in for a site without an icon) */
    if (!shown || !r.body.n) { cache_done(e, 2, r.status, "", 0, 0, 60); resp_free(&r); return; }
    unsigned char *o = 0; size_t on = 0; const char *oct = 0; long life = r.maxage > 300 ? (r.maxage > 86400 ? 86400 : r.maxage) : 300;
    if (e->raw) { if (!ci_ncmp(r.ct, "text/html", 9)) cache_done(e, 2, 415, "", 0, 0, 300); else { cache_done(e, 1, 200, r.ct, r.body.p, r.body.n, life); r.body.p = 0; } resp_free(&r); return; }
    if (!wb_image_fit((unsigned char *)r.body.p, r.body.n, r.ct, e->w, e->h, &o, &on, &oct)) cache_done(e, 1, 200, oct, (char *)o, on, life);
    else if (!ci_ncmp(r.ct, "image/avif", 10) || !ci_ncmp(r.ct, "text/html", 9)) cache_done(e, 2, 415, "", 0, 0, 300);
    else { cache_done(e, 1, 200, r.ct, r.body.p, r.body.n, life); r.body.p = 0; }
    resp_free(&r);
}
static void img_free(imgjob *j) { free(j->url); free(j->ref); free(j); }
static void img_co(void *a) {
    imgjob *j = a; if (!j->e->state) img_load(j->e, j->url, j->ref);
    fetching--; fetch_hot -= j->hot; img_free(j); img_turn();
}
/* one look at the queue for each picture that is done, not one by every picture that waits: 90 of them took 12 s of work (Dec 22) */
static void img_turn(void) {
    for (;;) {
        imgjob **b = 0; for (imgjob **p = &img_q; *p; p = &(*p)->next) { imgjob *k = *p, *o = b ? *b : 0; if (!o || k->e->hot > o->e->hot || (k->e->hot == o->e->hot && (k->page > o->page || (k->page == o->page && k->no < o->no)))) b = p; }
        if (!b) return; imgjob *j = *b; j->hot = j->e->hot != 0; if (fetching >= (j->hot ? MAX_FETCH : fetch_hot ? fetch_hot + MAX_BESIDE : MAX_AHEAD)) return;
        *b = j->next; if (j->e->state) { img_free(j); continue; } fetching++; fetch_hot += j->hot;
        if (co_spawn(img_co, j)) { cache_done(j->e, 2, 503, "", 0, 0, 1); fetching--; fetch_hot -= j->hot; img_free(j); }
    }
}
static int turn_due; static void turn_co(void *a) { (void)a; turn_due = 0; img_turn(); }
static void img_add(cent *e, const char *url, const char *ref) {	/* they start once the page has said which ones it needs first */
    imgjob *j = calloc(1, sizeof *j); j->no = ++img_no; j->page = img_page; j->e = e; j->url = dupl(url, strlen(url)); j->ref = dupl(ref, strlen(ref)); j->next = img_q; img_q = j; e->hot = 0; if (!turn_due && !co_spawn(turn_co, 0)) turn_due = 1;
}
/* the page they were for is left: those nobody waits for need not come */
static void img_drop(void) { for (imgjob **p = &img_q; *p; ) { imgjob *j = *p; if (j->e->hot) { p = &j->next; continue; } *p = j->next; if (!j->e->state) cache_done(j->e, 2, 503, "", 0, 0, -2); img_free(j); } }
static struct hint { char *url; int w, h; } *hints; static int nhint, chint;
void wb_img_hint(const char *u, int w, int h) { if (nhint == chint) { chint = chint ? chint * 2 : 64; hints = realloc(hints, (size_t)chint * sizeof *hints); } sbuf o = {0}; for (; *u; u++) { sb_ch(&o, *u); if (*u == '&' && !strncmp(u, "&amp;", 5)) u += 4; } hints[nhint].url = o.p ? o.p : dupl("", 0); hints[nhint].w = w; hints[nhint++].h = h; }
static const char *svg_host; static uint32_t svg_no;
char *wb_svg_url(const char *svg, size_t n, int w, int h, uint32_t bg) {	/* drawn when IE asks for it */
    (void)bg; uint32_t x = 2166136261u; for (size_t i = 0; i < n; i++) x = (x ^ (unsigned char)svg[i]) * 16777619u; (void)svg_no; char k[360]; snprintf(k, sizeof k, "%s/__pic/%08x%lx.png", svg_host, (unsigned)x, (unsigned long)n);
    dump("svg", k, svg, n);
    cent *e = cache_find(k); if (!e) { e = cache_new(k); e->svg = 1; e->w = w; e->h = h; cache_done(e, 1, 200, "image/svg+xml", dupl(svg, n), n, 7200); e->svg = 1; } char *u = malloc(strlen(k) + 8); snprintf(u, strlen(k) + 8, "http://%s", k); return u;
}
/* what the real layout asks for: the picture as the site has it (its size is needed first, then it is cut to its box) */
const char *wb_page_host(void) { return svg_host; }
long long wb_now(void) { return now_ms(); } long wb_cpu_ms(void) { return cpu_ms(); } extern int wb_lt[5];
static const char *want_ref; const char *wb_page_url(void) { return want_ref ? want_ref : ""; }
static int nwant; static struct { char *k; } need_[100]; static int nneed;
void wb_img_want(const char *url, int need) {
    char *k = img_key(url); cent *e = cache_find(k); if (!e && (need || nwant < 90)) { nwant++; e = cache_new(k); if (!e->state) { e->raw = 1; img_add(e, url, want_ref ? want_ref : url); } }
    if (need && nneed < 100 && e && !e->state) { need_[nneed++].k = k; return; } free(k);
}
int wb_left(void) { return client_gone(); }	/* nobody wants this page any more */
void wb_img_wait(int ms) { long long t = now_ms() + ms; for (int i = 0; i < nneed; i++) { cent *e = cache_find(need_[i].k); if (e && !e->state) e->hot = 1; } img_turn(); for (int i = 0; i < nneed; i++) { cent *e = cache_find(need_[i].k); long long l = t - now_ms(); if (e && !e->state && l > 0 && !client_gone()) cache_wait(e, (int)l); free(need_[i].k); } nneed = 0; }
int wb_img_natural(const char *url, int *w, int *h) { char *k = img_key(url); cent *e = cache_find(k); free(k); if (!e || e->state != 1 || !e->d) return 0; if (!e->nw && !wb_image_size((unsigned char *)e->d, e->n, e->ct, &e->nw, &e->nh)) { e->nw = e->nh = 0; return 0; } *w = e->nw; *h = e->nh; return 1; }
char *wb_data_url(const char *u) {	/* data:image/...: kept here, under an address */
    const char *c = strchr(u, ','); if (!c || strncmp(u, "data:image/", 11)) return 0; char ct[40]; snprintf(ct, sizeof ct, "%.*s", (int)(strcspn(u + 5, ";,") < 39 ? strcspn(u + 5, ";,") : 39), u + 5); int b64 = ci_find(u, (size_t)(c - u), "base64") != 0; c++; size_t n = strlen(c), k = 0; char *d = malloc(n + 1); if (!d) return 0;
    if (b64) { unsigned a = 0; int bits = 0; for (; *c; c++) { int x = *c, v = x >= 'A' && x <= 'Z' ? x - 'A' : x >= 'a' && x <= 'z' ? x - 'a' + 26 : x >= '0' && x <= '9' ? x - '0' + 52 : x == '+' || x == '-' ? 62 : x == '/' || x == '_' ? 63 : -1; if (v < 0) continue; a = a << 6 | (unsigned)v; bits += 6; if (bits >= 8) { bits -= 8; d[k++] = (char)(a >> bits); } } }
    else for (; *c; c++) { if (*c == '%' && c[1] && c[2]) { int v = 0; for (int i = 1; i < 3; i++) { int x = wb_tolower((unsigned char)c[i]); v = v * 16 + (x >= 'a' ? x - 'a' + 10 : x - '0'); } d[k++] = (char)v; c += 2; } else d[k++] = *c; }
    d[k] = 0; uint32_t x = 2166136261u; for (size_t i = 0; i < k; i++) x = (x ^ (unsigned char)d[i]) * 16777619u; char key[360]; snprintf(key, sizeof key, "%s/__pic/d%08x%lx", svg_host, (unsigned)x, (unsigned long)k); if (!cache_find(key)) { cent *e = cache_new(key); e->raw = 1; cache_done(e, 1, 200, ct, d, k, 7200); e->raw = 1; } else free(d); char *r = malloc(strlen(key) + 8); snprintf(r, strlen(key) + 8, "http://%s", key); return r;
}
/* a picture as its box shows it: the address IE was given (view_url in wb_layout.c). 0: none of ours */
static void svg_draw(cent *e);
static cent *view_get(const char *url, const char *ref) {
    const char *q = strstr(url, "__wb="); if (!q || (q[-1] != '?' && q[-1] != '&')) return 0; char *k = img_key(url); cent *e = cache_find(k); if (e) { free(k); if (!e->state) cache_wait(e, 25000); return e; }
    int v[4] = {0}; const char *p = q + 5; for (int i = 0; i < 4; i++) { v[i] = atoi(p); while (wb_isdigit((unsigned char)*p)) p++; if (*p == '.') p++; } unsigned under = 0; for (; *p; p++) { int c = wb_tolower((unsigned char)*p), d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) break; under = under * 16 + (unsigned)d; } long tint = -1; if (p[0] == '.' && p[1] == 't') { tint = 0; for (p += 2; *p; p++) { int c = wb_tolower((unsigned char)*p), d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) break; tint = tint * 16 + d; } } int kc[4], *kp = 0; if (p[0] == '.' && p[1] == 'k') { p += 2; kp = kc; for (int i = 0; i < 4; i++) { kc[i] = atoi(p); while (wb_isdigit((unsigned char)*p)) p++; if (*p == '.') p++; } }
    char *base = dupl(url, (size_t)(q - 1 - url)), *bk = img_key(base); cent *r = cache_find(bk); if (!r && strstr(base, "%2")) { char *o = base; for (const char *i = base; *i; ) if (i[0] == '%' && i[1] == '2' && i[2] >= '7' && i[2] <= '9') { *o++ = i[2] == '7' ? '\'' : i[2] == '8' ? '(' : ')'; i += 3; } else *o++ = *i++; *o = 0; free(bk); bk = img_key(base); r = cache_find(bk); } if (!r) { r = cache_new(bk); if (!r->state) { r->raw = 1; img_load(r, base, ref); } } if (!r->state) cache_wait(r, 25000); free(base);
    e = cache_new(k); r = cache_find(bk); if (!r || r->state != 1) { cache_done(e, 2, 404, "", 0, 0, 20); } else { unsigned char *o = 0; size_t on = 0; const char *ct = 0; svg_draw(r); if (!wb_image_view((unsigned char *)r->d, r->n, r->ct, v[0], v[1], v[2], v[3], under, tint, kp, &o, &on, &ct)) cache_done(e, 1, 200, ct, (char *)o, on, 7200); else cache_done(e, 1, 200, r->ct, dupl(r->d, r->n), r->n, 7200); } free(bk); free(k); return e;
}
static void svg_draw(cent *e) { unsigned char *o = 0; size_t on = 0; const char *ct = 0; if (!e->svg) return; e->svg = 0; if (wb_image_fit((unsigned char *)e->d, e->n, "image/svg+xml", e->w, e->h, &o, &on, &ct)) return; free(e->d); cache_n += on - e->n; e->d = (char *)o; e->n = on; snprintf(e->ct, sizeof e->ct, "%s", ct); }
static void prefetch(const char *ref) {
    for (int i = 0; i < nhint; i++) { char *k = img_key(hints[i].url); if (i < 60 && !cache_find(k)) { cent *e = cache_new(k); if (!e->state) { e->w = hints[i].w; e->h = hints[i].h; img_add(e, hints[i].url, ref); } } free(k); free(hints[i].url); }
    nhint = 0;
}

/* ------------------------------------------------------------------ style sheets and scripts, as text */
static cent *text_get(const char *url, const char *ref, int ms) {	/* waits; 0 if it did not come */
    char *u = dupl(url, strlen(url)), *k = malloc(strlen(url) + 3); snprintf(k, strlen(url) + 3, "t:%s", url); cent *e = cache_find(k);
    if (!e) { e = cache_new(k); resp_t r; char ex[2200]; snprintf(ex, sizeof ex, "Accept: */*\r\nReferer: %.2000s\r\n", ref);
        if (fetch_url("GET", &u, ex, 0, 0, &r, -1, 1)) cache_done(e, 2, 502, "", 0, 0, 30); else if (r.status != 200) { cache_done(e, 2, r.status, "", 0, 0, 60); resp_free(&r); }
        else { long life = r.maxage > 600 ? (r.maxage > 86400 ? 86400 : r.maxage) : 600; cache_done(e, 1, 200, r.ct, r.body.p ? r.body.p : dupl("", 0), r.body.n, life); r.body.p = 0; resp_free(&r); } }
    free(u); free(k); if (e->state) return e->state == 1 ? e : 0; return cache_wait(e, ms) ? 0 : e;
}
typedef struct sheetset { int left; } sheetset; typedef struct { char *url, *ref; buf_t text; sheetset *set; int depth, abandoned, done; } sheetjob;
static void css_abs(buf_t *o, const char *p, const char *url) {	/* url(...) -> whole addresses: they count from the sheet, not from the page */
    for (const char *f = p; ; ) { const char *u = strstr(f, "url("); if (!u) { buf_str(o, p); return; } const char *a = u + 4; while (wb_isspace((unsigned char)*a)) a++; char q = *a == '"' || *a == '\'' ? *a++ : 0; const char *z = a; while (*z && (q ? *z != q : *z != ')' && !wb_isspace((unsigned char)*z)) && *z != '\n') z++;
        const char *c = a; while ((*c | 32) >= 'a' && (*c | 32) <= 'z') c++; if (z == a || !*z || *a == '#' || (*c == ':' && c > a) || !strncmp(a, "var(", 4)) { f = z; continue; } char *r = dupl(a, (size_t)(z - a)), *w = url_abs(url, r); buf_add(o, p, (size_t)(a - p)); buf_str(o, w); free(r); free(w); p = f = z; }
}
static void sheet_text(const char *url, const char *ref, buf_t *o, int depth) {
    cent *e = text_get(url, ref, 8000); if (!e || o->n > (6u << 20)) return; char *d = dupl(e->d, e->n), *p = d;
    while (depth < 3) { while (wb_isspace((unsigned char)*p)) p++; if (!strncmp(p, "/*", 2)) { char *z = strstr(p, "*/"); if (!z) break; p = z + 2; continue; } if (!ci_ncmp(p, "@charset", 8)) { p = strchr(p, ';'); if (!p) { p = d; break; } p++; continue; }
        if (ci_ncmp(p, "@import", 7)) break; char *end = p; { char q = 0; int k = 0; for (; *end; end++) { if (q) { if (*end == q) q = 0; } else if (*end == '"' || *end == '\'') q = *end; else if (*end == '(') k++; else if (*end == ')') k--; else if (*end == ';' && k <= 0) break; } } if (!*end) break; char *a = p + 7; while (a < end && *a != '"' && *a != '\'' && *a != '(') a++; char q = *a++; if (q == '(' && (*a == '"' || *a == '\'')) q = *a++; if (q == '(') q = ')'; char *z = a; while (z < end && *z != q) z++; if (z < end && z - a < 2000) { char *r = dupl(a, (size_t)(z - a)), *u = url_abs(url, r); char *mq = dupl(z + 1, (size_t)(end - z - 1)), *m = mq, *ly = 0; if (*m == ')') m++; while (wb_isspace((unsigned char)*m)) m++; if (!strncmp(m, "layer", 5)) { m += 5; ly = ""; if (*m == '(') { ly = ++m; while (*m && *m != ')') m++; if (*m) *m++ = 0; } while (wb_isspace((unsigned char)*m)) m++; } if (!strncmp(m, "supports(", 9)) { int k = 0; do { if (*m == '(') k++; if (*m == ')') k--; m++; } while (*m && k); while (wb_isspace((unsigned char)*m)) m++; }
            if (css_media(m)) { if (ly) { buf_str(o, "@layer "); buf_str(o, ly); buf_str(o, "{"); } sheet_text(u, url, o, depth + 1); if (ly) buf_str(o, "}\n"); } free(mq); free(u); free(r); } p = end + 1; }
    css_abs(o, p, url); buf_str(o, "\n"); free(d);
}
static void sheet_co(void *a) { sheetjob *j = a; sheet_text(j->url, j->ref, &j->text, 0); j->done = 1; if (j->abandoned) { free(j->url); free(j->ref); free(j->text.p); free(j); return; } if (!--j->set->left) co_wake(j->set); }

static void to_utf8(buf_t *b) {	/* Windows Latin 1 */
    static const unsigned short hi[32] = {0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
    buf_t o = {0}; buf_grow(&o, b->n + b->n / 8); for (size_t i = 0; i < b->n; i++) { unsigned c = (unsigned char)b->p[i]; if (c < 0x80) { char x = (char)c; buf_add(&o, &x, 1); continue; } if (c < 0xa0) c = hi[c - 0x80]; char t[3]; int n = 0; if (c < 0x800) { t[n++] = (char)(0xc0 | c >> 6); } else { t[n++] = (char)(0xe0 | c >> 12); t[n++] = (char)(0x80 | (c >> 6 & 63)); } t[n++] = (char)(0x80 | (c & 63)); buf_add(&o, t, (size_t)n); } free(b->p); *b = o;
}
static int valid_utf8(const char *s, size_t n) { const unsigned char *p = (const unsigned char *)s, *e = p + n; int hi = 0; while (p < e) { if (*p < 0x80) { p++; continue; } hi = 1; int k = *p >= 0xf0 ? 3 : *p >= 0xe0 ? 2 : *p >= 0xc2 ? 1 : 0; if (!k || p + k >= e + 0 + (p + k == e ? 0 : 1)) return 0; p++; while (k--) if (p >= e || (*p++ & 0xc0) != 0x80) return 0; } return hi ? 1 : 2; }

static int laying; int wb_old_look;
#ifdef CHEETAH
int wb_win_w = 810;
#else
int wb_win_w = 796;
#endif
extern int wb_view_h, wb_bar, wb_page_id, wb_part; int wb_real_w, wb_real_h;	/* the window as IE says it is; wb_win_w and wb_view_h have a least size */
#define WIN_FILE "/private/var/tmp/webbridge-window"
static int nums(const char *p, int *v, int n) { int k = 0; while (k < n && *p >= '0' && *p <= '9') { v[k++] = atoi(p); while (*p >= '0' && *p <= '9') p++; if (*p == '/' || *p == ' ' || *p == 'x' || *p == '+') p++; } return k; }
static void win_load(void) { int f = open(WIN_FILE, O_RDONLY, 0), v[2] = {0}; char l[40] = {0}; if (f >= 0) { long n = read(f, l, sizeof l - 1); close(f); l[n > 0 ? n : 0] = 0; int w, h; if (nums(l, v, 2) == 2 && (w = v[0]) >= 320 && w <= 2600 && (h = v[1]) >= 200 && h <= 1700) { wb_win_w = w; wb_view_h = h; } } wb_real_w = wb_win_w; wb_real_h = wb_view_h; }
/* IE says how large its window is: width, height without the scroll bar, and how tall the page in it is */
static void win_told(int w, int h, int t) {
    if (w < 90 || w > 2600 || h < 50 || h > 1700) return; if (t > h) w += wb_bar; int w0 = wb_win_w, h0 = wb_view_h; wb_real_w = w; wb_real_h = h; if (w < 320) w = 320; if (h < 200) h = 200;	/* as wide as a small phone: no page is made for less */
    if (w == w0 && h == h0) return; wb_win_w = w; wb_view_h = h; wb_log("[window] %d x %d (was %d x %d)\n", w, h, w0, h0); FILE *f = fopen(WIN_FILE, "w"); if (f) { fprintf(f, "%d %d\n", w, h); fclose(f); }
}
/* the source of the pages the browser may still show: laid out from it for another window, without asking anyone */
typedef struct kept { int id, js; char *html, *url, *base; size_t n; } kept; static kept keep_[16]; static int keep_no;
static int keep_new(const char *p, size_t n, int js, const char *url, const char *base) {	/* js: what its scripts made of it */
    if (!keep_no) keep_no = (int)(now_s() % 1000000) * 100; int id = ++keep_no; kept *k = &keep_[id % 16]; free(k->html); free(k->url); free(k->base); memset(k, 0, sizeof *k); if (!p || !n || n > (3u << 20)) { wb_log("[size] %s: %lu KB, not kept\n", url, (unsigned long)n / 1024); return id; }
    k->id = id; k->js = js; k->html = dupl(p, n); k->n = n; k->url = dupl(url, strlen(url)); k->base = dupl(base, strlen(base)); return id;
}
static buf_t js_src; static buf_t js_take(void) { buf_t b = js_src; memset(&js_src, 0, sizeof js_src); return b; }	/* page_scripts: what the scripts made, as text */
	/* -o: tables and runs of text, as before the real layout */
int wb_dumping(void) { return wb_dump != 0; } void wb_dump_as(const char *kind, const char *url, const char *p, size_t n) { dump(kind, url, p, n); }	/* -d: for tools/wb_boxes.mjs */
/* a tree as IE gets it. Returns how many letters and pictures there are to see */
static int hides_body(const node *n, const char *t) {	/* <noscript><style>body{display:none}: for visitors who are sent elsewhere */
    const node *q = n->parent; while (q && q->tag != intern("noscript", 8)) q = q->parent; if (!q) return 0; while (*t == ' ' || *t == '\n' || *t == '\t') t++; return (!strncmp(t, "body", 4) || !strncmp(t, "html", 4)) && strstr(t, "display") && strstr(t, "none") && strlen(t) < 80;
}
/* the next node, going into shadow trees; *top: the tree it is in */
static node *sheet_next(node *n, node **top, node *d) {
    if (n->content && n->content->is_shadow) { *top = n->content; return n->content; } node *x = node_next(n, *top); if (x) return x;
    while (*top != d) {	/* a component is done: on with what its element holds, then with what follows it */
        node *h = (*top)->js, *t = h; while (t->parent) t = t->parent; *top = t; if (h->first) return h->first; while (h != t && !h->next) h = h->parent; if (h != t) return h->next; }
    return 0;
}
int wb_covered(int *letters, int *pictures); static int last_words, last_pics;	/* what one sees of the page just laid out */
static int render(node *d, const char *base, const char *url, sbuf *res, buf_t *refresh, int *sheets, int id, int part) {
    /* style sheets: all at once, applied in the page's order; what has not come after a few seconds is left out */
    if (!wb_old_look) css_vw = css_mw = wb_win_w;
    css *cc = css_new(); sheetset set = {0}; sheetjob *jobs[160]; node *at[160]; int nj = 0; const char *t_link = intern("link", 4), *t_style = intern("style", 5);
    if (wt_can()) { int k = 0; for (node *n = d; n && k < 6; n = node_next(n, d)) if (n->tag == t_link) { const char *rel = attr_gets(n, "rel"), *h = attr_gets(n, "href"), *as = attr_gets(n, "as"), *ty = attr_gets(n, "type"); if (rel && h && *h && as && !ci_ncmp(rel, "preload", 8) && !ci_ncmp(as, "font", 5) && (!ty || ci_find(ty, strlen(ty), "woff") || ci_find(ty, strlen(ty), "ttf"))) { char *u = url_abs(base, h); wbf_open(u, url); free(u); k++; } } }
    const node *sc[160]; for (node *n = d, *top = d; n; n = sheet_next(n, &top, d)) if (n->tag == t_link && nj < 160) { const char *rel = attr_gets(n, "rel"), *h = attr_gets(n, "href"), *m = attr_gets(n, "media"); const char *as = attr_gets(n, "as"); if (!rel || !h || !*h || !(ci_find(rel, strlen(rel), "stylesheet") || (as && !ci_ncmp(as, "style", 6) && ci_find(rel, strlen(rel), "preload")))	/* (switched on by a script once it is there) */ || ci_find(rel, strlen(rel), "alternate") || attr_gets(n, "disabled") || (m && !attr_gets(n, "onload") && !css_media(m))) continue; sheetjob *j = calloc(1, sizeof *j); j->url = url_abs(base, h); j->ref = dupl(url, strlen(url)); j->set = &set; jobs[nj] = j; sc[nj] = top != d ? top : 0; at[nj++] = n; }
    memset(wb_lt, 0, sizeof wb_lt); long long sh0 = now_ms(); set.left = nj; for (int i = 0; i < nj; i++) if (co_spawn(sheet_co, jobs[i])) { jobs[i]->done = 1; set.left--; } long long lim = now_ms() + 7000; while (set.left && now_ms() < lim && !client_gone()) co_wait(&set, (int)(lim - now_ms())); wb_lt[3] = (int)(now_ms() - sh0);
    buf_t dcss = {0}; long long t2 = now_ms(); int k = 0; for (node *n = d, *top = d; n; n = sheet_next(n, &top, d)) { const node *sh = top != d ? top : 0;	/* also in components, and in components inside them */
        if (n->tag == t_style) { sbuf s = {0}; node_text(n, &s); const char *m = attr_gets(n, "media"); if (s.p && (!m || css_media(m)) && !hides_body(n, s.p)) css_sheet(cc, s.p, s.n, sh); free(s.p); } else if (k < nj && n == at[k]) { if (jobs[k]->done && jobs[k]->text.p) css_sheet(cc, jobs[k]->text.p, jobs[k]->text.n, sc[k]); if (wb_dump) { char m[60]; snprintf(m, sizeof m, "%d", k); attr_set(n, "wbcss", m); snprintf(m, sizeof m, "\n/*WBCSS %d*/\n", k); buf_str(&dcss, m); if (jobs[k]->text.p) buf_add(&dcss, jobs[k]->text.p, jobs[k]->text.n); } k++; } }
    if (wb_dump) { dump("css", base, dcss.p ? dcss.p : "", dcss.n); free(dcss.p); }
    for (int i = 0; i < nj; i++) { if (!jobs[i]->done) { jobs[i]->abandoned = 1; continue; } free(jobs[i]->url); free(jobs[i]->ref); free(jobs[i]->text.p); free(jobs[i]); }
    for (node *n = d; n; n = node_next(n, d)) if (n->tag == intern("meta", 4) && attr_gets(n, "http-equiv") && !ci_ncmp(attr_gets(n, "http-equiv"), "refresh", 8) && attr_gets(n, "content")) { node *q = n->parent; while (q && q->tag != intern("noscript", 8)) q = q->parent; const char *c = attr_gets(n, "content"), *u = ci_find(c, strlen(c), "url="); if (q || !u || atoi(c) > 30) continue; u += 4; while (*u == '\'' || *u == '"' || *u == ' ') u++; char *r = dupl(u, strcspn(u, "'\"")), *a = url_abs(base, r); char t[16]; snprintf(t, sizeof t, "%d; URL=", atoi(c)); buf_str(refresh, t); buf_str(refresh, !strncmp(a, "https://", 8) ? "http://" : ""); buf_str(refresh, !strncmp(a, "https://", 8) ? a + 8 : a); free(r); free(a); break; }
    url_t pu; char hb[256] = "local"; if (!url_parse(url, &pu)) { snprintf(hb, sizeof hb, "%s", pu.host); free(pu.path); } while (laying) co_wait(&laying, 10000); if (client_gone()) { css_free(cc); co_wake(&laying); memset(res, 0, sizeof *res); *sheets = nj; last_words = last_pics = 0; return 0; } laying = 1;	/* it waits for pictures in the middle: one page at a time */
    svg_host = hb; want_ref = url; nwant = nneed = 0; img_page++; outopt op = { base, cc, wb_old_look ? 800 : wb_win_w, wb_old_look }; sbuf o = {0}; wb_page_id = id; wb_part = part; out_page(d, &op, &o); wb_part = 0; { int l, p, t = wb_covered(&l, &p); last_words = t; last_pics = p; wb_log("[seen] %s: text %d pictures %d letters %d\n", url, t, p, l); } laying = 0; co_wake(&laying);
    *res = o; *sheets = nj; css_free(cc); int n = 0; const char *q = o.p ? strstr(o.p, "<body") : 0; for (; q && *q; ) { if (*q == '<') { if (!ci_ncmp(q, "<img", 4)) n += 20; if (!ci_ncmp(q, "<input", 6)) n += 20; q = strchr(q, '>'); if (!q) break; q++; } else { if (!wb_isspace((unsigned char)*q)) n++; q++; } } return n;
}
/* the page for IE from its HTML. url: where it came from. refresh: a "seconds; url" to pass on */
static void stream_in(node *d); static void js_mark(node *d); typedef struct job job; static job *job_new(node *d, char *base, const char *url, sbuf *o, int id);
static int make_page(buf_t *in, const char *ct, const char *url, buf_t *out, buf_t *refresh, char **go, char **form, job **again) {	/* 1: its scripts lead to *go */
    long long t0 = now_ms(); if (!in->p) buf_str(in, ""); const char *cs = ci_find(ct, strlen(ct), "charset="); size_t look = in->n < 3000 ? in->n : 3000; if (!cs) cs = ci_find(in->p, look, "charset="); if (cs) { cs += 8; while (*cs == '"' || *cs == '\'' || *cs == ' ') cs++; }
    if ((cs && (!ci_ncmp(cs, "iso-8859-1", 10) || !ci_ncmp(cs, "windows-125", 11) || !ci_ncmp(cs, "us-ascii", 8))) || !valid_utf8(in->p, in->n)) to_utf8(in);
    dump("raw", url, in->p, in->n); node *d = html_parse(in->p, in->n); shadow_in(d); stream_in(d); js_mark(d); char *base = dupl(url, strlen(url)); long long t1 = now_ms();
    for (node *n = d; n; n = node_next(n, d)) if (n->tag == intern("base", 4) && attr_gets(n, "href")) { char *b = url_abs(url, attr_gets(n, "href")); free(base); base = b; break; }
    int ran = wants_scripts(d, url, 0); if (ran && page_scripts(&d, base, url, go, form, 0)) { node_free(d); free(base); return 1; }
    if (client_gone()) { node_free(d); free(base); buf_str(out, ""); return 0; }
    sbuf o = {0}; int nj = 0; long long t2 = now_ms(); buf_t js = js_take(); int id = js.p ? keep_new(js.p, js.n, 1, url, base) : keep_new(in->p, in->n, 0, url, base); free(js.p); int seen = render(d, base, url, &o, refresh, &nj, id, 0);
    if (!ran && seen < 500 && !client_gone() && wants_scripts(d, url, 1)) {	/* there was text, but nothing one can see: the scripts bring it out */
        for (int i = 0; i < nhint; i++) free(hints[i].url); nhint = 0; if (page_scripts(&d, base, url, go, form, 1)) { node_free(d); free(base); free(o.p); return 1; } sbuf o2 = {0}; buf_t rf2 = {0}; js = js_take(); int id2 = js.p ? keep_new(js.p, js.n, 1, url, base) : id; free(js.p); int s2 = render(d, base, url, &o2, &rf2, &nj, id2, 0); if (s2 >= seen) { free(o.p); o = o2; } else free(o2.p); free(rf2.p); }
    else if (!ran && again && !refresh->n && !client_gone() && (late_fonts || wants_scripts(d, url, 1))) *again = job_new(d, base, url, &o, id);	/* on with it in the background: wb_refine.c */
    prefetch(url);
    out->p = o.p; out->n = o.n; out->cap = o.cap; if (!again || !*again) { node_free(d); free(base); }
    wb_log("[page] %s: %lu KB -> %lu KB (parse+scripts %lld ms, %d sheets %lld ms, layout %lld ms: %d times; sheets %d, boxes %d, pictures %d, fonts %d)\n", url, (unsigned long)in->n / 1024, (unsigned long)o.n / 1024, t1 - t0, nj, t2 - t1, now_ms() - t2, wb_lt[4], wb_lt[3], wb_lt[0], wb_lt[1], wb_lt[2]);
    return 0;
}
/* only the insides of page id, for the window as it is now. 0: it is not here any more */
/* v: the numbers in the request (page_js: wbl): ..., how tall the page there was, where it is scrolled to, for which width it was made */
int wb_compose(int id, int y, sbuf *out); void wb_slice(int id, int gen, int k, sbuf *out); void wb_place(int id, int gen, const char *name, sbuf *out); int wb_made(int id, int *w, int *h);
static void part_at(int id, const int *v, sbuf *o) { int w, h; if (!wb_made(id, &w, &h) || v[3] < 1) return; sbuf n = {0}; int y = v[5] == w ? v[4] : (int)((double)v[4] * h / v[3]); if (wb_compose(id, y, &n)) { free(o->p); *o = n; } }
static void drop_noscript(node *d);
static int page_again(int id, sbuf *o, const int *v) {
    kept *k = &keep_[(unsigned)id % 16]; if (k->id != id || !k->html) return 0; long long t0 = now_ms(); node *d = html_parse(k->html, k->n); shadow_in(d); if (!k->js) { stream_in(d); js_mark(d); } else drop_noscript(d); char *url = dupl(k->url, strlen(k->url)), *base = dupl(k->base, strlen(k->base));
    buf_t rf = {0}; int nj = 0; render(d, base, url, o, &rf, &nj, id, 1); if (o->n) part_at(id, v, o); prefetch(url); wb_log("[size] %s: for %d x %d in %lld ms, %lu KB\n", url, wb_real_w, wb_real_h, now_ms() - t0, (unsigned long)o->n / 1024); free(rf.p); node_free(d); free(url); free(base); return o->n > 0;
}
