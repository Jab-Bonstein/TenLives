/* Pages whose content is made by JavaScript: the scripts run (wb_js.c) in a child process that inherits the page and the
 * cookies; every request they make comes back here as a small local request (raw_reply), so connections, cookies and the
 * cache are shared. The child answers with the finished page, or with the address it wants to go to.
 * Included by webbridge.c. */
#include "wb_js.h"
enum { JS_MS = 40000 };	/* the very end; wb_js.c stops much sooner: when the page has settled, or when nothing has come for 9 s */

/* ------------------------------------------------------------------ this side: one request of a page script */
static int same_site(const url_t *a, const url_t *b) { return !strcmp(a->host, b->host) && a->port == b->port; }
static int local_name(const char *h) { return !strcmp(h, "localhost") || !strncmp(h, "127.", 4) || !strncmp(h, "10.", 3) || !strncmp(h, "192.168.", 8) || !strncmp(h, "169.254.", 8) || !strcmp(h, "0.0.0.0") || !strchr(h, '.'); }
static int hv(const resp_t *a, const char *k, char *v, size_t n) { v[0] = 0; return hdr_get(a->hdr.p, a->hdr.n, k, v, n) != 0; }
static void raw_answer(int c, int status, const char *url, const char *hdr, size_t hn, const char *d, size_t n) {
    buf_t h = {0}; char t[120]; snprintf(t, sizeof t, "HTTP/1.0 %d OK\r\nX-Len: %lu\r\nX-Url: ", status, (unsigned long)n); buf_str(&h, t); buf_str(&h, url); buf_str(&h, "\r\n"); if (hn) buf_add(&h, hdr, hn); buf_str(&h, "\r\n"); if (!fd_write_all(c, h.p, h.n) && n) fd_write_all(c, d, n); free(h.p);
}
static void raw_reply(int c, req_t *r) {
    char *url = malloc(16384), from[2048] = "", kind[24] = "", cred[24] = ""; if (!hdr_get(r->hdr, r->hdr_n, "X-Page-Script", url, 16384)) { free(url); return; } hdr_get(r->hdr, r->hdr_n, "X-From", from, sizeof from); hdr_get(r->hdr, r->hdr_n, "X-Kind", kind, sizeof kind); hdr_get(r->hdr, r->hdr_n, "X-Cred", cred, sizeof cred);
    url_t u, f; int bu = url_parse(url, &u), bf = url_parse(from, &f); if (bu || bf || (local_name(u.host) && !local_name(f.host))) { raw_answer(c, 0, url, 0, 0, 0, 0); goto out; }
    if (!strcmp(kind, "cookie")) { if (r->body_n) jar_put(f.host, f.path, r->body, r->body_n, 1); raw_answer(c, 200, url, 0, 0, 0, 0); goto out; }
    if (!strcmp(kind, "script")) { long long t1 = now_ms(); cent *e = text_get(url, from, 20000); if (wb_debug) wb_log("[load] %.200s: %s, %lld ms\n", url, e ? "ok" : "failed", now_ms() - t1); if (e) { char *d = dupl(e->d, e->n); size_t n = e->n; raw_answer(c, 200, url, 0, 0, d, n); free(d); } else raw_answer(c, 404, url, 0, 0, 0, 0); goto out; }
    int same = same_site(&u, &f), withc = !strcmp(cred, "include") || (same && strcmp(cred, "omit")), simple = !strcmp(r->method, "GET") || !strcmp(r->method, "HEAD") || !strcmp(r->method, "POST"); char origin[320]; snprintf(origin, sizeof origin, "%s://%s", f.tls ? "https" : "http", f.host); if (f.explicit_port) { char t[12]; snprintf(t, sizeof t, ":%d", f.port); strcat(origin, t); }
    buf_t ex = {0}, names = {0}; if (!withc) buf_str(&ex, NOCOOKIE); buf_str(&ex, "Referer: "); buf_str(&ex, same ? from : origin); if (!same) buf_str(&ex, "/"); buf_str(&ex, "\r\n"); if (!same || (strcmp(r->method, "GET") && strcmp(r->method, "HEAD"))) { buf_str(&ex, "Origin: "); buf_str(&ex, origin); buf_str(&ex, "\r\n"); }
    { size_t a = strlen(u.host), b = strlen(f.host); const char *x = u.host + a, *y = f.host + b; int dots = 0; while (x > u.host && y > f.host && x[-1] == y[-1]) { x--; y--; if (*x == '.') dots++; } int ss = dots > 1 || (dots == 1 && (x == u.host || x[-1] == '.') && (y == f.host || y[-1] == '.')); buf_str(&ex, same ? "Sec-Fetch-Site: same-origin\r\n" : ss ? "Sec-Fetch-Site: same-site\r\n" : "Sec-Fetch-Site: cross-site\r\n"); } buf_str(&ex, "Sec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n");
    for (const char *l = r->hdr, *end = r->hdr + r->hdr_n; l < end; ) { const char *e = memchr(l, '\n', (size_t)(end - l)); if (!e) break; const char *co = memchr(l, ':', (size_t)(e - l)); if (co) { size_t k = (size_t)(co - l); static const char *own[] = { "Host", "X-Page-Script", "X-From", "X-Kind", "X-Cred", "Content-Length", "Connection", "Referer", "Origin", "Cookie", 0 }; int skip = 0; for (int i = 0; own[i]; i++) if (strlen(own[i]) == k && !ci_ncmp(l, own[i], k)) skip = 1;
            if (!skip) { buf_add(&ex, l, (size_t)(e + 1 - l)); int plain = (k == 6 && !ci_ncmp(l, "accept", 6)) || (k == 15 && !ci_ncmp(l, "accept-language", 15)) || (k == 12 && !ci_ncmp(l, "content-type", 12) && !ci_find(co, (size_t)(e - co), "json") && !ci_find(co, (size_t)(e - co), "protobuf")); if (!plain) { if (names.n) buf_str(&names, ","); for (size_t i = 0; i < k; i++) { char ch = (char)wb_tolower((unsigned char)l[i]); buf_add(&names, &ch, 1); } } } } l = e + 1; }
    resp_t a; char *w = dupl(url, strlen(url)), v[1024]; int e = 0; long long t0 = now_ms();
    if (!same && withc && (!simple || names.n)) {	/* as browsers do: may this site's scripts ask that, in the user's name? */
        buf_t q = {0}; buf_str(&q, NOCOOKIE "Access-Control-Request-Method: "); buf_str(&q, r->method); if (names.n) { buf_str(&q, "\r\nAccess-Control-Request-Headers: "); buf_add(&q, names.p, names.n); } buf_str(&q, "\r\nOrigin: "); buf_str(&q, origin); buf_str(&q, "\r\n"); e = fetch_url("OPTIONS", &w, q.p, 0, 0, &a, -1, 0); free(q.p); if (!e) { if (a.status >= 300 || !hv(&a, "Access-Control-Allow-Origin", v, sizeof v) || strcmp(v, origin)) e = -3; resp_free(&a); } }
    if (!e) e = fetch_url(r->method, &w, ex.p, r->body_n || !strcmp(r->method, "POST") || !strcmp(r->method, "PUT") ? (r->body ? r->body : "") : 0, r->body_n, &a, -1, 1);
    if (!e && !same && strcmp(kind, "sync")) { int ok = hv(&a, "Access-Control-Allow-Origin", v, sizeof v) && (!strcmp(v, origin) || (!strcmp(v, "*") && !withc)); if (!ok) { resp_free(&a); e = -3; } }
    if (wb_debug || e == -3) wb_log("[script] %s %.200s: %d, %lu bytes, %lld ms%s\n", r->method, w, e ? e : a.status, e ? 0ul : (unsigned long)a.body.n, now_ms() - t0, e == -3 ? " (not allowed by that site)" : "");
    if (e) raw_answer(c, 0, w, 0, 0, 0, 0); else { const char *h = memchr(a.hdr.p, '\n', a.hdr.n); size_t hn = 0; if (h) { h++; hn = a.hdr.n - (size_t)(h - a.hdr.p); while (hn && (h[hn - 1] == '\n' || h[hn - 1] == '\r')) hn--; } buf_t hh = {0}; if (hn) { buf_add(&hh, h, hn); buf_str(&hh, "\r\n"); } raw_answer(c, a.status, w, hh.p, hh.n, a.body.p, a.body.n); free(hh.p); resp_free(&a); }
    free(w); free(ex.p); free(names.p);
out: free(u.path); free(f.path); free(url);
}

