/* tenlives-swap: Cheetah x86's swap files, kept from one start to the next.
 *   tenlives-swap start : use the files that are there; make some when there are none (one; four on a Mac with little memory)
 *   tenlives-swap more  : one more file, when more than half of the space there is has been written to
 *   tenlives-swap list  : what there is
 * /etc/rc used to delete them and make four new ones, tenlives-keep eight more: 960 MB written at every start, which a hard
 * disk needs a minute for, just when the first program opens (Dec 23, 1 TB hard disk). A file that exists with the right size costs nothing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
extern long tiny_mach(long n, ...);
#ifndef O_EXCL
#define O_EXCL 0x800
#endif
#ifndef HW_PHYSMEM
#define HW_PHYSMEM 5
#endif
static void cat(char *p, const char *q) { p += strlen(p); while ((*p++ = *q++)) {} }
static unsigned num(const char *s) { unsigned v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return v; }
#define SIZE 80000000		/* 80 MB is the size known to work */
#define NF 12
static const char *letters = "-BCDEFGHIJKL";
static void name(char *p, int i) { p[0] = 0; cat(p, "/private/var/vm/swap"); if (i) { char c[2] = { letters[i], 0 }; cat(p, c); } cat(p, "file0"); }
static void say(const char *s) { write(1, s, strlen(s)); }
static long size_of(int i) { char p[64]; struct stat st; name(p, i); return lstat(p, &st) == 0 ? (long)st.st_size : -1; }
static int use(int i) { char p[64]; name(p, i); return (int)tiny_mach(-48, p, 0, SIZE, -1); }
static int make(int i)
{
	char p[64]; int fd;
	name(p, i); unlink(p);
	fd = open(p, O_CREAT | O_RDWR | O_EXCL, 0600); if (fd < 0) return -1;
	close(fd);
	return use(i);		/* the kernel makes it SIZE long */
}
int main(int c, char **v)
{
	int i, n = 0, r; char b[160];
	if (c != 2 && c != 3) { say("usage: tenlives-swap start | more PAGEOUTS | list\n"); return 2; }
	if (!strcmp(v[1], "list")) { for (i = 0; i < NF; i++) { long z = size_of(i); if (z >= 0) { name(b, i); say(b); snprintf(b, sizeof b, " %ld\n", z); say(b); } } return 0; }
	if (!strcmp(v[1], "start")) {
		int mib[2] = { CTL_HW, HW_PHYSMEM }; unsigned mem = 0; size_t l = sizeof mem; int want;
		sysctl(mib, 2, &mem, &l, 0, 0);
		want = mem && mem < 900u << 20 ? 4 : 1;
		for (i = 0; i < NF; i++) {
			long z = size_of(i);
			if (z == SIZE) { r = use(i); if (r) { snprintf(b, sizeof b, "swap file %d: error %d\n", i, r); say(b); } else n++; }
		}
		for (i = 0; i < NF && n < want; i++) if (size_of(i) != SIZE) { r = make(i); if (r) { snprintf(b, sizeof b, "new swap file %d: error %d\n", i, r); say(b); break; } n++; }
		return n ? 0 : 1;
	}
	if (!strcmp(v[1], "more") && c == 3) {
		int free_i = -1; unsigned out = num(v[2]);
		for (i = 0; i < NF; i++) { if (size_of(i) == SIZE) n++; else if (free_i < 0) free_i = i; }
		if (free_i < 0) return 0;
		if (n >= 4 && out < (unsigned)n * (SIZE / 4096 / 2)) return 0;	/* four in any case, later ones when they are used */
		r = make(free_i); snprintf(b, sizeof b, "swap file %d of %d: %d\n", n + 1, NF, r); say(b);
		return r ? 1 : 0;
	}
	return 2;
}
