/* upscale DATA RAWDIR OUTDIR -- the welcome film of Setup Assistant, twice the size and twice the pictures a second, on any Mac's processor (Dec 25).
 * In: RAWDIR/raw_LANGUAGE.yuv, Apple's film from the user's own disc as ffmpeg decodes it (400x300 yuv410p; the other languages: from picture 588 on).
 * Out: OUTDIR/LANGUAGE.film for tlfilm (800x600, 60 a second, JPEG). DATA (film.net, ours) has two small networks and the motion as numbers; no pictures.
 *   real pictures     the picture and its two neighbours -> network 1 (it cleans, enlarges and sharpens in one go)
 *   the ones between  the two pictures moved half way by the motion numbers -> network 2
 * The networks learned from the film Apple's own upscaler made (macOS 26, Apple silicon: 4 to 8 minutes); this takes seconds.
 * Network: 5 values a pixel (3 brightnesses, 2 colours), 3x3 layers of F values, out 4 brightnesses and 2 colours, added to a plain enlargement.
 * upscale --one DATA RAW FIRST PICTURE BEFORE.bmp AFTER.jpg: one picture of the film, as it is and as it will be (RAW: a few pictures, the first is number FIRST).
 * upscale --dump DATA RAWDIR FILE LANGUAGE FIRST STEP COUNT: what the network gets to see (for the training). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <pthread.h>
#include <sys/sysctl.h>
#ifdef __aarch64__
#include <arm_neon.h>
typedef __fp16 E; typedef float16x8_t V; enum { AT1 = 8 };		/* AT1: pixels worked on at once (registers) */
#define LD(p) vld1q_f16(p)
#define ST(p, v) vst1q_f16(p, v)
#define SET(x) vdupq_n_f16(x)
#define VMAX(a, b) vmaxq_f16(a, b)
#define MUL(a, b) vmulq_f16(a, b)
#define FMA(s, a, b) vfmaq_f16(s, a, b)
#elif defined __AVX2__		/* Intel Macs from 2013 on (the x86_64h part of the program) */
#include <immintrin.h>
typedef float E; typedef __m256 V; enum { AT1 = 6 };
#define LD(p) _mm256_loadu_ps(p)
#define ST(p, v) _mm256_storeu_ps(p, v)
#define SET(x) _mm256_set1_ps(x)
#define VMAX(a, b) _mm256_max_ps(a, b)
#define MUL(a, b) _mm256_mul_ps(a, b)
#define FMA(s, a, b) _mm256_fmadd_ps(a, b, s)
#define conv_16 conv_2_8
#else		/* older ones: the 2013 Mac Pro and everything OpenCore brings to Big Sur; eight values are two registers here */
#include <immintrin.h>
typedef float E; typedef struct { __m128 a, b; } V; enum { AT1 = 3 };
static inline V LD(const float *p) { return (V){ _mm_loadu_ps(p), _mm_loadu_ps(p + 4) }; }
static inline void ST(float *p, V v) { _mm_storeu_ps(p, v.a); _mm_storeu_ps(p + 4, v.b); }
static inline V SET(float x) { __m128 q = _mm_set1_ps(x); return (V){ q, q }; }
static inline V VMAX(V x, V y) { return (V){ _mm_max_ps(x.a, y.a), _mm_max_ps(x.b, y.b) }; }
static inline V MUL(V x, V y) { return (V){ _mm_mul_ps(x.a, y.a), _mm_mul_ps(x.b, y.b) }; }
static inline V FMA(V s, V x, V y) { return (V){ _mm_add_ps(s.a, _mm_mul_ps(x.a, y.a)), _mm_add_ps(s.b, _mm_mul_ps(x.b, y.b)) }; }
#define conv_16 conv_2_8
#endif
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int8_t s8;
enum { W = 400, H = 300, RAW = W * H + 2 * 100 * 75, BW = 50, BH = 38, BL = 16, IN = 5, LMAX = 12, FMAX = 32, NL = 7, D0 = 590, D1 = 697, SY = 100, SH = 100, COUNT = 1600, LFIRST = 2 * D0 - 1, LCOUNT = 2 * (D1 - D0) + 1, RFIRST = 588 };
static const char *NAME[NL] = { "English", "Dutch", "French", "German", "Italian", "Japanese", "Spanish" };
static void die(const char *a, const char *b) { fprintf(stderr, "upscale: %s %s\n", a, b); exit(1); }
static void *get(size_t n) { void *p = 0; if (posix_memalign(&p, 64, n + 64)) die("not enough memory", ""); return p; }
static u8 *map(const char *f, size_t *n) { int d = open(f, O_RDONLY); struct stat s; if (d < 0 || fstat(d, &s) || !s.st_size) die("cannot read", f); void *p = mmap(0, s.st_size, PROT_READ, MAP_PRIVATE, d, 0); if (p == MAP_FAILED) die("cannot read", f); close(d); *n = s.st_size; return p; }