/* ------------------------------------------------------------------ the child: requests, cookies, leaving */
typedef struct creq { struct creq *next; int id, fd, done; char *url; buf_t out; size_t sent; buf_t in; } creq;
static creq *creqs; static int copen; static const char *cpage; static url_t curl_; static char *cgo, *cform; static int creqn;
static int creq_open(creq *q) { struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
    sa.sin_len = sizeof sa;
#endif
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)main_port); sa.sin_addr.s_addr = htonl(bind_ip ? bind_ip : 0x7f000001); q->fd = socket(AF_INET, SOCK_STREAM, 0); if (q->fd < 0) return -1; if (connect(q->fd, (struct sockaddr *)&sa, sizeof sa)) { close(q->fd); q->fd = -1; return -1; } nonblock(q->fd); copen++; return 0; }
static creq *creq_new(int id, const char *method, const char *url, const char *headers, const char *body, size_t n) {
    creq *q = calloc(1, sizeof *q); q->id = id; q->fd = -1; q->url = dupl(url, strlen(url)); buf_str(&q->out, method); buf_str(&q->out, " /s HTTP/1.0\r\nX-Page-Script: "); buf_str(&q->out, url); buf_str(&q->out, "\r\nX-From: "); buf_add(&q->out, cpage, strlen(cpage) > 2000 ? 2000 : strlen(cpage)); buf_str(&q->out, "\r\n"); if (headers) buf_str(&q->out, headers); if (body || n) { char t[48]; snprintf(t, sizeof t, "Content-Length: %lu\r\n", (unsigned long)n); buf_str(&q->out, t); } buf_str(&q->out, "\r\n"); if (n) buf_add(&q->out, body, n);
    creq **p = &creqs; while (*p) p = &(*p)->next; *p = q; creqn++; return q;
}
static void creq_free(creq *q) { for (creq **p = &creqs; *p; p = &(*p)->next) if (*p == q) { *p = q->next; break; } if (q->fd >= 0) { close(q->fd); copen--; } free(q->url); free(q->out.p); free(q->in.p); free(q); }
static int creq_answer(creq *q, jsresp *r) {	/* -1: broken off */
    memset(r, 0, sizeof *r); char *e = q->in.p ? strstr(q->in.p, "\r\n\r\n") : 0; char *sp = q->in.p ? strchr(q->in.p, ' ') : 0; if (!e || !sp) return -1; r->status = atoi(sp + 1); char *h = strchr(q->in.p, '\n') + 1; char u[8192] = ""; hdr_get(h, (size_t)(e + 2 - h), "X-Url", u, sizeof u); r->url = dupl(u[0] ? u : q->url, strlen(u[0] ? u : q->url)); r->headers = dupl(h, (size_t)(e + 2 - h)); r->n = q->in.n - (size_t)(e + 4 - q->in.p); r->body = dupl(e + 4, r->n);
    url_t uu; if (ci_find(r->headers, strlen(r->headers), "set-cookie:") && !url_parse(r->url, &uu)) { for (char *l = r->headers; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : 0) if (!ci_ncmp(l, "set-cookie:", 11)) jar_put(uu.host, uu.path, l + 11, strcspn(l + 11, "\r\n"), 0); free(uu.path); } return 0;
}
static void js_done(jsresp *r) { free(r->url); free(r->headers); free(r->body); memset(r, 0, sizeof *r); }
/* move every request on; wait up to ms for something to happen */
static void creq_turn(int ms) {
    for (creq *q = creqs; q && copen < 24; q = q->next) if (q->fd < 0 && !q->done && creq_open(q)) q->done = 1;
    fd_set r, w; FD_ZERO(&r); FD_ZERO(&w); int m = -1; for (creq *q = creqs; q; q = q->next) if (q->fd >= 0 && !q->done) { if (q->sent < q->out.n) FD_SET(q->fd, &w); else FD_SET(q->fd, &r); if (q->fd > m) m = q->fd; } if (m < 0) return;
    struct timeval tv; tv.tv_sec = ms / 1000; tv.tv_usec = ms % 1000 * 1000; if (select(m + 1, &r, &w, 0, &tv) <= 0) return; static char b[65536];
    for (creq *q = creqs; q; q = q->next) if (q->fd >= 0 && !q->done) { if (q->sent < q->out.n) { if (FD_ISSET(q->fd, &w)) { long k = write(q->fd, q->out.p + q->sent, q->out.n - q->sent); if (k > 0) q->sent += (size_t)k; else if (k < 0 && errno != EAGAIN) q->done = 1; } } else if (FD_ISSET(q->fd, &r)) for (int i = 0; i < 64; i++) { long k = read(q->fd, b, sizeof b); if (k > 0) { buf_add(&q->in, b, (size_t)k); continue; } if (k < 0 && errno == EAGAIN) break; q->done = 1; break; } if (q->done) { close(q->fd); q->fd = -1; copen--; } }
}
static creq *creq_early(const char *url) { for (creq *q = creqs; q; q = q->next) if (q->id == -1 && !strcmp(q->url, url)) return q; return 0; }
static int c_start(int id, const char *method, const char *url, const char *headers, const char *body, size_t n, int has) {
    if (creqn > 600 || ci_ncmp(url, "http", 4)) return -1; int script = headers && strstr(headers, "X-Kind: script") != 0; if (script) { creq *q = creq_early(url); if (q) { if (id != -1) q->id = id; return 0; } } creq_new(id, method, url, headers, has ? body : 0, has ? n : 0); creq_turn(0); return 0;
}
int wbjs_good(void);
static int c_sync(const char *url, jsresp *r) { creq *q = creq_early(url); if (!q) q = creq_new(-2, "GET", url, "X-Kind: script\r\n", 0, 0); q->id = -2; long long t = now_ms() + 12000; while (!q->done && now_ms() < t && !wbjs_good()) creq_turn(100); int e = q->done ? creq_answer(q, r) : -1; creq_free(q); return e; }
static int c_poll(int ms) {
    creq_turn(ms); for (creq *q = creqs; q; q = q->next) if (q->done && q->id >= 0) { jsresp r; int id = q->id, e = creq_answer(q, &r); creq_free(q); wbjs_response(id, e ? 0 : &r); if (!e) js_done(&r); return -1; }
    int busy = 0; for (creq *q = creqs; q; ) { creq *x = q->next; if (q->done && q->id == -3) creq_free(q); else if (!q->done && q->id != -1) busy = 1; q = x; } return busy;
}
static char *c_cookies(char *set) {
    if (set) { jar_put(curl_.host, curl_.path, set, strlen(set), 1); creq_new(-3, "POST", cpage, "X-Kind: cookie\r\n", set, strlen(set)); creq_turn(0); free(set); return 0; } buf_t o = {0}; jar_get(curl_.host, curl_.path, &o, 1); return o.p ? o.p : dupl("", 0);
}
static int cstay;	/* the page is already on the screen: its wish to load itself again changes nothing */
/* "your browser is too old" pages: we stay where we are */
static int nag_page(const char *u) { static const char *const w[] = {"not-supported", "not_supported", "notsupported", "unsupported", "browsehappy", "outdated-browser", "outdatedbrowser", "old-browser", "oldbrowser", "upgrade-browser", "browser-upgrade", "update-browser", "update-your-browser", "upgrade-your-browser"}; size_t l = strcspn(u, "?#"); for (size_t i = 0; i < sizeof w / sizeof w[0]; i++) if (ci_find(u, l, w[i])) return 1; return 0; }
static void c_go(const char *url, const char *form) { if (cgo || (!form && nag_page(url))) return; if (cstay && !form && !strncmp(url, cpage, strcspn(cpage, "#")) && (!url[strcspn(cpage, "#")] || url[strcspn(cpage, "#")] == '#')) return; cgo = dupl(url, strlen(url)); if (form) cform = dupl(form, strlen(form)); }
static int c_leaving(void) { return cgo != 0; }
static void c_log(const char *where, const char *what, const char *stack) { if (wb_debug) { char st[300]; int n = 0; for (const char *q = stack; *q && n < 280; q++) st[n++] = *q == '\n' ? '|' : *q; st[n] = 0; wb_log("[js] %.90s: %.180s %s\n", where, what, st); } }
static void c_random(void *p, size_t n) { int fd = open("/dev/urandom", O_RDONLY, 0); if (fd < 0) fd = open("/dev/random", O_RDONLY, 0); if (fd >= 0) { read(fd, p, n); close(fd); } }
/* shadow trees written the way HTML has them, <template shadowrootmode>; and read back */
static void shadow_out(node *top) { for (node *k = top; k; k = node_next(k, top)) if (k->content && k->content->is_shadow) { node *f = k->content, *t = node_new(N_ELEMENT, intern("template", 8)); attr_set(t, "shadowrootmode", "open"); f->is_shadow = 0; f->aux = 0; t->content = f; k->content = 0; node_insert(k, t, k->first); shadow_out(f); } }
static void shadow_in(node *top) { const char *tt = intern("template", 8); for (node *k = top, *x; k; k = x) { x = node_next(k, top); if (k->tag == tt && k->content && k->parent && attr_gets(k, "shadowrootmode")) { node *h = k->parent, *f = k->content; x = k->next; if (!x) { node *q = k; while (q && q != top && !q->next) q = q->parent; x = q && q != top ? q->next : 0; } k->content = 0; node_remove(k); node_free(k); if (!h->content) { f->is_shadow = 1; f->js = h; h->content = f; } shadow_in(f); } } }
/* Pages that send their content late: a gap near the top, what belongs in it further down, and a line of script that moves it. Done here,
 * the page is whole at the first drawing (and for the YouTube/Reddit templates, which read the document before any script ran).
 *   <suspense-placeholder id=X>..</..> .. <template for=X>..</template><suspense-replace target="#X">      Reddit
 *   <!--$?--><template id="B:0"></template>waiting<!--/$--> .. <div hidden id="S:0">..</div>  $RC("B:0","S:0") / $RR / $RS("S:1","P:1")   React */
