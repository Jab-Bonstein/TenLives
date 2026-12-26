/* What QuickJS (and engine/wb_js.c) need from a C library on Cheetah x86 and tinylibc does not have: math on the x87 (its
 * 64-bit mantissa rounds to correct doubles nearly always), the time zone, memory functions fast enough for megabytes of
 * page, and printf's * and .precision. Compiled with -fno-builtin; tinylibc's own mem* / vsnprintf are renamed in this
 * program (build.sh TLREN). */
#ifdef WQ_TEST	/* the math part alone, checked against this Mac's library: jstest/mathtest.sh */
#include <stdlib.h>
#include <string.h>
#else
#include <tiny_all.h>
#endif
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <emmintrin.h>
#include <time.h>
typedef long double ld;

#ifndef WQ_TEST
/* ------------------------------------------------------------ memory */
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *a = d; const unsigned char *b = s;
    if (a == b || !n) return d;
    if ((size_t)(a - b) >= n) {
        while (n >= 64) {
            __m128i x = _mm_loadu_si128((const __m128i *)b), y = _mm_loadu_si128((const __m128i *)(b + 16)), z = _mm_loadu_si128((const __m128i *)(b + 32)), w = _mm_loadu_si128((const __m128i *)(b + 48));
            _mm_storeu_si128((__m128i *)a, x); _mm_storeu_si128((__m128i *)(a + 16), y); _mm_storeu_si128((__m128i *)(a + 32), z); _mm_storeu_si128((__m128i *)(a + 48), w);
            a += 64; b += 64; n -= 64;
        }
        while (n >= 8) { __m128i x = _mm_loadl_epi64((const __m128i *)b); _mm_storel_epi64((__m128i *)a, x); a += 8; b += 8; n -= 8; }
        while (n--) *a++ = *b++;
    } else {
        a += n; b += n;
        while (n >= 16) { a -= 16; b -= 16; n -= 16; __m128i x = _mm_loadu_si128((const __m128i *)b); _mm_storeu_si128((__m128i *)a, x); }
        while (n--) *--a = *--b;
    }
    return d;
}
void *memcpy(void *d, const void *s, size_t n) { return memmove(d, s, n); }
void *memset(void *d, int c, size_t n) {
    unsigned char *p = d; __m128i v = _mm_set1_epi8((char)c);
    while (n >= 32) { _mm_storeu_si128((__m128i *)p, v); _mm_storeu_si128((__m128i *)(p + 16), v); p += 32; n -= 32; }
    while (n--) *p++ = (unsigned char)c;
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    while (n >= 16 && _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128((const __m128i *)x), _mm_loadu_si128((const __m128i *)y))) == 0xffff) { x += 16; y += 16; n -= 16; }
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
size_t strlen(const char *s) {	/* whole aligned 16-byte pieces never cross into another page */
    const char *p = (const char *)((uintptr_t)s & ~(uintptr_t)15); __m128i z = _mm_setzero_si128();
    unsigned m = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_load_si128((const __m128i *)p), z)) >> (s - p);
    if (m) return (size_t)__builtin_ctz(m);
    for (;;) { p += 16; m = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_load_si128((const __m128i *)p), z)); if (m) return (size_t)(p - s) + (size_t)__builtin_ctz(m); }
}
static const void *findc(const unsigned char *s, int c, size_t n) {
    __m128i v = _mm_set1_epi8((char)c);
    while (n >= 16) { unsigned m = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128((const __m128i *)s), v)); if (m) return s + __builtin_ctz(m); s += 16; n -= 16; }
    for (; n; n--, s++) if (*s == (unsigned char)c) return s;
    return 0;
}
void *memchr(const void *s, int c, size_t n) { return (void *)findc(s, c, n); }

