#ifdef RT_SCROLL_READ
/* Dec 22: smooth two-finger scrolling in Carbon apps (included by rt_core.c, after the arrow clicks of Dec 20-21).
 *
 * A gesture starts with one click posted on the scroll bar's arrow, as before. The app answers it with TrackControl (or HandleControlClick) and
 * its scroll action, and that call comes here (rt_over): no mouse is tracked, the bar's thumb follows the fingers instead -- value set, action
 * called with the thumb's part (129), window flushed, up to 60 times a second -- until they have been still for a moment. After they lift, the
 * page glides on. The app sees what it sees when the user drags the thumb.
 *
 * The fingers: kern.cheetah_scroll_fine (sysctl 71, power54): 1/100 mm with times. An older kernel has only whole lines (sysctl 66): they are
 * spread over a few frames. Log: "[scroll] smooth ..." */
#define FINE_N 64
static int scroll_fine(int32_t *b) {			/* {newest, now, x, y, 64 x {seq, kind, dx, dy, ms}}; kind 1 moved, 2 lifted, 3 landed, 4 wheel */
    extern long long tiny_sc(long n, ...); extern int tiny_err;
    int name[2] = { 1 /* CTL_KERN */, 71 }; uint32_t len = 16 + FINE_N * 20;
    tiny_sc(202L, (uint32_t)(uintptr_t)name, 2, (uint32_t)(uintptr_t)b, (uint32_t)(uintptr_t)&len, 0, 0);
    return !tiny_err && len == 16 + FINE_N * 20;
}
static int scroll_is_fine = -1;			/* 1: sysctl 71 is there */
static double sm_now(void) { struct timeval tv; gettimeofday(&tv, 0); return (double)tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0; }
static void sm_nap(double ms) { if (ms < 1) ms = 1; struct timeval tv = { 0, (int)(ms * 1000) }; select(0, 0, 0, 0, &tv); }
#else
static double sm_exp(double x) {			/* e^x for x <= 0 */
    if (x < -20) return 0; double y = 1 + x / 1024; for (int i = 0; i < 10; i++) y *= y; return y;
}
/* finger speed (mm/s) -> pixels per mm: slow movements are exact, fast ones go far */
static double sm_gain(double v) { double g = 5.0 + v * 0.055; return g > 17 ? 17 : g; }
static struct { uint32_t Get, Set, Max, Min, View, Bounds, Owner, WPort, Flush, Invoke, Action, DGet, DSet, GetPort, SetPort; } sm;
static uint32_t sm_call(uint32_t f, uint32_t a, uint32_t b, uint32_t c) { uint32_t v[3] = { a, b, c }; return f ? rt_guest_call(f, 3, v) : 0; }
static int sm_ready(void) {
    static int r = -1; if (r >= 0) return r;
    sm.Get = find_export("_GetControl32BitValue"); sm.Set = find_export("_SetControl32BitValue"); sm.Max = find_export("_GetControl32BitMaximum");
    sm.Min = find_export("_GetControl32BitMinimum"); sm.View = find_export("_GetControlViewSize"); sm.Bounds = find_export("_GetControlBounds");
    sm.Owner = find_export("_GetControlOwner"); sm.WPort = find_export("_GetWindowPort"); sm.Flush = find_export("_QDFlushPortBuffer");
    sm.Invoke = find_export("_InvokeControlActionUPP"); sm.Action = find_export("_GetControlAction");
    sm.DGet = find_export("_GetDataBrowserScrollPosition"); sm.DSet = find_export("_SetDataBrowserScrollPosition"); sm.GetPort = find_export("_GetPort"); sm.SetPort = find_export("_SetPort");
    r = sm.Get && sm.Set && sm.Max && sm.Min && sm.View && sm.Bounds && sm.Invoke && sm.Action && sm.Owner && sm.WPort && sm.Flush; return r;
}
/* In a long page the app gets a moment for itself every 900 pixels (Internet Explorer's page scripts bring in what comes next: webbridge/engine/wb_layout.c,
 * wbF). What was going on is kept here, and rt_scroll_handle posts the next click by itself. */
