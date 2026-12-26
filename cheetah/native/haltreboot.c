/* Native /sbin/halt and /sbin/reboot for Cheetah x86 (one binary; what it does follows its name).
 * loginwindow's Shut Down and Restart run these. The translated PPC originals went through the runtime, syslog and
 * lookupd; this does only what matters: stop init respawning, ask every process to quit, flush the disks, then
 * reboot(2), which unmounts and restarts or powers off (kernel: ACPI reset / S5, osfmk/i386/AT386/model_dep.c).
 *   -n  no sync   -q  straight to reboot(2), no process shutdown */
#include "wb_sys.h"
#define RB_HALT 0x08
#define RB_NOSYNC 0x04
#ifndef SIGTERM
#define SIGTERM 15
#endif
#ifndef SIGTSTP
#define SIGTSTP 18
#endif

static void pause_ms(int ms) { struct timeval tv = { ms / 1000, (ms % 1000) * 1000 }; select(0, 0, 0, 0, &tv); }

int main(int argc, char **argv)
{
	const char *n = argv[0], *s = n;
	for (; *s; s++) if (*s == '/') n = s + 1;
	int howto = (n[0] == 'h' || n[0] == 'f') ? RB_HALT : 0, quick = 0;	/* halt, fasthalt */
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-n")) howto |= RB_NOSYNC;
		else if (!strcmp(argv[i], "-q")) quick = 1;
	}
	if (getuid() != 0) { write(2, "must be root\n", 13); return 1; }
	struct sigaction sa;
	memset(&sa, 0, sizeof sa); sa.sa_handler = SIG_IGN;
	for (int sig = 1; sig < 32; sig++) if (sig != SIGKILL && sig != SIGSTOP) sigaction(sig, &sa, 0);
	setsid();
	if (!(howto & RB_NOSYNC)) sync();
	if (!quick) {
		kill(1, SIGTSTP);		/* init: no more respawning */
		kill(-1, SIGTERM);		/* everyone else: quit (we ignore it) */
		pause_ms(2000);
		if (!(howto & RB_NOSYNC)) sync();
		kill(-1, SIGKILL);
		pause_ms(500);
	}
	if (!(howto & RB_NOSYNC)) { sync(); sync(); }
	tiny_sc(55, howto);
	write(2, "reboot failed\n", 14);
	return 1;
}