char *strchr(const char *s, int c) {	/* aligned pieces, as in strlen */
    const char *p = (const char *)((uintptr_t)s & ~(uintptr_t)15); __m128i z = _mm_setzero_si128(), v = _mm_set1_epi8((char)c); unsigned sk = (unsigned)(s - p);
    for (unsigned first = ~0u << sk;; p += 16, first = ~0u) { __m128i x = _mm_load_si128((const __m128i *)p); unsigned m = (unsigned)_mm_movemask_epi8(_mm_or_si128(_mm_cmpeq_epi8(x, z), _mm_cmpeq_epi8(x, v))) & first; if (m) { p += __builtin_ctz(m); return *p == (char)c ? (char *)p : 0; } }
}
char *strstr(const char *h, const char *n) { size_t l = strlen(n); if (!l) return (char *)h; while ((h = strchr(h, n[0]))) { size_t i = 1; while (i < l && h[i] == n[i]) i++; if (i == l) return (char *)h; h++; } return 0; }
char *strcat(char *d, const char *s) { memmove(d + strlen(d), s, strlen(s) + 1); return d; }
char *strncat(char *d, const char *s, size_t n) { size_t k = 0, l = strlen(d); while (k < n && s[k]) k++; memmove(d + l, s, k); d[l + k] = 0; return d; }
char *strpbrk(const char *s, const char *set) { char a = set[0], b = a ? set[1] : 0; if (a && b && !set[2]) { for (; *s; s++) if (*s == a || *s == b) return (char *)s; return 0; } for (; *s; s++) for (const char *q = set; *q; q++) if (*s == *q) return (char *)s; return 0; }

/* ------------------------------------------------------------ printf */
int vsnprintf(char *b, size_t cap, const char *f, va_list ap) {
    size_t k = 0, lim = cap ? cap - 1 : 0;
#define PUT(c) do { if (k < lim) b[k] = (c); k++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0, w = 0, pr = -1, l = 0;
        for (f++;; f++) { if (*f == '-') left = 1; else if (*f == '0') zero = 1; else if (*f == '+') plus = 1; else if (*f == ' ') space = 1; else if (*f == '#') alt = 1; else break; }
        if (*f == '*') { w = va_arg(ap, int); if (w < 0) { left = 1; w = -w; } f++; } else while (*f >= '0' && *f <= '9') w = w * 10 + (*f++ - '0');
        if (*f == '.') { f++; pr = 0; if (*f == '*') { pr = va_arg(ap, int); f++; } else while (*f >= '0' && *f <= '9') pr = pr * 10 + (*f++ - '0'); }
        for (;; f++) { if (*f == 'l') l++; else if (*f == 'q' || *f == 'j') l = 2; else if (*f != 'h' && *f != 'z' && *f != 't') break; }
        char t[80]; const char *s = t; size_t n = 0; char sg = 0; const char *pre = "";
        switch (*f) {
        case 'c': t[0] = (char)va_arg(ap, int); n = 1; zero = 0; break;
        case 's': s = va_arg(ap, const char *); if (!s) s = "(null)"; if (pr >= 0) { const char *e = findc((const unsigned char *)s, 0, (size_t)pr); n = e ? (size_t)(e - s) : (size_t)pr; } else n = strlen(s); zero = 0; break;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            unsigned long long v; unsigned base = *f == 'x' || *f == 'X' || *f == 'p' ? 16 : *f == 'o' ? 8 : 10;
            if (*f == 'p') { v = (uintptr_t)va_arg(ap, void *); pre = "0x"; }
            else if (*f == 'd' || *f == 'i') { long long x = l >= 2 ? va_arg(ap, long long) : va_arg(ap, int); if (x < 0) { sg = '-'; v = -(unsigned long long)x; } else { v = (unsigned long long)x; sg = plus ? '+' : space ? ' ' : 0; } }
            else { v = l >= 2 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned); if (alt && v && base == 16) pre = *f == 'X' ? "0X" : "0x"; }
            const char *dg = *f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef"; char *e = t + sizeof t, *q = e;
            if (v >> 32) do { *--q = dg[v % base]; v /= base; } while (v >> 32);
            for (unsigned x = (unsigned)v; x || (q == e && pr); x /= base) { *--q = dg[x % base]; if (!x) break; }
            while (e - q < pr && q > t) *--q = '0';
            s = q; n = (size_t)(e - q); if (pr >= 0) zero = 0; break; }
        case 'f': case 'g': case 'e': {	/* logs only: fixed point */
            double x = va_arg(ap, double); if (x < 0) { sg = '-'; x = -x; } if (pr < 0) pr = *f == 'f' ? 6 : 3; if (pr > 9) pr = 9;
            if (x != x || x > 9e18) { s = x != x ? "nan" : "big"; n = 3; break; }
            unsigned p10 = 1; for (int i = 0; i < pr; i++) p10 *= 10; unsigned long long ip = (unsigned long long)x, fp = (unsigned long long)((x - (double)ip) * p10 + 0.5); if (fp >= p10) { fp -= p10; ip++; }
            char *e = t + sizeof t, *q = e; for (int i = 0; i < pr; i++) { *--q = (char)('0' + fp % 10); fp /= 10; } if (pr) *--q = '.'; do { *--q = (char)('0' + ip % 10); ip /= 10; } while (ip); s = q; n = (size_t)(e - q); break; }
        case '%': t[0] = '%'; n = 1; break;
        case 0: f--; continue;
        default: t[0] = *f; n = 1;
        }
        size_t pl = strlen(pre), tot = n + pl + (sg != 0); int pad = w > (int)tot ? w - (int)tot : 0;
        if (!left && !zero) while (pad > 0) { PUT(' '); pad--; }
        if (sg) PUT(sg); for (size_t i = 0; i < pl; i++) PUT(pre[i]);
        if (!left) while (pad > 0) { PUT('0'); pad--; }
        for (size_t i = 0; i < n; i++) PUT(s[i]);
        while (pad-- > 0) PUT(' ');
    }
    if (cap) b[k < lim ? k : lim] = 0;
    return (int)k;
}
int snprintf(char *b, size_t n, const char *f, ...) { va_list a; va_start(a, f); int r = vsnprintf(b, n, f, a); va_end(a); return r; }
int printf(const char *f, ...) { char b[1024]; va_list a; va_start(a, f); int r = vsnprintf(b, sizeof b, f, a); va_end(a); write(2, b, r < 1023 ? (size_t)r : 1023); return r; }
void abort(void) { write(2, "[script] abort\n", 15); _exit(134); }

