/* The web side: requests over kept-open connections, compressed; cookies; the shared cache. Included by webbridge.c. */
static int main_port = 8080;
static void lower(char *s) { for (; *s; s++) *s = (char)wb_tolower((unsigned char)*s); }

/* ------------------------------------------------------------------ cookies (kept here, not in IE: it knows neither
 * Secure nor SameSite, holds 20 per site, and the page scripts need them too) */
typedef struct cookie { struct cookie *next; char *dom, *path, *name, *val; int hostonly, httponly, secure; long exp; } cookie;	/* exp 0: until WebBridge ends */
static cookie *jar; static int jar_dirty; static long jar_saved;
static const char *jar_file(void) { return main_port == 8080 ? "/private/var/db/.tenlives-web" : "/tmp/.wbjar"; }
static long days(int y, int m, int d) { y -= m <= 2; long era = y / 400; int yoe = (int)(y - era * 400), doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468; }
static long http_date(const char *s) {		/* any of the usual forms */
    static const char *mo = "janfebmaraprmayjunjulaugsepoctnovdec"; int d = 0, y = 0, m = 0, hh = 0, mm = 0, ss = 0;
    for (const char *p = s; *p; ) {
        if (wb_isdigit((unsigned char)*p)) { int v = atoi(p); const char *q = p; while (wb_isdigit((unsigned char)*q)) q++; if (*q == ':') { hh = v; mm = atoi(q + 1); q++; while (wb_isdigit((unsigned char)*q)) q++; if (*q == ':') { ss = atoi(q + 1); q++; while (wb_isdigit((unsigned char)*q)) q++; } } else if (!d && v < 32 && q - p < 3) d = v; else if (!y) y = v < 70 ? 2000 + v : v < 100 ? 1900 + v : v; p = q; }
        else if ((*p | 32) >= 'a' && (*p | 32) <= 'z') { if (!m) for (int i = 0; i < 12; i++) if (!ci_ncmp(p, mo + i * 3, 3)) m = i + 1; while ((*p | 32) >= 'a' && (*p | 32) <= 'z') p++; } else p++;
    }
    if (!d || !m || !y) return -1; if (y > 2037) y = 2037; return days(y, m, d) * 86400 + hh * 3600 + mm * 60 + ss;
}
static void cookie_free(cookie *c) { free(c->dom); free(c->path); free(c->name); free(c->val); free(c); }
static char *dupl(const char *s, size_t n) { char *p = malloc(n + 1); memcpy(p, s, n); p[n] = 0; return p; }
static int dom_match(const char *host, const char *dom) { size_t h = strlen(host), d = strlen(dom); return h == d ? !strcmp(host, dom) : h > d && host[h - d - 1] == '.' && !strcmp(host + h - d, dom); }
static void jar_put(const char *host, const char *rpath, const char *line, size_t n, int from_js) {
    const char *e = line + n, *p = line; while (p < e && wb_isspace((unsigned char)*p)) p++; const char *semi = memchr(p, ';', (size_t)(e - p)), *ne = semi ? semi : e, *eq = memchr(p, '=', (size_t)(ne - p)); if (!eq) return;
    cookie *c = calloc(1, sizeof *c); const char *z = eq; while (z > p && wb_isspace((unsigned char)z[-1])) z--; c->name = dupl(p, (size_t)(z - p)); const char *v = eq + 1; while (v < ne && *v == ' ') v++; z = ne; while (z > v && wb_isspace((unsigned char)z[-1])) z--; c->val = dupl(v, (size_t)(z - v)); c->hostonly = 1; int bad = !c->name[0] || z - v > 8192, maxage = 0;
    for (p = ne; p < e; ) {
        p++; while (p < e && wb_isspace((unsigned char)*p)) p++; const char *q = memchr(p, ';', (size_t)(e - p)); if (!q) q = e; const char *x = memchr(p, '=', (size_t)(q - p)); size_t kl = (size_t)((x ? x : q) - p); const char *av = x ? x + 1 : q; size_t al = (size_t)(q - av); while (al && wb_isspace((unsigned char)av[al - 1])) al--;
        #define ATT(s) (kl == sizeof s - 1 && !ci_ncmp(p, s, kl))
        if (ATT("domain") && al) { if (*av == '.') { av++; al--; } free(c->dom); c->dom = dupl(av, al); lower(c->dom); if (!strchr(c->dom, '.') || !dom_match(host, c->dom)) bad = 1; c->hostonly = 0; } else if (ATT("path") && al && *av == '/') { free(c->path); c->path = dupl(av, al); }
        else if (ATT("max-age")) { char t[24]; size_t k = al < 23 ? al : 23; memcpy(t, av, k); t[k] = 0; long long s = atoll(t); c->exp = s <= 0 ? 1 : now_s() + (long)(s > 34560000 ? 34560000 : s); maxage = 1; } else if (ATT("expires") && !maxage) { char t[64]; size_t k = al < 63 ? al : 63; memcpy(t, av, k); t[k] = 0; long x2 = http_date(t); if (x2 >= 0) c->exp = x2 ? x2 : 1; } else if (ATT("secure")) c->secure = 1; else if (ATT("httponly")) c->httponly = 1;
        p = q; }
    if (!c->dom) c->dom = dupl(host, strlen(host)); if (!c->path) { const char *q = strchr(rpath, '?'); size_t l = q ? (size_t)(q - rpath) : strlen(rpath); while (l > 1 && rpath[l - 1] != '/') l--; if (l > 1) l--; c->path = dupl(l ? rpath : "/", l ? l : 1); }
    if (bad || (from_js && c->httponly)) { cookie_free(c); return; }
    for (cookie **t = &jar; *t; t = &(*t)->next) if (!strcmp((*t)->name, c->name) && !strcmp((*t)->dom, c->dom) && !strcmp((*t)->path, c->path)) { cookie *o = *t; if (from_js && o->httponly) { cookie_free(c); return; } *t = o->next; cookie_free(o); break; }
    jar_dirty = 1; if (c->exp && c->exp <= now_s()) { cookie_free(c); return; } c->next = jar; jar = c;
    int cnt = 0; for (cookie **t = &jar; *t; ) if (++cnt > 3000) { cookie *o = *t; *t = o->next; cookie_free(o); } else t = &(*t)->next;
}
static void jar_get(const char *host, const char *path, buf_t *o, int for_js) {	/* "a=1; b=2" */
    long now = now_s(); int k = 0;
    for (cookie *c = jar; c; c = c->next) {
        if ((c->exp && c->exp <= now) || (for_js && c->httponly) || !(c->hostonly ? !strcmp(host, c->dom) : dom_match(host, c->dom))) continue; size_t l = strlen(c->path); if (strncmp(path, c->path, l) || (l > 1 && c->path[l - 1] != '/' && path[l] && path[l] != '/' && path[l] != '?')) continue;
        if (k++) buf_str(o, "; "); buf_str(o, c->name); buf_str(o, "="); buf_str(o, c->val); }
}
static void jar_save(void) {
    buf_t b = {0}; char t[32]; for (cookie *c = jar; c; c = c->next) if (c->exp > now_s()) { snprintf(t, sizeof t, "%ld %d%d%d ", c->exp, c->hostonly, c->httponly, c->secure); buf_str(&b, t); buf_str(&b, c->dom); buf_str(&b, " "); buf_str(&b, c->path); buf_str(&b, " "); buf_str(&b, c->name); buf_str(&b, "="); buf_str(&b, c->val); buf_str(&b, "\n"); }
    int fd = open(jar_file(), O_WRONLY | O_CREAT | O_TRUNC, 0600); if (fd >= 0) { write(fd, b.p ? b.p : "", b.n); close(fd); } free(b.p); jar_dirty = 0; jar_saved = now_s();
}
/* DuckDuckGo's own settings (its Settings page keeps them as these cookies; https://duckduckgo.com/duckduckgo-help-pages/settings/params), unless there are some already:
 * no invitations to install its browser or extension, to its newsletter or tips (the box lay over the results), and Celsius outside the USA */
