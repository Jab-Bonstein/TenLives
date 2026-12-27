/* tlbless -- bless an HFS+ volume for Intel Mac EFI, from Mac OS X 10.0 (native i386, tinylibc).
 * Sets the volume header's Finder info: [0] = blessed folder (System/Library/CoreServices), [1] = blessed file
 * (boot.efi in it), [5] = the same folder (EFI firmware boot folder). The Mac's boot picker (Option key) then
 * lists the volume, and the firmware starts boot.efi (the TenLives loader) from it.
 *   usage: tlbless <volume mount point> [label.font]       e.g. tlbless "/Volumes/Macintosh HD" /System/Installation/CheetahX86/boot/label.font
 * With label.font (tools/make_bootart.py) the disk's name goes next to boot.efi the way the boot picker wants it: as a
 * picture, .disk_label (12 pixels high) and .disk_label_2x (24), and as text for the newest Macs (.contentDetails).
 * Uses setattrlist(ATTR_VOL_INFO | ATTR_CMN_FNDRINFO) on the volume root, which 10.0's HFS writes into the
 * in-memory volume header (flushed at sync / unmount). */
extern long long tiny_sc(long n, ...);
extern int tiny_err;
typedef unsigned int u32;
typedef unsigned short u16;

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { tiny_sc(4, 2, s, slen(s)); }
static void outn(u32 v) { char b[12]; int i = 11; b[i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); out(b + i); }

struct st10 { int dev; u32 ino; u16 mode, nlink; u32 uid, gid; int rdev; char rest[96]; };	/* 10.0 struct stat */
static u32 inode(const char *p)
{
	struct st10 st;
	if ((int)tiny_sc(188 /* stat */, p, &st) < 0) return 0;
	return st.ino;
}
static u32 be(u32 v) { return (v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24); }

/* ---- the name in the boot picker */
static unsigned char font[131072], pic[48 * 1024];
static u32 b16(const unsigned char *p) { return (u32)p[0] << 8 | p[1]; }
static u32 b32(const unsigned char *p) { return b16(p) << 16 | b16(p + 2); }
static int put(const char *dir, const char *name, const void *b, int n)
{
	char p[600]; int k = 0; for (; dir[k]; k++) p[k] = dir[k]; p[k++] = '/'; for (int i = 0; (p[k + i] = name[i]); i++) ;
	int fd = (int)tiny_sc(5 /* open */, p, 0x601 /* write, create, empty */, 0644); if (fd < 0) return -1;
	int ok = (int)tiny_sc(4, fd, b, n) == n; tiny_sc(6 /* close */, fd); return ok ? 0 : -1;
}
static int letters(const char *s, u16 *g, int max)		/* UTF-8 -> places in the font; 10.0 keeps accents apart from their letters */
{
	int nc = b16(font + 4), np = b16(font + 6), n = 0; const unsigned char *tab = font + 10, *pair = tab + 12 * nc; u32 last = 0;
	while (*s && n < max) {
		unsigned char c = (unsigned char)*s++; u32 u = c;
		if (c >= 0xf0) { u = '?'; while ((*s & 0xc0) == 0x80) s++; }
		else if (c >= 0xe0 && s[0] && s[1]) { u = (c & 15) << 12 | (s[0] & 63) << 6 | (s[1] & 63); s += 2; }
		else if (c >= 0xc0 && s[0]) { u = (c & 31) << 6 | (s[0] & 63); s += 1; }
		if (u >= 0x300 && u < 0x370) {
			for (int i = 0; n && i < np; i++) if (b16(pair + 6 * i) == last && b16(pair + 6 * i + 2) == u) { u32 w = b16(pair + 6 * i + 4); for (int k = 0; k < nc; k++) if (b16(tab + 12 * k) == w) { g[n - 1] = (u16)k; last = w; } break; }
			continue;
		}
		for (int k = 0; k < nc; k++) if (b16(tab + 12 * k) == u) { g[n++] = (u16)k; last = u; break; }
	}
	return n;
}
static int draw(const u16 *g, int n, int big)			/* 1, width, height, then a byte for each pixel; returns its size */
{
	const unsigned char *tab = font + 10; int h = big ? 24 : 12, m = big ? 2 : 1, w = 2 * m, x = m;
	for (int i = 0; i < n; i++) w += tab[12 * g[i] + 2 + big];
	if (5 + w * h > (int)sizeof pic) return 0;
	pic[0] = 1; pic[1] = w >> 8; pic[2] = w; pic[3] = 0; pic[4] = h; for (int i = 0; i < w * h; i++) pic[5 + i] = 0;
	for (int i = 0; i < n; i++) {
		const unsigned char *e = tab + 12 * g[i], *d = font + b32(e + 4 + 4 * big); int gw = e[2 + big];
		for (int y = 0; y < h; y++) for (int k = 0; k < gw; k++) pic[5 + y * w + x + k] = d[y * gw + k];
		x += gw;
	}
	return 5 + w * h;
}
static int name_it(const char *vol, const char *folder, const char *fontfile)
{
	int fd = (int)tiny_sc(5, fontfile, 0, 0), n = 0, k; if (fd < 0) return -1;
	while (n < (int)sizeof font && (k = (int)tiny_sc(3 /* read */, fd, font + n, sizeof font - n)) > 0) n += k;
	tiny_sc(6, fd); if (n < 100 || b32(font) != 0x544c464e /* TLFN */) return -1;
	const char *nm = vol; for (const char *p = vol; *p; p++) if (*p == '/' && p[1]) nm = p + 1;
	u16 g[48]; int c = letters(nm, g, 40); if (!c) c = letters(nm = "Mac OS X", g, 40);
	int a = draw(g, c, 0), bad = !a || put(folder, ".disk_label", pic, a); a = draw(g, c, 1); bad |= !a || put(folder, ".disk_label_2x", pic, a);
	return bad | put(folder, ".contentDetails", nm, slen(nm)) | put(folder, ".disk_label.contentDetails", nm, slen(nm));
}

