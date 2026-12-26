/* nettime -- set the clock from the internet on Cheetah x86 (native i386, run as root by the NetTime startup item).
 *   nettime            ask time servers (SNTP, UDP 123) and set the clock; retry for up to 10 minutes
 *   nettime -n         ask only: print the time the servers give, change nothing
 *   nettime -1         one round only, no retrying (for scripts)
 * Why: a 2011 MacBook Pro with a dead battery boots believing it is 1 January 2001, which breaks HTTPS dates,
 * file dates and Mail. Setting the time also writes the Mac's hardware clock (xnu-124 bbc_settime, UTC), so
 * it stays right across restarts while the Mac keeps power.
 * Safety: an answer is used only if it is a proper server reply (mode 4, stratum 1-15, our request's
 * timestamp echoed back), lies after this tool was built and before 2038, and a second server agrees within
 * 5 seconds. Nothing is set from a single unverified answer. */
#ifdef CHEETAH
#include "wb_sys.h"
static inline int wb_settimeofday(const struct timeval *tv) { return (int)WB_SC(122, tv, 0); }
#else
#include "wb_sys.h"
#include <netinet/in.h>
static inline int wb_settimeofday(const struct timeval *tv) { return settimeofday(tv, 0); }
#endif

#ifndef BUILD_UNIX
#define BUILD_UNIX 1797400000u		/* overridden by the build script with the build time */
#endif
#define NTP_UNIX 2208988800u		/* seconds from 1900 (NTP) to 1970 (Unix) */

static void say(const char *s) { write(1, s, strlen(s)); }
static void say_num(long long v) { char b[24]; int n = 0; if (v < 0) { say("-"); v = -v; } do b[n++] = (char)('0' + v % 10); while (v /= 10); while (n) write(1, &b[--n], 1); }

static int parse_ipv4(const char *s, uint32_t *out)
{
	uint32_t v = 0; int parts = 0;
	while (*s && parts < 4) {
		uint32_t o = 0; int d = 0;
		while (*s >= '0' && *s <= '9') { o = o * 10 + (uint32_t)(*s++ - '0'); if (++d > 3) return -1; }
		if (!d || o > 255) return -1;
		v = v << 8 | o; parts++;
		if (*s == '.') s++; else if (*s) return -1;
	}
	if (parts != 4) return -1;
	*out = htonl(v);
	return 0;
}

static int wait_readable(int s, int secs)
{
	fd_set r; FD_ZERO(&r); FD_SET(s, &r);
	struct timeval tv = { secs, 0 };
	return select(s + 1, &r, 0, 0, &tv) > 0;
}

/* DNS servers: /etc/resolv.conf (written by DHCP), then the router, then public resolvers */
static int dns_servers(uint32_t *srv, int max)
{
	int n = 0;
	const char *files[] = { "/etc/resolv.conf", "/var/run/resolv.conf" };
	for (int f = 0; f < 2 && !n; f++) {
		int fd = open(files[f], O_RDONLY, 0);
		if (fd < 0) continue;
		char b[2048]; long r = read(fd, b, sizeof b - 1); close(fd);
		if (r <= 0) continue;
		b[r] = 0;
		for (char *l = b; l && *l && n < max; ) {
			char *e = strchr(l, '\n'); if (e) *e = 0;
			while (*l == ' ' || *l == '\t') l++;
			if (!strncmp(l, "nameserver", 10)) {
				char *a = l + 10; while (*a == ' ' || *a == '\t') a++;
				char ip[64]; int k = 0; while (a[k] && a[k] != ' ' && a[k] != '\t' && a[k] != '\r' && k < 63) { ip[k] = a[k]; k++; } ip[k] = 0;
				uint32_t v; if (!parse_ipv4(ip, &v)) srv[n++] = v;
			}
			l = e ? e + 1 : 0;
		}
	}
	const char *extra[] = { "192.168.1.1", "192.168.2.1", "1.1.1.1", "8.8.8.8" };
	for (int i = 0; i < 4 && n < max; i++) {
		uint32_t v; parse_ipv4(extra[i], &v);
		int dup = 0; for (int j = 0; j < n; j++) if (srv[j] == v) dup = 1;
		if (!dup) srv[n++] = v;
	}
	return n;
}

static int skip_name(const uint8_t *m, int len, int o)
{
	while (o < len) {
		uint8_t c = m[o];
		if (c == 0) return o + 1;
		if ((c & 0xC0) == 0xC0) return o + 2;
		o += c + 1;
	}
	return -1;
}

