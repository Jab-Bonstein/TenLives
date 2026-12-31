/* wb_update.c -- TenLives updates for Cheetah, inside WebBridge (included by webbridge.c, Dec 20).
 *
 *   check     every 6 hours (first 2 minutes after boot) WebBridge fetches a small signed text manifest over HTTPS
 *             and writes /Library/TenLives/update-status, which the menu-bar clock shows ("Update 1.1 available").
 *   page      http://webbridge/update in Internet Explorer: what's new, Install, Check Now.
 *   install   downloads the release's files, checks each SHA-256, stages them in /Library/TenLives/Staged.
 *   apply     at the next startup (StartupItem TenLivesUpdate: webbridge --apply-update, before everything else) the
 *             staged files replace the old ones; the previous kernel stays as the boot menu's "last good kernel".
 *
 * Only TenLives' own files are delivered this way (kernel, WebBridge, fatput, wifijoin): anything that contains
 * translated Apple code is rebuilt from the user's own disc by the TenLives app on their Mac ("rebuild" lines).
 *
 * Manifest (text, UTF-8, signed: ECDSA P-256 over SHA-256 of the exact bytes, DER signature in <manifest>.sig):
 *   tenlives-update 1
 *   latest 1.1
 *   title 1.1 Modern Mail
 *   note 1.1 Mail works with Gmail, iCloud and Outlook again.
 *   file 1.1 kernel <sha256 hex> <bytes> https://host/path
 *   rebuild 1.1 <why: shown to the user>
 * The public key is below; the private key never leaves the signing Mac (tools/release/sign_manifest.sh). */

#include <sys/stat.h>
#include <sys/mount.h>

#ifndef TL_DIR
#define TL_DIR "/Library/TenLives"
#endif
#ifndef TL_ROOT
#define TL_ROOT ""			/* tests: install under a scratch folder */
#endif
static const unsigned char tl_pub[65] = {
    0x04,0x4d,0x66,0x26,0xea,0x28,0x91,0x47,0x29,0x9e,0x45,0xc7,0x88,0xbc,0xde,0xb8,0x77,0x07,0xf1,0x7b,0x08,0xa6,
    0x36,0x00,0x88,0xba,0xc2,0xc4,0x1a,0x9e,0x21,0x6e,0xca,0xdc,0x1b,0x91,0x91,0x63,0xf6,0x3a,0x44,0x4f,0x1a,0x22,
    0xe3,0xfe,0x2a,0x2e,0xd0,0xd4,0xb1,0xe3,0xbf,0x76,0xea,0xd9,0x90,0x47,0x33,0xef,0xc0,0xa9,0x4e,0xa2,0x88 };
static char tl_host[128] = "raw.githubusercontent.com", tl_path[256] = "/Jab-Bonstein/TenLives/main/updates/cheetah-1.txt";

/* components that may be replaced, and where they live */
static const struct { const char *name, *path; int mode; } tl_parts[] = {
    { "kernel", 0, 0644 },					/* EFI partition: cheetah/mach_kernel (fatput) */
    { "webbridge", TL_ROOT "/usr/libexec/webbridge", 0755 },
    { "fatput", TL_ROOT "/usr/libexec/tenlives-fatput", 0755 },
    { "wifijoin", TL_ROOT "/usr/bin/wifijoin", 04755 },
};

static int tl_file(const char *p, buf_t *out) {
    int fd = open(p, O_RDONLY, 0); char b[4096]; long n;
    if (fd < 0) return -1;
    while ((n = read(fd, b, sizeof b)) > 0) buf_add(out, b, (size_t)n);
    close(fd); return 0;
}

/* the next space-separated word of *p into out ("" at the end); *p moves past it */
static void tl_word(const char **p, char *out, size_t n) {
    const char *s = *p; size_t k = 0;
    while (*s == ' ' || *s == '\t') s++;
    while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') { if (k + 1 < n) out[k++] = *s; s++; }
    out[k] = 0; *p = s;
}
static unsigned long tl_num(const char *s) { unsigned long v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (unsigned long)(*s++ - '0'); return v; }