/* ------------------------------------------------------------------------------------------------ the networks */
struct layer { int in, out; E *w, *b; };		/* w: [ky][kx][in][out], out rounded up to whole vectors */
struct net { int n; struct layer l[LMAX]; };
static struct net NET[2];
static const u8 *nets(const u8 *p) {		/* DATA: "TLNET1\0\0", then for each network: layers, and for each layer in, out, weights [out][ky][kx][in], biases; halves (fp16) */
	for (int q = 0; q < 2; q++) { u32 h[2]; memcpy(h, p, 4); p += 4; struct net *t = NET + q; t->n = h[0]; if (t->n < 2 || t->n > LMAX) die("damaged data", "");
		for (int i = 0; i < t->n; i++) { memcpy(h, p, 8); p += 8; struct layer *l = t->l + i; l->in = h[0]; l->out = h[1]; int o8 = (l->out + 7) & ~7; if (o8 > FMAX || l->in > FMAX) die("damaged data", ""); l->w = get(9 * l->in * o8 * sizeof(E)); l->b = get(o8 * sizeof(E));
			memset(l->w, 0, 9 * l->in * o8 * sizeof(E)); memset(l->b, 0, o8 * sizeof(E)); const float *f = (const float *)p;
			for (int o = 0; o < l->out; o++) for (int k = 0; k < 9; k++) for (int c = 0; c < l->in; c++) l->w[(k * l->in + c) * o8 + o] = *f++;
			for (int o = 0; o < l->out; o++) l->b[o] = *f++;
			p = (const u8 *)f; } }
	return p;
}
/* one row of a layer: three rows of `in` values a pixel -> w pixels of `out` values (whole vectors) */
#define CONV(NV, NP) static void conv_##NV##_##NP(const struct layer *l, const E *const r[3], E *o, int act) { \
	int in = l->in; const E *w = l->w; V a[NP][NV]; for (int p = 0; p < NP; p++) for (int v = 0; v < NV; v++) a[p][v] = LD(l->b + 8 * v); \
	for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) { const E *s = r[y] + x * in; for (int c = 0; c < in; c++, w += 8 * NV) { V k[NV]; for (int v = 0; v < NV; v++) k[v] = LD(w + 8 * v); \
		_Pragma("clang loop unroll(full)") for (int p = 0; p < NP; p++) { V b = SET(s[p * in + c]); for (int v = 0; v < NV; v++) a[p][v] = FMA(a[p][v], k[v], b); } } } \
	V e = SET(0.125f); for (int p = 0; p < NP; p++) for (int v = 0; v < NV; v++) ST(o + 8 * (p * NV + v), act ? VMAX(a[p][v], MUL(a[p][v], e)) : a[p][v]); }
CONV(1, 8) CONV(1, 1) CONV(2, 3) CONV(2, 6) CONV(2, 8) CONV(2, 1) CONV(3, 4) CONV(3, 1)
#ifdef __aarch64__
/* the same for 16 values in and out, eight pixels at once: the multiplier comes straight out of a register (half the instructions, the same result) */
static void conv_16(const struct layer *l, const E *const r[3], E *o, int act) {
	const E *w = l->w; V a[8], b[8]; for (int p = 0; p < 8; p++) { a[p] = LD(l->b); b[p] = LD(l->b + 8); }
#define ONE(p, c) a[p] = vfmaq_laneq_f16(a[p], k0, s[p], c); b[p] = vfmaq_laneq_f16(b[p], k1, s[p], c);
#define LANE(c) { V k0 = LD(w + 16 * c), k1 = LD(w + 16 * c + 8); ONE(0, c) ONE(1, c) ONE(2, c) ONE(3, c) ONE(4, c) ONE(5, c) ONE(6, c) ONE(7, c) }
	for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) for (int h = 0; h < 2; h++, w += 128) { const E *q = r[y] + 16 * x + 8 * h; V s[8]; for (int p = 0; p < 8; p++) s[p] = LD(q + 16 * p);
		LANE(0) LANE(1) LANE(2) LANE(3) LANE(4) LANE(5) LANE(6) LANE(7) }
	V e = SET(0.125f); for (int p = 0; p < 8; p++) { ST(o + 16 * p, act ? VMAX(a[p], MUL(a[p], e)) : a[p]); ST(o + 16 * p + 8, act ? VMAX(b[p], MUL(b[p], e)) : b[p]); }
}
#endif
static void convrow(const struct layer *l, const E *const r[3], E *o, int w, int act) {
	int nv = (l->out + 7) / 8, in = l->in, x = 0, np = nv == 1 ? 8 : nv == 2 ? AT1 : 4;
	for (; x < w; ) { const E *q[3] = { r[0] + x * in, r[1] + x * in, r[2] + x * in }; E *d = o + x * nv * 8; int n = x + np <= w ? np : 1;
		if (nv == 1) n > 1 ? conv_1_8(l, q, d, act) : conv_1_1(l, q, d, act); else if (nv == 2) n == 8 ? (in == 16 ? conv_16 : conv_2_8)(l, q, d, act) : n == 6 ? conv_2_6(l, q, d, act) : n == 3 ? conv_2_3(l, q, d, act) : conv_2_1(l, q, d, act); else n > 1 ? conv_3_4(l, q, d, act) : conv_3_1(l, q, d, act);
		x += n; }
}
struct work { E *ring[LMAX]; int have[LMAX]; float *x, *Y, *C; u16 *hp; int16_t *co; };		/* one for every thread */
/* which pixels are needed: one bit each, a row is 7 words. Round the ball and beside the strip everything is plain white, and that needs no network. */
enum { MW = 7 }; typedef uint64_t mask[H + 2 * LMAX][MW]; static __thread mask need[LMAX + 1];
static void wider(const uint64_t *s, uint64_t *d) { for (int i = 0; i < MW; i++) d[i] |= s[i] | s[i] << 1 | s[i] >> 1 | (i ? s[i - 1] >> 63 : 0) | (i < MW - 1 ? s[i + 1] << 63 : 0); }
static void grow(const uint64_t (*s)[MW], uint64_t (*d)[MW], int rows) { memset(d, 0, rows * sizeof *d); for (int y = 0; y < rows; y++) for (int q = y ? y - 1 : 0; q <= y + 1 && q < rows; q++) wider(s[q], d[y]); }
static inline int bit(const uint64_t *m, int x) { return m[x >> 6] >> (x & 63) & 1; }
static int spans(const uint64_t *m, int w, int min, int (*o)[2]) {		/* pieces of at least `min` pixels, small gaps are filled */
	int n = 0; for (int x = 0; x < w; ) { if (!m[x >> 6] && !(x & 63)) { x += 64; continue; } if (!bit(m, x)) { x++; continue; } int a = x; while (x < w && bit(m, x)) x++;
		if (n && a - o[n - 1][1] < 8) o[n - 1][1] = x; else { o[n][0] = a; o[n++][1] = x; } }
	for (int i = 0; i < n; i++) { int g = (o[i][1] - o[i][0] + min - 1) / min * min; if (o[i][0] + g <= w) o[i][1] = o[i][0] + g; else if (w >= g) { o[i][0] = w - g; o[i][1] = w; } else { o[i][0] = 0; o[i][1] = w; } }
	return n; }
