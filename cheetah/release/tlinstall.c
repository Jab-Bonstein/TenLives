/* tlinstall TARGET ARCHIVE [PROGRESS FILE] : puts everything TenLives adds on a system Apple's Installer just made, then checks the whole system.
 *
 * ARCHIVE (cheetah/release/stage_system.py makes it): "TLZ1", u32 version, u32 blocks, u32 0, then per block {u32 offset low, u32 offset
 * high, u32 packed, u32 unpacked}; every block is one LZMA stream (.lzma header, end marker).  Block 0 is the list, the others the
 * files' contents one after the other, in the list's order.  Numbers little-endian.  A line of the list (tab between the fields):
 *     type mode uid gid size crc32 mtime flags path [link target]
 *   d folder    f file with contents here    l symbolic link    v file Apple's packages install (checked only)
 *   a an AppleDouble file with the resource fork and Finder information of the file named (it is there by then; link = the fork's size)
 *   i file or folder the Finder must not show    x remove this file if it is there    r remove this folder if it is empty
 *   flags: k = leave it alone when it exists already;  P = only when the printer package was installed
 *   (the checksum of a v line is the one in Apple's receipts, `cksum`'s; the others are zlib's crc32)
 * The result goes to TARGET/Library/TenLives/install.log and to stdout; exit status 0 = everything is in place.
 * Native i386 for Mac OS X 10.0 (tinylibc); the same file builds on the M4 for tests (cheetah/release/build_tlinstall.sh). */
#include "wb_sys.h"
#include <stdarg.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;

/* ------------------------------------------------------------------------------------------------ messages */
static int logfd = -1, problems;
static void say(const char *fmt, ...) { char m[2400]; va_list ap; va_start(ap, fmt); int l = vsnprintf(m, sizeof m, fmt, ap); va_end(ap);
	if (l > (int)sizeof m - 1) l = sizeof m - 1; write(1, m, l); if (logfd >= 0) write(logfd, m, l); }
static void bad(const char *what, const char *path) { problems++; if (problems <= 200) say("PROBLEM: %s: %s (error %d)\n", what, path, errno); }

/* ------------------------------------------------------------------------------------------------ reading the archive */
static int afd; static u8 ibuf[65536]; static u32 ipos, ilen, ileft;
static int ifail;
static u8 inb(void) { if (ipos == ilen) { u32 n = ileft < sizeof ibuf ? ileft : sizeof ibuf; long r = n ? read(afd, ibuf, n) : 0;
		if (r <= 0) { ifail = 1; return 0; } ilen = r; ipos = 0; ileft -= r; } return ibuf[ipos++]; }

/* ------------------------------------------------------------------------------------------------ LZMA */
static u8 *dic; static u32 dicsz, dpos, dflush; static u64 total;
static int (*sink)(const u8 *, u32);		/* takes the unpacked bytes; not 0 = stop */
static u16 P[1846 + (768 << 4)];		/* LZMA's probabilities for lc + lp <= 4 */
enum { kIsMatch = 0, kIsRep = 192, kIsRepG0 = 204, kIsRepG1 = 216, kIsRepG2 = 228, kIsRep0Long = 240, kPosSlot = 432, kSpecPos = 688,
	kAlign = 802, kLenCoder = 818, kRepLen = 1332, kLit = 1846 };
