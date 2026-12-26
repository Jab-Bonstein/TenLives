/* dmesg for Cheetah x86 (native): kern.cheetah_msgbuf (sysctl 1.72). Apple's reads the kernel's memory through /dev/kmem in PowerPC layout. */
#include "wb_sys.h"
int main(void)
{
	static char b[131072]; int m[2] = { 1, 72 }; size_t l = sizeof b;
	if (sysctl(m, 2, b, &l, 0, 0) < 0) { write(2, "dmesg: no kernel message buffer\n", 32); return 1; }
	size_t i = 0; for (size_t k = 0; k < l; k++) if (b[k] == '\n') { i = k + 1; break; }	/* the first line may be cut */
	write(1, b + i, l - i); if (l && b[l - 1] != '\n') write(1, "\n", 1);
	return 0;
}