static struct { uint32_t ctl; double at, rest, vel, mv_t; int gliding, hn; struct { double t, d; } h[24]; } sm_more;
static int sm_again(void) { if (!sm_more.ctl) return 0; double a = sm_now() - sm_more.at; if (a > 700 || a < 0) { sm_more.ctl = 0; return 0; } return a >= 30; }
/* Data Browser lists (Sherlock, Disk Utility, open panels of Carbon apps ...; Dec 23): their scroll bars are no controls, FindControl gives the whole list. They
 * have a scroll position of their own, in pixels, and keep it inside the list by themselves. */
static uint32_t sm_dbp[2];				/* top, left */
static int sm_dbget(uint32_t ctl, int vertical) { if (!sm.DGet || sm_call(sm.DGet, ctl, (uint32_t)(uintptr_t)&sm_dbp[0], (uint32_t)(uintptr_t)&sm_dbp[1])) return -1; return (int)__builtin_bswap32(sm_dbp[vertical ? 0 : 1]); }
static int sm_dbset(uint32_t ctl, int vertical, int v) {	/* returns where it is now */
    if (sm_dbget(ctl, vertical) < 0) return v;
    sm_call(sm.DSet, ctl, vertical ? (uint32_t)v : __builtin_bswap32(sm_dbp[0]), vertical ? __builtin_bswap32(sm_dbp[1]) : (uint32_t)v); return sm_dbget(ctl, vertical);
}
/* the thumb of ctl follows the fingers. C is the app's; the caller saved it. Returns 1 when it scrolled */
#define SM_BROWSER 1u					/* instead of an action: ctl is a Data Browser */
static int sm_run(uint32_t ctl, uint32_t act, int vertical, int from) {	/* from: the last movement that is not part of this gesture */
    static int16_t cr[4]; int db = act == SM_BROWSER;
    int mn = db ? 0 : (int)sm_call(sm.Min, ctl, 0, 0), mx = db ? 100000000 : (int)sm_call(sm.Max, ctl, 0, 0), v0 = db ? sm_dbget(ctl, vertical) : (int)sm_call(sm.Get, ctl, 0, 0), view = db ? 0 : (int)sm_call(sm.View, ctl, 0, 0);
    if (mx <= mn) return 1;
    sm_call(sm.Bounds, ctl, (uint32_t)(uintptr_t)cr, 0);
    int bar = vertical ? (int16_t)__builtin_bswap16(cr[2]) - (int16_t)__builtin_bswap16(cr[0]) : (int16_t)__builtin_bswap16(cr[3]) - (int16_t)__builtin_bswap16(cr[1]);
    double unit = view > 0 && bar > 0 ? (double)bar / view : 16; { int r = (int)(unit + 0.5); if (r < 1) r = 1; if (unit < 1.5 || (unit - r < 0.12 && unit - r > -0.12)) unit = r; } if (db) unit = 1; int page = unit < 6 && !db;	/* pixels to one step of the bar: 1 in a page (2, 3 ... in one of more than 32767 pixels), a line's height in a list */
    uint32_t win = sm_call(sm.Owner, ctl, 0, 0), port = win ? sm_call(sm.WPort, win, 0, 0) : 0;
    static int32_t fb[4 + FINE_N * 5], lb[1 + 32 * 5]; int fine = scroll_is_fine > 0; static int done_to; if (done_to - from > 0 && done_to - from < 100000) from = done_to; scroll_seen = from;	/* what an earlier click has scrolled already is not scrolled again */
    double pos = v0 * unit, lo = mn * unit, hi = mx * unit, want = pos, vel = 0, t0 = sm_now(), last = t0, quiet = t0, cost = 0, worst = 0; int shown = v0, frames = 0, gliding = 0, lifted = 0, over = 0;
    struct { double t, d; } h[24]; int hn = 0;		/* the last movements, for the glide */
    double mv_t = 0; int again = sm_more.ctl && sm_more.ctl == ctl && page, yield = 0; sm_more.ctl = 0;
    if (again) { want = pos + sm_more.rest; vel = sm_more.vel; gliding = sm_more.gliding; mv_t = sm_more.mv_t; hn = sm_more.hn; __builtin_memcpy(h, sm_more.h, sizeof h); if (gliding) { double z = sm_now() - sm_more.at; if (z > 200) z = 200; want += vel * z * 0.5; } }
    for (;;) {
        double now = sm_now(), dt = now - last; last = now; if (dt > 100) dt = 100;
        int moved = 0, landed = 0;
        if (fine && scroll_fine(fb)) {
            for (int s = scroll_seen + 1; s <= fb[0]; s++) {
                const int32_t *e = &fb[4 + 5 * (s & (FINE_N - 1))]; if (e[0] != s) continue;
                int d = vertical ? -e[3] : e[2];	/* fingers up = up; to the right = right */
                if (e[1] == 1) { double ms = mv_t && e[4] > mv_t ? e[4] - mv_t : 8; if (ms > 40) ms = 40; mv_t = e[4]; double mm = d / 100.0, sp = (mm < 0 ? -mm : mm) * 1000 / ms, px = mm * sm_gain(sp);
                    want += px; h[hn++ % 24].t = e[4]; h[(hn - 1) % 24].d = px; moved = 1; lifted = 0; }
                else if (e[1] == 2) lifted = 1;
                else if (e[1] == 3) { landed = 1; hn = 0; mv_t = 0; }
                else if (e[1] == 4) { want += (vertical ? -e[3] : -e[2]) * 48; moved = 1; }
            }
            scroll_seen = fb[0];
        } else if (!fine && scroll_read(lb)) {
            for (int i = 0; i < 32; i++) { const int32_t *e = &lb[1 + 5 * i]; if (e[0] > scroll_seen && e[0] <= lb[0] && lb[0] - e[0] < 32) { want += (vertical ? -e[1] : -e[2]) * 34; moved = 1; } }
            scroll_seen = lb[0];
        }
        rt_scroll_pending = 0;
        if (landed && gliding) { gliding = 0; vel = 0; want = pos; }
        if (moved) { quiet = now; gliding = 0; vel = 0; }
        if (lifted && fine && !gliding) {		/* how fast were they in the last 70 ms? */
            double s = 0, e = 0, b = 1e18; for (int i = 0; i < 24 && i < hn; i++) if (h[i].t > fb[1] - 110) { s += h[i].d; if (h[i].t > e) e = h[i].t; if (h[i].t < b) b = h[i].t; }
            lifted = 0; hn = 0; mv_t = 0; if (e > b + 10) { vel = s / (e - b); if (vel > 6) vel = 6; if (vel < -6) vel = -6; } if (vel > 0.12 || vel < -0.12) gliding = 1; else { vel = 0; over = 1; }	/* pixels per ms */
        }
        if (gliding) { want += vel * dt; vel *= sm_exp(-dt / 325); if (vel < 0.03 && vel > -0.03) { gliding = 0; over = 1; } quiet = now; }
        if (want < lo) { want = lo; if (gliding) over = 1; gliding = 0; } if (want > hi) { want = hi; if (gliding) over = 1; gliding = 0; }
        pos += (want - pos) * (1 - sm_exp(-dt / (fine ? 14.0 : 45.0))); double left = want - pos; if (left < 0.6 && left > -0.6) pos = want;
        int v = (int)(pos / unit + 0.5);
        if (v != shown) {
            if (db) { int w = sm_dbset(ctl, vertical, v); if (w != v) { if (w < v && w >= 0) hi = w; pos = want = v = w; if (gliding) over = 1; gliding = 0; } }	/* the end of the list */
            else sm_call(sm.Set, ctl, (uint32_t)v, 0);
            if (!db && act && act != 0xffffffffu) sm_call(sm.Invoke, ctl, 129 /* kControlIndicatorPart */, act);
            if (port) sm_call(sm.Flush, port, 0, 0);
            shown = v; frames++; double c = sm_now() - now; cost += c; if (c > worst) worst = c;
        }
        if (pos == want && !gliding && (over || now - quiet > (fine ? 160 : 220))) break;
        if (moved) over = 0;
        if (page && hi - lo > 3000 && ((shown - v0) * unit > 1000 || (v0 - shown) * unit > 1000)) { yield = 1; break; }
        if (now - t0 > 60000) break;
        sm_nap(15.5 - (sm_now() - now));
    }
    done_to = scroll_seen;
    if (yield) { sm_more.ctl = ctl; sm_more.at = sm_now(); sm_more.rest = want - pos; sm_more.vel = vel; sm_more.gliding = gliding; sm_more.mv_t = mv_t; sm_more.hn = hn; __builtin_memcpy(sm_more.h, h, sizeof h); }
    static int said; if (said++ < 200) rt_log("[scroll] smooth: %d -> %d in %d frames, %d ms; a frame %d us on average, %d us at worst (step %d/100 px, view %d, %s)\n",
        v0, shown, frames, (int)(sm_now() - t0), frames ? (int)(cost * 1000 / frames) : 0, (int)(worst * 1000), (int)(unit * 100), view, fine ? "fine" : "lines");
    return 1;
}
static int sm_browser(uint32_t win, uint32_t ctl, int vertical) {	/* at a safe place (rt_scroll_handle): 1 = ctl is a Data Browser, scrolled */
    if (!sm_ready() || !sm.DGet || !sm.DSet || sm_dbget(ctl, vertical) < 0) return 0;
    static uint32_t old; uint32_t port = sm_call(sm.WPort, win, 0, 0); if (sm.GetPort) sm_call(sm.GetPort, (uint32_t)(uintptr_t)&old, 0, 0);
    if (port && sm.SetPort) sm_call(sm.SetPort, port, 0, 0);
    sm_run(ctl, SM_BROWSER, vertical, rt_synth_from);
    if (old && sm.SetPort) sm_call(sm.SetPort, __builtin_bswap32(old), 0, 0);
    return 1;
}
/* TrackControl(control, point, action) and HandleControlClick(control, point, modifiers, action) of an app: ours if the click was */
static void (*sm_orig[2])(void);
static int sm_mine(int k) {
    uint32_t ctl = C.r[3]; if (!rt_synth_ctl || !sm_ready() || !rt_synth_take(ctl)) return 0;	/* a real click */
    cpu_t saved = C; uint32_t act = k ? C.r[6] : C.r[5];
    C.r[1] = (C.r[1] - 1024) & ~15u; if (!act || act == 0xffffffffu) act = sm_call(sm.Action, ctl, 0, 0);
    int r = sm_run(ctl, act, rt_synth_vert, rt_synth_from);
    uint32_t lr = saved.lr; C = saved; C.r[3] = r ? 129 : 0; C.ret = lr; return 1;
}
static void h_TrackControl(void) { if (!sm_mine(0)) ENTER(sm_orig[0]); }
static void h_HandleControlClick(void) { if (!sm_mine(1)) ENTER(sm_orig[1]); }
/* The libraries call one another directly, past the table of rt_overs: the machine code of each of the two functions gets a jump to ours at its
 * very start, and its first instructions move to a piece of memory from which the rest is reached (as webbridge/text/ie_text.c does). */
