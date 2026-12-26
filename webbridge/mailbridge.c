/* mailbridge.c -- Mail on Mac OS X 10.0 with today's mail services (part of WebBridge: #included by webbridge.c).
 *
 * 10.0's Mail speaks plain IMAP / POP3 / SMTP; every provider now wants TLS, and SMTP wants authentication 10.0
 * doesn't do. Mail is set up with "localhost" as both servers; this bridge listens on 127.0.0.1:143 (IMAP),
 * :110 (POP3) and :25 (SMTP):
 *   - IMAP / POP3: answers the greeting and pre-login commands itself, takes the LOGIN (USER/PASS), picks the real
 *     server from the address's domain, logs in there over TLS and from then on relays both ways;
 *   - SMTP: accepts the message envelope, then logs in to the provider's SMTP (TLS on 465, or STARTTLS on 587) with the
 *     password Mail last used for incoming mail on that address, and relays.
 * Passwords: Gmail / iCloud / Yahoo / AOL need an app password (account security settings). Microsoft accounts no
 * longer accept passwords over IMAP/SMTP (OAuth only): not supported.
 * Remembered logins (for SMTP): /private/var/db/mailbridge/<address>, mode 600, root only. */

typedef struct { const char *dom, *imap, *pop, *smtp; int smtp_port; } mprov_t;
static const mprov_t mprov[] = {
    {"gmail.com", "imap.gmail.com", "pop.gmail.com", "smtp.gmail.com", 465},
    {"googlemail.com", "imap.gmail.com", "pop.gmail.com", "smtp.gmail.com", 465},
    {"icloud.com", "imap.mail.me.com", 0, "smtp.mail.me.com", 587},
    {"me.com", "imap.mail.me.com", 0, "smtp.mail.me.com", 587},
    {"mac.com", "imap.mail.me.com", 0, "smtp.mail.me.com", 587},
    {"yahoo.com", "imap.mail.yahoo.com", "pop.mail.yahoo.com", "smtp.mail.yahoo.com", 465},
    {"yahoo.ca", "imap.mail.yahoo.com", "pop.mail.yahoo.com", "smtp.mail.yahoo.com", 465},
    {"aol.com", "imap.aol.com", "pop.aol.com", "smtp.aol.com", 465},
    {"fastmail.com", "imap.fastmail.com", "pop.fastmail.com", "smtp.fastmail.com", 465},
    {"zoho.com", "imap.zoho.com", "pop.zoho.com", "smtp.zoho.com", 465},
    {"gmx.com", "imap.gmx.com", "pop.gmx.com", "mail.gmx.com", 465},
    {"proton.me", 0, 0, 0, 0},
    {0, 0, 0, 0, 0}
};
/* servers for an address: the table, /Library/Preferences/MailBridge.txt ("domain imap pop smtp smtpport"), else
 * imap.<domain> / pop.<domain> / smtp.<domain>:465 */
