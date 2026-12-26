/* WebBridge: lets Internet Explorer 5 on Cheetah x86 (Mac OS X 10.0) browse today's web.
 *
 * IE uses it as its HTTP proxy (127.0.0.1:8080). For each request the proxy
 *   - resolves the host itself (its own DNS client: /etc/resolv.conf, then the router, then public resolvers),
 *   - fetches the page over HTTPS (BearSSL, TLS 1.2, certificates checked against the Mozilla CA list), falling back
 *     to plain HTTP for sites without HTTPS,
 *   - rewrites HTML and CSS for IE 5: https:// links become http:// (so every click comes back through the proxy),
 *     scripts are removed (modern JavaScript only throws errors in IE 5), <noscript> fallbacks are shown, lazy-loaded
 *     images get their real src, Content-Security-Policy and HSTS are dropped, cookies lose "Secure",
 *   - answers http://webbridge/ with a start page (search through DuckDuckGo Lite, which needs no JavaScript).
 * One forked child per connection (tinylibc's malloc never frees: the parent allocates nothing per request).
 *
 * usage: webbridge [-p port] [-l logfile] [-f]   (-f: stay in the foreground) */
#include <stdarg.h>
#include "wb_sys.h"
#include "bearssl.h"
#include "engine/wb_css.h"

#define WB_VERSION "0.1"
#define UA "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.0 Safari/605.1.15"
#define MAX_HTML (12u << 20)

extern const br_x509_trust_anchor TAs[];
extern const size_t TAs_NUM;

static int log_fd = -1;
static char log_path[256] = "/private/var/tmp/webbridge.log";

void wb_log(const char *fmt, ...) {
    char b[600];
    va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof b - 1) n = sizeof b - 1;
    if (log_fd < 0) log_fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (log_fd >= 0) write(log_fd, b, n);
#ifndef CHEETAH
    write(2, b, n);
#endif
}

/* ------------------------------------------------------------------ small string helpers */
static int ci_ncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int x = wb_tolower((unsigned char)a[i]), y = wb_tolower((unsigned char)b[i]);
        if (x != y) return x - y;
        if (!x) return 0;
    }
    return 0;
}
static const char *ci_find(const char *h, size_t hn, const char *needle) {
    size_t n = strlen(needle);
    for (size_t i = 0; i + n <= hn; i++) if (!ci_ncmp(h + i, needle, n)) return h + i;
    return 0;
}

typedef struct { char *p; size_t n, cap; } buf_t;
static int buf_grow(buf_t *b, size_t add) {
    if (b->n + add + 1 <= b->cap) return 0;
    size_t c = b->cap ? b->cap : 65536;
    while (c < b->n + add + 1) c *= 2;
    char *q = realloc(b->p, c);
    if (!q) return -1;
    b->p = q; b->cap = c;
    return 0;
}
static int buf_add(buf_t *b, const void *d, size_t n) {
    if (buf_grow(b, n)) return -1;
    memcpy(b->p + b->n, d, n); b->n += n; b->p[b->n] = 0;
    return 0;
}
static int buf_str(buf_t *b, const char *s) { return buf_add(b, s, strlen(s)); }

/* ------------------------------------------------------------------ I/O with timeouts */
static int wb_debug;	/* -v */
#ifndef EAGAIN
#define EAGAIN 35
#endif
#include "engine/wb_co.c"
#include "engine/wb_inflate.c"
#ifndef EAGAIN
#endif
#define AGAIN() (errno == EAGAIN || errno == 4 /* EINTR */)
static long fd_read(int fd, void *b, size_t n) {
    for (;;) { if (wait_fd(fd, 0, 30)) return -1; long r = read(fd, b, n); if (r >= 0 || !AGAIN()) return r; }
}
static int fd_write_all(int fd, const void *b, size_t n) {
    const char *p = b;
    while (n) {
        if (wait_fd(fd, 1, 45)) return -1;
        long r = write(fd, p, n > 65536 ? 65536 : n);
        if (r < 0 && AGAIN()) continue;
        if (r <= 0) return -1;
        p += r; n -= (size_t)r;
    }
    return 0;
}
static void nonblock(int fd) { int f = fcntl(fd, 3 /* F_GETFL */, 0); fcntl(fd, 4 /* F_SETFL */, f | 4 /* O_NONBLOCK */); }

/* ------------------------------------------------------------------ DNS (A records over UDP) */
static int parse_ipv4(const char *s, uint32_t *out) {
    uint32_t v = 0; int parts = 0;
    while (*s) {
        if (!wb_isdigit(*s)) return -1;
        uint32_t o = 0; int d = 0;
        while (wb_isdigit(*s)) { o = o * 10 + (uint32_t)(*s++ - '0'); if (++d > 3) return -1; }
        if (o > 255) return -1;
        v = v << 8 | o; parts++;
        if (*s == '.') { s++; if (!*s) return -1; } else if (*s) return -1;
    }
    if (parts != 4) return -1;
    *out = htonl(v);
    return 0;
}

#ifdef CHEETAH
/* Dec 20: the default router from the kernel routing table (sysctl CTL_NET/PF_ROUTE NET_RT_FLAGS RTF_GATEWAY): home
 * routers answer DNS, and DHCP-only setups leave /etc/resolv.conf empty on 10.0. Network byte order; 0 = none. */
