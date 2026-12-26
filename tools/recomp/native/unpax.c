/* unpax: Apple's installer packages (.pax.gz, the old cpio format) unpacked in one go, several files at a time.
 *   unpax DEST SMALL PACKAGE.pax.gz...      "._X" files (resource forks, Finder information) go to SMALL/<folder>/AD_X: a Mac would merge them
 * A later package's files replace an earlier one's. Everything stays readable and changeable for the user; the real modes come from Apple's lists. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <zlib.h>
#define NT 6
#define ROOM (48u << 20)			/* at most this much waits to be written */
typedef struct job { struct job *next; char *path, *data; size_t n; mode_t mode; time_t t; } job;
static job *q0, *q1; static size_t waiting; static int done, active; static unsigned nfile; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t more = PTHREAD_COND_INITIALIZER, less = PTHREAD_COND_INITIALIZER;
static void die(const char *w, const char *p) { fprintf(stderr, "unpax: %s %s: %s\n", w, p, strerror(errno)); exit(1); }
static void put(job *j) {
    int f = open(j->path, O_WRONLY | O_CREAT | O_EXCL, 0600); if (f < 0 && errno == EEXIST) { unlink(j->path); f = open(j->path, O_WRONLY | O_CREAT | O_EXCL, 0600); } if (f < 0) die("cannot make", j->path);
    for (size_t k = 0; k < j->n; ) { ssize_t w = write(f, j->data + k, j->n - k); if (w <= 0) die("cannot write", j->path); k += (size_t)w; }
    fchmod(f, j->mode); struct timeval tv[2] = { { j->t, 0 }, { j->t, 0 } }; futimes(f, tv); close(f);
}
static void *writer(void *a) { (void)a;
    pthread_mutex_lock(&mu);
    for (;;) { while (!q0 && !done) pthread_cond_wait(&more, &mu); job *j = q0; if (!j) break; q0 = j->next; if (!q0) q1 = NULL; active++; pthread_mutex_unlock(&mu);
        put(j); pthread_mutex_lock(&mu); active--; waiting -= j->n + 512; nfile++; free(j->path); free(j->data); free(j); pthread_cond_broadcast(&less); }
    pthread_mutex_unlock(&mu); return NULL;
}
static void give(char *path, char *data, size_t n, mode_t mode, time_t t) {
    job *j = malloc(sizeof *j); *j = (job){ NULL, path, data, n, mode, t }; pthread_mutex_lock(&mu); while (waiting && waiting + n > ROOM) pthread_cond_wait(&less, &mu);
    if (q1) q1->next = j; else q0 = j; q1 = j; waiting += n + 512; pthread_cond_signal(&more); pthread_mutex_unlock(&mu);
}
static void settle(void) { pthread_mutex_lock(&mu); while (q0 || active) pthread_cond_wait(&less, &mu); pthread_mutex_unlock(&mu); }
static unsigned long oct(const char *s, int n) { unsigned long v = 0; while (n--) v = v * 8 + (unsigned)(*s++ - '0'); return v; }
static void parents(char *p) { for (char *s = strchr(p + 1, '/'); s; s = strchr(s + 1, '/')) { *s = 0; mkdir(p, 0755); *s = '/'; } }
typedef struct { char id[12], *path; } seen; typedef struct { char *from, *to; } hard; typedef struct { char *path; time_t t; mode_t m; } dirt;
static long long all, before; static int told = -1;
static void tell(gzFile g) { long long at = before + gzoffset(g); int p = all ? (int)(at * 200 / all) : 0; if (p != told) { told = p; printf("@%lld %lld\n", at, all); fflush(stdout); } }		/* for the app's bar: bytes read */
int main(int argc, char **argv) {
    if (argc < 4) return 2; const char *dest = argv[1], *small = argv[2]; pthread_t th[NT]; for (int i = 0; i < NT; i++) pthread_create(&th[i], NULL, writer, NULL);
    dirt *D = NULL; size_t nd = 0, cd = 0; unsigned total = 0, nsmall = 0; for (int k = 3; k < argc; k++) { struct stat st; if (!stat(argv[k], &st)) all += st.st_size; }
    for (int k = 3; k < argc; k++) { gzFile g = gzopen(argv[k], "rb"); if (!g) die("cannot open", argv[k]); gzbuffer(g, 1 << 18); seen *S = NULL; size_t ns = 0, cs = 0; hard *H = NULL; size_t nh = 0, ch = 0; char h[77], name[2048]; unsigned n = 0;
        for (;;) {
            tell(g); if (gzread(g, h, 76) != 76 || memcmp(h, "070707", 6)) { errno = EINVAL; die("not a package of Mac OS X 10.0.3:", argv[k]); }
            mode_t m = (mode_t)oct(h + 18, 6); unsigned long nl = oct(h + 36, 6), len = oct(h + 59, 6), size = oct(h + 65, 11); time_t t = (time_t)oct(h + 48, 11); if (len >= sizeof name || gzread(g, name, (unsigned)len) != (int)len) die("cannot read", argv[k]);
            if (!strcmp(name, "TRAILER!!!")) break;
            char *s = name; while (*s == '/' || (s[0] == '.' && s[1] == '/')) s++; if (!strcmp(s, ".")) *s = 0; size_t sl = strlen(s); while (sl && s[sl - 1] == '/') s[--sl] = 0; if (!strncmp(s, "../", 3) || strstr(s, "/../")) { errno = EINVAL; die("strange name", s); }
            char *p; asprintf(&p, "%s/%s", dest, s); char *b = strrchr(s, '/'); b = b ? b + 1 : s; n++; struct stat st;
            if (S_ISDIR(m)) { if (*s) { if (mkdir(p, 0755) && errno == EEXIST && !lstat(p, &st) && !S_ISDIR(st.st_mode)) { settle(); unlink(p); mkdir(p, 0755); } if (nd == cd) D = realloc(D, (cd = cd * 2 + 1024) * sizeof *D); D[nd++] = (dirt){ p, t, (m & 07777) | 0700 }; } }
            else if (S_ISLNK(m)) { char l[2048]; if (size >= sizeof l || gzread(g, l, (unsigned)size) != (int)size) die("cannot read", argv[k]); l[size] = 0; settle(); unlink(p); if (symlink(l, p)) die("cannot make the link", p); free(p); }
            else if (S_ISREG(m)) { char *d = malloc(size + 1); for (unsigned long r = 0; r < size; ) { int x = gzread(g, d + r, (unsigned)(size - r)); if (x <= 0) die("cannot read", argv[k]); r += (unsigned long)x; }
                if (!strncmp(b, "._", 2)) { free(p); asprintf(&p, "%s/%.*sAD_%s", small, (int)(b - s), s, b + 2); parents(p); give(p, d, size, 0644, t); nsmall++; continue; }
                if (nl > 1) { size_t i = 0; while (i < ns && memcmp(S[i].id, h + 6, 12)) i++;
                    if (i < ns) { if (nh == ch) H = realloc(H, (ch = ch * 2 + 64) * sizeof *H); H[nh++] = (hard){ S[i].path, p }; free(d); continue; }
                    if (ns == cs) S = realloc(S, (cs = cs * 2 + 64) * sizeof *S); memcpy(S[ns].id, h + 6, 12); S[ns++].path = strdup(p); }
                give(p, d, size, (m & 07777) | 0600, t); }
            else free(p);
        }
        settle(); for (size_t i = 0; i < nh; i++) { unlink(H[i].to); if (link(H[i].from, H[i].to)) die("cannot make the second name", H[i].to); }
        before += gzoffset(g); gzclose(g); total += n; printf("%s: %u files and folders\n", argv[k], n); fflush(stdout); }
    pthread_mutex_lock(&mu); done = 1; pthread_cond_broadcast(&more); pthread_mutex_unlock(&mu); for (int i = 0; i < NT; i++) pthread_join(th[i], NULL);
    for (size_t i = nd; i-- > 0; ) { chmod(D[i].path, D[i].m); struct timeval tv[2] = { { D[i].t, 0 }, { D[i].t, 0 } }; utimes(D[i].path, tv); }
    printf("%u in all, %u small resource files\n", total, nsmall); return 0;
}