static int resolve(const char *host, uint32_t *addr)
{
	if (!parse_ipv4(host, addr)) return 0;
	uint8_t q[300]; int o = 12;
	struct timeval tv; gettimeofday(&tv, 0);
	uint16_t id = (uint16_t)(tv.tv_usec ^ getpid() * 7919);
	memset(q, 0, 12);
	q[0] = id >> 8; q[1] = id; q[2] = 0x01; q[5] = 1;		/* recursion desired, one question */
	for (const char *s = host; *s; ) {
		const char *d = strchr(s, '.'); size_t l = d ? (size_t)(d - s) : strlen(s);
		if (!l || l > 63 || o + (int)l + 6 > (int)sizeof q) return -1;
		q[o++] = (uint8_t)l; memcpy(q + o, s, l); o += (int)l;
		s += l; if (*s == '.') s++;
	}
	q[o++] = 0; q[o++] = 0; q[o++] = 1; q[o++] = 0; q[o++] = 1;	/* A record, class IN */
	uint32_t srv[8]; int ns = dns_servers(srv, 8);
	for (int i = 0; i < ns; i++) {
		int s = socket(AF_INET, SOCK_DGRAM, 0);
		if (s < 0) return -1;
		struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
		sa.sin_len = sizeof sa;
#endif
		sa.sin_family = AF_INET; sa.sin_port = htons(53); sa.sin_addr.s_addr = srv[i];
		if (sendto(s, q, (size_t)o, 0, (struct sockaddr *)&sa, sizeof sa) < 0) { close(s); continue; }
		uint8_t m[1500]; long r = -1;
		if (wait_readable(s, 2)) r = recvfrom(s, m, sizeof m, 0, 0, 0);
		close(s);
		if (r < 12 || m[0] != q[0] || m[1] != q[1] || (m[3] & 15)) continue;
		int an = m[6] << 8 | m[7], p = skip_name(m, (int)r, 12);
		if (p < 0) continue;
		p += 4;
		for (int k = 0; k < an && p > 0 && p + 10 <= r; k++) {
			p = skip_name(m, (int)r, p);
			if (p < 0 || p + 10 > r) break;
			int type = m[p] << 8 | m[p + 1], rdl = m[p + 8] << 8 | m[p + 9];
			p += 10;
			if (type == 1 && rdl == 4 && p + 4 <= r) { memcpy(addr, m + p, 4); return 0; }
			p += rdl;
		}
	}
	return -1;
}

/* One SNTP exchange. Returns 0 and the server's time (Unix seconds + microseconds), corrected by half the round trip. */
static int sntp(uint32_t addr, uint32_t *sec, uint32_t *usec)
{
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) return -1;
	struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
#ifdef CHEETAH
	sa.sin_len = sizeof sa;
#endif
	sa.sin_family = AF_INET; sa.sin_port = htons(123); sa.sin_addr.s_addr = addr;
	uint8_t q[48], m[128];
	memset(q, 0, sizeof q);
	q[0] = 0x23;						/* leap 0, version 4, mode 3 (client) */
	struct timeval t0, t1; gettimeofday(&t0, 0);
	uint32_t cookie = (uint32_t)(t0.tv_sec ^ t0.tv_usec << 12 ^ getpid() * 2654435761u);
	q[40] = cookie >> 24; q[41] = cookie >> 16; q[42] = cookie >> 8; q[43] = cookie;	/* transmit time: our cookie */
	q[44] = 0x5a; q[45] = 0xa5; q[46] = (uint8_t)t0.tv_usec; q[47] = (uint8_t)(t0.tv_usec >> 8);
	if (sendto(s, q, sizeof q, 0, (struct sockaddr *)&sa, sizeof sa) < 0) { close(s); return -1; }
	long r = -1;
	if (wait_readable(s, 3)) r = recvfrom(s, m, sizeof m, 0, 0, 0);
	gettimeofday(&t1, 0);
	close(s);
	if (r < 48) return -1;
	int mode = m[0] & 7, ver = m[0] >> 3 & 7, leap = m[0] >> 6, stratum = m[1];
	if (mode != 4 || ver < 3 || leap == 3 || stratum < 1 || stratum > 15) return -1;	/* not a usable server reply */
	if (memcmp(m + 24, q + 40, 8)) return -1;			/* origin must echo our request */
	uint32_t ts = (uint32_t)m[40] << 24 | (uint32_t)m[41] << 16 | (uint32_t)m[42] << 8 | m[43];
	uint32_t tf = (uint32_t)m[44] << 24 | (uint32_t)m[45] << 16 | (uint32_t)m[46] << 8 | m[47];
	if (!ts) return -1;
	long long rtt_us = (long long)(t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_usec - t0.tv_usec);
	if (rtt_us < 0 || rtt_us > 4000000) rtt_us = 0;
	unsigned long long us = (unsigned long long)(ts - NTP_UNIX) * 1000000ull + (((unsigned long long)tf * 1000000ull) >> 32) + (unsigned long long)(rtt_us / 2);
	*sec = (uint32_t)(us / 1000000ull); *usec = (uint32_t)(us % 1000000ull);
	return 0;
}