static int mail_servers(const char *user, char *imap, char *pop, char *smtp, int *sport) {
    const char *at = strchr(user, '@');
    if (!at || !at[1]) return -1;
    const char *dom = at + 1;
    int fd = open("/Library/Preferences/MailBridge.txt", O_RDONLY, 0);
    if (fd >= 0) {
        char b[4096]; long n = read(fd, b, sizeof b - 1); close(fd);
        if (n > 0) {
            b[n] = 0;
            for (char *l = b; l && *l; ) {
                char *e = strchr(l, '\n'); if (e) *e = 0;
                char f[5][128] = {{0}}; int nf = 0, sp = 465;
                for (char *q = l; *q && nf < 5; ) {
                    while (*q == ' ' || *q == '\t' || *q == '\r') q++;
                    if (!*q) break;
                    size_t k = 0; while (*q && *q != ' ' && *q != '\t' && *q != '\r') { if (k < 127) f[nf][k++] = *q; q++; }
                    f[nf++][k] = 0;
                }
                if (nf == 5) sp = atoi(f[4]);
                char *d = f[0], *i = f[1], *p = f[2], *s = f[3];
                if (l[0] != '#' && nf >= 4 && !ci_ncmp(d, dom, strlen(d) + 1)) {
                    snprintf(imap, 128, "%s", i); snprintf(pop, 128, "%s", p); snprintf(smtp, 128, "%s", s); *sport = sp; return 0;
                }
                l = e ? e + 1 : 0;
            }
        }
    }
    for (int k = 0; mprov[k].dom; k++)
        if (!ci_ncmp(dom, mprov[k].dom, strlen(mprov[k].dom) + 1)) {
            if (!mprov[k].imap) return -2;
            snprintf(imap, 128, "%s", mprov[k].imap); snprintf(pop, 128, "%s", mprov[k].pop ? mprov[k].pop : "");
            snprintf(smtp, 128, "%s", mprov[k].smtp); *sport = mprov[k].smtp_port; return 0;
        }
    if (strlen(dom) > 100) return -1;
    snprintf(imap, 128, "imap.%s", dom); snprintf(pop, 128, "pop.%s", dom); snprintf(smtp, 128, "smtp.%s", dom); *sport = 465;
    return 0;
}

/* ------------------------------------------------------------------ remembered logins */
#ifndef CHEETAH
#include <sys/stat.h>
#endif
#define MB_DIR "/private/var/db/mailbridge"
static void cred_path(char *p, size_t n, const char *user) {
    snprintf(p, n, MB_DIR "/");
    size_t l = strlen(p);
    for (const char *s = user; *s && l < n - 1; s++) p[l++] = (*s == '/' || *s == ' ') ? '_' : (char)wb_tolower((unsigned char)*s);
    p[l] = 0;
}
static void cred_save(const char *user, const char *pass) {
    mkdir(MB_DIR, 0700);
    char p[300]; cred_path(p, sizeof p, user);
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) { fd_write_all(fd, pass, strlen(pass)); close(fd); chmod(p, 0600); }
}
static int cred_load(const char *user, char *pass, size_t n) {
    char p[300]; cred_path(p, sizeof p, user);
    int fd = open(p, O_RDONLY, 0);
    if (fd < 0) return -1;
    long r = read(fd, pass, n - 1); close(fd);
    if (r <= 0) return -1;
    pass[r] = 0; return 0;
}

/* ------------------------------------------------------------------ line I/O */
typedef struct { int fd; char b[8192]; size_t n, p; } cin_t;	/* the client (Mail), plain */
static int cin_line(cin_t *c, char *line, size_t max) {	/* -1 closed */
    size_t k = 0;
    for (;;) {
        if (c->p == c->n) { c->p = 0; long r = fd_read(c->fd, c->b, sizeof c->b); if (r <= 0) return -1; c->n = (size_t)r; }
        char ch = c->b[c->p++];
        if (k < max - 1) line[k++] = ch;
        if (ch == '\n') break;
    }
    line[k] = 0; return (int)k;
}
static int up_line(up_t *u, char *line, size_t max) {	/* one byte at a time: only used before relaying */
    size_t k = 0;
    for (;;) { char ch; if (up_read(u, &ch, 1) <= 0) return -1; if (k < max - 1) line[k++] = ch; if (ch == '\n') break; }
    line[k] = 0; return (int)k;
}
static void say(int fd, const char *s) { fd_write_all(fd, s, strlen(s)); }

/* TLS on an already-connected socket (SMTP STARTTLS) */
static int up_starttls(up_t *u, const char *host) {
    u->tls = 1;
    br_ssl_client_init_full(&u->sc, &u->xc, TAs, TAs_NUM);
    struct timeval tv; gettimeofday(&tv, 0);
    uint32_t now = (uint32_t)tv.tv_sec < BUILD_UNIX ? BUILD_UNIX : (uint32_t)tv.tv_sec;
    br_x509_minimal_set_time(&u->xc, now / 86400 + 719528, now % 86400);
    br_ssl_engine_set_buffer(&u->sc.eng, u->iobuf, sizeof u->iobuf, 1);
    seed(&u->sc.eng);
    if (!br_ssl_client_reset(&u->sc, host, 0)) return -1;
    br_sslio_init(&u->io, &u->sc.eng, sock_read, &u->fd, sock_write, &u->fd);
    return 0;
}