static uint32_t default_gateway(void) {
    static char buf[8192];
    int mib[6] = { 4 /* CTL_NET */, 17 /* PF_ROUTE */, 0, 2 /* AF_INET */, 2 /* NET_RT_FLAGS */, 2 /* RTF_GATEWAY */ };
    size_t n = sizeof buf;
    if (sysctl(mib, 6, buf, &n, 0, 0) < 0) return 0;
    for (size_t o = 0; o + 92 <= n; ) {
        const unsigned char *m = (const unsigned char *)buf + o;
        unsigned len = m[0] | m[1] << 8;			/* rtm_msglen */
        if (len < 92 || o + len > n) break;
        int addrs = m[12] | m[13] << 8 | m[14] << 16 | m[15] << 24;	/* rtm_addrs; the header is 92 bytes on xnu-124 */
        const unsigned char *sa = m + 92, *end = m + len;
        uint32_t dst = 1, gw = 0;
        for (int bit = 0; bit < 8 && sa < end; bit++) {
            if (!(addrs & (1 << bit))) continue;
            unsigned sl = sa[0];
            if (sa[1] == 2 /* AF_INET */ && sl >= 8) {
                uint32_t v; memcpy(&v, sa + 4, 4);
                if (bit == 0) dst = v; else if (bit == 1) gw = v;
            }
            sa += sl ? ((sl + 3) & ~3u) : 4;
        }
        if (dst == 0 && gw) return gw;			/* 0.0.0.0 -> router */
        o += len;
    }
    return 0;
}
#endif

static int dns_servers(uint32_t *srv, int max) {
    int n = 0;
    const char *files[] = {"/etc/resolv.conf", "/var/run/resolv.conf"};
    for (int f = 0; f < 2 && !n; f++) {
        int fd = open(files[f], O_RDONLY, 0);
        if (fd < 0) continue;
        char b[2048]; long r = read(fd, b, sizeof b - 1); close(fd);
        if (r <= 0) continue;
        b[r] = 0;
        for (char *l = b; l && *l && n < max; ) {
            char *e = strchr(l, '\n'); if (e) *e = 0;
            while (*l == ' ' || *l == '\t') l++;
            if (!strncmp(l, "nameserver", 10)) {
                char *a = l + 10; while (*a == ' ' || *a == '\t') a++;
                char ip[64]; int k = 0; while (a[k] && !wb_isspace(a[k]) && k < 63) { ip[k] = a[k]; k++; } ip[k] = 0;
                uint32_t v; if (!parse_ipv4(ip, &v) && ((const uint8_t *)&v)[0] != 127) srv[n++] = v;	/* 127.x = our own DNS service */
            }
            l = e ? e + 1 : 0;
        }
    }
    /* then the router (Dec 20: not every network is 192.168.1.x, and the old fixed 192.168.1.1 only cost 3 s per
     * lookup), then public resolvers */
    uint32_t extra[3] = {0, 0, 0};
#ifdef CHEETAH
    extra[0] = default_gateway();
#else
    parse_ipv4("192.168.1.1", &extra[0]);
#endif
    parse_ipv4("1.1.1.1", &extra[1]); parse_ipv4("8.8.8.8", &extra[2]);
    for (int i = 0; i < 3 && n < max; i++) { if (!extra[i]) continue; int dup = 0; for (int j = 0; j < n; j++) if (srv[j] == extra[i]) dup = 1; if (!dup) srv[n++] = extra[i]; }
    return n;
}

static int dns_skip_name(const uint8_t *m, int len, int o) {
    while (o < len) {
        uint8_t c = m[o];
        if (c == 0) return o + 1;
        if ((c & 0xC0) == 0xC0) return o + 2;
        o += c + 1;
    }
    return -1;
}

/* Dec 20: small answer cache (a page's images all hit the same few hosts), 5 minutes */
static struct { char host[64]; uint32_t addr; long t; } dns_cache[128];
static int dns_cache_next;
static int resolve_net(const char *host, uint32_t *addr);
static int resolve(const char *host, uint32_t *addr) {
    if (!parse_ipv4(host, addr)) return 0;
    if (!strcmp(host, "localhost")) { parse_ipv4("127.0.0.1", addr); return 0; }
    struct timeval now; gettimeofday(&now, 0);
    if (strlen(host) < sizeof dns_cache[0].host)
        for (int i = 0; i < 128; i++)
            if (dns_cache[i].host[0] && !strcmp(dns_cache[i].host, host) && now.tv_sec - dns_cache[i].t < 300) { *addr = dns_cache[i].addr; return 0; }
    static struct { char h[64]; } asking[16]; int slot = -1;
    if (co_cur && strlen(host) < 64) {
        for (int i = 0; i < 16; i++) if (!strcmp(asking[i].h, host)) { co_wait(&asking[i], 9000); for (int j = 0; j < 128; j++) if (dns_cache[j].host[0] && !strcmp(dns_cache[j].host, host)) { *addr = dns_cache[j].addr; return 0; } return -1; }
        for (int i = 0; i < 16 && slot < 0; i++) if (!asking[i].h[0]) { slot = i; strcpy(asking[i].h, host); }
    }
    int rn = resolve_net(host, addr);
    if (!rn && strlen(host) < sizeof dns_cache[0].host) { int i = dns_cache_next++ & 127; strcpy(dns_cache[i].host, host); dns_cache[i].addr = *addr; dns_cache[i].t = now.tv_sec; }
    if (slot >= 0) { asking[slot].h[0] = 0; co_wake(&asking[slot]); }
    if (rn) {
        uint32_t srv[8]; int ns = dns_servers(srv, 8);
        wb_log("[dns] %s: no answer from %d servers:", host, ns);
        for (int i = 0; i < ns; i++) { const unsigned char *b = (const unsigned char *)&srv[i]; wb_log(" %d.%d.%d.%d", b[0], b[1], b[2], b[3]); }
        wb_log("\n");
        return -1;
    }
    return 0;
}
static int resolve_net(const char *host, uint32_t *addr) {
    uint8_t q[300]; int o = 12;
    struct timeval tv; gettimeofday(&tv, 0);
    uint16_t id = (uint16_t)(tv.tv_usec ^ getpid() * 7919);
    memset(q, 0, 12);
    q[0] = id >> 8; q[1] = id; q[2] = 0x01; q[5] = 1;		/* RD, QDCOUNT 1 */
    for (const char *s = host; *s; ) {
        const char *d = strchr(s, '.'); size_t l = d ? (size_t)(d - s) : strlen(s);
        if (!l || l > 63 || o + l + 6 > sizeof q) return -1;
        q[o++] = (uint8_t)l; memcpy(q + o, s, l); o += (int)l;
        s += l; if (*s == '.') s++;
    }
    q[o++] = 0; q[o++] = 0; q[o++] = 1; q[o++] = 0; q[o++] = 1;	/* QTYPE A, QCLASS IN */
    /* every server at once, again after 0.4, 0.8, 1.6 ... s: the first good answer wins. (One after the other, 3 s each,
     * a lost packet on weak Wi-Fi cost seconds and a bad minute "no site with that name".) */
    uint32_t srv[8]; int ns = dns_servers(srv, 8), nx = 0, step = 400;
    int s = socket(AF_INET, SOCK_DGRAM, 0); if (s < 0) return -1; nonblock(s);
    long long end = now_ms() + 9000, again = 0; int ret = -1;
    while (now_ms() < end) {
        long long now = now_ms();
        if (now >= again) {
            for (int i = 0; i < ns; i++) {
                struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
                sa.sin_len = sizeof sa;
#endif
                sa.sin_family = AF_INET; sa.sin_port = htons(53); sa.sin_addr.s_addr = srv[i];
                sendto(s, q, (size_t)o, 0, (struct sockaddr *)&sa, sizeof sa);
            }
            again = now + step; if (step < 1600) step *= 2;
        }
        if (wait_fd_ms(s, 0, (int)(again - now) + 1)) continue;
        uint8_t m[1500]; long r;
        while ((r = recvfrom(s, m, sizeof m, 0, 0, 0)) > 0) {
            if (r < 12 || m[0] != q[0] || m[1] != q[1] || r < o || memcmp(m + 12, q + 12, (size_t)(o - 12))) continue;
            if ((m[3] & 15) == 3) { if (++nx >= 2 || ns < 2) goto out; if (end > now_ms() + 800) end = now_ms() + 800; continue; }	/* the name does not exist: a moment for the others to differ */
            if (m[3] & 15) continue;
            int an = m[6] << 8 | m[7], p = o;
            for (int k = 0; k < an && p > 0 && p + 10 <= r; k++) {
                p = dns_skip_name(m, (int)r, p);
                if (p < 0 || p + 10 > r) break;
                int type = m[p] << 8 | m[p + 1], rdl = m[p + 8] << 8 | m[p + 9];
                p += 10;
                if (type == 1 && rdl == 4 && p + 4 <= r) { memcpy(addr, m + p, 4); ret = 0; goto out; }
                p += rdl;
            }
        }
    }
out: close(s);
    return ret;
}