static const char *servers[] = { "time.apple.com", "time.cloudflare.com", "time.google.com", "pool.ntp.org", "162.159.200.1", "216.239.35.0" };
#define NSERVERS (int)(sizeof servers / sizeof *servers)

/* one round: needs two different servers to agree within 5 seconds */
static int round_once(uint32_t *sec, uint32_t *usec, int verbose)
{
	uint32_t got_s[NSERVERS], got_u[NSERVERS]; uint32_t got_a[NSERVERS]; int n = 0;
	for (int i = 0; i < NSERVERS; i++) {
		uint32_t a, s, u;
		if (resolve(servers[i], &a)) { if (verbose) { say("  "); say(servers[i]); say(": no address\n"); } continue; }
		int dup = 0; for (int j = 0; j < n; j++) if (got_a[j] == a) dup = 1;
		if (dup) continue;
		if (sntp(a, &s, &u)) { if (verbose) { say("  "); say(servers[i]); say(": no answer\n"); } continue; }
		if (s < BUILD_UNIX || s > 2145916800u) { if (verbose) { say("  "); say(servers[i]); say(": implausible time, ignored\n"); } continue; }
		if (verbose) { say("  "); say(servers[i]); say(": "); say_num(s); say("\n"); }
		for (int j = 0; j < n; j++) {
			long long d = (long long)s - got_s[j];
			if (d >= -5 && d <= 5) { *sec = s; *usec = u; return 0; }
		}
		got_a[n] = a; got_s[n] = s; got_u[n] = u; n++;
	}
	return -1;
}

static void fmt_date(uint32_t t, char *out)
{
	static const char *mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	uint32_t days = t / 86400, rem = t % 86400; int y = 1970;
	for (;;) { int yd = (y % 4 == 0 && (y % 100 || y % 400 == 0)) ? 366 : 365; if (days < (uint32_t)yd) break; days -= yd; y++; }
	int ml[] = { 31, (y % 4 == 0 && (y % 100 || y % 400 == 0)) ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }, m = 0;
	while (days >= (uint32_t)ml[m]) days -= ml[m++];
	int d = (int)days + 1, h = (int)(rem / 3600), mi = (int)(rem / 60 % 60), s = (int)(rem % 60), k = 0;
	out[k++] = (char)('0' + d / 10); out[k++] = (char)('0' + d % 10); out[k++] = ' ';
	memcpy(out + k, mon[m], 3); k += 3; out[k++] = ' ';
	out[k++] = (char)('0' + y / 1000); out[k++] = (char)('0' + y / 100 % 10); out[k++] = (char)('0' + y / 10 % 10); out[k++] = (char)('0' + y % 10); out[k++] = ' ';
	out[k++] = (char)('0' + h / 10); out[k++] = (char)('0' + h % 10); out[k++] = ':';
	out[k++] = (char)('0' + mi / 10); out[k++] = (char)('0' + mi % 10); out[k++] = ':';
	out[k++] = (char)('0' + s / 10); out[k++] = (char)('0' + s % 10);
	memcpy(out + k, " UTC", 5);
}

int main(int argc, char **argv)
{
	int dry = 0, once = 0;
	for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "-n")) dry = 1; else if (!strcmp(argv[i], "-1")) once = 1; }
	uint32_t sec = 0, usec = 0; int ok = -1;
	for (int attempt = 0; attempt < (once ? 1 : 40); attempt++) {	/* 40 x 15 s = 10 minutes for the network */
		ok = round_once(&sec, &usec, dry || once);
		if (!ok) break;
		struct timeval w = { 15, 0 }; select(0, 0, 0, 0, &w);
	}
	if (ok) { say("nettime: no two time servers agreed; clock not changed\n"); return 1; }
	struct timeval now; gettimeofday(&now, 0);
	long long off = (long long)sec - (long long)(uint32_t)now.tv_sec;
	char d[40]; fmt_date(sec, d);
	if (dry) { say("nettime: servers say "); say(d); say(", this Mac is off by "); say_num(off); say(" s\n"); return 0; }
	struct timeval tv = { (long)sec, (int)usec };
	if (wb_settimeofday(&tv) < 0) { say("nettime: cannot set the clock (run as root)\n"); return 1; }
	say("nettime: clock set to "); say(d); say(" (was off by "); say_num(off); say(" s)\n");
	return 0;
}
