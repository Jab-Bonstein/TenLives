/* tenlives-loginwatch -- restart a stuck login on Cheetah x86 (native i386, started in the background by the
 * LoginWatch startup item, as root).
 *
 * Why (Dec 20 2026, 2011 MacBook Pro, 3 boots out of 10): init starts the WindowServer and loginwindow (/etc/ttys
 * console entry); the WindowServer opens the screen (blue, pointer moves) but loginwindow never logs a line and
 * nothing ever happens. Another boot: loginwindow came up before account lookups answered ("No entry for user 0")
 * and showed the login window instead of logging in automatically. A second try always works.
 *
 * What: waits for loginwindow (kern.cheetah_procs, kernel sysctl 65: the process list), gives it 45 s to write
 * anything to system.log, and if it doesn't -- or it logged "No entry for user 0" and didn't log in -- kills it
 * and the WindowServer; init starts both again. At most 3 restarts per boot. Log: /var/log/loginwatch.log
 *   tenlives-loginwatch -n    only print the process list and what it would do */
#include "wb_sys.h"

static const char *SYSLOG = "/var/log/system.log", *OUT = "/var/log/loginwatch.log";
static int dry;

static void say(const char *a, long n, const char *b)
{
	char buf[300], num[24]; int l = 0, k = 0;
	struct timeval tv; gettimeofday(&tv, 0);
	long s = tv.tv_sec % 86400;
	num[k++] = '0' + (char)(s / 36000); num[k++] = '0' + (char)(s / 3600 % 10); num[k++] = ':';
	num[k++] = '0' + (char)(s / 600 % 6); num[k++] = '0' + (char)(s / 60 % 10); num[k++] = ':';
	num[k++] = '0' + (char)(s / 10 % 6); num[k++] = '0' + (char)(s % 10); num[k++] = ' ';
	memcpy(buf, num, k); l = k;
	for (const char *p = a; *p && l < 200; p++) buf[l++] = *p;
	if (n >= 0) {
		char d[24]; int m = 0; long v = n;
		do d[m++] = (char)('0' + v % 10); while (v /= 10);
		while (m) buf[l++] = d[--m];
	}
	for (const char *p = b; p && *p && l < 290; p++) buf[l++] = *p;
	buf[l++] = '\n';
	int fd = open(OUT, O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd >= 0) { write(fd, buf, l); close(fd); }
	if (dry) write(1, buf, l);
}

static void nap(int sec) { struct timeval tv = { sec, 0 }; select(0, 0, 0, 0, &tv); }

/* the process list from the kernel: "  pid name sN ...: threads" */
static char procs[16384];
static int read_procs(void)
{
	int mib[2] = { 1 /* CTL_KERN */, 65 };
	size_t n = sizeof procs - 1;
	if (sysctl(mib, 2, procs, &n, 0, 0) < 0) return -1;
	procs[n < sizeof procs ? n : sizeof procs - 1] = 0;
	return 0;
}

/* pids whose process name is exactly `name` (names may contain spaces: "Window Manager") */
static int find(const char *name, int *out, int max)
{
	int k = 0, nl = (int)strlen(name);
	for (char *p = procs; *p && k < max; ) {
		char *e = p; while (*e && *e != '\n') e++;
		char *q = p; while (*q == ' ') q++;
		if (*q >= '0' && *q <= '9') {
			int pid = 0; while (*q >= '0' && *q <= '9') pid = pid * 10 + (*q++ - '0');
			if (*q == ' ' && e - (q + 1) > nl + 2 && !memcmp(q + 1, name, nl) && q[1 + nl] == ' ' && q[2 + nl] == 's')
				out[k++] = pid;
		}
		p = *e ? e + 1 : e;
	}
	return k;
}

static long log_size(void)
{
	int fd = open(SYSLOG, O_RDONLY, 0);
	if (fd < 0) return 0;
	long n = (long)lseek(fd, 0, 2 /* SEEK_END */);
	close(fd);
	return n < 0 ? 0 : n;
}

/* does system.log (after `from`) have a "loginwindow[pid]:" line, optionally containing `text`? */
static int logged(long from, int pid, const char *text)
{
	static char buf[65536];
	char tag[32] = "loginwindow[", d[12]; int tl = 12, m = 0, v = pid;
	do d[m++] = (char)('0' + v % 10); while (v /= 10);
	while (m) tag[tl++] = d[--m];
	tag[tl++] = ']'; tag[tl++] = ':'; tag[tl] = 0;
	int fd = open(SYSLOG, O_RDONLY, 0);
	if (fd < 0) return 0;
	int found = 0;
	long off = from;
	for (;;) {
		if ((long)lseek(fd, off, 0 /* SEEK_SET */) != off) break;	/* xnu-124 has no pread (syscall 153 = nosys) */
		long n = (long)read(fd, buf, sizeof buf - 1);
		if (n <= 0) break;
		buf[n] = 0;
		/* only whole lines */
		long end = n; while (end > 0 && buf[end - 1] != '\n') end--;
		if (end == 0) end = n;
		for (char *p = buf; p < buf + end; ) {
			char *e = p; while (e < buf + end && *e != '\n') e++;
			char c = *e; *e = 0;
			char *t = strstr(p, tag);
			if (t && (!text || strstr(t, text))) found = 1;
			*e = c; p = e + 1;
			if (found) break;
		}
		if (found || n < (long)sizeof buf - 1) break;
		off += end;
	}
	close(fd);
	return found;
}

static void restart(int lw, const char *why)
{
	int ws[8], n;
	say("loginwindow ", lw, why);
	if (dry) return;
	read_procs();
	n = find("Window Manager", ws, 8);
	n += find("WindowServer", ws + n, 8 - n);
	for (int i = 0; i < n; i++) { kill(ws[i], 9); say("  stopped WindowServer ", ws[i], 0); }
	kill(lw, 9);
	nap(5);
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "-n")) dry = 1;
	if (dry) { if (read_procs() == 0) write(1, procs, strlen(procs)); else write(1, "no kern.cheetah_procs\n", 22); }
	long from = log_size();
	say("boot: watching login (system.log offset ", from, ")");
	int judged = 0, restarts = 0;
	while (restarts < 3) {
		int lw = 0, pids[8];
		for (int t = 0; t < 240 && !lw; t += 2) {	/* init starts loginwindow when rc is done */
			if (read_procs() < 0) { say("no kern.cheetah_procs (old kernel): nothing to do", -1, 0); return 0; }
			int n = find("loginwindow", pids, 8);
			for (int i = 0; i < n; i++) if (pids[i] != judged) lw = pids[i];
			if (!lw) nap(2);
		}
		if (!lw) { say("no loginwindow after 4 minutes; giving up", -1, 0); return 0; }
		int t = 0;
		while (t < 45 && !logged(from, lw, 0)) { nap(3); t += 3; }
		if (!logged(from, lw, 0)) {
			restart(lw, " wrote nothing for 45 s (stuck at startup): restarting it and the WindowServer");
			judged = lw; restarts++; continue;
		}
		nap(6);
		if (logged(from, lw, "No entry for user 0") && !logged(from, lw, "lastLoggedInDefaultUser")) {
			nap(4);	/* give lookupd a moment before the next try */
			restart(lw, " could not look up accounts (no automatic login): restarting it");
			judged = lw; restarts++; continue;
		}
		say("loginwindow ", lw, " OK");
		return 0;
	}
	say("gave up after 3 restarts", -1, 0);
	return 0;
}
