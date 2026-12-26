/* tinylibc: minimal static libc for i386 Darwin 8-11 kernels (legacy 32-bit ABI). */
#ifndef TINY_H
#define TINY_H
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
typedef int32_t pid_t; typedef uint32_t uid_t, gid_t; typedef uint16_t mode_t, nlink_t;
typedef int64_t off_t; typedef int32_t dev_t; typedef uint32_t ino_t; typedef long ssize_t;
typedef int32_t time_t; typedef int32_t suseconds_t; typedef int64_t blkcnt_t; typedef int32_t blksize_t;
typedef uint64_t rlim_t; typedef volatile int sig_atomic_t; typedef uint32_t sigset_t;
typedef uint32_t useconds_t; typedef unsigned long fsfilcnt_t, fsblkcnt_t;
struct timespec { time_t tv_sec; long tv_nsec; };
struct timeval { time_t tv_sec; suseconds_t tv_usec; };
struct timezone { int tz_minuteswest, tz_dsttime; };
extern int errno;
long tiny_syscall(long n, ...);          /* sets errno, returns -1 on error */
long long tiny_syscall64(long n, ...);   /* eax:edx result */
long tiny_mach(long n, ...);
#endif