/* relay both ways until either side closes; client bytes already buffered in cin go first */
static void relay(cin_t *c, up_t *u) {
    if (c->p < c->n) { if (up_write(u, c->b + c->p, c->n - c->p)) return; c->p = c->n; }
    char b[16384];
    for (;;) {
        /* TLS: decrypted data may already be waiting inside the engine, with nothing left on the socket */
        if (u->tls && (br_ssl_engine_current_state(&u->sc.eng) & BR_SSL_RECVAPP)) {
            long r = up_read(u, b, sizeof b); if (r <= 0) return;
            if (fd_write_all(c->fd, b, (size_t)r)) return;
            continue;
        }
        fd_set rs; FD_ZERO(&rs); FD_SET(c->fd, &rs); FD_SET(u->fd, &rs);
        struct timeval tv = {1800, 0};
        int m = c->fd > u->fd ? c->fd : u->fd;
        int n = select(m + 1, &rs, 0, 0, &tv);
        if (n <= 0) return;					/* 30 min idle (IMAP IDLE is shorter) */
        if (FD_ISSET(u->fd, &rs)) {
            long r = up_read(u, b, sizeof b); if (r <= 0) return;
            if (fd_write_all(c->fd, b, (size_t)r)) return;
        }
        if (FD_ISSET(c->fd, &rs)) {
            long r = fd_read(c->fd, b, sizeof b); if (r <= 0) return;
            if (up_write(u, b, (size_t)r)) return;
        }
    }
}

/* IMAP astring: atom or "quoted" (literals are taken by the caller) */
static const char *imap_astring(const char *s, char *out, size_t n) {
    while (*s == ' ') s++;
    size_t k = 0;
    if (*s == '"') {
        for (s++; *s && *s != '"'; s++) { if (*s == '\\' && s[1]) s++; if (k < n - 1) out[k++] = *s; }
        if (*s == '"') s++;
    } else for (; *s && *s != ' ' && *s != '\r' && *s != '\n'; s++) if (k < n - 1) out[k++] = *s;
    out[k] = 0; return s;
}
static void imap_quote(char *out, size_t n, const char *s) {
    size_t k = 0; out[k++] = '"';
    for (; *s && k < n - 3; s++) { if (*s == '"' || *s == '\\') out[k++] = '\\'; out[k++] = *s; }
    out[k++] = '"'; out[k] = 0;
}
/* an argument that may be a {n} literal: the client waits for our "+" before sending it */
static const char *imap_arg(cin_t *c, const char *s, char *out, size_t n, char *line, size_t lmax) {
    while (*s == ' ') s++;
    if (*s == '{') {
        size_t len = (size_t)atoi(s + 1);
        if (len >= n) len = n - 1;
        say(c->fd, "+ go ahead\r\n");
        for (size_t i = 0; i < len; i++) {
            if (c->p == c->n) { c->p = 0; long r = fd_read(c->fd, c->b, sizeof c->b); if (r <= 0) { out[i] = 0; return 0; } c->n = (size_t)r; }
            out[i] = c->b[c->p++];
        }
        out[len] = 0;
        if (cin_line(c, line, lmax) < 0) return 0;	/* the rest of the command line */
        return line;
    }
    return imap_astring(s, out, n);
}

