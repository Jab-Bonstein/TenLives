#include_next <string.h>
#ifndef WB_STRING_EXTRA
#define WB_STRING_EXTRA
char *strchr(const char *, int);
void *memchr(const void *, int, size_t);
size_t strcspn(const char *, const char *);
char *strcat(char *, const char *); char *strncat(char *, const char *, unsigned long);
char *strpbrk(const char *, const char *);
#endif