static node *by_id(node *d, const char *id, size_t n) { for (node *k = d; k; k = node_next(k, d)) if (k->type == N_ELEMENT) { const char *v = attr_gets(k, "id"); if (v && strlen(v) == n && !memcmp(v, id, n)) return k; } return 0; }
static void fill_gap(node *d, const char *b, size_t bn, const char *c, size_t cn, int seg) {
    node *g = by_id(d, b, bn), *f = by_id(d, c, cn), *x; if (!g || !f || !g->parent) return; for (x = g->parent; x; x = x->parent) if (x == f) return;
    if (seg) { while ((x = f->first)) { node_remove(x); node_insert(g->parent, x, g); } return; }
    node *o = g; while (o && o->type != N_COMMENT) o = o->prev; if (o && o->text && o->text[0] == '$') { free(o->text); o->text = dupl("$", 1); }
    int deep = 0; node *e = g; while (e) { x = e->next; if (e->type == N_COMMENT && e->text) { if (!strcmp(e->text, "/$")) { if (!deep) break; deep--; } else if (e->text[0] == '$') deep++; } node_free(e); e = x; }
    node *par = o ? o->parent : e ? e->parent : 0; if (!par) return; while ((x = f->first)) { node_remove(x); node_insert(par, x, e); }
}
static node *past(node *k, node *d) { while (k && k != d && !k->next) k = k->parent; return k && k != d ? k->next : 0; }	/* the next node outside k */
/* <html class="no-js">: a word many pages change at once with a line of script of their own, and their style sheets go by it (Wikipedia, 9to5Mac). Done here, before the first layout */
static void js_mark(node *d) {
    node *h = d; while (h && h->tag != intern("html", 4)) h = node_next(h, d); const char *c = h ? attr_gets(h, "class") : 0, *p, *was = 0, *now = 0; if (!c) return;
    if ((p = strstr(c, "client-nojs"))) { was = "client-nojs"; now = "client-js"; } else if ((p = strstr(c, "no-js")) && (p == c || p[-1] == ' ') && (!p[5] || p[5] == ' ')) { was = "no-js"; now = "js"; } else return;
    const char *ts = intern("script", 6); int yes = 0; for (node *k = h; k && !yes; k = node_next(k, h)) if (k->tag == ts && !attr_gets(k, "src")) for (node *t = k->first; t; t = t->next) if (t->type == N_TEXT && t->text && (now[0] == 'c' ? strstr(t->text, now) != 0 : strstr(t->text, was) && (strstr(t->text, "replace(") || strstr(t->text, "remove(")))) yes = 1;
    if (!yes) return; size_t n = strlen(c), a = (size_t)(p - c), w = strlen(was), v = strlen(now); char *r = malloc(n + 2); if (!r) return; memcpy(r, c, a); memcpy(r + a, now, v); strcpy(r + a + v, p + w); attr_set(h, "class", r); free(r);
}
static void stream_in(node *d) {
    const char *tt = intern("template", 8), *ts = intern("script", 6), *tr = intern("suspense-replace", 16); int n = 0;
    for (node *k = d, *x; k; k = x) {
        x = node_next(k, d); const char *id;
        if (k->tag == tt && k->content && k->parent && (id = attr_gets(k, "for")) && *id) {
            node *g = by_id(d, id, strlen(id)); int in = 0; for (node *q = k; q; q = q->parent) if (q == g) in = 1; if (!g || !g->parent || in) continue;
            node *f = k->content; k->content = 0; node *c; while ((c = f->first)) { node_remove(c); node_insert(g->parent, c, g); } node_free(f); node_free(g); n++;
            x = past(k, d); node_free(k); if (x && x->tag == tr) { node *y = past(x, d); node_free(x); x = y; }
        } else if (k->tag == ts && k->first && k->first->text && strstr(k->first->text, "$R")) {
            for (const char *p = k->first->text; (p = strstr(p, "$R")); p += 2) if ((p[2] == 'C' || p[2] == 'R' || p[2] == 'S') && p[3] == '(' && p[4] == '"') {
                const char *a = p + 5, *ae = strchr(a, '"'); if (!ae || ae[1] != ',' || ae[2] != '"') continue; const char *b = ae + 3, *be = strchr(b, '"'); if (!be || be - b > 60 || ae - a > 60) continue;
                if (p[2] == 'S') fill_gap(d, b, (size_t)(be - b), a, (size_t)(ae - a), 1); else fill_gap(d, a, (size_t)(ae - a), b, (size_t)(be - b), 0); n++; }
            x = node_next(k, d);
        }
    }
    if (n) wb_log("[page] %d late pieces put in place\n", n);
}

