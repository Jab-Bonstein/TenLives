/* tinylibc's stdio.h plus what nanosvg names (its file loader is never used: stubs fail) and a small sscanf */
#include_next <stdio.h>
#ifndef WB_STDIO_EXTRA
#define WB_STDIO_EXTRA
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
int fseek(FILE *f, long o, int w);
long ftell(FILE *f);
unsigned long fread(void *p, unsigned long s, unsigned long n, FILE *f);
int sscanf(const char *s, const char *fmt, ...);
#endif
#ifndef WB_STDIO_EXTRA2
#define WB_STDIO_EXTRA2
int printf(const char *, ...);
#endif
