/* Platform layer for the real target: static i386 Darwin process, guest address == host address. */
#include "rt.h"
#include "rt_internal.h"
#include "tiny_all.h"

#ifdef RT_TX		/* runtime/shared/image_tx.h */
#define cheetah_image rt_prog.blob
#else
extern const uint8_t cheetah_image[];
#endif

void rt_guest_vm_init(void) {}

void rt_guest_map_fixed(uint32_t addr, uint32_t size, int prot) {
    (void)prot;
    uint32_t a = addr & ~0xFFFu, end = (addr + size + 0xFFFu) & ~0xFFFu;
    void *p = mmap((void *)(uintptr_t)a, end - a, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED | MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p != (void *)(uintptr_t)a) rt_fatal("cannot map guest range 0x%08x-0x%08x (errno %d)", a, end, errno);
}

uint32_t rt_guest_vm_allocate(uint32_t size, uint32_t hint, int anywhere, int *err) {
    size = (size + 0xFFFu) & ~0xFFFu;
    *err = 0;
    void *p = mmap(anywhere ? 0 : (void *)(uintptr_t)hint, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) { *err = 3; return 0; }
    if (!anywhere && (uint32_t)(uintptr_t)p != hint) { munmap(p, size); *err = 3; return 0; }
    return (uint32_t)(uintptr_t)p;
}

int rt_guest_vm_deallocate(uint32_t addr, uint32_t size) { return munmap((void *)(uintptr_t)addr, size); }

uint32_t rt_guest_alloc(uint32_t size) {
    static uint32_t cur, end;
    size = (size + 15) & ~15u;
    if (cur + size > end) {
        int err;
        uint32_t chunk = size > 0x10000 ? size : 0x10000;
        cur = rt_guest_vm_allocate(chunk, 0, 1, &err);
        end = cur + chunk;
    }
    uint32_t r = cur;
    cur += size;
    return r;
}

#ifdef DARWIN1_KERNEL
/* TenLives: the runtime's own log descriptors live high and survive the guest's close-everything
 * loops (daemons close every fd up to getdtablesize), so tracing keeps working after daemonizing */
static int rt_priv_fd[2] = { -1, -1 };
static int rt_host_hide_fd(int fd, int slot) {
    if (fd < 0) return fd;
    int hi = 240 + slot;
    if (dup2(fd, hi) == hi) { close(fd); fd = hi; }
    fcntl(fd, 2 /* F_SETFD */, 1 /* FD_CLOEXEC */);
    rt_priv_fd[slot] = fd;
    return fd;
}
int rt_host_private_fd(int fd) { return fd >= 0 && (fd == rt_priv_fd[0] || fd == rt_priv_fd[1]); }
#else
int rt_host_private_fd(int fd) { (void)fd; return 0; }
#endif
void rt_host_vlog(const char *fmt, va_list ap) {
#ifdef DARWIN1_KERNEL
    {   /* Diagnostics go to /private/var/tmp/cheetah-rt.log and the console, but only on a Mac where that file exists (a test Mac: `touch` it).
         * On any other Mac only what is written right before a program dies: then the file is made, and moved aside at 32 MB.
         * Never sync() here (Dec 23): it was called for every program start and every 5 s, made all disks wait each time, and froze every
         * program that touches a disk image: hdid, which serves the image, waited in sync() for its own disk. */
        static const char path[] = "/private/var/tmp/cheetah-rt.log";
        static int con = -1, logf = -2;
        char b[512]; int n = vsnprintf(b, sizeof b, fmt, ap);
        if (n > (int)sizeof b - 1) n = (int)sizeof b - 1;
        int last_words = strstr(b, "FATAL") || strstr(b, "in guest code") || (b[0] == '[' && strstr(b, "[cfm] exit("));
        if (logf == -2 || (logf == -1 && last_words)) {
            logf = open(path, 9 /* O_WRONLY|O_APPEND */, 0);
            if (logf >= 0 && lseek(logf, 0, 2) > 32 << 20) { close(logf); logf = -1; rename(path, "/private/var/tmp/cheetah-rt.log.old"); logf = open(path, 0x209, 0666); if (logf >= 0) fchmod(logf, 0666); }
            else if (logf < 0 && last_words) {	/* | O_CREAT; world-writable: a root daemon usually makes it, and apps run as the user */
                logf = open(path, 0x209, 0666); if (logf < 0) logf = open("/tmp/cheetah-rt.log", 0x209, 0666);
                if (logf >= 0) fchmod(logf, 0666);
            }
            logf = logf >= 0 ? rt_host_hide_fd(logf, 1) : -1;
        }
        if (logf < 0 || n <= 0) return;
        if (con == -1) { con = open("/dev/console", 1 /* O_WRONLY */, 0); con = con >= 0 ? rt_host_hide_fd(con, 0) : -2; }	/* daemons point stderr at /dev/null */
        if (con >= 0) write(con, b, n);
        char pre[24]; int k = snprintf(pre, sizeof pre, "[%d] ", (int)getpid());
        write(logf, pre, k); write(logf, b, n);
        /* a fatal error or a CFM app's exit report must survive a power-off right after it (boot 24 lost iTunes' whole run); the rest once a second */
        static long last; struct timeval tv; gettimeofday(&tv, 0);
        if (last_words || tv.tv_sec != last) { last = tv.tv_sec; fsync(logf); }
        return;
    }
#endif
    vfprintf(stderr, fmt, ap);
}
void rt_host_exit(int code) { _exit(code); }