/* ---- Dec 21: DNS service on 127.0.0.1:53 for the whole Mac (lookupd, so Internet Explorer too). On the 2011 MacBook Pro's
 * Wi-Fi, replies from the router came late or not at all and lookupd gave up after one try ("dns_send_query_server -
 * timeout", "wrong XID"): IE then could not find any site. This asks the router and public resolvers patiently
 * (several rounds, ~7 s at most), keeps answers 5 minutes (negative ones 30 s), and answers repeats at once. The Kicker
 * script restart-lookupd puts "nameserver 127.0.0.1" first in /var/run/resolv.conf (the router stays after it). */
static void hosts_remember(const uint8_t *resp, long n);	/* wb_ssl3.c */
static void send_ca(int c);
static void ssl_client(int c, const char *forced_site);
struct dns_ent { char key[260]; int klen; uint8_t resp[512]; int rlen; long until; };
static struct dns_ent *dns_tab; static int dns_next;
static long now_s(void) { struct timeval t; gettimeofday(&t, 0); return (long)t.tv_sec; }
static int dns_port = 53;
static int ssl_port = 8443; static const char *ssl_site;	/* -D port: testing without root */
static void dns_service(void) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) { wb_log("[dnsd] socket failed\n"); _exit(1); }
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
    sa.sin_len = sizeof sa;