static void jar_defaults(void) {
    char z[200]; long n = readlink("/etc/localtime", z, sizeof z - 1); z[n > 0 ? n : 0] = 0;
    static const char *us[] = {"New_York", "Chicago", "Denver", "Los_Angeles", "Phoenix", "Anchorage", "Honolulu", "Detroit", "Boise", "Indiana", "/US/", "Louisville", "Juneau", "Nome", "Kentucky", "Menominee", "EST", "CST", "MST", "PST", "HST", 0}; int usa = !z[0]; for (int i = 0; us[i]; i++) if (strstr(z, us[i])) usa = 1;
    static const char *set[] = {"ak=-1", "ax=-1", "aq=-1", "ao=-1", "ap=-1", "au=-1", "aj=m", 0};
    for (int i = 0; set[i]; i++) { size_t l = strcspn(set[i], "="); cookie *c = jar; while (c && !(strstr(c->dom, "duckduckgo.com") && strlen(c->name) == l && !strncmp(c->name, set[i], l))) c = c->next; if (c || (usa && !strcmp(set[i], "aj=m"))) continue;
        char t[80]; snprintf(t, sizeof t, "%s; path=/; max-age=31536000", set[i]); jar_put("duckduckgo.com", "/", t, strlen(t), 0); }
}
static void jar_load_file(void) {
    int fd = open(jar_file(), O_RDONLY, 0); if (fd < 0) return; buf_t b = {0}; char t[8192]; long n; while ((n = read(fd, t, sizeof t)) > 0 && b.n < (4u << 20)) buf_add(&b, t, (size_t)n); close(fd);
    for (char *l = b.p; l && *l; ) { char *e = strchr(l, '\n'); if (!e) break; *e = 0; char *f = strchr(l, ' '), *d = f ? strchr(f + 1, ' ') : 0, *p = d ? strchr(d + 1, ' ') : 0, *q = p ? strchr(p + 1, ' ') : 0, *v = p ? strchr(p + 1, '=') : 0; (void)q;
        if (p && v) { char *nm = strchr(p + 1, ' '); if (nm && nm < v) { *d = *nm = *v = 0; char *path = strchr(d + 1, ' '); (void)path; cookie *c = calloc(1, sizeof *c); c->exp = atoll(l); c->hostonly = f[1] == '1'; c->httponly = f[2] == '1'; c->secure = f[3] == '1'; *p = 0; c->dom = dupl(d + 1, strlen(d + 1)); c->path = dupl(p + 1, strlen(p + 1)); c->name = dupl(nm + 1, strlen(nm + 1)); c->val = dupl(v + 1, strlen(v + 1)); c->next = jar; jar = c; } } l = e + 1; }
    free(b.p);
}
static void jar_load(void) { jar_load_file(); jar_defaults(); }

