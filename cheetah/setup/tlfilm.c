/* tlfilm FILM LANGUAGE-FILM-or-"-" SCREEN-WIDTH SCREEN-HEIGHT -- plays Setup Assistant's welcome film, Dec 24.
 * Apple's film is Sorenson Video, 400 x 300, drawn twice as big; its decoder (QuickTimePowerPlug, a PEF file) runs in the interpreter
 * here and could not keep up. This plays a film made from the user's own copy (cheetah/setup/make_film.py: 800 x 600, 60 a second, one
 * JPEG per frame, so a late frame is simply left out) straight onto the screen (kern.cheetah_ui, op 9), over Setup Assistant's window.
 * Setup Assistant starts it early (first picture at once, reading ahead) and writes a byte to its stdin when the music starts.
 * After TURN seconds the page comes up beside the strip of water on the left, which goes on until Apple's own panel shows it.
 * File: "TLFILM1\0", w, h, fps, first frame, count, count + 1 offsets (little-endian), the frames. The language film replaces its range. */
#include <tiny_all.h>
#include <stddef.h>
#include <stdint.h>
#define TURN 24000000LL		/* us: _CallMeWhen in -[MBIntroMovieView setMovie:] */
#define STRIP 162
#define FADE 500000LL
static unsigned char *arena; static size_t arenaAt; enum { ARENA = 12 << 20 };
static void *am(size_t n) { size_t a = (arenaAt + 31) & ~31u; if (a + n > ARENA) return 0; arenaAt = a + n; return arena + a; }
static void *ar(void *p, size_t o, size_t n) { void *q = am(n); if (q && p) memcpy(q, p, o < n ? o : n); return q; }
#define STBI_MALLOC(n) am(n)
#define STBI_FREE(p) ((void)(p))
#define STBI_REALLOC(p, n) ar(p, 0, n)
#define STBI_REALLOC_SIZED(p, o, n) ar(p, o, n)
#define STBI_ASSERT(x) ((void)0)
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_FAILURE_STRINGS
#define STBI_ONLY_JPEG
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include "../../third_party/dl-stb/stb_image.h"
#include <emmintrin.h>
int atoi(const char *s);

struct film { int fd, w, h, fps, first, count; uint32_t *off; unsigned char *mem; size_t size, got; };
static long long wall(void) { struct timeval t; gettimeofday(&t, 0); return t.tv_sec * 1000000LL + t.tv_usec; }
/* The film's own clock: the processor's counter.  The Mac's clock is set from the network while the film plays on the first start, and
 * the film would jump with it: forward = over at once (a white page until the music ends), back = the picture stands still. */
