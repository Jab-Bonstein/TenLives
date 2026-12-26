/* wb_ssl3.c -- WebBridge's HTTPS side for Internet Explorer 5 (included by webbridge.c).
 *
 * IE 5 for Mac speaks SSL 2 and SSL 3 only (MS Internet Library: SSL3ClientHello_Write, RC4/RC2/DES/3DES); every site
 * today needs TLS 1.2+, so typing an https:// address gave "Security Error: the server reply was invalid". The kernel
 * now sends IE's port-443 connections to 127.0.0.1:8443 (bsd/kern/uipc_syscalls.c) and remembers where they were going
 * (kern.cheetah_iessl). Here: an SSL 3.0 server (RSA key exchange; RC4-128 with MD5 or SHA, or 3DES-EDE-CBC-SHA)
 * terminates IE's connection with a certificate made on the spot for the site's name (the DNS service remembers which
 * name gave which address), signed by the Mac's own "TenLives WebBridge" authority, created on first use in
 * /Library/TenLives/webbridge-ca.* (IE trusts it once the person adds it from http://webbridge/ca). The decrypted
 * request then goes through handle() like any http:// request: WebBridge fetches the real page over modern TLS.
 * SSL 3 here only ever crosses the loopback interface inside this Mac. */

/* ---- small DER writer */
struct der { uint8_t *b; size_t n, cap; };
static void der_put(struct der *d, const void *p, size_t n)
{
    if (d->n + n > d->cap) { d->cap = (d->n + n) * 2 + 256; d->b = realloc(d->b, d->cap); }
    memcpy(d->b + d->n, p, n); d->n += n;
}
static void der_tlv(struct der *d, int tag, const void *p, size_t n)
{
    uint8_t h[6]; int k = 0;
    h[k++] = (uint8_t)tag;
    if (n < 128) h[k++] = (uint8_t)n;
    else if (n < 256) { h[k++] = 0x81; h[k++] = (uint8_t)n; }
    else if (n < 65536) { h[k++] = 0x82; h[k++] = (uint8_t)(n >> 8); h[k++] = (uint8_t)n; }
    else { h[k++] = 0x83; h[k++] = (uint8_t)(n >> 16); h[k++] = (uint8_t)(n >> 8); h[k++] = (uint8_t)n; }
    der_put(d, h, k); der_put(d, p, n);
}
static void der_wrap(struct der *out, int tag, struct der *in) { der_tlv(out, tag, in->b, in->n); free(in->b); in->b = 0; in->n = in->cap = 0; }
static void der_uint(struct der *d, const uint8_t *v, size_t n)
{
    while (n > 1 && !v[0]) { v++; n--; }
    uint8_t *t = malloc(n + 1); size_t k = 0;
    if (v[0] & 0x80) t[k++] = 0;
    memcpy(t + k, v, n); der_tlv(d, 0x02, t, n + k); free(t);
}
static const uint8_t OID_SHA1RSA[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x05 };
static const uint8_t OID_MD5RSA[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x04 };
static const unsigned char HASH_OID_MD5[] = { 8, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x02, 0x05 };	/* BearSSL hash_oid form */
static const uint8_t OID_RSA[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01 };
static const uint8_t OID_CN[] = { 0x55, 0x04, 0x03 }, OID_O[] = { 0x55, 0x04, 0x0a }, OID_BC[] = { 0x55, 0x1d, 0x13 };
static void der_alg(struct der *d, const uint8_t *oid, size_t n)
{
    struct der s = { 0 }; der_tlv(&s, 0x06, oid, n); der_tlv(&s, 0x05, "", 0); der_wrap(d, 0x30, &s);
}
static void der_name(struct der *d, const char *cn)
{
    struct der seq = { 0 };
    const char *o = "TenLives WebBridge";
    for (int k = 0; k < 2; k++) {
        struct der atv = { 0 }, set = { 0 };
        der_tlv(&atv, 0x06, k ? OID_CN : OID_O, 3);
        const char *v = k ? cn : o;
        int printable = 1;
        for (const char *p = v; *p; p++)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr(" '()+,-./:=?", *p))) printable = 0;
        der_tlv(&atv, printable ? 0x13 : 0x16, v, strlen(v));		/* PrintableString, else IA5String */
        der_wrap(&set, 0x30, &atv); der_wrap(&seq, 0x31, &set);
    }
    der_wrap(d, 0x30, &seq);
}

