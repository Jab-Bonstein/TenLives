/* LaunchCFMApp dispatcher (Cheetah x86, Dec 20 2026). LaunchServices starts every CFM application through
 * Carbon.framework/Versions/A/Support/LaunchCFMApp. Two translated LaunchCFMApp builds exist and each works for a
 * different app: the Dec 20 build (LaunchCFMApp.media: iTunes' wait slicing + media keys -- iTunes needs it) and the
 * Dec 19 build (LaunchCFMApp.dec19), with which Internet Explorer starts (the Dec 20 build crashes IE in res_init ->
 * clntudp_bufcreate, a layout-dependent bug not found yet). This picks one by the application path and execs it with
 * the same arguments and environment. Remove once IE runs on the current build. */
#include "wb_sys.h"
extern char **environ;
static const char *SUPPORT_DIR = "/System/Library/Frameworks/Carbon.framework/Versions/A/Support/";
int main(int argc, char **argv)
{
	int ie = 0, itunes = 0;
	for (int i = 1; i < argc; i++) if (argv[i]) { if (strstr(argv[i], "Internet Explorer")) ie = 1; if (strstr(argv[i], "/iTunes")) itunes = 1; }
	char path[200]; size_t n = strlen(SUPPORT_DIR);
	memcpy(path, SUPPORT_DIR, n);
	const char *f = ie ? "LaunchCFMApp.dec19" : "LaunchCFMApp.media";
	if (ie) {	/* Dec 21: IE on the current runtime (LaunchCFMApp.ie: page cache file swaps work) unless it crashed twice
			 * (the runtime appends to /Library/TenLives/ie-crashes on a crash; delete that file to try again) */
		struct stat st; int crashes = 0;
		int fd = open("/Library/TenLives/ie-crashes", O_RDONLY, 0);
		if (fd >= 0) { crashes = (int)lseek(fd, 0, 2); close(fd); }
		memcpy(path + n, "LaunchCFMApp.ie", 16);
		if (crashes < 2 && stat(path, &st) == 0 && st.st_size > 0) f = "LaunchCFMApp.ie";
	}
	if (!ie && !itunes) {	/* Dec 21: every other app on the current build (translates the whole app first: tenlives-translate) */
		struct stat st;
		memcpy(path + n, "LaunchCFMApp.apps", 18);
		if (stat(path, &st) == 0 && st.st_size > 0) f = "LaunchCFMApp.apps";
	}
	memcpy(path + n, f, strlen(f) + 1);
	execve(path, argv, environ);
	write(2, "LaunchCFMApp: cannot start ", 27); write(2, path, strlen(path)); write(2, "\n", 1);
	return 127;
}