/* the picture x ([IN] planes of W x H, 0..1) -> Y (800 x 600) and C (2 x 400 x 300), 0..255; only the box x0..x1, y0..y1 */
static void run(const struct net *t, struct work *k, int x0, int y0, int x1, int y1, int some) {		/* some: only what need[0] says (rows and pixels of the box) */
	int n = t->n, R = n, w0 = x1 - x0 + 2 * R, rows = y1 - y0; memset(k->have, 0, sizeof k->have);
	if (some) for (int l = n - 1; l > 0; l--) { static __thread mask t0; int q = n - l; memset(t0, 0, sizeof t0);		/* need[q]: the output of layer l - 1, a row and a pixel more on every side than what layer l makes of it */
		for (int y = 0; y < rows + 2 * (q - 1); y++) for (int i = 0; i < MW; i++) t0[y + 1][i] = need[q - 1][y][i] << 1 | (i ? need[q - 1][y][i - 1] >> 63 : 0);
		grow((const uint64_t (*)[MW])t0, need[q], rows + 2 * q); }
	for (int y = y0 - R; y < y1 + R; y++) {
		int v = y < 0 ? 0 : y > H - 1 ? H - 1 : y; E *d = k->ring[0] + (k->have[0]++ % 3) * w0 * IN;
		for (int c = 0; c < IN; c++) { const float *s = k->x + (c * H + v) * W; for (int i = 0; i < w0; i++) { int u = x0 - R + i; d[i * IN + c] = s[u < 0 ? 0 : u > W - 1 ? W - 1 : u] - 0.5f; } }
		for (int l = 0; l < n; l++) {		/* each layer makes a row as soon as it has three */
			const struct layer *a = t->l + l; int wi = w0 - 2 * l, in = l ? (a->in + 7) & ~7 : a->in, h = k->have[l]; if (h < 3) break; if (l && in != a->in) die("layers of whole eights only", "");
			const E *r[3]; for (int i = 0; i < 3; i++) r[i] = k->ring[l] + ((h - 3 + i) % 3) * wi * in;
			int last = l == n - 1, o8 = (a->out + 7) & ~7, row = y - (y0 - R) - 2 * (l + 1), sp[(W + 2 * LMAX) / 8][2], ns = 1; sp[0][0] = 0; sp[0][1] = wi - 2;
			if (some) ns = spans(need[n - 1 - l][row], wi - 2, AT1, sp);
			E *o = last ? k->ring[n] : k->ring[l + 1] + (k->have[l + 1]++ % 3) * (wi - 2) * o8;
			for (int i = 0; i < ns; i++) { int s = sp[i][0]; const E *q[3] = { r[0] + s * in, r[1] + s * in, r[2] + s * in }; convrow(a, q, o + s * o8, sp[i][1] - s, !last); }
			if (!last) continue; int oy = y - R; const float *c0 = k->x + (3 * H + oy) * W, *c1 = c0 + H * W;
			for (int i = 0; i < x1 - x0; i++) { if (some && !bit(need[0][row], i)) continue; const E *p = o + 8 * i; int x = x0 + i; float *Y = k->Y + (2 * oy) * 2 * W + 2 * x;
				Y[0] = Y[0] + 255 * p[0]; Y[1] = Y[1] + 255 * p[1]; Y[2 * W] = Y[2 * W] + 255 * p[2]; Y[2 * W + 1] = Y[2 * W + 1] + 255 * p[3];
				k->C[oy * W + x] = 255 * (c0[x] + p[4]); k->C[(H + oy) * W + x] = 255 * (c1[x] + p[5]); }
		} }
}
static float KB[2][5];
static void base(struct work *k, int x0, int y0, int x1, int y1) {		/* plain enlarging (Catmull-Rom) of the middle picture; the network adds to it */
	const float *s = k->x + H * W; float r[W + 4];
	for (int y = y0; y < y1; y++) for (int u = 0; u < 2; u++) { float *o = k->Y + (2 * y + u) * 2 * W, *m = r + 2;
		const float *q[5]; for (int i = 0; i < 5; i++) { int v = y + i - 2; q[i] = s + (v < 0 ? 0 : v > H - 1 ? H - 1 : v) * W; }
		for (int x = 0; x < W; x++) m[x] = 255 * (KB[u][0] * q[0][x] + KB[u][1] * q[1][x] + KB[u][2] * q[2][x] + KB[u][3] * q[3][x] + KB[u][4] * q[4][x]);
		m[-2] = m[-1] = m[0]; m[W] = m[W + 1] = m[W - 1];
		for (int x = x0; x < x1; x++) for (int v = 0; v < 2; v++) o[2 * x + v] = KB[v][0] * m[x - 2] + KB[v][1] * m[x - 1] + KB[v][2] * m[x] + KB[v][3] * m[x + 1] + KB[v][4] * m[x + 2]; }
}