/* ---- keys: the authority's and the one key all site certificates share */
struct wb_key { br_rsa_private_key sk; br_rsa_public_key pk; uint8_t kp[BR_RSA_KBUF_PRIV_SIZE(1024)], kq[BR_RSA_KBUF_PUB_SIZE(1024)]; };
static br_hmac_drbg_context wb_rng;
static int wb_rng_ok;
static void rng_init(void)
{
    if (wb_rng_ok) return;
    uint8_t s[48]; memset(s, 0, sizeof s);
    int fd = open("/dev/random", O_RDONLY, 0);
    if (fd >= 0) { read(fd, s, 32); close(fd); }
    struct timeval tv; gettimeofday(&tv, 0); memcpy(s + 32, &tv, sizeof tv < 16 ? sizeof tv : 16);
    br_hmac_drbg_init(&wb_rng, &br_sha256_vtable, s, sizeof s);
    wb_rng_ok = 1;
}
static void rnd(void *p, size_t n) {
    rng_init();
    /* every connection is a forked copy: stir in who and when, or all of them draw the same numbers */
    static int pid; if (pid != getpid()) { struct { struct timeval t; int p; } w; memset(&w, 0, sizeof w); pid = w.p = getpid(); gettimeofday(&w.t, 0); br_hmac_drbg_update(&wb_rng, &w, sizeof w); }
    br_hmac_drbg_generate(&wb_rng, p, n);
}

