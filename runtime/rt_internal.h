/* Internal interfaces between runtime core, syscall bridge and platform layer. */
#ifndef PANTHER_RT_INTERNAL_H
#define PANTHER_RT_INTERNAL_H
#include <stdarg.h>
#include <stdint.h>

#define HOSTCALL_BASE 0xFFFE0000u
#define RET_MAGIC     0xFFFEFFF0u
#define COMMPAGE_BASE 0xFFFF8000u

extern int rt_trace;
extern const char *rt_exec_path;

void rt_log(const char *fmt, ...);
__attribute__((noreturn)) void rt_fatal(const char *fmt, ...);
void rt_dump_regs(void);
uint32_t rt_guest_call(uint32_t addr, int nargs, const uint32_t *args);
uint32_t rt_guest_strdup(const char *s);
int rt_main(int argc, char **argv, char **envp, const char *guest_path);

/* platform layer */
void rt_host_vlog(const char *fmt, va_list ap);
__attribute__((noreturn)) void rt_host_exit(int code);
uint64_t rt_host_timebase(void);
const char *rt_host_cpu_name(void);          /* "Intel(R) Core(TM) i3 ..." / "Apple M4" */          /* 25 MHz guest timebase */
void rt_host_yield(void);
/* Spinning lock between threads of a program. After a few tries the turn goes to the others (Dec 22): the holder may be a thread of
 * normal priority that a real-time one (CoreAudio's sound thread) interrupted; pure spinning then never ends, and the Mac hangs. */
#if defined(__i386__) || defined(__x86_64__)
#define RT_PAUSE() __builtin_ia32_pause()
#else
#define RT_PAUSE() ((void)0)
#endif
#define RT_LOCK(l) do { unsigned n_ = 0; while (__sync_lock_test_and_set(&(l), 1)) { if (++n_ < 50) RT_PAUSE(); else rt_host_yield(); } } while (0)
uint32_t rt_host_gettimeofday(uint32_t guest_tv);
const uint8_t *rt_host_image_blob(void);

/* guest virtual memory */
void rt_guest_vm_init(void);
void rt_guest_map_fixed(uint32_t addr, uint32_t size, int prot);
uint32_t rt_guest_vm_allocate(uint32_t size, uint32_t hint, int anywhere, int *err);
int rt_guest_vm_deallocate(uint32_t addr, uint32_t size);
uint32_t rt_guest_alloc(uint32_t size);   /* runtime-owned guest memory */

/* syscall bridge */
void rt_bridge_init(void);
void rt_raise_guest_signal(int sig);

#define GUEST_TB_FREQ 25000000ull

#endif