static double ticks;			/* of the counter in a microsecond; 0: not known */
static long long now(void)
{
	static long long last; static unsigned long long first;
	if (ticks <= 0) return wall();
	unsigned long long c = __builtin_ia32_rdtsc(); if (!first) first = c;
	long long t = (long long)((double)(c - first) / ticks); if (c < first || t < last) t = last;
	return last = t;
}
static void clock_start(void)		/* measured three times, 40 ms each: the clock may be set during one of them, the middle value is right */
{
	double v[3];
	for (int i = 0; i < 3; i++) {
		long long a = wall(), b; unsigned long long c = __builtin_ia32_rdtsc();
		struct timeval t = { 0, 40000 }; select(0, 0, 0, 0, &t);
		b = wall() - a; c = __builtin_ia32_rdtsc() - c; v[i] = b > 0 ? (double)c / b : 0;
	}
	double lo = v[0] < v[1] ? v[0] : v[1], hi = v[0] < v[1] ? v[1] : v[0]; lo = v[2] < lo ? lo : v[2] > hi ? hi : v[2];
	if (lo > 300 && lo < 8000) ticks = lo;		/* 0.3 to 8 GHz */
}
static int more(struct film *f, size_t want)		/* reads ahead: at least up to want */
{
	while (f->got < want) {
		size_t n = f->size - f->got; if (n > 262144) n = 262144;
		ssize_t r = read(f->fd, f->mem + f->got, n);
		if (r <= 0) return -1;
		f->got += r;
	}
	return 0;
}
static int film_open(struct film *f, const char *path)
{
	memset(f, 0, sizeof *f);
	f->fd = open(path, O_RDONLY, 0);
	if (f->fd < 0) return -1;
	f->size = lseek(f->fd, 0, 2); lseek(f->fd, 0, 0);
	if (f->size < 32 || f->size > 400u << 20 || !(f->mem = malloc(f->size)) || more(f, 28)) return -1;
	uint32_t *h = (uint32_t *)(f->mem + 8);
	if (memcmp(f->mem, "TLFILM1", 8)) return -1;
	f->w = h[0]; f->h = h[1]; f->fps = h[2]; f->first = h[3]; f->count = h[4];
	if (f->w < STRIP || f->w > 1024 || f->h < 1 || f->h > 800 || f->fps < 1 || f->fps > 120 || f->count < 1 || f->count > 20000 || more(f, 28 + 4 * (f->count + 1))) return -1;
	f->off = (uint32_t *)(f->mem + 28);
	for (int k = 0; k < f->count; k++) if (f->off[k + 1] < f->off[k]) return -1;
	return f->off[f->count] <= f->size ? 0 : -1;
}
static int *msg;				/* 6 words, then the pixels */
static int ui(int op, int a, int b, int c, int d, int e, int len)
{
	int mib[2] = { 1, 68 }, h[6] = { op, a, b, c, d, e };
	memcpy(msg, h, 24);
	return sysctl(mib, 2, 0, 0, msg, 24 + len);
}
static int decode(struct film *a, struct film *l, int k, int cols, int alpha)	/* frame k's first cols columns into msg, 0xAARRGGBB */
{
	struct film *f = l && k >= l->first && k < l->first + l->count ? l : a;
	int i = k - f->first, w, h, n;
	if (i < 0 || i >= f->count || more(f, f->off[i + 1])) return -1;
	arenaAt = 0;
	unsigned char *p = stbi_load_from_memory(f->mem + f->off[i], f->off[i + 1] - f->off[i], &w, &h, &n, 4);
	if (!p || w != a->w || h != a->h) return -1;
	uint32_t *d = (uint32_t *)(msg + 6);
	const __m128i ag = _mm_set1_epi32(0xff00ff00), rb = _mm_set1_epi32(0x00ff00ff);
	for (int y = 0; y < h; y++, d += cols) {
		const uint32_t *s = (const uint32_t *)p + y * w; int x = 0;
		if (alpha == 255) for (; x + 4 <= cols; x += 4) {
			__m128i v = _mm_loadu_si128((const __m128i *)(s + x)), q = _mm_and_si128(v, rb);
			_mm_storeu_si128((__m128i *)(d + x), _mm_or_si128(_mm_and_si128(v, ag), _mm_or_si128(_mm_slli_epi32(q, 16), _mm_srli_epi32(q, 16))));
		}
		for (; x < cols; x++) { uint32_t v = s[x], r = (v & 255) * alpha / 255, g = (v >> 8 & 255) * alpha / 255, b = (v >> 16 & 255) * alpha / 255; d[x] = (uint32_t)alpha << 24 | r << 16 | g << 8 | b; }
	}
	return 0;
}
static int asked(int us)			/* a byte from Setup Assistant: 1, 0 not yet, -1 it is gone */
{
	int f[32] = { 1 }; struct timeval t = { us / 1000000, us % 1000000 }; char c;		/* descriptor 0 */

	if (select(1, (fd_set *)f, 0, 0, &t) <= 0) return 0;
	return read(0, &c, 1) == 1 ? 1 : -1;
}
int main(int argc, char **argv)
{
	static struct film A, L; struct film *l = 0;
	if (argc < 2 || film_open(&A, argv[1])) return 2;
	if (argc > 2 && !film_open(&L, argv[2]) && L.w == A.w && L.h == A.h && L.fps == A.fps) l = &L;
	arena = malloc(ARENA); msg = malloc(32 + A.w * A.h * 4);
	if (!arena || !msg) return 3;
	int sw = argc > 4 ? atoi(argv[3]) : 0, sh = argc > 4 ? atoi(argv[4]) : 0;	/* the screen's size, from Setup Assistant */
	if (sw < A.w || sh < A.h) return 4;
	int X = (sw - A.w) / 2, Y = (sh - A.h) / 2;
	if (decode(&A, l, 0, A.w, 255)) return 5;
	if (ui(9, X, Y, A.w, A.h, 0, A.w * A.h * 4) < 0) { int e = errno; return 32 + e; }
	clock_start();
	more(&A, A.size < 6u << 20 ? A.size : 6u << 20);
	for (int k = 0; ; k++) {			/* until the music starts (the picture is sent again: the kernel takes a silent film away) */
		int r = asked(1000000);
		if (r > 0) break;
		if (r < 0 || k > 60) { ui(9, 0, 0, 0, 0, 0, 0); return 6; }
		ui(9, X, Y, A.w, A.h, 0, A.w * A.h * 4);
	}
	long long turnAt = 0, psum = 0, pmax = 0, go = now(), per = 1000000 / A.fps, dsum = 0, dmax = 0; int last = 0, shown = 1, late = 0, turned = 0, faded = 0;
	for (;;) {
		long long t = now() - go;
		int k = (int)((t + (shown > 1 ? dsum / (shown - 1) : 8000)) * A.fps / 1000000) ;	/* the frame due when it is decoded */
		if (k <= last) k = last + 1;
		if (k >= A.count) break;
		long long at = k * 1000000LL / A.fps;
		if (!turnAt && at >= TURN) { if (asked(0)) turnAt = at + 50000; else if (at > TURN + 1500000) turnAt = at; }	/* the page is up: shrink to the strip */
		int strip = turnAt && at >= turnAt, a = 255;
		long long end = (long long)A.count * 1000000 / A.fps - at;
		if (strip && end < FADE) a = (int)(end * 255 / FADE);
		long long d0 = now();
		if (decode(&A, l, k, strip ? STRIP : A.w, a)) break;
		long long d1 = now() - d0; dsum += d1; if (d1 > dmax) dmax = d1;
		for (;;) {				/* until it is due: read ahead, sleep, then wait closely (the kernel's ticks are 10 ms) */
			long long left = at - (now() - go);
			if (left <= 0) { if (left < -per) late++; break; }
			if (A.got < A.size && left > 3000) more(&A, A.got + 1);
			else if (l && L.got < L.size && left > 3000) more(&L, L.got + 1);
			else if (left > 12000) { struct timeval tv = { 0, 1000 }; select(0, 0, 0, 0, &tv); }
			else sched_yield();
		}
		if (strip && a < 255) { if (!faded) faded = 1; ui(1, 3, X, Y, STRIP, A.h, STRIP * A.h * 4); }
		else ui(9, X, Y, strip ? STRIP : A.w, A.h, 0, (strip ? STRIP : A.w) * A.h * 4);
		d1 = now() - go - at; if (d1 > pmax) pmax = d1; psum += d1;
		turned = strip; last = k; shown++;
	}
	ui(1, 3, 0, 0, 0, 0, 0);
	{ char b[300]; int f = open("/private/var/tmp/tlfilm.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	  snprintf(b, sizeof b, "%d of %d frames shown, %d late; decoding %d us on average, %d at most; on screen %d us after its time, %d at most; page at %d ms, strip %d\n", shown, A.count, late, (int)(dsum / (shown > 1 ? shown - 1 : 1)), (int)dmax, (int)(psum / (shown > 1 ? shown - 1 : 1)), (int)pmax, (int)(turnAt / 1000), turned);
	  if (f >= 0) { write(f, b, strlen(b)); close(f); } }
	return 0;
}