#ifdef DARWIN1_KERNEL
/* Dec 22: the PowerPC time register without a system call. Internet Explorer reads it some 40000 times a second (every TickCount), and that was
 * half of its time. The kernel (power49, osfmk/i386/rtclock.c) keeps time by the processor's counter and hands out its numbers for tzp = -3:
 * where the counter and the uptime stood at the last tick, cycles and nanoseconds per tick. Asked again every 10 ticks. An older kernel, or a
 * processor whose counter is no clock: the call fails, and it is one system call per reading as before. */
extern long long tiny_sc(long n, ...);
static struct { volatile uint32_t seq; uint32_t cpt, nspt; uint64_t tsc, up, floor; } ck;	/* up, floor: 25 MHz ticks; seq odd: being written */
static volatile int ck_busy, ck_state;			/* state 0 not asked, 1 in use, < 0: calls until asked again */
static inline uint64_t ck_rdtsc(void) { uint32_t a, d; __asm__ volatile("rdtsc" : "=a" (a), "=d" (d)); return (uint64_t)d << 32 | a; }
static inline uint32_t ck_ticks(uint32_t cyc, uint32_t nspt, uint32_t cpt) {	/* cycles -> 25 MHz ticks */
    uint32_t hi, lo;
    __asm__("mull %3" : "=a" (lo), "=d" (hi) : "0" (cyc), "rm" (nspt));
    __asm__("divl %4" : "=a" (lo), "=d" (hi) : "0" (lo), "1" (hi), "rm" (cpt));
    return lo / (uint32_t)(1000000000u / GUEST_TB_FREQ);
}
static int ck_ask(uint32_t *o) { o[0] = 0; tiny_sc(116L, o, -3L); return o[0] == 0x54534331 && o[1] > 1000000 && o[2]; }
static int ck_read(uint64_t *t) {
    uint32_t o[10]; uint64_t now, was = 0, up;
    if (ck_state == 1) {
        uint32_t s = ck.seq; __asm__ volatile("" : : : "memory");
        uint32_t cpt = ck.cpt, nspt = ck.nspt; uint64_t tsc = ck.tsc, fl = ck.floor; up = ck.up;
        __asm__ volatile("" : : : "memory");
        if (!(s & 1) && s == ck.seq) {
            now = ck_rdtsc();
            if (now >= tsc && now - tsc < (uint64_t)cpt * 11 && !((now - tsc) >> 32)) { up += ck_ticks((uint32_t)(now - tsc), nspt, cpt); *t = up < fl ? fl : up; return 1; }
            if (now >= tsc && now - tsc < 0xf0000000u && now - tsc < (uint64_t)cpt * 60) was = up + ck_ticks((uint32_t)(now - tsc), nspt, cpt);
            if (was < fl) was = fl;
        }
    } else if (ck_state < 0) { ck_state++; return 0; }
    if (!ck_ask(o)) { ck_state = -5000; return 0; }
    now = ck_rdtsc(); uint64_t tsc = (uint64_t)o[4] << 32 | o[3];
    up = ((uint64_t)o[5] * 1000000000u + o[6]) / (1000000000u / GUEST_TB_FREQ);
    uint64_t v = up + (now > tsc && now - tsc < (uint64_t)o[1] * 60 && !((now - tsc) >> 32) ? ck_ticks((uint32_t)(now - tsc), o[2], o[1]) : 0);
    if (v < was) v = was;				/* never back: ticks the kernel had lost, rounding */
    if (!__sync_lock_test_and_set(&ck_busy, 1)) {	/* another thread is at it: this reading stands on its own */
        ck.seq++; __asm__ volatile("" : : : "memory");
        ck.cpt = o[1]; ck.nspt = o[2]; ck.tsc = tsc; ck.up = up; if (v > ck.floor) ck.floor = v;
        __asm__ volatile("" : : : "memory"); ck.seq++;
        __sync_lock_release(&ck_busy); ck_state = 1;
    }
    *t = v; return 1;
}
#endif