static void mail_imap(int fd) {
    cin_t *c = calloc(1, sizeof *c); c->fd = fd;
    char line[2048], tag[64], cmd[32], user[256], pass[256];
    say(fd, "* OK [CAPABILITY IMAP4rev1] MailBridge ready (log in with your full address)\r\n");
    for (;;) {
        if (cin_line(c, line, sizeof line) < 0) return;
        const char *s = imap_astring(line, tag, sizeof tag);
        s = imap_astring(s, cmd, sizeof cmd);
        char r[400];
        if (!ci_ncmp(cmd, "CAPABILITY", 11)) { snprintf(r, sizeof r, "* CAPABILITY IMAP4rev1\r\n%s OK done\r\n", tag); say(fd, r); continue; }
        if (!ci_ncmp(cmd, "NOOP", 5)) { snprintf(r, sizeof r, "%s OK done\r\n", tag); say(fd, r); continue; }
        if (!ci_ncmp(cmd, "LOGOUT", 7)) { snprintf(r, sizeof r, "* BYE\r\n%s OK done\r\n", tag); say(fd, r); return; }
        if (ci_ncmp(cmd, "LOGIN", 6)) { snprintf(r, sizeof r, "%s NO log in first\r\n", tag); say(fd, r); continue; }
        s = imap_arg(c, s, user, sizeof user, line, sizeof line);
        if (s) s = imap_arg(c, s, pass, sizeof pass, line, sizeof line);
        if (!s) return;
        char ih[128], ph[128], sh[128]; int sp;
        int e = mail_servers(user, ih, ph, sh, &sp);
        if (e) {
            snprintf(r, sizeof r, "%s NO %s\r\n", tag, e == -2 ? "this provider needs its own app (no IMAP passwords)" : "use your full e-mail address as the user name");
            say(fd, r); continue;
        }
        up_t *u = calloc(1, sizeof *u);
        if (!u || up_open(u, ih, 993, 1)) { snprintf(r, sizeof r, "%s NO cannot reach %s\r\n", tag, ih); say(fd, r); wb_log("[mail] imap %s: cannot reach %s\n", user, ih); continue; }
        char greet[1024];
        if (up_line(u, greet, sizeof greet) < 0) { snprintf(r, sizeof r, "%s NO %s did not answer (TLS error %d)\r\n", tag, ih, up_tls_error(u)); say(fd, r); up_close(u); continue; }
        char qu[600], qp[600], req[1300];
        imap_quote(qu, sizeof qu, user); imap_quote(qp, sizeof qp, pass);
        snprintf(req, sizeof req, "%s LOGIN %s %s\r\n", tag, qu, qp);
        if (up_write(u, req, strlen(req))) { up_close(u); return; }
        int ok = 0; size_t tl = strlen(tag);
        for (;;) {				/* untagged lines (CAPABILITY ...) pass through; the tagged one decides */
            char resp[2048];
            if (up_line(u, resp, sizeof resp) < 0) { up_close(u); return; }
            say(fd, resp);
            if (!strncmp(resp, tag, tl) && resp[tl] == ' ') { ok = !ci_ncmp(resp + tl + 1, "OK", 2); break; }
        }
        wb_log("[mail] imap %s @ %s: login %s\n", user, ih, ok ? "ok" : "refused");
        if (!ok) { up_close(u); continue; }
        cred_save(user, pass);
        relay(c, u);
        up_close(u);
        return;
    }
}