#endif
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)dns_port); parse_ipv4("127.0.0.1", &sa.sin_addr.s_addr);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0) { wb_log("[dnsd] port %d busy: errno %d\n", dns_port, errno); _exit(1); }
    dns_tab = calloc(128, sizeof *dns_tab);
    wb_log("[dnsd] answering DNS on 127.0.0.1:53\n");
    /* Dec 22: many questions at a time. (One after the other, a single name nobody answers for -- lookupd asks for a few of them -- held up all the
     * others for 7 s and longer, and Internet Explorer said "The specified server could not be found" of sites that were fine.) Each goes to every
     * server at once, again after 0.3, 0.6, 1.2 ... s; the first good answer wins. Nobody answers for 1.5 s: the address known from before will do. */
    static struct pend { int on, n, kl, step, bad, dead; uint16_t id; long long from_ms, again; struct sockaddr_in from; uint8_t q[512]; char key[260]; } pd[48];
    unsigned served = 0, cached = 0, failed = 0, stale = 0; uint16_t next_id = (uint16_t)(now_ms() * 31 + getpid());
    int u = socket(AF_INET, SOCK_DGRAM, 0); if (u < 0) _exit(1); nonblock(s); nonblock(u);
    for (;;) {
        long long t = now_ms(), wake = t + 60000;
        for (int i = 0; i < 48; i++) if (pd[i].on && pd[i].again < wake) wake = pd[i].again;
        fd_set rs; FD_ZERO(&rs); FD_SET(s, &rs); FD_SET(u, &rs); long ms = (long)(wake > t ? wake - t : 0); struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
        select((s > u ? s : u) + 1, &rs, 0, 0, &tv); t = now_ms();
        for (;;) {	/* questions */
            uint8_t q[512]; struct sockaddr_in from; socklen_t fl = sizeof from;
            long n = recvfrom(s, q, sizeof q, 0, (struct sockaddr *)&from, &fl);
            if (n <= 0) break;
            if (n < 17 || (q[2] & 0x80) || q[4] || q[5] != 1) continue;	/* one question, a query */
            int e = dns_skip_name(q, (int)n, 12);
            if (e < 0 || e + 4 > n) continue;
            char key[260]; int kl = 0;
            for (int i = 12; i < e + 4 && kl < (int)sizeof key; i++) key[kl++] = (char)((q[i] >= 'A' && q[i] <= 'Z') ? q[i] + 32 : q[i]);
            if ((++served % 200) == 0) wb_log("[dnsd] %u lookups, %u from the cache, %u from before, %u unanswered\n", served, cached, stale, failed);
            struct dns_ent *hit = 0; long now = now_s();
            for (int i = 0; i < 128; i++) if (dns_tab[i].klen == kl && dns_tab[i].until > now && !memcmp(dns_tab[i].key, key, kl)) { hit = &dns_tab[i]; break; }
            if (hit) { uint8_t r[512]; memcpy(r, hit->resp, hit->rlen); r[0] = q[0]; r[1] = q[1]; sendto(s, r, (size_t)hit->rlen, 0, (struct sockaddr *)&from, sizeof from); cached++; continue; }
            int k = -1; for (int i = 0; i < 48; i++) if (!pd[i].on) { k = i; break; }
            if (k < 0) { k = 0; for (int i = 1; i < 48; i++) if (pd[i].from_ms < pd[k].from_ms) k = i; }	/* all taken: the oldest goes */
            struct pend *p = &pd[k]; memset(p, 0, sizeof *p); p->on = 1; p->n = (int)n; p->kl = kl; p->step = 300; p->id = ++next_id; p->from_ms = p->again = t; p->from = from; memcpy(p->q, q, n); memcpy(p->key, key, kl);
        }
        for (;;) {	/* answers */
            uint8_t r[1500]; long k = recvfrom(u, r, sizeof r, 0, 0, 0);
            if (k <= 0) break;
            if (k < 17 || k > 512 || !(r[2] & 0x80)) continue;
            uint16_t id = (uint16_t)(r[0] << 8 | r[1]); struct pend *p = 0;
            for (int i = 0; i < 48; i++) if (pd[i].on && pd[i].id == id && k >= 12 + pd[i].kl) { int same = 1; for (int j = 0; j < pd[i].kl && same; j++) { int c = r[12 + j]; if (c >= 'A' && c <= 'Z') c += 32; same = (char)c == pd[i].key[j]; } if (same) p = &pd[i]; }
            if (!p) continue;		/* a late one: answered already */
            int rc = r[3] & 15; if (rc != 0 && rc != 3) { p->bad++; continue; }	/* this server cannot tell: another one may */
            hosts_remember(r, k);		/* which name gave which address: IE's HTTPS certificates (wb_ssl3.c) */
            struct dns_ent *d = 0; for (int i = 0; i < 128 && !d; i++) if (dns_tab[i].klen == p->kl && !memcmp(dns_tab[i].key, p->key, p->kl)) d = &dns_tab[i];
            if (!d) d = &dns_tab[dns_next++ & 127];
            if (rc == 0 || d->klen != p->kl || memcmp(d->key, p->key, p->kl) || (d->resp[3] & 15)) { memcpy(d->key, p->key, p->kl); d->klen = p->kl; memcpy(d->resp, r, k); d->rlen = (int)k; d->until = now_s() + (rc == 0 ? 300 : 30); }
            struct pend one = *p;
            for (int i = 0; i < 48; i++) if (pd[i].on && pd[i].kl == one.kl && !memcmp(pd[i].key, one.key, one.kl)) { r[0] = pd[i].q[0]; r[1] = pd[i].q[1]; sendto(s, r, (size_t)k, 0, (struct sockaddr *)&pd[i].from, sizeof pd[i].from); pd[i].on = 0; }	/* all who asked for it */
        }
        uint32_t srv[8]; int ns = -1; struct sockaddr_in ua; memset(&ua, 0, sizeof ua);
#ifdef CHEETAH
        ua.sin_len = sizeof ua;
#endif
        ua.sin_family = AF_INET; ua.sin_port = htons(53);
        for (int i = 0; i < 48; i++) {
            struct pend *p = &pd[i]; if (!p->on || p->again > t) continue;
            long waited = (long)(t - p->from_ms); struct dns_ent *old = 0;
            if (waited >= 1500) for (int j = 0; j < 128; j++) if (dns_tab[j].klen == p->kl && !(dns_tab[j].resp[3] & 15) && !memcmp(dns_tab[j].key, p->key, p->kl)) old = &dns_tab[j];
            if (old) { uint8_t r[512]; memcpy(r, old->resp, old->rlen); r[0] = p->q[0]; r[1] = p->q[1]; sendto(s, r, (size_t)old->rlen, 0, (struct sockaddr *)&p->from, sizeof p->from); old->until = now_s() + 20; stale++; p->on = 0; continue; }
            if (waited >= 12000 || (p->dead && waited >= 900)) { /* dead: no way out of this Mac (no network), so say so at once */ p->q[2] |= 0x80; p->q[3] = (p->q[3] & 0xf0) | 2; sendto(s, p->q, (size_t)p->n, 0, (struct sockaddr *)&p->from, sizeof p->from); p->on = 0; if (++failed <= 20) wb_log("[dnsd] no answer for a lookup (%u failed so far)\n", failed); continue; }	/* SERVFAIL */
            if (ns < 0) ns = dns_servers(srv, 8);
            uint8_t f[512]; int sent = 0; memcpy(f, p->q, p->n); f[0] = p->id >> 8; f[1] = (uint8_t)p->id; for (int j = 0; j < ns; j++) { ua.sin_addr.s_addr = srv[j]; if (sendto(u, f, (size_t)p->n, 0, (struct sockaddr *)&ua, sizeof ua) >= 0) sent++; }
            p->dead = !sent;
            p->again = t + p->step; if (p->step < 2000) p->step *= 2;
        }
    }
}