/* ------------------------------------------------------------------ connections, kept open between requests */
typedef struct conn { struct conn *next; up_t *u; char host[200]; int port, tls; long idle; size_t p, n; char b[16384]; } conn;
static conn *pool; static struct hn { char host[200]; int n; } hostn[48]; enum { PER_HOST = 6 };
static void conn_free(conn *c) { if (c->u) { up_close(c->u); free(c->u); } free(c); }
static struct hn *host_slot(const char *h) { struct hn *f = 0; for (int i = 0; i < 48; i++) { if (hostn[i].n && !strcmp(hostn[i].host, h)) return &hostn[i]; if (!hostn[i].n && !f) f = &hostn[i]; } if (f) snprintf(f->host, sizeof f->host, "%s", h); return f; }
static conn *conn_get(const char *host, int port, int tls, int fresh, int *err) {	/* *err: -1 no connection, -2 no such name */
    if (!fresh) for (conn **t = &pool; *t; t = &(*t)->next) if ((*t)->port == port && (*t)->tls == tls && !strcmp((*t)->host, host)) { conn *c = *t; *t = c->next; return c; }
    conn *c = calloc(1, sizeof *c); c->u = calloc(1, sizeof *c->u); snprintf(c->host, sizeof c->host, "%s", host); c->port = port; c->tls = tls;
    int e = up_open(c->u, host, port, tls); if (e) { *err = e; free(c->u); free(c); return 0; } return c;
}
static void conn_put(conn *c) { c->idle = now_s(); c->p = c->n = 0; if (c->tls) sess_keep(c->host, &c->u->sc); c->next = pool; pool = c; int k = 0; for (conn **t = &pool; *t; ) if (++k > 40) { conn *o = *t; *t = o->next; conn_free(o); } else t = &(*t)->next; }
static long rd_fill(conn *c) { c->p = 0; long r = up_read(c->u, c->b, sizeof c->b); c->n = r > 0 ? (size_t)r : 0; return r; }
static int rd_line(conn *c, buf_t *o) { for (;;) { if (c->p == c->n && rd_fill(c) <= 0) return -1; char *e = memchr(c->b + c->p, '\n', c->n - c->p); size_t l = e ? (size_t)(e - (c->b + c->p)) + 1 : c->n - c->p; if (buf_add(o, c->b + c->p, l) || o->n > 262144) return -1; c->p += l; if (e) return 0; } }

