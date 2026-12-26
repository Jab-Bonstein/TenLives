/* malloc / free for the Cheetah build (tinylibc's never frees: fine for one request per process, not for one process that
 * runs for days). Size classes with free lists, cut from 1 MB blocks; big pieces get their own mapping and give it back.
 * Every piece has a 16-byte head: its size (and for mapped ones the mapping's length). */
#include <tiny_all.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/mman.h>
#define HEAD 16
typedef struct { uint32_t size, map, pad[2]; } head;
static void *freel[64]; static char *cur; static size_t left_;
static void *map_new(size_t n) { void *p = mmap(0, n, 3 /* read write */, 0x1002 /* MAP_ANON | MAP_PRIVATE */, -1, 0); return p == (void *)-1 ? 0 : p; }
static int cls(size_t n, size_t *sz) {	/* 16 32 48 64 | 80 96 112 128 | 160 192 224 256 | ... */
    if (n <= 64) { int c = n ? (int)((n - 1) / 16) : 0; *sz = (size_t)(c + 1) * 16; return c; }
    int l = 31 - __builtin_clz((unsigned)(n - 1)); size_t b = (size_t)1 << l, st = b / 4; int q = (int)((n - 1 - b) / st); *sz = b + (size_t)(q + 1) * st; return 4 + (l - 6) * 4 + q;
}
void *wbm_malloc(size_t n) {
    size_t sz; if (n > 196608) { size_t m = (n + HEAD + 4095) & ~(size_t)4095; if (m < n) return 0; head *h = map_new(m); if (!h) return 0; h->size = (uint32_t)(m - HEAD); h->map = (uint32_t)m; return (char *)h + HEAD; }
    int c = cls(n, &sz); if (freel[c]) { void *p = freel[c]; freel[c] = *(void **)p; return p; }
    size_t need = sz + HEAD; if (left_ < need) { char *b = map_new(1 << 20); if (!b) return 0; cur = b; left_ = 1 << 20; }
    head *h = (head *)cur; cur += need; left_ -= need; h->size = (uint32_t)sz; h->map = 0; return (char *)h + HEAD;
}
void wbm_free(void *p) { if (!p) return; head *h = (head *)((char *)p - HEAD); if (h->map) { munmap(h, h->map); return; } size_t sz; int c = cls(h->size, &sz); *(void **)p = freel[c]; freel[c] = p; }
size_t wbm_size(const void *p) { return p ? ((const head *)((const char *)p - HEAD))->size : 0; }
void *wbm_calloc(size_t a, size_t b) { size_t n = a * b; if (b && n / b != a) return 0; void *p = wbm_malloc(n); if (p) memset(p, 0, n); return p; }
void *wbm_realloc(void *p, size_t n) { if (!p) return wbm_malloc(n); size_t o = wbm_size(p); if (n <= o && (n > o / 2 || o <= 64)) return p; void *q = wbm_malloc(n); if (!q) return 0; memcpy(q, p, o < n ? o : n); wbm_free(p); return q; }
char *wbm_strdup(const char *s) { size_t n = strlen(s) + 1; char *p = wbm_malloc(n); if (p) memcpy(p, s, n); return p; }
size_t strcspn(const char *s, const char *set) { size_t n = 0; for (; s[n]; n++) for (const char *q = set; *q; q++) if (s[n] == *q) return n; return n; }