typedef struct { node *d; const char *url, *base; int out, stay; } childarg;
static void child_main(void *a) {
    childarg *p = a; cpage = p->url; cstay = p->stay; if (url_parse(p->url, &curl_)) _exit(1);
    static const jsio io = { c_start, c_sync, js_done, c_cookies, c_poll, c_go, c_leaving, c_log, c_random }; int e = wbjs_run(p->d, p->url, p->base, &io, JS_MS); long long t = now_ms() + 1500; if (wb_debug) for (creq *q = creqs; q; q = q->next) if (!q->done && q->id != -3) wb_log("[script] still waiting for %.200s\n", q->url); for (;;) { int w = 0; for (creq *q = creqs; q; q = q->next) if (q->id == -3 && !q->done) w = 1; if (!w || now_ms() > t) break; creq_turn(100); }
    if (wb_debug) { int h, m; long long cm = wbjs_code_ms(&h, &m); wb_log("[script] %.100s: %ld ms of processor time, %lld ms for %d compiled and %d kept scripts\n", p->url, cpu_ms(), cm, m, h); } sbuf o = {0}; if (cgo) { sb_str(&o, "GO "); sb_str(&o, cgo); sb_ch(&o, '\n'); if (cform) { sb_str(&o, "+"); sb_str(&o, cform); } } else if (e) sb_str(&o, "NO\n"); else { sb_str(&o, "OK\n"); shadow_out(p->d); html_serialize(p->d, &o, 0); }
    size_t s = 0; while (s < o.n) { long k = write(p->out, o.p + s, o.n - s); if (k <= 0) break; s += (size_t)k; } close(p->out); wbjs_code_keep(); _exit(0);
}
static int visible_text(const node *d) {
    int n = 0; for (const node *k = d; k; k = node_next(k, d)) if (k->type == N_TEXT && k->text) { int hide = 0; for (const node *p = k->parent; p; p = p->parent) if (p->tag && (!strcmp(p->tag, "script") || !strcmp(p->tag, "style") || !strcmp(p->tag, "noscript") || !strcmp(p->tag, "title") || !strcmp(p->tag, "template") || !strcmp(p->tag, "svg") || attr_gets(p, "hidden"))) { hide = 1; break; } if (hide) continue; for (const char *s = k->text; *s; s++) if (!wb_isspace((unsigned char)*s) && ((unsigned char)*s & 0xc0) != 0x80) n++; }
        else if (k->content && k->content->is_shadow) n += visible_text(k->content);
    return n;
}
static int wants_scripts(node *d, const char *url, int hard) {	/* hard: little came out of it */
    if (ci_ncmp(url, "http", 4)) return 0; { url_t u; if (!url_parse(url, &u)) { int lane = dom_match(u.host, "youtube.com") || dom_match(u.host, "reddit.com"); int home = (!ci_ncmp(u.host, "www.google.", 11) || !ci_ncmp(u.host, "google.", 7)) && (!u.path[0] || !strcmp(u.path, "/") || !strncmp(u.path, "/?", 2) || !ci_ncmp(u.path, "/webhp", 6)); free(u.path); if (home) return 0;	/* IE's home page is a search field that works as it is: its scripts add nothing and took 7 s on the 2011 MacBook Pro */
        if (lane && !hard) return 1; } }
    int sc = 0, field = 0, root = 0; for (node *k = d; k; k = node_next(k, d)) if (k->type == N_ELEMENT) { if (!strcmp(k->tag, "script")) sc++; else if (!strcmp(k->tag, "input") || !strcmp(k->tag, "textarea")) { const char *t = attr_gets(k, "type"); if (!t || !strcmp(t, "text") || !strcmp(t, "search")) field = 1; } } (void)root; (void)url; if (!sc) return 0; if (hard) return 1; { static int all = -1; if (all < 0) { const char *v = getenv("WB_JSALL"); all = v && *v == '1'; } if (all) return 1; } int t = visible_text(d); return t < (field ? 60 : 700);
}
/* run the page's scripts. d is replaced by what they made of it. 1: go to *go instead (*form: the POST body) */
/* the scripts ran: what a page says to visitors without them is not shown ("You are being redirected to the non-JavaScript site"). One with a picture stays:
 * it often stands in for a picture its script puts there later (wb_out.c) */
