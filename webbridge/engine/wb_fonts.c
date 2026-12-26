/* Font files for the page engine: a site's own (fetched, unpacked from WOFF / WOFF2) and the Mac's (taken out of their suitcases). Each is a plain
 * font file in memory and in WT_DIR, where the add-on inside Internet Explorer (text/ie_text.c) finds it under its number. */
#include "wb_fonts.h"
#ifndef CHEETAH
#include <sys/stat.h>
#include <sys/mman.h>
#endif
static int wt_unz(const uint8_t *in, size_t n, uint8_t *out, size_t on) {	/* zlib data that must come out as on bytes */
    buf_t b = {0}; inflate_buf((const char *)in, n, &b, on + 1000); int r = b.n != on; if (!r) memcpy(out, b.p, on); free(b.p); return r;
}
#include "../text/wt_brotli.c"
#include "../text/wt_woff.c"
static wfile *wfiles; static size_t wf_mem; static int wf_turn;
static const char *wt_dir(void) {
#ifdef CHEETAH
    return "/private/var/tmp/.wtfonts";
#else
    const char *d = getenv("WB_WT"); return d ? d : "build/webbridge/wtfonts";
#endif
}
static int wf_read(const char *p, uint8_t **d, size_t *n, size_t max) {
    int fd = open(p, O_RDONLY, 0); if (fd < 0) return -1; size_t cap = 120000, k = 0; uint8_t *b = malloc(cap); for (;;) { if (k == cap) { if (cap >= max) break; cap *= 2; uint8_t *q = realloc(b, cap); if (!q) break; b = q; } long r = read(fd, b + k, cap - k); if (r <= 0) break; k += (size_t)r; } close(fd); if (k < 100) { free(b); return -1; } *d = b; *n = k; return 0;
}
static int wf_map(const char *p, wfile *f, size_t max) {	/* memory only for the pages that are looked at, and those can go any time */
    int fd = open(p, O_RDONLY, 0); if (fd < 0) return -1; long long n = lseek(fd, 0, SEEK_END); void *d = n < 100 || (unsigned long long)n > max ? MAP_FAILED : mmap(0, (size_t)n, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); if (d == MAP_FAILED) return -1; f->d = d; f->n = (size_t)n; f->map = 1; f->state = 1; return 0;
}
static void wf_path(uint32_t id, char *p, size_t n) { snprintf(p, n, "%s/%08x", wt_dir(), (unsigned)id); }
static void wf_keep(wfile *f, uint8_t *d, size_t n) {	/* a good font: to disk, whole or not at all, and into memory */
    char p[300], t[320]; mkdir(wt_dir(), 0755); wf_path(f->id, p, sizeof p); snprintf(t, sizeof t, "%s.%d", p, (int)getpid()); int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) { size_t k = 0; while (k < n) { long r = write(fd, d + k, n - k); if (r <= 0) break; k += (size_t)r; } close(fd); if (k == n) rename(t, p); else unlink(t); }
    f->d = d; f->n = n; f->map = 0; f->state = 1; wf_mem += n;
}
static void font_co(void *a) {
    wfile *f = a; long long t0 = now_ms(), u_ms = 0; if (!strncmp(f->url, "data:", 5)) { const char *c = strchr(f->url, ','); if (c && strstr(f->url, "base64") && strstr(f->url, "base64") < c) { size_t l = strlen(++c), k = 0; uint8_t *b = malloc(l), *o; unsigned v = 0; int nb = 0; for (size_t i = 0; i < l; i++) { int ch = (unsigned char)c[i], z = ch >= 'A' && ch <= 'Z' ? ch - 'A' : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26 : ch >= '0' && ch <= '9' ? ch - '0' + 52 : ch == '+' || ch == '-' ? 62 : ch == '/' || ch == '_' ? 63 : -1; if (ch == '%' && i + 2 < l) { z = c[i + 1] == '2' && (c[i + 2] | 32) == 'b' ? 62 : c[i + 1] == '2' && (c[i + 2] | 32) == 'f' ? 63 : -1; i += 2; } if (z < 0) continue; v = v << 6 | (unsigned)z; nb += 6; if (nb >= 8) { nb -= 8; b[k++] = (uint8_t)(v >> nb); } } size_t on = 0; o = wt_unwoff(b, k, &on); free(b); if (o) wf_keep(f, o, on); } }
    else { char *u = dupl(f->url, strlen(f->url)), ex[2600], og[300] = ""; const char *h = strstr(f->ref, "://"); if (h) snprintf(og, sizeof og, "Origin: %.*s\r\n", (int)dmin_i((long)(h + 3 - f->ref + strcspn(h + 3, "/?#")), 270), f->ref); snprintf(ex, sizeof ex, "Accept: */*\r\n%sReferer: %.2000s\r\n", og, f->ref); resp_t r; int e = fetch_url("GET", &u, ex, 0, 0, &r, -1, 1), st = e ? 0 : r.status;
        if (!e) { size_t on = 0; long long u0 = now_ms(); uint8_t *o = r.status == 200 && r.body.p ? wt_unwoff((uint8_t *)r.body.p, r.body.n, &on) : 0; u_ms = now_ms() - u0; if (o) wf_keep(f, o, on); else wb_log("[font] %.200s: status %d, %lu bytes, no use\n", f->url, r.status, (unsigned long)r.body.n); resp_free(&r); } free(u); if (f->state == 1) wb_log("[font] %08x %.200s: %lu bytes, %lld ms, of them unpacking %lld\n", (unsigned)f->id, f->url, (unsigned long)f->n, now_ms() - t0, u_ms); else if (!st) wb_log("[font] %.200s: did not come\n", f->url); }
    if (!f->state) { f->state = 2; f->used = now_s(); } co_wake(&wf_turn);
}
static int suitcase(const char *path, int fork, int ix, uint8_t **out, size_t *on) {	/* font number ix of a suitcase; fork 'd', 'r', or 'o': the file is the font */
    char p[400]; uint8_t *d; size_t n;
#ifdef CHEETAH
    snprintf(p, sizeof p, "%s%s", path, fork == 'r' ? "/rsrc" : "");
#else
    snprintf(p, sizeof p, "%s%s%s", getenv("WB_ROOT") ? getenv("WB_ROOT") : "sysroot/cheetah-10.0.3-full", path, fork == 'r' ? "/..namedfork/rsrc" : "");
#endif
    if (wf_read(p, &d, &n, 9000000)) return -1; int r = -1; if (fork == 'o') { *out = wt_unwoff(d, n, on); free(d); return *out ? 0 : -1; }
    if (n > 300) { uint32_t dof = WR32(d), mof = WR32(d + 4); if (mof + 30 < n) { const uint8_t *m = d + mof, *tl = m + WR16(m + 24), *e = d + n; int nt = (int)WR16(tl) + 1; for (int a = 0; a < nt && tl + 2 + 8 * (a + 1) <= e; a++) { const uint8_t *t = tl + 2 + 8 * a; if (memcmp(t, "sfnt", 4) || ix > (int)WR16(t + 4)) continue; const uint8_t *q = tl + WR16(t + 6) + 12 * ix; if (q + 12 > e) break; uint32_t o = dof + ((uint32_t)q[5] << 16 | WR16(q + 6)); if (o + 4 > n) break; uint32_t l = WR32(d + o); if (l > n - o - 4) break; *out = wt_unwoff(d + o + 4, l, on); r = *out ? 0 : -1; break; } } } free(d); return r;
}
/* the file behind an address; starts it on its way if it is not here yet. "local:PATH#FORK INDEX" is one of the Mac's own */
wfile *wbf_open(const char *url, const char *ref) {
    uint32_t id = 2166136261u; for (const char *p = url; *p; p++) id = (id ^ (unsigned char)*p) * 16777619u; if (id < 256) id += 256; wfile *f; for (f = wfiles; f; f = f->next) if (f->id == id && !strcmp(f->url, url)) break;
    if (f && f->state == 2 && now_s() - f->used > 120) f->state = 3; if (f && f->state != 3) { f->used = now_s(); return f; }
    if (!f) { f = calloc(1, sizeof *f); f->id = id; f->url = dupl(url, strlen(url)); f->ref = dupl(ref ? ref : "", ref ? strlen(ref) : 0); f->next = wfiles; wfiles = f; } f->state = 0; f->used = now_s(); char p[300]; wf_path(id, p, sizeof p); if (!wf_map(p, f, 24000000)) return f;
    if (!strncmp(url, "local:", 6)) { char q[300]; snprintf(q, sizeof q, "%s", url + 6); char *h = strrchr(q, '#'); uint8_t *o; size_t on; if (h) { *h = 0; if (h[1] == 'f') { if (!wf_map(q, f, 24000000)) { mkdir(wt_dir(), 0755); symlink(q, p); return f; } } else if (!suitcase(q, h[1], atoi(h + 2), &o, &on)) { wf_keep(f, o, on); return f; } } wb_log("[font] %s: not on this Mac\n", url); f->state = 2; return f; }
    if (co_spawn(font_co, f)) f->state = 2; return f;
}
int wbf_wait(int ms) {	/* until nothing is on its way any more: 0, or how many are */
    long long t = now_ms() + ms; for (;;) { int k = 0; for (wfile *f = wfiles; f; f = f->next) if (!f->state) k++; if (!k) return 0; long long l = t - now_ms(); if (l <= 0 || client_gone()) return k; co_wait(&wf_turn, (int)l); }
}
void wbf_tidy(void) { while (wf_mem > (24u << 20)) { wfile *o = 0; for (wfile *f = wfiles; f; f = f->next) if (f->state == 1 && f->d && !f->map && (!o || f->used < o->used)) o = f; if (!o) break; free(o->d); o->d = 0; wf_mem -= o->n; o->state = 3; } }	/* never while a page is being laid out */
wfile *wbf_find(uint32_t id) { for (wfile *f = wfiles; f; f = f->next) if (f->id == id) { if (f->state == 3) wbf_open(f->url, f->ref); return f; } return 0; }