typedef struct { int status, streamed; buf_t hdr, body; char ct[160]; long maxage; } resp_t;	/* hdr: status line and headers */
static void resp_free(resp_t *r) { free(r->hdr.p); free(r->body.p); memset(r, 0, sizeof *r); }
static int can_hold(const char *ct) { return !ct[0] || ci_find(ct, strlen(ct), "html") || ci_find(ct, strlen(ct), "text/") || ci_find(ct, strlen(ct), "javascript") || ci_find(ct, strlen(ct), "json") || ci_find(ct, strlen(ct), "xml") || !ci_ncmp(ct, "image/", 6) || ci_find(ct, strlen(ct), "x-www-form"); }
enum { SINK = 1 << 20 };	/* client numbers from here on: files being saved (wb_save.c) */
static int sink_hdr(int c, resp_t *r, long long len); static int sink_all(int c, const char *p, size_t n);
static int fd_write_hdr(int c, resp_t *r, long long len) {	/* a download passed straight through */
    buf_t o = {0}; char t[80]; snprintf(t, sizeof t, "HTTP/1.0 %d OK\r\n", r->status); buf_str(&o, t); static const char *keep[] = {"Content-Type", "Content-Disposition", "Last-Modified", "Content-Range", "Accept-Ranges", 0}; char v[1024];
    for (int i = 0; keep[i]; i++) if (hdr_get(r->hdr.p, r->hdr.n, keep[i], v, sizeof v)) { buf_str(&o, keep[i]); buf_str(&o, ": "); buf_str(&o, v); buf_str(&o, "\r\n"); } if (len >= 0) { snprintf(t, sizeof t, "Content-Length: %lld\r\n", len); buf_str(&o, t); } buf_str(&o, "Connection: close\r\n\r\n"); int e = fd_write_all(c, o.p, o.n); free(o.p); return e;
}
/* one request. 0: r is filled in; -1 could not connect or broken off, -2 unknown name. client >= 0: other kinds of files
 * (downloads) go straight there while they arrive. extra: further header lines */
