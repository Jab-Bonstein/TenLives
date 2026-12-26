/* tenlives-hudart -- give the kernel overlay (volume / brightness pop-up, menu-bar Wi-Fi + battery) the artwork in
 * /Library/TenLives/HUDArt.bin: Mac OS X Lion's own images, which TenLives downloads from Apple onto the user's Mac
 * (tools/lionart/lion_art.py). Without the file the overlay keeps TenLives' own icons. Native i386, run at boot by
 * the LoginWatch startup item, as root.   usage: tenlives-hudart [file] */
#include "wb_sys.h"

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/Library/TenLives/HUDArt.bin";
	int fd = open(path, O_RDONLY, 0);
	if (fd < 0) return 0;					/* no artwork: TenLives' own icons */
	long n = (long)lseek(fd, 0, 2);
	if (n < 16 || n > (2 << 20)) { close(fd); return 1; }
	static char buf[2 << 20];
	lseek(fd, 0, 0);
	long got = 0;
	while (got < n) { long r = (long)read(fd, buf + got, (size_t)(n - got)); if (r <= 0) break; got += r; }
	close(fd);
	if (got != n) return 1;
	int mib[2] = { 1 /* CTL_KERN */, 67 };
	if (sysctl(mib, 2, 0, 0, buf, (size_t)n) < 0) { write(2, "tenlives-hudart: kernel refused the artwork\n", 44); return 1; }
	return 0;
}
