/* WebBridge platform layer: the same proxy source builds for this Mac (POSIX, for testing against the real web)
 * and for Cheetah x86 (Mac OS X 10.0 on xnu-124 i386: tinylibc + raw BSD syscalls, no socket library). */
#ifndef WB_SYS_H
#define WB_SYS_H

#ifdef CHEETAH
double atof(const char *); char *strncat(char *, const char *, unsigned long);	/* wb_qjs_compat.c */
#include <tiny_all.h>
#include <stdint.h>
#include <stddef.h>
extern long long tiny_sc(long n, ...);
extern int tiny_err;
#define WB_SC(...) ({ long long _r = tiny_sc(__VA_ARGS__); if (tiny_err) errno = tiny_err; tiny_err ? -1L : (long)(int32_t)_r; })

char *strchr(const char *, int); void *memchr(const void *, int, size_t); char *strcpy(char *, const char *);
int atoi(const char *); long long atoll(const char *); size_t strcspn(const char *, const char *); char *strdup(const char *);
#include <stdarg.h>
typedef uint32_t socklen_t;
struct sockaddr { uint8_t sa_len, sa_family; char sa_data[14]; };
struct in_addr { uint32_t s_addr; };
struct sockaddr_in { uint8_t sin_len, sin_family; uint16_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOL_SOCKET 0xffff
#define SO_REUSEADDR 0x0004
#define WNOHANG 1
#define SIGPIPE 13
#define SIGCHLD 20
static inline int socket(int d, int t, int p) { return (int)WB_SC(97, d, t, p); }
static inline int connect(int s, const struct sockaddr *a, socklen_t l) { return (int)WB_SC(98, s, a, l); }
static inline int bind(int s, const struct sockaddr *a, socklen_t l) { return (int)WB_SC(104, s, a, l); }
static inline int listen(int s, int n) { return (int)WB_SC(106, s, n); }
static inline int accept(int s, struct sockaddr *a, socklen_t *l) { return (int)WB_SC(30, s, a, l); }
static inline int getpeername(int s, struct sockaddr *a, socklen_t *l) { return (int)WB_SC(31, s, a, l); }
static inline int socketpair(int d, int t, int p, int *sv) { return (int)WB_SC(135, d, t, p, sv); }
#define AF_UNIX 1
static inline int setsockopt(int s, int lv, int n, const void *v, socklen_t l) { return (int)WB_SC(105, s, lv, n, v, l); }
static inline long sendto(int s, const void *b, size_t n, int f, const struct sockaddr *a, socklen_t l) { return WB_SC(133, s, b, n, f, a, l); }
static inline long recvfrom(int s, void *b, size_t n, int f, struct sockaddr *a, socklen_t *l) { return WB_SC(29, s, b, n, f, a, l); }
static inline uint16_t htons(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }
static inline uint32_t htonl(uint32_t v) { return __builtin_bswap32(v); }
#define ntohs htons
#define ntohl htonl
#define FD_ZERO(s) memset((s), 0, sizeof *(s))
#define FD_SET(fd, s) ((s)->fds_bits[(fd) / 32] |= (int32_t)(1u << ((fd) % 32)))
#define FD_ISSET(fd, s) (((s)->fds_bits[(fd) / 32] >> ((fd) % 32)) & 1)
static inline void wb_ignore_sigpipe(void) { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = SIG_IGN; sigaction(SIGPIPE, &sa, 0); }
static inline int wb_tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline int wb_isspace(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }
static inline int wb_isdigit(int c) { return c >= '0' && c <= '9'; }
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <dirent.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
static inline void wb_ignore_sigpipe(void) { signal(SIGPIPE, SIG_IGN); }
static inline int wb_tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline int wb_isspace(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }
static inline int wb_isdigit(int c) { return c >= '0' && c <= '9'; }
#endif

#endif
