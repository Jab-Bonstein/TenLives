/* libc pieces WebBridge needs that tinylibc does not have (Cheetah build only) */
#include <tiny_all.h>
#include <stddef.h>
#include <stdint.h>

char *strchr(const char *s, int c) {
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; }
}
void *memchr(const void *p, int c, size_t n) {
    const unsigned char *s = p;
    for (size_t i = 0; i < n; i++) if (s[i] == (unsigned char)c) return (void *)(s + i);
    return 0;
}
long long atoll(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    int neg = *s == '-'; if (*s == '-' || *s == '+') s++;
    long long v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}
int atoi(const char *s) { return (int)atoll(s); }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
