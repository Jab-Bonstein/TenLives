/* Requests from IE. Included by webbridge.c. */
static void reply(int c, int status, const char *ct, const char *d, size_t n, const char *more) {
    char h[400]; snprintf(h, sizeof h, "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\n%sConnection: close\r\n\r\n", status, status == 200 ? "OK" : status == 302 ? "Found" : status == 404 ? "Not Found" : "Status", ct, (unsigned long)n, more ? more : ""); if (!fd_write_all(c, h, strlen(h)) && n) fd_write_all(c, d, n);
}
static void redirect(int c, const char *url) { buf_t b = {0}; const char *u = !strncmp(url, "https://", 8) ? url + 8 : 0; buf_str(&b, "HTTP/1.0 302 Found\r\nLocation: "); if (u) buf_str(&b, "http://"); buf_str(&b, u ? u : url); buf_str(&b, "\r\nContent-Type: text/html\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"); fd_write_all(c, b.p, b.n); free(b.p); }
#define LASTS "Expires: Thu, 31 Dec 2037 23:59:59 GMT\r\n"
/* a form filled in on one of our pages comes back in Windows Latin 1; today's sites expect UTF-8 */
static char *form_utf8(const char *s, size_t n) {
    size_t hi = 0; char *raw = malloc(n + 1); size_t rn = 0; for (size_t i = 0; i < n; i++) { if (s[i] == '%' && i + 2 < n) { int x = 0, ok = 1; for (int k = 1; k < 3; k++) { int c = wb_tolower((unsigned char)s[i + k]); int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) ok = 0; x = x * 16 + d; } if (ok) { raw[rn++] = (char)x; hi += x >= 0x80; i += 2; continue; } } raw[rn++] = s[i]; hi += (unsigned char)s[i] >= 0x80; }
    if (!hi || valid_utf8(raw, rn)) { free(raw); return dupl(s, n); } free(raw);
    buf_t o = {0}; for (size_t i = 0; i < n; i++) { int x = (unsigned char)s[i]; size_t adv = 0; if (s[i] == '%' && i + 2 < n) { int v = 0, ok = 1; for (int k = 1; k < 3; k++) { int c = wb_tolower((unsigned char)s[i + k]); int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) ok = 0; v = v * 16 + d; } if (ok) { x = v; adv = 2; } }
        if (x < 0x80) { buf_add(&o, s + i, adv + 1); i += adv; continue; } char ch = (char)x; buf_t one = {0}; buf_add(&one, &ch, 1); to_utf8(&one); for (size_t k = 0; k < one.n; k++) { char h[4]; snprintf(h, sizeof h, "%%%02X", (unsigned char)one.p[k]); buf_str(&o, h); } free(one.p); i += adv; }
    return o.p;
}
/* words typed in the address bar of IE (webbridge/text/ie_text.c sends them here): one word comes as the name of a site, several as a question to Microsoft's old search page */
/* (DuckDuckGo: Google answers a browser like this one with its robot check.) The full page, as in a browser of today: weather, pictures, icons */
#define SEARCH "http://duckduckgo.com/?ia=web&q="
#define START "http://start.duckduckgo.com/"
static int words_of(req_t *r, char *w, size_t cap) {
    if (strcmp(r->method, "GET")) return 0; const char *v = 0; size_t n = 0;
    if (!strcmp(r->host, "home.microsoft.com") || !strcmp(r->host, "ie.search.msn.com") || !strcmp(r->host, "auto.search.msn.com")) { const char *q = strchr(r->path, '?'); static const char *const key[] = {"p=", "q=", "mt=", 0}; for (; q && !v; q = strchr(q + 1, '&')) for (int i = 0; key[i] && !v; i++) if (!ci_ncmp(q + 1, key[i], strlen(key[i]))) v = q + 1 + strlen(key[i]); if (!v) return 0; n = strcspn(v, "&"); }
    else if (!strchr(r->host, '.') && !strchr(r->host, ':') && !r->explicit_port && !strcmp(r->path, "/")) { v = r->host; n = strlen(v); }
    if (!v || !n || n >= cap) return 0; memcpy(w, v, n); w[n] = 0; return 1;
}
static int pics_say;
static void pics_co(void *a) {	/* one line for the log when the browser has had all it asked for: how long a page's pictures take, and how much of it is ours */
    (void)a; long c0 = cpu_ms(); long long b0 = net_in; while (pics_busy || now_ms() - pics_at < 1500) co_sleep(300);
    wb_log("[pics] %d in %lld ms: we took %lld ms each; %ld ms of processor time, %lld KB from the net\n", pics_n, pics_at - pics_from, pics_wait / (pics_n ? pics_n : 1), cpu_ms() - c0, (net_in - b0) >> 10); pics_n = 0; pics_wait = 0; pics_say = 0;
}
static void handle(int c) {
    req_t *r = calloc(1, sizeof *r); long long t0 = now_ms(); char *asked = 0; int pic = 0; if (!r || read_request(c, r, 0, 0)) { free(r); return; }
    if (!strcmp(r->method, "CONNECT")) { send_page(c, 501, "Use http://", "<p>Type this address with <b>http://</b> in front.</p>"); goto done; }
    char t[64]; if (hdr_get(r->hdr, r->hdr_n, "X-Page-Script", t, sizeof t)) { raw_reply(c, r); goto done; }
    if (!strcmp(r->host, "webbridge") || !strcmp(r->host, "start") || ((!strcmp(r->host, "127.0.0.1") || !strcmp(r->host, "localhost")) && (!r->explicit_port || r->port == main_port)) || !r->host[0]) {
        if (!strncmp(r->path, "/update", 7)) tl_page(c, r->path); else if (!strcmp(r->path, "/ca")) send_ca(c); else if (!strncmp(r->path, "/test", 5)) test_page(c, r->path); else redirect(c, START); goto done; }
    { char *q = strchr(r->path, '?'); if (q) { char *f = form_utf8(q + 1, strlen(q + 1)); if (strlen(f) + (size_t)(q + 1 - r->path) < sizeof r->path) strcpy(q + 1, f); free(f); } char bt[80]; if (r->body_n && hdr_get(r->hdr, r->hdr_n, "Content-Type", bt, sizeof bt) && ci_find(bt, strlen(bt), "urlencoded")) { char *f = form_utf8(r->body, r->body_n); free(r->body); r->body = f; r->body_n = strlen(f); } }
    /* the start pages Explorer and Internet Config come with (a new user's first window): both are gone from the net */
    if (!strcmp(r->method, "GET") && !strcmp(r->path, "/") && (!strcmp(r->host, "home.microsoft.com") || !strcmp(r->host, "livepage.apple.com") || !strcmp(r->host, "www.apple.excite.com") || !strcmp(r->host, "apple.excite.com"))) { redirect(c, START); goto done; }
    { char w[900], u[1000]; if (words_of(r, w, sizeof w)) { snprintf(u, sizeof u, SEARCH "%s", w); redirect(c, u); goto done; } }
    if (!strncmp(r->path, "/__wb/go/", 9)) {	/* a picture: yes. None: no (IE calls every picture of a script 1 x 0, but it does tell onload from onerror) */
        if (co_cur) co_cur->client = c; int y = job_ask(atoi(r->path + 9)); static const unsigned char g[] = { 'G','I','F','8','9','a',1,0,1,0,0x80,0,0,255,255,255,0,0,0,'!',0xf9,4,1,0,0,0,0,',',0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,';' };
        if (y) reply(c, 200, "image/gif", (const char *)g, sizeof g, NEVER); else reply(c, 404, "text/plain", "", 0, NEVER); goto done; }
    if (!strncmp(r->path, "/__wb/dbg", 9)) { char b[9000]; int f = open("/private/tmp/wb_dbg.html", O_RDONLY, 0); long n = f >= 0 ? (long)read(f, b, sizeof b) : 0; if (f >= 0) close(f); reply(c, 200, "text/html", b, n > 0 ? (size_t)n : 0, NEVER); goto done; }	/* a script for the page there, while testing */
    if (!strncmp(r->path, "/__wb/get/", 10) || !strncmp(r->path, "/__wb/st/", 9) || !strncmp(r->path, "/__wb/save/", 11) || !strncmp(r->path, "/__wb/stop/", 11)) { save_page(c, r->path); goto done; }
    if (!strncmp(r->path, "/__wb/an/", 9)) { int v[2] = {0}; sbuf o = {0}; nums(r->path + 9, v, 2); const char *q = r->path + 9; for (int i = 0; i < 2 && q; i++) { q = strchr(q, '/'); if (q) q++; } wb_place(v[0], v[1], q ? q : "", &o); reply(c, 200, "text/html", o.p, o.n, NEVER); free(o.p); goto done; }	/* a link to a place in a long page */
    if (!strncmp(r->path, "/__wb/sl/", 9)) { int v[3] = {0}; sbuf o = {0}; nums(r->path + 9, v, 3); wb_slice(v[0], v[1], v[2], &o); reply(c, 200, "text/html; charset=iso-8859-1", o.p, o.n, NEVER); free(o.p); goto done; }	/* a piece of a long page (wb_layout.c: slices) */
    if (!strncmp(r->path, "/__wb/re/", 9) || !strncmp(r->path, "/__wb/job/", 10)) {	/* the page there wants its insides: made for the window as it is now, or fuller than before (page_js, wb_layout.c) */
        if (co_cur) co_cur->client = c; int jb = r->path[6] == 'j', v[6] = {0}; sbuf o = {0}; if (nums(r->path + (jb ? 10 : 9), v, 6) >= 4) { win_told(v[1], v[2], v[3]); if (jb ? job_part(v[0], &o, v) : page_again(v[0], &o, v)) ; else if (!client_gone()) sb_str(&o, jb ? "<html></html>" : "<html><body><script>parent.wbN()</script></body></html>"); }
        reply(c, 200, "text/html; charset=iso-8859-1", o.p ? o.p : "", o.n, NEVER); free(o.p); goto done; }
    if (!strcmp(r->path, "/__wb/dot.gif")) { static const unsigned char g[] = { 'G','I','F','8','9','a',1,0,1,0,0x80,0,0,255,255,255,0,0,0,'!',0xf9,4,1,0,0,0,0,',',0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,';' }; reply(c, 200, "image/gif", (const char *)g, sizeof g, LASTS); goto done; }
    if (!strncmp(r->path, "/__wb/font/", 11)) { uint32_t id = 0; for (const char *h = r->path + 11; wb_isdigit((unsigned char)*h) || (*h >= 'a' && *h <= 'f'); h++) id = id * 16 + (uint32_t)(wb_isdigit((unsigned char)*h) ? *h - '0' : *h - 'a' + 10); wfile *f = wbf_find(id); if (f && f->state == 1) reply(c, 200, "font/ttf", (char *)f->d, f->n, LASTS); else reply(c, 404, "text/plain", "", 0, 0); goto done; }
    if (!strncmp(r->path, "/__wb/", 6)) { unsigned char *o = 0; size_t on = 0; if (wb_box_draw(r->path + 6, &o, &on)) reply(c, 404, "text/plain", "", 0, 0); else { reply(c, 200, "image/png", (char *)o, on, LASTS); free(o); } goto done; }
    if (co_cur) co_cur->client = c; { size_t pl = strcspn(r->path, "?"); static const char *const xt[] = {".jpg", ".jpeg", ".png", ".gif", ".webp", ".svg", ".avif", 0}; pic = strstr(r->path, "__wb=") != 0; for (int i = 0; xt[i] && !pic; i++) { size_t l = strlen(xt[i]); if (pl > l && !ci_ncmp(r->path + pl - l, xt[i], l)) pic = 1; } if (pic) { if (!pics_n++) pics_from = now_ms(); pics_busy++; } }
    size_t ul = strlen(r->host) + strlen(r->path) + 40; char *url = malloc(ul); if (r->explicit_port) snprintf(url, ul, "http://%s:%d%s", r->host, r->port, r->path); else snprintf(url, ul, "http://%s%s", r->host, r->path); int get = !strcmp(r->method, "GET"); if (get) asked = dupl(url, strlen(url));
    if (get) { char *k = img_key(url); cent *e = cache_find(k); free(k); if (strstr(url, "__wb=")) { char rf[2100], *rp = 0; if (hdr_get(r->hdr, r->hdr_n, "Referer", rf, sizeof rf)) rp = rf; e = view_get(url, rp); } if (e) { if (!e->state) cache_wait(e, 25000); if (e->state == 1) { svg_draw(e); char *d = dupl(e->d, e->n); size_t n = e->n; char ct[80]; strcpy(ct, e->ct); reply(c, 200, ct, d, n, LASTS); free(d); free(url); goto done; } if (e->state == 2 && e->exp >= now_s()) { static const unsigned char dot[] = { 'G','I','F','8','9','a',1,0,1,0,0x80,0,0,255,255,255,0,0,0,'!',0xf9,4,1,0,0,0,0,',',0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,';' }; reply(c, 200, "image/gif", (const char *)dot, sizeof dot, LASTS); free(url); goto done; } } }
    buf_t ex = {0}; char v[8192]; int img = 0; { size_t pl = strcspn(r->path, "?"); static const char *xt[] = {".jpg", ".jpeg", ".png", ".gif", ".webp", ".svg", 0}; for (int i = 0; xt[i]; i++) { size_t l = strlen(xt[i]); if (pl > l && !ci_ncmp(r->path + pl - l, xt[i], l)) img = 1; } }
    buf_str(&ex, img ? "Accept: image/jpeg,image/png,image/gif,image/webp;q=0.8,image/svg+xml,*/*;q=0.5\r\n" : "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\nSec-Fetch-Dest: document\r\nSec-Fetch-Mode: navigate\r\nSec-Fetch-Site: none\r\nUpgrade-Insecure-Requests: 1\r\n");
    static const char *fwd[] = {"Content-Type", "Authorization", "Range", 0}; for (int i = 0; fwd[i]; i++) if (hdr_get(r->hdr, r->hdr_n, fwd[i], v, sizeof v)) { buf_str(&ex, fwd[i]); buf_str(&ex, ": "); buf_str(&ex, v); buf_str(&ex, "\r\n"); } if (hdr_get(r->hdr, r->hdr_n, "Referer", v, sizeof v)) { buf_str(&ex, "Referer: "); buf_str(&ex, !strncmp(v, "http://", 7) ? "https://" : ""); buf_str(&ex, !strncmp(v, "http://", 7) ? v + 7 : v); buf_str(&ex, "\r\n"); }
    if (!pic && !img) { char rf[2100]; if (!hdr_get(r->hdr, r->hdr_n, "Referer", rf, sizeof rf)) jobs_leave(asked); }	/* an address typed: the page before is done with */
    resp_t a; int e = fetch_url(r->method, &url, ex.p, r->body_n || !strcmp(r->method, "POST") ? (r->body ? r->body : "") : 0, r->body_n, &a, c, get ? 1 : 2); free(ex.p); long long t1 = now_ms();
    if (e) { char m[600]; snprintf(m, sizeof m, "<p><b>%s</b> could not be reached%s.</p><p>Check the Internet connection, or try again.</p>", r->host, e == -2 ? ": there is no site with that name" : ""); send_page(c, 502, "Cannot open page", m); free(url); goto done; }
    if (a.streamed) { wb_log("[file] %s: passed through\n", url); resp_free(&a); free(url); goto done; }
    if (!get && a.status >= 301 && a.status <= 303) { redirect(c, url); resp_free(&a); free(url); goto done; }
    if (ci_find(a.ct, strlen(a.ct), "html") || (!a.ct[0] && a.body.n && a.body.p[0] == '<')) {
        jobs_leave(asked);
        buf_t o = {0}, rf = {0}; char *go = 0, *form = 0; int hops = 0; job *again = 0; while (make_page(&a.body, a.ct, url, &o, &rf, &go, &form, get ? &again : 0)) {	/* a script went elsewhere */
            if (!form && ++hops < 8 && strcmp(strchr(go, ':') ? strchr(go, ':') : go, strchr(url, ':') ? strchr(url, ':') : url)) { redirect(c, go); free(go); free(rf.p); resp_free(&a); free(url); goto done; }
            resp_free(&a); buf_t x2 = {0}; buf_str(&x2, "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\nSec-Fetch-Dest: document\r\nSec-Fetch-Mode: navigate\r\nSec-Fetch-Site: same-origin\r\nUpgrade-Insecure-Requests: 1\r\nReferer: "); buf_str(&x2, url); buf_str(&x2, "\r\n"); if (form) buf_str(&x2, "Content-Type: application/x-www-form-urlencoded\r\n");
            free(url); url = go; go = 0; int e2 = ++hops > 6 ? -1 : fetch_url(form ? "POST" : "GET", &url, x2.p, form, form ? strlen(form) : 0, &a, -1, 1); free(x2.p); free(form); form = 0; if (e2) { send_page(c, 502, "Cannot open page", "<p>This page keeps going around in circles.</p>"); free(rf.p); free(url); goto done; } } buf_t more = {0}; if (rf.n) { buf_str(&more, "Refresh: "); buf_add(&more, rf.p, rf.n); buf_str(&more, "\r\n"); }
        if (again) { again->asked = asked; asked = 0; }
        buf_t h = {0}; char l[160]; snprintf(l, sizeof l, "HTTP/1.0 %d OK\r\nContent-Type: text/html; charset=iso-8859-1\r\nContent-Length: %lu\r\n", a.status, (unsigned long)o.n); buf_str(&h, l); if (more.p) buf_add(&h, more.p, more.n); buf_str(&h, "Connection: close\r\n\r\n"); buf_add(&h, o.p, o.n); fd_write_all(c, h.p, h.n);
        wb_log("[time] %s: web %lld ms, all %lld ms (%lld KB and %ld ms of work since we began)\n", url, t1 - t0, now_ms() - t0, net_in / 1024, cpu_ms()); free(h.p); free(more.p); free(rf.p); free(o.p); }
    else if (!ci_ncmp(a.ct, "image/", 6) && a.status == 200) { unsigned char *o = 0; size_t on = 0; const char *oct = 0; if (!wb_image_fit((unsigned char *)a.body.p, a.body.n, a.ct, 760, 0, &o, &on, &oct)) { reply(c, 200, oct, (char *)o, on, LASTS); free(o); } else reply(c, 200, a.ct, a.body.p, a.body.n, LASTS); }
    else { buf_t h = {0}; char l[160]; if (!ci_ncmp(a.ct, "text/", 5) || ci_find(a.ct, strlen(a.ct), "json")) { snprintf(l, sizeof l, "text/plain; charset=utf-8"); } else snprintf(l, sizeof l, "%.150s", a.ct[0] ? a.ct : "text/plain"); reply(c, a.status, l, a.body.p ? a.body.p : "", a.body.n, 0); free(h.p); }
    resp_free(&a); free(url);
done: if (pic) { pics_busy--; pics_at = now_ms(); pics_wait += pics_at - t0; if (!pics_say) { pics_say = 1; if (co_spawn(pics_co, 0)) pics_say = 0; } } free(asked); free(r->body); free(r);
}
static int tl_on = -1;	/* /private/tmp/wb_times there: one line for every request, to see where the time goes */
static void serve_co(void *a) {
    int c = (int)(intptr_t)a; long long t0 = now_ms(), t1; if (tl_on < 0) tl_on = access("/private/tmp/wb_times", 0) == 0; if (!tl_on) { handle(c); close(c); return; }
    char b[90] = {0}; wait_fd(c, 0, 30); t1 = now_ms(); recvfrom(c, b, sizeof b - 1, 2 /* MSG_PEEK */, 0, 0); b[strcspn(b, "\r\n")] = 0; handle(c); long long t2 = now_ms(); close(c);
    wb_log("[req] %lld accepted, +%lld asked, +%lld answered  %.70s\n", t0 % 1000000, t1 - t0, t2 - t0, b);
}