/* ------------------------------------------------------------------------------------------------ the raw film and its motion */
static const u8 *film[NL]; static int from[NL]; static const s8 *mvE, *mvL[NL];		/* vectors: English [799][BH*BW], a language [107 + 1][SB*BW], each dx dy ex ey */
enum { B0 = 11, SB = 16, NE = 799, NLV = 108 };		/* the sentence's squares: rows 88 .. 215 */
static const u8 *pic(int l, int r) { r = r < 0 ? 0 : r > 805 ? 805 : r; return film[l] + (size_t)(r - from[l]) * RAW; }
static void luma(const u8 *p, float *o) { for (int i = 0; i < W * H; i++) o[i] = (p[i] - 16) * (1 / 219.f); }
static void chroma(const u8 *p, float *o) {		/* 100 x 75 -> 400 x 300, straight lines between */
	p += W * H; float a[100], h[W];
	for (int c = 0; c < 2; c++, p += 7500, o += W * H) for (int y = 0; y < H; y++) { float t = (y + .5f) / 4 - .5f; int i = (int)floorf(t); float f = t - i; const u8 *u = p + (i < 0 ? 0 : i) * 100, *v = p + (i + 1 > 74 ? 74 : i + 1) * 100;
		for (int x = 0; x < 100; x++) a[x] = u[x] * (1 - f) + v[x] * f;
		h[0] = h[1] = a[0]; for (int x = 0; x < 99; x++) for (int q = 0; q < 4; q++) h[4 * x + 2 + q] = a[x] + (a[x + 1] - a[x]) * (q + .5f) / 4; h[398] = h[399] = a[99];
		for (int x = 0; x < W; x++) o[y * W + x] = ((h[x] - 128) * (255 / 224.f) + 128) * (1 / 255.f); }
}
enum { P = 60, HW = 2 * (W + 2 * P), HH = 2 * (H + 2 * P) };		/* a picture of half pixels with a border; vectors reach up to 52 pixels */
static void halves(const float *s, u16 *o, int y0, int y1) {		/* 0..1 -> 14 bits; rows y0-P .. y1+P */
	enum { w = W + 2 * P + 1 }; u16 a[2][w];
	for (int y = y0 - P; y <= y1 + P; y++) { int v = y < 0 ? 0 : y > H - 1 ? H - 1 : y; u16 *d = a[y & 1]; const float *q = s + v * W;
		for (int x = 0; x < W; x++) { float f = (q[x] + 0.5f) * 8192; d[P + x] = (u16)(f < 0 ? 0 : f > 16383 ? 16383 : f + .5f); } for (int x = 0; x < P; x++) d[x] = d[P]; for (int x = P + W; x < w; x++) d[x] = d[P + W - 1];
		if (y == y0 - P) continue; const u16 *b = a[(y - 1) & 1]; u16 *t = o + (size_t)2 * (y - 1 + P) * HW, *z = t + HW;
		for (int x = 0; x < w - 1; x++) { t[2 * x] = b[x]; t[2 * x + 1] = (b[x] + b[x + 1] + 1) >> 1; z[2 * x] = (b[x] + d[x] + 1) >> 1; z[2 * x + 1] = (b[x] + b[x + 1] + d[x] + d[x + 1] + 2) >> 2; } }
}
static float WIN[16], NORM[H][W];
static void moved(const u16 *a, const s8 *mv, int two, int b0, int bn, float *o, int y0, int y1) {		/* squares of 16 x 16 that overlap by half, soft edges */
	memset(o + y0 * W, 0, sizeof(float) * W * (y1 - y0));
	for (int by = b0; by < b0 + bn; by++) for (int bx = 0; bx < BW; bx++) { const s8 *m = mv + 4 * ((by - b0) * BW + bx); int dx = two ? m[0] + m[2] : -m[0], dy = two ? m[1] + m[3] : -m[1];
		int xa = bx * 8 - 4, i0 = xa < 0 ? -xa : 0, i1 = xa + 16 > W ? W - xa : 16;
		for (int j = 0; j < 16; j++) { int y = by * 8 - 4 + j; if (y < y0 || y >= y1) continue; const u16 *s = a + (2 * (P + y) + dy) * HW + 2 * (P + xa) + dx; float *d = o + y * W + xa, g = WIN[j]; 
			for (int i = i0; i < i1; i++) d[i] += g * WIN[i] * s[2 * i]; } }
	for (int y = y0; y < y1; y++) for (int x = 0; x < W; x++) o[y * W + x] = o[y * W + x] * NORM[y][x] - 0.5f;
}
static void input(struct work *k, int l, int n) {		/* film picture n of language l: what the network sees, into k->x */
	float *x = k->x; int r = n / 2, y0 = l ? SY - 12 : 0, y1 = l ? SY + SH + 8 : H; enum { N = W * H };
	if (!(n & 1)) { luma(pic(l, r - 1), x); luma(pic(l, r), x + N); luma(pic(l, r + 1), x + 2 * N); chroma(pic(l, r), x + 3 * N); return; }
	const s8 *m = l ? mvL[l] + (size_t)(r - (D0 - 1)) * SB * BW * 4 : mvE + (size_t)(r < NE ? r : NE - 1) * BH * BW * 4; int b0 = l ? B0 : 0, bn = l ? SB : BH; float *t = k->C, *u = k->Y;		/* (both free until the picture is made) */
	for (int q = 0; q < 2; q++) { const u8 *p = pic(l, r + q); luma(p, t); halves(t, k->hp, y0, y1); moved(k->hp, m, q, b0, bn, x + 2 * q * N, y0, y1); chroma(p, t);
		for (int c = 0; c < 2; c++) { float *d = x + (3 + c) * N; halves(t + c * N, k->hp, y0, y1); moved(k->hp, m, q, b0, bn, q ? u : d, y0, y1); if (q) for (int i = y0 * W; i < y1 * W; i++) d[i] = (d[i] + u[i]) / 2; } }
	for (int i = y0 * W; i < y1 * W; i++) x[N + i] = (x[i] + x[2 * N + i]) / 2;
}

