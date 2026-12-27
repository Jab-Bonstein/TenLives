/* wifijoin -- join a Wi-Fi network from Terminal on Cheetah x86 (native i386, setuid root):
 *   wifijoin            asks for the network name and password, joins, waits for the connection
 *   wifijoin "Name"     asks only for the password
 * Talks to the Wi-Fi driver through kern.cheetah_airport (sysctl 62) with the same join command the AirPort UI
 * uses (0x40: ssid[34], password[66]), so the password is typed by the person at the Mac. */
#include "wb_sys.h"

struct rq { int cmd, len; unsigned char data[120]; };
struct rs { int ret, len; unsigned char data[120]; };

static int airport(int cmd, const void *in, int inlen, struct rs *out)
{
	struct rq q; int mib[2] = { 1, 62 }; size_t ol = sizeof *out;
	memset(&q, 0, sizeof q); memset(out, 0, sizeof *out);
	q.cmd = cmd; q.len = inlen; if (inlen) memcpy(q.data, in, inlen);
	return sysctl(mib, 2, out, &ol, &q, 8 + inlen);
}

static void say(const char *s) { write(1, s, strlen(s)); }

static int readline_tty(char *buf, int max)
{
	int n = 0; char c;
	while (n < max - 1 && read(0, &c, 1) == 1) { if (c == '\n' || c == '\r') break; buf[n++] = c; }
	buf[n] = 0;
	return n;
}

#define CONF "/private/etc/airport.conf"	/* remembered network: name line, password line (root, 0600) */

static void run_tool(const char *path, char *const argv[])
{
	pid_t p = fork();
	if (p == 0) { char *envp[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", 0 }; execve(path, argv, envp); _exit(127); }
	if (p > 0) wait4(p, 0, 0, 0);
}

static void get_address(void)	/* the Wi-Fi interface up and an address from the router (DHCP) */
{
	char *up[] = { "ifconfig", "en1", "up", 0 };
	char *dhcp[] = { "ipconfig", "set", "en1", "DHCP", 0 };
	run_tool("/sbin/ifconfig", up);
	run_tool("/usr/sbin/ipconfig", dhcp);
}

static void save_network(const char *ssid, const char *pass)
{
	int f = open(CONF ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (f < 0) return;
	write(f, ssid, strlen(ssid)); write(f, "\n", 1); write(f, pass, strlen(pass)); write(f, "\n", 1);
	fsync(f); close(f);
	rename(CONF ".tmp", CONF);
}

static int load_network(char *ssid, char *pass)
{
	char b[120]; int f = open(CONF, O_RDONLY, 0), n, i = 0, k = 0;
	if (f < 0) return -1;
	n = read(f, b, sizeof b - 1); close(f);
	if (n <= 0) return -1;
	b[n] = 0;
	while (i < n && b[i] != '\n' && k < 32) ssid[k++] = b[i++];
	ssid[k] = 0; if (i < n) i++;
	k = 0;
	while (i < n && b[i] != '\n' && k < 64) pass[k++] = b[i++];
	pass[k] = 0;
	memset(b, 0, sizeof b);
	return ssid[0] ? 0 : -1;
}

int main(int argc, char **argv)
{
	char ssid[34], pass[66];
	struct rs r;
	int autojoin = argc > 1 && !strcmp(argv[1], "--auto");
	int setup = argc > 2 && !strcmp(argv[1], "--setup");	/* Setup Assistant: remembered only when it worked, and a quicker answer when not */
	if (setup) { argc--; argv++; }
	memset(ssid, 0, sizeof ssid); memset(pass, 0, sizeof pass);
	if (autojoin) {				/* at boot (AirPort startup item): the remembered network, quietly */
		if (load_network(ssid, pass) < 0) return 0;
	} else {
		if (argc > 1) strncpy(ssid, argv[1], 32);
		else { say("Network name: "); readline_tty(ssid, 33); }
		if (!ssid[0]) { say("no network name\n"); return 1; }
		say("Password (leave empty for an open network): ");
		readline_tty(pass, 65);
	}
	char saved[66];
	memcpy(saved, pass, sizeof saved);
	if (airport(12, "\0\0\0\1", 4, &r) < 0) { say("cannot reach the Wi-Fi driver (run as root / newer kernel needed)\n"); return 1; }
	unsigned char req[100];
	memset(req, 0, sizeof req);
	memcpy(req, ssid, strlen(ssid)); memcpy(req + 34, pass, strlen(pass));
	memset(pass, 0, sizeof pass);
	if (!autojoin && !setup) save_network(ssid, saved);	/* remembered at once (root-only), so "wifijoin --auto" can retry it */
	say("Joining...\n");
	airport(0x40, req, 100, &r);
	memset(req, 0, sizeof req);
	for (int i = 0; i < 40; i++) {	/* (one round of the channels takes 3-4 s, the 2015 Air needs several) the driver already waited up to 30 s; confirm the state */
		airport(18, 0, 0, &r);
		if (r.len >= 4 && r.data[3] == 4 && (!setup || !strncmp((char *)r.data + 6, ssid, 32))) {
			if (setup) save_network(ssid, saved);
			say("Connected to "); say(ssid); say(". Getting an address...\n");
			memset(saved, 0, sizeof saved);
			get_address();
			say("Done: this network is remembered and joined at startup.\n");
			return 0;
		}
		struct timeval tv = { 1, 0 }; select(0, 0, 0, 0, &tv);
	}
	memset(saved, 0, sizeof saved);
	say("Not connected (wrong password, or the network is out of range). It is remembered: wifijoin --auto retries it.\n");
	return 1;
}
