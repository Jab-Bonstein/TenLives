/* fatput -- replace a file on a FAT32 partition without mounting it (Cheetah has no working msdos mount):
 *   fatput /dev/rdisk0s1 cheetah/mach_kernel /private/tmp/mach_kernel.new
 *   fatput /dev/rdisk0@1048576 cheetah/mach_kernel new   (partition at byte 1048576 of the whole disk: Cheetah
 *                                                          refuses write opens of the FAT partition itself)
 *   fatput -r /dev/rdisk0s1 cheetah/loader.log         (prints a file)
 * Finds the path by its long (or 8.3) names, writes the new contents into the file's cluster chain (taking free
 * clusters when it grows; FAT copies all updated), sets the size. Development tool for the remote rig: the EFI
 * loader reads the kernel from that partition. Native i386 (tinylibc); also builds on the host for tests. */
#include "wb_sys.h"
#ifndef CHEETAH
#include <sys/stat.h>
#endif

static int dev;
static unsigned long long base;	/* "device@offset": the partition starts this many bytes into the device */
static unsigned bps, spc, rsv, nfat, fatsz, rootc, csize;
static unsigned long long part_bytes;

static int rd(unsigned long long off, void *b, unsigned n) { off += base; return lseek(dev, off, 0) < 0 || read(dev, b, n) != (long)n ? -1 : 0; }
static int wr(unsigned long long off, const void *b, unsigned n) { off += base; return lseek(dev, off, 0) < 0 || write(dev, b, n) != (long)n ? -1 : 0; }
static unsigned long long coff(unsigned c) { return ((unsigned long long)rsv + (unsigned long long)nfat * fatsz) * bps + (unsigned long long)(c - 2) * csize; }