static void tl_conf(void) {				/* /Library/TenLives/update.conf: "host x" / "path y" (testing) */
    buf_t b = {0};
    if (tl_file(TL_DIR "/update.conf", &b)) return;
    buf_add(&b, "", 1);
    for (const char *l = b.p; *l; ) {
        const char *e = strchr(l, '\n'); size_t n = e ? (size_t)(e - l) : strlen(l);
        while (n && (l[n - 1] == '\r' || l[n - 1] == ' ')) n--;
        if (n > 5 && !strncmp(l, "host ", 5)) snprintf(tl_host, sizeof tl_host, "%.*s", (int)(n - 5), l + 5);
        if (n > 5 && !strncmp(l, "path ", 5)) snprintf(tl_path, sizeof tl_path, "%.*s", (int)(n - 5), l + 5);
        l = e ? e + 1 : l + strlen(l);
    }
    free(b.p);
}
static int tl_put(const char *p, const void *d, size_t n, int mode) {	/* write p.new, fsync, rename */
    char t[600]; snprintf(t, sizeof t, "%s.new", p);
    int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    int ok = fd_write_all(fd, d, n) == 0 && fsync(fd) == 0;
    close(fd);
    if (!ok || rename(t, p)) { unlink(t); return -1; }
    chmod(p, mode);
    return 0;
}
static void tl_status(const char *s) { mkdir(TL_DIR, 0755); tl_put(TL_DIR "/update-status", s, strlen(s), 0644); }

/* "1.0.2" vs "1.1": <0, 0, >0 */
static int tl_vcmp(const char *a, const char *b) {
    while (*a || *b) {
        unsigned long x = tl_num(a), y = tl_num(b);
        while (*a >= '0' && *a <= '9') a++; while (*b >= '0' && *b <= '9') b++;
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++; else if (*a) return 0;
        if (*b == '.') b++; else if (*b) return 0;
    }
    return 0;
}
static void tl_current(char *v, size_t n) {
    buf_t b = {0}; snprintf(v, n, "1.0");
    if (!tl_file(TL_DIR "/version", &b) && b.n) {
        size_t k = 0; while (k < b.n && k + 1 < n && b.p[k] > ' ') { v[k] = b.p[k]; k++; } v[k] = 0;
    }
    free(b.p);
}

/* HTTPS GET, following up to 4 redirects (GitHub release files move to another host). Body only. */
static int tl_get(const char *host0, const char *path0, buf_t *out, size_t max) {
    char host[256], path[2048]; snprintf(host, sizeof host, "%s", host0); snprintf(path, sizeof path, "%s", path0);
#ifdef TL_TEST
    if (!strcmp(host0, "test.local")) { int r = tl_file(path0, out); return r ? -1 : (out->n > max ? -1 : 0); }	/* host tests */
#endif
    for (int hop = 0; hop < 5; hop++) {
        up_t *u = calloc(1, sizeof *u); if (!u) return -1;
        if (up_open(u, host, 443, 1)) { free(u); return -2; }
        char rq[2600];
        snprintf(rq, sizeof rq, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: TenLives-Update/1\r\nAccept-Encoding: identity\r\n"
                 "Connection: close\r\n\r\n", path, host);
        buf_t r = {0}; char b[8192]; long n;
        if (up_write(u, rq, strlen(rq))) { up_close(u); free(u); return -1; }
        while ((n = up_read(u, b, sizeof b)) > 0) { if (r.n + (size_t)n > max + 16384) break; buf_add(&r, b, (size_t)n); }
        up_close(u); free(u);
        const char *he = r.n ? ci_find(r.p, r.n, "\r\n\r\n") : 0;
        if (!he || r.n < 12) { free(r.p); return -1; }
        int code = atoi(r.p + 9);
        size_t hn = (size_t)(he - r.p);
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            char loc[2300];
            if (!hdr_get(r.p, hn, "Location", loc, sizeof loc) || strncmp(loc, "https://", 8)) { free(r.p); return -1; }
            char *s = strchr(loc + 8, '/');
            snprintf(path, sizeof path, "%s", s ? s : "/"); if (s) *s = 0;
            snprintf(host, sizeof host, "%s", loc + 8);
            free(r.p); continue;
        }
        if (code != 200) { free(r.p); return -1; }
        buf_add(out, he + 4, r.n - hn - 4);
        free(r.p);
        return out->n > max ? -1 : 0;
    }
    return -1;
}