static u32 range, code;
#define NORM() do { if (range < 1u << 24) { range <<= 8; code = code << 8 | inb(); } } while (0)
static inline int bit(u16 *p) { NORM(); u32 b = (range >> 11) * *p; if (code < b) { range = b; *p += (2048 - *p) >> 5; return 0; } range -= b; code -= b; *p -= *p >> 5; return 1; }
static inline u32 tree(u16 *p, int n) { u32 m = 1; for (int i = 0; i < n; i++) m = m << 1 | bit(p + m); return m - (1u << n); }
static inline u32 rtree(u16 *p, int n) { u32 m = 1, r = 0; for (int i = 0; i < n; i++) { int b = bit(p + m); m = m << 1 | b; r |= (u32)b << i; } return r; }
static u32 lencode(u16 *p, u32 ps) { if (!bit(p)) return tree(p + 2 + (ps << 3), 3); if (!bit(p + 1)) return 8 + tree(p + 130 + (ps << 3), 3); return 16 + tree(p + 258, 8); }
static int flush(void) { int r = 0; if (dpos > dflush) r = sink(dic + dflush, dpos - dflush); dflush = dpos; if (dpos == dicsz) dpos = dflush = 0; return r; }
#define PUT(c) do { dic[dpos++] = (c); total++; if (dpos == dicsz && flush()) return 5; } while (0)
/* one stream: 0 = good, 2 = damaged, 3 = the archive cannot be read, 5 = the sink stopped, 6 = another kind of stream */
static int unlzma(u32 packed) {
	ipos = ilen = 0; ileft = packed; ifail = 0; total = 0; dpos = dflush = 0;
	u8 h[13]; for (int i = 0; i < 13; i++) h[i] = inb();
	u32 d = h[0], lc = d % 9, lp = d / 9 % 5, pb = d / 45, want = h[1] | h[2] << 8 | h[3] << 16 | (u32)h[4] << 24;
	if (d >= 225 || lc + lp > 4 || want > dicsz) return 6;
	for (u32 i = 0; i < sizeof P / sizeof *P; i++) P[i] = 1024;
	range = 0xffffffffu; code = 0; if (inb()) return 2; for (int i = 0; i < 4; i++) code = code << 8 | inb();
	u32 r0 = 0, r1 = 0, r2 = 0, r3 = 0, st = 0, len; int full = 0; u32 pmask = (1u << pb) - 1, lmask = (1u << lp) - 1;
	for (;;) {
		if (ifail) return 3;
		u32 ps = (u32)total & pmask; if (total >= dicsz) full = 1;
		if (!bit(P + kIsMatch + (st << 4) + ps)) {
			u32 prev = total ? dic[(dpos ? dpos : dicsz) - 1] : 0; u16 *q = P + kLit + 768 * ((((u32)total & lmask) << lc) + (prev >> (8 - lc))); u32 s = 1;
			if (st >= 7) { u32 m = dic[dpos > r0 ? dpos - r0 - 1 : dpos + dicsz - r0 - 1];
				do { u32 mb = m >> 7 & 1; m <<= 1; u32 b = bit(q + ((1 + mb) << 8) + s); s = s << 1 | b; if (mb != b) break; } while (s < 0x100); }
			while (s < 0x100) s = s << 1 | bit(q + s);
			PUT((u8)s); st = st < 4 ? 0 : st < 10 ? st - 3 : st - 6; continue;
		}
		if (bit(P + kIsRep + st)) {
			if (!total) return 2;
			if (!bit(P + kIsRepG0 + st)) {
				if (!bit(P + kIsRep0Long + (st << 4) + ps)) { st = st < 7 ? 9 : 11; u8 c = dic[dpos > r0 ? dpos - r0 - 1 : dpos + dicsz - r0 - 1]; PUT(c); continue; }
			} else { u32 x; if (!bit(P + kIsRepG1 + st)) x = r1; else { if (!bit(P + kIsRepG2 + st)) x = r2; else { x = r3; r3 = r2; } r2 = r1; } r1 = r0; r0 = x; }
			len = lencode(P + kRepLen, ps); st = st < 7 ? 8 : 11;
		} else {
			r3 = r2; r2 = r1; r1 = r0; len = lencode(P + kLenCoder, ps); st = st < 7 ? 7 : 10;
			u32 slot = tree(P + kPosSlot + ((len < 4 ? len : 3) << 6), 6);
			if (slot < 4) r0 = slot;
			else { int nb = (slot >> 1) - 1; r0 = (2 | (slot & 1)) << nb;
				if (slot < 14) r0 += rtree(P + kSpecPos + r0 - slot - 1 + 1, nb);
				else { u32 v = 0; for (int i = nb - 4; i > 0; i--) { NORM(); range >>= 1; u32 t = 0 - ((code -= range) >> 31); code += range & t; v = (v << 1) + t + 1; }
					r0 += v << 4; r0 += rtree(P + kAlign, 4); } }
			if (r0 == 0xffffffffu) { NORM(); if (ifail) return 3; return flush() ? 5 : 0; }	/* the end marker */
		}
		if (r0 >= dicsz || (!full && r0 >= total)) return 2;
		len += 2;
		while (len) {		/* copy; whole runs when neither end wraps */
			u32 from = dpos > r0 ? dpos - r0 - 1 : dpos + dicsz - r0 - 1, n = len, a = dicsz - dpos, b = dicsz - from;
			if (n > a) n = a; if (n > b) n = b;
			u8 *t = dic + dpos, *f = dic + from;
			if (r0 + 1 >= 4 || from > dpos) { u32 k = 0; for (; k + 4 <= n; k += 4) *(u32 *)(t + k) = *(u32 *)(f + k); for (; k < n; k++) t[k] = f[k]; }
			else for (u32 k = 0; k < n; k++) t[k] = f[k];
			dpos += n; total += n; len -= n; if (dpos == dicsz && flush()) return 5;
		}
		if (dpos - dflush >= 1u << 20 && flush()) return 5;
	}
}

