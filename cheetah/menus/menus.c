/* tenlives-menus -- the Wi-Fi and battery menus of the TenLives menu bar (Cheetah x86, native i386, root).
 *
 * The kernel overlay (IOBootFramebuffer) draws the two status items left of the clock. Clicking one is taken away
 * from the window server and queued for this helper (kern.cheetah_ui, sysctl 68), which draws the menu -- in the
 * Mac's own Lucida Grande, read from /System/Library/Fonts -- and hands the picture back to the kernel to show.
 * While a menu or dialog is open every click and key comes here; closing it gives them back.
 *
 *  Battery: "95% Remaining" / "Charging" / "Battery Is Charged", "Power Source: Battery | Power Adapter", and
 *           Show > Icon Only / Time / Percentage (what the menu bar shows next to the battery).
 *  Wi-Fi:   "AirPort: On | Off", "Turn AirPort Off | On", the networks around (signal, lock, check on the one
 *           joined), "Join Other Network...". Locked networks ask for their password in a dialog; it is typed by the
 *           person at the Mac and handed to the driver (kern.cheetah_airport 0x40), like wifijoin. The network joined
 *           last is remembered in /private/etc/airport.conf (root 0600) and joined at startup.
 *
 * Settings: /Library/TenLives/menus.conf ("battery=time|percent|icon"). Log: /var/log/tenlives-menus.log.
 * Started (in the background, as root) by the LoginWatch startup item. */
#include "menus.h"

#ifdef HOST_TEST
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#endif

/* ------------------------------------------------------------------ platform */
static long long now_ms(void) { struct timeval t; gettimeofday(&t, 0); return (long long)t.tv_sec * 1000 + t.tv_usec / 1000; }
static void nap_ms(int ms) { struct timeval t = { ms / 1000, (ms % 1000) * 1000 }; select(0, 0, 0, 0, &t); }

