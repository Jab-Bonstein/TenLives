/* tinylibc's math.h plus what the image decoders use (implemented on the x87 in wb_image.c) */
#include_next <math.h>
#ifndef isnan
#define isnan(x) __builtin_isnan(x)
#endif
#ifndef WB_MATH_EXTRA
#define WB_MATH_EXTRA
static inline double frexp(double x, int *e) { return __builtin_frexp(x, e); }
static inline double ldexp(double x, int e) { return __builtin_ldexp(x, e); }
double sin(double), cos(double), tan(double), atan2(double, double), fabs(double), floor(double), ceil(double);
double fmod(double, double), acos(double), round(double), pow(double, double), sqrt(double), trunc(double);
double asin(double), atan(double), exp(double), expm1(double), log(double), log1p(double), log2(double), log10(double);
double sinh(double), cosh(double), tanh(double), asinh(double), acosh(double), atanh(double), cbrt(double), hypot(double, double), rint(double);
long lrint(double); double modf(double, double *); double fmin(double, double), fmax(double, double);
static inline double scalbn(double x, int e) { return ldexp(x, e); }
static inline double copysign(double a, double b) { return __builtin_copysign(a, b); }
#ifndef NAN
#define NAN __builtin_nanf("")
#define INFINITY __builtin_inff()
#define HUGE_VAL __builtin_inf()
#endif
#ifndef isinf
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
#endif
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
float sinf(float), cosf(float), tanf(float), atan2f(float, float), acosf(float), fabsf(float), floorf(float), ceilf(float);
float fmodf(float, float), roundf(float), sqrtf(float), powf(float, float);
#endif
