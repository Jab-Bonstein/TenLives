/* Setup Assistant (SetupAssistant.cpatch), Dec 24: the internet pages (EarthLink, modem, iTools: all gone since years) are left out and Apple's own
 * AirPort page, which 10.0 only showed to people who picked "wireless" there, is the one everybody with a Wi-Fi card gets. Continue on that page
 * joins at once: /usr/bin/wifijoin --setup does it (password through a pipe, never in an argument list or a log), remembers the network when it
 * worked and asks for an address. A wrong password is said there and then, and the page stays. */
#define SEL(n) ({ uint32_t a_[1] = { (uint32_t)(uintptr_t)(n) }; rt_guest_call(sel, 1, a_); })
#define MSG(o, s, x, y) ({ uint32_t a_[4] = { (o), (s), (x), (y) }; rt_guest_call(send, 4, a_); })
#define MSG4(o, s, x, y, z, w) ({ uint32_t a_[6] = { (o), (s), (x), (y), (z), (w) }; rt_guest_call(send, 6, a_); })
#define SA_X 200.0f
#define SA_Y 24.0f
static uint32_t sa_str(const char *s) {		/* an own NSString (small, never released) */
    uint32_t mk = find_export("_CFStringCreateWithCString"), a[3] = { 0, (uint32_t)(uintptr_t)s, 0x08000100u };
    return mk ? rt_guest_call(mk, 3, a) : 0;
}
static int sa_text(uint32_t ns, char *b, int max) {
    uint32_t f = find_export("_CFStringGetCString"), a[4] = { ns, (uint32_t)(uintptr_t)b, (uint32_t)max, 0x08000100u };
    b[0] = 0;
    return ns && f && rt_guest_call(f, 4, a) && b[0];
}
/* is there a Wi-Fi card? (the kernel answers the state command only for a real one) */
int rt_sa_wifi(void) {
    struct { int cmd, len; uint8_t d[120]; } q; struct { int ret, len; uint8_t d[120]; } a; int mib[2] = { 1, 62 }; size_t ol = sizeof a;
    memset(&q, 0, sizeof q); memset(&a, 0, sizeof a); q.cmd = 18;
    int r = sysctl(mib, 2, &a, &ol, &q, sizeof q) == 0 && a.ret == 0 && a.len >= 40;
    rt_log("[setup] Wi-Fi page: %s\n", r ? "yes" : "no card");
    return r;
}
static int sa_join(const char *ssid, const char *pass) {	/* starts it; the pid */
    int p[2];
    if (pipe(p) < 0) return -1;
    int pid = fork();
    if (pid == 0) {
        static char *av[] = { "wifijoin", "--setup", 0, 0 }, *ev[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", 0 };
        av[2] = (char *)ssid;
        dup2(p[0], 0); for (int f = 3; f < 64; f++) close(f);
        int n = open("/dev/null", 1, 0); if (n >= 0) { dup2(n, 1); dup2(n, 2); }
        execve("/usr/bin/wifijoin", av, ev);
        _exit(127);
    }
    close(p[0]);
    if (pid > 0) { write(p[1], pass, strlen(pass)); write(p[1], "\n", 1); }
    close(p[1]);
    return pid;
}
/* what the user sees while it joins (up to half a minute): Apple's striped bar and a line of text, the buttons off; 1 = joined */
static int sa_wait(uint32_t send, uint32_t sel, uint32_t self, int pid, const char *ssid) {
    static uint32_t bar, label; static char t[160];
    uint32_t gc = find_export("_objc_getClass"), view = MSG(self, SEL("view"), 0, 0), win = MSG(view, SEL("window"), 0, 0), app = find_export("_NSApp"), mode = find_export("_NSDefaultRunLoopMode");
#define CLS(n) ({ uint32_t a_[1] = { (uint32_t)(uintptr_t)(n) }; gc ? rt_guest_call(gc, 1, a_) : 0; })
    if (!bar) {
        bar = MSG4(MSG(CLS("NSProgressIndicator"), SEL("alloc"), 0, 0), SEL("initWithFrame:"), bitsf(SA_X), bitsf(SA_Y), bitsf(200), bitsf(14));
        MSG(bar, SEL("setIndeterminate:"), 1, 0);
        label = MSG4(MSG(CLS("NSTextField"), SEL("alloc"), 0, 0), SEL("initWithFrame:"), bitsf(SA_X - 2), bitsf(SA_Y + 18), bitsf(320), bitsf(17));
        MSG(label, SEL("setBezeled:"), 0, 0); MSG(label, SEL("setBordered:"), 0, 0); MSG(label, SEL("setDrawsBackground:"), 0, 0); MSG(label, SEL("setEditable:"), 0, 0); MSG(label, SEL("setSelectable:"), 0, 0);
    }
    snprintf(t, sizeof t, "Joining \xE2\x80\x9C%s\xE2\x80\x9D\xE2\x80\xA6", ssid);
    MSG(label, SEL("setStringValue:"), sa_str(t), 0);
    MSG(view, SEL("addSubview:"), bar, 0); MSG(view, SEL("addSubview:"), label, 0);
    MSG(self, SEL("setNextPageButtonEnabled:"), 0, 0); MSG(self, SEL("setPreviousPageButtonEnabled:"), 0, 0);
    MSG(win, SEL("display"), 0, 0);
    uint32_t past = MSG(CLS("NSDate"), SEL("distantPast"), 0, 0), next = SEL("nextEventMatchingMask:untilDate:inMode:dequeue:"), anim = SEL("animate:"), show = SEL("displayIfNeeded"), flush = SEL("flushWindow");
    int st = 0xff00, n = 0, over = pid <= 0;
    while (!over) {
        for (int k = 0; app && mode && k < 20; k++) if (!MSG4(L32(app), next, 0xffffffffu, past, L32(mode), 1)) break;	/* clicks meanwhile count for nothing */
        MSG(bar, anim, 0, 0); MSG(win, show, 0, 0); MSG(win, flush, 0, 0);
        struct timeval tv = { 0, 80000 }; select(0, 0, 0, 0, &tv);
        int r = wait4(pid, &st, 1, 0);
        over = r == pid || (r < 0 && errno == 10 /* ECHILD */);
        if (++n > 1100 && !over) { kill(pid, 9); wait4(pid, &st, 0, 0); st = 0xff00; break; }	/* a minute and a half */
    }
    MSG(bar, SEL("removeFromSuperview"), 0, 0); MSG(label, SEL("removeFromSuperview"), 0, 0);
    MSG(self, SEL("setNextPageButtonEnabled:"), 1, 0); MSG(self, SEL("setPreviousPageButtonEnabled:"), 1, 0);
    MSG(view, SEL("setNeedsDisplay:"), 1, 0); MSG(win, SEL("display"), 0, 0);
    int ok = st == 0;
    rt_log("[setup] joined: %s (status %x, %d turns)\n", ok ? "yes" : "no", st, n);
    return ok;
}
/* Dec 24: 1 = go on without AirPort. The page always has a network selected, so somebody who has none (or does not know the password) needs a way past it. */
static int sa_skip(uint32_t send, uint32_t sel, const char *title, const char *text) {
    uint32_t f = find_export("_NSRunAlertPanel"); (void)send; (void)sel;
    if (!f) return 1;
    uint32_t a[5] = { sa_str(title), sa_str(text), sa_str("Try Again"), sa_str("Skip"), 0 };
    int r = (int32_t)rt_guest_call(f, 5, a);			/* 1 the blue button, 0 the other one */
    rt_log("[setup] Wi-Fi page: %s\n", r == 0 ? "skipped" : "again");
    return r == 0;
}
/* -[MBAssistantPage shouldGoToNextPage] (0x74f8535c), at its first instruction. 1 = answered here (r3). */
int rt_sa_next(void) {
    uint32_t send = find_export("_objc_msgSend"), sel = find_export("_sel_registerName"), cls = find_export("_object_getClassName"), self = C.r[3];
    if (!send || !sel || !self) return 0;
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    char *name = "";
    if (cls) { uint32_t a[1] = { self }; name = (char *)(uintptr_t)rt_guest_call(cls, 1, a); }
    if (strcmp(name, "MBWirelessPickNetwork")) { C = saved; return 0; }
    uint32_t table = L32(self + 52), nets = L32(self + 60), field = L32(self + 12), ok = 1;
    int row = (int32_t)MSG(table, SEL("selectedRow"), 0, 0), count = nets ? (int32_t)MSG(nets, SEL("count"), 0, 0) : 0;
    static char ssid[72], pass[136];
    rt_log("[setup] Continue on the Wi-Fi page: %d networks, row %d\n", count, row);
    if (row >= 0 && row < count) {
        uint32_t net = MSG(nets, SEL("objectAtIndex:"), (uint32_t)row, 0), key = find_export("_kKeyWirelessNetworkName");
        uint32_t nm = key ? MSG(net, SEL("objectForKey:"), L32(key), 0) : 0;
        if (sa_text(nm, ssid, 40)) {
            sa_text(MSG(field, SEL("stringValue"), 0, 0), pass, 70);
            uint32_t rk = find_export("_kKeyWirelessPasswordReqd"); char need[8] = ""; static char t[160];
            if (rk) sa_text(MSG(net, SEL("objectForKey:"), L32(rk), 0), need, 7);
            if (!pass[0] && !strcmp(need, "YES")) {		/* nothing typed: no reason to ask the network */
                snprintf(t, sizeof t, "The AirPort network \xE2\x80\x9C%s\xE2\x80\x9D needs a password.", ssid);
                ok = (uint32_t)sa_skip(send, sel, t, "Type the password of your network, or choose another network. You can also skip this step and set up AirPort later.");
            } else {
                ok = (uint32_t)sa_wait(send, sel, self, sa_join(ssid, pass), ssid);
                memset(pass, 0, sizeof pass);
                snprintf(t, sizeof t, "Could not join the AirPort network \xE2\x80\x9C%s\xE2\x80\x9D.", ssid);
                if (!ok) ok = (uint32_t)sa_skip(send, sel, t, "Make sure that you typed the right password for this network. You can also skip this step and set up AirPort later.");
            }
        }
    }
    C = saved;
    C.r[3] = ok;
    return 1;
}
#undef SEL
#undef MSG
#undef MSG4
#undef CLS
/* ---- the welcome film, Dec 24: /usr/libexec/tenlives-film plays our own copy of it (cheetah/setup/tlfilm.c says why). When something is
 * missing (no film file, a display the kernel does not draw on), Apple's film plays as before. */
#define FILM_DIR "/System/Library/PrivateFrameworks/SetupAssistant.framework/Versions/A/Resources/"
static int sa_film_in = -1, sa_film_pid;
static int sa_ui(int *out, int n, int op) {
    int mib[2] = { 1, 68 }, h[6] = { op, 0, 0, 0, 0, 0 }; size_t ol = n * sizeof(int);
    return sysctl(mib, 2, out, out ? &ol : 0, out ? 0 : h, out ? 0 : sizeof h);
}
/* -[MBIntroController _loadIntroMovie] (0x74f8f5fc), at its first instruction; 1 = the film is up, showing its first picture */
int rt_sa_film(void) {
    static int scr[14 + 5 * 64]; static char lang[300], w[12], h[12]; int p[2], f = open(FILM_DIR "intro.film", 0, 0);
    if (f < 0) return 0;
    close(f);
    if (sa_ui(0, 0, 9) < 0 || sa_ui(scr, 14 + 5 * 64, 0) < 0 || scr[3] < 800 || scr[4] < 600) { rt_log("[setup] no film on this display\n"); return 0; }
    snprintf(lang, sizeof lang, "-");
    {	/* the language Apple's code would use: where the bundle finds intro.mov */
        uint32_t send = find_export("_objc_msgSend"), sel = find_export("_sel_registerName"), gc = find_export("_objc_getClass"), self = C.r[3];
        if (send && sel && gc) {
            cpu_t saved = C; C.r[1] = (C.r[1] - 1024) & ~15u;
            uint32_t a[2] = { self, (uint32_t)(uintptr_t)"class" }, b[1] = { (uint32_t)(uintptr_t)"NSBundle" };
            uint32_t s1[1] = { a[1] }; a[1] = rt_guest_call(sel, 1, s1);
            uint32_t cls = rt_guest_call(send, 2, a), nb = rt_guest_call(gc, 1, b);
            uint32_t s2[1] = { (uint32_t)(uintptr_t)"bundleForClass:" }, c[3] = { nb, rt_guest_call(sel, 1, s2), cls }, bun = rt_guest_call(send, 3, c);
            uint32_t s3[1] = { (uint32_t)(uintptr_t)"pathForResource:ofType:" }, d[4] = { bun, rt_guest_call(sel, 1, s3), sa_str("intro"), sa_str("mov") };
            uint32_t path = rt_guest_call(send, 4, d);
            if (sa_text(path, lang, 280) && strlen(lang) > 4) memcpy(lang + strlen(lang) - 4, ".film", 6); else snprintf(lang, sizeof lang, "-");
            C = saved;
        }
    }
    snprintf(w, sizeof w, "%d", scr[3]); snprintf(h, sizeof h, "%d", scr[4]);
    if (pipe(p) < 0) return 0;
    int pid = fork();
    if (pid == 0) {
        static char *av[] = { "tenlives-film", FILM_DIR "intro.film", lang, w, h, 0 }, *ev[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", 0 };
        dup2(p[0], 0); for (int k = 3; k < 64; k++) close(k);
        execve("/usr/libexec/tenlives-film", av, ev);
        _exit(127);
    }
    close(p[0]);
    if (pid < 0) { close(p[1]); return 0; }
    struct timeval tv = { 0, 250000 }; select(0, 0, 0, 0, &tv);
    int st; if (wait4(pid, &st, 1, 0) == pid) { rt_log("[setup] film player ended early (%x): Apple's film instead\n", st); close(p[1]); return 0; }
    sa_film_in = p[1]; sa_film_pid = pid;
    rt_log("[setup] film player %d, %s\n", pid, lang);
    return 1;
}
/* -[MBIntroController start:] right before its last call, [movieView start:] (0x74f8f914; the controller is in r30): the music has just been
 * started. That call becomes [self performSelector:@selector(hide:) withObject:nil afterDelay:24], what the film's time base did. */
void rt_sa_film_go(void) {
    uint32_t sel = find_export("_sel_registerName");
    if (sa_film_in < 0 || !sel) return;
    int st;
    if (wait4(sa_film_pid, &st, 1, 0) != sa_film_pid) write(sa_film_in, "g", 1);	/* (writing to a player that is gone would end this program) */
    else { close(sa_film_in); sa_film_in = -1; }
    cpu_t saved = C; C.r[1] = (C.r[1] - 1024) & ~15u;
    uint32_t a[1] = { (uint32_t)(uintptr_t)"performSelector:withObject:afterDelay:" }, b[1] = { (uint32_t)(uintptr_t)"hide:" };
    uint32_t perform = rt_guest_call(sel, 1, a), hide = rt_guest_call(sel, 1, b);
    C = saved;
    C.r[3] = C.r[30]; C.r[4] = perform; C.r[5] = hide; C.r[6] = 0; C.f[1].d = 24.0;
}
/* -[MBIntroController hide:], at its last instruction (0x74f8fa54): the first page is on the screen, the film may shrink to the strip on the left */
void rt_sa_film_turn(void) {
    int st;
    if (sa_film_in < 0) return;
    if (wait4(sa_film_pid, &st, 1, 0) != sa_film_pid) write(sa_film_in, "t", 1);
    close(sa_film_in); sa_film_in = -1;
}