static void drop_noscript(node *d) {
    const char *ns = intern("noscript", 8), *im = intern("img", 3), *pi = intern("picture", 7);
    for (node *n = d; n; n = node_next(n, d)) if (n->tag == ns) { int pic = 0; for (node *k = n->first; k && !pic; k = node_next(k, n)) pic = k->tag == im || k->tag == pi; if (!pic) while (n->first) { node *k = n->first; node_remove(k); node_free(k); } }
}
static int page_scripts(node **dp, const char *base, const char *url, char **go, char **form, int hard) {
    node *d = *dp; int pp[2]; if (pipe(pp)) return 0; long long t0 = now_ms(); int before = visible_text(d); pid_t p = fork(); if (p < 0) { close(pp[0]); close(pp[1]); return 0; }
    if (!p) { for (int i = 3; i < 256; i++) if (i != pp[1]) close(i);
#ifdef CHEETAH
        if (hard) tiny_sc(96 /* setpriority */, 0, 0, 20);	/* behind the page that is already there: everything else goes first */
#else
        if (hard) setpriority(0, 0, 20);
#endif
        log_fd = -1; pool = 0; co_all = 0; co_cur = 0; co *c = calloc(1, sizeof *c); size_t st = 8u << 20; c->stk = malloc(st); static childarg a; a.d = d; a.url = url; a.base = base; a.out = pp[1]; a.stay = hard; c->fn = child_main; c->arg = &a; co_stack(c, st); co_run(c); _exit(0); }
    close(pp[1]); nonblock(pp[0]); buf_t b = {0}; char *t = malloc(65536); int whole = 0; long long lim = t0 + JS_MS + 6000; for (;;) { long k = read(pp[0], t, 65536); if (k > 0) { buf_add(&b, t, (size_t)k); continue; } if (k == 0) whole = 1; if (k == 0 || errno != EAGAIN || now_ms() > lim) break; if (wait_fd_ms(pp[0], 0, 700) && client_gone()) break; } close(pp[0]); free(t); if (!whole) kill(p, 9);	/* (it still puts its compiled scripts away) */
    if (client_gone()) { wb_log("[script] %s: the browser left after %lld ms\n", url, now_ms() - t0); free(b.p); return 0; }
    if (b.n > 3 && !strncmp(b.p, "GO ", 3)) { char *e = strchr(b.p, '\n'); if (e) { *e = 0; *go = dupl(b.p + 3, strlen(b.p + 3)); if (e[1] == '+') *form = dupl(e + 2, strlen(e + 2)); } wb_log("[script] %s: goes to %.200s%s after %lld ms\n", url, b.p + 3, *form ? " (form)" : "", now_ms() - t0); free(b.p); return *go != 0; }
    if (b.n > 3 && !strncmp(b.p, "OK\n", 3)) { dump("js", url, b.p + 3, b.n - 3); node *n = html_parse(b.p + 3, b.n - 3); shadow_in(n); drop_noscript(n); int after = visible_text(n); wb_log("[script] %s: %d -> %d letters, %lld ms\n", url, before, after, now_ms() - t0); if (hard || after * 10 >= before * 7 || strstr(url, "youtube.com/") || strstr(url, "reddit.com/")) { node_free(d); *dp = n; free(js_src.p); memset(&js_src, 0, sizeof js_src); buf_add(&js_src, b.p + 3, b.n - 3); } else node_free(n); } else wb_log("[script] %s: scripts failed after %lld ms (%lu bytes)\n", url, now_ms() - t0, (unsigned long)b.n);
    free(b.p); return 0;
}