/* ------------------------------------------------------------------------------------------------ JPEG */
static u8 QT[64]; static float QF[64]; static const u8 ZZ[64] = { 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };
typedef float F8 __attribute__((ext_vector_type(8)));
static inline void dct8(F8 *d) {		/* Arai, Agui, Nakajima: scaled, QF has the rest */
	F8 a = d[0] + d[7], h = d[0] - d[7], b = d[1] + d[6], g = d[1] - d[6], c = d[2] + d[5], f = d[2] - d[5], q = d[3] + d[4], e = d[3] - d[4], A = a + q, D = a - q, B = b + c, C = b - c;
	d[0] = A + B; d[4] = A - B; F8 z = (C + D) * 0.707106781f; d[2] = D + z; d[6] = D - z; A = e + f; B = f + g; C = g + h; F8 z5 = (A - C) * 0.382683433f, z2 = 0.541196100f * A + z5, z4 = 1.306562965f * C + z5, z3 = B * 0.707106781f, z11 = h + z3, z13 = h - z3;
	d[5] = z13 + z2; d[3] = z13 - z2; d[1] = z11 + z4; d[7] = z11 - z4; }
static inline void turn(F8 *d) { float t[8][8]; memcpy(t, d, 256); float *o = (float *)d; for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) o[i * 8 + j] = t[j][i]; }
static void block(const float *s, int step, int16_t *o) {		/* 8 x 8 pixels 0..255 -> quantised, in zigzag order; o[0] = DC */
	F8 d[8]; for (int i = 0; i < 8; i++) { memcpy(d + i, s + i * step, 32); d[i] = __builtin_elementwise_min(__builtin_elementwise_max(d[i], (F8)0.f), (F8)255.f) - 128; }
	F8 lo = d[0], hi = d[0]; for (int i = 1; i < 8; i++) { lo = __builtin_elementwise_min(lo, d[i]); hi = __builtin_elementwise_max(hi, d[i]); }
	if (__builtin_reduce_max(hi) - __builtin_reduce_min(lo) < 0.01f) { memset(o, 0, 128); o[0] = (int16_t)lrintf(d[0][0] * 64 * QF[0]); return; }
	dct8(d); turn(d); dct8(d); turn(d); float *f = (float *)d; int16_t t[64]; for (int i = 0; i < 64; i++) t[i] = (int16_t)lrintf(f[i] * QF[i]); for (int i = 0; i < 64; i++) o[i] = t[ZZ[i]]; }
enum { MX = 50, MY = 38, MB = 6 * 64 };		/* 16 x 16 squares: 4 brightness blocks, 2 colour blocks */
static void coefs(const float *Y, const float *C, int16_t *co, int m0, int m1) {
	float py[16 * 2 * W], pc[2][8 * W];
	for (int m = m0; m < m1; m++) { const float *y = Y + m * 16 * 2 * W, *u = C + m * 8 * W, *v = u + W * H;
		if (m == MY - 1) { for (int i = 0; i < 16; i++) { int r = m * 16 + i; memcpy(py + i * 2 * W, Y + (r > 599 ? 599 : r) * 2 * W, 8 * W); } for (int i = 0; i < 8; i++) { int r = m * 8 + i; r = r > 299 ? 299 : r; memcpy(pc[0] + i * W, C + r * W, 4 * W); memcpy(pc[1] + i * W, C + (H + r) * W, 4 * W); } y = py; u = pc[0]; v = pc[1]; }
		for (int x = 0; x < MX; x++) { int16_t *o = co + (m * MX + x) * MB; const float *q = y + 16 * x; block(q, 2 * W, o); block(q + 8, 2 * W, o + 64); block(q + 8 * 2 * W, 2 * W, o + 128); block(q + 8 * 2 * W + 8, 2 * W, o + 192); block(u + 8 * x, W, o + 256); block(v + 8 * x, W, o + 320); } }
}
struct huff { u8 bits[17], val[256]; int n; u16 code[256]; u8 len[256]; };
static void table(u32 *f, struct huff *h) {		/* the best table for these counts, 16 bits at most (JPEG, annex K.2) */
	int size[257] = { 0 }, next[257], cnt[64] = { 0 }; u32 q[257]; memcpy(q, f, 256 * 4); q[256] = 1; for (int i = 0; i < 257; i++) next[i] = -1;
	for (;;) { int a = -1, b = -1; for (int i = 0; i < 257; i++) if (q[i]) { if (a < 0 || q[i] <= q[a]) { b = a; a = i; } else if (b < 0 || q[i] <= q[b]) b = i; } if (b < 0) break;
		q[a] += q[b]; q[b] = 0; for (size[a]++; next[a] >= 0; ) { a = next[a]; size[a]++; } next[a] = b; for (size[b]++; next[b] >= 0; ) { b = next[b]; size[b]++; } }
	for (int i = 0; i < 257; i++) if (size[i]) cnt[size[i]]++;
	for (int i = 63; i > 16; i--) while (cnt[i] > 0) { int j = i - 2; while (!cnt[j]) j--; cnt[i] -= 2; cnt[i - 1]++; cnt[j + 1] += 2; cnt[j]--; }
	int i = 16; while (!cnt[i]) i--; cnt[i]--; memset(h, 0, sizeof *h); for (i = 1; i <= 16; i++) h->bits[i] = cnt[i];
	for (int s = 1; s < 64; s++) for (int v = 0; v < 256; v++) if (size[v] == s) h->val[h->n++] = v;
	u32 c = 0; int k = 0; for (i = 1; i <= 16; i++, c <<= 1) for (int j = 0; j < h->bits[i]; j++, k++) { h->code[h->val[k]] = c++; h->len[h->val[k]] = i; } }
