/* Songs and films. Included by webbridge.c, before wb_serve.c.
 * Explorer hands them to QuickTime, which plays them, but what it saves is a pointer (1,911 bytes) to a copy that Explorer throws away, and Explorer's
 * own downloads cut a name after 31 letters, ".mp3" included.  So a click on a link to one opens a page with the player and a button
 * (wbd(), wb_layout.c); the file is fetched here and put on the desktop of whoever is logged in, with its whole name. */
enum { NSAVE = 12 };
typedef struct { char tok[20], *url, *name, path[1200], part[1210], err[140]; int state, fd, stop; long long got, total, t0; long uid, gid; } save_t;	/* state: 0 shown, 1 on its way, 2 there, 3 failed */
static save_t saves[NSAVE]; static int save_next;

/* http_req (wb_net.c) hands the file over piece by piece */
static int sink_hdr(int c, resp_t *r, long long len) {
    save_t *s = &saves[c - SINK]; if (r->status != 206 && s->got) { close(s->fd); s->fd = open(s->part, O_WRONLY | O_CREAT | O_TRUNC, 0644); s->got = 0; }	/* this site cannot go on in the middle */
    s->total = len >= 0 ? s->got + len : -1; return s->fd < 0;
}
static int sink_all(int c, const char *p, size_t n) {
    save_t *s = &saves[c - SINK]; while (n) { long w = write(s->fd, p, n); if (w <= 0) { if (w < 0 && errno == EINTR) continue; snprintf(s->err, sizeof s->err, "The disk is full, or the file could not be written."); return -1; } p += w; n -= (size_t)w; s->got += w; } return s->stop;
}

int wb_media(const char *u);	/* wb_layout.c. 1: QuickTime 5 plays it as sound, 2: as a film, 3: not at all; 0: no song, no film */
static char *unpct(const char *s, size_t n) { char *o = malloc(n + 1); size_t w = 0; for (size_t i = 0; i < n; i++) { int v = 0, ok = 0; if (s[i] == '%' && i + 2 < n) { ok = 1; for (int k = 1; k < 3; k++) { int c = wb_tolower((unsigned char)s[i + k]), d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) ok = 0; v = v * 16 + d; } } if (ok) { o[w++] = (char)v; i += 2; } else o[w++] = s[i]; } o[w] = 0; return o; }
static char *file_name(const char *url) {	/* from the address; a name the disk can have */
    const char *h = strstr(url, "://"); h = h ? strchr(h + 3, '/') : url; if (!h) h = "/"; size_t l = strcspn(h, "?#"), i = l; while (i && h[i - 1] != '/') i--; char *o = unpct(h + i, l - i); size_t n = strlen(o);
    for (size_t k = 0; k < n; k++) if ((unsigned char)o[k] < 32 || o[k] == '/' || o[k] == ':' || o[k] == 127) o[k] = '-'; if (o[0] == '.') o[0] = '_';
    if (n > 180) { char *d = strrchr(o, '.'); size_t en = d ? strlen(d) : 0; if (en > 8) en = 0; size_t k = 180 - en; while (k && ((unsigned char)o[k] & 0xc0) == 0x80) k--; memmove(o + k, o + n - en, en + 1); n = strlen(o); }
    if (!n || !valid_utf8(o, n)) { for (size_t k = 0; k < n; k++) if ((unsigned char)o[k] >= 0x80) o[k] = '_'; if (!n) { free(o); o = dupl("Download", 8); } } return o;
}
static void ent(buf_t *b, const char *s) {	/* words for a page: whatever is not plain goes as a number */
    char t[16]; const unsigned char *p = (const unsigned char *)s; while (*p) { unsigned c = *p++; int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (more) { c &= 0x3f >> more; while (more-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f); }
        if (c >= 0x80 || c == '<' || c == '>' || c == '&' || c == '"') { snprintf(t, sizeof t, "&#%u;", c); buf_str(b, t); } else { char q = (char)c; buf_add(b, &q, 1); } }
}
static void size_words(char *o, size_t n, long long v) { if (v >= 1000000) snprintf(o, n, "%lld.%lld MB", v / 1000000, v % 1000000 / 100000); else snprintf(o, n, "%lld KB", (v + 999) / 1000); }