#define NOCOOKIE "X-NC: 1\r\n"	/* first in extra: without the cookies */
static int http_req(const char *method, const char *host, int port, int tls, const char *path, const char *extra, const char *body, size_t bn, resp_t *r, int client) {
    struct hn *hn; while (co_cur && (hn = host_slot(host)) && hn->n >= PER_HOST) co_wait(hn, 15000); hn = host_slot(host); if (hn) hn->n++;
    int rc = -1; memset(r, 0, sizeof *r); buf_t q = {0}; char pb[24];
    buf_str(&q, method); buf_str(&q, " "); for (const char *p = path; *p; ) { size_t l = 0; while ((unsigned char)p[l] > 32 && (unsigned char)p[l] < 127) l++; buf_add(&q, p, l); p += l; if (*p) { char h[4]; snprintf(h, sizeof h, "%%%02X", (unsigned char)*p++); buf_str(&q, h); } }	/* archive.org sends one to an address with a space in it, and answers "Bad Request" when asked for that */
    buf_str(&q, " HTTP/1.1\r\nHost: "); buf_str(&q, host); if (port != (tls ? 443 : 80)) { snprintf(pb, sizeof pb, ":%d", port); buf_str(&q, pb); }
    buf_str(&q, "\r\nUser-Agent: " UA "\r\nAccept-Language: en-CA,en;q=0.9,fr;q=0.8\r\nAccept-Encoding: gzip\r\nConnection: keep-alive\r\n"); int nc = extra && !strncmp(extra, NOCOOKIE, sizeof NOCOOKIE - 1); if (nc) extra += sizeof NOCOOKIE - 1; else { buf_t ck = {0}; jar_get(host, path, &ck, 0); if (ck.n) { buf_str(&q, "Cookie: "); buf_add(&q, ck.p, ck.n); buf_str(&q, "\r\n"); } free(ck.p); }
    if (extra) buf_str(&q, extra); if (body) { snprintf(pb, sizeof pb, "%lu", (unsigned long)bn); buf_str(&q, "Content-Length: "); buf_str(&q, pb); buf_str(&q, "\r\n"); } buf_str(&q, "\r\n");
    for (int attempt = 0; attempt < 3; attempt++) {
        int err = -1; conn *c = conn_get(host, port, tls, attempt == 2, &err); if (!c) { rc = err; break; } int reused = c->idle != 0;
        if (up_write(c->u, q.p, q.n) || (bn && up_write(c->u, body, bn)) || rd_fill(c) <= 0) { int te = up_tls_error(c->u); conn_free(c); if (reused) continue; if (te) wb_log("[net] %s: tls error %d\n", host, te); break; }	/* an idle connection the server had closed: again, with a new one */
        int ok = 0; for (;;) { r->hdr.n = 0; ok = 1; while (ok) { size_t at = r->hdr.n; if (rd_line(c, &r->hdr)) ok = 0; else if (r->hdr.n - at <= 2 && at) break; } if (!ok) break; char *sp = strchr(r->hdr.p, ' '); r->status = sp ? atoi(sp + 1) : 0; if (r->status != 100 && r->status != 103) break; }
        if (!ok) { conn_free(c); break; }
        char te[64] = "", cl[32] = "", ce[64] = "", co[64] = "", cc[256] = ""; hdr_get(r->hdr.p, r->hdr.n, "Transfer-Encoding", te, sizeof te); hdr_get(r->hdr.p, r->hdr.n, "Content-Length", cl, sizeof cl); hdr_get(r->hdr.p, r->hdr.n, "Content-Encoding", ce, sizeof ce); hdr_get(r->hdr.p, r->hdr.n, "Connection", co, sizeof co); hdr_get(r->hdr.p, r->hdr.n, "Content-Type", r->ct, sizeof r->ct); hdr_get(r->hdr.p, r->hdr.n, "Cache-Control", cc, sizeof cc);
        { const char *m = ci_find(cc, strlen(cc), "max-age="); r->maxage = m ? atoll(m + 8) : -1; if (ci_find(cc, strlen(cc), "no-store")) r->maxage = 0; }
        for (const char *l = r->hdr.p; l < r->hdr.p + r->hdr.n; ) { const char *e = memchr(l, '\n', (size_t)(r->hdr.p + r->hdr.n - l)); if (!e) break; if (!nc && !ci_ncmp(l, "set-cookie:", 11)) jar_put(host, path, l + 11, (size_t)(e - l - 11), 0); l = e + 1; }
        int chunked = ci_find(te, strlen(te), "chunked") != 0, none = !strcmp(method, "HEAD") || r->status == 204 || r->status == 304; long long left = none ? 0 : chunked ? -2 : cl[0] ? atoll(cl) : -1; int whole = 1, gz = ci_find(ce, strlen(ce), "gzip") || ci_find(ce, strlen(ce), "deflate");
        int sunk = client >= SINK, stream = client >= 0 && !gz && !none && r->status < 300 && (!can_hold(r->ct) || left > (16 << 20)); if (stream) { r->streamed = 1; if (sunk ? sink_hdr(client, r, chunked ? -1 : left) : fd_write_hdr(client, r, chunked ? -1 : left)) whole = 0; }
        while (whole && left) {
            if (left == -2) { buf_t ln = {0}; if (rd_line(c, &ln)) { free(ln.p); whole = 0; break; } unsigned long v = 0; for (char *p = ln.p; *p; p++) { int d = wb_tolower((unsigned char)*p); if (d >= '0' && d <= '9') v = v * 16 + (unsigned)(d - '0'); else if (d >= 'a' && d <= 'f') v = v * 16 + (unsigned)(d - 'a' + 10); else break; } free(ln.p); if (!v) { for (;;) { buf_t t = {0}; int z = rd_line(c, &t); size_t tn = t.n; free(t.p); if (z || tn <= 2) break; } break; }
                size_t need = v; while (need) { if (c->p == c->n && rd_fill(c) <= 0) { whole = 0; break; } size_t k = c->n - c->p < need ? c->n - c->p : need; if (stream ? sunk ? sink_all(client, c->b + c->p, k) : fd_write_all(client, c->b + c->p, k) : buf_add(&r->body, c->b + c->p, k)) { whole = 0; break; } c->p += k; need -= k; } if (whole) { buf_t t = {0}; if (rd_line(c, &t)) whole = 0; free(t.p); } }
            else { if (c->p == c->n) { if (rd_fill(c) <= 0) { if (left > 0) whole = 0; left = left == -1 ? 0 : left; if (left == 0) { ci_ncmp("", "", 0); co[0] = 'c'; strcpy(co, "close"); } break; } } size_t k = c->n - c->p; if (left > 0 && (long long)k > left) k = (size_t)left; if (stream ? sunk ? sink_all(client, c->b + c->p, k) : fd_write_all(client, c->b + c->p, k) : buf_add(&r->body, c->b + c->p, k)) { whole = 0; break; } c->p += k; if (left > 0) left -= (long long)k; }
            if (!stream && r->body.n > (24u << 20)) { whole = 0; break; }
        }
        if (whole && !ci_find(co, strlen(co), "close") && c->p == c->n) conn_put(c); else conn_free(c);
        if (gz && r->body.n) { buf_t d = {0}; inflate_buf(r->body.p, r->body.n, &d, 40u << 20); free(r->body.p); r->body = d; }
        rc = 0; break;
    }
    free(q.p); if (hn) { hn->n--; co_wake(hn); } if (rc) resp_free(r); return rc;
}

