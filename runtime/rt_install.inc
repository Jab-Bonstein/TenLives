/* rt_install.inc (part of rt_core.c) */
/* One window and one bar for the whole installation (Installer.cpatch, Dec 24).  Apple's packages are the first part; the second is our
 * package's postflight (tlinstall), about which the Installer shows nothing: its page is only refreshed when a package makes progress.
 * tlinstall writes "PERMILLE SECONDS-LEFT STAGE" to /private/tmp/tl.progress, the postflight makes tl.done at the end. */
#define INST_FIRST 0.3		/* Apple's part of the time: 2 of 6.5 minutes on a hard disk */
static int inst_left;
/* Apple counts from zero for every run: first "Base System", then "Essential System Software" (with BSD and the printer drivers).
 * Each run gets its share of the first part, by the time it takes, and the bar never goes back. */
static struct { int run; double from, top, raw; } inst_p;
static double inst_first(double f) {
    static const double end[] = { 0.11, 0.285, 0.295, INST_FIRST };
    f = f > 1 ? 1 : f > 0 ? f : 0;
    if (f < inst_p.raw - 0.3 && inst_p.run < 3) { inst_p.run++; inst_p.from = inst_p.top; inst_p.raw = 0; }
    if (f > inst_p.raw) inst_p.raw = f;
    f = inst_p.from + (end[inst_p.run] - inst_p.from) * f;
    if (f > inst_p.top) inst_p.top = f;
    return inst_p.top;
}
static double inst_second(void) {	/* 0..1 = how far the second part is; -1 = not running; 2 = finished */
    char b[40]; int fd, n, v[3] = { 0, 0, 0 };
    if (!rt_on_installer()) return -1;
    if ((fd = open("/private/tmp/tl.done", 0, 0)) >= 0) { close(fd); return 2; }
    if ((fd = open("/private/tmp/tl.progress", 0, 0)) < 0) return -1;
    n = (int)read(fd, b, sizeof b - 1); close(fd);
    for (int i = 0, k = 0; i < n && k < 3; i++) { if (b[i] >= '0' && b[i] <= '9') v[k] = v[k] * 10 + (b[i] - '0'); else k++; }
    inst_left = v[1];
    if (v[2] == 9) return 2;
    return v[0] > 1000 ? 1 : v[0] / 1000.0;
}
int rt_inst_second(void) { double p = inst_second(); return p >= 0 && p <= 1; }
/* While the last script runs, Apple's Installer blocks its main thread: it waits for its helper's answer (Distributed Objects).  Only timers
 * registered for that waiting mode run then, and the window has to be told to draw itself. */
static uint32_t inst_send, inst_self, inst_modes; static int inst_draw;
static uint32_t inst_sel(const char *n) { uint32_t f = find_export("_sel_registerName"), a[1] = { (uint32_t)(uintptr_t)n }; return f ? rt_guest_call(f, 1, a) : 0; }
static uint32_t inst_msg(uint32_t to, const char *n, uint32_t x) { uint32_t a[3] = { to, inst_sel(n), x }; return to ? rt_guest_call(inst_send, 3, a) : 0; }
static void inst_again(void) {	/* [self performSelector:@selector(_processProgressChanged:) withObject:nil afterDelay:1.05 inModes:modes]; the page moves its bar once a second at most */
    fpr_t d; uint32_t sel = inst_sel("performSelector:withObject:afterDelay:inModes:"), me = inst_sel("_processProgressChanged:");
    d.d = 1.05; C.f[1] = d;
    uint32_t a[7] = { inst_self, sel, me, 0, (uint32_t)(d.u >> 32), (uint32_t)d.u, inst_modes };
    rt_guest_call(inst_send, 7, a);
}
void rt_inst_begin(uint32_t self) {	/* [Progress activate] */
    if (!rt_on_installer()) return;
    unlink("/private/tmp/tl.done"); unlink("/private/tmp/tl.progress"); unlink("/private/var/tmp/install.log");	/* an earlier try */
    memset(&inst_p, 0, sizeof inst_p);
    cpu_t saved = C; C.r[1] = (C.r[1] - 1024) & ~15u;
    uint32_t gc = find_export("_objc_getClass"), n[1] = { (uint32_t)(uintptr_t)"NSMutableArray" };
    inst_send = find_export("_objc_msgSend"); inst_self = self;
    if (gc && inst_send) {
        if (!inst_modes) {
            inst_modes = inst_msg(inst_msg(rt_guest_call(gc, 1, n), "alloc", 0), "init", 0);
            inst_msg(inst_modes, "addObject:", sa_str("NSDefaultRunLoopMode")); inst_msg(inst_modes, "addObject:", sa_str("NSConnection Seeking Reply"));
            inst_msg(inst_modes, "addObject:", sa_str("NSModalPanelRunLoopMode")); inst_msg(inst_modes, "addObject:", sa_str("NSEventTrackingRunLoopMode"));
        }
        inst_again(); rt_log("[inst] one bar for both parts\n");
    }
    C = saved;
}
void rt_inst_fraction(void) {		/* f1 = Apple's fraction -> fraction of the whole */
    double p;
    if (!rt_on_installer()) return;
    p = inst_second();
    C.f[1].d = p > 1 ? 1 : p >= 0 ? INST_FIRST + (1 - INST_FIRST) * p : inst_first(C.f[1].d);
}
void rt_inst_seconds(void) { if (rt_inst_second() && inst_left > 0) C.f[1].d = inst_left; }	/* f1 = seconds left */
/* [Progress _processProgressChanged:note]: with note = nil it is our own call, once a second, which asks for the next one.
 * 1 = do not refresh: our call outside the second part, when the page belongs to Apple's messages (finished, failed). */
