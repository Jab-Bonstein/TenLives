/* ttf.c -- a small TrueType renderer for the TenLives menus (no hinting, like Quartz in 10.0).
 * Reads the font from the Mac's own Cheetah install (/System/Library/Fonts/LucidaGrande.dfont: a resource-fork font
 * kept in the data fork), finds its 'sfnt', and draws anti-aliased glyphs with signed-area accumulation
 * (the font-rs method). TenLives ships no Apple font: this only reads what is on the user's disk. */
#include "menus.h"

static unsigned be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static int sbe16(const uint8_t *p) { return (int16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

struct font {
	const uint8_t *d; uint32_t len;
	const uint8_t *cmap, *glyf, *loca, *hmtx;
	int upem, locfmt, nhm, ascent, descent, nglyphs;
	int cmapfmt;			/* 4 or 0 or 6 */
};
static struct font F;

static const uint8_t *table(const uint8_t *sf, uint32_t len, const char *tag, uint32_t *tl)
{
	if (len < 12) return 0;
	unsigned n = be16(sf + 4);
	for (unsigned i = 0; i < n && 12 + 16 * i + 16 <= len; i++) {
		const uint8_t *r = sf + 12 + 16 * i;
		if (!memcmp(r, tag, 4)) {
			uint32_t off = be32(r + 8), l = be32(r + 12);
			if (off > len || l > len - off) return 0;
			if (tl) *tl = l;
			return sf + off;
		}
	}
	return 0;
}

/* the sfnt resources of a .dfont; prefer the one that is not bold */
static const uint8_t *dfont_sfnt(const uint8_t *f, long n, uint32_t *len)
{
	if (n < 16) return 0;
	uint32_t doff = be32(f), moff = be32(f + 4);
	if (moff + 30 > (uint32_t)n || doff > (uint32_t)n) return 0;
	const uint8_t *map = f + moff, *tl = map + be16(map + 24);
	if (tl + 2 > f + n) return 0;
	int ntypes = be16(tl) + 1;
	const uint8_t *best = 0; uint32_t bestlen = 0;
	for (int i = 0; i < ntypes; i++) {
		const uint8_t *e = tl + 2 + 8 * i;
		if (e + 8 > f + n) break;
		if (memcmp(e, "sfnt", 4)) continue;
		int cnt = be16(e + 4) + 1;
		const uint8_t *refs = tl + be16(e + 6);
		for (int j = 0; j < cnt; j++) {
			const uint8_t *r = refs + 12 * j;
			if (r + 12 > f + n) break;
			uint32_t o = (uint32_t)r[5] << 16 | r[6] << 8 | r[7];
			if (doff + o + 4 > (uint32_t)n) continue;
			const uint8_t *d = f + doff + o + 4; uint32_t l = be32(f + doff + o);
			if (l > (uint32_t)n - doff - o - 4) continue;
			uint32_t hl; const uint8_t *head = table(d, l, "head", &hl);
			int bold = head && hl >= 46 && (be16(head + 44) & 1);
			if (!best || (!bold && best)) { if (!best || !bold) { best = d; bestlen = l; } if (!bold) { *len = l; return d; } }
		}
	}
	*len = bestlen;
	return best;
}

int ttf_load(const char *path)
{
	int fd = open(path, O_RDONLY, 0);
	if (fd < 0) return -1;
	long n = (long)lseek(fd, 0, 2);
	if (n <= 0 || n > 16 << 20) { close(fd); return -1; }
	lseek(fd, 0, 0);
	uint8_t *buf = malloc(n);
	if (!buf) { close(fd); return -1; }
	long got = 0;
	while (got < n) { long r = read(fd, buf + got, n - got); if (r <= 0) break; got += r; }
	close(fd);
	if (got != n) { free(buf); return -1; }
	uint32_t len = 0;
	const uint8_t *sf = 0;
	if (be32(buf) == 0x00010000 || !memcmp(buf, "true", 4)) { sf = buf; len = n; }
	else sf = dfont_sfnt(buf, n, &len);
	if (!sf) return -1;
	uint32_t l;
	const uint8_t *head = table(sf, len, "head", &l), *hhea = table(sf, len, "hhea", 0), *maxp = table(sf, len, "maxp", 0);
	F.cmap = table(sf, len, "cmap", 0); F.glyf = table(sf, len, "glyf", 0); F.loca = table(sf, len, "loca", 0);
	F.hmtx = table(sf, len, "hmtx", 0);
	if (!head || !hhea || !maxp || !F.cmap || !F.glyf || !F.loca || !F.hmtx) return -1;
	F.d = sf; F.len = len;
	F.upem = be16(head + 18); F.locfmt = sbe16(head + 50);
	F.ascent = sbe16(hhea + 4); F.descent = sbe16(hhea + 6); F.nhm = be16(hhea + 34);
	F.nglyphs = be16(maxp + 4);
	if (F.upem <= 0) return -1;
	/* cmap: Unicode (3,1) or (0,x) format 4; else Mac Roman (1,0) format 0/6 */
	unsigned nt = be16(F.cmap + 2);
	const uint8_t *pick = 0; int score = 0;
	for (unsigned i = 0; i < nt; i++) {
		const uint8_t *r = F.cmap + 4 + 8 * i;
		unsigned plat = be16(r), enc = be16(r + 2);
		const uint8_t *sub = F.cmap + be32(r + 4);
		unsigned fmt = be16(sub);
		int s = (fmt == 4 && (plat == 3 && enc == 1)) ? 3 : (fmt == 4 && plat == 0) ? 3 : (plat == 1 && (fmt == 0 || fmt == 6)) ? 1 : 0;
		if (s > score) { score = s; pick = sub; }
	}
	if (!pick) return -1;
	F.cmap = pick; F.cmapfmt = be16(pick);
	return 0;
}

/* Mac Roman for the few non-ASCII characters we draw, when the font only has a Mac cmap */
static int macroman(int u)
{
	switch (u) {
	case 0x2026: return 0xC9; case 0x201C: return 0xD2; case 0x201D: return 0xD3; case 0x2018: return 0xD4;
	case 0x2019: return 0xD5; case 0x2022: return 0xA5; case 0xE9: return 0x8E; case 0xE8: return 0x8F;
	case 0xE0: return 0x88; case 0xE7: return 0x8D; case 0xF4: return 0x99; case 0xEA: return 0x90;
	}
	return u < 128 ? u : -1;
}

static int glyph_index(int u)
{
	const uint8_t *c = F.cmap;
	if (F.cmapfmt == 4) {
		unsigned segx2 = be16(c + 6);
		const uint8_t *ends = c + 14, *starts = ends + segx2 + 2, *deltas = starts + segx2, *ranges = deltas + segx2;
		for (unsigned i = 0; i < segx2 / 2; i++) {
			unsigned end = be16(ends + 2 * i), start = be16(starts + 2 * i);
			if (u > (int)end) continue;
			if (u < (int)start) return 0;
			unsigned ro = be16(ranges + 2 * i);
			if (!ro) return (u + sbe16(deltas + 2 * i)) & 0xffff;
			const uint8_t *g = ranges + 2 * i + ro + 2 * (u - start);
			unsigned gi = be16(g);
			return gi ? (gi + sbe16(deltas + 2 * i)) & 0xffff : 0;
		}
		return 0;
	}
	int m = macroman(u);
	if (m < 0) return 0;
	if (F.cmapfmt == 0) return m < 256 ? c[6 + m] : 0;
	if (F.cmapfmt == 6) { unsigned first = be16(c + 6), cnt = be16(c + 8); return (unsigned)m >= first && (unsigned)m < first + cnt ? be16(c + 10 + 2 * (m - first)) : 0; }
	return 0;
}

static int advance(int g)
{
	if (g < F.nhm) return be16(F.hmtx + 4 * g);
	return be16(F.hmtx + 4 * (F.nhm - 1));
}

static const uint8_t *glyph_data(int g, uint32_t *len)
{
	if (g < 0 || g >= F.nglyphs) return 0;
	uint32_t a, b;
	if (F.locfmt) { a = be32(F.loca + 4 * g); b = be32(F.loca + 4 * g + 4); }
	else { a = be16(F.loca + 2 * g) * 2; b = be16(F.loca + 2 * g + 2) * 2; }
	if (b <= a) return 0;
	*len = b - a;
	return F.glyf + a;
}

/* ---- outlines -> line segments in pixel space */
struct seg { float x0, y0, x1, y1; };
static struct seg *segs; static int nseg, capseg;
static void addseg(float x0, float y0, float x1, float y1)
{
	if (nseg == capseg) { capseg = capseg ? capseg * 2 : 512; segs = realloc(segs, capseg * sizeof *segs); }
	segs[nseg].x0 = x0; segs[nseg].y0 = y0; segs[nseg].x1 = x1; segs[nseg].y1 = y1; nseg++;
}
struct xf { float a, b, c, d, e, f; };	/* x' = a x + c y + e, y' = b x + d y + f (font units) */
static float sc, ox, oy;		/* font units -> pixels: px = ox + x*sc, py = oy - y*sc */
static void quad(float x0, float y0, float cx, float cy, float x1, float y1)
{
	float dx = x0 - 2 * cx + x1, dy = y0 - 2 * cy + y1, dd = dx * dx + dy * dy;
	int n = dd > 16 ? 8 : dd > 2 ? 5 : 3;
	float px = x0, py = y0;
	for (int i = 1; i <= n; i++) {
		float t = (float)i / n, u = 1 - t;
		float qx = u * u * x0 + 2 * u * t * cx + t * t * x1, qy = u * u * y0 + 2 * u * t * cy + t * t * y1;
		addseg(px, py, qx, qy); px = qx; py = qy;
	}
}
static void outline(int g, struct xf m, int depth)
{
	uint32_t len; const uint8_t *p = glyph_data(g, &len);
	if (!p || len < 10 || depth > 4) return;
	int nc = sbe16(p);
	if (nc >= 0) {
		const uint8_t *e = p + 10, *ins = e + 2 * nc;
		int npts = nc ? be16(e + 2 * (nc - 1)) + 1 : 0;
		if (npts <= 0 || npts > 4000) return;
		const uint8_t *fl = ins + 2 + be16(ins);
		uint8_t *flags = malloc(npts); float *X = malloc(npts * sizeof(float)), *Y = malloc(npts * sizeof(float));
		const uint8_t *q = fl;
		for (int i = 0; i < npts; ) {
			uint8_t f = *q++; flags[i++] = f;
			if (f & 8) { int r = *q++; while (r-- && i < npts) flags[i++] = f; }
		}
		int v = 0;
		for (int i = 0; i < npts; i++) {
			uint8_t f = flags[i];
			if (f & 2) { int d = *q++; v += (f & 16) ? d : -d; }
			else if (!(f & 16)) { v += sbe16(q); q += 2; }
			X[i] = v;
		}
		v = 0;
		for (int i = 0; i < npts; i++) {
			uint8_t f = flags[i];
			if (f & 4) { int d = *q++; v += (f & 32) ? d : -d; }
			else if (!(f & 32)) { v += sbe16(q); q += 2; }
			Y[i] = v;
		}
		for (int i = 0; i < npts; i++) {	/* transform, then to pixels */
			float x = m.a * X[i] + m.c * Y[i] + m.e, y = m.b * X[i] + m.d * Y[i] + m.f;
			X[i] = ox + x * sc; Y[i] = oy - y * sc;
		}
		int s = 0;
		for (int c = 0; c < nc; c++) {
			int end = be16(e + 2 * c);
			if (end < s || end >= npts) break;
			int n = end - s + 1;
			/* start at an on-curve point (or the midpoint of the first two off-curve points) */
			float sx, sy; int k0;
			if (flags[s] & 1) { sx = X[s]; sy = Y[s]; k0 = 1; }
			else if (flags[end] & 1) { sx = X[end]; sy = Y[end]; k0 = 0; }
			else { sx = (X[s] + X[end]) / 2; sy = (Y[s] + Y[end]) / 2; k0 = 0; }
			float px = sx, py = sy, cx = 0, cy = 0; int haveC = 0;
			for (int k = k0; k <= n; k++) {
				int i = s + (k % n);
				if (k == n && k0 == 0) i = s;		/* wrap */
				float x = X[i], y = Y[i];
				if (k == n) { x = sx; y = sy; }
				int on = (k == n) ? 1 : (flags[i] & 1);
				if (on) {
					if (haveC) quad(px, py, cx, cy, x, y); else addseg(px, py, x, y);
					px = x; py = y; haveC = 0;
				} else {
					if (haveC) { float mx = (cx + x) / 2, my = (cy + y) / 2; quad(px, py, cx, cy, mx, my); px = mx; py = my; }
					cx = x; cy = y; haveC = 1;
				}
				if (k == n) break;
			}
			if (haveC) quad(px, py, cx, cy, sx, sy);
			s = end + 1;
		}
		free(flags); free(X); free(Y);
		return;
	}
	/* compound glyph */
	const uint8_t *q = p + 10;
	for (;;) {
		unsigned fl = be16(q), gi = be16(q + 2); q += 4;
		float dx, dy;
		if (fl & 1) { dx = sbe16(q); dy = sbe16(q + 2); q += 4; } else { dx = (int8_t)q[0]; dy = (int8_t)q[1]; q += 2; }
		float a = 1, b = 0, c = 0, d = 1;
		if (fl & 8) { a = d = sbe16(q) / 16384.0f; q += 2; }
		else if (fl & 0x40) { a = sbe16(q) / 16384.0f; d = sbe16(q + 2) / 16384.0f; q += 4; }
		else if (fl & 0x80) { a = sbe16(q) / 16384.0f; b = sbe16(q + 2) / 16384.0f; c = sbe16(q + 4) / 16384.0f; d = sbe16(q + 6) / 16384.0f; q += 8; }
		if (!(fl & 2)) dx = dy = 0;			/* point matching: not used by Lucida Grande */
		struct xf n = { m.a * a + m.c * b, m.b * a + m.d * b, m.a * c + m.c * d, m.b * c + m.d * d,
		                m.a * dx + m.c * dy + m.e, m.b * dx + m.d * dy + m.f };
		outline(gi, n, depth + 1);
		if (!(fl & 0x20)) break;
	}
}

/* ---- rasterise the collected segments into coverage (0..255), w x h */
static void raster(uint8_t *out, int w, int h)
{
	int W = w + 2;
	float *acc = calloc(W * h + 1, sizeof(float));
	for (int k = 0; k < nseg; k++) {
		float x0 = segs[k].x0, y0 = segs[k].y0, x1 = segs[k].x1, y1 = segs[k].y1;
		if (y0 == y1) continue;
		float dir = 1;
		if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
		float dxdy = (x1 - x0) / (y1 - y0), x = x0;
		if (y0 < 0) { x -= y0 * dxdy; y0 = 0; }
		if (y1 > h) y1 = h;
		for (int y = (int)y0; (float)y < y1; y++) {
			float ya = y > y0 ? y : y0, yb = y + 1 < y1 ? y + 1 : y1, dy = yb - ya;
			float xn = x + dxdy * dy, d = dy * dir;
			float xa = x < xn ? x : xn, xb = x < xn ? xn : x;
			if (xa < 0) xa = 0; if (xb < 0) xb = 0; if (xa > w) xa = w; if (xb > w) xb = w;
			float *row = acc + y * W;
			int ia = (int)xa; float fa = xa - ia;
			int ib = (int)xb; if ((float)ib < xb) ib++;
			if (ib <= ia + 1) {
				float xm = 0.5f * (x + xn) - ia;
				if (xm < 0) xm = 0; if (xm > 1) xm = 1;
				row[ia] += d - d * xm; row[ia + 1] += d * xm;
			} else {
				float s = 1 / (xb - xa), a0 = 0.5f * s * (1 - fa) * (1 - fa), xf1 = xb - ib + 1, am = 0.5f * s * xf1 * xf1;
				row[ia] += d * a0;
				if (ib == ia + 2) row[ia + 1] += d * (1 - a0 - am);
				else {
					float a1 = s * (1.5f - fa);
					row[ia + 1] += d * (a1 - a0);
					for (int xi = ia + 2; xi < ib - 1; xi++) row[xi] += d * s;
					float a2 = a1 + (ib - ia - 3) * s;
					row[ib - 1] += d * (1 - a2 - am);
				}
				row[ib] += d * am;
			}
			x = xn;
		}
	}
	for (int y = 0; y < h; y++) {
		float sum = 0;
		for (int x = 0; x < w; x++) {
			sum += acc[y * W + x];
			float v = sum < 0 ? -sum : sum;
			if (v > 1) v = 1;
			out[y * w + x] = (uint8_t)(v * 255 + 0.5f);
		}
	}
	free(acc);
	nseg = 0;
}

/* ---- glyph cache: size, glyph, quarter-pixel x offset */
struct gl { int size, g, sub, w, h, left, top; uint8_t *cov; };
static struct gl cache[512];
static int ncache;
static struct gl *glyph(int g, int size, int sub)
{
	for (int i = 0; i < ncache; i++) if (cache[i].g == g && cache[i].size == size && cache[i].sub == sub) return &cache[i];
	if (ncache == 512) { for (int i = 0; i < 512; i++) free(cache[i].cov); ncache = 0; }
	struct gl *e = &cache[ncache++];
	e->g = g; e->size = size; e->sub = sub; e->cov = 0; e->w = e->h = 0;
	uint32_t len; const uint8_t *p = glyph_data(g, &len);
	if (!p || len < 10) return e;
	sc = (float)size / F.upem;
	int xmin = sbe16(p + 2), ymin = sbe16(p + 4), xmax = sbe16(p + 6), ymax = sbe16(p + 8);
	int l = (int)(xmin * sc + sub / 4.0f) - 1, r = (int)(xmax * sc + sub / 4.0f) + 2;
	int t = (int)(ymax * sc) + 2, b = (int)(ymin * sc) - 2;
	e->left = l; e->top = t; e->w = r - l; e->h = t - b;
	if (e->w <= 0 || e->h <= 0 || e->w > 200 || e->h > 200) { e->w = e->h = 0; return e; }
	ox = sub / 4.0f - l; oy = t;
	struct xf id = { 1, 0, 0, 1, 0, 0 };
	outline(g, id, 0);
	e->cov = malloc(e->w * e->h);
	raster(e->cov, e->w, e->h);
	return e;
}

static int utf8(const char **s)
{
	const unsigned char *p = (const unsigned char *)*s;
	int c = *p++;
	if (c >= 0xF0 && (p[0] & 0xC0) == 0x80) { c = (c & 7) << 18 | (p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63); p += 3; }
	else if (c >= 0xE0 && (p[0] & 0xC0) == 0x80) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
	else if (c >= 0xC0 && (p[0] & 0xC0) == 0x80) { c = (c & 31) << 6 | (p[0] & 63); p += 1; }
	*s = (const char *)p;
	return c;
}

int ttf_ok(void) { return F.d != 0; }

float text_width(const char *s, int size)
{
	if (!F.d) return strlen(s) * size * 0.55f;
	float w = 0, k = (float)size / F.upem;
	while (*s) { int g = glyph_index(utf8(&s)); w += advance(g) * k; }
	return w;
}

/* draws at pen x (fractional), baseline y; rgb = colour, alpha 0..255 */
void draw_text(struct canvas *cv, float x, int base, const char *s, int size, uint32_t rgb, int alpha)
{
	if (!F.d) return;
	float k = (float)size / F.upem;
	while (*s) {
		int g = glyph_index(utf8(&s));
		int ix = (int)x, sub = (int)((x - ix) * 4) & 3;
		struct gl *e = glyph(g, size, sub);
		if (e->cov)
			for (int y = 0; y < e->h; y++)
				for (int xx = 0; xx < e->w; xx++) {
					int c = e->cov[y * e->w + xx];
					if (c) blend(cv, ix + e->left + xx, base - e->top + y, rgb, c * alpha / 255);
				}
		x += advance(g) * k;
	}
}

/* fills a polygon (pixel coordinates), anti-aliased, through the same rasteriser */
void fill_poly(struct canvas *cv, const float *pts, int n, uint32_t rgb, int alpha)
{
	float minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;
	for (int i = 0; i < n; i++) {
		if (pts[2 * i] < minx) minx = pts[2 * i]; if (pts[2 * i] > maxx) maxx = pts[2 * i];
		if (pts[2 * i + 1] < miny) miny = pts[2 * i + 1]; if (pts[2 * i + 1] > maxy) maxy = pts[2 * i + 1];
	}
	int x0 = (int)minx - 1, y0 = (int)miny - 1, w = (int)maxx - x0 + 3, h = (int)maxy - y0 + 3;
	if (w <= 0 || h <= 0 || w > 2000 || h > 2000) return;
	nseg = 0;
	for (int i = 0; i < n; i++) {
		int j = (i + 1) % n;
		addseg(pts[2 * i] - x0, pts[2 * i + 1] - y0, pts[2 * j] - x0, pts[2 * j + 1] - y0);
	}
	uint8_t *cov = malloc(w * h);
	raster(cov, w, h);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			if (cov[y * w + x]) blend(cv, x0 + x, y0 + y, rgb, cov[y * w + x] * alpha / 255);
	free(cov);
}