static void logmsg(const char *a, const char *b)
{
	char buf[300]; int l = 0;
	for (const char *p = a; p && *p && l < 280; p++) buf[l++] = *p;
	for (const char *p = b; p && *p && l < 296; p++) buf[l++] = *p;
	buf[l++] = '\n';
#ifdef HOST_TEST
	fwrite(buf, 1, l, stderr);
#else
	int fd = open("/var/log/tenlives-menus.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd >= 0) { write(fd, buf, l); close(fd); }
#endif
}

struct rs { int ret, len; unsigned char data[120]; };
#ifndef HOST_TEST
static int ui_read(int *buf, int nints)
{
	int mib[2] = { 1, 68 }; size_t n = nints * sizeof(int);
	if (sysctl(mib, 2, buf, &n, 0, 0) < 0) return -1;
	return (int)(n / sizeof(int));
}
static int ui_cmd(int op, int a, int b, int c, int d, int e, const void *data, int len)
{
	int mib[2] = { 1, 68 };
	char *m = malloc(24 + len);
	if (!m) return -1;
	int h[6] = { op, a, b, c, d, e };
	memcpy(m, h, 24);
	if (len) memcpy(m + 24, data, len);
	int r = sysctl(mib, 2, 0, 0, m, 24 + len);
	free(m);
	return r;
}
static int power(int *pw)
{
	int mib[2] = { 1, 64 }; size_t n = 9 * sizeof(int);
	memset(pw, 0, 9 * sizeof(int));
	return sysctl(mib, 2, pw, &n, 0, 0);
}
static int airport(int cmd, const void *in, int inlen, struct rs *out)
{
	struct { int cmd, len; unsigned char data[120]; } q; int mib[2] = { 1, 62 }; size_t ol = sizeof *out;
	memset(&q, 0, sizeof q); memset(out, 0, sizeof *out);
	q.cmd = cmd; q.len = inlen; if (inlen) memcpy(q.data, in, inlen);
	return sysctl(mib, 2, out, &ol, &q, 8 + inlen);
}
#else
/* host test doubles */
static int fake_pw[9] = { 1, 95, 0, 0, 0, 0, 4750, 5000, -880 };
static int power(int *pw) { memcpy(pw, fake_pw, sizeof fake_pw); return 0; }
static int airport(int cmd, const void *in, int inlen, struct rs *out)
{
	static const char *nets[] = { "1. Nice View", "linksys", "Motorola", "TheNetwork", "BELL482" };
	static const int sig[] = { 80, 60, 45, 35, 50 }, lock[] = { 1, 1, 0, 0, 1 };
	memset(out, 0, sizeof *out);
	if (cmd == 13) { out->ret = 0x2000010a; return 0; }
	if (cmd == 18) { out->len = 56; out->data[3] = 4; strcpy((char *)out->data + 6, nets[0]); return 0; }
	if (cmd == 9) {
		const unsigned char *b = in; int i = b[3];
		if (i >= 5) { out->ret = 1; return 0; }
		out->len = 50; out->data[5] = 27 + sig[i] * 65 / 100; out->data[15] = lock[i] ? 0x10 : 0;
		out->data[17] = strlen(nets[i]); memcpy(out->data + 18, nets[i], strlen(nets[i]));
		return 0;
	}
	return 0;
}
#endif

/* ------------------------------------------------------------------ drawing */
static struct canvas cv_new(int w, int h) { struct canvas c = { w, h, calloc(w * h, 4) }; return c; }
static void cv_free(struct canvas *c) { free(c->px); c->px = 0; }
static void fill_rect(struct canvas *c, int x, int y, int w, int h, uint32_t rgb, int a)
{
	for (int yy = y; yy < y + h; yy++) for (int xx = x; xx < x + w; xx++) blend(c, xx, yy, rgb, a);
}
static int rr_cov(float px, float py, float x, float y, float w, float h, float rt, float rb)	/* rounded rect, 0..255 */
{
	float r = py < y + h / 2 ? rt : rb;
	float cx = px < x + r ? x + r : px > x + w - r ? x + w - r : px;
	float cy = py < y + r ? y + r : py > y + h - r ? y + h - r : py;
	if (px < x - 1 || px > x + w + 1 || py < y - 1 || py > y + h + 1) return 0;
	float d;
	if (cx == px && cy == py) {
		float e = px - x; if (x + w - px < e) e = x + w - px; if (py - y < e) e = py - y; if (y + h - py < e) e = y + h - py;
		d = -e;
	} else { float dx = px - cx, dy = py - cy; d = sqrt(dx * dx + dy * dy) - r; }
	float v = 0.5f - d;
	return v <= 0 ? 0 : v >= 1 ? 255 : (int)(v * 255);
}
static uint32_t mix(uint32_t a, uint32_t b, int t)	/* t 0..255 from a to b */
{
	uint32_t r = (((a >> 16) & 255) * (255 - t) + ((b >> 16) & 255) * t) / 255;
	uint32_t g = (((a >> 8) & 255) * (255 - t) + ((b >> 8) & 255) * t) / 255;
	uint32_t bl = ((a & 255) * (255 - t) + (b & 255) * t) / 255;
	return r << 16 | g << 8 | bl;
}
/* soft drop shadow of the rounded rectangle (x, y, w, h; corner radii rt top, rb bottom), m px wide, 2 px down;
 * drawn before the body, so the rounded corners show shadow and desktop, not a square notch */
static void shadow(struct canvas *c, int x, int y, int w, int h, int m, int rt, int rb, int maxa)
{
	y += 2;
	for (int yy = y - m; yy < y + h + m; yy++)
		for (int xx = x - m; xx < x + w + m; xx++) {
			float px = xx + 0.5f, py = yy + 0.5f, r = py < y + h / 2.0f ? rt : rb;
			float cx = px < x + r ? x + r : px > x + w - r ? x + w - r : px;
			float cy = py < y + r ? y + r : py > y + h - r ? y + h - r : py;
			float d;
			if (cx == px && cy == py) d = 0;
			else { float dx = px - cx, dy = py - cy; d = sqrt(dx * dx + dy * dy) - r; if (d < 0) d = 0; }
			if (d >= m) continue;
			float a = 1 - d / m; a = a * a;
			blend(c, xx, yy, 0, (int)(maxa * a));
		}
}
/* Aqua background: pinstripes */
static void aqua_body(struct canvas *c, int x, int y, int w, int h, int rt, int rb, uint32_t c1, uint32_t c2, int alpha)
{
	for (int yy = y; yy < y + h; yy++)
		for (int xx = x; xx < x + w; xx++) {
			int k = rr_cov(xx + 0.5f, yy + 0.5f, x, y, w, h, rt, rb);
			if (k) blend(c, xx, yy, ((yy - y) >> 1 & 1) ? c2 : c1, k * alpha / 255);	/* Aqua pinstripes: 2 px bands */
		}
}
static void aqua_blue(struct canvas *c, int x, int y, int w, int h)	/* selected menu item */
{
	for (int yy = 0; yy < h; yy++) {
		uint32_t col = mix(0x6195ee, 0x2259d0, yy * 255 / (h > 1 ? h - 1 : 1));
		fill_rect(c, x, y + yy, w, 1, col, 255);
	}
}

/* artwork from /Library/TenLives/HUDArt.bin (the user's own download; see tools/lionart): Wi-Fi bars 10-14 */
struct art { const uint8_t *ga; int w, h; };
static struct art arts[32];
static void load_art(void)
{
	int fd = open("/Library/TenLives/HUDArt.bin", O_RDONLY, 0);
	if (fd < 0) return;
	long n = (long)lseek(fd, 0, 2); lseek(fd, 0, 0);
	if (n < 16 || n > 4 << 20) { close(fd); return; }
	uint8_t *b = malloc(n); long got = 0;
	while (got < n) { long r = read(fd, b + got, n - got); if (r <= 0) break; got += r; }
	close(fd);
	if (got != n || memcmp(b, "TLHUDART", 8)) { free(b); return; }
#define LE(o) (b[o] | b[(o) + 1] << 8 | b[(o) + 2] << 16 | (uint32_t)b[(o) + 3] << 24)
	uint32_t cnt = LE(12);
	for (uint32_t i = 0; i < cnt && i < 32; i++) {
		uint32_t e = 16 + 16 * i, id = LE(e), w = LE(e + 4), h = LE(e + 8), off = LE(e + 12);
		if (id < 32 && w && h && w <= 400 && h <= 400 && off + w * h * 2 <= (uint32_t)n) { arts[id].ga = b + off; arts[id].w = w; arts[id].h = h; }
	}
#undef LE
}
static void draw_art(struct canvas *c, const struct art *a, int x, int y, int white)
{
	for (int yy = 0; yy < a->h; yy++)
		for (int xx = 0; xx < a->w; xx++) {
			const uint8_t *q = a->ga + 2 * (yy * a->w + xx);
			if (!q[1]) continue;
			if (white) { int a = q[1] * (255 - q[0]) / 255; a = a * a * a / 65025; if (a) blend(c, x + xx, y + yy, 0xffffff, a); }	/* ink only, edges thinned */
			else blend(c, x + xx, y + yy, q[0] * 0x010101u, q[1]);
		}
}
/* own Wi-Fi fan (no artwork): a wedge and three arcs, bars 0..4 lit */
static void fan(struct canvas *c, int x, int y, int bars, uint32_t ink)
{
	float cx = x + 9, cy = y + 13;
	for (int k = 0; k < 4; k++) {
		float pts[80]; int n = 0;
		float r0 = k == 0 ? 0 : 1.2f + 3.4f * k, r1 = k == 0 ? 3.4f : r0 + 2.2f;
		for (int i = 0; i <= 12; i++) { float t = (45 + 90.0f * i / 12) * 3.14159f / 180; pts[n++] = cx + r1 * tcos(t); pts[n++] = cy - r1 * tsin(t); }
		if (k == 0) { pts[n++] = cx; pts[n++] = cy; }
		else for (int i = 12; i >= 0; i--) { float t = (45 + 90.0f * i / 12) * 3.14159f / 180; pts[n++] = cx + r0 * tcos(t); pts[n++] = cy - r0 * tsin(t); }
		fill_poly(c, pts, n / 2, ink, k < bars ? 255 : 70);
	}
}
static void lock_icon(struct canvas *c, int x, int y, uint32_t ink)	/* 9 x 12 */
{
	fill_rect(c, x, y + 5, 9, 7, ink, 255);
	float pts[64]; int n = 0;
	for (int i = 0; i <= 10; i++) { float t = 3.14159f * i / 10; pts[n++] = x + 4.5f + 3.6f * tcos(t); pts[n++] = y + 4.5f - 3.6f * tsin(t); }
	pts[n++] = x + 0.9f; pts[n++] = y + 5.5f; pts[n++] = x + 2.3f; pts[n++] = y + 5.5f;
	for (int i = 10; i >= 0; i--) { float t = 3.14159f * i / 10; pts[n++] = x + 4.5f + 2.2f * tcos(t); pts[n++] = y + 4.5f - 2.2f * tsin(t); }
	pts[n++] = x + 6.7f; pts[n++] = y + 5.5f; pts[n++] = x + 8.1f; pts[n++] = y + 5.5f;
	fill_poly(c, pts, n / 2, ink, 255);
}
static void check_icon(struct canvas *c, int x, int y, uint32_t ink)	/* ~11 x 11, x,y top-left */
{
	float p[] = { x + 0.5f, y + 6.0f, x + 2.2f, y + 4.6f, x + 4.4f, y + 7.4f, x + 9.6f, y + 0.4f, x + 11.0f, y + 1.6f, x + 4.6f, y + 10.6f };
	fill_poly(c, p, 6, ink, 255);
}
static void arrow_icon(struct canvas *c, int x, int y, uint32_t ink)	/* submenu triangle, 6 x 9 */
{
	float p[] = { x, y, x + 6, y + 4.5f, x, y + 9 };
	fill_poly(c, p, 3, ink, 255);
}

/* ------------------------------------------------------------------ Mac OS X's own artwork
 * Buttons and text fields come from the pictures the system draws its own with: HIToolbox's Extras.rsrc on this Mac, resource
 * type 'pxm#' (big-endian: version 3, flags, bounds, depth 32, count at +22; masks, then count pictures of RGBA words, colour
 * already multiplied by alpha). The window's frame and shadow are the numbers measured on a real one (Finder's Connect to Server). */
#ifndef SYSROOT
#define SYSROOT ""
#endif
#define AQUA_FILE SYSROOT "/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/Resources/Extras.rsrc"
#define AIRPORT_ICON SYSROOT "/Applications/Dock Extras/Signal Strength.dock/Contents/Resources/English.lproj/AirPort.icns"
enum { PX_CAPS, PX_FILL, PX_ECORNER, PX_ETOP, PX_ESIDE, PX_BCAPS, PX_BFILL, PX_BAR, NPXM };
static struct pxm { int id, w, h, n; const uint8_t *px; } pxms[NPXM] = { { 2009 }, { 2010 }, { 2324 }, { 2325 }, { 2326 }, { 2800 }, { 2810 }, { 2820 } };
static struct canvas apIcon;				/* AirPort's icon, 64 x 64 */
static int rd16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint8_t *read_at(int fd, long off, long n)
{
	uint8_t *b = malloc(n); long got = 0;
	if (!b) return 0;
	lseek(fd, off, 0);
	while (got < n) { long r = read(fd, b + got, n - got); if (r <= 0) { free(b); return 0; } got += r; }
	return b;
}
static void load_aqua(void)
{
	int fd = open(AQUA_FILE, O_RDONLY, 0);
	if (fd < 0) return;
	uint8_t *h = read_at(fd, 0, 16), *m = 0;
	uint32_t data = h ? rd32(h) : 0, map = h ? rd32(h + 4) : 0, ml = h ? rd32(h + 12) : 0;
	if (h && ml > 30 && ml < 1 << 20) m = read_at(fd, map, ml);
	if (m) {
		uint32_t to = rd16(m + 24); int nt = rd16(m + to) + 1;
		for (int i = 0; i < nt; i++) {
			const uint8_t *t = m + to + 2 + 8 * i;
			if (memcmp(t, "pxm#", 4)) continue;
			int cnt = rd16(t + 4) + 1; const uint8_t *r = m + to + rd16(t + 6);
			for (int k = 0; k < cnt; k++, r += 12) for (int j = 0; j < NPXM; j++) if (rd16(r) == pxms[j].id) {
				long off = data + (rd32(r + 4) & 0xffffff); uint8_t *l = read_at(fd, off, 4), *d;
				uint32_t len = l ? rd32(l) : 0; free(l);
				if (len < 24 || len > 1 << 20 || !(d = read_at(fd, off + 4, len))) continue;
				int w = rd16(d + 10), hh = rd16(d + 8), n = rd16(d + 22); long need = (long)w * hh * 4 * n;
				if (rd16(d) != 3 || rd16(d + 12) != 32 || need <= 0 || need + 24 > (long)len) { free(d); continue; }
				pxms[j].w = w; pxms[j].h = hh; pxms[j].n = n; pxms[j].px = d + (len - need);
			}
		}
		free(m);
	}
	free(h); close(fd);
	/* the AirPort icon: 128 x 128 (it32: packed red, green, blue; t8mk: alpha), halved */
	if ((fd = open(AIRPORT_ICON, O_RDONLY, 0)) < 0) return;
	long n = (long)lseek(fd, 0, 2); uint8_t *b = n > 16 && n < 1 << 20 ? read_at(fd, 0, n) : 0; close(fd);
	const uint8_t *rgb = 0, *al = 0; long rl = 0;
	for (long o = 8; b && o + 8 <= n; ) {
		long l = rd32(b + o + 4); if (l < 8 || o + l > n) break;
		if (!memcmp(b + o, "it32", 4)) { rgb = b + o + 12; rl = l - 12; }
		if (!memcmp(b + o, "t8mk", 4) && l >= 8 + 16384) al = b + o + 8;
		o += l;
	}
	uint8_t *p = rgb && al ? calloc(3, 16384) : 0;
	if (p) {
		long i = 0, q = 0;
		while (i < rl && q < 3 * 16384) {
			int c = rgb[i++];
			if (c & 0x80) { int k = c - 125; if (i >= rl) break; while (k-- && q < 3 * 16384) p[q++] = rgb[i]; i++; }
			else { int k = c + 1; while (k-- && q < 3 * 16384 && i < rl) p[q++] = rgb[i++]; }
		}
		apIcon = cv_new(64, 64);
		for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
			uint32_t s[4] = { 0, 0, 0, 0 };
			for (int k = 0; k < 4; k++) { int at = (2 * y + (k >> 1)) * 128 + 2 * x + (k & 1), a = al[at]; s[3] += a; for (int z = 0; z < 3; z++) s[z] += p[z * 16384 + at] * a / 255; }
			apIcon.px[y * 64 + x] = (s[3] / 4) << 24 | (s[0] / 4) << 16 | (s[1] / 4) << 8 | s[2] / 4;
		}
		free(p);
	}
	free(b);
}
static void over_px(struct canvas *c, int x, int y, uint32_t p)	/* premultiplied ARGB over what is there */
{
	uint32_t a = p >> 24, k = 255 - a, d;
	if (!p || x < 0 || y < 0 || x >= c->w || y >= c->h) return;
	d = c->px[y * c->w + x];
	uint32_t o = 0;
	for (int s = 0; s < 32; s += 8) { uint32_t v = ((p >> s) & 255) + ((d >> s) & 255) * k / 255; o |= (v > 255 ? 255 : v) << s; }
	c->px[y * c->w + x] = o;
}
/* part (sx, sy, w, h) of picture f at (x, y); t of 256 parts of picture g mixed in */
static void pxm_draw(struct canvas *c, int id, int f, int g, int t, int sx, int sy, int w, int h, int x, int y)
{
	const struct pxm *p = &pxms[id];
	if (!p->px || f >= p->n || g >= p->n) return;
	for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < w; xx++) {
		long at = 4L * ((sy + yy) * p->w + sx + xx), fr = 4L * p->w * p->h;
		const uint8_t *a = p->px + f * fr + at, *b = p->px + g * fr + at; uint32_t v[4];
		for (int k = 0; k < 4; k++) v[k] = (a[k] * (256 - t) + b[k] * t) >> 8;
		over_px(c, x + xx, y + yy, v[3] << 24 | v[0] << 16 | v[1] << 8 | v[2]);
	}
}
enum { BTN_H = 20 };
enum { B_NORMAL, B_DEFAULT, B_DISABLED, B_PRESSED };	/* the pictures' order */
static void pill(struct canvas *c, int x, int y, int w, int h, int def, int pressed);
static void aqua_button(struct canvas *c, int x, int y, int w, const char *label, int st)
{
	int t = 0, g = st;
	if (st == B_DEFAULT) { t = (int)(128 - 128 * tcos((now_ms() % 1400) * 6.2831853f / 1400)); g = B_PRESSED; }	/* the pulse goes all the way to the dark blue and back */
	if (pxms[PX_CAPS].w == 40 && pxms[PX_FILL].w == 8) {
		pxm_draw(c, PX_CAPS, st, g, t, 0, 0, 20, 32, x - 6, y - 4);
		for (int k = x + 14; k < x + w - 14; k += 8) pxm_draw(c, PX_FILL, st, g, t, 0, 0, x + w - 14 - k < 8 ? x + w - 14 - k : 8, 32, k, y - 4);
		pxm_draw(c, PX_CAPS, st, g, t, 20, 0, 20, 32, x + w - 14, y - 4);
	} else pill(c, x, y, w, BTN_H, st == B_DEFAULT, st == B_PRESSED);
	draw_text(c, x + (int)((w - text_width(label, 13)) / 2), y + 15, label, 13, st == B_DISABLED ? 0x7f7f7f : 0x000000, 255);
}
/* a window as Mac OS X 10.0 draws an active dialog: body w x h (title bar included) at (x, y) */
enum { TITLE_H = 23 };
static int sh_at(int t)			/* the shadow's strength t pixels outside its edge */
{
	static const uint8_t s[] = { 174, 167, 159, 150, 141, 131, 119, 107, 96, 83, 73, 61, 52, 44, 36, 29, 22, 17, 12, 8, 4, 2, 1 };
	return t < -10 ? 191 : t < -7 ? 174 + (-7 - t) * 5 : t > 15 ? 0 : s[t + 7];
}
static void aqua_window(struct canvas *c, int x, int y, int w, int h, const char *title)
{
	static const uint8_t bar[TITLE_H] = { 0xc1, 0xff, 0xff, 0xf1, 0xea, 0xf1, 0xfe, 0xf0, 0xe9, 0xef, 0xfd, 0xee, 0xe6, 0xec, 0xf8, 0xe8, 0xe0, 0xe4, 0xef, 0xe1, 0xd9, 0xde, 0x7f },
		body[4] = { 0xf1, 0xff, 0xf1, 0xea };
	static const signed char side[4] = { 10, 2, -2, -2 };
	for (int yy = 0; yy < c->h; yy++) for (int xx = 0; xx < c->w; xx++) {		/* the shadow lies 8 pixels lower */
		int l = x - xx, r = xx - (x + w - 1), u = y + 8 - yy, d = yy - (y + h - 1 + 8), a = sh_at(l > r ? l : r) * sh_at(u > d ? u : d) / 191;
		if (a) over_px(c, xx, yy, (uint32_t)a << 24);
	}
	for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < w; xx++) {
		int v = yy < TITLE_H ? bar[yy] : body[(yy - TITLE_H) & 3], e = xx < w - 1 - xx ? xx : w - 1 - xx, k = 255;
		if (yy < 6) {							/* round corners at the top, with a gray line around them */
			if (!(k = rr_cov(xx + 0.5f, yy + 0.5f, 0, 0, w, h, 5, 0))) continue;
			blend(c, x + xx, y + yy, 0xc1c1c1, k);
			if (!(k = rr_cov(xx + 0.5f, yy + 0.5f, 0, 1, w, h - 1, 5, 0)) || !yy) continue;
		}
		if (e < 4 && yy && yy != TITLE_H - 1) { v += side[e]; if (v > 255) v = 255; }
		blend(c, x + xx, y + yy, v * 0x010101u, k);
	}
	draw_text(c, x + (int)((w - text_width(title, 13)) / 2), y + 17, title, 13, 0x000000, 255);
}

