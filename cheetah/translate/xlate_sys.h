/* translate.c's platform layer: this Mac (testing, measuring) and Cheetah x86 (tinylibc) */
#ifdef CHEETAH
#include "wb_sys.h"
#ifndef SIGUSR1
#define SIGUSR1 30
#endif
static void *big_alloc(size_t n) { void *p = mmap(0, (n + 4095) & ~4095u, 3, 0x1002, -1, 0); return p == (void *)-1 ? 0 : p; }
static DIR *open_dir(const char *p) { int fd = open(p, 0, 0); return fd < 0 ? 0 : fdopendir(fd); }
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/mman.h>
#define open_dir opendir
static void *big_alloc(size_t n) { void *p = mmap(0, (n + 16383) & ~16383ul, 3, MAP_ANON | MAP_PRIVATE, -1, 0); return p == MAP_FAILED ? 0 : p; }
#endif
static void big_free(void *p, size_t n) { munmap(p, (n + 4095) & ~4095ul); }
static long long now_ms(void) { struct timeval t; gettimeofday(&t, 0); return (long long)t.tv_sec * 1000 + t.tv_usec / 1000; }