/* ------------------------------------------------------------------ URLs */
typedef struct { int tls, port, explicit_port; char host[256]; char *path; } url_t;	/* free(path) */
static int url_parse(const char *u, url_t *o) {
    memset(o, 0, sizeof *o); o->tls = !ci_ncmp(u, "https://", 8); if (!o->tls && ci_ncmp(u, "http://", 7)) return -1; u += o->tls ? 8 : 7; size_t l = 0; while (u[l] && u[l] != '/' && u[l] != '?' && u[l] != '#') l++; const char *at = memchr(u, '@', l); const char *h = at ? at + 1 : u; size_t hl = l - (size_t)(h - u); if (!hl || hl > 250) return -1;
    memcpy(o->host, h, hl); lower(o->host); char *c = strchr(o->host, ':'); o->port = o->tls ? 443 : 80; if (c) { *c = 0; int p = atoi(c + 1); if (p && p != o->port) { o->port = p; o->explicit_port = 1; } } const char *p = u + l; size_t pl = strcspn(p, "#"); o->path = malloc(pl + 2); size_t w = 0; if (*p != '/') o->path[w++] = '/'; memcpy(o->path + w, p, pl); o->path[w + pl] = 0; return 0;
}
static char *url_abs(const char *base, const char *ref) { sbuf b = {0}; url_resolve(base, ref, &b); return b.p ? b.p : dupl("", 0); }
static struct { char h[80]; long t; } plain[32]; static int plain_next;	/* hosts found to have no HTTPS */
static int is_plain(const char *h) { for (int i = 0; i < 32; i++) if (!strcmp(plain[i].h, h) && now_s() - plain[i].t < 600) return 1; return 0; }

/* a whole fetch: HTTPS first, redirects followed. *url (malloc'd) becomes the final address */
#ifndef CHEETAH
/* WB_TAPE=dir (tests only): every answer from the web is kept there and played back the next time, so a hundred sites are asked once and not at every
 * run, and two runs see the same pages. WB_TAPE_ONLY=1: what is not on the tape does not exist. */