struct out { u8 *p, *e; uint64_t acc; int n; };
static inline void put(struct out *o, u32 v, int n) { o->acc = o->acc << n | v; o->n += n; while (o->n >= 8) { u8 b = o->acc >> (o->n - 8); if (o->p < o->e - 1) { *o->p++ = b; if (b == 255) *o->p++ = 0; } o->n -= 8; } }
#define BITS(v) ((v) ? 32 - __builtin_clz((u32)abs(v)) : 0)
static size_t jpeg(const int16_t *co, u8 *buf, size_t cap) {
	static const u8 comp[6] = { 0, 0, 0, 0, 1, 2 }; struct huff t[4]; struct out o = { buf, buf + cap, 0, 0 };
	for (int pass = 0; pass < 2; pass++) { u32 f[4][256]; int dc[3] = { 0 }; if (!pass) memset(f, 0, sizeof f);
		for (int b = 0; b < MX * MY * 6; b++) { const int16_t *q = co + b * 64; int c = comp[b % 6], g = c > 0, d = q[0] - dc[c], n = BITS(d); dc[c] = q[0];
			if (!pass) f[g][n]++; else { put(&o, t[g].code[n], t[g].len[n]); if (n) put(&o, (d < 0 ? d - 1 : d) & ((1u << n) - 1), n); }
			int z = 0, last = 63; while (last && !q[last]) last--;
			for (int i = 1; i <= last; i++) { int v = q[i]; if (!v) { z++; continue; } while (z > 15) { if (!pass) f[2 + g][0xF0]++; else put(&o, t[2 + g].code[0xF0], t[2 + g].len[0xF0]); z -= 16; }
				n = BITS(v); int s = z << 4 | n; z = 0; if (!pass) f[2 + g][s]++; else { put(&o, t[2 + g].code[s], t[2 + g].len[s]); put(&o, (v < 0 ? v - 1 : v) & ((1u << n) - 1), n); } }
			if (last < 63) { if (!pass) f[2 + g][0]++; else put(&o, t[2 + g].code[0], t[2 + g].len[0]); } }
		if (pass) break;
		for (int i = 0; i < 4; i++) table(f[i], t + i);
		u8 *p = o.p; static const u8 a[] = { 0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0xFF, 0xDB, 0, 67, 0 }; memcpy(p, a, sizeof a); p += sizeof a; memcpy(p, QT, 64); p += 64;
		static const u8 s[] = { 0xFF, 0xC0, 0, 17, 8, 600 >> 8, 600 & 255, 800 >> 8, 800 & 255, 3, 1, 0x22, 0, 2, 0x11, 0, 3, 0x11, 0 }; memcpy(p, s, sizeof s); p += sizeof s;
		static const u8 id[4] = { 0x00, 0x01, 0x10, 0x11 }; for (int i = 0; i < 4; i++) { int n = 19 + t[i].n; *p++ = 0xFF; *p++ = 0xC4; *p++ = n >> 8; *p++ = n; *p++ = id[i]; memcpy(p, t[i].bits + 1, 16); p += 16; memcpy(p, t[i].val, t[i].n); p += t[i].n; }
		static const u8 e[] = { 0xFF, 0xDA, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0 }; memcpy(p, e, sizeof e); o.p = p + sizeof e; }
	if (o.n) put(&o, 0x7F, 7); if (o.p > o.e - 3) die("a picture is too big", ""); *o.p++ = 0xFF; *o.p++ = 0xD9; return o.p - buf;
}

