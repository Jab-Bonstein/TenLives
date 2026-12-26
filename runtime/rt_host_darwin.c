/* Platform layer for the 64-bit macOS host test harness.
 * Guest memory is a 4 GB MAP_NORESERVE window; guest address A lives at MEMBASE + A.
 */
#include "rt.h"
#include "rt_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sched.h>
#include <mach/mach_time.h>
#include <pthread.h>

uintptr_t MEMBASE;

#define GPAGE 4096u
#define NPAGES (1u << 20)
static uint8_t page_used[NPAGES / 8];

static int used(uint32_t p) { return page_used[p >> 3] & (1 << (p & 7)); }
static void mark(uint32_t addr, uint32_t size, int on) {
    uint32_t p0 = addr / GPAGE, p1 = (uint32_t)(((uint64_t)addr + size + GPAGE - 1) / GPAGE);
    for (uint32_t p = p0; p < p1 && p < NPAGES; p++) {
        if (on) page_used[p >> 3] |= (uint8_t)(1 << (p & 7));
        else page_used[p >> 3] &= (uint8_t)~(1 << (p & 7));
    }
}

void rt_guest_vm_init(void) {
    void *w = mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (w == MAP_FAILED) { perror("mmap guest window"); exit(1); }
    MEMBASE = (uintptr_t)w;
    mark(0, GPAGE, 1); /* page zero */
}

void rt_guest_map_fixed(uint32_t addr, uint32_t size, int prot) {
    (void)prot;
    mark(addr, size, 1);
}

static pthread_mutex_t vm_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t vm_allocate_locked(uint32_t size, uint32_t hint, int anywhere, int *err);
uint32_t rt_guest_vm_allocate(uint32_t size, uint32_t hint, int anywhere, int *err) {
    pthread_mutex_lock(&vm_lock);
    uint32_t r = vm_allocate_locked(size, hint, anywhere, err);
    pthread_mutex_unlock(&vm_lock);
    return r;
}
static uint32_t vm_allocate_locked(uint32_t size, uint32_t hint, int anywhere, int *err) {
    uint32_t n = (size + GPAGE - 1) / GPAGE;
    *err = 0;
    if (!anywhere) {
        uint32_t p0 = hint / GPAGE;
        for (uint32_t p = p0; p < p0 + n; p++)
            if (used(p)) { *err = 3; /* KERN_NO_SPACE */ return 0; }
        mark(hint & ~(GPAGE - 1), n * GPAGE, 1);
        memset(HP(hint & ~(GPAGE - 1)), 0, (size_t)n * GPAGE);
        return hint & ~(GPAGE - 1);
    }
    uint32_t start = 0x01000000u / GPAGE; (void)hint;
    for (uint32_t p = start; p + n < 0x8F000000u / GPAGE; p++) {
        uint32_t k = 0, hp = (uint32_t)(16384 / GPAGE);	/* host-page (16K) aligned: memory entries can share it */
        if (hp > 1 && (p % hp)) { p += hp - (p % hp) - 1; continue; }
        while (k < n && !used(p + k)) k++;
        if (k == n) {
            mark(p * GPAGE, n * GPAGE, 1);
            memset(HP(p * GPAGE), 0, (size_t)n * GPAGE);
            return p * GPAGE;
        }
        p += k;
    }
    *err = 3;
    return 0;
}

int rt_guest_vm_deallocate(uint32_t addr, uint32_t size) {
    pthread_mutex_lock(&vm_lock);
    mark(addr, size, 0);
    pthread_mutex_unlock(&vm_lock);
    return 0;
}

uint32_t rt_guest_alloc(uint32_t size) {
    static uint32_t cur, end;
    size = (size + 15) & ~15u;
    if (cur + size > end) {
        int err;
        uint32_t chunk = size > 0x10000 ? size : 0x10000;
        cur = rt_guest_vm_allocate(chunk, 0x8E000000u, 1, &err);
        end = cur + chunk;
    }
    uint32_t r = cur;
    cur += size;
    return r;
}