struct attrlist { u16 bitmapcount, reserved; u32 commonattr, volattr, dirattr, fileattr, forkattr; };

int main(int argc, char **argv)
{
	if (argc != 2 && argc != 3) { out("usage: tlbless <volume mount point> [label.font]\n"); return 2; }
	char folder[512], file[512];
	const char *v = argv[1];
	int n = slen(v);
	if (n > 400) return 2;
	for (int i = 0; i <= n; i++) folder[i] = file[i] = v[i];
	const char *cs = "/System/Library/CoreServices", *be_ = "/System/Library/CoreServices/boot.efi";
	for (int i = 0; i <= slen(cs); i++) folder[n + i] = cs[i];
	for (int i = 0; i <= slen(be_); i++) file[n + i] = be_[i];
	if (argc == 3 && name_it(v, folder, argv[2])) out("tlbless: the disk's name for the start-up menu could not be written\n");	/* it starts without */
	u32 dir = inode(folder), fil = inode(file);
	if (!dir || !fil) { out("tlbless: "); out(dir ? file : folder); out(" not found\n"); return 1; }
	u32 fi[8] = { be(dir), be(fil), 0, 0, 0, be(dir), 0, 0 };
	struct attrlist al = { 5, 0, 0x00004000 /* ATTR_CMN_FNDRINFO */, 0x80000000 /* ATTR_VOL_INFO */, 0, 0, 0 };
	/* (int): the kernel leaves the upper half of the answer (edx) as it was, so a success could look negative ("failed, errno 0", Dec 27) */
	if ((int)tiny_sc(221 /* setattrlist */, v, &al, fi, sizeof fi, 0) < 0) {
		u32 why = (u32)tiny_err;
		out("tlbless: setattrlist failed, errno "); outn(why); out("\n"); return 1;
	}
	tiny_sc(36 /* sync */);
	out("tlbless: blessed "); out(v); out(" (folder "); outn(dir); out(", boot.efi "); outn(fil); out(")\n");
	return 0;
}