#endif
/* ------------------------------------------------------------ math (x87) */
static ld f_ln2(void) { ld r; __asm__("fldln2" : "=t"(r)); return r; }
static ld f_l2e(void) { ld r; __asm__("fldl2e" : "=t"(r)); return r; }
static ld f_yl2x(ld x, ld y) { ld r; __asm__("fyl2x" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }		/* y*log2(x) */
static ld f_yl2xp1(ld x, ld y) { ld r; __asm__("fyl2xp1" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
static ld f_ln1p(ld u);
static ld f_rnd(ld x) { __asm__("frndint" : "+t"(x)); return x; }
static ld f_2xm1(ld x) { __asm__("f2xm1" : "+t"(x)); return x; }
static ld f_scale(ld x, ld e) { ld r; __asm__("fscale" : "=t"(r) : "0"(x), "u"(e)); return r; }
static ld f_atan2(ld y, ld x) { ld r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
static ld f_sqrt(ld x) { __asm__("fsqrt" : "+t"(x)); return x; }
static ld f_abs(ld x) { __asm__("fabs" : "+t"(x)); return x; }
#define NANV __builtin_nan("")
#define INFV __builtin_inf()
#define ISNAN(x) __builtin_isnan(x)
#define ISINF(x) __builtin_isinf(x)
static ld f_ln1p(ld u) { ld a = f_abs(u); if (a < 0.01L) { ld t = u / (2 + u), q = t * t; return 2 * t * (1 + q * (1.0L / 3 + q * (1.0L / 5 + q * (1.0L / 7 + q * (1.0L / 9 + q / 11))))); } return a < 0.29L ? f_yl2xp1(u, f_ln2()) : f_yl2x(u + 1, f_ln2()); }
static ld exp2l_(ld y) { ld n = f_rnd(y); return f_scale(f_2xm1(y - n) + 1, n); }	/* |y| < 16384 */
/* e^x with x*log2(e) carried in two parts, so that large exponents keep all their bits */
static ld expl_(ld x) {
    ld n = f_rnd(x * f_l2e()), h = 0x1.62e42fefa38p-1L, lo = 0x1.ef35793c7673p-45L; ld r = (x - n * h) - n * lo;
    return f_scale(f_2xm1(r * f_l2e()) + 1, n);
}
double wq_exp(double x) { if (ISNAN(x)) return x; if (x > 710) return INFV; if (x < -746) return 0; return (double)expl_(x); }
double wq_expm1(double x) { if (ISNAN(x) || x == 0) return x; if (x > 710) return INFV; if (x < -60) return -1; ld y = (ld)x * f_l2e(); if (f_abs(y) < 0.9L) return (double)f_2xm1(y); return (double)(expl_(x) - 1); }
double wq_log(double x) { if (ISNAN(x) || x < 0) return NANV; if (x == 0) return -INFV; if (ISINF(x)) return x; return (double)f_yl2x(x, f_ln2()); }
double wq_log2(double x) { if (ISNAN(x) || x < 0) return NANV; if (x == 0) return -INFV; if (ISINF(x)) return x; return (double)f_yl2x(x, 1); }
double wq_log10(double x) { if (ISNAN(x) || x < 0) return NANV; if (x == 0) return -INFV; if (ISINF(x)) return x; ld l; __asm__("fldlg2" : "=t"(l)); return (double)f_yl2x(x, l); }
double wq_log1p(double x) { if (ISNAN(x) || x < -1) return NANV; if (x == -1) return -INFV; if (x == 0 || ISINF(x)) return x; return (double)f_ln1p(x); }
double wq_atan(double x) { if (ISNAN(x) || x == 0) return x; return (double)f_atan2(x, 1); }
double wq_atan2(double y, double x) { if (ISNAN(x) || ISNAN(y)) return NANV; return (double)f_atan2(y, x); }
double wq_asin(double x) { if (ISNAN(x) || x > 1 || x < -1) return NANV; if (x == 0) return x; return (double)f_atan2(x, f_sqrt((1 - (ld)x) * (1 + (ld)x))); }
double wq_acos(double x) { if (ISNAN(x) || x > 1 || x < -1) return NANV; if (x == 1) return 0; return (double)f_atan2(f_sqrt((1 - (ld)x) * (1 + (ld)x)), x); }
/* fsin and friends reduce by a 66-bit pi: reduce big arguments first with a longer one */
static ld red(ld x, int *q) {
    ld n = f_rnd(x / 0x1.921fb54442d1846ap+0L), r = x;	/* pi/2 in 33-bit pieces: n * piece is exact up to n = 2^31 */
    r -= n * 0x1921fb544p-32L; r -= n * 0x10b4611a6p-66L; r -= n * 0x13198a2e0p-101L; r -= n * 0x1b839a252p-136L; r -= n * 0x93822299f31d008p-201L; ld m = n - 4 * f_rnd(n / 4); *q = ((int)m + 8) & 3; return r;
}
static ld s_(ld x) { __asm__("fsin" : "+t"(x)); return x; }
static ld c_(ld x) { __asm__("fcos" : "+t"(x)); return x; }
double wq_sin(double x) { if (ISNAN(x) || ISINF(x)) return NANV; if (x == 0) return x; int q; ld r = red(x, &q); return (double)(q == 0 ? s_(r) : q == 1 ? c_(r) : q == 2 ? -s_(r) : -c_(r)); }
double wq_cos(double x) { if (ISNAN(x) || ISINF(x)) return NANV; int q; ld r = red(x, &q); return (double)(q == 0 ? c_(r) : q == 1 ? -s_(r) : q == 2 ? -c_(r) : s_(r)); }
double wq_tan(double x) { if (ISNAN(x) || ISINF(x)) return NANV; if (x == 0) return x; int q; ld r = red(x, &q); ld s = s_(r), c = c_(r); return (double)(q & 1 ? -c / s : s / c); }
double wq_sinh(double x) { if (ISNAN(x) || ISINF(x) || x == 0) return x; ld a = f_abs(x), r; if (a < 0.5L) { ld e = f_2xm1(a * f_l2e()); r = (e + e / (e + 1)) / 2; } else if (a > 11000) return x > 0 ? INFV : -INFV; else { ld e = expl_(a); r = (e - 1 / e) / 2; } return (double)(x < 0 ? -r : r); }
double wq_cosh(double x) { if (ISNAN(x)) return x; ld a = f_abs(x); if (a > 11000) return INFV; ld e = expl_(a); return (double)((e + 1 / e) / 2); }
double wq_tanh(double x) { if (ISNAN(x) || x == 0) return x; ld a = f_abs(x), r; if (a > 25) r = 1; else if (a < 0.4L) { ld e = f_2xm1(2 * a * f_l2e()); r = e / (e + 2); } else { ld e = expl_(2 * a); r = (e - 1) / (e + 1); } return (double)(x < 0 ? -r : r); }
double wq_asinh(double x) { if (ISNAN(x) || ISINF(x) || x == 0) return x; ld a = f_abs(x), t = a * a, u = a + t / (1 + f_sqrt(t + 1)), r = f_ln1p(u); return (double)(x < 0 ? -r : r); }
double wq_acosh(double x) { if (ISNAN(x) || x < 1) return NANV; if (ISINF(x)) return x; ld t = (ld)x - 1, u = t + f_sqrt(2 * t + t * t); return (double)f_ln1p(u); }
double wq_atanh(double x) { if (ISNAN(x) || x > 1 || x < -1) return NANV; if (x == 0) return x; if (x == 1) return INFV; if (x == -1) return -INFV; ld a = f_abs(x), u = 2 * a / (1 - a), r = f_ln1p(u) / 2; return (double)(x < 0 ? -r : r); }
double wq_cbrt(double x) { if (ISNAN(x) || ISINF(x) || x == 0) return x; ld a = f_abs(x), r = exp2l_(f_yl2x(a, 1) / 3); r -= (r * r * r - a) / (3 * r * r); return (double)(x < 0 ? -r : r); }
double wq_hypot(double x, double y) { if (ISINF(x) || ISINF(y)) return INFV; return (double)f_sqrt((ld)x * x + (ld)y * y); }
double wq_fmod(double x, double y) {
    if (ISNAN(x) || ISNAN(y) || ISINF(x) || y == 0) return NANV; if (ISINF(y) || x == 0) return x;
    ld r = x; unsigned short sw; do __asm__("fprem; fnstsw %1" : "+t"(r), "=a"(sw) : "u"((ld)y) : "cc"); while (sw & 0x400);
    return __builtin_copysign((double)r, x);
}
static double rnd_mode(double x, int rc) { if (ISNAN(x) || ISINF(x) || x == 0) return x; unsigned short o, n; __asm__("fnstcw %0" : "=m"(o)); n = (unsigned short)((o & ~0xc00) | rc); ld r = x; __asm__("fldcw %1; frndint; fldcw %2" : "+t"(r) : "m"(n), "m"(o)); return __builtin_copysign((double)r, x); }
double wq_floor(double x) { return rnd_mode(x, 0x400); }
double wq_ceil(double x) { return rnd_mode(x, 0x800); }
double wq_trunc(double x) { return rnd_mode(x, 0xc00); }
double wq_rint(double x) { return rnd_mode(x, 0); }
double wq_round(double x) { double t = wq_trunc(x); return f_abs((ld)x - t) >= 0.5L ? t + __builtin_copysign(1.0, x) : t; }
long wq_lrint(double x) { int r; __asm__("fistpl %0" : "=m"(r) : "t"((ld)x) : "st"); return r; }
double wq_fmin(double a, double b) { return ISNAN(a) ? b : ISNAN(b) ? a : a < b || (a == b && __builtin_signbit(a)) ? a : b; }
double wq_fmax(double a, double b) { return ISNAN(a) ? b : ISNAN(b) ? a : a > b || (a == b && !__builtin_signbit(a)) ? a : b; }
double wq_modf(double x, double *i) { *i = wq_trunc(x); return ISINF(x) ? __builtin_copysign(0.0, x) : __builtin_copysign((double)((ld)x - *i), x); }
double wq_ldexp(double x, int e) { return (double)f_scale(x, e); }
double wq_frexp(double x, int *e) { union { double d; uint64_t u; } v = {x}; int k = (int)(v.u >> 52 & 0x7ff); if (!x || k == 0x7ff) { *e = 0; return x; } int a = 0; if (!k) { v.d = x * 0x1p64; k = (int)(v.u >> 52 & 0x7ff); a = -64; } *e = k - 1022 + a; v.u = (v.u & ~(0x7ffull << 52)) | (1022ull << 52); return v.d; }
double wq_pow(double b, double e) {
    if (e == 0) return 1; if (ISNAN(b) || ISNAN(e)) return NANV; double t = wq_trunc(e); int isint = t == e, odd = isint && f_abs(e) < 9007199254740992.0L && wq_fmod(e, 2) != 0; double ab = b < 0 || (b == 0 && __builtin_signbit(b)) ? -b : b;
    if (ISINF(e)) return ab == 1 ? NANV : (ab > 1) == (e > 0) ? INFV : 0;
    if (ab == 0) { double r = e < 0 ? INFV : 0; return odd && __builtin_signbit(b) ? -r : r; }
    if (ISINF(b)) { double r = e > 0 ? INFV : 0; return odd && b < 0 ? -r : r; }
    if (b < 0 && !isint) return NANV;
    ld r; if (isint && f_abs(e) <= 64) { ld x = ab; unsigned n = (unsigned)f_abs(e); r = 1; while (n) { if (n & 1) r *= x; x *= x; n >>= 1; } if (e < 0) r = 1 / r; }
    else { ld y = f_yl2x(ab, e); if (y > 16000) r = INFV; else if (y < -16000) r = 0; else { int k; double m = wq_frexp(ab, &k); if (m < 0.70710678118654752) { m *= 2; k--; } ld l = f_abs((ld)m - 1) < 0.29L ? f_yl2xp1((ld)m - 1, 1) : f_yl2x(m, 1);	/* log2 ab = k + l */
            ld p = (ld)e * k, pn = f_rnd(p), q = e * l, qn = f_rnd(q), f = (p - pn) + (q - qn), fn = f_rnd(f); r = f_scale(f_2xm1(f - fn) + 1, pn + qn + fn); } }
    return (double)(odd && b < 0 ? -r : r);
}
#ifdef WQ_TEST
#define strtod wq_strtod
#endif
double strtod(const char *s, char **end) {	/* JSON numbers: 19 digits and an exact power of ten in 64-bit mantissas */
    while (*s == ' ' || *s == '\t' || *s == '\n') s++; int neg = *s == '-'; if (*s == '-' || *s == '+') s++;
    uint64_t m = 0; int ex = 0, dig = 0, any = 0; for (; *s >= '0' && *s <= '9'; s++) { any = 1; if (dig < 19) { m = m * 10 + (uint64_t)(*s - '0'); if (m) dig++; } else ex++; }
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) { any = 1; if (dig < 19) { m = m * 10 + (uint64_t)(*s - '0'); if (m) dig++; ex--; } }
    if (any && (*s | 32) == 'e') { const char *p = s + 1; int en = *p == '-'; if (*p == '-' || *p == '+') p++; if (*p >= '0' && *p <= '9') { int v = 0; for (; *p >= '0' && *p <= '9'; p++) if (v < 9999) v = v * 10 + (*p - '0'); ex += en ? -v : v; s = p; } }
    if (end) *end = (char *)s; if (!m) return neg ? -0.0 : 0.0; if (ex > 400) return neg ? -INFV : INFV; if (ex < -400) return neg ? -0.0 : 0.0;
    ld r = m, p = 1, x = 10; unsigned n = (unsigned)(ex < 0 ? -ex : ex); while (n) { if (n & 1) p *= x; x *= x; n >>= 1; } r = ex < 0 ? r / p : r * p; return neg ? -(double)r : (double)r;
}

#ifndef WQ_TEST
double frexp(double x, int *e) { return wq_frexp(x, e); }
double ldexp(double x, int e) { return wq_ldexp(x, e); }
long long __ashldi3(long long v, int n) { unsigned lo = (unsigned)v, hi = (unsigned)(v >> 32); if (n & 32) { hi = lo << (n & 31); lo = 0; } else if (n &= 31) { hi = hi << n | lo >> (32 - n); lo <<= n; } union { struct { unsigned l, h; } p; long long v; } r = {{lo, hi}}; return r.v; }

/* ------------------------------------------------------------ time: the zone from /etc/localtime (big-endian tzfile) */
static unsigned be4(const unsigned char *p) { return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3]; }
static int zone_offset(time_t t, int *dst) {
    static unsigned char z[8192]; static int n = -1, nt, ny; if (n < 0) { int fd = open("/etc/localtime", 0); n = 0; if (fd >= 0) { n = (int)read(fd, z, sizeof z); close(fd); } if (n > 44 && !memcmp(z, "TZif", 4)) { nt = (int)be4(z + 32); ny = (int)be4(z + 36); if (nt < 0 || ny < 1 || 44 + nt * 5 + ny * 6 > n) n = 0; } else n = 0; }
    *dst = 0; if (n <= 0) return 0; const unsigned char *tr = z + 44, *ix = tr + nt * 4, *ty = ix + nt; int k = 0, i = -1; for (int j = 0; j < nt; j++) if ((int)be4(tr + 4 * j) <= (int)t) i = j; if (i >= 0) k = ix[i]; else while (k < ny - 1 && ty[6 * k + 4]) k++;
    /* the zone files of 2001 have the old North American summer time (first Sunday of April to the last of October) */
    int off = (int)be4(ty + 6 * k); *dst = ty[6 * k + 4]; return off;
}
struct tm *gmtime_r(const time_t *tp, struct tm *m) {
    long long t = *tp, d = t / 86400; int s = (int)(t - d * 86400); if (s < 0) { s += 86400; d--; } memset(m, 0, sizeof *m); m->tm_hour = s / 3600; m->tm_min = s / 60 % 60; m->tm_sec = s % 60; m->tm_wday = (int)((d % 7 + 11) % 7);
    long long z = d + 719468, era = (z >= 0 ? z : z - 146096) / 146097; unsigned doe = (unsigned)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153; int y = (int)(yoe + era * 400), mo = (int)(mp < 10 ? mp + 3 : mp - 9);
    m->tm_mday = (int)(doy - (153 * mp + 2) / 5 + 1); m->tm_mon = mo - 1; m->tm_year = y + (mo <= 2) - 1900; m->tm_zone = "UTC"; return m;
}
struct tm *localtime_r(const time_t *tp, struct tm *m) { int dst, o = zone_offset(*tp, &dst); time_t t = *tp + o; gmtime_r(&t, m); m->tm_gmtoff = o; m->tm_isdst = dst; m->tm_zone = ""; return m; }
time_t time(time_t *p) { struct timeval tv; gettimeofday(&tv, 0); if (p) *p = tv.tv_sec; return tv.tv_sec; }
#endif
double atof(const char *s) { return strtod(s, 0); }
