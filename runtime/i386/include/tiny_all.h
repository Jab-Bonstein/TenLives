/* tinylibc declarations: Darwin i386 legacy (32-bit inode) ABI, as seen by 32-bit
 * processes on Tiger (xnu-792) through Lion (xnu-1699). Constants are Darwin's. */
#ifndef TINY_ALL_H
#define TINY_ALL_H
#include "tiny.h"

/* ---- errno ---- */
#define EPERM 1
#define ENOENT 2
#define EINTR 4
#define EBADF 9
#define ENOMEM 12
#define EINVAL 22
#define ENOTTY 25
#define ERANGE 34
#define ENOSYS 78
#define ENOEXEC 8

/* ---- fcntl ---- */
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 0x200
#define O_TRUNC 0x400
#define O_EXCL 0x800
#define O_APPEND 0x8
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
int open(const char *, int, ...);
int fcntl(int, int, ...);

/* ---- unistd ---- */
#define X_OK 1
#define SEEK_SET 0
#define SEEK_END 2
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
ssize_t pread(int, void *, size_t, off_t);
ssize_t pwrite(int, const void *, size_t, off_t);
int close(int);
off_t lseek(int, off_t, int);
int link(const char *, const char *);
int unlink(const char *);
int symlink(const char *, const char *);
int chdir(const char *);
int fchdir(int);
int chmod(const char *, mode_t);
int fchmod(int, mode_t);
int chown(const char *, uid_t, gid_t);
int fchown(int, uid_t, gid_t);
pid_t getpid(void), getppid(void), getpgrp(void), setsid(void), fork(void);
pid_t getpgid(pid_t);
int setpgid(pid_t, pid_t);
uid_t getuid(void), geteuid(void);
gid_t getgid(void), getegid(void);
int setuid(uid_t), seteuid(uid_t), setgid(gid_t), setegid(gid_t);
int setreuid(uid_t, uid_t), setregid(gid_t, gid_t);
int access(const char *, int);
int dup(int), dup2(int, int);
int pipe(int[2]);
ssize_t readlink(const char *, char *, size_t);
int execve(const char *, char *const[], char *const[]);
mode_t umask(mode_t);
int getgroups(int, gid_t *);
int setgroups(int, const gid_t *);
int getdtablesize(void);
int fsync(int);
void sync(void);
int mprotect(void *, unsigned long, int);
int rename(const char *, const char *);
int mkdir(const char *, mode_t);
int rmdir(const char *);
int truncate(const char *, off_t);
int ftruncate(int, off_t);
long pathconf(const char *, int);
long fpathconf(int, int);
int issetugid(void);
char *getlogin(void);
int setlogin(const char *);
int kill(pid_t, int);
void _exit(int) __attribute__((noreturn));
int tcgetpgrp(int);
int tcsetpgrp(int, pid_t);

/* ---- stdio / stdlib / string ---- */
typedef struct tiny_file FILE;
extern FILE *stdout, *stderr;
int fflush(FILE *);
FILE *fopen(const char *, const char *);
int fclose(FILE *);
int fprintf(FILE *, const char *, ...);
int vfprintf(FILE *, const char *, va_list);
int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
void perror(const char *);
size_t fwrite(const void *, size_t, size_t, FILE *);
int fputs(const char *, FILE *), fputc(int, FILE *), putchar(int), puts(const char *);
char *getenv(const char *);
void *malloc(size_t), *calloc(size_t, size_t), *realloc(void *, size_t);
void free(void *);
void exit(int) __attribute__((noreturn));
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strncpy(char *, const char *, size_t);
char *strrchr(const char *, int);
char *strstr(const char *, const char *);

/* ---- signals ---- */
#define SIGILL 4
#define SIGTRAP 5
#define SIGBUS 10
#define SIGSEGV 11
#define SIGKILL 9
#define SIGSTOP 17
#define SA_SIGINFO 0x40
#define SIG_BLOCK 1
#define SIG_UNBLOCK 2
#define SIG_SETMASK 3
#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)
struct sigaction { void (*sa_handler)(int); sigset_t sa_mask; int sa_flags; };
int sigaction(int, const struct sigaction *, struct sigaction *);
int sigprocmask(int, const sigset_t *, sigset_t *);
int sigpending(sigset_t *);
int sigsuspend(const sigset_t *);
#define sigemptyset(s) (*(s) = 0, 0)
#define sigaddset(s, n) (*(s) |= (1u << ((n) - 1)), 0)
#define sigdelset(s, n) (*(s) &= ~(1u << ((n) - 1)), 0)
#define sigismember(s, n) ((*(s) & (1u << ((n) - 1))) != 0)