int rt_inst_tick(void) {
    static int said; int on;
    inst_draw = 0;
    if (C.r[5] || !rt_on_installer() || C.r[3] != inst_self) return 0;
    cpu_t saved = C; C.r[1] = (C.r[1] - 1024) & ~15u;
    inst_again(); C = saved;
    on = rt_inst_second(); inst_draw = on;
    if (on != said) { said = on; rt_log("[inst] second part %s\n", on ? "runs" : "is over"); }
    return !on;
}
void rt_inst_drawn(void) {		/* after our refresh: title, status, time and bar draw themselves, as Apple does with the status line only */
    if (!inst_draw) return;
    inst_draw = 0;
    cpu_t saved = C; C.r[1] = (C.r[1] - 1024) & ~15u;
    for (int o = 36; o <= 52; o += o < 44 ? 4 : 8) inst_msg(rt_ld32(inst_self + o), "display", 0);	/* 36 title, 40 status, 44 time, 52 bar */
    C = saved;
}
/* [Progress _handleFailure]: Apple's page only says that there were errors.  The Installer's log window (File menu) now says which: the lines
 * of TenLives' own log about it (tlinstall, bootfiles.sh), or that it was one of Apple's packages. */
static void inst_say(const char *s) { uint32_t f = find_export("_NSLog"), a[2] = { sa_str("%@"), sa_str(s) }; if (f) rt_guest_call(f, 2, a); }
void rt_inst_failed(void) {
    enum { MOST = 1 << 17 }; char *b, l[240]; int fd, n = 0, said = 0;
    if (!rt_on_installer()) return;
    cpu_t saved = C; C.r[1] = (C.r[1] - 1024) & ~15u;
    if ((b = malloc(MOST + 1)) && (fd = open("/private/var/tmp/install.log", 0, 0)) >= 0) { while (n < MOST) { int r = (int)read(fd, b + n, MOST - n); if (r <= 0) break; n += r; } close(fd); }
    if (b) b[n] = 0;
    for (char *p = b, *e; b && *p && said < 6; p = *e ? e + 1 : e) {
        for (e = p; *e && *e != '\n'; e++) ;
        int k = (int)(e - p); if (k > 200) k = 200;
        memcpy(l, p, k); l[k] = 0;
        if (strncmp(l, "PROBLEM: ", 9) && !strstr(l, "could not be") && !strstr(l, "no disk is mounted")) continue;
        if (!said++) inst_say("Why the installation stopped:");
        inst_say(strncmp(l, "PROBLEM: ", 9) ? l : l + 9);
    }
    if (!said) inst_say("Why the installation stopped: one of Apple's own packages could not be installed. The disk may be full or damaged: erase it with Disk Utility and try again.");
    free(b); C = saved;
}