static int sm_modrm(const uint8_t *p) { int m = p[0] >> 6, r = p[0] & 7, n = 1; if (m == 3) return 1; if (r == 4) { if (m == 0 && (p[1] & 7) == 5) n += 4; n++; } if (m == 0 && r == 5) n += 4; return n + (m == 1 ? 1 : m == 2 ? 4 : 0); }
static int sm_ilen(const uint8_t *p) {			/* bytes of an instruction that may be moved; 0: not one of the usual ones */
    int k = 0; while (p[k] == 0x66 || p[k] == 0xf2 || p[k] == 0xf3) k++; uint8_t o = p[k]; int imm = k && p[0] == 0x66 ? 2 : 4;
    if (o >= 0x50 && o <= 0x5f) return k + 1; if (o == 0x90) return k + 1; if (o >= 0xb8 && o <= 0xbf) return k + 1 + imm; if (o >= 0xa0 && o <= 0xa3) return k + 5; if (o == 0x68) return k + 5; if (o == 0x6a) return k + 2;
    if (o < 0x40 && (o & 7) < 4) return k + 1 + sm_modrm(p + k + 1); if (o >= 0x84 && o <= 0x8d && o != 0x8c) return k + 1 + sm_modrm(p + k + 1);
    if (o == 0x80 || o == 0x83 || o == 0xc6 || o == 0xc0 || o == 0xc1) return k + 2 + sm_modrm(p + k + 1); if (o == 0x81 || o == 0xc7) return k + 1 + imm + sm_modrm(p + k + 1);
    if (o == 0x0f) { uint8_t q = p[k + 1]; if ((q >= 0x10 && q <= 0x17) || (q >= 0x28 && q <= 0x2f) || (q >= 0x51 && q <= 0x6f) || q == 0x7e || q == 0x7f || (q >= 0xb6 && q <= 0xb7) || q == 0xbe || q == 0xbf || q == 0xd6 || q == 0xef) return k + 2 + sm_modrm(p + k + 2); if (q >= 0xc8 && q <= 0xcf) return k + 2; }
    return 0;
}
/* The libraries of most programs are one file mapped for everybody (libs.img, rt_host_i386.c), which nobody may write to: this program gets
 * these two pages as its own copy. (Until Dec 23 only Internet Explorer and iTunes, which carry their libraries, scrolled.) */