static unsigned char fatsec[4096]; static long fatsec_no = -1;
static unsigned fat_get(unsigned c)
{
	unsigned long long o = (unsigned long long)rsv * bps + c * 4ULL;
	long s = (long)(o / bps);
	if (s != fatsec_no) { if (rd((unsigned long long)s * bps, fatsec, bps)) return 0x0fffffff; fatsec_no = s; }
	unsigned i = (unsigned)(o % bps);
	return (fatsec[i] | fatsec[i + 1] << 8 | fatsec[i + 2] << 16 | (unsigned)fatsec[i + 3] << 24) & 0x0fffffff;
}
static int fat_set(unsigned c, unsigned v)
{
	for (unsigned f = 0; f < nfat; f++) {
		unsigned long long o = ((unsigned long long)rsv + (unsigned long long)f * fatsz) * bps + c * 4ULL;
		unsigned long long s = o / bps * bps;
		unsigned char b[4096];
		if (rd(s, b, bps)) return -1;
		unsigned i = (unsigned)(o - s);
		v = (v & 0x0fffffff) | ((b[i + 3] & 0xf0u) << 24);
		b[i] = v; b[i + 1] = v >> 8; b[i + 2] = v >> 16; b[i + 3] = v >> 24;
		if (wr(s, b, bps)) return -1;
	}
	fatsec_no = -1;
	return 0;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int name_eq(const char *a, const char *b, int n)
{
	for (int i = 0; i < n; i++) if (lower(a[i]) != lower(b[i])) return 0;
	return b[n] == 0;
}

/* find a name in the directory whose chain starts at cluster dc: returns the entry's byte offset on the partition */
static long long find(unsigned dc, const char *want, int wl)
{
	static unsigned char buf[65536];
	char lfn[260]; int lfn_ok = 0;
	for (unsigned c = dc; c >= 2 && c < 0x0ffffff8; c = fat_get(c)) {
		if (csize > sizeof buf || rd(coff(c), buf, csize)) return -1;
		for (unsigned e = 0; e < csize; e += 32) {
			unsigned char *d = buf + e;
			if (d[0] == 0) return -1;
			if (d[0] == 0xe5) { lfn_ok = 0; continue; }
			if (d[11] == 0x0f) {			/* long-name piece: sequence n holds chars 13(n-1).. */
				int seq = d[0] & 0x1f;
				static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
				if (d[0] & 0x40) { memset(lfn, 0, sizeof lfn); lfn_ok = 1; }
				for (int k = 0; k < 13 && seq >= 1 && (seq - 1) * 13 + k < 255; k++) {
					int ch = d[at[k]] | d[at[k] + 1] << 8;
					if (ch == 0 || ch == 0xffff) break;
					lfn[(seq - 1) * 13 + k] = ch < 128 ? ch : '?';
				}
				continue;
			}
			char shortn[13]; int n = 0;
			for (int k = 0; k < 8 && d[k] != ' '; k++) shortn[n++] = d[k];
			if (d[8] != ' ') { shortn[n++] = '.'; for (int k = 8; k < 11 && d[k] != ' '; k++) shortn[n++] = d[k]; }
			shortn[n] = 0;
			if ((lfn_ok && name_eq(want, lfn, wl)) || name_eq(want, shortn, wl))
				return (long long)(coff(c) + e);
			lfn_ok = 0;
		}
	}
	return -1;
}

int main(int argc, char **argv)
{
	int show = argc == 4 && !strcmp(argv[1], "-r");		/* fatput -r <raw partition> <path on it>: prints the file */
	if (show) { argv[1] = argv[2]; argv[2] = argv[3]; argv[3] = "/dev/null"; }
	if (argc != 4) { write(2, "usage: fatput <raw partition> <path on it> <new file>\n", 54); return 2; }
	static char devname[256];
	strncpy(devname, argv[1], sizeof devname - 1);
	for (char *q = devname; *q; q++) if (*q == '@') { *q = 0; for (q++; *q >= '0' && *q <= '9'; q++) base = base * 10 + (*q - '0'); break; }
	dev = open(devname, show ? O_RDONLY : O_RDWR, 0);
	int src = open(argv[3], O_RDONLY, 0);
	if (dev < 0 || src < 0) { write(2, "fatput: cannot open\n", 20); return 1; }
	unsigned char bs[512];
	if (rd(0, bs, 512) || bs[510] != 0x55 || bs[511] != 0xaa) { write(2, "fatput: no FAT boot sector\n", 27); return 1; }
	bps = bs[11] | bs[12] << 8; spc = bs[13]; rsv = bs[14] | bs[15] << 8; nfat = bs[16];
	fatsz = bs[36] | bs[37] << 8 | bs[38] << 16 | (unsigned)bs[39] << 24;
	rootc = bs[44] | bs[45] << 8 | bs[46] << 16 | (unsigned)bs[47] << 24;
	unsigned long long tot = bs[19] | bs[20] << 8; if (!tot) tot = bs[32] | bs[33] << 8 | bs[34] << 16 | (unsigned long long)bs[35] << 24;
	part_bytes = tot * bps; csize = bps * spc;
	if (bps != 512 || !spc || !fatsz || !nfat) { write(2, "fatput: not FAT32\n", 18); return 1; }
	unsigned nclus = (unsigned)((tot - rsv - (unsigned long long)nfat * fatsz) / spc) + 2;

	/* walk the path */
	const char *p = argv[2]; unsigned dc = rootc; long long ent = -1;
	while (*p) {
		const char *s = p; while (*p && *p != '/') p++;
		ent = find(dc, s, (int)(p - s));
		if (ent < 0) { write(2, "fatput: path not found\n", 23); return 1; }
		unsigned char d[32]; rd((unsigned long long)ent / 512 * 512, bs, 512); memcpy(d, bs + ent % 512, 32);
		dc = (d[20] | d[21] << 8) << 16 | d[26] | d[27] << 8;
		if (*p == '/') p++;
	}
	if (show) {
		static unsigned char b[65536]; unsigned char d[32]; rd((unsigned long long)ent / 512 * 512, bs, 512); memcpy(d, bs + ent % 512, 32);
		long left = d[28] | d[29] << 8 | d[30] << 16 | (long)d[31] << 24; if (csize > sizeof b) return 1;
		for (unsigned c = dc; left > 0 && c >= 2 && c < 0x0ffffff8; c = fat_get(c)) { if (rd(coff(c), b, csize)) return 1; long k = left < (long)csize ? left : (long)csize; write(1, b, k); left -= k; }
		return 0;
	}
	long size = lseek(src, 0, 2); lseek(src, 0, 0);
	unsigned need = (unsigned)((size + csize - 1) / csize); if (!need) need = 1;

	/* the chain: reuse it, extend with free clusters, free what is left over */
	unsigned c = dc, prev = 0, have = 0;
	static unsigned char buf[65536];
	if (csize > sizeof buf) return 1;
	long done = 0;
	while (have < need) {
		if (c < 2 || c >= 0x0ffffff8) {			/* out of chain: take a free cluster */
			unsigned f;
			for (f = 3; f < nclus && fat_get(f) != 0; f++) ;
			if (f >= nclus) { write(2, "fatput: partition full\n", 23); return 1; }
			if (fat_set(f, 0x0fffffff) || (prev && fat_set(prev, f))) return 1;
			c = f;
		}
		long k = size - done < (long)csize ? size - done : (long)csize;
		memset(buf, 0, csize);
		if (k > 0 && read(src, buf, k) != k) { write(2, "fatput: read error\n", 19); return 1; }
		if (wr(coff(c), buf, csize)) { write(2, "fatput: write error\n", 20); return 1; }
		done += k; have++; prev = c;
		c = fat_get(c);
	}
	unsigned rest = c;
	if (fat_set(prev, 0x0fffffff)) return 1;			/* end of chain here */
	while (rest >= 2 && rest < 0x0ffffff8) { unsigned n = fat_get(rest); fat_set(rest, 0); rest = n; }
	/* size in the directory entry */
	if (rd((unsigned long long)ent / 512 * 512, bs, 512)) return 1;
	unsigned char *d = bs + ent % 512;
	d[28] = size; d[29] = size >> 8; d[30] = size >> 16; d[31] = size >> 24;
	if (wr((unsigned long long)ent / 512 * 512, bs, 512)) return 1;
	fsync(dev); sync();
	char msg[96]; snprintf(msg, sizeof msg, "fatput: %s = %ld bytes, %u clusters\n", argv[2], size, need);
	write(1, msg, strlen(msg));
	return 0;
}
