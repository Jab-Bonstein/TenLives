/* What the translation cache's writer (translate.c) and reader (runtime/rt_xlat.c) agree on. */
#ifndef PTX_H
#define PTX_H
#ifndef st_mtime
#define st_mtime st_mtimespec.tv_sec	/* tinylibc has only the timespec */
#endif
#ifndef PPCX_DIR
#define PPCX_DIR "/private/var/tmp/ppcx"
#endif
#define PTX_MAGIC 0x58435050u		/* "PPCX" */
#define PTX_VERSION 4u
#define PTX_MAX (256u << 20)		/* biggest cache file */

/* The file: header, records (never changed once written), index, then possibly more records and a newer index: a run
 * that translated something new appends its records and a complete new index, syncs, and only then rewrites the header.
 * It is mapped, not read: a launch touches the index and the regions it really uses. */
struct ptx_head { uint32_t magic, version, count, index; };	/* index: file offset of count struct ptx_ent */
struct ptx_ent { uint32_t key, off; };

/* A saved region. Variable-size, 4-byte aligned: struct xrec, then int32 offs[n] (pc - entry, ascending),
 * uint32 native[n], struct xe_reloc rel[nrel], uint8 code[codelen] (guest-pc imm32s hold pc - entry until installed) */
struct xrec { uint32_t size, key, k, fullhash, n, nrel, codelen, entry_word; };

/* cpu_t as the i386 runtime lays it out (checked against offsetof when built for i386) */
#define PTX_OFF_R 0
#define PTX_OFF_CR 384
#define PTX_OFF_LR 388
#define PTX_OFF_CTR 392
#define PTX_OFF_XER 396
#define PTX_OFF_RET 408
#define PTX_CPU_MASK 0xFFF80000u
#define PTX_CHECK(f, v) _Static_assert(offsetof(cpu_t, f) == (v), "ptx.h: cpu_t changed: update PTX_OFF_* and PTX_VERSION")
PTX_CHECK(r, PTX_OFF_R); PTX_CHECK(cr, PTX_OFF_CR); PTX_CHECK(lr, PTX_OFF_LR); PTX_CHECK(ctr, PTX_OFF_CTR);
PTX_CHECK(xer, PTX_OFF_XER); PTX_CHECK(ret, PTX_OFF_RET);

/* the app's name: its bundle (.../Fire.app/Contents/MacOS/Fire -> Fire) or its file, blanks as _ */
static void ptx_app_name(const char *p, char *out, size_t cap) {
    const char *b = p, *dot = strstr(p, ".app/"); size_t n = 0;
    if (dot) { b = dot; while (b > p && b[-1] != '/') b--; }
    else { const char *s = strrchr(p, '/'); if (s) b = s + 1; }
    for (; b[n] && b[n] != '/' && n + 1 < cap; n++) out[n] = (b[n] == ' ' || b[n] == '\t') ? '_' : b[n];
    out[n] = 0;
    if (n > 4 && !strcmp(out + n - 4, ".app")) out[n -= 4] = 0;
    /* a starter and the real program in one bundle (Omni: OmniWeb and .OmniWeb) need a cache each, or every launch translates both again */
    const char *x = strrchr(p, '/');
    if (dot && x && x[1] == '.' && n + 1 < cap) { out[n++] = '_'; out[n] = 0; }
}
/* "<App>.done" holds the size and date of the executable that was translated in full */
static int ptx_done_text(const struct stat *st, char *b, size_t cap) { return snprintf(b, cap, "v%u %u %u\n", PTX_VERSION, (unsigned)st->st_size, (unsigned)st->st_mtime); }
static int ptx_is_done(const char *app, const struct stat *st) {
    char p[200], want[64], b[64]; int n = ptx_done_text(st, want, sizeof want);
    snprintf(p, sizeof p, PPCX_DIR "/%s.done", app);
    int fd = open(p, 0, 0); if (fd < 0) return 0;
    long g = read(fd, b, sizeof b); close(fd);
    return g == n && !memcmp(b, want, (size_t)n);
}
static void ptx_mark_done(const char *app, const struct stat *st) {
    char p[200], b[64]; int n = ptx_done_text(st, b, sizeof b);
    snprintf(p, sizeof p, PPCX_DIR "/%s.done", app);
    int fd = open(p, 0x601 /* O_WRONLY|O_CREAT|O_TRUNC */, 0644); if (fd < 0) return;
    write(fd, b, (size_t)n); close(fd);
}
#endif