static int sm_own(uint32_t a, uint32_t n) {
    char h[64]; int fd = open("/System/Library/CheetahX86/libs.img", O_RDONLY, 0); if (fd < 0) return 0; int ok = 0;
    if (read(fd, h, sizeof h) == (long)sizeof h) { uint32_t base, size; __builtin_memcpy(&base, h + 48, 4); __builtin_memcpy(&size, h + 52, 4);
        if (a >= base && a + n <= base + size) ok = mmap((void *)(uintptr_t)a, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED | MAP_PRIVATE, fd, 4096 + (a - base)) == (void *)(uintptr_t)a; }
    close(fd); return ok;
}
static void sm_take(void) {				/* once Carbon is there */
    static const char *const n[2] = { "_TrackControl", "_HandleControlClick" }; static void (*const f[2])(void) = { h_TrackControl, h_HandleControlClick };
    static uint8_t *room; if (!room) { room = mmap(0, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0); if (room == MAP_FAILED) { room = 0; return; } }
    for (int i = 0; i < 2; i++) {
        uint32_t a = find_export(n[i]); uint8_t *p = a ? (uint8_t *)(uintptr_t)lookup_raw(a) : 0, *q = room + i * 64; if (!p) continue;
        int k = 0; while (k < 5) { int l = sm_ilen(p + k); if (!l) break; k += l; }
        if (k < 5) { rt_log("[scroll] %s: %02x %02x %02x %02x %02x %02x: not taken over\n", n[i], p[0], p[1], p[2], p[3], p[4], p[5]); continue; }
        if (mprotect((void *)((uintptr_t)p & ~4095u), 8192, PROT_READ | PROT_WRITE | PROT_EXEC) && !sm_own((uint32_t)(uintptr_t)p & ~4095u, 8192)) { rt_log("[scroll] %s: cannot be changed\n", n[i]); continue; }
        __builtin_memcpy(q, p, (size_t)k); q[k] = 0xe9; *(int32_t *)(q + k + 1) = (int32_t)(p + k - (q + k + 5)); sm_orig[i] = (void (*)(void))(uintptr_t)q;
        p[0] = 0xe9; *(int32_t *)(p + 1) = (int32_t)((uint8_t *)(uintptr_t)f[i] - (p + 5));
    }
}
#endif