/* ------------------------------------------------------------------ state */
enum { FONT = 14, ROW = 20, SEP = 12, PADV = 4, SHL = 10, SHR = 10, SHB = 14 };
enum { K_NORMAL, K_LABEL, K_SEP };
enum { ID_NONE, ID_SHOW, ID_ICON, ID_TIME, ID_PCT, ID_AIR_TOGGLE, ID_NET, ID_OTHER };
struct item { char text[100]; int kind, id, check, sub, lock, bars, arg; };
struct menu {
	struct item it[40]; int n;
	int on, surf, x, y, w, h;		/* body position on screen, size */
	int hover;
	struct canvas cv;
};
#define AIR_OFF "/Library/TenLives/airport.off"
static struct menu M[2];			/* 0: the menu, 1: Battery's Show submenu */
static int openItem;				/* 1 Wi-Fi, 2 battery, 0 none */
static int sw = 1440, sh = 900;			/* screen */
static int wifiR[4], battR[4];
static int capture;

/* battery */
static int batMode = 1;				/* 0 icon only, 1 time, 2 percentage */
static int pw[9];
static double curAvg; static int curN;
static int pctHist[64]; static long long pctT[64]; static int pctN;

/* Wi-Fi */
struct net { char ssid[34]; int sig, lock; };
static struct net nets[24]; static int nnets;
static int airOn = 1, joinedNow; static char joinedSsid[34];
static long long scanAt;

/* dialog */
static struct {
	int on, other, focus, busy, failed;
	char ssid[34], pass[66];
	int x, y, w, h;
	int pid, pipefd;
	long long started;
	struct canvas cv;
	int hoverBtn, pressBtn;
} D;