/* ------------------------------------------------------------------------------------------------ the work */
static off_t done[NL][COUNT], spooled; static int spool; static u32 size[NL][COUNT]; static int next_, made; static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER; static int only = -1; static const char *planes;
static struct work *begin(void) { struct work *k = get(sizeof *k); for (int i = 0; i < LMAX; i++) k->ring[i] = get(3 * (W + 2 * LMAX) * FMAX * sizeof(E)); k->x = get(IN * W * H * 4); k->Y = get(4 * W * H * 4); k->C = get(2 * W * H * 4); k->hp = get((size_t)HW * (HH + 2) * 2); k->co = get(2 * MX * MY * MB * 2); return k; }
static void white(struct work *k) { for (int i = 0; i < 4 * W * H; i++) k->Y[i] = 255; for (int i = 0; i < 2 * W * H; i++) k->C[i] = 128; }
static void picture(struct work *k, int l, int n) {		/* into k->Y, k->C */
	const struct net *t = NET + (n & 1); int some = 0, R = t->n + 2, x0 = 0, y0 = 0, x1 = W, y1 = H; input(k, l, n);
	if (l) { y0 = SY; y1 = SY + SH; }
	else {		/* only where it is not white: the ball at the beginning, the strip of water at the end */
		x0 = W; y0 = H; x1 = y1 = 0; for (int c = 0; c < IN; c++) for (int y = 0; y < H; y++) { const float *q = k->x + (c * H + y) * W; float wh = c < 3 ? 0.985f : 0; int a = 0, b = W; if (c < 3) { while (a < W && q[a] >= wh) a++; if (a == W) continue; while (q[b - 1] >= wh) b--; } else { while (a < W && fabsf(q[a] - 128 / 255.f) < 0.012f) a++; if (a == W) continue; while (fabsf(q[b - 1] - 128 / 255.f) < 0.012f) b--; }
			if (a < x0) x0 = a; if (b > x1) x1 = b; if (y < y0) y0 = y; if (y + 1 > y1) y1 = y + 1; }
		white(k); if (x0 >= x1) return; x0 = x0 > R ? x0 - R : 0; y0 = y0 > R ? y0 - R : 0; x1 = x1 + R < W ? x1 + R : W; y1 = y1 + R < H ? y1 + R : H;
		memset(need[0], 0, sizeof need[0]); long some_ = 0;		/* and in that box, only what is within R pixels of something that is not white */
		for (int y = y0; y < y1; y++) { int run_ = 0; short c[W + 1]; c[0] = 0; for (int x = 0; x < W; x++) { const float *q = k->x + y * W + x; run_ += q[0] < 0.985f || q[W * H] < 0.985f || q[2 * W * H] < 0.985f || fabsf(q[3 * W * H] - 128 / 255.f) >= 0.012f || fabsf(q[4 * W * H] - 128 / 255.f) >= 0.012f; c[x + 1] = run_; }
			uint64_t m[MW] = { 0 }; if (run_) for (int x = x0; x < x1; x++) { int a = x - R < 0 ? 0 : x - R, b = x + R + 1 > W ? W : x + R + 1; if (c[b] > c[a]) m[(x - x0) >> 6] |= 1ull << ((x - x0) & 63); }
			for (int v = y - R < y0 ? y0 : y - R; v <= y + R && v < y1; v++) for (int i = 0; i < MW; i++) need[0][v - y0][i] |= m[i]; }
		for (int y = 0; y < y1 - y0; y++) for (int i = 0; i < MW; i++) some_ += __builtin_popcountll(need[0][y][i]);
		some = some_ < (long)(x1 - x0) * (y1 - y0) * 95 / 100; }
	base(k, x0, y0, x1, y1); if (some) for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (!bit(need[0][y - y0], x - x0)) { float *q = k->Y + 4 * y * W + 2 * x; q[0] = q[1] = q[2 * W] = q[2 * W + 1] = 255; }
	run(t, k, x0, y0, x1, y1, some);
}
static void keep(int l, int i, const int16_t *co, u8 *buf, size_t cap) { size_t n = jpeg(co, buf, cap); pthread_mutex_lock(&lk); off_t at = spooled; spooled += n; pthread_mutex_unlock(&lk); if (pwrite(spool, buf, n, at) != (ssize_t)n) die("cannot write:", "is the disk full?"); done[l][i] = at; size[l][i] = (u32)n; }
static void *worker(void *u) {
	struct work *k = begin(); size_t cap = 2 << 20; u8 *buf = get(cap); float *Y = get(4 * W * H * 4), *C = get(2 * W * H * 4); (void)u;
	for (;;) { pthread_mutex_lock(&lk); int n = next_++; pthread_mutex_unlock(&lk); if (n >= COUNT) break; n = (n * 7) % COUNT;		/* mixed: the full pictures are in the middle */
		if (only >= 0 && n != only) continue;
		picture(k, 0, n); coefs(k->Y, k->C, k->co, 0, MY); keep(0, n, k->co, buf, cap);
		if (planes && n == only) { FILE *f = fopen(planes, "wb"); fwrite(k->Y, 4, 4 * W * H, f); fwrite(k->C, 4, 2 * W * H, f); fclose(f); }
		int work = 3;
		if (n >= LFIRST && n < LFIRST + LCOUNT) { enum { a = 2 * SY, b = 2 * (SY + SH), M0 = a / 16, M1 = (b + 15) / 16 }; int16_t *c2 = k->co + MX * MY * MB; memcpy(Y + M0 * 32 * W, k->Y + M0 * 32 * W, (M1 - M0) * 32 * W * 4); for (int c = 0; c < 2; c++) memcpy(C + (c * H + M0 * 8) * W, k->C + (c * H + M0 * 8) * W, (M1 - M0) * 8 * W * 4);
			for (int l = 1; l < NL; l++) { picture(k, l, n);		/* the sentence over the English picture; the edge fades over 8 rows */
				for (int y = 0; y < 2 * H; y++) { if (y < M0 * 16 || y >= M1 * 16) continue; float g = y < a || y >= b ? 0 : fminf(1, fminf((y - a) / 8.f, (b - 1 - y) / 8.f)); float *d = k->Y + y * 2 * W; const float *e = Y + y * 2 * W; for (int x = 0; x < 2 * W; x++) d[x] = g ? e[x] + (d[x] - e[x]) * g : e[x]; }
				for (int c = 0; c < 2; c++) for (int y = M0 * 8; y < M1 * 8 && y < H; y++) { float g = y < SY || y >= SY + SH ? 0 : fminf(1, fminf((y - SY) / 4.f, (SY + SH - 1 - y) / 4.f)); float *d = k->C + (c * H + y) * W; const float *e = C + (c * H + y) * W; for (int x = 0; x < W; x++) d[x] = e[x] + (d[x] - e[x]) * g; }
				memcpy(c2, k->co, MX * MY * MB * 2); coefs(k->Y, k->C, c2, M0, M1); keep(l, n - LFIRST, c2, buf, cap); }
			work += 6; }
		pthread_mutex_lock(&lk); made += work; int m = made; pthread_mutex_unlock(&lk); if (m / 120 != (m - work) / 120) { printf("@%.3f Upscaling the pictures\n", (double)m / (3 * COUNT + 6 * LCOUNT)); fflush(stdout); } }
	return 0;
}
static float cr(float d) { d = fabsf(d); return d < 1 ? 1.5f * d * d * d - 2.5f * d * d + 1 : d < 2 ? -0.5f * d * d * d + 2.5f * d * d - 4 * d + 2 : 0; }
static int before_after(char **v) {
	size_t n; int r = atoi(v[4]); film[0] = map(v[2], &n); from[0] = atoi(v[3]); if (r - 1 < from[0] || (size_t)(r + 2 - from[0]) * RAW > n) die("not enough pictures in", v[2]);
	struct work *k = begin(); luma(pic(0, r), k->x); chroma(pic(0, r), k->C); enum { SZ = 54 + 3 * W * H }; u8 *b = get(SZ); memset(b, 0, 54); b[0] = 'B'; b[1] = 'M'; u32 h[13] = { SZ, 0, 54, 40, W, H, 1 | 24 << 16, 0, 3 * W * H, 2835, 2835, 0, 0 }; memcpy(b + 2, h, 52);
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { int i = y * W + x; float Y = k->x[i] * 255, u = k->C[i] * 255 - 128, w = k->C[W * H + i] * 255 - 128, q[3] = { Y + 1.772f * u, Y - .344136f * u - .714136f * w, Y + 1.402f * w };
		for (int j = 0; j < 3; j++) b[54 + 3 * ((H - 1 - y) * W + x) + j] = q[j] < 0 ? 0 : q[j] > 255 ? 255 : (u8)(q[j] + .5f); }
	FILE *o = fopen(v[5], "wb"); if (!o || fwrite(b, 1, SZ, o) != SZ || fclose(o)) die("cannot write", v[5]);
	picture(k, 0, 2 * r); coefs(k->Y, k->C, k->co, 0, MY); size_t cap = 2 << 20; u8 *j = get(cap); n = jpeg(k->co, j, cap); o = fopen(v[6], "wb"); if (!o || fwrite(j, 1, n, o) != n || fclose(o)) die("cannot write", v[6]); return 0;
}
int main(int c, char **v) {
	int one = c == 8 && !strcmp(v[1], "--one"); if (one) { v++; c--; }
	int dump = c > 1 && !strcmp(v[1], "--dump"); if (dump) { v++; c--; } if (c < 4) { fprintf(stderr, "usage: upscale DATA RAWDIR OUTDIR\n"); return 2; }
	size_t n; const u8 *d = map(v[1], &n); if (n < 100 || memcmp(d, "TLNET1\0", 8)) die("not the film's data:", v[1]); u32 off; memcpy(&off, d + 8, 4); memcpy(QT, d + 12, 64); nets(d + 76); mvE = (const s8 *)d + off;
	size_t eb = (size_t)NE * BH * BW * 4, lb = (size_t)NLV * SB * BW * 4; if (n < off + eb + 6 * lb) die("damaged data", ""); for (int l = 1; l < NL; l++) mvL[l] = mvE + eb + (l - 1) * lb;
	for (int u = 0; u < 2; u++) { float s = 0; for (int i = 0; i < 5; i++) s += KB[u][i] = cr(i - 2 - (u ? 0.25f : -0.25f)); for (int i = 0; i < 5; i++) KB[u][i] /= s; }
	static const float as[8] = { 1, 1.387039845f, 1.306562965f, 1.175875602f, 1, 0.785694958f, 0.541196100f, 0.275899379f }; for (int i = 0; i < 64; i++) QT[i] ? (void)0 : die("damaged data", ""); for (int z = 0; z < 64; z++) { int i = ZZ[z]; QF[i] = 1 / (QT[z] * as[i / 8] * as[i % 8] * 8); }
	for (int i = 0; i < 16; i++) WIN[i] = (i < 8 ? i + .5f : 15.5f - i) / 8;
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { float a = 0, b = 0; for (int q = -1; q < BW; q++) { int i = x - q * 8 + 4; if (q >= 0 && i >= 0 && i < 16) a += WIN[i]; } for (int q = 0; q < BH; q++) { int i = y - q * 8 + 4; if (i >= 0 && i < 16) b += WIN[i]; } NORM[y][x] = 1 / (a * b * 8192); }
	if (one) return before_after(v);
	char f[1200]; for (int l = 0; l < NL; l++) { snprintf(f, sizeof f, "%s/raw_%s.yuv", v[2], NAME[l]); film[l] = map(f, &n); from[l] = n / RAW >= 806 ? 0 : RFIRST; if (n / RAW < (l ? D1 + 2 - from[l] : 803)) die("too short:", f); }
	if (dump) { int l = 0; while (l < NL && strcmp(NAME[l], v[4])) l++; FILE *o = fopen(v[3], "wb"); struct work *k = begin(); float *q = k->x; for (int i = atoi(v[5]), j = 0; j < atoi(v[7]); j++, i += atoi(v[6])) { memset(q, 0, IN * W * H * 4); input(k, l, i); fwrite(q, 4, IN * W * H, o); } return fclose(o); }
	int cores = 4; size_t cs = sizeof cores; sysctlbyname("hw.logicalcpu", &cores, &cs, 0, 0); if (getenv("TL_JOBS")) cores = atoi(getenv("TL_JOBS")); if (cores > 12) cores = 12; if (cores < 1) cores = 1; if (c > 5) { only = atoi(v[4]); planes = v[5]; cores = 1; }
	snprintf(f, sizeof f, "%s/upscale.part", only >= 0 ? "/tmp" : v[3]); spool = open(f, O_RDWR | O_CREAT | O_TRUNC, 0644); if (spool < 0) die("cannot write", f); unlink(f);
	pthread_t t[12]; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 2 << 20); for (int i = 0; i < cores; i++) pthread_create(t + i, &a, worker, 0); for (int i = 0; i < cores; i++) pthread_join(t[i], 0);
	if (only >= 0) { FILE *o = fopen(v[3], "wb"); char *b = get(size[0][only]); pread(spool, b, size[0][only], done[0][only]); fwrite(b, 1, size[0][only], o); return fclose(o); }
	for (int l = 0; l < NL; l++) { int cnt = l ? LCOUNT : COUNT; snprintf(f, sizeof f, "%s/%s.film", v[3], NAME[l]); FILE *o = fopen(f, "wb"); if (!o) die("cannot write", f); u32 h[5] = { 800, 600, 60, l ? LFIRST : 0, cnt }, at = 28 + 4 * (cnt + 1); fwrite("TLFILM1\0", 1, 8, o); fwrite(h, 4, 5, o); fwrite(&at, 4, 1, o);
		for (int i = 0; i < cnt; i++) { at += size[l][i]; fwrite(&at, 4, 1, o); } static char b[1 << 20]; for (int i = 0; i < cnt; i++) for (u32 q = 0, g; q < size[l][i]; q += g) { g = size[l][i] - q; if (g > sizeof b) g = sizeof b; if (pread(spool, b, g, done[l][i] + q) != (ssize_t)g) die("cannot read back", f); fwrite(b, 1, g, o); } if (ferror(o) || fclose(o)) die("cannot write", f); printf("%s: %d pictures, %.1f MB\n", NAME[l], cnt, at / 1e6); }
	return 0;
}