uint64_t rt_host_timebase(void) {
    struct timeval tv;
#ifdef DARWIN1_KERNEL
    { uint64_t t; if (ck_read(&t)) return t; }
    /* Dec 21: our kernel (power35) gives its uptime for tzp = -2. The way below (wall clock + an offset measured once)
     * jumps when the clock is set -- network time arriving after login made every later timer that much too late:
     * Finder's and the Dock's menus stuck half faded. An older kernel answers EFAULT. */
    static int up_ok;	/* 0 not asked, 1 yes, -1 no */
    if (up_ok >= 0) {
        extern long long tiny_sc(long n, ...); extern int tiny_err;
        tv.tv_sec = 0; tiny_sc(116L, &tv, -2L);
        if (up_ok == 1 || !tiny_err) { up_ok = 1;	/* tiny_err is shared by all threads: trusted only the first time */
            return ((uint64_t)(uint32_t)tv.tv_sec * 1000000u + (uint32_t)tv.tv_usec) * (GUEST_TB_FREQ / 1000000u); }
        up_ok = -1;
    }
#endif
    gettimeofday(&tv, 0);
    uint64_t us = (uint64_t)tv.tv_sec * 1000000u + (uint64_t)tv.tv_usec;
#ifdef MACH_PASSTHRU
    /* keep the guest timebase on kernel uptime so mach timers (mk_timer_arm) can be converted:
     * offset measured once, then cheap gettimeofday-based reads */
    extern uint64_t rt_kernel_uptime_ns(void);
    static int64_t off_us; static int have;
    if (!have) { uint64_t up = rt_kernel_uptime_ns(); if (up) { off_us = (int64_t)(up / 1000) - (int64_t)us; have = 1; } }
    us = (uint64_t)((int64_t)us + off_us);
#endif
    return us * (GUEST_TB_FREQ / 1000000u);
}

void rt_host_yield(void) { sched_yield(); }

uint32_t rt_host_gettimeofday(uint32_t g) {
    struct timeval tv;
    gettimeofday(&tv, 0);
    S32(g, (uint32_t)tv.tv_sec);
    S32(g + 4, (uint32_t)tv.tv_usec);
    return 0;
}

const uint8_t *rt_host_image_blob(void) { return cheetah_image; }

/* Shared libraries (tools/recomp/shared/prelink_shared.py): a prelinked program carries only its own code and the id of
 * the libs.img it was linked against (cheetah_libimg_id, written by tools/build_i386.sh); every library sits in that
 * one file at a fixed address, mapped here read-only and shared, before any library code can run. One copy of the
 * frameworks on disk and in RAM for every program, instead of one per program. */