static void save_conf(void)
{
#ifndef HOST_TEST
	int fd = open("/Library/TenLives/menus.conf", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return;
	const char *s = batMode == 0 ? "battery=icon\n" : batMode == 2 ? "battery=percent\n" : "battery=time\n";
	write(fd, s, strlen(s)); close(fd);
#endif
}
static void load_conf(void)
{
	char b[200]; int fd = open("/Library/TenLives/menus.conf", O_RDONLY, 0);
	if (fd < 0) return;
	long n = read(fd, b, sizeof b - 1); close(fd);
	if (n <= 0) return;
	b[n] = 0;
	if (strstr(b, "battery=icon")) batMode = 0; else if (strstr(b, "battery=percent")) batMode = 2; else if (strstr(b, "battery=time")) batMode = 1;
}

/* ------------------------------------------------------------------ battery */
static void fmt_int(char *o, int v) { char t[12]; int n = 0; if (v < 0) { *o++ = '-'; v = -v; } do t[n++] = '0' + v % 10; while (v /= 10); while (n) *o++ = t[--n]; *o = 0; }
static int minutes_left(void)	/* -1 = still calculating */
{
	if (!pw[0]) return -1;
	int rem = pw[6], full = pw[7];
	if (curN >= 2 && full > 0) {
		double c = curAvg;
		if (pw[3] && pw[2] && c > 50) return (int)((full - rem) * 60.0 / c);	/* until full */
		if (!pw[3] && c < -50) return (int)(rem * 60.0 / -c);			/* until empty */
	}
	/* no current from the SMC: from how fast the percentage moved (10 minutes or more of history) */
	if (pctN >= 2 && !pw[3]) {
		int i0 = 0; long long dt = pctT[pctN - 1] - pctT[i0];
		int dp = pctHist[i0] - pctHist[pctN - 1];
		if (dt >= 600000 && dp > 0) return (int)(pw[1] * (dt / 60000.0) / dp);
	}
	return -1;
}
static void hm(char *o, int m) { fmt_int(o, m / 60); o += strlen(o); *o++ = ':'; *o++ = '0' + (m % 60) / 10; *o++ = '0' + m % 10; *o = 0; }
static void battery_label(char *o)
{
	o[0] = 0;
	if (!pw[0] || batMode == 0) return;
	if (batMode == 2) { fmt_int(o, pw[1]); strcat(o, "%"); return; }
	if (pw[3] && !pw[2]) { strcpy(o, pw[1] >= 95 ? "(Charged)" : "(Not Charging)"); return; }
	int m = minutes_left();
	if (m < 0 || m > 99 * 60) { strcpy(o, "(Calculating\xE2\x80\xA6)"); return; }
	o[0] = '('; hm(o + 1, m); strcat(o, ")");
}
static void build_battery_menu(struct menu *m)
{
	m->n = 0;
	struct item *it;
	char t[100];
	it = &m->it[m->n++]; memset(it, 0, sizeof *it); it->kind = K_LABEL;
	if (!pw[0]) strcpy(it->text, "No Battery");
	else if (pw[3] && !pw[2] && pw[1] >= 95) strcpy(it->text, "Battery Is Charged");
	else if (pw[3] && !pw[2]) { fmt_int(t, pw[1]); strcpy(it->text, "Not Charging ("); strcat(it->text, t); strcat(it->text, "%)"); }
	else if (pw[3] && pw[2]) { fmt_int(t, pw[1]); strcpy(it->text, "Charging ("); strcat(it->text, t); strcat(it->text, "%)"); }
	else { fmt_int(t, pw[1]); strcpy(it->text, t); strcat(it->text, "% Remaining"); }
	it = &m->it[m->n++]; memset(it, 0, sizeof *it); it->kind = K_LABEL;
	strcpy(it->text, pw[3] ? "Power Source: Power Adapter" : "Power Source: Battery");
	it = &m->it[m->n++]; memset(it, 0, sizeof *it); it->kind = K_SEP;
	it = &m->it[m->n++]; memset(it, 0, sizeof *it); strcpy(it->text, "Show"); it->id = ID_SHOW; it->sub = 1;
}
static void build_show_menu(struct menu *m)
{
	static const char *t[3] = { "Icon Only", "Time", "Percentage" };
	m->n = 0;
	for (int i = 0; i < 3; i++) {
		struct item *it = &m->it[m->n++]; memset(it, 0, sizeof *it);
		strcpy(it->text, t[i]); it->id = ID_ICON + i; it->check = batMode == i;
	}
}

/* ------------------------------------------------------------------ Wi-Fi */
static int be16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static void wifi_refresh(int startScan)
{
	struct rs r;
	airport(13, 0, 0, &r);
	airOn = r.ret != 0x2000010b;
	joinedNow = 0; joinedSsid[0] = 0;
	if (airport(18, 0, 0, &r) == 0 && r.len >= 40 && r.data[3] == 4) { joinedNow = 1; memcpy(joinedSsid, r.data + 6, 33); joinedSsid[33] = 0; }
	if (!airOn) { nnets = 0; return; }
	if (startScan && !joinedNow && now_ms() - scanAt > 8000) { airport(8, 0, 0, &r); scanAt = now_ms(); }
	nnets = 0;
	for (int i = 0; i < 64 && nnets < 24; i++) {
		unsigned char idx[4] = { 0, 0, 0, (unsigned char)i };
		if (airport(9, idx, 4, &r) < 0 || r.ret != 0 || r.len < 50) break;
		int l = be16(r.data + 16); if (l <= 0 || l > 32) continue;
		char s[34]; memcpy(s, r.data + 18, l); s[l] = 0;
		int ok = 0; for (int k = 0; k < l; k++) if ((unsigned char)s[k] >= 0x20) ok = 1;
		if (!ok) continue;
		int sig = (be16(r.data + 4) - 27) * 100 / 65, lock = (be16(r.data + 14) & 0x10) != 0, dup = -1;
		for (int k = 0; k < nnets; k++) if (!strcmp(nets[k].ssid, s)) dup = k;
		if (dup >= 0) { if (sig > nets[dup].sig) nets[dup].sig = sig; continue; }
		strcpy(nets[nnets].ssid, s); nets[nnets].sig = sig; nets[nnets].lock = lock; nnets++;
	}
	for (int i = 0; i < nnets; i++)		/* joined first, then strongest */
		for (int j = i + 1; j < nnets; j++) {
			int ai = !strcmp(nets[i].ssid, joinedSsid), aj = !strcmp(nets[j].ssid, joinedSsid);
			if (aj > ai || (aj == ai && nets[j].sig > nets[i].sig)) { struct net t = nets[i]; nets[i] = nets[j]; nets[j] = t; }
		}
}
static int bars_for(int sig) { return sig >= 70 ? 4 : sig >= 45 ? 3 : sig >= 25 ? 2 : 1; }
static void build_wifi_menu(struct menu *m)
{
	struct item *it;
	m->n = 0;
	it = &m->it[m->n++]; memset(it, 0, sizeof *it); it->kind = K_LABEL; strcpy(it->text, airOn ? "AirPort: On" : "AirPort: Off");
	it = &m->it[m->n++]; memset(it, 0, sizeof *it); strcpy(it->text, airOn ? "Turn AirPort Off" : "Turn AirPort On"); it->id = ID_AIR_TOGGLE;
	if (airOn) {
		it = &m->it[m->n++]; memset(it, 0, sizeof *it); it->kind = K_SEP;
		if (!nnets) { it = &m->it[m->n++]; memset(it, 0, sizeof *it); it->kind = K_LABEL; strcpy(it->text, "Looking for Networks\xE2\x80\xA6"); }
		for (int i = 0; i < nnets && m->n < 34; i++) {
			it = &m->it[m->n++]; memset(it, 0, sizeof *it);
			strcpy(it->text, nets[i].ssid); it->id = ID_NET; it->arg = i;
			it->check = joinedNow && !strcmp(nets[i].ssid, joinedSsid);
			it->lock = nets[i].lock; it->bars = bars_for(nets[i].sig);
		}
		it = &m->it[m->n++]; memset(it, 0, sizeof *it); it->kind = K_SEP;
		it = &m->it[m->n++]; memset(it, 0, sizeof *it); strcpy(it->text, "Join Other Network\xE2\x80\xA6"); it->id = ID_OTHER;
	}
}

/* ------------------------------------------------------------------ menu layout + drawing */
static int item_h(const struct item *it) { return it->kind == K_SEP ? SEP : ROW; }
static void layout(struct menu *m, int anchorX, int anchorY, int rightOf)
{
	int w = 0, h = PADV * 2;
	for (int i = 0; i < m->n; i++) {
		struct item *it = &m->it[i];
		int iw = 22 + (int)(text_width(it->text, FONT) + 0.99f) + 22;
		if (it->sub) iw += 18;
		if (it->id == ID_NET) iw += 46;
		if (iw > w) w = iw;
		h += item_h(it);
	}
	if (w < 170) w = 170;
	if (w > 420) w = 420;
	m->w = w; m->h = h;
	int x = anchorX, y = anchorY;
	if (rightOf) { if (x + w > sw - 4) x = rightOf - w - 1; }		/* a submenu that does not fit goes left */
	else if (x + w > sw - 2) x = sw - 2 - w;
	if (x < 2) x = 2;
	m->x = x; m->y = y;
}
static void render_menu(struct menu *m, int top)
{
	cv_free(&m->cv);
	m->cv = cv_new(m->w + SHL + SHR, m->h + SHB + (top ? 0 : 8));
	struct canvas *c = &m->cv;
	int bx = SHL, by = top ? 0 : 8;
	shadow(c, bx, by, m->w, m->h, 9, top ? 0 : 6, 6, 60);
	aqua_body(c, bx, by, m->w, m->h, top ? 0 : 6, 6, 0xffffff, 0xf3f3f3, 255);	/* opaque: the desktop showed through */
	int y = by + PADV;
	for (int i = 0; i < m->n; i++) {
		struct item *it = &m->it[i];
		int ih = item_h(it), hi = i == m->hover && it->kind == K_NORMAL;
		if (it->kind == K_SEP) { fill_rect(c, bx + 1, y + SEP / 2, m->w - 2, 1, 0xd9d9d9, 255); y += ih; continue; }
		if (hi) aqua_blue(c, bx, y, m->w, ih);
		uint32_t ink = hi ? 0xffffff : it->kind == K_LABEL ? 0x8c8c8c : 0x000000;
		if (it->check) check_icon(c, bx + 7, y + 4, ink);
		draw_text(c, bx + 22, y + 15, it->text, FONT, ink, 255);
		if (it->sub) arrow_icon(c, bx + m->w - 16, y + 6, ink);
		if (it->id == ID_NET) {
			int rx = bx + m->w - 30;
			const struct art *a = arts[10 + it->bars].ga ? &arts[10 + it->bars] : 0;
			if (a) draw_art(c, a, rx, y + (ih - a->h) / 2, hi);
			else fan(c, rx, y + 2, it->bars, ink);
			if (it->lock) lock_icon(c, rx - 15, y + 4, ink);
		}
		y += ih;
	}
}
static int menu_hit(struct menu *m, int x, int y)	/* item index under (x, y) (screen), -1 = none, -2 = outside */
{
	if (!m->on || x < m->x || x >= m->x + m->w || y < m->y || y >= m->y + m->h) return -2;
	int yy = m->y + PADV;
	for (int i = 0; i < m->n; i++) {
		int ih = item_h(&m->it[i]);
		if (y >= yy && y < yy + ih) return m->it[i].kind == K_NORMAL ? i : -1;
		yy += ih;
	}
	return -1;
}

/* ------------------------------------------------------------------ dialog */
static void pill(struct canvas *c, int x, int y, int w, int h, int def, int pressed)
{
	for (int yy = 0; yy < h; yy++)
		for (int xx = 0; xx < w; xx++) {
			int k = rr_cov(x + xx + 0.5f, y + yy + 0.5f, x, y, w, h, h / 2.0f, h / 2.0f);
			if (!k) continue;
			int t = yy * 255 / (h - 1);
			uint32_t col;
			if (def) col = t < 128 ? mix(0xb7d4fa, 0x6aa2ef, t * 2) : mix(0x3d7fe3, 0x8fc0f7, (t - 128) * 2);
			else col = t < 128 ? mix(0xffffff, 0xf0f0f0, t * 2) : mix(0xe2e2e2, 0xfafafa, (t - 128) * 2);
			if (pressed) col = mix(col, 0x000000, 50);
			int edge = rr_cov(x + xx + 0.5f, y + yy + 0.5f, x + 1, y + 1, w - 2, h - 2, h / 2.0f - 1, h / 2.0f - 1);
			blend(c, x + xx, y + yy, def ? 0x2a5bb0 : 0x8a8a8a, k);
			if (edge) blend(c, x + xx, y + yy, col, edge);
		}
}
static void field(struct canvas *c, int x, int y, int w, int h, const char *txt, int secret, int focus, int caret)
{
	if (focus) fill_rect(c, x - 3, y - 3, w + 6, h + 6, 0x7f7f7f, 255);	/* 10.0's keyboard focus: a plain gray frame */
	fill_rect(c, x, y, w, h, 0xffffff, 255);
	if (pxms[PX_ECORNER].w == 6 && pxms[PX_ETOP].w == 8 && pxms[PX_ESIDE].h == 8) {
		for (int k = 0; k < 4; k++) pxm_draw(c, PX_ECORNER, 0, 0, 0, k & 1 ? 3 : 0, k & 2 ? 3 : 0, 3, 3, k & 1 ? x + w - 3 : x, k & 2 ? y + h - 3 : y);
		for (int k = 3; k < w - 3; k++) { pxm_draw(c, PX_ETOP, 0, 0, 0, 0, 0, 1, 3, x + k, y); pxm_draw(c, PX_ETOP, 0, 0, 0, 0, 3, 1, 3, x + k, y + h - 3); }
		for (int k = 3; k < h - 3; k++) { pxm_draw(c, PX_ESIDE, 0, 0, 0, 0, 0, 3, 1, x, y + k); pxm_draw(c, PX_ESIDE, 0, 0, 0, 3, 0, 3, 1, x + w - 3, y + k); }
	} else { fill_rect(c, x, y, w, 1, 0x7c7c7c, 255); fill_rect(c, x, y + h - 1, w, 1, 0xcfcfcf, 255); fill_rect(c, x, y, 1, h, 0xb9b9b9, 255); fill_rect(c, x + w - 1, y, 1, h, 0xb9b9b9, 255); }
	char shown[140]; int n = 0;
	if (secret) { for (const char *p = txt; *p && n < 130; p++) { shown[n++] = (char)0xE2; shown[n++] = (char)0x80; shown[n++] = (char)0xA2; } }
	else for (const char *p = txt; *p && n < 130; p++) shown[n++] = *p;
	shown[n] = 0;
	float tw = text_width(shown, 13);
	float tx = x + 5;
	if (tx + tw > x + w - 6) tx = x + w - 6 - tw;		/* long text: show its end */
	struct canvas sub = { c->w, c->h, c->px };
	draw_text(&sub, tx, y + h - 7, shown, 13, 0x000000, 255);
	if (focus && caret) fill_rect(c, (int)(tx + tw) + 1, y + 4, 1, h - 8, 0x000000, 255);
}
enum { DW = 440, DL = 16, DT = 8, DB = 26, DFX = 188 };		/* the picture's margins around the window: left / right, top, bottom; where the fields start */
static void dialog_layout(void)
{
	D.w = DW; D.h = TITLE_H + (D.other ? 176 : 150);
	D.x = (sw - D.w) / 2; D.y = sh / 5;
}
/* rects (dialog coordinates) */
static void btn_rect(int which, int *r)	/* 0 cancel, 1 join */
{
	int bw = 76;
	r[0] = which ? D.w - 24 - bw : D.w - 24 - bw - 13 - bw; r[1] = D.h - 20 - BTN_H; r[2] = bw; r[3] = BTN_H;
}
static void field_rect(int which, int *r)	/* 0 name (Join Other), 1 password */
{
	int y0 = TITLE_H + (D.other ? 46 : 62);
	r[0] = DFX; r[2] = D.w - DFX - 24; r[3] = 22;
	r[1] = D.other ? (which == 0 ? y0 : y0 + 34) : y0;
}
static void render_dialog(void)
{
	static struct canvas base;		/* everything that does not change while the window is open */
	static int baseW, baseH;
	int ox = DL, oy = DT, r[4];
	if (!base.px || baseW != D.w || baseH != D.h) {
		cv_free(&base); base = cv_new(D.w + 2 * DL, D.h + DT + DB); baseW = D.w; baseH = D.h;
		aqua_window(&base, ox, oy, D.w, D.h, "Join Network");
		if (apIcon.px) for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) over_px(&base, ox + 24 + x, oy + TITLE_H + 14 + y, apIcon.px[y * 64 + x]);
	}
	if (!D.cv.px || D.cv.w != base.w || D.cv.h != base.h) { cv_free(&D.cv); D.cv = cv_new(base.w, base.h); }
	struct canvas *c = &D.cv;
	memcpy(c->px, base.px, (size_t)base.w * base.h * 4);
	char line[160]; int tx = ox + 108;
	if (D.other) draw_text(c, tx, oy + TITLE_H + 28, "Enter the network you want to join.", 13, 0x000000, 255);
	else {
		strcpy(line, "The network \xE2\x80\x9C"); strcat(line, D.ssid); strcat(line, "\xE2\x80\x9D");
		draw_text(c, tx, oy + TITLE_H + 28, line, 13, 0x000000, 255);
		draw_text(c, tx, oy + TITLE_H + 46, "requires a password.", 13, 0x000000, 255);
	}
	if (D.other) {
		field_rect(0, r);
		draw_text(c, ox + r[0] - 9 - text_width("Name:", 13), oy + r[1] + 15, "Name:", 13, 0x000000, 255);
		field(c, ox + r[0], oy + r[1], r[2], r[3], D.ssid, 0, D.focus == 0 && !D.busy, (now_ms() / 500) & 1);
	}
	field_rect(1, r);
	draw_text(c, ox + r[0] - 9 - text_width("Password:", 13), oy + r[1] + 15, "Password:", 13, 0x000000, 255);
	field(c, ox + r[0], oy + r[1], r[2], r[3], D.pass, 1, D.focus == 1 && !D.busy, (now_ms() / 500) & 1);
	if (D.other && !D.failed) draw_text(c, ox + r[0] - 3, oy + r[1] + 38, "Leave this empty for an open network.", 11, 0x404040, 255);
	if (D.busy) draw_text(c, ox + 24, oy + D.h - 25, "Joining\xE2\x80\xA6", 13, 0x000000, 255);
	else if (D.failed) {	/* any reason, not only a wrong password */
		draw_text(c, ox + 24, oy + D.h - 33, "Could not join the network.", 11, 0x000000, 255);
		draw_text(c, ox + 24, oy + D.h - 18, "Try again, or check the password.", 11, 0x000000, 255);
	}
	btn_rect(0, r); aqua_button(c, ox + r[0], oy + r[1], r[2], "Cancel", D.pressBtn == 1 ? B_PRESSED : B_NORMAL);
	btn_rect(1, r); aqua_button(c, ox + r[0], oy + r[1], r[2], "Join", D.busy || !D.ssid[0] ? B_DISABLED : D.pressBtn == 2 ? B_PRESSED : D.pressBtn == 1 ? B_NORMAL : B_DEFAULT);
}