static int tcp_connect_once(uint32_t addr, int port, int ms) {	/* -2: no answer in time */
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
    sa.sin_len = sizeof sa;
#endif
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)port); sa.sin_addr.s_addr = addr;
    { int big = 131072; setsockopt(s, SOL_SOCKET, 0x1002 /* SO_RCVBUF */, &big, sizeof big); }	/* before connect: window scaling */
    nonblock(s);
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0) {
        if (errno != 36 /* EINPROGRESS */ && !AGAIN()) { close(s); return -1; }
        if (wait_fd_ms(s, 1, ms)) { close(s); return -2; }
        struct sockaddr_in pa; socklen_t pl = sizeof pa; if (getpeername(s, (struct sockaddr *)&pa, &pl) < 0) { close(s); return -1; }	/* refused */
    }
    { int on = 1; setsockopt(s, 6 /* TCP */, 1 /* TCP_NODELAY */, &on, sizeof on); }
    return s;
}
/* a lost first packet is only sent again after seconds: a new try is quicker */
static int tcp_connect(uint32_t addr, int port) {
    static const int ms[] = {900, 1800, 5000}; int s = -1;
    for (int i = 0; i < 3; i++) if ((s = tcp_connect_once(addr, port, ms[i])) != -2) return s;
    return -1;
}

/* ------------------------------------------------------------------ upstream connection (plain or TLS) */
typedef struct {
    int fd, tls;
    br_ssl_client_context sc;
    br_x509_minimal_context xc;
    br_sslio_context io;
    unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
} up_t;

static int sock_read(void *ctx, unsigned char *b, size_t n) {
    long r = fd_read(*(int *)ctx, b, n); if (r > 0) net_in += r;
    return r <= 0 ? -1 : (int)r;
}
static int sock_write(void *ctx, const unsigned char *b, size_t n) {
    int fd = *(int *)ctx;
    for (;;) { if (wait_fd(fd, 1, 45)) return -1; long r = write(fd, b, n); if (r < 0 && AGAIN()) continue; return r <= 0 ? -1 : (int)r; }
}

static void seed(br_ssl_engine_context *e) {
    unsigned char rnd[48]; size_t got = 0;
    int fd = open("/dev/random", O_RDONLY, 0);
    if (fd >= 0) { long r = read(fd, rnd, sizeof rnd); if (r > 0) got = (size_t)r; close(fd); }
    struct timeval tv; gettimeofday(&tv, 0);
    unsigned char mix[16]; memcpy(mix, &tv, sizeof tv < 16 ? sizeof tv : 16); int pid = getpid(); memcpy(mix + 8, &pid, 4);
    br_ssl_engine_inject_entropy(e, mix, sizeof mix);
    if (got) br_ssl_engine_inject_entropy(e, rnd, got);
}

static struct sess { char host[80]; br_ssl_session_parameters p; } sess[96]; static int sess_next;
static struct sess *sess_find(const char *h) { for (int i = 0; i < 96; i++) if (sess[i].host[0] && !strcmp(sess[i].host, h)) return &sess[i]; return 0; }
static void sess_keep(const char *h, br_ssl_client_context *sc) {
    if (strlen(h) >= 80) return; struct sess *s = sess_find(h); if (!s) { s = &sess[sess_next++ % 96]; strcpy(s->host, h); } br_ssl_engine_get_session_parameters(&sc->eng, &s->p); if (!s->p.session_id_len) s->host[0] = 0;
}
/* development: the internet through the cable to the Mac next to it (tools/remote/cable_net.py) when /Library/TenLives/relay says where: "address port" */
static int relay_open(const char *host, int port) {
    static int st, rport; static uint32_t raddr; static long off; struct timeval now; gettimeofday(&now, 0); if (st < 0) return -1;
    if (!st) { char b[64] = {0}; int f = open("/Library/TenLives/relay", O_RDONLY, 0); long n = f >= 0 ? read(f, b, sizeof b - 1) : 0; if (f >= 0) close(f); st = -1; char *p = n > 8 ? strchr(b, ' ') : 0; if (!p) return -1; *p++ = 0; rport = atoi(p); if (!rport || parse_ipv4(b, &raddr)) return -1; st = 1; wb_log("[relay] the internet by way of %s:%d\n", b, rport); }
    uint32_t v4; if (now.tv_sec < off || !strcmp(host, "localhost") || !parse_ipv4(host, &v4)) return -1;
    int s = tcp_connect_once(raddr, rport, 400); if (s < 0) { off = now.tv_sec + 30; return -1; }
    char q[300]; int n = snprintf(q, sizeof q, "CONNECT %.240s:%d HTTP/1.0\r\n\r\n", host, port); if (fd_write_all(s, q, (size_t)n)) { close(s); return -1; }
    char r[20]; for (int g = 0; g < 19; ) { long k = fd_read(s, (unsigned char *)r + g, (size_t)(19 - g)); if (k <= 0) { close(s); return -1; } g += (int)k; } return s;
}
#define BUILD_UNIX 1796688000u	/* 2026-12-08: certificates are checked at no earlier time than this */
static int up_open(up_t *u, const char *host, int port, int tls) {
    uint32_t a;
    u->fd = relay_open(host, port);
    if (u->fd < 0) {
        if (resolve(host, &a)) { wb_log("[dns] %s: no address\n", host); return -2; }
        u->fd = tcp_connect(a, port);
    }
    if (u->fd < 0) return -1;
    u->tls = tls;
    if (!tls) return 0;
    br_ssl_client_init_full(&u->sc, &u->xc, TAs, TAs_NUM);
    struct timeval tv; gettimeofday(&tv, 0);
    uint32_t now = (uint32_t)tv.tv_sec < BUILD_UNIX ? BUILD_UNIX : (uint32_t)tv.tv_sec;
    br_x509_minimal_set_time(&u->xc, now / 86400 + 719528, now % 86400);
    br_ssl_engine_set_buffer(&u->sc.eng, u->iobuf, sizeof u->iobuf, 1);
    seed(&u->sc.eng);
    struct sess *ss = sess_find(host); if (ss) br_ssl_engine_set_session_parameters(&u->sc.eng, &ss->p);
    if (!br_ssl_client_reset(&u->sc, host, ss != 0)) { close(u->fd); return -1; }
    br_sslio_init(&u->io, &u->sc.eng, sock_read, &u->fd, sock_write, &u->fd);
    return 0;
}
static int up_write(up_t *u, const void *b, size_t n) {
    if (!u->tls) return fd_write_all(u->fd, b, n);
    if (br_sslio_write_all(&u->io, b, n) < 0) return -1;
    return br_sslio_flush(&u->io);
}
static long up_read(up_t *u, void *b, size_t n) {
    if (!u->tls) return fd_read(u->fd, b, n);
    int r = br_sslio_read(&u->io, b, n);
    if (r < 0) {
        int err = br_ssl_engine_last_error(&u->sc.eng);
        if (err && err != BR_ERR_OK) { /* the server closing without close_notify is common: treat as EOF */ }
        return 0;
    }
    return r;
}
static int up_tls_error(up_t *u) { return u->tls ? br_ssl_engine_last_error(&u->sc.eng) : 0; }
static void up_close(up_t *u) {
    close(u->fd);	/* no br_sslio_close: it waits for the server's close_notify, which keep-alive servers never send */
}