/* CHEETAH_LOG=file: the runtime log goes there (daemons like WindowServer point stderr at /dev/null) */
void rt_host_vlog(const char *fmt, va_list ap) {
    static FILE *f; static int tried;
    if (!tried) { tried = 1; const char *p = getenv("CHEETAH_LOG"); if (p && *p) { f = fopen(p, "a"); if (f) setvbuf(f, 0, _IOLBF, 0); } }
    vfprintf(f ? f : stderr, fmt, ap);
}
void rt_host_exit(int code) { fflush(stdout); _exit(code); }

uint64_t rt_host_timebase(void) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    uint64_t ns = mach_absolute_time() * tb.numer / tb.denom;
    return ns / (1000000000ull / GUEST_TB_FREQ);
}

void rt_host_yield(void) { sched_yield(); }

uint32_t rt_host_gettimeofday(uint32_t g) {
    struct timeval tv;
    gettimeofday(&tv, 0);
    S32(g, (uint32_t)tv.tv_sec);
    S32(g + 4, (uint32_t)tv.tv_usec);
    return 0;
}

const uint8_t *rt_host_image_blob(void) {
    int fd = open(IMAGE_BIN_PATH, O_RDONLY);
    if (fd < 0) { perror(IMAGE_BIN_PATH); exit(1); }
    off_t n = lseek(fd, 0, SEEK_END);
    void *p = mmap(0, (size_t)n, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    return p;
}

#ifdef RT_THREADS
/* Guest threads: every one (the main one too) runs on a stack aligned to RT_STACK_ALIGN with its cpu_t at the
 * base (rt.h rt_cpu). Mach thread_create / thread_set_state / thread_resume land in rt_host_thread_*. */
static void *aligned_stack(void) {
    uint8_t *p = mmap(0, 2 * (size_t)RT_STACK_ALIGN, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) return 0;
    uintptr_t base = ((uintptr_t)p + RT_STACK_ALIGN - 1) & ~(uintptr_t)(RT_STACK_ALIGN - 1);
    memset((void *)base, 0, sizeof(cpu_t));
    return (void *)base;
}
static pthread_t start_on(void *base, void *(*fn)(void *), void *arg) {
    pthread_attr_t at; pthread_attr_init(&at);
    size_t skip = 0x10000;				/* cpu_t + guard below the native stack */
    pthread_attr_setstack(&at, (uint8_t *)base + skip, RT_STACK_ALIGN - skip);
    pthread_t t = 0;
    if (pthread_create(&t, &at, fn, arg)) t = 0;
    pthread_attr_destroy(&at);
    return t;
}
static int m_argc; static char **m_argv, **m_envp;
static void *main_thread(void *a) { (void)a; rt_main(m_argc, m_argv, m_envp, GUEST_PATH); return 0; }
int main(int argc, char **argv, char **envp) {
    m_argc = argc; m_argv = argv; m_envp = envp;
    void *b = aligned_stack();
    pthread_t t = b ? start_on(b, main_thread, 0) : 0;
    if (!t) { perror("guest main thread"); return 1; }
    pthread_join(t, 0);
    return 0;
}
/* a new guest thread from a PPC_THREAD_STATE (srr0 srr1 r0-r31 cr xer lr ctr mq vrsave), native words */
static void *guest_thread(void *a) {
    (void)a;
    rt_call(C.start_pc);
    pthread_exit(0);
}
int rt_host_thread_start(const uint32_t *w, uint32_t cnt) {
    void *b = aligned_stack(); if (!b) return 3;
    cpu_t *c = (cpu_t *)b;
    c->start_pc = w[0];
    for (int i = 0; i < 32 && (uint32_t)(2 + i) < cnt; i++) c->r[i] = w[2 + i];
    if (cnt > 37) { c->cr = w[34]; c->xer = w[35]; c->lr = w[36]; c->ctr = w[37]; }
    if (cnt > 39) c->vrsave = w[39];
    return start_on(b, guest_thread, 0) ? 0 : 5;
}
#else
int main(int argc, char **argv, char **envp) {
    return rt_main(argc, argv, envp, GUEST_PATH);
}
#endif
int rt_host_private_fd(int fd) { (void)fd; return 0; }

#include <sys/sysctl.h>
const char *rt_host_cpu_name(void) {
    static char b[64]; size_t n = sizeof b - 1;
    if (!b[0] && sysctlbyname("machdep.cpu.brand_string", b, &n, 0, 0) != 0) strcpy(b, "Apple Silicon");
    return b;
}