static int tape_name(char *o, size_t n, const char *m, const char *host, int port, const char *path, const char *body, size_t bn) {
    const char *d = getenv("WB_TAPE"); if (!d || !*d) return 0; uint32_t a = 2166136261u, b = 5381; char k[9000]; snprintf(k, sizeof k, "%s %s:%d%s", m, host, port, path);
    for (char *q = k; *q; ) { size_t l = strspn(q, "0123456789"); if (l >= 10) { a = (a ^ '#') * 16777619u; b = b * 33 ^ '#'; q += l; continue; } a = (a ^ (unsigned char)*q) * 16777619u; b = b * 33 ^ (unsigned char)*q; q++; }	/* times of day in addresses do not count */
    if (bn > 0 && body) a ^= (uint32_t)bn; snprintf(o, n, "%s/%.60s_%08x%08x", d, host, a, b); return 1;
}
static int tape_req(const char *m, const char *host, int port, int tls, const char *path, const char *extra, const char *body, size_t bn, resp_t *r, int client) {
    char f[600], t[640]; if (!tape_name(f, sizeof f, m, host, port, path, body, bn)) return http_req(m, host, port, tls, path, extra, body, bn, r, client);
    FILE *h = fopen(f, "rb"); if (h) { { static int dl = -1; if (dl < 0) { const char *x = getenv("WB_TAPE_DELAY"); dl = x ? atoi(x) : 0; } if (dl > 0) { uint32_t z = 0; for (const char *q = f; *q; q++) z = z * 31 + (unsigned char)*q; co_sleep(dl / 2 + (int)(z % (unsigned)dl)); } } long v[5]; memset(r, 0, sizeof *r); if (fread(v, sizeof v, 1, h) == 1 && fread(r->ct, sizeof r->ct, 1, h) == 1) { if (v[4]) { fclose(h); return (int)v[4]; } r->status = (int)v[0]; r->maxage = v[1]; char *b = malloc((size_t)(v[2] > v[3] ? v[2] : v[3]) + 1); if (fread(b, 1, (size_t)v[2], h) == (size_t)v[2]) buf_add(&r->hdr, b, (size_t)v[2]); if (fread(b, 1, (size_t)v[3], h) == (size_t)v[3]) buf_add(&r->body, b, (size_t)v[3]); free(b); fclose(h); return 0; } fclose(h); }
    if (getenv("WB_TAPE_ONLY")) return -1; int e = http_req(m, host, port, tls, path, extra, body, bn, r, client); if (!e && (r->streamed || r->status == 429 || r->status >= 500)) return e;
    snprintf(t, sizeof t, "%s.%d", f, (int)getpid()); h = fopen(t, "wb"); if (h) { long v[5] = { e ? 0 : r->status, e ? 0 : r->maxage, e ? 0 : (long)r->hdr.n, e ? 0 : (long)r->body.n, e }; char ct[160] = {0}; if (!e) memcpy(ct, r->ct, sizeof ct); fwrite(v, sizeof v, 1, h); fwrite(ct, sizeof ct, 1, h); if (!e) { fwrite(r->hdr.p, 1, r->hdr.n, h); fwrite(r->body.p, 1, r->body.n, h); } fclose(h); rename(t, f); } return e;
}
#define TAPE_REQ tape_req
#else
#define TAPE_REQ http_req
#endif
static int fetch_url(const char *method, char **url, const char *extra, const char *body, size_t bn, resp_t *r, int client, int follow) {
    for (int hop = 0; hop < 10; hop++) {
        url_t u; if (url_parse(*url, &u)) { free(u.path); return -1; } int e = -1;
        if (u.explicit_port || u.tls) e = TAPE_REQ(method, u.host, u.port, u.tls, u.path, extra, body, bn, r, client);
        if (e == -1 && !u.explicit_port && !u.tls && !is_plain(u.host)) { e = TAPE_REQ(method, u.host, 443, 1, u.path, extra, body, bn, r, client); if (e == -1 && strlen(u.host) < 80) { int i = plain_next++ % 32; strcpy(plain[i].h, u.host); plain[i].t = now_s(); } else if (!e) { char *n = malloc(strlen(*url) + 2); snprintf(n, strlen(*url) + 2, "https%s", *url + 4); free(*url); *url = n; } }
        if (e == -1 && !u.explicit_port) e = TAPE_REQ(method, u.host, 80, 0, u.path, extra, body, bn, r, client);
        free(u.path); if (e) return e;
        if (r->status >= 301 && r->status <= 308 && r->status != 304 && r->status != 305 && follow) {
            char *loc = malloc(8192); if (!hdr_get(r->hdr.p, r->hdr.n, "Location", loc, 8192)) { free(loc); return 0; } char *n = url_abs(*url, loc); free(loc);
            if (follow == 2 && strcmp(method, "GET") && strcmp(method, "HEAD")) { free(*url); *url = n; return 0; }	/* after a form: IE follows itself, so its address bar is right */
            if (r->status <= 303 && strcmp(method, "HEAD")) { method = "GET"; body = 0; bn = 0; } resp_free(r); free(*url); *url = n; continue; }
        return 0;
    }
    return -1;
}

