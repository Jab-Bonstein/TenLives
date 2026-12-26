/* Coroutines: every connection is one, all in a single process, switched whenever it would wait for the network. So name
 * lookups, open connections, TLS sessions, cookies and the page cache are shared, and nothing needs a lock. */
#if defined(__i386__)
__asm__(".text\n.globl _co_switch\n_co_switch:\n movl 4(%esp),%eax\n movl 8(%esp),%ecx\n pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        " movl %esp,(%eax)\n movl %ecx,%esp\n popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n ret\n");
#elif defined(__x86_64__)
__asm__(".text\n.globl _co_switch\n_co_switch:\n pushq %rbp\n pushq %rbx\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n"
        " movq %rsp,(%rdi)\n movq %rsi,%rsp\n popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbx\n popq %rbp\n ret\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _co_switch\n.p2align 2\n_co_switch:\n sub sp,sp,#176\n stp x19,x20,[sp]\n stp x21,x22,[sp,#16]\n stp x23,x24,[sp,#32]\n stp x25,x26,[sp,#48]\n"
        " stp x27,x28,[sp,#64]\n stp x29,x30,[sp,#80]\n stp d8,d9,[sp,#96]\n stp d10,d11,[sp,#112]\n stp d12,d13,[sp,#128]\n stp d14,d15,[sp,#144]\n"
        " mov x9,sp\n str x9,[x0]\n mov sp,x1\n ldp x19,x20,[sp]\n ldp x21,x22,[sp,#16]\n ldp x23,x24,[sp,#32]\n ldp x25,x26,[sp,#48]\n ldp x27,x28,[sp,#64]\n"
        " ldp x29,x30,[sp,#80]\n ldp d8,d9,[sp,#96]\n ldp d10,d11,[sp,#112]\n ldp d12,d13,[sp,#128]\n ldp d14,d15,[sp,#144]\n add sp,sp,#176\n ret\n");
#endif
extern void co_switch(void **save, void *to);
#define CO_STACK (640u << 10)
typedef struct co { int client; void *sp; char *stk; int fd, wr, ready, finished; long long wake; const void *key; void (*fn)(void *); void *arg; struct co *next; } co;
static co *co_cur, *co_all, *co_spare; static void *co_main_sp; static int co_live;
/* milliseconds on a clock that setting the date does not move (our kernel's uptime, power35 and later) */
static long long now_ms(void) {
    struct timeval t;
#ifdef CHEETAH
    static int up = 1; if (up) { extern int tiny_err; tiny_sc(116, &t, -2); if (!tiny_err) return (long long)t.tv_sec * 1000 + t.tv_usec / 1000; up = 0; }
#endif
    gettimeofday(&t, 0); return (long long)t.tv_sec * 1000 + t.tv_usec / 1000;
}
static void co_yield(void) { co *c = co_cur; co_cur = 0; co_switch(&c->sp, co_main_sp); }
static void co_entry(void) { co *c = co_cur; c->fn(c->arg); c->finished = 1; co_yield(); for (;;) {} }
static void co_run(co *c) { co_cur = c; c->fd = -1; c->key = 0; c->wake = 0; co_switch(&co_main_sp, c->sp); co_cur = 0; }
static void co_stack(co *c, size_t size) {
    uintptr_t top = ((uintptr_t)c->stk + size - 64) & ~(uintptr_t)15;
#if defined(__i386__)
    uint32_t *s = (uint32_t *)(top + 12); *--s = (uint32_t)(uintptr_t)co_entry; for (int i = 0; i < 4; i++) *--s = 0; ((uint32_t *)(top + 12))[0] = 0; c->sp = s;
#elif defined(__x86_64__)
    uint64_t *s = (uint64_t *)(top - 48); memset(s, 0, 56); s[6] = (uint64_t)(uintptr_t)co_entry; c->sp = s;
#else
    uint64_t *s = (uint64_t *)(top - 176); memset(s, 0, 176); s[11] = (uint64_t)(uintptr_t)co_entry; c->sp = s;
#endif
}
static int co_spawn(void (*fn)(void *), void *arg) {	/* starts at the next turn of the loop */
    co *c = co_spare; if (c) co_spare = c->next; else { c = calloc(1, sizeof *c); c->stk = malloc(CO_STACK); if (!c->stk) { free(c); return -1; } }
    c->fn = fn; c->arg = arg; c->finished = 0; c->client = -1; c->fd = -1; c->key = 0; c->wake = 1; c->ready = 0; co_stack(c, CO_STACK);
    c->next = co_all; co_all = c; co_live++; return 0;
}
static long cpu_ms(void); static const char *co_name(void *fn);
/* wait until fd can be read (written); secs seconds at most. 0 ready, -1 time is up */
static int wait_fd(int fd, int wr, int secs) {
    if (!co_cur) { fd_set s; FD_ZERO(&s); FD_SET(fd, &s); struct timeval tv; tv.tv_sec = secs; tv.tv_usec = 0; return select(fd + 1, wr ? 0 : &s, wr ? &s : 0, 0, &tv) > 0 ? 0 : -1; }
    co *c = co_cur; c->fd = fd; c->wr = wr; c->wake = now_ms() + secs * 1000LL; c->ready = 0; co_yield(); return c->ready ? 0 : -1;
}
static int wait_fd_ms(int fd, int wr, int ms) {
    if (!co_cur) { fd_set s; FD_ZERO(&s); FD_SET(fd, &s); struct timeval tv; tv.tv_sec = ms / 1000; tv.tv_usec = ms % 1000 * 1000; return select(fd + 1, wr ? 0 : &s, wr ? &s : 0, 0, &tv) > 0 ? 0 : -1; }
    co *c = co_cur; c->fd = fd; c->wr = wr; c->wake = now_ms() + ms; c->ready = 0; co_yield(); return c->ready ? 0 : -1;
}
/* has the browser closed its end (another link clicked, Stop)? then nobody waits for this page any more */
static int client_gone(void) {
    if (!co_cur || co_cur->client == -1) return 0; if (co_cur->client == -2) return 1; char b; long k = recvfrom(co_cur->client, &b, 1, 2 /* MSG_PEEK */ | 0x80 /* MSG_DONTWAIT */, 0, 0);
    if (k == 0 || (k < 0 && errno != EAGAIN && errno != EINTR)) { co_cur->client = -2; return 1; } return 0;
}
static long long net_in;	/* bytes the sites have sent */
static long cpu_ms(void) {	/* processor time we have used */
    long ru[18] = {0};
#ifdef CHEETAH
    tiny_sc(117, 0L, ru); return ru[0] * 1000 + ru[1] / 1000 + ru[2] * 1000 + ru[3] / 1000;
#else
    (void)ru; return (long)(clock() / (CLOCKS_PER_SEC / 1000));
#endif
}
static int pics_busy; static long long pics_at, pics_from, pics_wait; static int pics_n;	/* requests of the browser for pictures: how many now, when the last one ended (wb_serve.c); a page's scripts wait for them (wb_refine.c) */
static void co_sleep(int ms) { if (!co_cur) { struct timeval tv = {ms / 1000, ms % 1000 * 1000}; select(0, 0, 0, 0, &tv); return; } co_cur->wake = now_ms() + ms; co_yield(); }
static int co_wait(const void *key, int ms) { co *c = co_cur; if (!c) return -1; c->key = key; c->ready = 0; c->wake = now_ms() + ms; co_yield(); return c->ready ? 0 : -1; }	/* until co_wake(key) */
static void co_wake(const void *key) { for (co *c = co_all; c; c = c->next) if (c->key == key) { c->ready = 1; c->wake = 1; c->key = 0; } }
/* one turn: run what is due, then sleep in select() until a descriptor (the coroutines' or lfd[]) is ready. -> bit mask of ready lfd[] */
static int co_turn(const int *lfd, int nl, int max_ms) {
    long long now = now_ms(), until = now + max_ms;
    for (co **p = &co_all; *p; ) {
        co *c = *p;
        if (c->wake && c->wake <= now) { long long s0 = now_ms(); long u0 = cpu_ms(); void *fn = (void *)c->fn; co_run(c); long long s1 = now_ms(); if (s1 - s0 > 150) wb_log("[slow] %s held everything up for %lld ms, %ld of them at work\n", co_name(fn), s1 - s0, cpu_ms() - u0); }
        for (p = &co_all; *p && *p != c; p = &(*p)->next) {}	/* the list may have grown at the front */
        if (*p != c) { p = &co_all; continue; }
        if (c->finished) { *p = c->next; c->next = co_spare; co_spare = c; co_live--; } else p = &c->next;
    }
    fd_set r, w; FD_ZERO(&r); FD_ZERO(&w); int m = -1; now = now_ms();
    for (co *c = co_all; c; c = c->next) { if (c->fd >= 0) { if (c->wr) FD_SET(c->fd, &w); else FD_SET(c->fd, &r); if (c->fd > m) m = c->fd; } if (c->wake && c->wake < until) until = c->wake; }
    for (int i = 0; i < nl; i++) if (lfd[i] >= 0) { FD_SET(lfd[i], &r); if (lfd[i] > m) m = lfd[i]; }
    long long d = until - now; if (d < 0) d = 0; struct timeval tv; tv.tv_sec = (long)(d / 1000); tv.tv_usec = (int)(d % 1000 * 1000);
    int k = select(m + 1, &r, &w, 0, &tv), got = 0;
    if (wb_debug) { static long long said; long long t = now_ms(); if (t - said > 4000 && co_live > 0) { said = t; wb_log("[loop] %d at work, select %d (errno %d), waited %d of %d ms:", co_live, k, k < 0 ? errno : 0, (int)(t - now), (int)d); for (co *c = co_all; c; c = c->next) wb_log(" %d%s%s/%d", c->fd, c->wr ? "w" : "", c->key ? "k" : "", c->wake ? (int)(c->wake - t) : -1); wb_log("\n"); } }
    if (k < 0 && errno != 4) {		/* one bad descriptor must not stop everything else: find it */
        for (co *c = co_all; c; c = c->next) if (c->fd >= 0 && fcntl(c->fd, 3 /* F_GETFL */, 0) < 0) { wb_log("[loop] descriptor %d is closed\n", c->fd); c->fd = -1; c->wake = 1; }
        for (int i = 0; i < nl; i++) if (lfd[i] >= 0) got |= 1 << i;
        return got;
    }
    if (k <= 0) return 0;
    for (co *c = co_all; c; c = c->next) if (c->fd >= 0 && (c->wr ? FD_ISSET(c->fd, &w) : FD_ISSET(c->fd, &r))) { c->ready = 1; c->wake = 1; }
    for (int i = 0; i < nl; i++) if (lfd[i] >= 0 && FD_ISSET(lfd[i], &r)) got |= 1 << i;
    return got;
}