/* ------------------------------------------------------------------ showing things */
#ifdef HOST_TEST
static struct canvas screen;
static void show_surface(int id, struct canvas *c, int x, int y) { (void)id; (void)c; (void)x; (void)y; }
static void hide_surface(int id) { (void)id; }
static void set_hilite(int which) { (void)which; }
static void release_input(void) {}
static void keys_to_us(int on) { (void)on; }
#else
static void show_surface(int id, struct canvas *c, int x, int y) { ui_cmd(1, id, x, y, c->w, c->h, c->px, c->w * c->h * 4); }
static void hide_surface(int id) { ui_cmd(1, id, 0, 0, 0, 0, 0, 0); }
static void set_hilite(int which) { ui_cmd(4, which, 0, 0, 0, 0, 0, 0); }
static void release_input(void) { ui_cmd(2, 0, 0, 0, 0, 0, 0, 0); }
static void keys_to_us(int on) { ui_cmd(3, on, 0, 0, 0, 0, 0, 0); }
#endif

static void show_menu(int k)
{
	struct menu *m = &M[k];
	render_menu(m, k == 0);
	show_surface(k, &m->cv, m->x - SHL, m->y - (k == 0 ? 0 : 8));
}
static void close_sub(void) { if (M[1].on) { M[1].on = 0; hide_surface(1); } }
static void close_menus(void)
{
	close_sub();
	if (M[0].on) { M[0].on = 0; hide_surface(0); }
	openItem = 0;
	set_hilite(0);
	if (!D.on) { release_input(); capture = 0; }
}
static void open_menu(int which)
{
	close_sub();
	openItem = which;
	struct menu *m = &M[0];
	if (which == 1) { wifi_refresh(1); build_wifi_menu(m); layout(m, wifiR[0], 22, 0); }
	else { power(pw); build_battery_menu(m); layout(m, battR[0], 22, 0); }
	m->hover = -1; m->on = 1;
	set_hilite(which);
	show_menu(0);
	capture = 1;
}
static void open_sub(void)
{
	struct menu *s = &M[1], *m = &M[0];
	if (s->on) return;
	build_show_menu(s);
	int y = m->y + PADV;
	for (int i = 0; i < m->n && m->it[i].id != ID_SHOW; i++) y += item_h(&m->it[i]);
	layout(s, m->x + m->w - 3, y - PADV, m->x + 3);
	s->hover = -1; s->on = 1;
	show_menu(1);
}