/* ------------------------------------------------------------------ cache: finished pictures, style sheets, scripts */
typedef struct cent { struct cent *next; char *key; int state, status, w, h, svg, raw, nw, nh, hot; char ct[80]; char *d; size_t n; long exp, used; } cent;	/* state 0 on its way, 1 here, 2 failed */
static cent *ctab_[1024]; static size_t cache_n; enum { CACHE_MAX = 40 << 20 };
static cent **ckey(const char *k) { uint32_t h = 2166136261u; for (const char *p = k; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u; return &ctab_[(h ^ h >> 12) & 1023]; }
static cent *cache_find(const char *k) { for (cent *e = *ckey(k); e; e = e->next) if (!strcmp(e->key, k)) { if (e->state && e->exp < now_s()) return 0; e->used = now_s(); return e; } return 0; }
static cent *cache_new(const char *k) { cent **b = ckey(k); for (cent *e = *b; e; e = e->next) if (!strcmp(e->key, k)) { if (!e->state) return e; cache_n -= e->n; free(e->d); e->d = 0; e->n = 0; e->state = 0; e->svg = e->raw = e->nw = e->nh = 0; e->used = now_s(); return e; } cent *e = calloc(1, sizeof *e); e->key = dupl(k, strlen(k)); e->used = now_s(); e->next = *b; *b = e; return e; }
static void cache_done(cent *e, int state, int status, const char *ct, char *d, size_t n, long life) { e->state = state; e->status = status; snprintf(e->ct, sizeof e->ct, "%s", ct ? ct : ""); e->d = d; e->n = n; cache_n += n; e->exp = now_s() + life; e->used = now_s(); co_wake(e); }
static void img_turn(void);	/* starts the pictures whose turn it is (wb_page.c) */
static int cache_wait(cent *e, int ms) { long long t = now_ms() + ms; if (!e->state && !e->hot) { e->hot = 1; img_turn(); } while (!e->state) { long long l = t - now_ms(); if (l <= 0 || client_gone()) return -1; co_wait(e, (int)l); } return e->state == 1 ? 0 : -1; }
static void housekeeping(void) {
    static long last; long now = now_s(); if (now == last) return; last = now;
    for (conn **t = &pool; *t; ) if (now - (*t)->idle > 45) { conn *o = *t; *t = o->next; conn_free(o); } else t = &(*t)->next;
    if (cache_n > CACHE_MAX || now % 60 == 0) for (long age = 600; age >= 0; age = age > 30 ? age / 3 : age - 15) { for (int i = 0; i < 1024; i++) for (cent **t = &ctab_[i]; *t; ) { cent *e = *t; if (e->state && now - e->used > (e->exp < now ? 5 : age) && (cache_n > CACHE_MAX || e->exp < now)) { *t = e->next; cache_n -= e->n; free(e->key); free(e->d); free(e); } else t = &e->next; } if (cache_n <= CACHE_MAX) break; }
    if (jar_dirty && now - jar_saved > 10) jar_save();
}