#ifdef RT_TX
#define cheetah_libimg_id rt_prog.libs_id
#define cheetah_guest_id rt_prog.guest_id
#define cheetah_ndetours rt_prog.ndetours
#define cheetah_detours rt_prog.detours
#define cheetah_stubs rt_prog.stubs
#else
extern const char cheetah_libimg_id[41], cheetah_guest_id[41];		/* the second: of the libraries' own memory behind them, or empty */
extern const unsigned int cheetah_libimg_size;
/* this program has its own version of a library: {function in the shared one, its own}, by address (tools/recomp/shared/detours.py) */
extern const unsigned int cheetah_ndetours, cheetah_detours[][2];
extern const unsigned int cheetah_stubs[];			/* the libraries' jumps into the runtime, for a program that is linked elsewhere (LaunchCFMApp) */
#endif
static int cheetah_detour(int fd, unsigned int base) {
    if (cheetah_stubs[0]) {
        uint8_t *p = (uint8_t *)(uintptr_t)cheetah_stubs[0];
        if (mmap(p, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED | MAP_PRIVATE | MAP_ANON, -1, 0) != (void *)p) return -1;
        for (unsigned int i = 0; i < cheetah_stubs[1] && i < 512; i++, p += 8) { *p = 0xe9; *(int32_t *)(p + 1) = (int32_t)(cheetah_stubs[2 + i] - ((unsigned int)(uintptr_t)p + 5)); }
    }
    for (unsigned int i = 0; i < cheetah_ndetours; ) {
        unsigned int a = cheetah_detours[i][0] & ~4095u, e = a + 4096, j = i;
        while (j < cheetah_ndetours && cheetah_detours[j][0] < e + 65536) { e = ((cheetah_detours[j][0] + 4) & ~4095u) + 4096; j++; }	/* + 4: a jump can cross into the next page */
        if (mmap((void *)(uintptr_t)a, e - a, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED | MAP_PRIVATE, fd, 4096 + (a - base)) != (void *)(uintptr_t)a) return -1;
        for (; i < j; i++) { uint8_t *p = (uint8_t *)(uintptr_t)cheetah_detours[i][0]; *p = 0xe9; *(int32_t *)(p + 1) = (int32_t)(cheetah_detours[i][1] - (cheetah_detours[i][0] + 5)); }
    }
    return 0;
}
#define CHEETAH_LIBIMG "/System/Library/CheetahX86/libs.img"
static void cheetah_map_libs(void) {
    static const char hello[] = "cheetah: ";
    char hdr[128];
    if (!cheetah_libimg_id[0]) return;			/* not a prelinked program: its libraries are linked in */
    int fd = open(CHEETAH_LIBIMG, O_RDONLY, 0);
    const char *why = 0;
    if (fd < 0) why = "cannot open " CHEETAH_LIBIMG;
    else if (read(fd, hdr, sizeof hdr) != (ssize_t)sizeof hdr || memcmp(hdr, "CHLIBIMG", 8)) why = CHEETAH_LIBIMG " is not a library image";
    else if (memcmp(hdr + 8, cheetah_libimg_id, 40) || (cheetah_guest_id[0] && memcmp(hdr + 64, cheetah_guest_id, 40))) why = CHEETAH_LIBIMG " is a different build than this program (reinstall both)";
    else {
        unsigned int base, size;
        memcpy(&base, hdr + 48, 4); memcpy(&size, hdr + 52, 4);
        void *p = mmap((void *)(uintptr_t)base, size, PROT_READ | PROT_EXEC, MAP_FIXED | MAP_SHARED, fd, 4096);
        if (p == MAP_FAILED || (uintptr_t)p != base) why = "mmap of " CHEETAH_LIBIMG " failed";
        else if (cheetah_detour(fd, base)) why = "own copy of a library failed";
    }
    if (fd >= 0) close(fd);
    if (why) {
        write(2, hello, sizeof hello - 1); write(2, why, strlen(why)); write(2, "\n", 1);
        rt_log("[cheetah-rt] %s: %s\n", GUEST_PATH, why);
        exit(127);
    }
}

/* The libraries' own memory out of the same file (checked by cheetah_map_libs just before): private, so what a program changes stays its own */
static int shared_fd = -1;
void rt_host_map_shared(uint32_t addr, uint32_t size, uint32_t off) {
    if (shared_fd < 0) shared_fd = open(CHEETAH_LIBIMG, O_RDONLY, 0);
    void *p = shared_fd < 0 ? MAP_FAILED : mmap((void *)(uintptr_t)addr, (size + 0xFFFu) & ~0xFFFu, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED | MAP_PRIVATE, shared_fd, off);
    if (p != (void *)(uintptr_t)addr) rt_fatal("cannot map 0x%08x from " CHEETAH_LIBIMG " (errno %d)", addr, errno);
}
void rt_host_map_shared_done(void) { if (shared_fd >= 0) close(shared_fd); shared_fd = -1; }

int main(int argc, char **argv, char **envp) { cheetah_map_libs(); return rt_main(argc, argv, envp, GUEST_PATH); }
