/* netstat for Cheetah x86 (native i386). Apple's reads the kernel's structures through /dev/kmem, in the byte order and layout of a PowerPC kernel;
 * this one asks through sysctl: net.route, net.inet.{ip,icmp,igmp,tcp,udp}.stats, net.inet.{tcp,udp,raw}.pcblist. Same output as 10.0's.
 *   netstat [-an] | -r [-n] | -i | -s [-p protocol] | -g | -w seconds [-I interface]
 * Offsets: xnu-124 i386 (struct xtcpcb, xinpcb, rt_msghdr, if_msghdr). Build: cheetah/native/build_netstat.sh */
#include "wb_sys.h"
typedef unsigned char u8; typedef unsigned int u32; typedef unsigned short u16;
static char out[16384]; static int on;
static void flush(void) { if (on) write(1, out, on); on = 0; }
static void P(const char *f, ...) { char b[600]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a); if (n >= (int)sizeof b) n = sizeof b - 1; if (on + n > (int)sizeof out) flush(); memcpy(out + on, b, n); on += n; }
static u32 g32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u16 g16(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static int nflag, aflag;

static u8 *grab(int *mib, int n, size_t *len)
{
	for (int t = 0; t < 4; t++) {
		size_t l = 0; if (sysctl(mib, n, 0, &l, 0, 0) < 0) return 0;
		l += l / 4 + 4096; u8 *b = malloc(l); if (!b) return 0;
		if (sysctl(mib, n, b, &l, 0, 0) >= 0) { *len = l; return b; }
		free(b);
	}
	return 0;
}
static u8 *byname(const char *name, size_t *len)
{
	int q[2] = { 0, 3 }, mib[12]; size_t l = sizeof mib;
	if (sysctl(q, 2, mib, &l, (void *)name, strlen(name)) < 0) return 0;
	return grab(mib, l / 4, len);
}

/* ---- names ---- */
static char ifn[64][17]; static int nif;
static void ifnames(const u8 *b, size_t len)
{
	for (size_t o = 0; o + 4 <= len; ) {
		u16 ml = g16(b + o); if (ml < 4) break;
		if (b[o + 3] == 0xe) { const u8 *s = b + o + 112; int ix = g16(b + o + 12), n = s[5]; if (ix > 0 && ix < 64 && n < 16 && (g32(b + o + 4) & 0x10)) { memcpy(ifn[ix], s + 8, n); ifn[ix][n] = 0; if (ix > nif) nif = ix; } }
		o += ml;
	}
}
static const char *service(u16 port, const char *proto, char *t)
{
	static char *f; static int got;
	if (nflag) goto num;
	if (!got) { got = 1; int fd = open("/etc/services", O_RDONLY, 0); if (fd >= 0) { long z = lseek(fd, 0, 2); lseek(fd, 0, 0); f = malloc(z + 1); if (f) { long r = read(fd, f, z); f[r > 0 ? r : 0] = 0; } close(fd); } }
	for (char *p = f; p && *p; ) {
		char *e = strchr(p, '\n'); if (!e) break;
		if (*p != '#') {
			char *q = p; while (q < e && *q != ' ' && *q != '\t') q++;
			int n = q - p; while (q < e && (*q == ' ' || *q == '\t')) q++;
			if (q < e && atoi(q) == port) { while (q < e && *q != '/') q++; if (!strncmp(q + 1, proto, 3) && n > 0 && n < 16) { memcpy(t, p, n); t[n] = 0; return t; } }
		}
		p = e + 1;
	}
num:	snprintf(t, 16, "%u", port); return t;
}
static const char *where(const u8 *ip, const u8 *pt, const char *proto, char *b)
{
	char s[20]; u16 port = pt[0] << 8 | pt[1]; const char *n = port ? service(port, proto, s) : "*";
	if (!g32(ip)) snprintf(b, 64, "*.%s", n);
	else if (!nflag && g32(ip) == 0x0100007f) snprintf(b, 64, "localhost.%s", n);
	else snprintf(b, 64, "%u.%u.%u.%u.%s", ip[0], ip[1], ip[2], ip[3], n);
	return b;
}

/* ---- connections ---- */
static void socks(const char *name, const char *proto, int xlen, int state, int rcv, int snd, int *banner)
{
	static const char *st[] = { "CLOSED", "LISTEN", "SYN_SENT", "SYN_RCVD", "ESTABLISHED", "CLOSE_WAIT", "FIN_WAIT_1", "CLOSING", "LAST_ACK", "FIN_WAIT_2", "TIME_WAIT" };
	size_t len; u8 *b = byname(name, &len); if (!b) return;
	for (size_t o = g32(b); o + 24 < len; ) {
		u32 l = g32(b + o); if (l != (u32)xlen || o + l > len) break;	/* the last one is an xinpgen again */
		const u8 *x = b + o; o += l;
		if (!aflag && !g32(x + 112)) continue;				/* servers only with -a */
		char la[64], fa[64];
		if (!(*banner)++) P("Active Internet connections%s\n%-5.5s %-6.6s %-6.6s  %-22.22s %-22.22s %s\n", aflag ? " (including servers)" : "", "Proto", "Recv-Q", "Send-Q", "Local Address", "Foreign Address", "(state)");
		P("%-5.5s %6u %6u  %-22.22s %-22.22s", proto, g32(x + rcv), g32(x + snd), where(x + 112, x + 22, proto, la), where(x + 96, x + 20, proto, fa));
		if (state) { u32 s = g32(x + state); if (s < 11) P(" %s", st[s]); else P(" %u", s); }
		P("\n");
	}
	free(b);
}

/* ---- routes ---- */
static const char *flags(u32 f)
{
	static const struct { u32 b; char c; } t[] = { {1,'U'},{2,'G'},{4,'H'},{8,'R'},{0x10,'D'},{0x20,'M'},{0x100,'C'},{0x200,'X'},{0x400,'L'},{0x800,'S'},{0x1000,'B'},{0x4000,'2'},{0x8000,'1'},{0x10000,'c'},{0x20000,'W'},{0x40000,'3'},{0x400000,'b'},{0x800000,'m'} };
	static char b[24]; int n = 0; for (unsigned i = 0; i < sizeof t / sizeof *t; i++) if (f & t[i].b) b[n++] = t[i].c; b[n] = 0; return b;
}
static void sa_text(const u8 *s, const u8 *mask, u32 fl, int dest, char *b)
{
	b[0] = 0; if (!s) return;
	if (s[1] == 18) {							/* AF_LINK */
		int nl = s[5], al = s[6], n = 0;
		if (!nl && !al) { snprintf(b, 64, "link#%u", g16(s + 2)); return; }
		if (nl) { n = nl < 16 ? nl : 16; memcpy(b, s + 8, n); b[n] = 0; if (al) b[n++] = ':'; b[n] = 0; }
		for (int i = 0; i < al && n < 50; i++) n += snprintf(b + n, 8, i ? ":%x" : "%x", s[8 + nl + i]);
		return;
	}
	const u8 *a = s + 4; u8 z[4] = { 0, 0, 0, 0 }; for (int i = 0; i < 4 && 4 + i < s[0]; i++) z[i] = a[i]; a = z;
	if (dest && !(fl & 4)) {
		u32 m = 0; if (mask) for (int i = 0; i < 4 && 4 + i < mask[0]; i++) m |= (u32)mask[4 + i] << (24 - 8 * i);
		if (!g32(a) && !m) { strcpy(b, "default"); return; }
		int bits = 0; while (bits < 32 && m & 0x80000000u >> bits) bits++;
		int natural = a[0] < 128 ? 8 : a[0] < 192 ? 16 : a[0] < 224 ? 24 : 4, k = bits <= 8 ? 1 : bits <= 16 ? 2 : bits <= 24 ? 3 : 4, n = 0;
		for (int i = 0; i < k; i++) n += snprintf(b + n, 8, i ? ".%u" : "%u", a[i]);
		if (bits != natural) snprintf(b + n, 8, "/%d", bits);
		return;
	}
	if (!nflag && g32(a) == 0x0100007f) { strcpy(b, "localhost"); return; }
	snprintf(b, 64, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
}
static void routes(void)
{
	int m[6] = { 4, 17, 0, 0, 3, 0 }; size_t len; u8 *b = grab(m, 6, &len); if (b) { ifnames(b, len); free(b); }
	m[3] = 2; m[4] = 1; b = grab(m, 6, &len);
	P("Routing tables\n\nInternet:\n%-18.18s %-18.18s %-6.6s  %6.6s  %6.6s  %6.6s %6s\n", "Destination", "Gateway", "Flags", "Refs", "Use", "Netif", "Expire");
	if (!b) return;
	struct timeval now; gettimeofday(&now, 0);
	for (size_t o = 0; o + 92 <= len; ) {
		const u8 *r = b + o; u16 ml = g16(r); if (ml < 92 || o + ml > len) break; o += ml;
		const u8 *sa[8] = { 0 }; u32 ad = g32(r + 12); size_t q = 92;
		for (int i = 0; i < 8; i++) if (ad & 1u << i) { if (q >= ml) break; sa[i] = r + q; q += r[q] ? (r[q] + 3) & ~3u : 4; }
		u32 f = g32(r + 8); char d[64], g[64], e[16] = "";
		sa_text(sa[0], sa[2], f, 1, d); sa_text(sa[1], 0, f, 0, g);
		int x = (int)g32(r + 48); if (x) snprintf(e, 16, "%d", x - (int)now.tv_sec);
		u16 ix = g16(r + 4); u32 refs = g32(r + 24);				/* rtm_errno: our kernel puts the reference count there */
		P("%-18.18s %-18.18s %-6.6s  %6u  %6u  %6.6s %6s\n", d, g, flags(f), refs, g32(r + 28), ix < 64 ? ifn[ix] : "?", e);
	}
	free(b);
}

/* ---- interfaces ---- */
static void interfaces(void)
{
	int m[6] = { 4, 17, 0, 0, 3, 0 }; size_t len; u8 *b = grab(m, 6, &len); if (!b) return; ifnames(b, len);
	P("%-5.5s %-5.5s %-13.13s %-17.17s %8.8s %5.5s %8.8s %5.5s %5s\n", "Name", "Mtu", "Network", "Address", "Ipkts", "Ierrs", "Opkts", "Oerrs", "Coll");
	const u8 *cur = 0;
	for (size_t o = 0; o + 4 <= len; ) {
		const u8 *r = b + o; u16 ml = g16(r); if (ml < 4) break; o += ml;
		char net[64] = "", ad[64] = "", nm[20]; int ix = g16(r + 12); if (ix >= 64) continue;
		if (r[3] == 0xe) { cur = r; snprintf(net, 64, "<Link#%d>", ix); const u8 *s = r + 112; if (s[6]) { int n = 0; for (int i = 0; i < s[6] && n < 40; i++) n += snprintf(ad + n, 8, i ? ".%x" : "%x", s[8 + s[5] + i]); } }
		else if (r[3] == 0xc) {
			const u8 *sa[8] = { 0 }; u32 a = g32(r + 4); size_t q = 20;
			for (int i = 0; i < 8; i++) if (a & 1u << i) { if (q >= ml) break; sa[i] = r + q; q += r[q] ? (r[q] + 3) & ~3u : 4; }
			if (!sa[5] || sa[5][1] != 2) continue;
			u8 n[16]; memcpy(n, sa[5], 16); for (int i = 0; i < 4; i++) n[4 + i] &= sa[2] && 4 + i < sa[2][0] ? sa[2][4 + i] : 0;
			sa_text(n, sa[2], 0, 1, net); sa_text(sa[5], 0, 4, 0, ad);
		} else continue;
		if (!cur) continue;
		snprintf(nm, 20, "%s%s", ifn[ix], g32(cur + 8) & 1 ? "" : "*");
		P("%-5.5s %-5u %-13.13s %-17.17s %8u %5u %8u %5u %5u\n", nm, g32(cur + 24), net, ad, g32(cur + 36), g32(cur + 40), g32(cur + 44), g32(cur + 48), g32(cur + 52));
	}
	free(b);
}
static void wait_loop(int every, const char *only)
{
	u32 old[7] = { 0 }; int line = 0;
	for (;;) {
		int m[6] = { 4, 17, 0, 0, 3, 0 }; size_t len; u8 *b = grab(m, 6, &len); if (!b) return; ifnames(b, len); u32 t[7] = { 0 };
		for (size_t o = 0; o + 4 <= len; ) { const u8 *r = b + o; u16 ml = g16(r); if (ml < 4) break; o += ml; if (r[3] != 0xe) continue; int ix = g16(r + 12); if (ix >= 64 || (only ? strcmp(only, ifn[ix]) : !strcmp(ifn[ix], "lo0"))) continue;
			static const int at[7] = { 36, 40, 56, 44, 48, 60, 52 }; for (int i = 0; i < 7; i++) t[i] += g32(r + at[i]); }
		free(b);
		if (line % 20 == 0) P("%17s %14s %16s\n%10s %5s %10s %10s %5s %10s %5s\n", "input", only ? only : "(Total)", "output", "packets", "errs", "bytes", "packets", "errs", "bytes", "colls");
		P("%10u %5u %10u %10u %5u %10u %5u\n", t[0] - old[0], t[1] - old[1], t[2] - old[2], t[3] - old[3], t[4] - old[4], t[5] - old[5], t[6] - old[6]);
		flush(); memcpy(old, t, sizeof t); line++;
		struct timeval tv = { every, 0 }; select(0, 0, 0, 0, &tv);
	}
}

/* ---- statistics: word number, text; '#' = plural s, '^' = plural es, '&' = y/ies; "\n" done here; two numbers: the word after '@' is printed at %u */
struct line { short w, w2; const char *t; };
static const struct line L_tcp[] = { {15,-1,"\t%u packet# sent"},{16,17,"\t\t%u data packet# (%v byte!)"},{18,19,"\t\t%u data packet# (%v byte!) retransmitted"},{59,-1,"\t\t%u resend# initiated by MTU discovery"},{20,8,"\t\t%u ack-only packet# (%v delayed)"},{22,-1,"\t\t%u URG only packet#"},{21,-1,"\t\t%u window probe packet#"},{23,-1,"\t\t%u window update packet#"},{24,-1,"\t\t%u control packet#"},
	{25,-1,"\t%u packet# received"},{44,45,"\t\t%u ack# (for %v byte!)"},{42,-1,"\t\t%u duplicate ack#"},{43,-1,"\t\t%u ack# for unsent data"},{26,27,"\t\t%u packet# (%v byte!) received in-sequence"},{32,33,"\t\t%u completely duplicate packet# (%v byte!)"},{47,-1,"\t\t%u old duplicate packet#"},{34,35,"\t\t%u packet# with some dup. data (%v byte! duped)"},{36,37,"\t\t%u out-of-order packet# (%v byte!)"},{38,39,"\t\t%u packet# (%v byte!) of data after window"},{41,-1,"\t\t%u window probe#"},
	{46,-1,"\t\t%u window update packet#"},{40,-1,"\t\t%u packet# received after close"},{28,-1,"\t\t%u discarded for bad checksum#"},{29,-1,"\t\t%u discarded for bad header offset field#"},{31,-1,"\t\t%u discarded because packet too short"},{0,-1,"\t%u connection request#"},{1,-1,"\t%u connection accept#"},{58,-1,"\t%u bad connection attempt#"},{60,-1,"\t%u listen queue overflow#"},{2,-1,"\t%u connection# established (including accepts)"},{5,3,"\t%u connection# closed (including %v drop!)"},
	{4,-1,"\t%u embryonic connection# dropped"},{7,6,"\t%u segment# updated rtt (of %v attempt!)"},{10,-1,"\t%u retransmit timeout#"},{9,-1,"\t\t%u connection# dropped by rexmit timeout"},{11,-1,"\t%u persist timeout#"},{57,-1,"\t\t%u connection# dropped by persist timeout"},{12,-1,"\t%u keepalive timeout#"},{13,-1,"\t\t%u keepalive probe# sent"},{14,-1,"\t\t%u connection# dropped by keepalive"},{48,-1,"\t%u correct ACK header prediction#"},{49,-1,"\t%u correct data packet header prediction#"},{0,0,0} };
static const struct line L_ip[] = { {0,-1,"\t%u total packet# received"},{1,-1,"\t%u bad header checksum#"},{2,-1,"\t%u with size smaller than minimum"},{3,-1,"\t%u with data size < data length"},{25,-1,"\t%u with ip length > max ip packet size"},{4,-1,"\t%u with header length < data size"},{5,-1,"\t%u with data length < header length"},{21,-1,"\t%u with bad options"},{23,-1,"\t%u with incorrect version number"},{6,-1,"\t%u fragment# received"},{7,-1,"\t%u fragment# dropped (dup or out of space)"},{8,-1,"\t%u fragment# dropped after timeout"},{17,-1,"\t%u packet# reassembled ok"},{14,-1,"\t%u packet# for this host"},{13,-1,"\t%u packet# for unknown/unsupported protocol"},
	{9,10,"\t%u packet# forwarded (%v packet! fast forwarded)"},{11,-1,"\t%u packet# not forwardable"},{26,-1,"\t%u packet# received for unknown multicast group"},{12,-1,"\t%u redirect# sent"},{15,-1,"\t%u packet# sent from this host"},{24,-1,"\t%u packet# sent with fabricated ip header"},{16,-1,"\t%u output packet# dropped due to no bufs, etc."},{22,-1,"\t%u output packet# discarded due to no route"},{18,-1,"\t%u output datagram# fragmented"},{19,-1,"\t%u fragment# created"},{20,-1,"\t%u datagram# that can't be fragmented"},{0,0,0} };
static const struct line L_igmp[] = { {0,-1,"\t%u message# received"},{1,-1,"\t%u message# received with too few bytes"},{2,-1,"\t%u message# received with bad checksum"},{3,-1,"\t%u membership quer& received"},{4,-1,"\t%u membership quer& received with invalid field(s)"},{5,-1,"\t%u membership report# received"},{6,-1,"\t%u membership report# received with invalid field(s)"},{7,-1,"\t%u membership report# received for groups to which we belong"},{8,-1,"\t%u membership report# sent"},{0,0,0} };
static u32 *stats(const char *n, size_t *w) { char k[40]; snprintf(k, sizeof k, "net.inet.%s.stats", n); size_t l; u8 *b = byname(k, &l); *w = b ? l / 4 : 0; return (u32 *)b; }
static void line(const char *t, u32 a, u32 c)
{
	char b[200]; int n = 0;
	for (; *t && n < 180; t++) {
		if (t[0] == '%' && t[1] == 'u') { n += snprintf(b + n, 12, "%u", a); t++; } else if (t[0] == '%' && t[1] == 'v') { n += snprintf(b + n, 12, "%u", c); t++; }
		else if (*t == '#') { if (a != 1) b[n++] = 's'; } else if (*t == '!') { if (c != 1) b[n++] = 's'; }
		else if (*t == '&') { if (a != 1) { memcpy(b + n, "ies", 3); n += 3; } else b[n++] = 'y'; } else b[n++] = *t;
	}
	b[n] = 0; P("%s\n", b);
}
static void table(const char *name, const struct line *l)
{
	size_t w; u32 *s = stats(name, &w); if (!s) return; P("%s:\n", name);
	for (; l->t; l++) {
		int i = l->w;
		line(l->t, i < (int)w ? s[i] : 0, l->w2 >= 0 && l->w2 < (int)w ? s[l->w2] : 0);
	}
	free(s);
}
static void udp(void)
{
	size_t w; u32 *s = stats("udp", &w); if (!s || w < 11) return; P("udp:\n"); u32 d = s[0] - (s[1] + s[2] + s[3] + s[4] + s[5] + s[6]);
	line("\t%u datagram# received", s[0], 0); line("\t%u with incomplete header", s[1], 0); line("\t%u with bad data length field", s[3], 0); line("\t%u with bad checksum", s[2], 0); line("\t%u dropped due to no socket", s[4], 0);
	line("\t%u broadcast/multicast datagram# dropped due to no socket", s[5], 0); line("\t%u dropped due to full socket buffers", s[6], 0); line("\t%u not for hashed pcb", s[8], 0); line("\t%u delivered", d, 0); line("\t%u datagram# output", s[9], 0); free(s);
}
static void icmp(void)
{
	static const char *n[19] = { "echo reply", "#1", "#2", "destination unreachable", "source quench", "routing redirect", "#6", "#7", "echo", "router advertisement", "router solicitation", "time exceeded", "parameter problem", "time stamp", "time stamp reply", "information request", "information request reply", "address mask request", "address mask reply" };
	size_t w; u32 *s = stats("icmp", &w); if (!s || w < 48) return; P("icmp:\n");
	line("\t%u call# to icmp_error", s[0], 0); line("\t%u error# not generated 'cuz old message was icmp", s[2], 0);
	int f = 1; for (int i = 0; i < 19; i++) if (s[3 + i]) { if (f) P("\tOutput histogram:\n"); f = 0; P("\t\t%s: %u\n", n[i], s[3 + i]); }
	u32 *r = s + 22; line("\t%u message# with bad code fields", r[0], 0); line("\t%u message# < minimum length", r[1], 0); line("\t%u bad checksum#", r[2], 0); line("\t%u message# with bad length", r[3], 0);
	f = 1; for (int i = 0; i < 19; i++) if (r[5 + i]) { if (f) P("\tInput histogram:\n"); f = 0; P("\t\t%s: %u\n", n[i], r[5 + i]); }
	line("\t%u message response# generated", r[4], 0); free(s);
}

int main(int ac, char **av)
{
	int r = 0, i_ = 0, s = 0, g = 0, w = 0, any = 0; const char *proto = 0, *only = 0;
	for (int k = 1; k < ac; k++) {
		const char *a = av[k]; if (*a != '-') { w = atoi(a); continue; }
		for (a++; *a; a++) switch (*a) {
			case 'a': aflag = 1; break; case 'n': nflag = 1; break; case 'r': r = 1; break; case 'i': i_ = 1; break; case 's': s = 1; break; case 'g': g = 1; break;
			case 'f': case 'p': case 'I': case 'w': { char c = *a; const char *v = a[1] ? a + 1 : k + 1 < ac ? av[++k] : ""; if (c == 'p') proto = v; if (c == 'I') { only = v; i_ = 1; } if (c == 'w') w = atoi(v); a = v + strlen(v) - 1; if (!*v) a = "x"; } break;
			case 'b': case 'd': case 'l': case 't': case 'W': case 'u': break;
			default: write(2, "usage: netstat [-an] [-r] [-i] [-s] [-g] [-p protocol] [-I interface] [-w wait]\n", 80); return 1;
		}
	}
	if (w > 0) wait_loop(w, only);
	if (r && s) { r = 0; }
	if (r) routes(), any = 1;
	if (i_ && !r) interfaces(), any = 1;
	if (g) P("\nIPv4 Virtual Interface Table is empty\n\nIPv4 Multicast Forwarding Table is empty\n\n"), any = 1;
	if (s) {
		any = 1; if (!proto || !strcmp(proto, "tcp")) table("tcp", L_tcp); if (!proto || !strcmp(proto, "udp")) udp(); if (!proto || !strcmp(proto, "ip")) table("ip", L_ip);
		if (!proto || !strcmp(proto, "icmp")) icmp(); if (!proto || !strcmp(proto, "igmp")) table("igmp", L_igmp);
	}
	if (!any) { int b = 0;
		if (!proto || !strcmp(proto, "tcp")) socks("net.inet.tcp.pcblist", "tcp", 492, 228, 432, 456, &b); if (!proto || !strcmp(proto, "udp")) socks("net.inet.udp.pcblist", "udp", 304, 0, 244, 268, &b);
		if (!proto || !strcmp(proto, "raw")) socks("net.inet.raw.pcblist", "icm", 304, 0, 244, 268, &b); }
	flush(); return 0;
}