/* ---- stat / statfs (legacy layouts) ---- */
struct stat {
    dev_t st_dev; ino_t st_ino; mode_t st_mode; nlink_t st_nlink; uid_t st_uid; gid_t st_gid; dev_t st_rdev;
    struct timespec st_atimespec, st_mtimespec, st_ctimespec;
    off_t st_size; blkcnt_t st_blocks; blksize_t st_blksize; uint32_t st_flags; uint32_t st_gen;
    int32_t st_lspare; int64_t st_qspare[2];
};
int stat(const char *, struct stat *), lstat(const char *, struct stat *), fstat(int, struct stat *);
typedef struct { int32_t val[2]; } fsid_t;
struct statfs {
    short f_otype, f_oflags; long f_bsize, f_iosize, f_blocks, f_bfree, f_bavail, f_files, f_ffree;
    fsid_t f_fsid; uid_t f_owner; short f_reserved1, f_type; long f_flags, f_reserved2[2];
    char f_fstypename[15], f_mntonname[90], f_mntfromname[90], f_reserved3; long f_reserved4[4];
};
int statfs(const char *, struct statfs *), fstatfs(int, struct statfs *);
int getmntinfo(struct statfs **, int);
#define MNT_NOWAIT 2

/* ---- dirent (legacy getdirentries format) ---- */
struct dirent { uint32_t d_ino; uint16_t d_reclen; uint8_t d_type; uint8_t d_namlen; char d_name[256]; };
typedef struct tiny_dir DIR;
DIR *fdopendir(int);
struct dirent *readdir(DIR *);
int closedir(DIR *);

/* ---- termios / ioctl ---- */
typedef unsigned long tcflag_t; typedef unsigned char cc_t; typedef unsigned long speed_t;
struct termios { tcflag_t c_iflag, c_oflag, c_cflag, c_lflag; cc_t c_cc[20]; speed_t c_ispeed, c_ospeed; };
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
int tcgetattr(int, struct termios *);
int tcsetattr(int, int, const struct termios *);
struct winsize { unsigned short ws_row, ws_col, ws_xpixel, ws_ypixel; };
#define TIOCGWINSZ 0x40087468u
#define TIOCSWINSZ 0x80087467u
#define FIONREAD 0x4004667fu
#define FIONBIO 0x8004667eu
#define FIOCLEX 0x20006601u
#define FIONCLEX 0x20006602u
#define TIOCSCTTY 0x20007461u
int ioctl(int, unsigned long, ...);

/* ---- mman ---- */
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FIXED 0x10
#define MAP_ANON 0x1000
#define MAP_FAILED ((void *)-1)
void *mmap(void *, size_t, int, int, int, off_t);
int munmap(void *, size_t);

/* ---- resource / wait / select / uio / time ---- */
struct rusage { struct timeval ru_utime, ru_stime; long ru_maxrss, ru_ixrss, ru_idrss, ru_isrss, ru_minflt,
    ru_majflt, ru_nswap, ru_inblock, ru_oublock, ru_msgsnd, ru_msgrcv, ru_nsignals, ru_nvcsw, ru_nivcsw; };
struct rlimit { rlim_t rlim_cur, rlim_max; };
int getrusage(int, struct rusage *);
int getrlimit(int, struct rlimit *), setrlimit(int, const struct rlimit *);
pid_t wait4(pid_t, int *, int, struct rusage *);
typedef struct { int32_t fds_bits[32]; } fd_set;
int select(int, fd_set *, fd_set *, fd_set *, struct timeval *);
struct iovec { void *iov_base; size_t iov_len; };
ssize_t readv(int, const struct iovec *, int), writev(int, const struct iovec *, int);
int gettimeofday(struct timeval *, void *);
int utimes(const char *, const struct timeval *);
int nanosleep(const struct timespec *, struct timespec *);
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 6
int clock_gettime(int, struct timespec *);
int sched_yield(void);

/* ---- sysctl ---- */
#define CTL_MAXNAME 12
#define CTL_KERN 1
#define CTL_HW 6
#define KERN_OSTYPE 1
#define KERN_OSRELEASE 2
#define KERN_OSREV 3
#define KERN_VERSION 4
#define KERN_BOOTTIME 21
#define KERN_USRSTACK 35
int sysctl(int *, unsigned, void *, size_t *, void *, size_t);

/* ---- pwd ---- */
struct passwd { char *pw_name, *pw_passwd; uid_t pw_uid; gid_t pw_gid; time_t pw_change; char *pw_class, *pw_gecos, *pw_dir, *pw_shell; time_t pw_expire; };
struct passwd *getpwuid(uid_t);

/* ---- fenv / math ---- */
#define FE_TONEAREST 0x0000
#define FE_DOWNWARD 0x0400
#define FE_UPWARD 0x0800
#define FE_TOWARDZERO 0x0C00
int fesetround(int);
double trunc(double), nearbyint(double), fma(double, double, double), sqrt(double);

/* ---- setjmp (no signal mask) ---- */
typedef int jmp_buf[8];
int _setjmp(jmp_buf) __attribute__((returns_twice));
void _longjmp(jmp_buf, int) __attribute__((noreturn));

#endif
