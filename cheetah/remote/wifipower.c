/* wifipower on|off -- the AirPort power switch from the command line (airport command 12, as the AirPort UI sends it).
 * "ifconfig en1 down" does not reach the radio: the driver goes on joining. */
#include "wb_sys.h"
struct rq { int cmd, len; unsigned char data[120]; };
struct rs { int ret, len; unsigned char data[120]; };
int main(int argc, char **argv)
{
	struct rq q; struct rs r; int mib[2] = { 1, 62 }; size_t ol = sizeof r;
	if (argc != 2 || (strcmp(argv[1], "on") && strcmp(argv[1], "off"))) { write(2, "usage: wifipower on|off\n", 24); return 2; }
	memset(&q, 0, sizeof q); memset(&r, 0, sizeof r);
	q.cmd = 12; q.len = 4; q.data[3] = !strcmp(argv[1], "on");
	if (sysctl(mib, 2, &r, &ol, &q, 12) < 0) { write(2, "wifipower: failed\n", 18); return 1; }
	write(1, argv[1], strlen(argv[1])); write(1, "\n", 1);
	return 0;
}