/* ------------------------------------------------------------------ request from IE */
typedef struct {
    char method[16], host[256], path[8192], ver[16];
    int port, explicit_port;
    char hdr[32768]; size_t hdr_n;		/* raw header lines (after the request line) */
    char *body; size_t body_n;
} req_t;

static const char *hdr_get(const char *h, size_t hn, const char *name, char *out, size_t on) {
    size_t nl = strlen(name);
    for (const char *l = h; l < h + hn; ) {
        const char *e = memchr(l, '\n', (size_t)(h + hn - l)); if (!e) e = h + hn;
        if ((size_t)(e - l) > nl && !ci_ncmp(l, name, nl) && l[nl] == ':') {
            const char *v = l + nl + 1; while (*v == ' ' || *v == '\t') v++;
            size_t vl = (size_t)(e - v); while (vl && (v[vl - 1] == '\r' || v[vl - 1] == ' ')) vl--;
            if (vl >= on) vl = on - 1;
            memcpy(out, v, vl); out[vl] = 0;
            return out;
        }
        l = e + 1;
    }
    return 0;
}

static int read_request(int c, req_t *r, char *pre, size_t *pre_n) {
    char b[45056]; size_t n = 0; char *end = 0;
    while (!end) {
        if (n >= sizeof b - 1) return -1;
        long k = fd_read(c, b + n, sizeof b - 1 - n);
        if (k <= 0) return -1;
        n += (size_t)k; b[n] = 0;
        end = strstr(b, "\r\n\r\n");
        if (!end) { char *e2 = strstr(b, "\n\n"); if (e2) end = e2; }
    }
    size_t hl = (size_t)(end - b) + (end[0] == '\n' ? 2 : 4);
    char *le = strchr(b, '\n'); if (!le) return -1;
    char line[8400]; size_t ll = (size_t)(le - b); if (ll >= sizeof line) return -1;
    memcpy(line, b, ll); line[ll] = 0; if (ll && line[ll - 1] == '\r') line[ll - 1] = 0;
    char *sp1 = strchr(line, ' '); if (!sp1) return -1; *sp1 = 0;
    char *url = sp1 + 1; char *sp2 = strrchr(url, ' '); if (sp2) { *sp2 = 0; strncpy(r->ver, sp2 + 1, 15); }
    strncpy(r->method, line, 15);
    r->hdr_n = hl - ll - 1 < sizeof r->hdr ? hl - ll - 1 : 0;
    memcpy(r->hdr, le + 1, r->hdr_n);
    r->port = 80; r->explicit_port = 0;
    const char *u = url;
    if (!ci_ncmp(u, "http://", 7)) u += 7;
    else if (*u == '/') {		/* not a proxy request: IE pointed straight at us */
        char h[256]; if (!hdr_get(r->hdr, r->hdr_n, "Host", h, sizeof h)) strcpy(h, "webbridge");
        snprintf(r->host, sizeof r->host, "%s", h);
        char *colon = strchr(r->host, ':'); if (colon) *colon = 0;
        snprintf(r->path, sizeof r->path, "%s", url);
        goto body;
    }
    {
        const char *slash = strchr(u, '/'); size_t hlen = slash ? (size_t)(slash - u) : strlen(u);
        if (hlen >= sizeof r->host) return -1;
        memcpy(r->host, u, hlen); r->host[hlen] = 0;
        char *colon = strchr(r->host, ':');
        if (colon) { *colon = 0; r->port = atoi(colon + 1); r->explicit_port = r->port != 80; }
        snprintf(r->path, sizeof r->path, "%s", slash ? slash : "/");
    }
body:
    for (char *p = r->host; *p; p++) *p = (char)wb_tolower(*p);
    char cl[32];
    r->body = 0; r->body_n = 0;
    if (hdr_get(r->hdr, r->hdr_n, "Content-Length", cl, sizeof cl)) {
        size_t want = (size_t)atoi(cl);
        if (want > (32u << 20)) return -1;
        r->body = malloc(want + 1); if (!r->body) return -1;
        size_t have = n - hl < want ? n - hl : want;
        memcpy(r->body, b + hl, have);
        while (have < want) { long k = fd_read(c, r->body + have, want - have); if (k <= 0) return -1; have += (size_t)k; }
        r->body_n = want;
    }
    (void)pre; (void)pre_n;
    return 0;
}

/* ------------------------------------------------------------------ responses we make ourselves */
static int wb_latin1 = 1, hdr_latin1;	/* IE gets ISO-8859-1 (utf8_to_latin1, below) */
static void send_page(int c, int code, const char *title, const char *html) {
    buf_t b = {0};
    char h[256];
    snprintf(h, sizeof h, "HTTP/1.0 %d %s\r\nContent-Type: text/html; charset=%s\r\nConnection: close\r\n\r\n", code, title,
             wb_latin1 ? "iso-8859-1" : "utf-8");
    buf_str(&b, h);
    buf_str(&b, "<html><head><title>"); buf_str(&b, title); buf_str(&b, "</title></head><body bgcolor=\"#ffffff\">");
    buf_str(&b, html);
    buf_str(&b, "</body></html>\n");
    fd_write_all(c, b.p, b.n);
}