/* a part that is not packed (fonts, the welcome film: they hardly get smaller): packed size = unpacked size */
static int stored(u32 left) {
	total = 0; dpos = dflush = 0;
	while (left) { u32 n = left < 1u << 20 ? left : 1u << 20, k = 0; while (k < n) { int r = (int)read(afd, dic + k, n - k); if (r <= 0) return 3; k += r; } total += n; left -= n; if (sink(dic, n)) return 5; }
	return 0;
}

/* ------------------------------------------------------------------------------------------------ checksum */
static u32 T[8][256];
static void crcinit(void) { for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1; T[0][i] = c; }
	for (u32 i = 0; i < 256; i++) for (int k = 1; k < 8; k++) T[k][i] = T[0][T[k - 1][i] & 255] ^ T[k - 1][i] >> 8; }
static u32 crc(u32 c, const u8 *p, u32 n) { c = ~c;
	while (n >= 8) { u32 a = *(u32 *)p ^ c, b = *(u32 *)(p + 4); c = T[7][a & 255] ^ T[6][a >> 8 & 255] ^ T[5][a >> 16 & 255] ^ T[4][a >> 24] ^ T[3][b & 255] ^ T[2][b >> 8 & 255] ^ T[1][b >> 16 & 255] ^ T[0][b >> 24]; p += 8; n -= 8; }
	while (n--) c = T[0][(c ^ *p++) & 255] ^ c >> 8; return ~c; }

static u32 K[4][256];		/* cksum(1): the other bit order, 4 bytes at a time */
static void ckinit(void) { for (u32 i = 0; i < 256; i++) { u32 c = i << 24; for (int k = 0; k < 8; k++) c = c & 0x80000000u ? c << 1 ^ 0x04c11db7u : c << 1; K[0][i] = c; }
	for (u32 i = 0; i < 256; i++) for (int k = 1; k < 4; k++) K[k][i] = K[k - 1][i] << 8 ^ K[0][K[k - 1][i] >> 24]; }