/* key file: n, e, p, q, dp, dq, iq as {u16 length, bytes} */
static int key_save(const char *path, struct wb_key *k)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    const uint8_t *f[7] = { k->pk.n, k->pk.e, k->sk.p, k->sk.q, k->sk.dp, k->sk.dq, k->sk.iq };
    size_t l[7] = { k->pk.nlen, k->pk.elen, k->sk.plen, k->sk.qlen, k->sk.dplen, k->sk.dqlen, k->sk.iqlen };
    for (int i = 0; i < 7; i++) { uint8_t h[2] = { (uint8_t)(l[i] >> 8), (uint8_t)l[i] }; write(fd, h, 2); write(fd, f[i], l[i]); }
    close(fd);
    return 0;
}
static int key_load(const char *path, struct wb_key *k)
{
    static uint8_t buf[2048]; int fd = open(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    long n = read(fd, buf, sizeof buf); close(fd);
    if (n <= 0) return -1;
    uint8_t *f[7]; size_t l[7]; long o = 0;
    for (int i = 0; i < 7; i++) {
        if (o + 2 > n) return -1;
        l[i] = buf[o] << 8 | buf[o + 1]; o += 2;
        if (o + (long)l[i] > n) return -1;
        f[i] = buf + o; o += l[i];
    }
    /* copy into the key's own buffers */
    uint8_t *q = k->kp; size_t used = 0;
    uint8_t **dst[5] = { &k->sk.p, &k->sk.q, &k->sk.dp, &k->sk.dq, &k->sk.iq };
    size_t *dl[5] = { &k->sk.plen, &k->sk.qlen, &k->sk.dplen, &k->sk.dqlen, &k->sk.iqlen };
    for (int i = 0; i < 5; i++) {
        if (used + l[2 + i] > sizeof k->kp) return -1;
        memcpy(q + used, f[2 + i], l[2 + i]); *dst[i] = q + used; *dl[i] = l[2 + i]; used += l[2 + i];
    }
    if (l[0] + l[1] > sizeof k->kq) return -1;
    memcpy(k->kq, f[0], l[0]); memcpy(k->kq + l[0], f[1], l[1]);
    k->pk.n = k->kq; k->pk.nlen = l[0]; k->pk.e = k->kq + l[0]; k->pk.elen = l[1];
    k->sk.n_bitlen = 1024;
    return 0;
}
static int key_get(const char *path, struct wb_key *k)
{
    if (!key_load(path, k)) return 0;
    rng_init();
    const br_prng_class *r = wb_rng.vtable; const br_prng_class **rp = &wb_rng.vtable; (void)r;
    if (!br_rsa_i31_keygen(rp, &k->sk, k->kp, &k->pk, k->kq, 1024, 65537)) return -1;
    key_save(path, k);
    wb_log("[ssl] made a new key %s\n", path);
    return 0;
}

/* certificate for `cn`, signed by `ca` (issuer name `issuer`); is_ca: the authority's own (self-signed) */
static int make_cert(const char *cn, const char *issuer, struct wb_key *subj, struct wb_key *ca, int is_ca, struct der *out)
{
    struct der tbs = { 0 }, t = { 0 };
    /* Dec 21: IE 5 said "The identity certificate is invalid" (issuer, name and dates were fine): site certificates
     * are now made the way 2001 servers' were -- version 1 (no version field), signed MD5 with RSA. The authority
     * keeps v3 + SHA-1 (it is in IE's list that way). */
    if (is_ca) { uint8_t v2 = 2; struct der ver = { 0 }; der_uint(&ver, &v2, 1); der_wrap(&tbs, 0xa0, &ver); }
    uint8_t serial[8]; br_sha1_context sc; uint8_t h[20];
    br_sha1_init(&sc); br_sha1_update(&sc, cn, strlen(cn)); br_sha1_update(&sc, subj->pk.n, subj->pk.nlen); br_sha1_out(&sc, h);
    memcpy(serial, h, 8); serial[0] &= 0x7f; if (!serial[0]) serial[0] = 1;
    der_uint(&tbs, serial, 8);
    der_alg(&tbs, is_ca ? OID_SHA1RSA : OID_MD5RSA, 9);
    der_name(&tbs, issuer);
    { struct der val = { 0 }; der_tlv(&val, 0x17, "010101000000Z", 13); der_tlv(&val, 0x17, "371231235959Z", 13);	/* not 2049: past 2040 the Mac OS clock (seconds since 1904, 32 bits) wraps and IE 5 sees it as long expired */ der_wrap(&tbs, 0x30, &val); }
    der_name(&tbs, cn);
    {
        struct der rsa = { 0 }, spki = { 0 };
        der_uint(&rsa, subj->pk.n, subj->pk.nlen); der_uint(&rsa, subj->pk.e, subj->pk.elen);
        struct der rs = { 0 }; der_wrap(&rs, 0x30, &rsa);
        uint8_t *bs = malloc(rs.n + 1); bs[0] = 0; memcpy(bs + 1, rs.b, rs.n);
        der_alg(&spki, OID_RSA, sizeof OID_RSA); der_tlv(&spki, 0x03, bs, rs.n + 1); free(bs); free(rs.b);
        der_wrap(&tbs, 0x30, &spki);
    }
    if (is_ca) {	/* basicConstraints: CA */
        struct der bc = { 0 }, ext = { 0 }, exts = { 0 }, inner = { 0 };
        der_tlv(&inner, 0x01, "\xff", 1); der_wrap(&bc, 0x30, &inner);
        der_tlv(&ext, 0x06, OID_BC, 3); der_tlv(&ext, 0x01, "\xff", 1); der_tlv(&ext, 0x04, bc.b, bc.n); free(bc.b);
        der_wrap(&exts, 0x30, &ext);
        struct der e2 = { 0 }; der_wrap(&e2, 0x30, &exts);
        der_wrap(&tbs, 0xa3, &e2);
    }
    der_wrap(&t, 0x30, &tbs);					/* t = TBSCertificate */
    uint8_t sig[128];
    if (is_ca) {
        br_sha1_init(&sc); br_sha1_update(&sc, t.b, t.n); br_sha1_out(&sc, h);
        if (!br_rsa_i31_pkcs1_sign(BR_HASH_OID_SHA1, h, 20, &ca->sk, sig)) { free(t.b); return -1; }
    } else {
        br_md5_context mc; br_md5_init(&mc); br_md5_update(&mc, t.b, t.n); br_md5_out(&mc, h);
        if (!br_rsa_i31_pkcs1_sign(HASH_OID_MD5, h, 16, &ca->sk, sig)) { free(t.b); return -1; }
    }
    struct der cert = { 0 };
    der_put(&cert, t.b, t.n); free(t.b);
    der_alg(&cert, is_ca ? OID_SHA1RSA : OID_MD5RSA, 9);
    uint8_t bs[129]; bs[0] = 0; memcpy(bs + 1, sig, 128); der_tlv(&cert, 0x03, bs, 129);
    memset(out, 0, sizeof *out);
    der_wrap(out, 0x30, &cert);
    return 0;
}

#define CA_NAME "TenLives WebBridge Authority"
static const char *key_dir = TL_DIR;			/* --ca-cert: another folder (the installer, on the building Mac) */
static struct wb_key ca_key, site_key;
static struct der ca_cert;
static int ssl_ready(void)
{
    static int ok = -1;
    if (ok >= 0) return ok;
    ok = 0;
    char kp[600];
    snprintf(kp, sizeof kp, "%s/webbridge-ca.key", key_dir);
    if (key_get(kp, &ca_key)) { wb_log("[ssl] no keys\n"); return 0; }
    snprintf(kp, sizeof kp, "%s/webbridge-site.key", key_dir);
    if (key_get(kp, &site_key)) { wb_log("[ssl] no keys\n"); return 0; }
    if (make_cert(CA_NAME, CA_NAME, &ca_key, &ca_key, 1, &ca_cert)) { wb_log("[ssl] could not make the authority certificate\n"); return 0; }
    ok = 1;
    return 1;
}
/* http://webbridge/ca: the authority's certificate, which IE offers to add to its trusted authorities */
static void send_ca(int c)
{
    if (!ssl_ready()) { send_page(c, 500, "Certificate unavailable", "<p>WebBridge could not create its certificate.</p>"); return; }
    char h[256];
    int n = snprintf(h, sizeof h, "HTTP/1.0 200 OK\r\nContent-Type: application/x-x509-ca-cert\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n", (unsigned long)ca_cert.n);
    fd_write_all(c, h, n); fd_write_all(c, ca_cert.b, ca_cert.n);
}

/* which site name the DNS service saw for this address (/var/tmp/webbridge-hosts: "a.b.c.d name" lines) */
#define HOSTS_FILE "/var/tmp/webbridge-hosts"
static void hosts_remember(const uint8_t *resp, long n)
{
    if (n < 12) return;
    int qd = resp[4] << 8 | resp[5], an = resp[6] << 8 | resp[7];
    if (qd != 1 || !an) return;
    char name[256]; int nl = 0, o = 12;
    while (o < n && resp[o] && nl < 250) {			/* the question's name, dotted */
        int l = resp[o++];
        if (l & 0xC0 || o + l > n) return;
        if (nl) name[nl++] = '.';
        for (int i = 0; i < l && nl < 250; i++) { char ch = (char)resp[o + i]; name[nl++] = (ch >= 'A' && ch <= 'Z') ? ch + 32 : ch; }
        o += l;
    }
    name[nl] = 0; o += 5;
    char line[600]; int ll = 0;
    for (int k = 0; k < an && o < n; k++) {
        o = dns_skip_name(resp, (int)n, o);
        if (o < 0 || o + 10 > n) break;
        int type = resp[o] << 8 | resp[o + 1], rdl = resp[o + 8] << 8 | resp[o + 9];
        o += 10;
        if (type == 1 && rdl == 4 && o + 4 <= n && ll < 400)
            ll += snprintf(line + ll, sizeof line - ll, "%d.%d.%d.%d %s\n", resp[o], resp[o + 1], resp[o + 2], resp[o + 3], name);
        o += rdl;
    }
    if (!ll) return;
    int fd = open(HOSTS_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    if (lseek(fd, 0, 2) > 200000) { close(fd); unlink(HOSTS_FILE); fd = open(HOSTS_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644); if (fd < 0) return; }
    write(fd, line, ll); close(fd);
}
static int hosts_lookup(uint32_t ip, char *name, int max)	/* the newest name for this address */
{
    const uint8_t *a = (const uint8_t *)&ip;
    char key[20]; int kl = snprintf(key, sizeof key, "%d.%d.%d.%d ", a[0], a[1], a[2], a[3]);
    int fd = open(HOSTS_FILE, O_RDONLY, 0);
    if (fd < 0) return -1;
    static char b[200001]; long n = read(fd, b, sizeof b - 1); close(fd);
    if (n <= 0) return -1;
    b[n] = 0;
    int found = -1;
    for (char *l = b; l && *l; ) {
        char *e = strchr(l, '\n');
        if (!strncmp(l, key, kl)) {
            int k = 0; char *p = l + kl;
            while (*p && *p != '\n' && k < max - 1) name[k++] = *p++;
            name[k] = 0; found = 0;
        }
        l = e ? e + 1 : 0;
    }
    return found;
}

/* ---- SSL 3.0 record layer */
enum { CS_RC4_MD5 = 4, CS_RC4_SHA = 5, CS_3DES_SHA = 10 };
static void rc4_init(uint8_t *S, int *ij, const uint8_t *k, int kl)
{
    for (int i = 0; i < 256; i++) S[i] = (uint8_t)i;
    for (int i = 0, j = 0; i < 256; i++) { j = (j + S[i] + k[i % kl]) & 255; uint8_t t = S[i]; S[i] = S[j]; S[j] = t; }
    ij[0] = ij[1] = 0;
}
static void rc4_run(uint8_t *S, int *ij, uint8_t *d, size_t n)
{
    int i = ij[0], j = ij[1];
    for (size_t x = 0; x < n; x++) { i = (i + 1) & 255; j = (j + S[i]) & 255; uint8_t t = S[i]; S[i] = S[j]; S[j] = t; d[x] ^= S[(S[i] + S[j]) & 255]; }
    ij[0] = i; ij[1] = j;
}
struct dir {		/* one direction of the connection */
    int on, cs; uint64_t seq;
    uint8_t mac[20]; int maclen;
    uint8_t S[256]; int ij[2];			/* RC4 */
    br_des_ct_cbcenc_keys de; br_des_ct_cbcdec_keys dd; uint8_t iv[8];
};
struct ssl3 { int fd; struct dir rd, wr; br_md5_context hm; br_sha1_context hs; uint8_t master[48], cr[32], sr[32]; };

static int read_n(int fd, uint8_t *b, size_t n)
{
    size_t got = 0;
    while (got < n) { if (wait_fd(fd, 0, 30)) return -1; long r = read(fd, b + got, n - got); if (r <= 0) return -1; got += r; }
    return 0;
}
static void ssl3_mac(struct dir *d, int type, const uint8_t *data, size_t n, uint8_t *out)
{
    uint8_t pad[48], hdr[11], inner[20];
    for (int i = 0; i < 8; i++) hdr[i] = (uint8_t)(d->seq >> (56 - 8 * i));
    hdr[8] = (uint8_t)type; hdr[9] = (uint8_t)(n >> 8); hdr[10] = (uint8_t)n;
    if (d->maclen == 16) {
        br_md5_context c;
        memset(pad, 0x36, 48); br_md5_init(&c); br_md5_update(&c, d->mac, 16); br_md5_update(&c, pad, 48); br_md5_update(&c, hdr, 11); br_md5_update(&c, data, n); br_md5_out(&c, inner);
        memset(pad, 0x5c, 48); br_md5_init(&c); br_md5_update(&c, d->mac, 16); br_md5_update(&c, pad, 48); br_md5_update(&c, inner, 16); br_md5_out(&c, out);
    } else {
        br_sha1_context c;
        memset(pad, 0x36, 40); br_sha1_init(&c); br_sha1_update(&c, d->mac, 20); br_sha1_update(&c, pad, 40); br_sha1_update(&c, hdr, 11); br_sha1_update(&c, data, n); br_sha1_out(&c, inner);
        memset(pad, 0x5c, 40); br_sha1_init(&c); br_sha1_update(&c, d->mac, 20); br_sha1_update(&c, pad, 40); br_sha1_update(&c, inner, 20); br_sha1_out(&c, out);
    }
}
static int ssl3_send(struct ssl3 *s, int type, const uint8_t *data, size_t n)
{
    static uint8_t rec[16384 + 64 + 5];
    while (n > 0 || type != 23) {
        size_t chunk = n > 16384 ? 16384 : n;
        size_t len = chunk;
        memcpy(rec + 5, data, chunk);
        if (s->wr.on) {
            ssl3_mac(&s->wr, type, data, chunk, rec + 5 + chunk); len += s->wr.maclen;
            if (s->wr.cs == CS_3DES_SHA) {
                int pl = 8 - (int)((len + 1) % 8); if (pl == 8) pl = 0;
                for (int i = 0; i <= pl; i++) rec[5 + len + i] = (uint8_t)pl;
                len += pl + 1;
                br_des_ct_cbcenc_run(&s->wr.de, s->wr.iv, rec + 5, len);
            } else rc4_run(s->wr.S, s->wr.ij, rec + 5, len);
            s->wr.seq++;
        }
        rec[0] = (uint8_t)type; rec[1] = 3; rec[2] = 0; rec[3] = (uint8_t)(len >> 8); rec[4] = (uint8_t)len;
        if (fd_write_all(s->fd, rec, len + 5)) return -1;
        data += chunk; n -= chunk;
        if (type != 23 || n == 0) break;
    }
    return 0;
}
/* next record: returns its type, content in buf (decrypted, checked), length in *n; -1 on error */
static int ssl3_recv(struct ssl3 *s, uint8_t *buf, size_t *n)
{
    uint8_t h[5];
    if (read_n(s->fd, h, 5)) return -1;
    size_t len = h[3] << 8 | h[4];
    if (h[1] != 3 || len > 16384 + 2048) return -1;
    if (read_n(s->fd, buf, len)) return -1;
    if (s->rd.on) {
        if (s->rd.cs == CS_3DES_SHA) {
            if (len % 8 || len < 8 + 20) return -1;
            br_des_ct_cbcdec_run(&s->rd.dd, s->rd.iv, buf, len);
            size_t pl = buf[len - 1] + 1;
            if (pl > 8 || pl + 20 > len) return -1;
            len -= pl;
        } else rc4_run(s->rd.S, s->rd.ij, buf, len);
        if (len < (size_t)s->rd.maclen) return -1;
        len -= s->rd.maclen;
        uint8_t m[20]; ssl3_mac(&s->rd, h[0], buf, len, m);
        if (memcmp(m, buf + len, s->rd.maclen)) { wb_log("[ssl] bad record MAC from IE\n"); return -1; }
        s->rd.seq++;
    }
    *n = len;
    return h[0];
}
static void hs_add(struct ssl3 *s, const uint8_t *p, size_t n) { br_md5_update(&s->hm, p, n); br_sha1_update(&s->hs, p, n); }
static void ssl3_finished(struct ssl3 *s, const char *sender, uint8_t out[36])
{
    br_md5_context m = s->hm; br_sha1_context h = s->hs; uint8_t pad[48], in[20];
    memset(pad, 0x36, 48);
    br_md5_update(&m, sender, 4); br_md5_update(&m, s->master, 48); br_md5_update(&m, pad, 48); br_md5_out(&m, in);
    br_md5_init(&m); memset(pad, 0x5c, 48); br_md5_update(&m, s->master, 48); br_md5_update(&m, pad, 48); br_md5_update(&m, in, 16); br_md5_out(&m, out);
    memset(pad, 0x36, 40);
    br_sha1_update(&h, sender, 4); br_sha1_update(&h, s->master, 48); br_sha1_update(&h, pad, 40); br_sha1_out(&h, in);
    br_sha1_init(&h); memset(pad, 0x5c, 40); br_sha1_update(&h, s->master, 48); br_sha1_update(&h, pad, 40); br_sha1_update(&h, in, 20); br_sha1_out(&h, out + 16);
}
/* SSL 3 key derivation: MD5(secret + SHA(label + secret + r1 + r2)) blocks */
static void ssl3_prf(const uint8_t *secret, size_t sl, const uint8_t *r1, const uint8_t *r2, uint8_t *out, size_t n)
{
    for (int i = 0; n > 0; i++) {
        uint8_t lab[16], sh[20], md[16];
        for (int k = 0; k <= i; k++) lab[k] = (uint8_t)('A' + i);
        br_sha1_context c; br_sha1_init(&c); br_sha1_update(&c, lab, i + 1); br_sha1_update(&c, secret, sl);
        br_sha1_update(&c, r1, 32); br_sha1_update(&c, r2, 32); br_sha1_out(&c, sh);
        br_md5_context m; br_md5_init(&m); br_md5_update(&m, secret, sl); br_md5_update(&m, sh, 20); br_md5_out(&m, md);
        size_t t = n < 16 ? n : 16; memcpy(out, md, t); out += t; n -= t;
    }
}
static void put24(uint8_t *p, size_t v) { p[0] = (uint8_t)(v >> 16); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)v; }

/* the handshake with IE; 0 = ready for data */
static int ssl3_accept(struct ssl3 *s, const char *site)
{
    static uint8_t buf[20000];
    br_md5_init(&s->hm); br_sha1_init(&s->hs);
    /* ClientHello: SSL 3 record, or the SSL 2 compatible form (old clients start that way) */
    uint8_t h[5];
    if (read_n(s->fd, h, 2)) return -1;
    int cs = 0;
    if (h[0] & 0x80) {
        size_t len = (h[0] & 0x7f) << 8 | h[1];
        if (len < 9 || len > sizeof buf || read_n(s->fd, buf, len)) return -1;
        if (buf[0] != 1) return -1;
        int csl = buf[3] << 8 | buf[4], sidl = buf[5] << 8 | buf[6], chl = buf[7] << 8 | buf[8];
        wb_log("[ssl] IE hello (SSL 2 form): version %d.%d, %d ciphers\n", buf[1], buf[2], csl / 3);
        if ((size_t)(9 + csl + sidl + chl) > len || chl > 32 || chl < 16) return -1;
        const uint8_t *c = buf + 9;
        int have4 = 0, have5 = 0, have10 = 0;
        for (int i = 0; i + 2 < csl; i += 3) if (!c[i] && !c[i + 1]) { if (c[i + 2] == 4) have4 = 1; if (c[i + 2] == 5) have5 = 1; if (c[i + 2] == 10) have10 = 1; }
        cs = have10 ? CS_3DES_SHA : have5 ? CS_RC4_SHA : have4 ? CS_RC4_MD5 : 0;
        memset(s->cr, 0, 32); memcpy(s->cr + 32 - chl, buf + 9 + csl + sidl, chl);
        hs_add(s, buf, len);
    } else {
        if (read_n(s->fd, h + 2, 3)) return -1;
        size_t len = h[3] << 8 | h[4];
        if (h[0] != 22 || len < 4 || len > sizeof buf || read_n(s->fd, buf, len)) return -1;
        size_t ml = buf[1] << 16 | buf[2] << 8 | buf[3];
        if (buf[0] != 1 || ml + 4 > len || ml < 38) return -1;
        const uint8_t *m = buf + 4;
        wb_log("[ssl] IE hello: version %d.%d\n", m[0], m[1]);
        memcpy(s->cr, m + 2, 32);
        size_t o = 34 + 1 + m[34];
        if (o + 2 > ml) return -1;
        int csl = m[o] << 8 | m[o + 1]; o += 2;
        int have4 = 0, have5 = 0, have10 = 0;
        for (int i = 0; i + 1 < csl && o + i + 1 < ml; i += 2) if (!m[o + i]) { if (m[o + i + 1] == 4) have4 = 1; if (m[o + i + 1] == 5) have5 = 1; if (m[o + i + 1] == 10) have10 = 1; }
        cs = have10 ? CS_3DES_SHA : have5 ? CS_RC4_SHA : have4 ? CS_RC4_MD5 : 0;
        hs_add(s, buf, ml + 4);
    }
    if (!cs) { wb_log("[ssl] IE offered no cipher WebBridge has\n"); return -1; }
    /* ServerHello, Certificate (site + authority), ServerHelloDone */
    struct der leaf = { 0 };
    if (make_cert(site, CA_NAME, &site_key, &ca_key, 0, &leaf)) return -1;
    size_t o = 0;
    uint8_t *f = buf;
    rnd(s->sr, 32); { struct timeval tv; gettimeofday(&tv, 0); s->sr[0] = (uint8_t)(tv.tv_sec >> 24); s->sr[1] = (uint8_t)(tv.tv_sec >> 16); s->sr[2] = (uint8_t)(tv.tv_sec >> 8); s->sr[3] = (uint8_t)tv.tv_sec; }
    /* Dec 23: a session number, a new one each time, as real servers sent. With none, IE took "none" of the last connection and "none" of this one for
     * the same session and tried to decrypt our certificate: "Security failure. Data decryption error." on every connection after the first good one. */
    f[o++] = 2; put24(f + o, 38 + 32); o += 3; f[o++] = 3; f[o++] = 0; memcpy(f + o, s->sr, 32); o += 32; f[o++] = 32; rnd(f + o, 32); o += 32; f[o++] = 0; f[o++] = (uint8_t)cs; f[o++] = 0;
    size_t certs = 3 + leaf.n;			/* the site's certificate only: IE has the authority (as real servers did) */
    f[o++] = 11; put24(f + o, certs + 3); o += 3; put24(f + o, certs); o += 3;
    put24(f + o, leaf.n); o += 3; memcpy(f + o, leaf.b, leaf.n); o += leaf.n;
    f[o++] = 14; put24(f + o, 0); o += 3;
    free(leaf.b);
    hs_add(s, f, o);
    if (ssl3_send(s, 22, f, o)) return -1;
    /* ClientKeyExchange */
    size_t n;
    int t = ssl3_recv(s, buf, &n);
    if (t != 22 || n < 4 || buf[0] != 16) { wb_log("[ssl] expected the key exchange, got record %d\n", t); return -1; }
    size_t kl = buf[1] << 16 | buf[2] << 8 | buf[3];
    if (kl + 4 > n) return -1;
    hs_add(s, buf, kl + 4);
    uint8_t *ek = buf + 4; size_t el = kl;
    if (el == 130 && (ek[0] << 8 | ek[1]) == 128) { ek += 2; el -= 2; }		/* some clients add a TLS-style length */
    uint8_t pms[128]; memcpy(pms, ek, el < 128 ? el : 128);
    uint32_t ok = el == 128 ? br_rsa_ssl_decrypt(br_rsa_i31_private, &site_key.sk, pms, 128) : 0;
    if (!ok) { rnd(pms, 48); wb_log("[ssl] key exchange did not decrypt\n"); }
    ssl3_prf(pms, 48, s->cr, s->sr, s->master, 48);
    memset(pms, 0, sizeof pms);
    uint8_t kb[104];
    int ml = cs == CS_RC4_MD5 ? 16 : 20, keyl = cs == CS_3DES_SHA ? 24 : 16, ivl = cs == CS_3DES_SHA ? 8 : 0;
    ssl3_prf(s->master, 48, s->sr, s->cr, kb, 2 * (ml + keyl + ivl));
    const uint8_t *p = kb;
    struct dir *cl = &s->rd, *sv = &s->wr;
    memcpy(cl->mac, p, ml); p += ml; memcpy(sv->mac, p, ml); p += ml;
    cl->maclen = sv->maclen = ml; cl->cs = sv->cs = cs;
    if (cs == CS_3DES_SHA) {
        br_des_ct_cbcdec_init(&cl->dd, p, 24); p += 24; br_des_ct_cbcenc_init(&sv->de, p, 24); p += 24;
        memcpy(cl->iv, p, 8); p += 8; memcpy(sv->iv, p, 8);
    } else { rc4_init(cl->S, cl->ij, p, 16); p += 16; rc4_init(sv->S, sv->ij, p, 16); }
    /* ChangeCipherSpec, then IE's Finished */
    t = ssl3_recv(s, buf, &n);
    if (t != 20) { wb_log("[ssl] expected ChangeCipherSpec, got %d\n", t); return -1; }
    cl->on = 1; cl->seq = 0;
    uint8_t want[36]; ssl3_finished(s, "CLNT", want);
    t = ssl3_recv(s, buf, &n);
    if (t != 22 || n != 40 || buf[0] != 20 || memcmp(buf + 4, want, 36)) { wb_log("[ssl] IE's Finished did not check out (record %d, %u bytes)\n", t, (unsigned)n); return -1; }
    hs_add(s, buf, 40);
    /* ours */
    uint8_t ccs = 1;
    if (ssl3_send(s, 20, &ccs, 1)) return -1;
    sv->on = 1; sv->seq = 0;
    uint8_t fin[40]; fin[0] = 20; put24(fin + 1, 36); ssl3_finished(s, "SRVR", fin + 4);
    if (ssl3_send(s, 22, fin, 40)) return -1;
    wb_log("[ssl] secure connection with IE for %s (%s)\n", site, cs == CS_3DES_SHA ? "3DES" : cs == CS_RC4_SHA ? "RC4-SHA" : "RC4-MD5");
    return 0;
}

/* one HTTPS connection from IE: decrypt, hand the request to handle() through a socket pair, encrypt the answer */
static void ssl_client(int c, const char *forced_site)
{
    if (!ssl_ready()) { close(c); return; }
    char site[256] = "";
    if (forced_site) snprintf(site, sizeof site, "%s", forced_site);
#ifdef CHEETAH
    else {
        struct sockaddr_in pa; socklen_t pl = sizeof pa; memset(&pa, 0, sizeof pa);
        if (getpeername(c, (struct sockaddr *)&pa, &pl) == 0) {
            int mib[2] = { 1, 69 }, lp = pa.sin_port, out[2]; size_t ol = sizeof out;
            if (sysctl(mib, 2, out, &ol, &lp, sizeof lp) == 0) {
                uint32_t ip = (uint32_t)out[0];
                if (hosts_lookup(ip, site, sizeof site)) { const uint8_t *a = (const uint8_t *)&ip; snprintf(site, sizeof site, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]); }
            }
        }
    }
#endif
    if (!site[0]) snprintf(site, sizeof site, "webbridge");
    struct ssl3 *s = calloc(1, sizeof *s);
    s->fd = c;
    if (ssl3_accept(s, site)) { close(c); return; }
    /* Dec 21: on to the main process like any http:// request, so its open connections and cache serve HTTPS too */
    uint32_t lo; parse_ipv4("127.0.0.1", &lo); int sp[2]; sp[0] = tcp_connect(lo, main_port); if (sp[0] < 0) { close(c); return; }
    static uint8_t buf[16384 + 2048];
    for (;;) {
        fd_set rs; FD_ZERO(&rs); FD_SET(c, &rs); FD_SET(sp[0], &rs);
        struct timeval tv = { 120, 0 };
        if (select((c > sp[0] ? c : sp[0]) + 1, &rs, 0, 0, &tv) <= 0) break;
        if (FD_ISSET(c, &rs)) {
            size_t n; int t = ssl3_recv(s, buf, &n);
            if (t < 0 || t == 21) break;
            if (t == 23 && n && fd_write_all(sp[0], buf, n)) break;
        }
        if (FD_ISSET(sp[0], &rs)) {
            long n = read(sp[0], buf, 16384);
            if (n <= 0) { uint8_t a[2] = { 1, 0 }; ssl3_send(s, 21, a, 2); break; }	/* close_notify */
            if (ssl3_send(s, 23, buf, (size_t)n)) break;
        }
    }
    close(sp[0]); close(c);
    while (wait4(-1, 0, WNOHANG, 0) > 0) {}
}

/* webbridge --ca-cert <key folder> <out.der>: the authority certificate for that folder's keys (made there if missing);
 * tools/iecerts/ie_add_ca.py adds it to Internet Explorer's built-in list of trusted authorities */
static int ca_cert_tool(const char *dir, const char *out)
{
    key_dir = dir;
    if (!ssl_ready()) return 1;
    int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return 1;
    write(fd, ca_cert.b, ca_cert.n); close(fd);
    return 0;
}