/* Dec 21: IE 5 draws every page blank (title right, body empty, even this start page). http://webbridge/test shows
 * one thing per row -- background colour, a coloured table, plain text, a picture, a form field -- so one photo
 * says which part of IE's drawing fails. ?cs=mac / ?cs=none / ?cs=latin1 change only the charset header. */
static void test_page(int c, const char *path) {
    if (strstr(path, ".gif")) {				/* a green square */
        static const unsigned char gif[] = { 'G','I','F','8','9','a', 1,0, 1,0, 0x80, 0, 0, 0,0xc0,0, 0,0,0,
            ',', 0,0, 0,0, 1,0, 1,0, 0, 2, 2, 0x44, 1, 0, ';' };
        char h[160]; int n = snprintf(h, sizeof h, "HTTP/1.0 200 OK\r\nContent-Type: image/gif\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", (int)sizeof gif);
        fd_write_all(c, h, n); fd_write_all(c, gif, sizeof gif); return;
    }
    const char *cs = strstr(path, "cs=mac") ? "; charset=x-mac-roman" : strstr(path, "cs=latin1") ? "; charset=iso-8859-1" : "";
    static const char body[] =
        "<html><head><title>TenLives test page</title></head>"
        "<body bgcolor=\"#ffff99\" text=\"#000000\">"
        "1. If this whole page is YELLOW, the page background works.<br>"
        "<table width=\"300\" height=\"60\" bgcolor=\"#ff0000\" border=\"1\"><tr><td>&nbsp;</td></tr></table>"
        "2. Above: a RED box (a table, no text in it).<br><br>"
        "3. Plain text: The quick brown fox jumps over the lazy dog 0123456789<br><br>"
        "<img src=\"/test.gif\" width=\"60\" height=\"60\" alt=\"\"><br>"
        "4. Above: a GREEN square (a picture).<br><br>"
        "<form><input type=\"text\" size=\"30\" value=\"5. text in a box\"></form>"
        "<pre>6. Monospaced text</pre>"
        "<p><a href=\"/test?cs=mac\">Mac charset</a> | <a href=\"/test?cs=latin1\">Latin-1 charset</a> | "
        "<a href=\"/test\">no charset</a></p></body></html>";
    char h[200]; int n = snprintf(h, sizeof h, "HTTP/1.0 200 OK\r\nContent-Type: text/html%s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", cs, (int)sizeof body - 1);
    fd_write_all(c, h, n); fd_write_all(c, body, sizeof body - 1);
    wb_log("[test] test page served (%s)\n", cs[0] ? cs + 2 : "no charset");
}

static const char *wb_dump;	/* -v: log scripts too; -d dir: keep each page as it came and as the scripts left it */
static void dump(const char *kind, const char *url, const char *d, size_t n) { if (!wb_dump) return; char p[400]; int l = snprintf(p, sizeof p, "%s/%s_", wb_dump, kind); for (const char *u = strstr(url, "://") ? strstr(url, "://") + 3 : url; *u && l < 300; u++) p[l++] = (*u >= 'a' && *u <= 'z') || (*u >= 'A' && *u <= 'Z') || (*u >= '0' && *u <= '9') || *u == '.' ? *u : '_'; strcpy(p + l, ".html"); int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) { write(fd, d, n); close(fd); } }
static int b64v(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A'; if (c >= 'a' && c <= 'z') return c - 'a' + 26; if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-' || c == '+') return 62; if (c == '_' || c == '/') return 63; return -1;
}
#include "engine/wb_net.c"
static int page_scripts(node **dp, const char *base, const char *url, char **go, char **form, int hard); static int wants_scripts(node *d, const char *url, int hard); static void shadow_in(node *top);
static long dmin_i(long a, long b) { return a < b ? a : b; }
#include "engine/wb_fonts.c"
#include "engine/wb_page.c"
static unsigned bind_ip = 0x7f000001;	/* where we listen: 127.0.0.1, or -B for tests */
#include "engine/wb_script.c"
#include "engine/wb_refine.c"

#include "wb_update.c"		/* TenLives updates: check, http://webbridge/update, apply at startup */

#define NEVER "Cache-Control: no-store\r\nPragma: no-cache\r\n"
static void reply(int c, int status, const char *ct, const char *d, size_t n, const char *more);
#include "engine/wb_save.c"		/* songs and films: player, and a file on the desktop */
#include "engine/wb_serve.c"
static void serve_co(void *a);
static const char *co_name(void *f) { return f == (void *)img_co || f == (void *)turn_co ? "a picture" : f == (void *)font_co ? "a font" : f == (void *)job_co ? "the second look" : f == (void *)sheet_co ? "a style sheet" : "a request"; }

#include "mailbridge.c"
#include "wb_ssl3.c"		/* IE's HTTPS: SSL 3 on 127.0.0.1:8443 */