/* ------------------------------------------------------------------ joining */
static int saved_network(char *ssid, char *pass)
{
	char b[120]; int f = open("/private/etc/airport.conf", O_RDONLY, 0), n, i = 0, k = 0;
	if (f < 0) return -1;
	n = read(f, b, sizeof b - 1); close(f);
	if (n <= 0) return -1;
	b[n] = 0;
	while (i < n && b[i] != '\n' && k < 32) ssid[k++] = b[i++];
	ssid[k] = 0; if (i < n) i++;
	k = 0;
	while (i < n && b[i] != '\n' && k < 64) pass[k++] = b[i++];
	pass[k] = 0;
	memset(b, 0, sizeof b);
	return ssid[0] ? 0 : -1;
}
#ifndef HOST_TEST
static void run_tool(const char *path, char *const argv[])
{
	pid_t p = fork();
	if (p == 0) { char *envp[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", 0 }; execve(path, argv, envp); _exit(127); }
	if (p > 0) wait4(p, 0, 0, 0);
}
/* child process: join, wait for it, get an address, remember the network. exit 0 = joined */
static void join_child(const char *ssid, const char *pass)
{
	struct rs r;
	airport(12, "\0\0\0\1", 4, &r);
	unsigned char req[100]; memset(req, 0, sizeof req);
	memcpy(req, ssid, strlen(ssid)); memcpy(req + 34, pass, strlen(pass));
	airport(0x40, req, 100, &r);
	memset(req, 0, sizeof req);
	for (int i = 0; i < 20; i++) {
		airport(18, 0, 0, &r);
		if (r.len >= 4 && r.data[3] == 4 && !strncmp((char *)r.data + 6, ssid, 32)) {
			int f = open("/private/etc/airport.conf.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0600);
			if (f >= 0) { write(f, ssid, strlen(ssid)); write(f, "\n", 1); write(f, pass, strlen(pass)); write(f, "\n", 1); fsync(f); close(f); rename("/private/etc/airport.conf.tmp", "/private/etc/airport.conf"); }
			if (fork() > 0) _exit(0);		/* joined: the dialog closes now, the address is asked for behind it */
			char *up[] = { "ifconfig", "en1", "up", 0 };
			char *dhcp[] = { "ipconfig", "set", "en1", "DHCP", 0 };
			run_tool("/sbin/ifconfig", up);
			run_tool("/usr/sbin/ipconfig", dhcp);
			_exit(0);
		}
		nap_ms(1000);
	}
	_exit(1);
}
#endif
static void start_join(const char *ssid, const char *pass)
{
	logmsg("joining ", ssid);
#ifndef HOST_TEST
	pid_t p = fork();
	if (p == 0) { join_child(ssid, pass); _exit(1); }
	D.pid = p > 0 ? p : 0;
#else
	D.pid = 0;
#endif
	D.started = now_ms();
}
static void open_dialog(int other, const char *ssid)
{
	memset(D.ssid, 0, sizeof D.ssid); memset(D.pass, 0, sizeof D.pass);
	D.other = other; D.focus = other ? 0 : 1; D.busy = D.failed = 0; D.pressBtn = 0;
	if (ssid) strncpy(D.ssid, ssid, 32);
	D.on = 1;
	dialog_layout();
	render_dialog();
	show_surface(2, &D.cv, D.x - DL, D.y - DT);
	keys_to_us(1);
	capture = 1;
}
static void close_dialog(void)
{
	memset(D.pass, 0, sizeof D.pass);
	D.on = 0; D.busy = 0; D.pid = 0;
	hide_surface(2);
	keys_to_us(0);
	if (!M[0].on) { release_input(); capture = 0; }
}
#ifndef HOST_TEST
/* Joins that have ended, the dialog's and those started from the menu. The only place that collects them: a second wait for "any child" at the
 * end of the main loop often got the dialog's join first, and the box said "Joining..." for good (Dec 27). */
static void reap_joins(void)
{
	int st, p;
	while ((p = wait4(-1, &st, 1 /* WNOHANG */, 0)) > 0) {
		if (p != D.pid) continue;
		D.pid = 0;
		if (!D.on || !D.busy) continue;
		if (((st >> 8) & 255) == 0 && (st & 127) == 0) { logmsg("joined", 0); close_dialog(); }
		else { D.busy = 0; D.failed = 1; memset(D.pass, 0, sizeof D.pass); logmsg("join failed", 0); }
	}
}
#endif
static void dialog_submit(void)
{
	if (D.busy) return;
	if (!D.ssid[0]) return;
	D.busy = 1; D.failed = 0;
	start_join(D.ssid, D.pass);
}

static void activate(struct menu *m, int i)
{
	struct item *it = &m->it[i];
	switch (it->id) {
	case ID_ICON: case ID_TIME: case ID_PCT:
		batMode = it->id - ID_ICON; save_conf(); close_menus(); break;
	case ID_AIR_TOGGLE: {
		struct rs r; int on = !airOn;
		unsigned char v[4] = { 0, 0, 0, (unsigned char)on };
		close_menus();
		airport(12, v, 4, &r);
		if (on) unlink(AIR_OFF); else { int f = open(AIR_OFF, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f >= 0) close(f); }	/* the startup item switches it on unless this is there */
		logmsg(on ? "AirPort on" : "AirPort off", 0);
		if (on) { char s[34], p[66]; if (saved_network(s, p) == 0) start_join(s, p); memset(p, 0, sizeof p); D.pid = 0; }
		break;
	}
	case ID_NET: {
		struct net *n = &nets[it->arg];
		char ssid[34]; strcpy(ssid, n->ssid);
		close_menus();
		if (joinedNow && !strcmp(ssid, joinedSsid)) break;
		char s[34], p[66];
		if (!n->lock) { start_join(ssid, ""); D.pid = 0; }
		else if (saved_network(s, p) == 0 && !strcmp(s, ssid)) { start_join(ssid, p); D.pid = 0; }
		else open_dialog(0, ssid);
		memset(p, 0, sizeof p);
		break;
	}
	case ID_OTHER: close_menus(); open_dialog(1, 0); break;
	default: break;
	}
}

/* ------------------------------------------------------------------ input */
static int dlg_hit_btn(int x, int y)
{
	int r[4];
	for (int k = 0; k < 2; k++) { btn_rect(k, r); if (x >= D.x + r[0] && x < D.x + r[0] + r[2] && y >= D.y + r[1] && y < D.y + r[1] + r[3]) return k + 1; }
	return 0;
}
static int dlg_hit_field(int x, int y)
{
	int r[4];
	for (int k = D.other ? 0 : 1; k < 2; k++) { field_rect(k, r); if (x >= D.x + r[0] && x < D.x + r[0] + r[2] && y >= D.y + r[1] && y < D.y + r[1] + r[3]) return k; }
	return -1;
}
static int downOnItem;					/* the press that opened the menu was on the item */
static void on_mouse(int down, int x, int y)
{
	if (D.on) {
		if (down) {
			int b = dlg_hit_btn(x, y), f = dlg_hit_field(x, y);
			if (b && !(D.busy && b == 2)) D.pressBtn = b;
			if (f >= 0 && !D.busy) D.focus = f;
		} else {
			int b = dlg_hit_btn(x, y);
			if (b && b == D.pressBtn) {
				if (b == 1) { if (D.busy && D.pid > 0) kill(D.pid, 9); close_dialog(); return; }
				dialog_submit();
			}
			D.pressBtn = 0;
		}
		render_dialog(); show_surface(2, &D.cv, D.x - DL, D.y - DT);
		return;
	}
	if (!M[0].on) return;
	int hs = menu_hit(&M[1], x, y), hm0 = menu_hit(&M[0], x, y);
	if (down) {
		if (hs == -2 && hm0 == -2) {
			int onW = wifiR[2] && x >= wifiR[0] && x < wifiR[0] + wifiR[2] && y < 22;
			int onB = battR[2] && x >= battR[0] && x < battR[0] + battR[2] && y < 22;
			if (onW && openItem != 1) { open_menu(1); downOnItem = 1; return; }
			if (onB && openItem != 2) { open_menu(2); downOnItem = 1; return; }
			close_menus();
		}
		return;
	}
	/* release */
	if (hs >= 0) { activate(&M[1], hs); return; }
	if (hm0 >= 0 && !M[0].it[hm0].sub) { activate(&M[0], hm0); return; }
	if (downOnItem) { downOnItem = 0; return; }		/* click-release on the item: the menu stays open */
}
static void on_key(int ch, int cs, int code)
{
	if (D.on) {
		int len;
		char *f = D.focus == 0 ? D.ssid : D.pass; int max = D.focus == 0 ? 32 : 64;
		if (ch == 0x1b || code == 53) { if (D.busy && D.pid > 0) kill(D.pid, 9); close_dialog(); return; }
		if (D.busy) return;
		if (ch == 0x0d || ch == 0x03 || code == 36 || code == 76) { dialog_submit(); }
		else if (ch == 0x09 || code == 48) { if (D.other) D.focus ^= 1; }
		else if (ch == 0x7f || ch == 0x08 || code == 51) { len = strlen(f); if (len) f[len - 1] = 0; }
		else if (cs == 0 && ch >= 0x20 && ch < 0x7f) { len = strlen(f); if (len < max) { f[len] = (char)ch; f[len + 1] = 0; } }
		D.failed = 0;
		render_dialog(); show_surface(2, &D.cv, D.x - DL, D.y - DT);
		return;
	}
	if (!M[0].on) return;
	struct menu *m = M[1].on ? &M[1] : &M[0];
	if (ch == 0x1b || code == 53) { close_menus(); return; }
	int up = code == 126 || (cs == 1 && ch == 0xad), dn = code == 125 || (cs == 1 && ch == 0xaf);
	int right = code == 124 || (cs == 1 && ch == 0xae), left = code == 123 || (cs == 1 && ch == 0xac);
	if (up || dn) {
		int i = m->hover;
		for (int t = 0; t < m->n; t++) {
			i = up ? (i <= 0 ? m->n - 1 : i - 1) : (i + 1) % m->n;
			if (m->it[i].kind == K_NORMAL) break;
		}
		m->hover = i; show_menu(m == &M[1]);
	} else if (right && m == &M[0] && m->hover >= 0 && m->it[m->hover].sub) { open_sub(); M[1].hover = 0; show_menu(1); }
	else if (left && m == &M[1]) close_sub();
	else if ((ch == 0x0d || ch == 0x03 || code == 36 || code == 76) && m->hover >= 0) {
		if (m->it[m->hover].sub) { open_sub(); M[1].hover = 0; show_menu(1); }
		else activate(m, m->hover);
	}
}
static void track_hover(int x, int y)
{
	if (!M[0].on) return;
	int hs = menu_hit(&M[1], x, y);
	if (hs != -2) { if (hs != M[1].hover) { M[1].hover = hs; show_menu(1); } return; }
	int h = menu_hit(&M[0], x, y);
	if (h == -2) {
		/* pointer moved off: keep the Show item lit while its submenu is open */
		if (!M[1].on && M[0].hover != -1) { M[0].hover = -1; show_menu(0); }
		return;
	}
	if (h != M[0].hover) {
		M[0].hover = h; show_menu(0);
		if (h >= 0 && M[0].it[h].sub) open_sub(); else close_sub();
	}
}

/* ------------------------------------------------------------------ the clock (Dec 21)
 * loginwindow stopped drawing the menu-bar clock on these boots; the kernel shows this one only when the window
 * server drew none. 10.0's own style: "Mon 9:41 AM". Local time from /etc/localtime (TZif). */
static long tz_offset(long t)
{
	static uint8_t *z; static long zl = -1;
	if (zl < 0) {
		zl = 0;
		int fd = open("/etc/localtime", O_RDONLY, 0);
		if (fd >= 0) { z = malloc(65536); if (z) { long n = read(fd, z, 65536); zl = n > 0 ? n : 0; } close(fd); }
	}
	if (zl < 44) return 0;			/* 10.0's zoneinfo files have no "TZif" magic (zeros): only the layout counts */
#define B32(p) ((long)(int32_t)((uint32_t)(p)[0] << 24 | (p)[1] << 16 | (p)[2] << 8 | (p)[3]))
	long timecnt = B32(z + 32), typecnt = B32(z + 36);
	const uint8_t *tt = z + 44, *idx = tt + 4 * timecnt, *ti = idx + timecnt;
	if (44 + 5 * timecnt + 6 * typecnt > zl || typecnt <= 0) return 0;
	int type = 0;
	for (int i = 0; i < typecnt; i++) if (!ti[6 * i + 4]) { type = i; break; }	/* before the first transition: standard time */
	for (long i = 0; i < timecnt; i++) { if (B32(tt + 4 * i) <= t) type = idx[i]; else break; }
	if (type >= typecnt) return 0;
	return B32(ti + 6 * type);
#undef B32
}
static void clock_text(char *o)
{
	static const char *days[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
	struct timeval tv; gettimeofday(&tv, 0);
	long t = (long)tv.tv_sec + tz_offset((long)tv.tv_sec);
	long days_since = t / 86400, sod = t % 86400;
	if (sod < 0) { sod += 86400; days_since--; }
	int h = (int)(sod / 3600), m = (int)(sod / 60 % 60), wd = (int)((days_since + 4) % 7);
	int h12 = h % 12 ? h % 12 : 12;
	char hh[4]; fmt_int(hh, h12);
	strcpy(o, days[wd < 0 ? wd + 7 : wd]); strcat(o, " "); strcat(o, hh); strcat(o, ":");
	char mm[3] = { (char)('0' + m / 10), (char)('0' + m % 10), 0 }; strcat(o, mm);
	strcat(o, h < 12 ? " AM" : " PM");
}
static char lastClock[24];
static void update_clock(void)
{
	char t[24]; clock_text(t);
	if (!strcmp(t, lastClock)) return;
	strcpy(lastClock, t);
#ifndef HOST_TEST
	int w = (int)(text_width(t, FONT) + 2.99f), h = 18;
	struct canvas c = cv_new(w, h);
	draw_text(&c, 1, 14, t, FONT, 0x000000, 255);
	uint8_t *ga = malloc(w * h * 2);
	for (int i = 0; i < w * h; i++) { ga[2 * i] = 0; ga[2 * i + 1] = c.px[i] >> 24; }
	ui_cmd(6, 0, 0, 0, w, h, ga, w * h * 2);
	free(ga); cv_free(&c);
#endif
}

/* ------------------------------------------------------------------ the battery's text in the menu bar */
static char lastLabel[40] = "?";
static void update_label(void)
{
	char t[40]; battery_label(t);
	if (!strcmp(t, lastLabel)) return;
	strcpy(lastLabel, t);
#ifndef HOST_TEST
	if (!t[0]) { ui_cmd(5, 0, 0, 0, 0, 0, 0, 0); return; }
	int w = (int)(text_width(t, FONT) + 2.99f), h = 18;
	if (w > 160) w = 160;
	struct canvas c = cv_new(w, h);
	draw_text(&c, 1, 14, t, FONT, 0x000000, 255);
	uint8_t *ga = malloc(w * h * 2);
	for (int i = 0; i < w * h; i++) { ga[2 * i] = 0; ga[2 * i + 1] = c.px[i] >> 24; }
	ui_cmd(5, 0, 0, 0, w, h, ga, w * h * 2);
	free(ga); cv_free(&c);
#endif
}
static void sample_power(void)
{
	power(pw);
	if (!pw[0]) return;
	if (pw[8]) { curAvg = curN ? curAvg * 0.85 + pw[8] * 0.15 : pw[8]; if (curN < 1000) curN++; }
	long long t = now_ms();
	if (!pctN || pctHist[pctN - 1] != pw[1]) {
		if (pctN && ((pw[1] > pctHist[pctN - 1]) || pw[3])) pctN = 0;		/* charging again: start over */
		if (pctN == 64) { memmove(pctHist, pctHist + 1, 63 * sizeof(int)); memmove(pctT, pctT + 1, 63 * sizeof(long long)); pctN = 63; }
		pctHist[pctN] = pw[1]; pctT[pctN] = t; pctN++;
	}
}

/* ------------------------------------------------------------------ the "Translating" window (Dec 21)
 * A PowerPC app opened for the first time is translated before it starts (/usr/libexec/tenlives-translate). That program
 * keeps /private/var/tmp/ppcx/progress up to date: pid, run | done | stopped, words done, words in all, ms so far, ms left,
 * app name; and leaves the app's icon in /private/var/tmp/ppcx/icon. This shows it: the app's name, a bar, the time left.
 * Small apps take a few hundredths of a second, so the bar fills in at least WFILL ms and the finished window stays WHOLD
 * ms -- the app itself does not wait for either. */
#ifndef PPCX_DIR
#define PPCX_DIR "/private/var/tmp/ppcx"
#endif
enum { WW = 420, WH = 126, WTITLE = 22, WM = 18, WFILL = 800, WHOLD = 450, WSLOW = 10000 /* ms: Open Now is offered */ };
static struct {
	int on, x, y, pid, state;		/* state 0 running, 1 done */
	uint32_t done, total; long el, left; char name[64];
	float shown; int lastPid, button, pressed, drag, dx, dy;
	long long opened, fullAt, readAt, drawnAt, leftAt;
	char line[80];
	struct canvas cv, icon;
} W;

static void load_icon(void)			/* "TLIC", w, h (32-bit words), then w * h premultiplied ARGB */
{
	cv_free(&W.icon); W.icon.w = 0;
	int fd = open(PPCX_DIR "/icon", O_RDONLY, 0); int h[3];
	if (fd < 0) return;
	if (read(fd, h, 12) == 12 && h[0] == 0x43494c54 && h[1] > 0 && h[1] <= 64 && h[2] > 0 && h[2] <= 64) {
		W.icon = cv_new(h[1], h[2]); long n = h[1] * h[2] * 4;
		if (read(fd, W.icon.px, n) != n) { cv_free(&W.icon); W.icon.w = 0; }
	}
	close(fd);
}
static void left_text(char *o)
{
	long l = W.left - (long)(now_ms() - W.leftAt); if (l < 0) l = 0;
	char n[12];
	if (W.state) { strcpy(o, "Opening\xE2\x80\xA6"); return; }
	if (W.left < 0) { strcpy(o, "Estimating time remaining\xE2\x80\xA6"); return; }
	long s = (l + 999) / 1000;
	if (s >= 90) { fmt_int(n, (int)((s + 30) / 60)); strcpy(o, "About "); strcat(o, n); strcat(o, " minutes remaining"); }
	else if (s >= 55) strcpy(o, "About a minute remaining");
	else if (s >= 5) { if (s > 20) s = (s + 4) / 5 * 5; fmt_int(n, (int)s); strcpy(o, "About "); strcat(o, n); strcat(o, " seconds remaining"); }
	else strcpy(o, "Less than 5 seconds remaining");
}
static void aqua_bar(struct canvas *c, int x, int y, int w, int h, float f, int phase)
{
	if (pxms[PX_BCAPS].w == 8 && pxms[PX_BFILL].w == 8 && pxms[PX_BAR].w == 16 && pxms[PX_BAR].h == 20 && pxms[PX_BCAPS].h == 20) {	/* the system's own pictures: 16 rows and the shadow below */
		int full = w - 6, bw = (int)(f * full + 0.5f), fr = (int)(now_ms() / 60 % pxms[PX_BAR].n);
		pxm_draw(c, PX_BCAPS, 0, 0, 0, 0, 0, 4, 20, x, y); pxm_draw(c, PX_BCAPS, 0, 0, 0, 4, 0, 4, 20, x + w - 4, y);
		for (int k = 4; k < w - 4; k += 8) pxm_draw(c, PX_BFILL, 0, 0, 0, 0, 0, w - 4 - k < 8 ? w - 4 - k : 8, 20, x + k, y);
		for (int k = 0; k < bw; k += 16) pxm_draw(c, PX_BAR, fr, fr, 0, 0, 0, bw - k < 16 ? bw - k : 16, 16, x + 3 + k, y);
		return;
	}
	int fw = (int)(f * (w - 2) + 0.5f);
	for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < w; xx++) {
		if (xx == 0 || yy == 0 || xx == w - 1 || yy == h - 1) { blend(c, x + xx, y + yy, yy == 0 ? 0x7d7d7d : 0xa8a8a8, 255); continue; }
		int t = (yy - 1) * 255 / (h - 3); uint32_t col;
		if (xx - 1 < fw) {					/* blue gel with slow waves running through it */
			col = t < 110 ? mix(0xa9cdf8, 0x5f9df0, t * 255 / 110) : mix(0x2f74e0, 0x9fd0fb, (t - 110) * 255 / 145);
			int p = (xx + phase) % 32; if (p < 0) p += 32;
			int wv = p < 16 ? p : 32 - p;			/* 0..16 */
			col = mix(col, 0xffffff, wv * 5);
			if (xx - 1 == fw - 1) col = mix(col, 0x1f4fae, 150);
		} else col = t < 60 ? mix(0xcfcfcf, 0xeeeeee, t * 255 / 60) : mix(0xeeeeee, 0xffffff, (t - 60) * 255 / 195);
		blend(c, x + xx, y + yy, col, 255);
	}
}
static void win_btn(int *r) { r[2] = 92; r[3] = BTN_H; r[0] = WW - 20 - r[2]; r[1] = WH - 34; }
static void render_win(void)
{
	if (!W.cv.px) W.cv = cv_new(WW + 2 * WM, WH + 2 * WM);
	struct canvas *c = &W.cv; int ox = WM, oy = WM - 4;
	memset(c->px, 0, c->w * c->h * 4);
	aqua_window(c, ox, oy, WW, WH, "Translating");
	int ix = ox + 20, iy = oy + WTITLE + 20;
	if (W.icon.px) {
		int dx = ix + (48 - W.icon.w) / 2, dy = iy + (48 - W.icon.h) / 2;
		for (int y = 0; y < W.icon.h; y++) for (int x = 0; x < W.icon.w; x++) {
			uint32_t p = W.icon.px[y * W.icon.w + x], a = p >> 24, k = 255 - a; if (!a) continue;
			uint32_t *d = &c->px[(dy + y) * c->w + dx + x];
			uint32_t r = ((p >> 16) & 255) + ((*d >> 16) & 255) * k / 255, g = ((p >> 8) & 255) + ((*d >> 8) & 255) * k / 255, b = (p & 255) + (*d & 255) * k / 255;
			*d = 0xff000000 | r << 16 | g << 8 | b;
		}
	} else {						/* no icon of its own: a plain tile */
		for (int y = 0; y < 48; y++) for (int x = 0; x < 48; x++) {
			int k = rr_cov(x + 0.5f, y + 0.5f, 1, 1, 46, 46, 9, 9), e = rr_cov(x + 0.5f, y + 0.5f, 2, 2, 44, 44, 8, 8); if (!k) continue;
			blend(c, ix + x, iy + y, 0x2a5bb0, k); blend(c, ix + x, iy + y, mix(0x9cc4f7, 0x3f7fe0, y * 5), e);
		}
		draw_text(c, ix + (48 - text_width("PPC", 15)) / 2, iy + 30, "PPC", 15, 0xffffff, 255);
	}
	int tx = ox + 84, maxw = WW - 84 - 20; char t[120];
	char nm[64]; strcpy(nm, W.name);
	for (;;) {						/* a long name is cut to fit */
		strcpy(t, "Translating \xE2\x80\x9C"); strcat(t, nm); strcat(t, strlen(nm) < strlen(W.name) ? "\xE2\x80\xA6\xE2\x80\x9D" : "\xE2\x80\x9D");
		if (text_width(t, 13) <= maxw || strlen(nm) < 4) break;
		nm[strlen(nm) - 1] = 0;
	}
	draw_text(c, tx, oy + WTITLE + 28, t, 13, 0x000000, 255);
	aqua_bar(c, tx, oy + WTITLE + 38, maxw, 16, W.shown, -(int)(now_ms() / 40 % 32));
	draw_text(c, tx, oy + WTITLE + 72, W.line, 11, 0x404040, 255);
	if (W.button) {
		int r[4]; win_btn(r); aqua_button(c, ox + r[0], oy + r[1], r[2], "Open Now", W.pressed ? B_PRESSED : B_NORMAL);
	}
}
/* ---- while installing (tenlives-menus --install FILE): what tlinstall does after Apple's packages, which the Installer itself shows
 * nothing about. FILE: "PERMILLE SECONDS STAGE", rewritten in place; stage 1 writing, 2 checking, 3 startup files, 9 the end. */
enum { IW = 420, IH = TITLE_H + 98 };
static void render_install(struct canvas *c, float f, int stage)
{
	if (!c->px) *c = cv_new(IW + 2 * DL, IH + DT + DB);
	memset(c->px, 0, c->w * c->h * 4);
	aqua_window(c, DL, DT, IW, IH, "Installing Mac OS X");
	draw_text(c, DL + 24, DT + TITLE_H + 30, stage == 2 ? "Checking the installed files\xE2\x80\xA6" : stage == 3 ? "Preparing the disk for starting up\xE2\x80\xA6" : "Installing the software for Intel processors\xE2\x80\xA6", 13, 0x000000, 255);
	aqua_bar(c, DL + 21, DT + TITLE_H + 42, IW - 42, 16, f, 0);
	draw_text(c, DL + 24, DT + TITLE_H + 78, W.line, 11, 0x404040, 255);
}
/* one line of the progress file; 1 if it is about a translation */
static int read_progress(int *pid, int *state, uint32_t *done, uint32_t *total, long *el, long *left, char *name)
{
	char b[256]; int fd = open(PPCX_DIR "/progress", O_RDONLY, 0);
	if (fd < 0) return 0;
	long n = read(fd, b, sizeof b - 1); close(fd);
	if (n <= 0) return 0;
	b[n] = 0;
	char *f[7]; int k = 0; f[k++] = b;
	for (char *p = b; *p; p++) if (*p == '\n') { *p = 0; break; } else if (*p == '\t' && k < 7) { *p = 0; f[k++] = p + 1; }
	if (k < 7) return 0;
	*pid = atoi(f[0]); *state = strcmp(f[1], "run") != 0; *done = atoi(f[2]); *total = atoi(f[3]); *el = atoi(f[4]); *left = f[5][0] == '-' ? -1 : atoi(f[5]);
	size_t l = 0; for (; f[6][l] && l < 62; l++) name[l] = f[6][l]; name[l] = 0;
	return *pid > 0 && *total > 0;
}
#ifndef HOST_TEST
static void win_show(void) { show_surface(3, &W.cv, W.x - WM, W.y - WM + 4); ui_cmd(7, 0, W.x, W.y, WW, WH, 0, 0); }
static void win_hide(void) { W.on = 0; W.drag = W.pressed = 0; hide_surface(3); ui_cmd(7, 0, 0, 0, 0, 0, 0, 0); }
static void win_tick(int cx, int cy)
{
	long long t = now_ms();
	if (t - W.readAt >= 50) {
		W.readAt = t;
		static int primed; int pid, st; uint32_t dn, tot; long el, left; char nm[64];
		if (read_progress(&pid, &st, &dn, &tot, &el, &left, nm)) {
			if (!primed && st) W.lastPid = pid;	/* left over from before this program started */
			if (pid != W.lastPid) {			/* a new translation */
				W.lastPid = W.pid = pid; W.on = 1; W.opened = t; W.fullAt = 0; W.shown = 0; W.button = 0; W.drag = 0;
				strcpy(W.name, nm); load_icon();
				if (!W.x) { W.x = (sw - WW) / 2; W.y = sh / 4; }
			}
			if (W.on && pid == W.pid) {
				W.state = st; W.done = dn; W.total = tot; W.el = el; W.left = left; W.leftAt = t;
				if (!st && left > WSLOW) W.button = 1;
				if (!st && kill(pid, 0) != 0) W.state = 1;	/* it died: the app starts anyway */
			}
		}
		primed = 1;
	}
	if (!W.on) return;
	if (W.drag) { W.x = cx - W.dx; W.y = cy - W.dy; if (W.y < 22) W.y = 22; if (W.y > sh - 30) W.y = sh - 30; }
	if (t - W.drawnAt < 40 && !W.drag) return;
	float want = W.state ? 1.0f : (float)W.done / W.total, cap = (float)(t - W.opened) / WFILL;	/* never backwards, never a jump */
	if (want > cap) want = cap;
	if (want > W.shown) W.shown = want;
	if (W.shown >= 1 && !W.fullAt) W.fullAt = t;
	if (W.fullAt && t - W.fullAt > WHOLD && !W.drag) { win_hide(); return; }
	W.drawnAt = t;
	{ static long long lineAt; if (t - lineAt > 500 || !W.line[0] || W.state || t - W.opened < 100) { lineAt = t; left_text(W.line); } }	/* a calm text */
	render_win(); win_show();
}
static void win_mouse(int down, int x, int y)
{
	int r[4]; win_btn(r);
	int in = W.button && !W.state && x >= W.x + r[0] && x < W.x + r[0] + r[2] && y >= W.y + r[1] && y < W.y + r[1] + r[3];
	if (!W.on) return;
	if (down) { if (in) W.pressed = 1; else if (y < W.y + WTITLE) { W.drag = 1; W.dx = x - W.x; W.dy = y - W.y; } }
	else { if (in && W.pressed && W.pid > 1) kill(W.pid, 30 /* SIGUSR1: save, stop, let the app start */); W.pressed = 0; W.drag = 0; }
}
#endif

/* ------------------------------------------------------------------ main */
#ifdef HOST_TEST
static void composite_png(const char *path, struct canvas *layers[], int *lx, int *ly, int n)
{
	int W = 760, H = 420;
	uint8_t *img = malloc(W * H * 3);
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		uint32_t c = y < 22 ? ((y & 1) ? 0xf0f0f0 : 0xfafafa) : mix(0x3d6fd6, 0x1c3f9e, y * 255 / H);
		img[3 * (y * W + x)] = c >> 16; img[3 * (y * W + x) + 1] = c >> 8; img[3 * (y * W + x) + 2] = c;
	}
	for (int k = 0; k < n; k++) {
		struct canvas *c = layers[k];
		for (int y = 0; y < c->h; y++) for (int x = 0; x < c->w; x++) {
			int X = lx[k] + x, Y = ly[k] + y;
			if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
			uint32_t p = c->px[y * c->w + x], a = p >> 24, kk = 255 - a;
			uint8_t *d = img + 3 * (Y * W + X);
			d[0] = ((p >> 16) & 255) + d[0] * kk / 255; d[1] = ((p >> 8) & 255) + d[1] * kk / 255; d[2] = (p & 255) + d[2] * kk / 255;
		}
	}
	stbi_write_png(path, W, H, 3, img, W * 3);
	free(img);
}
int main(int argc, char **argv)
{
	const char *font = argc > 1 ? argv[1] : "LucidaGrande.dfont", *out = argc > 2 ? argv[2] : ".";
	if (ttf_load(font)) { fprintf(stderr, "no font %s\n", font); return 1; }
	sw = 760; sh = 420;
	load_aqua();
	wifiR[0] = 560; wifiR[2] = 32; battR[0] = 600; battR[2] = 90;
	for (int i = 0; i < 6; i++) { sample_power(); }
	char p[600]; struct canvas *L[3]; int X[3], Y[3];
	/* battery menu with Show open, "Time" hovered */
	open_menu(2); M[0].hover = 3; show_menu(0); open_sub(); M[1].hover = 1; render_menu(&M[1], 0);
	L[0] = &M[0].cv; X[0] = M[0].x - SHL; Y[0] = M[0].y; L[1] = &M[1].cv; X[1] = M[1].x - SHL; Y[1] = M[1].y - 8;
	snprintf(p, sizeof p, "%s/battery_menu.png", out); composite_png(p, L, X, Y, 2);
	char lab[40]; battery_label(lab); fprintf(stderr, "battery label: %s\n", lab);
	char ck[24]; clock_text(ck); fprintf(stderr, "clock: %s\n", ck);
	close_menus();
	/* Wi-Fi menu, second network hovered */
	open_menu(1); M[0].hover = 4; render_menu(&M[0], 1);
	L[0] = &M[0].cv; X[0] = M[0].x - SHL; Y[0] = M[0].y;
	snprintf(p, sizeof p, "%s/wifi_menu.png", out); composite_png(p, L, X, Y, 1);
	close_menus();
	/* password dialog */
	open_dialog(0, "linksys"); strcpy(D.pass, "secret12"); render_dialog();
	L[0] = &D.cv; X[0] = D.x - DL; Y[0] = D.y - DT;
	snprintf(p, sizeof p, "%s/password_dialog.png", out); composite_png(p, L, X, Y, 1);
	close_dialog();
	open_dialog(0, "linksys"); D.failed = 1; render_dialog();
	L[0] = &D.cv; X[0] = D.x - DL; Y[0] = D.y - DT;
	snprintf(p, sizeof p, "%s/join_failed.png", out); composite_png(p, L, X, Y, 1);
	close_dialog();
	open_dialog(1, 0); strcpy(D.ssid, "Cafe"); render_dialog();
	L[0] = &D.cv; X[0] = D.x - DL; Y[0] = D.y - DT;
	snprintf(p, sizeof p, "%s/join_other.png", out); composite_png(p, L, X, Y, 1);
	close_dialog();
	load_icon(); W.total = 100;
	static const struct { const char *name; float f; long left; int btn; } demo[3] = { { "Celestia 1.2.2", 0.46f, 7300, 0 }, { "Mozilla", 0.23f, 74000, 1 }, { "A Very Long Application Name That Cannot Fit", 1, 0, 0 } };
	for (int k = 0; k < 3; k++) {
		strcpy(W.name, demo[k].name); W.shown = demo[k].f; W.left = demo[k].left; W.leftAt = now_ms(); W.button = demo[k].btn; W.state = demo[k].f == 1;
		if (k == 1) cv_free(&W.icon);
		left_text(W.line); render_win(); L[0] = &W.cv; X[0] = 170; Y[0] = 100;
		snprintf(p, sizeof p, "%s/translate_window%d.png", out, k); composite_png(p, L, X, Y, 1);
	}
	{ struct canvas c = { 0, 0, 0 }; W.state = 0; W.left = 142000; W.leftAt = now_ms(); left_text(W.line); render_install(&c, 0.41f, 1);
	  L[0] = &c; X[0] = 150; Y[0] = 110; snprintf(p, sizeof p, "%s/install_window.png", out); composite_png(p, L, X, Y, 1); }
	return 0;
}
#else
/* Dec 21: the text in the menu bar and under Finder icons is drawn a few pixels too high on some boots, not on others
 * (cause open). Two minutes after startup the screen is saved, so each boot can be compared afterwards:
 * /var/tmp/tenlives-screen.0 (newest) .. .3, "CHFB" header (7 words) + the shadow framebuffer (kern.cheetah_fb). */
static void save_screen_to(const char *path, int real);
static void save_screen(void)
{
	rename("/var/tmp/tenlives-screen.2", "/var/tmp/tenlives-screen.3");
	rename("/var/tmp/tenlives-screen.1", "/var/tmp/tenlives-screen.2");
	rename("/var/tmp/tenlives-screen.0", "/var/tmp/tenlives-screen.1");
	save_screen_to("/var/tmp/tenlives-screen.0", 0);
}
/* real = 1: what is on the glass (menus included), else what the window server drew */
static void save_screen_to(const char *path, int real)
{
	int mib[3] = { 1, 61, -1 }; unsigned int hdr[7]; size_t n = sizeof hdr;
	if (sysctl(mib, 3, hdr, &n, 0, 0) < 0 || n != sizeof hdr || hdr[0] != 0x42464843) return;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return;
	write(fd, hdr, sizeof hdr);
	static char buf[65536];
	for (unsigned int off = 0; off < hdr[6]; ) {
		mib[2] = (int)off + (real ? 0x40000000 : 0); n = sizeof buf;
		if (sysctl(mib, 3, buf, &n, 0, 0) < 0 || n == 0) break;
		write(fd, buf, n); off += n;
	}
	close(fd);
	logmsg("screen saved to ", path);
}

/* Dec 21: Finder and the Dock froze on a two-finger click with nothing in any log. Every 10 s the kernel's thread
 * list (kern.cheetah_procs: state / wait event / i386 eip per thread) goes to /var/tmp/tenlives-procs.0-11, the last
 * two minutes, so after a freeze the stuck thread can be found. */
static void save_procs(void)
{
	static char b[16384]; static int k;
	int mib[2] = { 1, 65 }; size_t n = sizeof b - 1;
	if (sysctl(mib, 2, b, &n, 0, 0) < 0 || n == 0) return;
	char path[40] = "/var/tmp/tenlives-procs.";
	char num[4]; fmt_int(num, k); strcat(path, num);
	k = (k + 1) % 12;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return;
	struct timeval tv; gettimeofday(&tv, 0);
	char t[24]; fmt_int(t, (int)tv.tv_sec); strcat(t, "\n");
	write(fd, t, strlen(t)); write(fd, b, n > 0 && !b[n - 1] ? n - 1 : n); close(fd);
}

static int install_window(const char *file)
{
	struct canvas c = { 0, 0, 0 }; float f = 0; int buf[14 + 5 * 64], goal = 0, left = -1, stage = 1, gone = 0, seen = -1; long long read_ = 0;
	if (ttf_load("/System/Library/Fonts/LucidaGrande.dfont")) return 1;
	load_aqua();
	ui_cmd(8, 0, 0, 0, 0, 0, 0, 0);				/* no battery and Wi-Fi in the installer's menu bar */
	for (;;) {
		if (ui_read(buf, 14 + 5 * 64) < 14) return 1;		/* also tells the kernel that this helper is alive */
		sw = buf[3] > 0 ? buf[3] : sw; sh = buf[4] > 0 ? buf[4] : sh;
		long long t = now_ms();
		if (t - read_ > 500) {
			char b[40]; int fd = open(file, O_RDONLY, 0), n = fd < 0 ? 0 : (int)read(fd, b, sizeof b - 1); if (fd >= 0) close(fd);
			read_ = t;
			if (n > 0) { int v[3] = { 0, 0, 0 }, k = 0; gone = 0; for (int i = 0; i < n && k < 3; i++) if (b[i] >= '0' && b[i] <= '9') v[k] = v[k] * 10 + b[i] - '0'; else k++;
				goal = v[0]; if (v[2]) stage = v[2]; left = v[1]; if (left != seen) { seen = left; W.left = left ? left * 1000L : -1; W.leftAt = t; } }
			else if (++gone > 20) break;
			if (stage == 9) break;
			left_text(W.line); if (stage != 1 && left < 5) strcpy(W.line, "This takes a few seconds.");
		}
		f += (goal / 1000.0f - f) * 0.06f;
		render_install(&c, f, stage); show_surface(3, &c, (sw - IW) / 2 - DL, sh * 2 / 5 - DT);
		nap_ms(60);
	}
	hide_surface(3);
	return 0;
}
int main(int argc, char **argv)
{
	if (argc > 2 && !strcmp(argv[1], "--install")) return install_window(argv[2]);
	logmsg("start", 0);
	long long started = now_ms(); int screenSaved = 0;
	if (ttf_load("/System/Library/Fonts/LucidaGrande.dfont") && ttf_load("/System/Library/Fonts/Geneva.dfont"))
		logmsg("no system font found: menus without text", 0);
	load_art(); load_aqua(); load_conf();
	D.other = 1; dialog_layout(); render_dialog(); D.other = 0;	/* drawn once unseen, so the disk is not waited for when it is needed */
	int buf[14 + 5 * 64], diag = open("/Library/TenLives/diagnostics", O_RDONLY, 0);	/* test Macs only: pictures of the screen and thread lists in /var/tmp */
	if (diag >= 0) close(diag);
	diag = diag >= 0;
	long long lastPower = 0, lastWifi = 0;
	/* no status items during Setup Assistant (as on a Mac that has never been set up) */
	int setup = access("/private/var/db/.AppleSetupDone", 0) < 0; long long lastSetup = 0;
	if (setup) { ui_cmd(8, 0, 0, 0, 0, 0, 0, 0); logmsg("first start: no status items until the Mac is set up", 0); }
	for (;;) {
		if (setup && now_ms() - lastSetup > 1000) {
			lastSetup = now_ms();
			if (access("/private/var/db/.AppleSetupDone", 0) == 0) { setup = 0; ui_cmd(8, 1, 0, 0, 0, 0, 0, 0); }
		}
		int n = ui_read(buf, 14 + 5 * 64);
		if (n < 14) { logmsg("kernel has no kern.cheetah_ui (older kernel): exiting", 0); return 0; }
		sw = buf[3] > 0 ? buf[3] : sw; sh = buf[4] > 0 ? buf[4] : sh;
		for (int k = 0; k < 4; k++) { wifiR[k] = buf[5 + k]; battR[k] = buf[9 + k]; }
		int cx = buf[1], cy = buf[2];
		/* the kernel gave mouse and keys back to the programs (this helper was held up too long): take them again */
		if (capture && !buf[0]) { if (D.on) { logmsg("dialog: took the keyboard back", 0); keys_to_us(1); } else close_menus(); }
		for (int e = 0; e < buf[13]; e++) {
			int *v = buf + 14 + 5 * e;
			if (v[0] == 1) {				/* a status item was clicked */
				if (M[0].on && openItem == v[1]) close_menus();
				else { open_menu(v[1]); downOnItem = 1; }
			} else if (v[0] == 2) on_mouse(1, v[1], v[2]);
			else if (v[0] == 3) on_mouse(0, v[1], v[2]);
			else if (v[0] == 4) on_key(v[1], v[2], v[3]);
			else if (v[0] == 5) win_mouse(1, v[1], v[2]);
			else if (v[0] == 6) win_mouse(0, v[1], v[2]);
		}
		win_tick(cx, cy);
		if (M[0].on) track_hover(cx, cy);
		{	/* once per boot and menu: what the open menu looks like on screen (for fixing how menus look) */
			static long long openedAt; static int shot[3], lastOpen;
			if (M[0].on && openItem != lastOpen) openedAt = now_ms();
			lastOpen = M[0].on ? openItem : 0;
			if (M[0].on && openItem > 0 && openItem < 3 && !shot[openItem] && now_ms() - openedAt > 2500) {
				shot[openItem] = 1;
				if (diag) save_screen_to(openItem == 1 ? "/var/tmp/tenlives-menu-wifi" : "/var/tmp/tenlives-menu-battery", 1);
			}
		}
		long long t = now_ms();
		if (!screenSaved && t - started > 120000 && !capture) { screenSaved = 1; if (diag) save_screen(); }
		if (t - lastPower > 5000) { lastPower = t; sample_power(); update_label(); }
		{ static long long lastClk; if (t - lastClk > 1000) { lastClk = t; update_clock(); } }
		{ static long long lastProcs; if (diag && t - lastProcs > 10000) { lastProcs = t; save_procs(); } }
		if (M[0].on && openItem == 1 && t - lastWifi > 1500) {	/* the network list fills in while open */
			lastWifi = t;
			int before = nnets;
			wifi_refresh(1);
			if (nnets != before && M[0].hover < 0) { build_wifi_menu(&M[0]); layout(&M[0], wifiR[0], 22, 0); show_menu(0); }
		}
		reap_joins();
		if (D.on) {
			static long long blink;
			if (t - blink >= 50) { blink = t; render_dialog(); show_surface(2, &D.cv, D.x - DL, D.y - DT); }
		}
		nap_ms(capture || W.drag ? 20 : W.on ? 30 : 60);
	}
}
#endif