/* the desktop of whoever sits at the Mac: they own the console; if that says nothing, whoever used Explorer last */
static int desk_dir(char *o, size_t n, long *uid, long *gid) {
    struct stat st; char p[400]; long con = -1;
#ifndef CHEETAH
    const char *e = getenv("WB_DESK"); if (!e || stat(e, &st)) return -1; snprintf(o, n, "%s", e); *uid = -1; *gid = -1; return 0;
#endif
    if (!stat("/dev/console", &st) && st.st_uid) con = (long)st.st_uid; long best = -1; int ud = open("/Users", O_RDONLY, 0); DIR *d = ud >= 0 ? fdopendir(ud) : 0; if (!d) return -1; struct dirent *f;
    while ((f = readdir(d))) { if (f->d_name[0] == '.' || !strcmp(f->d_name, "Shared")) continue; snprintf(p, sizeof p, "/Users/%.200s/Desktop", f->d_name); if (stat(p, &st) || (st.st_mode & 0170000) != 0040000 || !st.st_uid) continue; long u = (long)st.st_uid, g = (long)st.st_gid, t = 0;
        char q[400]; snprintf(q, sizeof q, "/Users/%.200s/Library/Preferences/Explorer/History.html", f->d_name); if (!stat(q, &st)) {
#ifdef CHEETAH
            t = (long)st.st_mtimespec.tv_sec;
#endif
        } if (u == con) t = 0x7fffffff; if (t > best) { best = t; snprintf(o, n, "%s", p); *uid = u; *gid = g; } }
    closedir(d); return best < 0 ? -1 : 0;
}
static void save_co(void *a) {
    save_t *s = a; char dir[420], tok[20]; struct stat st; strcpy(tok, s->tok); s->t0 = now_ms(); s->got = 0; s->total = -1; s->stop = 0; s->err[0] = 0; s->fd = -1;
    if (desk_dir(dir, sizeof dir, &s->uid, &s->gid)) { snprintf(s->err, sizeof s->err, "The desktop folder was not found."); s->state = 3; return; }
    const char *dot = strrchr(s->name, '.'); int base = dot ? (int)(dot - s->name) : (int)strlen(s->name); snprintf(s->path, sizeof s->path, "%s/%s", dir, s->name);
    for (int i = 2; i < 1000 && !stat(s->path, &st); i++) snprintf(s->path, sizeof s->path, "%s/%.*s %d%s", dir, base, s->name, i, dot ? dot : "");
    snprintf(s->part, sizeof s->part, "%s.part", s->path); s->fd = open(s->part, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (s->fd < 0) { snprintf(s->err, sizeof s->err, "The file could not be made on the desktop."); s->state = 3; return; }
    int ok = 0; for (int go = 0; go < 6 && !ok && !s->stop && !s->err[0]; go++) {	/* the connection may break: then on from there */
        if (go) co_sleep(1000 * go); long long at = s->got; char x[160]; if (at) snprintf(x, sizeof x, "Accept: */*\r\nRange: bytes=%lld-\r\n", at); else snprintf(x, sizeof x, "Accept: */*\r\n");
        char *u = dupl(s->url, strlen(s->url)); resp_t r; int e = fetch_url("GET", &u, x, 0, 0, &r, SINK + (int)(s - saves), 1); free(u); if (e) { if (e == -2) snprintf(s->err, sizeof s->err, "There is no site with that name."); continue; }
        if (r.streamed) ok = !s->err[0] && !s->stop && (s->total < 0 || s->got >= s->total); else if (r.status == 200 && r.body.n && !ci_find(r.ct, strlen(r.ct), "html")) { s->got = 0; lseek(s->fd, 0, 0); ftruncate(s->fd, 0); s->total = (long long)r.body.n; ok = !sink_all(SINK + (int)(s - saves), r.body.p, r.body.n); }
        else snprintf(s->err, sizeof s->err, r.status == 404 ? "The site does not have this file any more." : "The site did not give this file (answer %d).", r.status); if (s->got > at) go = 0; resp_free(&r); }
    if (s->fd >= 0) close(s->fd); s->fd = -1; if (ok && s->uid > 0) chown(s->part, (uid_t)s->uid, (gid_t)s->gid); if (ok && rename(s->part, s->path)) { ok = 0; snprintf(s->err, sizeof s->err, "The file could not be named."); }
    if (!ok) { unlink(s->part); if (!s->err[0]) snprintf(s->err, sizeof s->err, s->stop ? "Stopped." : "The connection was lost."); }
    s->state = ok ? 2 : 3; wb_log("[save] %s: %s, %lld bytes in %lld ms %s\n", s->url, ok ? "on the desktop" : "failed", s->got, now_ms() - s->t0, s->err);
}
static save_t *save_find(const char *t) { for (int i = 0; i < NSAVE; i++) if (saves[i].tok[0] && !strncmp(saves[i].tok, t, strlen(saves[i].tok))) return &saves[i]; return 0; }
#define SAVE_FACE "font-family:'Lucida Grande',Geneva,Helvetica,sans-serif;"
/* /__wb/get/ADDRESS: the page.  /__wb/st/TOKEN: the lines under the player.  /__wb/save/TOKEN: begin (only our page knows the token).  /__wb/stop/TOKEN */
static void save_page(int c, const char *path) {
    buf_t b = {0}; char t[700];
    if (!strncmp(path, "/__wb/get/", 10)) {
        char *u = unpct(path + 10, strlen(path + 10)); if (ci_ncmp(u, "http://", 7) && ci_ncmp(u, "https://", 8)) { free(u); send_page(c, 404, "Not found", "<p>Nothing is here.</p>"); return; }
        int k = -1; for (int i = 0; i < NSAVE && k < 0; i++) { int j = (save_next + i) % NSAVE; if (saves[j].state != 1) k = j; } if (k < 0) { free(u); send_page(c, 503, "Busy", "<p>Too many files are on their way. Try again when one of them is there.</p>"); return; } save_next = (k + 1) % NSAVE;
        save_t *s = &saves[k]; free(s->url); free(s->name); memset(s, 0, sizeof *s); s->fd = -1; s->url = u; s->name = file_name(u); static unsigned long long sd; struct timeval tv; gettimeofday(&tv, 0); sd = (sd ^ (unsigned long long)tv.tv_usec << 21 ^ (unsigned long long)tv.tv_sec) * 6364136223846793005ull + (unsigned long long)net_in + 1442695040888963407ull; { int f = open("/dev/urandom", O_RDONLY, 0); unsigned long long v = 0; if (f >= 0) { if (read(f, &v, sizeof v) > 0) sd ^= v; close(f); } } snprintf(s->tok, sizeof s->tok, "%08x%08x", (unsigned)(sd >> 32), (unsigned)sd);
        url_t h; const char *host = ""; if (!url_parse(u, &h)) { host = h.host; free(h.path); } int m = wb_media(u); char *u2 = !ci_ncmp(u, "https://", 8) ? u + 8 : u + 7;
        buf_str(&b, "<html><head><title>"); ent(&b, s->name); buf_str(&b, "</title></head><body bgcolor=\"#ffffff\" style=\"margin:0;" SAVE_FACE "\"><table width=\"100%\" height=\"90%\" border=0 cellspacing=0 cellpadding=20><tr><td align=center valign=middle><div style=\"font-size:15px;font-weight:bold;color:#1d1d1f\">"); ent(&b, s->name); buf_str(&b, "</div><div style=\"font-size:11px;color:#86868b;margin-top:4px;margin-bottom:18px\">"); ent(&b, host); buf_str(&b, "</div>");
        if (m == 1 || m == 2) { buf_str(&b, "<embed src=\"http://"); ent(&b, u2); snprintf(t, sizeof t, "\" type=\"%s\" width=%d height=%d controller=true autoplay=true kioskmode=true bgcolor=\"#ffffff\"><br>", m == 1 ? "audio/mpeg" : "video/quicktime", 420, m == 1 ? 16 : 331); buf_str(&b, t); }
        snprintf(t, sizeof t, "<br><iframe name=wbst src=\"/__wb/st/%s\" width=440 height=96 frameborder=0 marginwidth=0 marginheight=0 scrolling=no></iframe></td></tr></table></body></html>", s->tok); buf_str(&b, t); reply(c, 200, "text/html; charset=iso-8859-1", b.p, b.n, NEVER); free(b.p); return; }
    const char *tk = strchr(path + 6, '/'); save_t *s = tk ? save_find(tk + 1) : 0; if (!s) { reply(c, 200, "text/html", "<html></html>", 13, NEVER); return; }
    if (!strncmp(path, "/__wb/save/", 11) && s->state != 1) { s->state = 1; s->got = 0; s->total = -1; if (co_spawn(save_co, s)) { s->state = 3; snprintf(s->err, sizeof s->err, "No memory for that now."); } }
    if (!strncmp(path, "/__wb/stop/", 11)) s->stop = 1;
    if (strncmp(path, "/__wb/st/", 9)) { snprintf(t, sizeof t, "HTTP/1.0 302 Found\r\nLocation: /__wb/st/%s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", s->tok); fd_write_all(c, t, strlen(t)); return; }
    buf_str(&b, "<html><head>"); if (s->state == 1) { snprintf(t, sizeof t, "<meta http-equiv=refresh content=\"1; url=/__wb/st/%s\">", s->tok); buf_str(&b, t); } buf_str(&b, "</head><body bgcolor=\"#ffffff\" style=\"margin:0;font-size:11px;color:#424245;" SAVE_FACE "\"><center>");
    if (s->state == 1) { char g[40], z[40]; size_words(g, sizeof g, s->got); int w = s->total > 0 ? (int)(s->got * 400 / s->total) : 0; if (w > 400) w = 400;
        snprintf(t, sizeof t, "<table width=402 height=12 border=0 cellspacing=1 cellpadding=0 bgcolor=\"#a0a0a0\"><tr>%s%d%s", w ? "<td width=" : "<td width=", w ? w : 400, w ? " bgcolor=\"#3b82e0\"><img src=\"/__wb/dot.gif\" width=1 height=10></td>" : " bgcolor=\"#f2f2f2\"><img src=\"/__wb/dot.gif\" width=1 height=10></td>"); buf_str(&b, t); if (w && w < 400) { snprintf(t, sizeof t, "<td width=%d bgcolor=\"#f2f2f2\"><img src=\"/__wb/dot.gif\" width=1 height=10></td>", 400 - w); buf_str(&b, t); }
        if (s->total > 0) size_words(z, sizeof z, s->total); snprintf(t, sizeof t, "</tr></table><div style=\"margin-top:8px\">%s%s%s</div><form action=\"/__wb/stop/%s\" method=get style=\"margin-top:8px\"><input type=submit value=\"Stop\"></form>", g, s->total > 0 ? " of " : "", s->total > 0 ? z : "", s->tok); buf_str(&b, t); }
    else if (s->state == 2) { char g[40]; size_words(g, sizeof g, s->got); buf_str(&b, "<b>Saved on your desktop</b><div style=\"margin-top:6px;color:#86868b\">"); const char *l = strrchr(s->path, '/'); ent(&b, l ? l + 1 : s->name); buf_str(&b, " &#183; "); buf_str(&b, g); buf_str(&b, "</div>"); }
    else { if (s->state == 3) { buf_str(&b, "<div style=\"margin-bottom:8px\">"); ent(&b, s->err); buf_str(&b, "</div>"); } snprintf(t, sizeof t, "<form action=\"/__wb/save/%s\" method=get><input type=submit value=\"%s\"></form>", s->tok, s->state == 3 ? "Try again" : "Download"); buf_str(&b, t); }
    buf_str(&b, "</center></body></html>"); reply(c, 200, "text/html; charset=iso-8859-1", b.p, b.n, NEVER); free(b.p);
}
