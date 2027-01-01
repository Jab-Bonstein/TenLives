/* rt_lslists.inc (part of bridge_posix.c) -- the three files in which Launch Services keeps its list of programs belong together.
 *
 * Apple's LaunchServices.framework keeps ~/Library/Preferences/LSApplications, LSClaimedTypes and LSSchemes.  Every save writes three new
 * files with the saving program's process number in their heads and moves them into place one after the other, without a lock.  A program
 * which finds three different numbers ignores them all ("databases ignored because of mismatch error"): every application is a folder for
 * it.  It remembers the number it saw first, so it does not get over it until it is started again; and if two programs saved at the same
 * time, or the power went between two of the moves, the files stay that way until somebody removes them.
 *
 * So: one save at a time; a program gets three files of one save; and three files which do not belong together are removed (Launch
 * Services then makes its list again, as Apple's own message says: "Remove ~/Library/Preferences/LS* and restart"). */
#ifndef LOCK_EX
#define LOCK_EX 2
#define LOCK_NB 4
int flock(int, int);
#endif
static const struct { const char *name; uint32_t head, each; int stamp; } LSL[3] = {
    { "/LSApplications", 52, 3556, 3 }, { "/LSClaimedTypes", 48, 316, 2 }, { "/LSSchemes", 48, 416, 2 } };
static int lsl_hold = -1;			/* the lock while this program moves its three files */
static int lsl_keep[3] = { -1, -1, -1 }; static uint32_t lsl_ino[3];	/* the other two files of the set, until they are asked for */

static int lsl_which(const char *p) {		/* 1..3: one of the three files; 0: any other */
    static const char pf[] = "/Library/Preferences"; size_t n = strlen(p), m, k = sizeof pf - 1;
    if (n < 30 || p[n - 1] != 's') return 0;
    for (int i = 0; i < 3; i++) if (n >= (m = strlen(LSL[i].name)) + k && !strcmp(p + n - m, LSL[i].name) && !strncmp(p + n - m - k, pf, k)) return i + 1;
    return 0;
}
static int lsl_lock(void) {			/* a save takes a few hundredths of a second; never wait longer than a second and a half */
    char b[48]; int fd;
    snprintf(b, sizeof b, "/private/tmp/.tl-lslists-%u", (unsigned)geteuid());
    if ((fd = open(b, O_RDWR | O_CREAT, 0600)) < 0) return -1;
    fcntl(fd, F_SETFD, 1);
    for (int i = 0; flock(fd, LOCK_EX | LOCK_NB) < 0; i++) { struct timeval t = { 0, 10000 }; if (i >= 150) { close(fd); return -1; } select(0, 0, 0, 0, &t); }
    return fd;
}
static uint32_t lsl_be(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static int lsl_open(int which, const char *p, int flags, int mode) {
    char q[1100]; struct stat s; uint32_t old[3]; int f[3], have = 0, bad = 0, lock, e; uint32_t stamp = 0; size_t dir = strlen(p) - strlen(LSL[which - 1].name);
    if ((flags & 3) != O_RDONLY || dir > 1000) return open(p, flags, mode);
    if (which > 1) {				/* read after LSApplications: the file which was there at that moment */
        int k = __sync_lock_test_and_set(&lsl_keep[which - 1], -1);
        return k >= 0 && !fstat(k, &s) && (uint32_t)s.st_ino == lsl_ino[which - 1] ? k : open(p, flags, mode);
    }
    if ((lock = lsl_lock()) < 0) return open(p, flags, mode);
    memcpy(old, lsl_ino, sizeof old);
    for (int i = 0; i < 3; i++) {
        uint8_t h[52]; uint32_t size, n = LSL[i].head;
        memcpy(q, p, dir); memcpy(q + dir, LSL[i].name, strlen(LSL[i].name) + 1);
        if ((f[i] = open(q, O_RDONLY, 0)) < 0) continue;
        fcntl(f[i], F_SETFD, 1); have++;
        if (fstat(f[i], &s) || (size = (uint32_t)s.st_size) < n || (size - n) % LSL[i].each || read(f[i], h, n) != (long)n) { bad = 1; continue; }
        lseek(f[i], 0, 0); lsl_ino[i] = (uint32_t)s.st_ino;
        if (have == 1) stamp = lsl_be(h + 4 * LSL[i].stamp); else if (stamp != lsl_be(h + 4 * LSL[i].stamp)) bad = 1;
    }
    if (have == 3 && !bad) {
        for (int i = 1; i < 3; i++) { int k = __sync_lock_test_and_set(&lsl_keep[i], f[i]); if (k >= 0 && !fstat(k, &s) && (uint32_t)s.st_ino == old[i]) close(k); }
        close(lock); fcntl(f[0], F_SETFD, 0); return f[0];
    }
    for (int i = 0; i < 3; i++) {
        if (f[i] >= 0) close(f[i]);
        if (have) { memcpy(q, p, dir); memcpy(q + dir, LSL[i].name, strlen(LSL[i].name) + 1); unlink(q); }
    }
    e = ENOENT; if (have) rt_log("[ls] the lists of programs did not belong together (%d of 3 there): removed, they are made again\n", have);
    close(lock); errno = e; return -1;
}
static int lsl_rename(const char *from, const char *to) {	/* LSSchemes first, LSClaimedTypes last; each is moved to ._Backup, then the new one comes */
    int x = lsl_which(from), y = lsl_which(to), r, e;
    if (!x && !y) return rename(from, to);
    if ((x == 3 || y == 3) && lsl_hold < 0) lsl_hold = lsl_lock();
    r = rename(from, to); e = errno;
    if ((y == 2 || (x == 2 && r)) && lsl_hold >= 0) { close(lsl_hold); lsl_hold = -1; }
    errno = e; return r;
}