static u32 cks(u32 c, const u8 *p, u32 n) { while (n >= 4) { c ^= (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; c = K[3][c >> 24] ^ K[2][c >> 16 & 255] ^ K[1][c >> 8 & 255] ^ K[0][c & 255]; p += 4; n -= 4; }
	while (n--) c = c << 8 ^ K[0][c >> 24 ^ *p++]; return c; }
static u32 ckend(u32 c, u32 n) { for (; n; n >>= 8) c = c << 8 ^ K[0][c >> 24 ^ (n & 255)]; return ~c; }

/* ------------------------------------------------------------------------------------------------ the list */
struct ent { char type; u32 mode, uid, gid, size, crc, mtime; const char *flags, *path, *link; };
static char *list; static u32 listlen, listcap; static struct ent *E; static u32 nE;
static char tpath[2400]; static int tbase, printers;
static const char *on(const char *p) { snprintf(tpath + tbase, sizeof tpath - tbase, "%s", p); return tpath; }
static int tolist(const u8 *b, u32 n) { if (listlen + n >= listcap) return 1; memcpy(list + listlen, b, n); listlen += n; return 0; }
static u32 num(char **s, int base) { u32 v = 0; char *p = *s; for (; *p && *p != '\t' && *p != '\n'; p++) v = v * base + (*p <= '9' ? *p - '0' : *p - 'a' + 10); if (*p) p++; *s = p; return v; }
static char *word(char **s) { char *a = *s, *p = a; while (*p && *p != '\t') p++; if (*p) *p++ = 0; *s = p; return a; }
static void parse(void) {
	u32 n = 0; for (u32 i = 0; i < listlen; i++) n += list[i] == '\n';
	E = malloc((n + 1) * sizeof *E); char *s = list; list[listlen] = 0;
	while (*s) { char *l = s; while (*s && *s != '\n') s++; if (*s) *s++ = 0; if (!l[0]) continue;
		struct ent *e = E + nE++; e->type = l[0]; l += 2; e->mode = num(&l, 8); e->uid = num(&l, 10); e->gid = num(&l, 10); e->size = num(&l, 10); e->crc = num(&l, 16); e->mtime = num(&l, 10);
		e->flags = word(&l); e->path = word(&l); e->link = l; }
}
static int has(const struct ent *e, char c) { for (const char *f = e->flags; *f; f++) if (*f == c) return 1; return 0; }
static int skipped(const struct ent *e) { return has(e, 'P') && !printers; }

/* ------------------------------------------------------------------------------------------------ how far it is, for the window */
static int pfd = -1; static u64 todo, did, pmark; static u32 ptime, t0;		/* checking a megabyte takes about as long as writing 1.5; every entry looked at counts 4 KB */
static u32 now(void) { struct timeval tv; gettimeofday(&tv, 0); return tv.tv_sec; }
static void show(int stage, int force) {
	if (pfd < 0 || (!force && did - pmark < 4u << 20)) return;
	u32 t = now(); pmark = did; if (!force && t == ptime) return; ptime = t;
	u32 a = (u32)(did >> 16), b = (u32)(todo >> 16), f = b ? a >= b ? 999 : (u32)((u64)a * 1000 / b) : 0, el = t - t0, l = el >= 6 && f >= 10 ? (u32)((u64)el * (1000 - f) / f) + 1 : 0;
	char m[24]; int n = snprintf(m, sizeof m, "%04u %05u %d\n", f, l > 99999 ? 99999 : l, stage); lseek(pfd, 0, 0); write(pfd, m, n);
}

/* ------------------------------------------------------------------------------------------------ writing the files */
static u32 cur, left, ccrc, nfiles, abn; static int wfd = -1, keep; static u8 *ab; static u64 wrote; static u32 lastsay;
static void stamp(const struct ent *e, const char *p) { if (e->mtime) { struct timeval tv[2]; tv[0].tv_sec = tv[1].tv_sec = e->mtime; tv[0].tv_usec = tv[1].tv_usec = 0; utimes(p, tv); } }
static void parents(const char *p) { static char q[2400]; snprintf(q, sizeof q, "%s", p); for (char *s = q + tbase + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(q, 0755); *s = '/'; } }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void setinfo(const char *p, const u8 *fi, const char *path) {
#ifdef CHEETAH
	u32 al[6] = { 5, 0x4000, 0, 0, 0, 0 }; if (WB_SC(221, p, al, fi, 32, 0) < 0) bad("cannot set the Finder information of", path);
#else
	(void)p; (void)fi; (void)path;
#endif
}
static void forks(struct ent *e) {	/* ab holds the AppleDouble file for e->path */
	char *p = (char *)on(e->path); struct stat s; int l = strlen(p);
	if (e->size < 26 || be32(ab) != 0x00051607) { bad("not an AppleDouble file for", e->path); return; }
	if (lstat(p, &s) < 0) { int fd = open(p, O_WRONLY | O_CREAT, 0755); if (fd >= 0) close(fd); if (lstat(p, &s) < 0) { bad("no file for the resource fork of", e->path); return; } }	/* a file that is only a resource fork */
	for (u32 i = 0, n = ab[24] << 8 | ab[25]; i < n && 26 + 12 * i + 12 <= e->size; i++) { const u8 *d = ab + 26 + 12 * i; u32 id = be32(d), at = be32(d + 4), len = be32(d + 8); if (at > e->size || len > e->size - at) { bad("damaged AppleDouble file for", e->path); return; }
		if (id == 2 && len) { strcpy(p + l, "/..namedfork/rsrc"); int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0 || write(fd, ab + at, len) != (long)len) bad("cannot write the resource fork of", e->path); if (fd >= 0) close(fd); p[l] = 0; }
		if (id == 9 && len >= 32) setinfo(p, ab + at, e->path); }
	struct timeval tv[2]; tv[0].tv_sec = tv[1].tv_sec = s.st_mtimespec.tv_sec; tv[0].tv_usec = tv[1].tv_usec = 0; utimes(p, tv);
	char *sl = p + l; while (sl > p && sl[-1] != '/') sl--; memmove(sl + 2, sl, strlen(sl) + 1); sl[0] = '.'; sl[1] = '_'; unlink(p);		/* the companion itself, if Apple's pax left it */
}
static void finish(void) {	/* the current file is complete */
	struct ent *e = E + cur; const char *p = on(e->path);
	if (ccrc != e->crc) bad("damaged in the archive", e->path);
	else if (e->type == 'a' && !keep) forks(e);
	if (wfd >= 0) { if (close(wfd) < 0) bad("cannot finish", e->path); wfd = -1;
		if (chown(p, e->uid, e->gid) < 0) bad("cannot give the owner of", e->path); if (chmod(p, e->mode) < 0) bad("cannot give the permissions of", e->path); stamp(e, p); nfiles++; }
	left = 0; cur++;
}
static void begin(void) {	/* the next file with contents; those of no bytes are made at once */
	for (; cur < nE; ) { struct ent *e = E + cur; if (e->type != 'f' && e->type != 'a') { cur++; continue; }
		struct stat s; const char *p = on(e->path); left = e->size; ccrc = 0;
		keep = skipped(e) || (has(e, 'k') && lstat(p, &s) == 0);
			if (e->type == 'a') { abn = 0; if (left > 8u << 20) { bad("resource fork too big:", e->path); keep = 1; } if (!ab) ab = malloc(8u << 20); if (!ab) keep = 1; if (left) return; finish(); continue; }
		if (!keep) { if (unlink(p) < 0 && errno == 1) { rmdir(p); } wfd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (wfd < 0) { parents(p); wfd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600); }
			if (wfd < 0) bad("cannot make", e->path); }
		if (left) return; finish(); }
	left = 0xffffffffu;	/* no more files */
}
static u32 since;
static int tofiles(const u8 *b, u32 n) {
	while (n) { if (cur >= nE) return 1;
		u32 k = n < left ? n : left; ccrc = crc(ccrc, b, k); if (E[cur].type == 'a' && !keep) { memcpy(ab + abn, b, k); abn += k; }
		if (wfd >= 0) for (u32 o = 0; o < k; ) { u32 m = k - o > 65536 ? 65536 : k - o; long r = write(wfd, b + o, m);
				if (r != (long)m) { bad(errno == 28 ? "the disk is full at" : "cannot write", E[cur].path); close(wfd); wfd = -1; if (errno == 28) return 1; break; } o += m; }
		wrote += k; did += k; show(1, 0); since += k; b += k; n -= k; left -= k; if (!left) { finish(); begin(); }
		if (since >= 32u << 20) { since = 0; sync(); }		/* a steady flow instead of one long stop at the end */
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ Finder: do not show */
static void hide(const char *path) {
	const char *p = on(path); struct stat s; if (lstat(p, &s) < 0 || (s.st_mode & 0170000) == 0120000) return;
#ifdef CHEETAH
	u32 al[6] = { 5, 0x4000, 0, 0, 0, 0 }; struct { u32 len; u8 fi[32]; } g; memset(&g, 0, sizeof g);
	if (WB_SC(220, p, al, &g, sizeof g, 0) < 0) { bad("cannot read the Finder information of", path); return; }
	g.fi[8] |= 0x40; if (WB_SC(221, p, al, g.fi, 32, 0) < 0) bad("cannot hide", path);
#endif
}

/* ------------------------------------------------------------------------------------------------ the check */
static u8 vb[65536];
static void check(void) {
	u32 n = 0, wrong0 = problems; u64 bytes = 0; struct stat s;
	for (u32 i = 0; i < nE; i++) { struct ent *e = E + i; if (skipped(e) || !(e->type == 'f' || e->type == 'a' || e->type == 'v' || e->type == 'l' || e->type == 'd')) continue;
		const char *p = on(e->path); n++; did += 4096; show(2, 0);
		if (lstat(p, &s) < 0) { bad("missing", e->path); continue; }
		int k = s.st_mode & 0170000;
		if (e->type == 'a') { u32 want = 0; for (const char *q = e->link; *q >= '0' && *q <= '9'; q++) want = want * 10 + *q - '0'; int l = strlen(tpath), have = 0; strcpy(tpath + l, "/..namedfork/rsrc"); int fd = open(tpath, O_RDONLY, 0); if (fd >= 0) { have = (int)lseek(fd, 0, 2); close(fd); } tpath[l] = 0;
			if (have != (int)want) bad("resource fork missing in", e->path); continue; }
		if (e->type == 'd') { if (k != 0040000) bad("not a folder", e->path); continue; }
		if (e->type == 'l') { if (k != 0120000) bad("not a link", e->path); continue; }
		if (k != 0100000) { bad("not a file", e->path); continue; }
		if (has(e, 'k')) continue;
		if ((u32)s.st_size != e->size) { bad(s.st_size ? "wrong size" : "empty", e->path); continue; }
		if ((s.st_mode & 07777) != e->mode || s.st_uid != e->uid || s.st_gid != e->gid) bad("wrong owner or permissions", e->path);
		if (e->type == 'v') { int fd = open(p, O_RDONLY, 0); if (fd < 0) { bad("cannot read", e->path); continue; } u32 c = 0; long r; while ((r = read(fd, vb, sizeof vb)) > 0) { c = cks(c, vb, r); bytes += r; did += r + r / 2; show(2, 0); } close(fd); c = ckend(c, e->size);
			if (r < 0) bad("cannot read", e->path); else if (c != e->crc) bad("different contents", e->path); }
	}
	say("checked %u files, folders and links (%u MB read): %u problems\n", n, (u32)(bytes >> 20), problems - wrong0);
}

/* ------------------------------------------------------------------------------------------------ owners on an external disk
 * Mac OS X 10.0 mounts external disks so that owners are ignored: every file is 99:99 and chown does nothing (Dec 26: a whole installation on a USB drive).
 * The same mount again without that flag; with the device's name the kernel also corrects what it has in memory (hfs_changefs). 0 = owners count here */
static int owners(void) {
	const char *p = on("/"); struct stat s;
#ifdef CHEETAH
	static u8 st[1024], ar[256]; char dev[96];		/* struct statfs: flags at 48, type name at 60, device at 165; struct hfs_mount_args: device, export_args (100 bytes), then what stays as it is (-1) */
	if (WB_SC(157, p, st) < 0) { bad("cannot ask about the disk", "/"); return 1; }
	u32 fl; memcpy(&fl, st + 48, 4);
	if ((fl & 0x00200000) && !strcmp((char *)st + 60, "hfs")) {
		memcpy(dev, st + 165, 90); dev[90] = 0; memset(ar, 0xff, sizeof ar); memset(ar, 0, 104); { u32 d = (u32)dev; memcpy(ar, &d, 4); }
		if (WB_SC(167, "hfs", p, (fl & 0x7f) | 0x00010000, ar) < 0) bad("cannot switch the owners on for", dev); else say("owners switched on for %s\n", dev); }
#endif
	if (chown(p, 0, 80) < 0 || lstat(p, &s) < 0) { bad("cannot give the owner of", "/"); return 1; }
	if (s.st_uid != 0 || s.st_gid != 80) { say("PROBLEM: this disk ignores the owners of files (%u:%u)\n", (u32)s.st_uid, (u32)s.st_gid); problems++; return 1; }
	return 0;
}

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
int main(int ac, char **av) {
	if (ac < 3) { say("usage: tlinstall TARGET ARCHIVE | --owners\n"); return 2; }
	t0 = now(); crcinit(); ckinit(); tbase = snprintf(tpath, 1024, "%s", strcmp(av[1], "/") ? av[1] : "");
	if (!strcmp(av[2], "--owners")) return owners();		/* before Apple's packages (preflight) */
	mkdir(on("/Library"), 0775); mkdir(on("/Library/TenLives"), 0755); logfd = open(on("/Library/TenLives/install.log"), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	afd = open(av[2], O_RDONLY, 0); static u8 h[16], bt[16 * 256];
	if (afd < 0 || read(afd, h, 16) != 16 || memcmp(h, "TLZ1", 4)) { say("PROBLEM: no archive at %s (error %d)\n", av[2], errno); return 3; }
	u32 nb = rd32(h + 8); if (nb < 2 || nb > 256 || read(afd, bt, 16 * nb) != (long)(16 * nb)) { say("PROBLEM: damaged archive\n"); return 3; }
#ifdef CHEETAH
	if (owners()) return 3;		/* sudo, login and the rest would not work */
#endif
	{ const char *p = on("/"); chown(p, 0, 80); chmod(p, 01775); }		/* as Apple's postflight does */
	dicsz = 64u << 20; dic = malloc(dicsz); listcap = rd32(bt + 12) + 16; list = malloc(listcap);
	if (!dic || !list) { say("PROBLEM: not enough memory\n"); return 3; }
	struct stat s; printers = lstat(on("/Library/Receipts/AdditionalPrinterDrivers.pkg"), &s) == 0;
	sink = tolist; lseek(afd, rd32(bt), 0); int r = unlzma(rd32(bt + 8)); if (r) { say("PROBLEM: the list cannot be unpacked (%d)\n", r); return 3; }
	parse(); say("TenLives: %u entries for %s\n", nE, av[1]);
	for (u32 i = 0; i < nE; i++) { struct ent *e = E + i; if (e->type == 'f' || e->type == 'a') todo += e->size; if (skipped(e)) continue; todo += 4096; if (e->type == 'v') todo += e->size + e->size / 2; }
	if (ac > 3) { pfd = open(av[3], O_WRONLY | O_CREAT | O_TRUNC, 0644); show(1, 1); }
	for (u32 i = 0; i < nE; i++) { struct ent *e = E + i; if (skipped(e)) continue; const char *p = on(e->path);
		if (e->type == 'x') { unlink(p); } else if (e->type == 'r') { rmdir(p); }
		else if (e->type == 'd') { if (mkdir(p, 0755) < 0 && errno != 17) { parents(p); if (mkdir(p, 0755) < 0 && errno != 17) bad("cannot make the folder", e->path); } }
		else if (e->type == 'l') { if (has(e, 'k') && lstat(p, &s) == 0) continue; unlink(p); if (symlink(e->link, p) < 0) { parents(p); if (symlink(e->link, p) < 0) bad("cannot make the link", e->path); } } }
	sink = tofiles; cur = 0; begin(); lastsay = 0;
	for (u32 b = 1; b < nb; b++) { u8 *t = bt + 16 * b; lseek(afd, (off_t)rd32(t) | (off_t)rd32(t + 4) << 32, 0); r = rd32(t + 8) == rd32(t + 12) ? stored(rd32(t + 8)) : unlzma(rd32(t + 8));
		if (r || (u32)total != rd32(t + 12)) { say("PROBLEM: part %u of %u cannot be unpacked (%d) at %s\n", b, nb - 1, r, cur < nE ? E[cur].path : "the end"); problems++; break; }
		say("%u%% (%u files, %u MB, %u s)\n", b * 100 / (nb - 1), nfiles, (u32)(wrote >> 20), now() - t0); }
	if (cur < nE && left != 0xffffffffu) bad("the archive ended before", E[cur].path);
	for (u32 i = nE; i-- > 0; ) { struct ent *e = E + i; if (e->type != 'd' || skipped(e) || has(e, 'k')) continue; const char *p = on(e->path); if (chown(p, e->uid, e->gid) < 0 || chmod(p, e->mode) < 0) bad("cannot give the permissions of", e->path); stamp(e, p); }
	for (u32 i = 0; i < nE; i++) { struct ent *e = E + i; if (e->type != 'v' || skipped(e)) continue; const char *p = on(e->path); if (lstat(p, &s) < 0 || (s.st_mode & 0170000) != 0100000) continue;
		int o = s.st_uid != e->uid || s.st_gid != e->gid; if (o && chown(p, e->uid, e->gid) < 0) bad("cannot give the owner of", e->path);
		if ((o || (s.st_mode & 07777) != e->mode) && chmod(p, e->mode) < 0) bad("cannot give the permissions of", e->path); }	/* after chown: it takes setuid away */
	for (u32 i = 0; i < nE; i++) if (E[i].type == 'i') hide(E[i].path);
	sync(); show(2, 1); check(); sync(); show(3, 1);
	say(problems ? "TenLives: finished with %u problems after %u s\n" : "TenLives: everything is in place (%u problems, %u s)\n", problems, now() - t0);
	return problems ? 1 : 0;
}