#ifdef CHEETAH
/* testing (-v): kill -SEGV shows where the program is (stack words that point into its code; tools/remote/wbwhere.sh names them) */
extern int start(void) __asm__("start");
static void where_am_i(int sig, int code, unsigned *sc) {
    unsigned lo = (unsigned)(uintptr_t)start & ~0xfffu, hi = lo + 0x1f0000, *sp = (unsigned *)(uintptr_t)sc[9]; wb_log("[where] %x", sc[12]); int n = 0;
    for (int i = 0; i < 3000 && n < 60; i++) if (sp[i] > lo && sp[i] < hi) { wb_log(" %x", sp[i]); n++; } wb_log("\n"); _exit(3); (void)sig; (void)code;
}
#endif
int main(int argc, char **argv) {
    int port = 8080, fg = 0, sup = 0, mbase = 0, nomail = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-l") && i + 1 < argc) snprintf(log_path, sizeof log_path, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-f")) fg = 1;
        else if (!strcmp(argv[i], "-M") && i + 1 < argc) mbase = atoi(argv[++i]);	/* mail ports + this (testing without root) */
        else if (!strcmp(argv[i], "-n")) nomail = 1;
        else if (!strcmp(argv[i], "-v")) wb_debug = 1;
        else if (!strcmp(argv[i], "-o")) wb_old_look = 1;
        else if (!strcmp(argv[i], "-w") && i + 1 < argc) { int v[3] = { wb_win_w, wb_view_h, wb_bar }; nums(argv[++i], v, 3); wb_win_w = v[0]; wb_view_h = v[1]; wb_bar = v[2]; }	/* the window: 795x516+15 (scroll bar) */
        else if (!strcmp(argv[i], "-B") && i + 1 < argc) { unsigned v = 0, b = 0; for (const char *q = argv[++i];; q++) { if (*q >= '0' && *q <= '9') b = b * 10 + (unsigned)(*q - '0'); else { v = v << 8 | b; b = 0; if (!*q) break; } } bind_ip = v; }	/* testing over the cable: listen on this address instead of 127.0.0.1 */
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) wb_dump = argv[++i];
        else if (!strcmp(argv[i], "-D") && i + 1 < argc) dns_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-S") && i + 1 < argc) { ssl_port = atoi(argv[++i]); if (i + 1 < argc && argv[i + 1][0] != '-') ssl_site = argv[++i]; }	/* testing: port [site name] */
        else if (!strcmp(argv[i], "--apply-update")) return tl_apply();	/* StartupItem TenLivesUpdate, before the rest */
        else if (!strcmp(argv[i], "--check-update")) { tl_check(); return 0; }
        else if (!strcmp(argv[i], "--ca-cert") && i + 2 < argc) return ca_cert_tool(argv[i + 1], argv[i + 2]);
    }
#ifdef CHEETAH
    if (wb_debug) { struct { void *h; unsigned mask; int flags; } sa = { where_am_i, 0, 0 }; tiny_sc(46L, 11L, &sa, 0L); }
#endif
    wb_ignore_sigpipe(); main_port = port; (void)sup;
    { int fd = open(TL_DIR "/webbridge-utf8", O_RDONLY, 0); if (fd >= 0) { wb_latin1 = 0; close(fd); } }	/* A/B switch */
#ifdef CHEETAH
    win_load();
#endif
    if (!fg) {
        pid_t p = fork(); if (p < 0) return 1; if (p > 0) return 0; setsid();
        for (;;) {					/* a page that crashes the worker must not take the web away */
            p = fork(); if (p <= 0) break;
            int st = 0; wait4(p, &st, 0, 0); wb_log("[webbridge] worker ended (status %x), starting again\n", st); struct timeval tv = {1, 0}; select(0, 0, 0, 0, &tv);
        }
    }
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { wb_log("[webbridge] socket failed: errno %d\n", errno); return 1; }
    int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
    sa.sin_len = sizeof sa;
#endif
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)port); parse_ipv4("127.0.0.1", &sa.sin_addr.s_addr);
    sa.sin_addr.s_addr = htonl(bind_ip); if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 32) < 0) { wb_log("[webbridge] port %d busy: errno %d\n", port, errno); return 1; }
    wb_log("[webbridge] %s listening on 127.0.0.1:%d (%u trust anchors)\n", WB_VERSION, port, (unsigned)TAs_NUM);
    /* MailBridge: IMAP 143, POP3 110, SMTP 25 on 127.0.0.1 (mailbridge.c) */
    int ls[5] = { s, -1, -1, -1, -1 }, mp[4] = { 0, 143, 110, 25 };
    if (!nomail) for (int k = 1; k < 4; k++) {
        ls[k] = mail_listen(mp[k] + mbase);
        wb_log("[mail] %s on 127.0.0.1:%d%s\n", k == 1 ? "IMAP" : k == 2 ? "POP3" : "SMTP", mp[k] + mbase, ls[k] < 0 ? " FAILED" : "");
    }
    ls[4] = mail_listen(ssl_port);			/* Internet Explorer's HTTPS (the kernel sends port 443 here) */
    ssl_ready();					/* keys + authority once, here: every connection shares them */
    wb_log("[ssl] HTTPS for Internet Explorer on 127.0.0.1:%d%s\n", ssl_port, ls[4] < 0 ? " FAILED" : "");
    if ((dns_port != 53 || (!nomail && mbase == 0)) && fork() == 0) {	/* the DNS service, in its own process (lookups wait seconds) */
        for (int j = 0; j < 5; j++) if (ls[j] >= 0) close(ls[j]);
        dns_service();
        _exit(0);
    }
    if (!access("/private/var/tmp/webbridge.verbose", 0)) wb_debug = 1;	/* tests: where a page's time goes */
    jar_load(); { extern void wbjs_warm(void); wbjs_warm(); }
    long next_check = now_s() + 120;			/* updates: 2 minutes after startup, then every 6 hours */
    for (int k = 0; k < 5; k++) if (ls[k] >= 0) nonblock(ls[k]);
    for (;;) {
        while (wait4(-1, 0, WNOHANG, 0) > 0) {}
        if (now_s() >= next_check) {
            next_check = now_s() + 6 * 3600;
            if (fork() == 0) { for (int j = 0; j < 5; j++) if (ls[j] >= 0) close(ls[j]); tl_check(); _exit(0); }
        }
        int got = co_turn(ls, 5, 5000);
        for (int k = 0; k < 5; k++) while (got >> k & 1) {
            int c = accept(ls[k], 0, 0); if (c < 0) break;
            if (k == 0) { nonblock(c); if (co_spawn(serve_co, (void *)(intptr_t)c)) close(c); continue; }	/* IE: in this process */
            pid_t p = fork();
            if (p == 0) {
                for (int j = 0; j < 5; j++) if (ls[j] >= 0) close(ls[j]);
                if (k == 4) { ssl_client(c, ssl_site); _exit(0); }
                if (k == 1) mail_imap(c); else if (k == 2) mail_pop(c); else mail_smtp(c);
                close(c); _exit(0);
            }
            close(c); break;
        }
        housekeeping();
    }
}
