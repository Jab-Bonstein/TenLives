/* rt_home.inc (part of rt_core.c; loginwindow.cpatch, -[Login doLogin], still as root): the home folder of the person who comes in.
 * On some Macs it was not there (Jan 1, 2027): "The folder Home cannot be found", and every program became a folder, because Launch Services
 * keeps its list of programs in there. /usr/libexec/tenlives-home makes it from Apple's own template; what it says is kept in
 * /Library/TenLives/home.log. A folder that was made a moment ago (by the setup assistant) is written to the disk now, not half a minute later. */
void rt_home_folder(uint32_t pw) {		/* struct passwd of the person: +8 uid, +12 gid, +28 home */
    static char u[16], g[16], home[600]; struct stat s; uint32_t dir = pw ? L32(pw + 28) : 0; int st = 0, i, r = 0;
    if (!dir || (int)L32(pw + 8) <= 500) return;
    for (i = 0; i < (int)sizeof home - 1 && (home[i] = (char)L8(dir + i)); i++) ;
    home[i] = 0;
    if (strncmp(home, "/Users/", 7) || !home[7]) return;
    if (!lstat(home, &s)) { struct timeval now; gettimeofday(&now, 0); if (now.tv_sec - s.st_ctimespec.tv_sec < 600) sync(); return; }
    if (errno != ENOENT) { rt_log("[home] the home folder cannot be looked at: errno %d\n", errno); return; }
    snprintf(u, sizeof u, "%u", L32(pw + 8)); snprintf(g, sizeof g, "%u", L32(pw + 12));
    int pid = fork();
    if (pid == 0) {
        static char *av[] = { "sh", "/usr/libexec/tenlives-home", home, u, g, 0 }, *ev[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", 0 };
        for (int f = 0; f < 64; f++) close(f);
        open("/dev/null", 0, 0);
        if (open("/Library/TenLives/home.log", O_WRONLY | O_CREAT | O_APPEND, 0644) < 0) open("/dev/null", 1, 0);
        dup2(1, 2);
        execve("/bin/sh", av, ev);
        _exit(127);
    }
    for (i = 0; pid > 0 && i < 300; i++) {	/* normally a second; never longer than half a minute */
        struct timeval tv = { 0, 100000 };
        if ((r = wait4(pid, &st, 1, 0)) == pid) break;
        if (r < 0 && !lstat(home, &s)) break;	/* somebody else has collected it */
        select(0, 0, 0, 0, &tv);
    }
    rt_log("[home] the home folder was missing: %s (%x)\n", lstat(home, &s) ? "it could not be made" : "made", st);
}
