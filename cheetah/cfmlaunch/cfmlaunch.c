/* LaunchCFMApp for Cheetah x86. LaunchServices starts every CFM application (Internet Explorer, iTunes, iMovie, ...) through
 * Carbon.framework/Versions/A/Support/LaunchCFMApp. This small program starts the translated one beside it, LaunchCFMApp.ie, with the same
 * arguments and environment. If that cannot be started, the Dock icon only bounces once: the reason goes to /private/var/tmp/cfmlaunch.log.
 * (Until Dec 27 it chose between several translated versions, and after two crashes of Internet Explorer one that installed systems do not have.) */
#include "wb_sys.h"
extern char **environ;
static const char *SUPPORT = "/System/Library/Frameworks/Carbon.framework/Versions/A/Support/";
static void line(char *b, int n, const char *name, const char *app, int err)
{
	snprintf(b, n, "LaunchCFMApp: cannot start %s for %s: error %d\n", name, app, err);
}
int main(int argc, char **argv)
{
	static const char *names[] = { "LaunchCFMApp.ie", "LaunchCFMApp.old" };	/* .old: what an update replaced */
	for (int i = 0; i < 2; i++) {
		char path[200], msg[600];
		snprintf(path, sizeof path, "%s%s", SUPPORT, names[i]);
		execve(path, argv, environ);
		int err = errno;
		line(msg, sizeof msg, names[i], argc > 1 && argv[1] ? argv[1] : "?", err);
		write(2, msg, strlen(msg));
		int fd = open("/private/var/tmp/cfmlaunch.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
		if (fd >= 0) { write(fd, msg, strlen(msg)); close(fd); }
	}
	return 127;
}
