/* tinylibc's stdlib.h plus what libwebp / stb_image_write use */
#include_next <stdlib.h>
#ifndef WB_STDLIB_EXTRA
#define WB_STDLIB_EXTRA
static inline int abs(int x) { return x < 0 ? -x : x; }
#endif
#ifndef WB_STDLIB_EXTRA2
#define WB_STDLIB_EXTRA2
long strtol(const char *s, char **end, int base);
long long strtoll(const char *s, char **end, int base);
#endif
#ifndef WB_STDLIB_EXTRA3
#define WB_STDLIB_EXTRA3
double strtod(const char *, char **); double atof(const char *);
void abort(void) __attribute__((noreturn));
static inline char *realpath(const char *p, char *o) { return 0; }
#define alloca __builtin_alloca
#endif