static void mail_pop(int fd) {
    cin_t *c = calloc(1, sizeof *c); c->fd = fd;
    char line[1024], user[256] = "", pass[256];
    say(fd, "+OK MailBridge ready (log in with your full address)\r\n");
    for (;;) {
        if (cin_line(c, line, sizeof line) < 0) return;
        char *e = line + strlen(line); while (e > line && (e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
        if (!ci_ncmp(line, "USER ", 5)) { snprintf(user, sizeof user, "%s", line + 5); say(fd, "+OK\r\n"); continue; }
        if (!ci_ncmp(line, "QUIT", 4)) { say(fd, "+OK bye\r\n"); return; }
        if (!ci_ncmp(line, "CAPA", 4)) { say(fd, "+OK\r\nUSER\r\n.\r\n"); continue; }
        if (ci_ncmp(line, "PASS ", 5) || !user[0]) { say(fd, "-ERR log in first\r\n"); continue; }
        snprintf(pass, sizeof pass, "%s", line + 5);
        char ih[128], ph[128], sh[128]; int sp;
        if (mail_servers(user, ih, ph, sh, &sp) || !ph[0]) { say(fd, "-ERR no POP server for this address: use IMAP\r\n"); continue; }
        up_t *u = calloc(1, sizeof *u);
        if (!u || up_open(u, ph, 995, 1)) { say(fd, "-ERR cannot reach the mail server\r\n"); continue; }
        char resp[1024], req[600];
        if (up_line(u, resp, sizeof resp) < 0) { say(fd, "-ERR the mail server did not answer\r\n"); up_close(u); continue; }
        snprintf(req, sizeof req, "USER %s\r\n", user); up_write(u, req, strlen(req));
        if (up_line(u, resp, sizeof resp) < 0 || resp[0] != '+') { say(fd, resp[0] ? resp : "-ERR refused\r\n"); up_close(u); continue; }
        snprintf(req, sizeof req, "PASS %s\r\n", pass); up_write(u, req, strlen(req));
        if (up_line(u, resp, sizeof resp) < 0) { up_close(u); return; }
        say(fd, resp);
        wb_log("[mail] pop %s @ %s: login %s\n", user, ph, resp[0] == '+' ? "ok" : "refused");
        if (resp[0] != '+') { up_close(u); continue; }
        cred_save(user, pass);
        relay(c, u);
        up_close(u);
        return;
    }
}

static void b64(char *out, const unsigned char *in, size_t n) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = t[v >> 18 & 63]; out[o++] = t[v >> 12 & 63];
        out[o++] = i + 1 < n ? t[v >> 6 & 63] : '='; out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[o] = 0;
}
static int unb64(unsigned char *out, const char *in) {
    int acc = 0, bits = 0, n = 0;
    for (; *in && *in != '\r' && *in != '\n'; in++) {
        int v = b64v((unsigned char)*in); if (v < 0) continue;
        acc = acc << 6 | v; bits += 6;
        if (bits >= 8) { bits -= 8; out[n++] = (unsigned char)(acc >> bits); }
    }
    out[n] = 0; return n;
}
/* read an SMTP reply (multi-line "250-..."), forward it if fwd >= 0; returns the code */
static int smtp_reply(up_t *u, int fwd) {
    char l[1024];
    for (;;) {
        if (up_line(u, l, sizeof l) < 0) return -1;
        if (fwd >= 0) say(fwd, l);
        if (strlen(l) < 4 || l[3] != '-') return atoi(l);
    }
}

static void mail_smtp(int fd) {
    cin_t *c = calloc(1, sizeof *c); c->fd = fd;
    char line[2048], auser[256] = "", apass[256] = "";
    say(fd, "220 localhost MailBridge ESMTP\r\n");
    for (;;) {
        if (cin_line(c, line, sizeof line) < 0) return;
        if (!ci_ncmp(line, "EHLO", 4)) { say(fd, "250-localhost\r\n250-AUTH LOGIN PLAIN\r\n250-8BITMIME\r\n250 SIZE 35000000\r\n"); continue; }
        if (!ci_ncmp(line, "HELO", 4)) { say(fd, "250 localhost\r\n"); continue; }
        if (!ci_ncmp(line, "NOOP", 4) || !ci_ncmp(line, "RSET", 4)) { say(fd, "250 ok\r\n"); continue; }
        if (!ci_ncmp(line, "QUIT", 4)) { say(fd, "221 bye\r\n"); return; }
        if (!ci_ncmp(line, "AUTH PLAIN", 10)) {		/* "\0user\0pass" */
            unsigned char d[600]; const char *a = line + 10; while (*a == ' ') a++;
            if (!*a || *a == '\r') { say(fd, "334 \r\n"); if (cin_line(c, line, sizeof line) < 0) return; a = line; }
            int n = unb64(d, a), i = 0;
            while (i < n && d[i]) i++;
            if (i < n) { i++; snprintf(auser, sizeof auser, "%s", (char *)d + i); while (i < n && d[i]) i++; if (i < n) snprintf(apass, sizeof apass, "%s", (char *)d + i + 1); }
            say(fd, "235 ok\r\n"); continue;
        }
        if (!ci_ncmp(line, "AUTH LOGIN", 10)) {
            unsigned char d[300];
            say(fd, "334 VXNlcm5hbWU6\r\n"); if (cin_line(c, line, sizeof line) < 0) return; unb64(d, line); snprintf(auser, sizeof auser, "%s", (char *)d);
            say(fd, "334 UGFzc3dvcmQ6\r\n"); if (cin_line(c, line, sizeof line) < 0) return; unb64(d, line); snprintf(apass, sizeof apass, "%s", (char *)d);
            say(fd, "235 ok\r\n"); continue;
        }
        if (ci_ncmp(line, "MAIL FROM:", 10)) { say(fd, "503 MAIL first\r\n"); continue; }
        /* the sender: its account's password (Mail's own, else the one remembered from its incoming-mail login) */
        char from[256] = ""; { const char *a = strchr(line, '<'), *b = a ? strchr(a, '>') : 0;
            if (a && b && b - a - 1 < (long)sizeof from) { memcpy(from, a + 1, (size_t)(b - a - 1)); from[b - a - 1] = 0; } }
        const char *user = auser[0] ? auser : from;
        char pass[256];
        if (apass[0]) snprintf(pass, sizeof pass, "%s", apass);
        else if (cred_load(user, pass, sizeof pass)) {
            say(fd, "530 MailBridge: check this account's incoming mail once first (that is where it learns the password)\r\n");
            wb_log("[mail] smtp %s: no remembered login\n", user); continue;
        }
        char ih[128], ph[128], sh[128]; int sp;
        if (mail_servers(user, ih, ph, sh, &sp)) { say(fd, "550 unknown sender address\r\n"); continue; }
        up_t *u = calloc(1, sizeof *u);
        if (!u || up_open(u, sh, sp, sp == 465)) { say(fd, "421 cannot reach the outgoing mail server\r\n"); continue; }
        int code = smtp_reply(u, -1);
        const char *ehlo = "EHLO localhost\r\n";
        if (code == 220 && sp != 465) {			/* 587: STARTTLS first */
            up_write(u, ehlo, strlen(ehlo)); smtp_reply(u, -1);
            up_write(u, "STARTTLS\r\n", 10);
            code = smtp_reply(u, -1);
            if (code != 220 || up_starttls(u, sh)) { say(fd, "421 the outgoing mail server refused TLS\r\n"); up_close(u); continue; }
            code = 220;
        }
        if (code != 220) { say(fd, "421 the outgoing mail server did not answer\r\n"); up_close(u); continue; }
        up_write(u, ehlo, strlen(ehlo));
        if (smtp_reply(u, -1) != 250) { say(fd, "421 EHLO refused\r\n"); up_close(u); continue; }
        unsigned char plain[600]; size_t ul = strlen(user), pl = strlen(pass);
        plain[0] = 0; memcpy(plain + 1, user, ul); plain[1 + ul] = 0; memcpy(plain + 2 + ul, pass, pl);
        char a64[900], req[1000];
        b64(a64, plain, 2 + ul + pl);
        snprintf(req, sizeof req, "AUTH PLAIN %s\r\n", a64);
        up_write(u, req, strlen(req));
        code = smtp_reply(u, -1);
        wb_log("[mail] smtp %s @ %s:%d: login %s\n", user, sh, sp, code == 235 ? "ok" : "refused");
        if (code != 235) { say(fd, "535 the mail server refused the password (app password needed?)\r\n"); up_close(u); continue; }
        up_write(u, line, strlen(line));			/* the MAIL FROM, then the rest as is */
        relay(c, u);
        up_close(u);
        return;
    }
}

/* the three listeners; returns the listening fd or -1 */
static int mail_listen(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
    sa.sin_len = sizeof sa;
#endif
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)port); parse_ipv4("127.0.0.1", &sa.sin_addr.s_addr);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 16) < 0) { close(s); return -1; }
    return s;
}