static int tl_verify(const buf_t *m, const buf_t *sig) {
    br_sha256_context c; unsigned char h[32];
    br_sha256_init(&c); br_sha256_update(&c, m->p, m->n); br_sha256_out(&c, h);
    br_ec_public_key pk; pk.curve = BR_EC_secp256r1; pk.q = (unsigned char *)tl_pub; pk.qlen = sizeof tl_pub;
    return br_ecdsa_i31_vrfy_asn1(br_ec_get_default(), h, 32, &pk, sig->p, sig->n) == 1;
}
static void tl_hex(const unsigned char *h, char *out) { for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", h[i]); }

/* fetch + verify the manifest; 0 ok */
static int tl_manifest(buf_t *m) {
    tl_conf();
    buf_t sig = {0}; char sp[300]; snprintf(sp, sizeof sp, "%s.sig", tl_path);
    if (tl_get(tl_host, tl_path, m, 65536) || tl_get(tl_host, sp, &sig, 512)) { free(sig.p); wb_log("[update] %s%s: not reachable\n", tl_host, tl_path); return -1; }
    int ok = tl_verify(m, &sig); free(sig.p);
    if (!ok) { wb_log("[update] manifest signature does NOT verify: ignored\n"); return -2; }
    buf_add(m, "", 1);					/* NUL-terminate */
    if (strncmp(m->p, "tenlives-update 1\n", 18)) return -3;
    return 0;
}
/* next line of the manifest starting with key ("file 1.1 ..."), version > cur and <= latest */
static const char *tl_line(const char *p, const char *key, char *line, size_t ln) {
    size_t kl = strlen(key);
    while (p && *p) {
        const char *e = strchr(p, '\n'); size_t l = e ? (size_t)(e - p) : strlen(p);
        const char *at = p; p = e ? e + 1 : 0;
        if (l > kl && !strncmp(at, key, kl) && at[kl] == ' ') { if (l >= ln) l = ln - 1; memcpy(line, at, l); line[l] = 0; return p ? p : ""; }
    }
    return 0;
}
static void tl_latest(const char *m, char *v, size_t n) {
    char l[200]; v[0] = 0;
    if (tl_line(m, "latest", l, sizeof l)) snprintf(v, n, "%s", l + 7);
}
static int tl_newer(const char *lineVer, const char *cur, const char *latest) {
    return tl_vcmp(lineVer, cur) > 0 && tl_vcmp(lineVer, latest) <= 0;
}

static void tl_check(void) {
    buf_t m = {0}; char cur[32], latest[32], st[300];
    tl_current(cur, sizeof cur);
    int r = tl_manifest(&m);
    if (r) { if (r == -2) tl_status("error signature\n"); free(m.p); return; }
    tl_latest(m.p, latest, sizeof latest);
    if (latest[0] && tl_vcmp(latest, cur) > 0) {
        char t[200] = "", l[400]; const char *p = m.p;
        while ((p = tl_line(p, "title", l, sizeof l))) { char v[32]; const char *q = l + 6; tl_word(&q, v, sizeof v); if (!strcmp(v, latest)) snprintf(t, sizeof t, "%s", *q ? q + 1 : q); }
        snprintf(st, sizeof st, "available %s %s\n", latest, t);
    } else snprintf(st, sizeof st, "current %s\n", cur);
    struct stat sb;
    if (stat(TL_DIR "/Staged/plan", &sb) == 0) snprintf(st, sizeof st, "staged %s\n", latest[0] ? latest : cur);
    tl_status(st);
    wb_log("[update] installed %s, latest %s\n", cur, latest[0] ? latest : "?");
    free(m.p);
}

/* ------------------------------------------------------------------ pages */
static void tl_esc(buf_t *b, const char *s) {
    for (; *s; s++) { if (*s == '<') buf_str(b, "&lt;"); else if (*s == '&') buf_str(b, "&amp;"); else buf_add(b, s, 1); }
}
static void tl_page(int c, const char *path) {
    buf_t h = {0}; char cur[32], latest[32] = "", l[600];
    tl_current(cur, sizeof cur);
    const char *F = "<font face=\"Lucida Grande,Helvetica\" size=\"2\">";
    if (!strncmp(path, "/update/check", 13)) tl_check();
    buf_t m = {0};
    int r = tl_manifest(&m);
    buf_str(&h, "<center><br><font face=\"Lucida Grande,Helvetica\" size=\"5\"><b>TenLives Updates</b></font><br>");
    buf_str(&h, F); buf_str(&h, "Installed: TenLives "); tl_esc(&h, cur); buf_str(&h, "</font><br><br></center>");
    if (r) {
        buf_str(&h, F);
        buf_str(&h, r == -2 ? "<p><b>The update information failed its security check and was ignored.</b></p>"
                            : "<p>The update server could not be reached. Check the Wi-Fi connection and try again.</p>");
        buf_str(&h, "</font>");
    } else if (!strncmp(path, "/update/install", 15)) {
        /* download, verify, stage */
        tl_latest(m.p, latest, sizeof latest);
        mkdir(TL_DIR, 0755); mkdir(TL_DIR "/Staged", 0755);
        buf_t plan = {0}; int bad = 0, files = 0; const char *p = m.p;
        while ((p = tl_line(p, "file", l, sizeof l))) {
            char v[32], comp[32], sha[80], num[24], url[400]; const char *q = l + 5;
            tl_word(&q, v, sizeof v); tl_word(&q, comp, sizeof comp); tl_word(&q, sha, sizeof sha); tl_word(&q, num, sizeof num); tl_word(&q, url, sizeof url);
            unsigned long size = tl_num(num);
            if (!url[0] || !tl_newer(v, cur, latest)) continue;
            int known = 0; for (unsigned k = 0; k < sizeof tl_parts / sizeof tl_parts[0]; k++) if (!strcmp(comp, tl_parts[k].name)) known = 1;
            if (!known || strncmp(url, "https://", 8) || size > 64u << 20) { bad = 1; continue; }
            char *s = strchr(url + 8, '/'); char host[256]; if (!s) { bad = 1; continue; }
            snprintf(host, sizeof host, "%.*s", (int)(s - url - 8), url + 8);
            buf_t d = {0};
            if (tl_get(host, s, &d, size) || d.n != size) { bad = 1; free(d.p); continue; }
            br_sha256_context sc; unsigned char hh[32]; char hx[65];
            br_sha256_init(&sc); br_sha256_update(&sc, d.p, d.n); br_sha256_out(&sc, hh); tl_hex(hh, hx);
            if (strcmp(hx, sha)) { bad = 1; free(d.p); wb_log("[update] %s: checksum mismatch\n", comp); continue; }
            char sp[300]; snprintf(sp, sizeof sp, TL_DIR "/Staged/%s", comp);
            if (tl_put(sp, d.p, d.n, 0644)) bad = 1;
            else { char pl[200]; snprintf(pl, sizeof pl, "%s %s\n", comp, sha); buf_str(&plan, pl); files++; }
            free(d.p);
        }
        buf_str(&h, F);
        if (bad || !files) {
            buf_str(&h, files ? "<p><b>Some files could not be downloaded or failed their check.</b> Nothing will be changed. Try again later.</p>"
                               : "<p>This update has no files to download here.</p>");
        } else {
            tl_put(TL_DIR "/Staged/plan", plan.p, plan.n, 0644);
            char st[100]; snprintf(st, sizeof st, "staged %s\n", latest); tl_status(st);
            buf_str(&h, "<p><b>The update is ready.</b> Choose <b>Restart</b> from the Apple menu to finish installing it. "
                        "If anything goes wrong, pick <b>last good kernel</b> in the boot menu.</p>");
        }
        buf_str(&h, "</font>");
        free(plan.p);
    } else {
        tl_latest(m.p, latest, sizeof latest);
        buf_str(&h, F);
        if (!latest[0] || tl_vcmp(latest, cur) <= 0) buf_str(&h, "<p><b>TenLives is up to date.</b></p>");
        else {
            buf_str(&h, "<p><b>TenLives "); tl_esc(&h, latest); buf_str(&h, " is available.</b></p><ul>");
            int files = 0, rebuild = 0; const char *p = m.p;
            while ((p = tl_line(p, "title", l, sizeof l))) {
                char v[32]; const char *w = l + 6; tl_word(&w, v, sizeof v); if (!tl_newer(v, cur, latest)) continue;
                buf_str(&h, "<li><b>"); tl_esc(&h, l + 6); buf_str(&h, "</b>");
                const char *q = m.p; char n2[600];
                while ((q = tl_line(q, "note", n2, sizeof n2))) { char v2[32]; const char *w2 = n2 + 5; tl_word(&w2, v2, sizeof v2); if (!strcmp(v2, v)) { buf_str(&h, "<br>"); tl_esc(&h, *w2 ? w2 + 1 : w2); } }
                buf_str(&h, "</li>");
            }
            buf_str(&h, "</ul>");
            p = m.p; while ((p = tl_line(p, "file", l, sizeof l))) { char v[32]; const char *w = l + 5; tl_word(&w, v, sizeof v); if (tl_newer(v, cur, latest)) files++; }
            p = m.p; while ((p = tl_line(p, "rebuild", l, sizeof l))) {
                char v[32]; const char *w = l + 8; tl_word(&w, v, sizeof v); if (!tl_newer(v, cur, latest)) continue;
                if (!rebuild++) buf_str(&h, "<p><b>Part of this update has to be built on your other Mac:</b> connect this drive to it and "
                                            "click <b>Update Drive</b> in the TenLives app.</p>");
            }
            if (files) buf_str(&h, "<p><a href=\"http://webbridge/update/install\"><b>Install Update</b></a> &nbsp; (downloads now, "
                                   "finishes when you restart)</p>");
        }
        buf_str(&h, "<p><a href=\"http://webbridge/update/check\">Check Now</a></p></font>");
    }
    free(m.p);
    buf_add(&h, "", 1);
    send_page(c, 200, "TenLives Updates", h.p);
    free(h.p);
}

/* ------------------------------------------------------------------ apply at startup */
/* the FAT EFI partition of the startup disk: "/dev/rdiskN@byteoffset" (Cheetah refuses writes to the slice itself) */
static int tl_efi_dev(char *out, size_t n) {
    struct statfs s;
    if (statfs("/", &s)) return -1;
    const char *d = s.f_mntfromname;			/* /dev/disk0s2 */
    if (strncmp(d, "/dev/disk", 9)) return -1;
    int unit = atoi(d + 9);
    char raw[64]; snprintf(raw, sizeof raw, "/dev/rdisk%d", unit);
    int fd = open(raw, O_RDONLY, 0); unsigned char sec[1024];
    if (fd < 0) return -1;
    long r = read(fd, sec, sizeof sec);
    unsigned long long lba = 0;
    if (r == 1024 && !memcmp(sec + 512, "EFI PART", 8)) {	/* GPT: first entry */
        unsigned long long elba = 0; for (int i = 7; i >= 0; i--) elba = elba << 8 | sec[512 + 72 + i];
        unsigned char e[512];
        if (lseek(fd, (off_t)(elba * 512), 0) >= 0 && read(fd, e, 512) == 512) for (int i = 7; i >= 0; i--) lba = lba << 8 | e[32 + i];
    } else if (r >= 512 && sec[510] == 0x55 && sec[511] == 0xaa)	/* MBR: first entry */
        lba = sec[0x1c6] | sec[0x1c7] << 8 | sec[0x1c8] << 16 | (unsigned long long)sec[0x1c9] << 24;
    close(fd);
    if (!lba) return -1;
    snprintf(out, n, "%s@%llu", raw, lba * 512);
    return 0;
}
static int tl_run(const char *const argv[]) {
    pid_t p = fork();
    if (p == 0) { execve(argv[0], (char *const *)argv, 0); _exit(127); }
    if (p < 0) return -1;
    int st = 0; if (wait4(p, &st, 0, 0) < 0) return -1;
    return st;
}

static int tl_apply(void) {
    buf_t plan = {0};
    if (tl_file(TL_DIR "/Staged/plan", &plan) || !plan.n) { free(plan.p); return 0; }
    buf_add(&plan, "", 1);
    wb_log("[update] applying staged update\n");
    mkdir(TL_DIR "/Previous", 0755); mkdir(TL_DIR "/Current", 0755);
    int fails = 0; char line[200]; const char *p = plan.p;
    while (*p) {
        const char *e = strchr(p, '\n'); size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l >= sizeof line) l = sizeof line - 1;
        memcpy(line, p, l); line[l] = 0; p = e ? e + 1 : p + l;
        char comp[32], sha[80]; const char *w = line; tl_word(&w, comp, sizeof comp); tl_word(&w, sha, sizeof sha); if (!comp[0] || !sha[0]) continue;
        char sp[300]; snprintf(sp, sizeof sp, TL_DIR "/Staged/%s", comp);
        buf_t d = {0};
        if (tl_file(sp, &d)) { fails++; continue; }
        br_sha256_context sc; unsigned char hh[32]; char hx[65];
        br_sha256_init(&sc); br_sha256_update(&sc, d.p, d.n); br_sha256_out(&sc, hh); tl_hex(hh, hx);
        if (strcmp(hx, sha)) { wb_log("[update] %s: staged copy damaged, skipped\n", comp); fails++; free(d.p); continue; }
        if (!strcmp(comp, "kernel")) {
            char dev[96];
            if (tl_efi_dev(dev, sizeof dev)) { wb_log("[update] kernel: startup disk's EFI partition not found\n"); fails++; free(d.p); continue; }
            struct stat cs;
            if (stat(TL_DIR "/Current/mach_kernel", &cs) == 0) {	/* the running one becomes "last good kernel" */
                const char *a1[] = { "/usr/libexec/tenlives-fatput", dev, "cheetah/mach_kernel.good", TL_DIR "/Current/mach_kernel", 0 };
                if (tl_run(a1)) wb_log("[update] kernel: could not keep the previous one as last good\n");
            }
            const char *a2[] = { "/usr/libexec/tenlives-fatput", dev, "cheetah/mach_kernel", sp, 0 };
            if (tl_run(a2)) { wb_log("[update] kernel: writing the EFI partition failed\n"); fails++; free(d.p); continue; }
            rename(TL_DIR "/Current/mach_kernel", TL_DIR "/Previous/mach_kernel");
            tl_put(TL_DIR "/Current/mach_kernel", d.p, d.n, 0644);
        } else {
            for (unsigned k = 0; k < sizeof tl_parts / sizeof tl_parts[0]; k++) {
                if (strcmp(comp, tl_parts[k].name) || !tl_parts[k].path) continue;
                char prev[300]; snprintf(prev, sizeof prev, TL_DIR "/Previous/%s", comp);
                buf_t old = {0}; if (!tl_file(tl_parts[k].path, &old)) tl_put(prev, old.p, old.n, 0644); free(old.p);
                if (tl_put(tl_parts[k].path, d.p, d.n, tl_parts[k].mode)) fails++;
                chown(tl_parts[k].path, 0, 0); chmod(tl_parts[k].path, tl_parts[k].mode);
            }
        }
        free(d.p);
        unlink(sp);
    }
    free(plan.p);
    if (!fails) {
        buf_t st = {0}; tl_file(TL_DIR "/update-status", &st); buf_add(&st, "", 1);
        char v[32] = ""; if (!strncmp(st.p, "staged ", 7)) { const char *w = st.p + 7; tl_word(&w, v, sizeof v); }
        free(st.p);
        if (v[0]) { char vv[40]; snprintf(vv, sizeof vv, "%s\n", v); tl_put(TL_DIR "/version", vv, strlen(vv), 0644); }
        tl_status("current\n");
    } else tl_status("error apply\n");
    unlink(TL_DIR "/Staged/plan");
    sync();
    wb_log("[update] done, %d problem(s)\n", fails);
    return fails ? 1 : 0;
}
