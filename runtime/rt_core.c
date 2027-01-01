/* PantherRecomp runtime core: startup, dispatch, commpage, pseudo-dyld, helpers. */
#include "rt.h"
#include "rt_internal.h"
#include IMAGE_HEADER
#ifndef N_IMG_SEGS		/* the program's own image.h; else runtime/shared/image_ext.h */
#define N_IMG_SEGS (sizeof(IMG_SEGS) / sizeof(IMG_SEGS[0]))
#define N_IMG_IMAGES (sizeof(IMG_IMAGES) / sizeof(IMG_IMAGES[0]))
#define N_IMG_EXPORTS (sizeof(IMG_EXPORTS) / sizeof(IMG_EXPORTS[0]))
#define N_IMG_DYLD_FUNCS (sizeof(IMG_DYLD_FUNCS) / sizeof(IMG_DYLD_FUNCS[0]))
#endif

#ifdef TINYLIBC
#include "tiny_all.h"
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <fenv.h>
#include <math.h>
#include <unistd.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#endif

#ifndef RT_THREADS
cpu_t C;
#endif
int rt_trace;

/* ------------------------------------------------------------------ logging */
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    rt_host_vlog(fmt, ap);
    va_end(ap);
}

static int fn_near(uint32_t a);		/* a translated function starts at most 256 KB before a */
void rt_dump_regs(void) {
    for (int i = 0; i < 32; i += 4)
        rt_log("  r%-2d %08x  r%-2d %08x  r%-2d %08x  r%-2d %08x\n", i, C.r[i], i + 1, C.r[i + 1], i + 2, C.r[i + 2], i + 3, C.r[i + 3]);
    rt_log("  lr %08x ctr %08x cr %08x xer %08x ret %08x\n", C.lr, C.ctr, C.cr, C.xer, C.ret);
    /* guest backtrace: PowerPC frames are chained through 0(r1), the caller's saved LR is at 8(frame) */
    uint32_t sp = C.r[1];
    rt_log("  backtrace:");
    for (int i = 0; i < 40; i++) {
        if (sp < 0x1000 || sp >= 0xc0000000u || (sp & 3)) break;
        uint32_t next = L32(sp);
        if (next <= sp || next - sp > 0x100000) break;
        rt_log(" %08x", L32(next + 8));
        sp = next;
    }
    rt_log("\n");
    /* stale frames below r1 still hold return addresses from deeper calls that already returned or were
     * unwound (e.g. where a C++ exception was thrown): list words that point just after a `bl` in code */
#ifdef RT_TX
    if (1) {
        uint32_t lo_code = 0x1000, hi_code = 0xbfffffffu;
#else
    if (rt_nfuncs) {
        uint32_t lo_code = rt_funcs[0].addr, hi_code = rt_funcs[rt_nfuncs - 1].addr;
#endif
        uint32_t top = C.r[1], bot = top > 0x6000 ? top - 0x6000 : 0x1000;
        static volatile int shown; shown = 0;
        rt_log("  stale return addresses below r1 (deepest first):");
        static jmp_buf pj;
        static volatile uint32_t p;	/* survives the longjmp from a fault */
        for (p = bot & ~3u; p < top && shown < 80; p += 4) {
            static volatile int stage;
            if (_setjmp(pj)) { C.probe_jmp = 0; if (!stage) p = (p | 0xfff) - 3; continue; }	/* unreadable stack: skip the page */
            stage = 0;
            C.probe_jmp = &pj;
            uint32_t v = L32(p);
            if (v < lo_code + 4 || v > hi_code || (v & 3)) continue;
            /* the function containing v-4 must start within 256 KB (keeps the read inside a mapped image) */
            if (!fn_near(v - 4)) continue;
            stage = 1;
            if ((L32(v - 4) & 0xfc000003u) != 0x48000001u) continue;	/* bl */
            C.probe_jmp = 0;
            rt_log(" %08x", v); shown++;
        }
        C.probe_jmp = 0;
        rt_log("\n");
    }
}

/* Finder desktop picture (hooked in through Finder.cpatch): 10.0 renders the picture into an offscreen
 * buffer at its own size and fills the desktop with it as a pattern, so a 1024x768 picture tiles on any
 * larger screen. While rt_desk_pic is set the buffer is made the size of the main screen, and QuickTime is
 * given the centred part of the picture with the screen's shape: one picture, scaled to fill, on any Mac. */
int rt_desk_pic;
static int desk_img_w, desk_img_h, desk_w, desk_h;
static uint32_t find_export(const char *name);
void rt_desk_pic_size(void) {	/* r26 = picture width, r24 = height -> the main screen's size */
    desk_img_w = (int32_t)C.r[26]; desk_img_h = (int32_t)C.r[24];
    if (!desk_w) {
        uint32_t f = find_export("_GetMainDevice");
        if (!f) { rt_log("[desk] no GetMainDevice\n"); return; }
        cpu_t saved = C;
        C.r[1] = (C.r[1] - 1024) & ~15u;
        uint32_t gdh = rt_guest_call(f, 0, 0);
        C = saved;
        if (!gdh || !L32(gdh)) { rt_log("[desk] GetMainDevice -> %08x\n", gdh); return; }
        uint32_t gd = L32(gdh);
        int top = (int16_t)L16(gd + 34), left = (int16_t)L16(gd + 36), bottom = (int16_t)L16(gd + 38), right = (int16_t)L16(gd + 40);
        if (right - left < 320 || bottom - top < 200) { rt_log("[desk] gdRect %d %d %d %d\n", top, left, bottom, right); return; }
        desk_w = right - left; desk_h = bottom - top;
        rt_log("[desk] picture %dx%d, screen %dx%d\n", desk_img_w, desk_img_h, desk_w, desk_h);
    }
    if (desk_img_w > 0 && desk_img_h > 0 && desk_w) { C.r[26] = (uint32_t)desk_w; C.r[24] = (uint32_t)desk_h; }
}
/* the desktop's own call (Finder.cpatch, 0x110f14 from 0x81890 -> 0x111890 at 0x111c2c): r26/r24 = picture size,
 * pt = the screen's centre Point {v, h} (half its gdRect). Fill mode: rt_desk_pic = 2, RectMatrix gets the crop. */
void rt_desk_pic_fill(uint32_t pt) {
    desk_img_w = (int32_t)C.r[26]; desk_img_h = (int32_t)C.r[24];
    desk_w = 2 * (int16_t)L16(pt + 2); desk_h = 2 * (int16_t)L16(pt);
    rt_log("[desk] fill: picture %dx%d, screen %dx%d\n", desk_img_w, desk_img_h, desk_w, desk_h);
    if (desk_img_w > 0 && desk_img_h > 0 && desk_w > 0 && desk_h > 0) rt_desk_pic = 2;
}
void rt_desk_pic_src(uint32_t rect) {	/* source rect for RectMatrix: the picture's centred crop with the screen's aspect */
    if (!desk_w || desk_img_w <= 0 || desk_img_h <= 0) return;
    int64_t w = desk_img_w, h = desk_img_h;
    int t = 0, l = 0, b = (int)h, r = (int)w;
    if (w * desk_h > h * desk_w) { int cw = (int)(h * desk_w / desk_h); l = (int)(w - cw) / 2; r = l + cw; }	/* wider: crop the sides */
    else { int ch = (int)(w * desk_h / desk_w); t = (int)(h - ch) / 2; b = t + ch; }				/* taller: crop top and bottom */
    S16(rect, (uint16_t)t); S16(rect + 2, (uint16_t)l); S16(rect + 4, (uint16_t)b); S16(rect + 6, (uint16_t)r);
}

/* Wi-Fi (Apple80211.framework, WirelessJoinWEP, at its airPortExec(17) call): 10.0 only knew WEP and turns the
 * password into a WEP key before the driver sees it. Unless it is one of the WEP forms ($hex or "text"), send the
 * password as typed with command 0x40 instead; the kernel's AirPort driver then joins WPA2/WPA/WEP as the network
 * needs. Registers at the call: r5 = the 56-byte WEP record (network name at +22), r29 = the password CFString. */
void rt_airport_join_hook(void) {
    static char pw[72];
    static uint8_t rec[100];
    uint32_t f = find_export("_CFStringGetCString");
    if (!f || !C.r[29]) return;
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    uint32_t args[4] = { C.r[29], (uint32_t)(uintptr_t)pw, 66, 0x08000100u /* UTF-8 */ };
    uint32_t ok = rt_guest_call(f, 4, args);
    C = saved;
    if (!ok || pw[0] == '$' || pw[0] == '"') return;
    for (int i = 0; i < 100; i++) rec[i] = 0;
    for (int i = 0; i < 34; i++) rec[i] = *(uint8_t *)(uintptr_t)(C.r[5] + 22 + i);
    for (int i = 0; i < 65 && pw[i]; i++) rec[34 + i] = (uint8_t)pw[i];
    for (int i = 0; i < 72; i++) pw[i] = 0;
    C.r[4] = 0x40; C.r[5] = (uint32_t)(uintptr_t)rec; C.r[6] = 100;
}

/* The Installer started from the TenLives installer drive (Installer.cpatch): Apple's finish page only says "Restart" on a disc that
 * cannot be written; this drive can, so it said "Close" and left the user with a text screen (Dec 24). */
int rt_on_installer(void) {
    static int on = -1;
    if (on < 0) { int fd = open("/System/Installation/CheetahX86/efi-offset", 0, 0); if (fd < 0) fd = open("/System/Installation/CheetahX86/system.tlz", 0, 0); on = fd >= 0; if (fd >= 0) close(fd); }
    return on;
}

/* About This Mac (loginwindow.cpatch): 10.0 picks the processor name from ten built-in @"PowerPC ..." constant
 * strings by CPU subtype. Point all of them at the real CPU, read with CPUID (allowed in user mode), formatted
 * like later Macs: "2.8 GHz Intel Core i5". obj = the first NSConstantString {isa, cstring, length}. */
static char cpu_name[64];
static void cpu_raw(char *raw) {			/* CPUID's brand string (49 bytes) */
#if defined(__i386__) || defined(__x86_64__)
    uint32_t r[12];
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u));
    if (a < 0x80000004u) { memcpy(raw, "Intel", 6); return; }
    for (uint32_t k = 0; k < 3; k++)
        __asm__ volatile("cpuid" : "=a"(r[4*k]), "=b"(r[4*k+1]), "=c"(r[4*k+2]), "=d"(r[4*k+3]) : "a"(0x80000002u + k));
    memcpy(raw, r, 48); raw[48] = 0;
#else	/* host test harness on Apple Silicon: the Mac's own chip name */
    strncpy(raw, rt_host_cpu_name(), 48); raw[48] = 0;
#endif
}
static void cpu_short(char *s);
static void cpu_brand(char *out, int max, int part, int speed) {	/* part: with the part number; speed: only that */
    char raw[49];
    cpu_raw(raw);
    /* drop (R) (TM) "CPU" and the "@ 2.80GHz" tail, collapse spaces */
    char name[49]; int n = 0; const char *ghz = 0;
    for (const char *p = raw; *p; ) {
        if (!strncmp(p, "(R)", 3) || !strncmp(p, "(r)", 3)) { p += 3; continue; }
        if (!strncmp(p, "(TM)", 4) || !strncmp(p, "(tm)", 4)) { p += 4; continue; }
        if (!strncmp(p, " CPU", 4) && (p[4] == ' ' || !p[4])) { p += 4; continue; }
        if (*p == '@') { ghz = p + 1; break; }
        if (*p == ' ' && (n == 0 || name[n - 1] == ' ')) { p++; continue; }
        name[n++] = *p++;
    }
    while (n && name[n - 1] == ' ') n--;
    name[n] = 0;
    if (!part) cpu_short(name);
    double f = 0;	/* "2.80GHz" -> 2.8 */
    if (ghz) {	/* no strtod in tinylibc */
        while (*ghz == ' ') ghz++;
        double sc = 0.1; int frac = 0;
        for (const char *q = ghz; (*q >= '0' && *q <= '9') || *q == '.'; q++) {
            if (*q == '.') frac = 1;
            else if (!frac) f = f * 10 + (*q - '0');
            else { f += (*q - '0') * sc; sc /= 10; }
        }
        if (strstr(ghz, "MHz")) f /= 1000.0;
    }
    if (f > 0.1) {
        int t = (int)(f * 10 + 0.5);	/* one decimal, like "2.8 GHz"; two when it matters ("2.66 GHz") */
        int h = (int)(f * 100 + 0.5);
        if (part) { snprintf(out, max, "%s", name); return; }
        if (h % 10) snprintf(out, max, "%d.%02d GHz %s", h / 100, h % 100, speed ? "" : name);
        else if (!(t % 10)) snprintf(out, max, "%d GHz %s", t / 10, speed ? "" : name);
        else snprintf(out, max, "%d.%d GHz %s", t / 10, t % 10, speed ? "" : name);
        if (speed) out[strlen(out) - 1] = 0;
    } else snprintf(out, max, "%s", speed ? "" : name);
}
#include "rt_about.inc"
#include "rt_setup.inc"
#include "rt_install.inc"
#include "rt_home.inc"
void rt_cpu_name_patch(uint32_t obj, int count) {
    if (!cpu_name[0]) cpu_brand(cpu_name, sizeof cpu_name, 0, 0);
    uint32_t g = (uint32_t)(uintptr_t)cpu_name, len = (uint32_t)strlen(cpu_name);
    for (int i = 0; i < count; i++) { S32(obj + 12 * i + 4, g); S32(obj + 12 * i + 8, len); }
    if (rt_trace) rt_log("[about] processor: %s\n", cpu_name);
}

/* Menu-bar Wi-Fi status (loginwindow.cpatch). 10.0 has no menu extras; loginwindow draws the menu-bar clock
 * (MenuBarClock view: drawRect: 0x171a8, resizeIfNecessary 0x17dfc), both from
 * -[NSCalendarDate descriptionWithCalendarFormat:locale:]. Right after each of those calls (r3 = the clock text)
 * this puts "Wi-Fi ●   " (an interface other than lo0 has an IPv4 address) or "Wi-Fi ○   " in front.
 * The sizing pass gets the same prefix, so the clock view grows to fit. */
static char rt_net_ip[20];				/* the address rt_net_connected found */
static int rt_net_connected(void) {
#ifndef TINYLIBC
    return 0;
#else
    extern long long tiny_sc(long n, ...); extern int tiny_err;
    int fd = (int)tiny_sc(97, 2, 2, 0);			/* socket(AF_INET, SOCK_DGRAM, 0) */
    if (tiny_err || fd < 0) return 0;
    static uint8_t buf[2048]; struct { int32_t len; uint32_t ptr; } ifc = { sizeof buf, (uint32_t)(uintptr_t)buf };
    int up = 0;
    tiny_sc(54, fd, 0xc0086924UL, &ifc);			/* SIOCGIFCONF */
    if (!tiny_err)
        for (int o = 0; o + 32 <= ifc.len; ) {
            const uint8_t *e = buf + o, *sa = e + 16;
            int sl = sa[0] > 16 ? sa[0] : 16;
            if (!up && sa[1] == 2 && memcmp(e, "lo", 2) && (sa[4] | sa[5] | sa[6] | sa[7]) && !(sa[4] == 169 && sa[5] == 254)) {
                up = 1; snprintf(rt_net_ip, sizeof rt_net_ip, "%u.%u.%u.%u", sa[4], sa[5], sa[6], sa[7]); }
            o += 16 + sl;
        }
    tiny_sc(6, fd);
    return up;
#endif
}
/* ppcx badge: "Translating <app> NN%" while an app's PowerPC code is being translated in the background (the
 * translating process writes /private/var/tmp/ppcx/status about once a second, see rt_xlat.c); "<app> translated"
 * for a while after the translation was applied at quit. Empty when there is nothing to say. */
static int ppcx_badge(char *out, size_t cap) {
    out[0] = 0;
#ifdef TINYLIBC
    int fd = open("/private/var/tmp/ppcx/status", 0);
    if (fd < 0) return 0;
    char b[200]; long n = read(fd, b, sizeof b - 1); close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    char *f[6] = {0}; int k = 0; f[k++] = b;
    for (char *p = b; *p && k < 6; p++) if (*p == '\t' || *p == '\n') { *p = 0; f[k++] = p + 1; }
    if (k < 6) return 0;
    long pct = 0, when = 0;
    for (const char *p = f[1]; *p >= '0' && *p <= '9'; p++) pct = pct * 10 + (*p - '0');
    for (const char *p = f[4]; *p >= '0' && *p <= '9'; p++) when = when * 10 + (*p - '0');
    struct timeval tv; gettimeofday(&tv, 0);
    long age = (long)tv.tv_sec - when;
    char app[24]; size_t i = 0;
    for (; f[0][i] && i + 1 < sizeof app; i++) app[i] = f[0][i] == '_' ? ' ' : f[0][i];
    app[i] = 0;
    if (!strncmp(f[5], "translating", 11) && age < 20 && pct < 100)
        snprintf(out, cap, "\xe2\x9f\xb3 Translating %s %ld%%   ", app, pct);	/* ⟳ */
    else if (!strncmp(f[5], "applied", 7) && age < 15)
        snprintf(out, cap, "\xe2\x9c\x93 %s translated   ", app);			/* ✓ */
#else
    (void)cap;
#endif
    return out[0] != 0;
}

/* Dec 19: battery for the menu bar (kern.cheetah_power: present, percent, charging, ac, lid, asleep).
 * "Battery 87%", "Charging 87%", "Charged" (adapter, full), "Battery LOW 8%" at 10% and below. sizing: the widest. */
/* TenLives updates (webbridge/wb_update.c writes /Library/TenLives/update-status): "available ..." / "staged ..." */
static const char *update_text(void) {
    char st[16]; int fd = open("/Library/TenLives/update-status", 0, 0);
    if (fd < 0) return 0;
    int n = (int)read(fd, st, sizeof st - 1); close(fd);
    if (n <= 0) return 0;
    st[n] = 0;
    if (!strncmp(st, "available", 9)) return "Update available   ";
    if (!strncmp(st, "staged", 6)) return "Restart to update   ";
    return 0;
}

static int battery_text(char *out, int sizing) {
    extern long long tiny_sc(long n, ...); extern int tiny_err;
    int name[2] = { 1 /* CTL_KERN */, 64 }, pw[6] = { 0 }; uint32_t len = sizeof pw;
    const char *up = update_text();
    int n = 0;
    if (up) { for (const char *c = up; *c; c++) out[n++] = *c; out[n] = 0; }
    if (1) return n > 0;	/* Dec 20: the battery is an icon now (kernel menu-bar overlay); only the update notice stays text */
    tiny_sc(202L, (uint32_t)(uintptr_t)name, 2, (uint32_t)(uintptr_t)pw, (uint32_t)(uintptr_t)&len, 0, 0);
    if (tiny_err || len != sizeof pw || !pw[0]) return n > 0;
    const char *w, *tail = "%   ";
    int p = pw[1];
    char num[8]; int k = 0;
    if (sizing) { w = "Battery LOW "; p = 100; }
    else if (pw[3] && !pw[2] && p >= 95) { w = "Charged   "; tail = ""; p = -1; }
    else w = pw[2] ? "Charging " : p <= 10 ? "Battery LOW " : "Battery ";
    if (p >= 0) { if (p >= 100) num[k++] = '1'; if (p >= 10) num[k++] = (char)('0' + (p / 10) % 10); num[k++] = (char)('0' + p % 10); }
    num[k] = 0;
    for (const char *c = w; *c; c++) out[n++] = *c;
    for (const char *c = num; *c; c++) out[n++] = *c;
    for (const char *c = tail; *c; c++) out[n++] = *c;
    out[n] = 0;
    return 1;
}

/* loginwindow.cpatch, the end of -[ApplicationManager launchFinder:]. It starts the Finder, waits 2 s, then starts the Dock. A Finder that was not
 * ready by then came second, the Dock was the front program, and the desktop had no menu bar until somebody clicked on it (Dec 23). obj: the
 * ApplicationManager, which keeps the Finder's process number at +72. */
void rt_front_finder(uint32_t obj) {
    uint32_t get = find_export("_CPSGetFrontProcess"), set = find_export("_CPSSetFrontProcess");
    uint32_t hi = obj ? L32(obj + 72) : 0, lo = obj ? L32(obj + 76) : 0;
    if (!get || !set || !(hi | lo)) return;
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    uint32_t psn = C.r[1] + 512;
    int good = 0, sets = 0, i;
    for (i = 0; i < 24 && good < 2; i++) {		/* at most 6 s, normally a quarter of a second */
        uint32_t a[1] = { psn };
        S32(psn, 0); S32(psn + 4, 0);
        uint32_t e = rt_guest_call(get, 1, a);
        if (!e && L32(psn) == hi && L32(psn + 4) == lo) good++;
        else {
            good = 0; sets++;
            S32(psn, hi); S32(psn + 4, lo);
            rt_guest_call(set, 1, a);
        }
        if (good < 2) { struct timeval tv = { 0, 250000 }; select(0, 0, 0, 0, &tv); }
    }
    C = saved;
    rt_log("[front] Finder in front: %s after %d checks, asked %d times\n", good >= 2 ? "yes" : "NO", i, sets);
    /* handleEvent: starts the menu-bar clock when it hears that the Finder is in front; with the Dock in between it never did, and the clock in the
     * menu bar was TenLives' own (tenlives-menus), which knows nothing of the settings in Date & Time */
    if (good >= 2 && L8(obj + 104) == 1) { S8(obj + 104, 0); rt_app_msg(obj, "launchClock"); rt_log("[front] the clock is started\n"); }
}

void rt_clock_wifi_prefix(int slot) {
    static uint32_t made[4], pre[2], badge_str, bat_str[2];
    static char badge_last[96], bat_last[2][64];
    uint32_t s = C.r[3];
    if (!s || slot < 0 || slot > 3) return;
    uint32_t mk = find_export("_CFStringCreateWithCString"), cp = find_export("_CFStringCreateMutableCopy"),
             ins = find_export("_CFStringInsert"), rel = find_export("_CFRelease");
    if (!mk || !cp || !ins || !rel) return;
    int on = slot >= 2 ? 1 : rt_net_connected();		/* sizing: the wider of the two */
    char badge[96];
    int has_badge = ppcx_badge(badge, sizeof badge);
    char bat[64];
    int has_bat = battery_text(bat, slot >= 2);
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    if (!pre[on]) {
        static const char txt[2][24] = { "Wi-Fi \xe2\x97\x8b   ", "Wi-Fi \xe2\x97\x8f   " };	/* ○ / ● */
        uint32_t a[3] = { 0, (uint32_t)(uintptr_t)txt[on], 0x08000100u };
        pre[on] = rt_guest_call(mk, 3, a);
    }
    if (has_badge && strcmp(badge, badge_last)) {		/* a new badge text: make its CFString once */
        uint32_t a[3] = { 0, (uint32_t)(uintptr_t)badge, 0x08000100u };
        uint32_t t = rt_guest_call(mk, 3, a);
        if (t) { if (badge_str) { uint32_t b[1] = { badge_str }; rt_guest_call(rel, 1, b); } badge_str = t; __builtin_memcpy(badge_last, badge, sizeof badge_last); }
    }
    int bk = slot >= 2;						/* sizing and drawing keep their own string */
    if (has_bat && strcmp(bat, bat_last[bk])) {			/* battery text changed: a new CFString */
        uint32_t a[3] = { 0, (uint32_t)(uintptr_t)bat, 0x08000100u };
        uint32_t t = rt_guest_call(mk, 3, a);
        if (t) { if (bat_str[bk]) { uint32_t b[1] = { bat_str[bk] }; rt_guest_call(rel, 1, b); } bat_str[bk] = t; __builtin_memcpy(bat_last[bk], bat, sizeof bat_last[bk]); }
    }
    uint32_t r = 0;
    if (pre[on] && ((has_badge && badge_str) || (has_bat && bat_str[bk]))) {	/* Dec 20: Wi-Fi is an icon now: text only for notices */
        uint32_t a[3] = { 0, 0, s }; r = rt_guest_call(cp, 3, a);
        if (r) { uint32_t b[3] = { r, 0, pre[on] }; (void)b; }
        if (r && has_badge && badge_str) { uint32_t b[3] = { r, 0, badge_str }; rt_guest_call(ins, 3, b); }
        if (r && has_bat && bat_str[bk]) { uint32_t b[3] = { r, 0, bat_str[bk] }; rt_guest_call(ins, 3, b); }
    }
    if (r && made[slot]) { uint32_t a[1] = { made[slot] }; rt_guest_call(rel, 1, a); }	/* last draw's copy */
    if (r) made[slot] = r;
    C = saved;
    if (r) C.r[3] = r;
}

/* Network pane, AirPort tab (System Preferences.cpatch, Network.preference at 0x60c00000): right after
 * -[AirportSection readSettings] gets the AirPort ID (macAddress, r3), append the connection state:
 * "00:1b:..  —  Connected (192.168.1.20)" / "—  Not connected". */
/* for .cpatch lines while something is being looked into: n guest words in the runtime's log */
void rt_dump_words(uint32_t at, int n) {
    rt_log("[dump] %08x:", at);
    for (int i = 0; i < n; i++) rt_log(" %x", L32(at + 4 * i));
    rt_log("\n");
}
/* configd.cpatch, Apple80211Monitor's _airportConfigChangedCallback (Dec 23): when the Network pane saves it can renumber the services, so one
 * change says "the AirPort settings moved from service 1 to service 0" as one new key and one missing key. Apple's code takes the last
 * one it looks at; if that is the missing key it switches the radio off. A missing key no longer counts when another key of the same change
 * had settings. step 0 = start of a change, 1 = a key had settings, 2 = before the old settings are dropped, 3 = after that. */
void rt_airport_change(int step, uint32_t status, uint32_t at) {
    static uint32_t got, kept;
    if (step == 0) got = kept = 0;
    else if (step == 1) got = 1;
    else if (step == 2) { if (status && got && L32(at)) { kept = L32(at); S32(at, 0); rt_log("[airport] settings moved, not removed\n"); } }
    else if (kept) { S32(at, kept); kept = 0; }
}
/* System Preferences.cpatch, Startup Disk pane (Dec 23): it only looks at disks with Apple's partition map ("Apple_partition_scheme"), so
 * on an Intel Mac's MBR or GUID disk it threw an exception and its list stayed empty. The name it is about to compare is changed in place. */
void rt_pdisk_name(uint32_t at) {
    char *n = (char *)HP(at);
    if (!strcmp(n, "FDisk_partition_scheme") || !strcmp(n, "GUID_partition_scheme")) memcpy(n, "Apple_partition_scheme", 23);
}
/* Disk Utility.cpatch, DiskManager's _DiskPartition_setFormat(partition, type): a disk or partition whose contents 10.0 does not know (GUID map, APFS, exFAT,
 * a disk erased by the unpatched version) has the type "" or a foreign name. Its Type menu then stayed empty, and Partition with the scheme "Current" wrote
 * the placeholder "Apple_XXX" and formatted nothing (2015 MacBook Air, Dec 24). Such a partition starts as Mac OS Extended, as with "1 Partition". */
void rt_du_format(void) {
    static const char *const foreign[] = { "", "Unknown", "Apple_XXX", "Apple_APFS", "Apple_CoreStorage", "Apple_RAID", "Apple_UNIX_SVR2",
        "ISO", "UDF", "CD-DA" };	/* known, but 10.0 cannot create them (no FSFormatExecutable) */
    for (unsigned i = 0; C.r[4] && i < sizeof foreign / sizeof *foreign; i++)
        if (!strcmp((char *)HP(C.r[4]), foreign[i])) { rt_log("[disk] type \"%s\" -> Mac OS Extended\n", foreign[i]); C.r[4] = (uint32_t)(uintptr_t)"HFS+"; return; }
}
/* the AirPort card = the en interface with the highest number (the Ethernet port, where a Mac has one, comes first): its address as text, and whether it has an IP address */
static int rt_airport_info(char *mac, int n, int *up) {
    *up = 0; mac[0] = 0;
#ifdef TINYLIBC
    extern long long tiny_sc(long n, ...); extern int tiny_err;
    int fd = (int)tiny_sc(97, 2, 2, 0), best = -1;		/* socket(AF_INET, SOCK_DGRAM, 0) */
    if (tiny_err || fd < 0) return 0;
    static uint8_t buf[2048]; struct { int32_t len; uint32_t ptr; } ifc = { sizeof buf, (uint32_t)(uintptr_t)buf };
    tiny_sc(54, fd, 0xc0086924UL, &ifc);			/* SIOCGIFCONF */
    if (!tiny_err)
        for (int o = 0; o + 32 <= ifc.len; ) {
            const uint8_t *e = buf + o, *sa = e + 16;
            int sl = sa[0] > 16 ? sa[0] : 16, u = e[2] - '0';
            if (e[0] == 'e' && e[1] == 'n' && u >= 0 && u <= 9 && !e[3]) {
                if (sa[1] == 18 && u > best && sa[6] == 6) {	/* sockaddr_dl: name length at 5, address length at 6, data at 8 */
                    const uint8_t *m = sa + 8 + sa[5]; best = u; *up = 0;
                    snprintf(mac, n, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
                } else if (sa[1] == 2 && u == best && (sa[4] | sa[5] | sa[6] | sa[7]) && !(sa[4] == 169 && sa[5] == 254)) *up = 1;
            }
            o += 16 + sl;
        }
    tiny_sc(6, fd);
#endif
    return mac[0] != 0;
}
void rt_netpane_status(void) {
    uint32_t mk = find_export("_CFStringCreateWithCString"), send = find_export("_objc_msgSend"), sel = find_export("_sel_registerName"), field = L32(C.r[29] + 20);
    static char txt[64], mac[24], ssz[] = "setFrameSize:";
    int up;
    if (!mk || !rt_airport_info(mac, sizeof mac, &up)) return;	/* Apple's own text then */
    snprintf(txt, sizeof txt, "%s (%s)", mac, up ? "connected" : "not connected");
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    if (field && send && sel) {					/* the field is as wide as the bare address: 300 x 17 */
        uint32_t q[1] = { (uint32_t)(uintptr_t)ssz }, b[4] = { field, rt_guest_call(sel, 1, q), 0x43960000u, 0x41880000u };
        rt_guest_call(send, 4, b);
    }
    uint32_t a[3] = { 0, (uint32_t)(uintptr_t)txt, 0x08000100u }, t = rt_guest_call(mk, 3, a);
    C = saved;
    if (t) C.r[3] = t;						/* one small string per pane refresh: not released */
}

/* diagnostics: called at the entry of a guest __throw (patched into a translation by hand): who threw */
void rt_throw_note(void) {
    static int n;
    if (n++ >= 40) return;
    rt_log("[throw] #%d from lr %08x r3 %08x:", n, C.lr, C.r[3]);
    uint32_t sp = C.r[1];
    for (int i = 0; i < 24; i++) {
        if (sp < 0x1000 || sp >= 0xc0000000u || (sp & 3)) break;
        uint32_t next = L32(sp);
        if (next <= sp || next - sp > 0x100000) break;
        rt_log(" %08x", L32(next + 8));
        sp = next;
    }
    rt_log("\n");
}

__attribute__((noreturn)) void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    extern const char *rt_exec_path;
    rt_log("\n[cheetah-rt] %s: FATAL: ", rt_exec_path);
    rt_host_vlog(fmt, ap);
    va_end(ap);
    rt_log("\n");
    rt_dump_regs();
    rt_host_exit(134);
}

/* ------------------------------------------------------------------ dispatch */
/* Code written by tools/recomp/native keeps the CPU state's address (+ 128) in ebp and uses every other register as it likes; C code that runs it
 * goes in through here. (Code made by clang, and by the translator on the Mac itself, may be entered this way too.) */
#ifdef RT_TX
void tx_enter(void (*fn)(void));
__asm__(".text\n.globl _tx_enter\n.p2align 4\n_tx_enter:\n push %ebp\n push %ebx\n push %esi\n push %edi\n mov 20(%esp), %eax\n mov %esp, %ebp\n and $-0x80000, %ebp\n sub $-128, %ebp\n"
        " sub $12, %esp\n call *%eax\n add $12, %esp\n pop %edi\n pop %esi\n pop %ebx\n pop %ebp\n ret\n");
#define ENTER(fn) tx_enter(fn)
#else
#define ENTER(fn) (fn)()
#endif
static struct { uint32_t a; void (*fn)(void); } rt_overs[48]; static int rt_nover;	/* functions the add-on took over (rt_addon.h) */
static void (*fn_in(const struct rt_fn *f, unsigned n, uint32_t addr))(void) {
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        uint32_t a = f[mid].addr;
        if (a == addr) return f[mid].fn;
        if (a < addr) lo = mid + 1; else hi = mid;
    }
    return 0;
}
#ifdef RT_TX		/* the program's own functions, then the library the address belongs to */
static const struct rt_fnlib *fn_lib(uint32_t addr) { unsigned lo = 0, hi = rt_prog.nlibs; while (lo < hi) { unsigned m = (lo + hi) / 2; if (rt_prog.libs[m].lo <= addr) lo = m + 1; else hi = m; } return lo ? &rt_prog.libs[lo - 1] : 0; }
static void (*lookup_raw(uint32_t addr))(void) {
    void (*fn)(void) = fn_in(rt_prog.funcs, rt_prog.nfuncs, addr); if (fn) return fn;
    const struct rt_fnlib *l = fn_lib(addr); return l && addr < l->hi ? fn_in(l->fn, l->n, addr) : 0;
}
#else
static void (*lookup_raw(uint32_t addr))(void) { return fn_in(rt_funcs, rt_nfuncs, addr); }
#endif
static int fn_near_in(const struct rt_fn *f, unsigned n, uint32_t a) {
    unsigned lo = 0, hi = n; while (lo < hi) { unsigned mid = (lo + hi) / 2; if (f[mid].addr <= a) lo = mid + 1; else hi = mid; }
    return lo && a - f[lo - 1].addr <= 0x40000;
}
static int fn_near(uint32_t a) {
#ifdef RT_TX
    const struct rt_fnlib *l = fn_lib(a); return fn_near_in(rt_prog.funcs, rt_prog.nfuncs, a) || (l && fn_near_in(l->fn, l->n, a));
#else
    return fn_near_in(rt_funcs, rt_nfuncs, a);
#endif
}
static uint32_t fn_native(uint32_t at) {		/* the function whose translated code at is in (for reports) */
#ifdef RT_TX
    const struct rt_fn *t = rt_prog.funcs; unsigned n = rt_prog.nfuncs;
#else
    const struct rt_fn *t = rt_funcs; unsigned n = rt_nfuncs;
#endif
    uint32_t g = 0, f = 0; for (unsigned i = 0; i < n; i++) { uint32_t q = (uint32_t)(uintptr_t)t[i].fn; if (q <= at && q > f) { f = q; g = t[i].addr; } } return g;
}
/* what the search below found, for every thread, "nothing" included (Dec 22): code the Code Fragment Manager loaded (all of Internet Explorer) is
 * not in the table under its own address, and each call into it searched the whole table twice. An entry another thread is writing does
 * not check out and is searched again. */
static struct lk2 { uint32_t a, f, check; } lk2_tab[8192];
static void (*lookup_slow(uint32_t addr))(void) {
    struct lk2 *e = &lk2_tab[((addr >> 2) ^ (addr >> 15)) & 8191], v = *e;
    if (v.a == addr && v.check == (v.a ^ v.f ^ 0x7e5b13c9u)) return (void (*)(void))(uintptr_t)v.f;
    void (*fn)(void) = 0; int i;
    for (i = 0; i < rt_nover; i++) if (rt_overs[i].a == addr) { fn = rt_overs[i].fn; break; }
    if (i == rt_nover) fn = lookup_raw(addr);
#ifdef __i386__
    v.a = addr; v.f = (uint32_t)(uintptr_t)fn; v.check = v.a ^ v.f ^ 0x7e5b13c9u; *e = v;
#endif
    return fn;
}
/* indirect calls (bctrl / blrl: C++ virtuals, function pointers, perl's ops) hit this on every call: a binary search
 * over every translated function is ~15 dependent cache misses, so a per-thread direct-mapped cache sits in front */
static inline void (*lookup(uint32_t addr))(void) {
    unsigned i = (addr >> 2) & (RT_LC_N - 1);
    if (__builtin_expect(C.lc_addr[i] == addr && addr, 1)) return C.lc_fn[i];
    void (*fn)(void) = lookup_slow(addr);
    if (fn) { C.lc_fn[i] = fn; C.lc_addr[i] = addr; }
    return fn;
}

static void hostcall(uint32_t addr);
void rt_sp_bad(uint32_t ea, uint32_t pc) {
    if (C.sp_reported) return;
    C.sp_reported = 1;
    rt_log("[sp] frame push at %08x puts r1 at %08x, outside this thread's stack (top %08x, old r1 %08x, lr %08x); "
           "guest frames:", pc, ea, C.stack_top, C.r[1], C.lr);
    uint32_t sp = C.r[1];
    for (int i = 0; i < 24 && sp && sp < 0xC0000000u && !(sp & 3); i++) { rt_log(" %08x", L32(sp + 8)); sp = L32(sp); }
    rt_log("\n");
}
uint32_t rt_cfm_redirect(uint32_t addr);
uint32_t rt_cfm_glue(uint32_t addr, uint32_t words_out[8]);
static void commpage_call(uint32_t addr);

static int interp_forced(uint32_t t);
static void (*interp_native_fn(uint32_t t))(void);
static void interp_run(uint32_t pc);
extern int rt_interp_disabled;
void rt_interp(uint32_t pc);
static void interp_init(int argc, char **argv);

/* Dec 21: Internet Explorer draws every page blank (background only: no text, tables or pictures -- layout stops at
 * the first element). Its text goes through QuickDraw text calls and the Text Encoding Converter: inside IE, the
 * first calls to each are logged with arguments and results ("[ietext]"), to see which one comes back wrong. */
extern int rt_ie_process;
static uint32_t find_export(const char *name);
/* Dec 21 boot 30: text calls are fine. Now: IE draws the page into an offscreen GWorld and copies it to the window --
 * only the window's own background shows, so watch the offscreen path: LockPixels, GetPixBaseAddr, CopyBits & co. */
/* boot 32: the page's text converts fine (TECConvertText, 1337 bytes in = out). So: once the page has been converted
 * (a TECConvertText of 200+ bytes arms it), log what IE does next -- drawing, invalidation, update events, idle
 * (WaitNextEvent) and timers -- the first 30 calls of each ("[iepage]"). */
enum { W_TECCONVERT, W_DRAWTEXT, W_STDTEXT, W_DRAWSTRING, W_ERASERECT, W_PAINTRECT, W_FRAMERECT, W_COPYBITS,
       W_INVALWRECT, W_INVALWRGN, W_FLUSHPORT, W_BEGINUPDATE, W_ENDUPDATE, W_WNE, W_INSTALLTIMER, W_SETTIMER,
       W_RNE, W_NEWCONTROL, W_DRAW1CONTROL, W_ATSUDRAW, W_MEASURETEXT, W_TEXTWIDTH, W_SETORIGIN, W_CLIPRECT,
       W_SETCLIP, W_GETWINFROMPORT, W_GETWINPORT, W_FRONTWINDOW, W_GETPORT, W_INVALWRECT2, W_GETWINDOWLIST,
       W_RECTINRGN, W_EMPTYRGN, W_GETVISRGN, W_GETRGNBOUNDS, W_SECTRECT, W_GETCLIP, W_SECTRGN, W_GETCLIPRGN, W_PTINRGN,
       W_EMPTYRECT, W_GETPORTBOUNDS, W_N };
static const char *const w_names[W_N] = { "_TECConvertText", "_DrawText", "_StdText", "_DrawString", "_EraseRect",
    "_PaintRect", "_FrameRect", "_CopyBits", "_InvalWindowRect", "_InvalWindowRgn", "_QDFlushPortBuffer",
    "_BeginUpdate", "_EndUpdate", "_WaitNextEvent", "_InstallEventLoopTimer", "_SetEventLoopTimerNextFireTime",
    "_ReceiveNextEvent", "_NewControl", "_Draw1Control", "_ATSUDrawText", "_MeasureText", "_TextWidth", "_SetOrigin",
    "_ClipRect", "_SetClip", "_GetWindowFromPort", "_GetWindowPort", "_FrontWindow", "_GetPort", "_InvalWindowRect",
    "_GetWindowList", "_RectInRgn", "_EmptyRgn", "_GetPortVisibleRegion", "_GetRegionBounds", "_SectRect", "_GetClip",
    "_SectRgn", "_GetPortClipRegion", "_PtInRgn", "_EmptyRect", "_GetPortBounds" };
static int w_upd; static uint32_t w_port;	/* the port GetPort last returned */		/* inside IE's first page update (BeginUpdate .. EndUpdate) and a little after */
static void w_rgn(uint32_t h, char *o) {	/* a region handle: its bounding box and size */
    uint32_t p = h ? L32(h) : 0;
    if (!p) { o[0] = '?'; o[1] = 0; return; }
    snprintf(o, 44, "size %u (%d,%d,%d,%d)", L16(p), (int16_t)L16(p + 2), (int16_t)L16(p + 4), (int16_t)L16(p + 6), (int16_t)L16(p + 8));
}
static uint32_t w_addr[W_N]; static int w_ready, w_count[W_N]; static int rt_ie_watch = 0, w_armed;
static void w_rect(uint32_t r, char *o) {
    if (!r) { o[0] = 0x6e; o[1] = 0x69; o[2] = 0x6c; o[3] = 0; return; }
    snprintf(o, 40, "(%d,%d,%d,%d)", (int16_t)L16(r), (int16_t)L16(r + 2), (int16_t)L16(r + 4), (int16_t)L16(r + 6));
}
static void w_txt(uint32_t p, int n, char *o) {
    int k = 0;
    for (int i = 0; i < n && k < 30; i++) { unsigned c = *(uint8_t *)HP(p + i); o[k++] = c >= 32 && c < 127 ? (char)c : '.'; }
    o[k] = 0;
}
/* block trace (tools/cfm_blocktrace.py): the path through chosen functions while IE redraws its page */
int rt_btr_on; static uint32_t btr_last; static int btr_n;
void rt_btr(uint32_t a) {
    if (!rt_btr_on) return;
    if (a != btr_last + 4 && btr_n < 6000) {
        btr_n++;
        if (a == 0x59060008u || a == 0x59069e78u)
            rt_log("[btr] ENTER %08x r3-r10 %08x %08x %08x %08x %08x %08x %08x %08x\n", a, C.r[3], C.r[4], C.r[5], C.r[6], C.r[7], C.r[8], C.r[9], C.r[10]);
        else rt_log("[btr] %08x -> %08x\n", btr_last, a);
    }
    btr_last = a;
}
static int ie_watch(uint32_t addr, void (*fn)(void)) {
    if (!w_ready) { w_ready = 1; for (int i = 0; i < W_N; i++) w_addr[i] = find_export(w_names[i]); }
    int w = -1;
    for (int i = 0; i < W_N; i++) if (w_addr[i] && w_addr[i] == addr) { w = i; break; }
    if (w < 0) return 0;
    if (w == W_TECCONVERT) {
        uint32_t n = C.r[5];
        if (!w_armed && n >= 200) { w_armed = 1; rt_log("[iepage] page text converted (%u bytes): watching what IE does next\n", n); }
        return 0;
    }
    if (w == W_GETPORT && C.r[3]) {	/* keep w_port current even past the log limit */
        uint32_t a3g = C.r[3]; ENTER(fn); w_port = L32(a3g);
        if (w_armed && w_count[w] < 30) { w_count[w]++; rt_log("[iepage] GetPort -> %08x\n", w_port); }
        return 1;
    }
    if (!w_armed) return 0;
    if (w >= W_RECTINRGN) { if (!w_upd || w_count[w] >= 60) return 0; }	/* region queries: only around the page update */
    else if (w == W_SETORIGIN && w_upd) { if (w_count[w] >= 90) return 0; }	/* origin changes inside the update too */
    else if (w_count[w] >= 30) return 0;
    w_count[w]++;
    uint32_t a3 = C.r[3], a4 = C.r[4], a5 = C.r[5], a6 = C.r[6], a7 = C.r[7], w_lr = C.lr;
    char so1[44] = "";
    if (w == W_SETORIGIN && w_port) w_rgn(L32(w_port + 24), so1);
    ENTER(fn);
    uint32_t r = C.r[3];
    char s1[44], s2[44];
    switch (w) {
    case W_DRAWTEXT: w_txt(a3 + (int16_t)a4, (int16_t)a5, s1); rt_log("[iepage] DrawText('%s')\n", s1); break;
    case W_STDTEXT: w_txt(a4, (int16_t)a3, s1); rt_log("[iepage] StdText('%s')\n", s1); break;
    case W_DRAWSTRING: w_txt(a3 + 1, *(uint8_t *)HP(a3), s1); rt_log("[iepage] DrawString('%s')\n", s1); break;
    case W_ERASERECT: case W_PAINTRECT: case W_FRAMERECT: case W_CLIPRECT: w_rect(a3, s1); rt_log("[iepage] %s%s\n", w_names[w] + 1, s1); break;
    case W_COPYBITS: w_rect(a5, s1); w_rect(a6, s2); rt_log("[iepage] CopyBits(%s -> %s, dst base %08x)\n", s1, s2, a4 ? L32(a4) : 0); break;
    case W_INVALWRECT: w_rect(a4, s1); rt_log("[iepage] InvalWindowRect(%08x, %s) -> %d\n", a3, s1, (int32_t)r); break;
    case W_INVALWRGN: rt_log("[iepage] InvalWindowRgn(window %08x, rgn %08x) -> %d (called from %08x)\n", a3, a4, (int32_t)r, w_lr); break;
    case W_GETWINFROMPORT: rt_log("[iepage] GetWindowFromPort(%08x) -> %08x (from %08x)\n", a3, r, w_lr); break;
    case W_GETWINPORT: rt_log("[iepage] GetWindowPort(%08x) -> %08x (from %08x)\n", a3, r, w_lr); break;
    case W_FRONTWINDOW: rt_log("[iepage] FrontWindow -> %08x (from %08x)\n", r, w_lr); break;
    case W_GETPORT: if (a3) w_port = L32(a3); rt_log("[iepage] GetPort -> %08x (from %08x)\n", a3 ? L32(a3) : 0, w_lr); break;
    case W_INVALWRECT2: break;
    case W_GETWINDOWLIST: rt_log("[iepage] GetWindowList -> %08x\n", r); break;
    case W_FLUSHPORT: rt_log("[iepage] QDFlushPortBuffer(%08x, rgn %08x)\n", a3, a4); break;
    case W_BEGINUPDATE: case W_ENDUPDATE:
        if (w_port) { w_rgn(L32(w_port + 24), s1);
            rt_log("[iepage] %s(%08x): port %08x portRect (%d,%d,%d,%d) visRgn %s\n", w_names[w] + 1, a3, w_port, (int16_t)L16(w_port + 16),
                   (int16_t)L16(w_port + 18), (int16_t)L16(w_port + 20), (int16_t)L16(w_port + 22), s1); }
        else rt_log("[iepage] %s(%08x)\n", w_names[w] + 1, a3);
        if (w == W_BEGINUPDATE && w_upd < 3) w_upd++;
        rt_btr_on = w == W_BEGINUPDATE; break;
    case W_RECTINRGN: w_rect(a3, s1); w_rgn(a4, s2); rt_log("[iepage] RectInRgn(%s, %s) -> %d (from %08x)\n", s1, s2, (int)(r & 0xff), w_lr); break;
    case W_EMPTYRGN: w_rgn(a3, s1); rt_log("[iepage] EmptyRgn(%s) -> %d (from %08x)\n", s1, (int)(r & 0xff), w_lr); break;
    case W_GETVISRGN: w_rgn(a4, s1); rt_log("[iepage] GetPortVisibleRegion(%08x) -> %s (from %08x)\n", a3, s1, w_lr); break;
    case W_GETRGNBOUNDS: w_rgn(a3, s1); w_rect(a4, s2); rt_log("[iepage] GetRegionBounds(%s) -> %s (from %08x)\n", s1, s2, w_lr); break;
    case W_SECTRECT: w_rect(a3, s1); w_rect(a5, s2); rt_log("[iepage] SectRect(%s, ..) -> %d %s (from %08x)\n", s1, (int)(r & 0xff), s2, w_lr); break;
    case W_GETCLIP: w_rgn(a3, s1); rt_log("[iepage] GetClip -> %s (from %08x)\n", s1, w_lr); break;
    case W_SECTRGN: w_rgn(a5, s1); rt_log("[iepage] SectRgn -> %s (from %08x)\n", s1, w_lr); break;
    case W_GETCLIPRGN: w_rgn(a4, s1); rt_log("[iepage] GetPortClipRegion(%08x) -> %s (from %08x)\n", a3, s1, w_lr); break;
    case W_PTINRGN: w_rgn(a4, s1); rt_log("[iepage] PtInRgn(%08x, %s) -> %d (from %08x)\n", a3, s1, (int)(r & 0xff), w_lr); break;
    case W_EMPTYRECT: w_rect(a3, s1); rt_log("[iepage] EmptyRect(%s) -> %d (from %08x)\n", s1, (int)(r & 0xff), w_lr); break;
    case W_GETPORTBOUNDS: w_rect(a4, s1); rt_log("[iepage] GetPortBounds(%08x) -> %s (from %08x)\n", a3, s1, w_lr); break;
    case W_WNE: rt_log("[iepage] WaitNextEvent(mask %x, sleep %u) -> %d, what %d msg %08x\n", a3 & 0xffff, a5, (int)(r & 0xff),
                       (int16_t)L16(a4), L32(a4 + 2)); break;
    case W_INSTALLTIMER: rt_log("[iepage] InstallEventLoopTimer(delay %08x%08x) -> %d\n", a4, a5, (int32_t)r); break;
    case W_SETTIMER: rt_log("[iepage] SetEventLoopTimerNextFireTime(%08x) -> %d\n", a3, (int32_t)r); break;
    case W_RNE: rt_log("[iepage] ReceiveNextEvent(%u types) -> %d\n", a3, (int32_t)r); break;
    case W_NEWCONTROL: w_rect(a4, s1); rt_log("[iepage] NewControl(%s, proc %d) -> %08x\n", s1, (int16_t)a7, r); break;
    case W_DRAW1CONTROL: rt_log("[iepage] Draw1Control(%08x)\n", a3); break;
    case W_ATSUDRAW: rt_log("[iepage] ATSUDrawText -> %d\n", (int32_t)r); break;
    case W_MEASURETEXT: rt_log("[iepage] MeasureText(%d)\n", (int16_t)a3); break;
    case W_TEXTWIDTH: w_txt(a3 + (int16_t)a4, (int16_t)a5, s1); rt_log("[iepage] TextWidth('%s') -> %d\n", s1, (int16_t)r); break;
    case W_SETORIGIN:
        if (w_port) {
            uint16_t rb = L16(w_port + 6); uint32_t bm = L32(w_port + 2);
            w_rgn(L32(w_port + 24), s1);
            rt_log("[iepage] SetOrigin(%d, %d) port %08x portRect (%d,%d,%d,%d) visRgn %s -> %s, rowBytes %04x bits %08x -> %08x\n",
                   (int16_t)a3, (int16_t)a4, w_port, (int16_t)L16(w_port + 16), (int16_t)L16(w_port + 18), (int16_t)L16(w_port + 20),
                   (int16_t)L16(w_port + 22), so1, s1, rb, bm, bm ? L32(bm) : 0);
        } else rt_log("[iepage] SetOrigin(%d, %d)\n", (int16_t)a3, (int16_t)a4);
        break;
    case W_SETCLIP: rt_log("[iepage] SetClip(%08x)\n", a3); break;
    }
    (void)a6; (void)a7;
    return 1;
}

void rt_call(uint32_t addr) {
    addr &= ~3u;	/* the processor ignores the low two bits of LR / CTR: CoreFoundation itself holds 41 function addresses with bit 0 set
			 * (0x70163045 = CFRelease + 1, released by Disk Utility's Partition step, Dec 23) */
#if defined(RT_THREADS) && defined(__i386__)
    {   /* each thread's native stack is RT_STACK_ALIGN bytes with its cpu_t at the base: running into it corrupts
         * the guest registers (r1 included) -- a suspect for IE's overwritten OT queue (boot 29-32) */
        uintptr_t sp = (uintptr_t)__builtin_frame_address(0);
        if ((sp & (RT_STACK_ALIGN - 1)) < sizeof(cpu_t) + 0x4000) {
            {   /* what fills it: the native return addresses found most often */
                static struct { uint32_t a, n; } top[256]; unsigned nt = 0;
                for (uint32_t p = (uint32_t)sp & ~3u, e = (p | (RT_STACK_ALIGN - 1)) & ~3u; p < e; p += 4) { uint32_t v = *(uint32_t *)p; if (v < 0x30000000u || v >= 0x58000000u) continue; unsigned i = 0; while (i < nt && top[i].a != v) i++; if (i == nt) { if (nt == 256) continue; top[nt].a = v; top[nt++].n = 0; } top[i].n++; }
                rt_log("[stack] most often on the native stack:"); for (int k = 0; k < 12; k++) { unsigned b = 0; for (unsigned i = 1; i < nt; i++) if (top[i].n > top[b].n) b = i; if (!nt || !top[b].n) break; uint32_t g = fn_native(top[b].a); rt_log(" %08x x%u (after %08x)", top[b].a, top[b].n, g); top[b].n = 0; } rt_log("\n");
            }
            rt_fatal("native stack overflow (sp %08x, %u bytes left above the CPU state)", (uint32_t)sp,
                     (uint32_t)((sp & (RT_STACK_ALIGN - 1)) - sizeof(cpu_t)));
        }
    }
#endif
    void (*fn)(void) = lookup(addr);
    if (fn && rt_ie_watch && rt_ie_process && ie_watch(addr, fn)) return;
    if (fn && !interp_forced(addr)) { ENTER(fn); return; }
    if (addr >= COMMPAGE_BASE && addr < COMMPAGE_BASE + 0x2000) { commpage_call(addr); return; }
    if (addr >= HOSTCALL_BASE && addr < COMMPAGE_BASE) { hostcall(addr); return; }
#ifdef ROOTS_PATH
    FILE *rf = fopen(ROOTS_PATH, "a");
    if (rf) { fprintf(rf, "%08x\n", addr); fclose(rf); rt_log("[cheetah-rt] recorded 0x%08x in %s; rebuild to translate it\n", addr, ROOTS_PATH); }
#endif
    if (!rt_interp_disabled && addr && !(addr & 3)) {	/* tier 0: CFM-mapped / natively translated code first */
        for (;;) {
            if ((fn = interp_native_fn(addr))) ENTER(fn);
            else interp_run(addr);	/* it also runs CFM glue (rt_cfm_glue below executes as it scans: not after this) */
            if (__builtin_expect(!C.tail_pc, 1)) return;
            addr = C.tail_pc; C.tail_pc = 0;	/* it ended in a jump there: go on from here, not from inside it */
            if ((addr & 3) || !addr || addr >= HOSTCALL_BASE || lookup(addr)) { rt_call(addr); return; }
        }
    }
    {   /* CFM: code the Code Fragment Manager loaded (translated at a fixed address), or run-time glue */
        uint32_t t = rt_interp_disabled ? rt_cfm_redirect(addr) : 0, w[8] = {0};
        if (t && (fn = lookup(t))) { ENTER(fn); return; }
        /* run-time code: glue/branch islands anywhere, including what CFM writes into the spare space at the end
         * of a loaded container's code section (zeros in the translated copy), interpreted from memory */
        uint32_t g = rt_cfm_glue(addr, w);
        /* glue that ends by going back to its caller (blr, or bctr to the saved LR) is a return, not a call:
         * calling the return address entered the caller's function in the middle (iTunes/Sherlock 0x702a3e78) */
        if (g && g == (C.lr & ~3u)) { C.ret = C.lr; return; }
        if (g && g != addr) { rt_call(g); return; }
        if (!t) {
            if (w[0]) rt_log("[cfm] no translation at %08x: %08x %08x %08x %08x %08x %08x %08x %08x\n", addr,
                             w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
        } else rt_log("[cfm] %08x -> %08x has no entry point (add it to LaunchCFMApp.roots)\n", addr, t);
    }
    rt_fatal("call to untranslated address 0x%08x (lr=0x%08x)", addr, C.lr);
}

/* Call a guest function from native code with up to 8 integer args. */
uint32_t rt_guest_call(uint32_t addr, int nargs, const uint32_t *args) {
    uint32_t saved_lr = C.lr;
    for (int i = 0; i < nargs; i++) C.r[3 + i] = args[i];
    /* keep the stack 16-byte aligned and leave a linkage area */
    uint32_t sp = C.r[1];
    C.r[1] = (sp - 64) & ~15u;
    S32(C.r[1], sp);
    C.lr = RET_MAGIC;
    rt_call(addr);
    if (C.ret != RET_MAGIC) rt_fatal("guest call 0x%08x returned to 0x%08x", addr, C.ret);
    C.r[1] = sp;
    C.lr = saved_lr;
    return C.r[3];
}

/* setjmp/longjmp: guest jmp_buf address -> host __builtin_setjmp buffer in the caller's C frame */
/* Dec 22: an entry used to stay for good, so a program that had called setjmp with 512 different buffers was stopped ("slot table full":
 * OmniWeb after ten seconds; every NS_DURING of Cocoa is one). Now a full table is swept: a buffer on this thread's stack is dead if it is
 * below the stack pointer, or if the frame that called setjmp is no longer in the chain of frames (a leftover can lie inside a newer
 * function's frame). If nothing is dead, the heap buffer unused longest goes, then one on another thread's stack. */
#define NJMP 2048
#define JMP_BUSY 2u		/* being filled in by a thread */
#define JMP_FREE 1u		/* used once, free again: a search goes on past it (0: never used, a search ends) */
static struct { volatile uint32_t g; uint32_t sp, up, seq, stk; jmp_buf buf; } jmps[NJMP];
static volatile uint32_t jmp_seq;

static int jmp_sweep(uint32_t lo, uint32_t top, uint32_t sp, uint32_t now, uint32_t *was) {	/* -> a slot that may be used, if it still holds *was */
    int freed = -1, old = -1; int32_t age = 0; uint32_t stk = 2;	/* what may go: 0 heap, 1 perhaps alive, 2 another thread's */
    for (unsigned k = 0; k < NJMP; k++) {
        uint32_t g = jmps[k].g, f = sp, n = 0;
        if (g == JMP_FREE) { freed = (int)k; continue; }
        if (g == JMP_BUSY) continue;
        if (g >= lo && g < top) {
            uint32_t up = 0, own = jmps[k].sp;
            if (g >= sp) while (n++ < 100000) { up = L32(f); if (f >= own || up <= f || up >= top || (up & 3) || up > own) break; f = up; }
            if (g >= sp && f == own) continue;			/* its function has not returned */
            if (g >= sp && f < own && up == jmps[k].up) {	/* same parent: a leftover, or a function that made its frame larger (alloca) */
                if (old < 0 || stk > 1) { old = (int)k; *was = g; stk = 1; age = 0; }
                continue;
            }
            if (__sync_bool_compare_and_swap(&jmps[k].g, g, JMP_FREE)) freed = (int)k;
            continue;
        }
        if (old < 0 || jmps[k].stk < stk || (jmps[k].stk == stk && (int32_t)(now - jmps[k].seq) > age)) { old = (int)k; *was = g; age = (int32_t)(now - jmps[k].seq);	/* signed: another thread may just have made a newer one */ stk = jmps[k].stk; }
    }
    if (freed >= 0) *was = JMP_FREE;
    return freed >= 0 ? freed : old;
}
jmp_buf *rt_jmpslot(uint32_t g) {
    uint32_t top = C.stack_top, lo = top - C.stack_size, sp = C.r[1];
    if (sp < lo || sp >= top) lo = top = 0;		/* on a stack of its own (cooperative threads): nothing is known to be dead */
    for (;;) {
        int use = -1, dead = -1; uint32_t was = 0, q = __sync_add_and_fetch(&jmp_seq, 1);
        unsigned h = (g >> 2) % NJMP;
        for (unsigned i = 0; i < NJMP; i++, h = (h + 1) % NJMP) {
            uint32_t s = jmps[h].g;
            if (s == g) {
                uint32_t o = jmps[h].sp;
                if (o == sp) { dead = (int)h; break; }		/* set again by the same function */
                if (dead < 0 && o < sp && (top ? o >= lo : sp - o < 0x10000)) dead = (int)h;	/* set further down this stack: that function has returned */
                continue;					/* set by a caller (tcsh keeps its contents aside and puts them back) or on another stack */
            }
            if (use < 0 && s <= JMP_FREE) { use = (int)h; was = s; }
            if (s == 0) break;
        }
        if (dead >= 0) { jmps[dead].seq = q; jmps[dead].sp = sp; jmps[dead].up = top ? L32(sp) : 0; return &jmps[dead].buf; }
        if (use < 0) {		/* full (no 0 left): a search goes through every slot, so any slot will do */
            use = jmp_sweep(lo, top, sp, q, &was);
            if (use < 0) rt_fatal("setjmp slot table full");
        } else if (q % 1024 == 0) { jmp_sweep(lo, top, sp, q, &was); continue; }	/* now and then anyway: only a thread itself can tell which of its buffers are dead */
        if (was != JMP_BUSY && __sync_bool_compare_and_swap(&jmps[use].g, was, JMP_BUSY)) {
            jmps[use].seq = q; jmps[use].sp = sp; jmps[use].stk = g >= lo && g < top ? 2 : 0; jmps[use].up = top ? L32(sp) : 0; __sync_synchronize();
            jmps[use].g = g; return &jmps[use].buf;
        }
    }
}

/* Dec 23: which setjmp a buffer stands for is in its contents, not its address: tcsh copies its one buffer aside, sets it again for a nested
 * command and copies the old contents back, so Ctrl-C went to a function that had returned (SIGSEGV). The guest's longjmp has run by now and
 * restored r1 from the contents: the slot with that stack pointer is the one. Without one: the newest for this address, as before; then a
 * buffer that was copied to another address. */
void rt_longjmp_signals(uint32_t sp);	/* bridge_posix.c */
static int jmp_find(uint32_t g, int moved) {
    uint32_t sp = C.r[1]; int any = -1;
    unsigned h = (g >> 2) % NJMP;
    for (unsigned i = 0; i < NJMP; i++, h = (h + 1) % NJMP) {
        if (jmps[h].g == g) {
            if (jmps[h].sp == sp) return (int)h;
            if (any < 0 || (int32_t)(jmps[h].seq - jmps[any].seq) > 0) any = (int)h;
        }
        if (jmps[h].g == 0) break;
    }
    if (any >= 0 || !moved) return any;
    for (unsigned k = 0; k < NJMP; k++)
        if (jmps[k].g > JMP_BUSY && jmps[k].sp == sp && (any < 0 || (int32_t)(jmps[k].seq - jmps[any].seq) > 0)) any = (int)k;
    return any;
}
void rt_do_longjmp(uint32_t g) {
    int h = jmp_find(g, 1);
    if (h >= 0) { rt_longjmp_signals(C.r[1]); _longjmp(jmps[h].buf, 1); }
    rt_fatal("longjmp to jmp_buf 0x%08x with no matching setjmp", g);
}
/* tier 0: longjmp from interpreted code -- to the host frame anchored by its setjmp if there is one, else the guest
 * longjmp's return (C.ret) unwinds host frames like an exception until the setjmp call site sees it */
static void rt_try_longjmp(uint32_t g) {
    int h = jmp_find(g, 0);
    if (h >= 0) { rt_longjmp_signals(C.r[1]); _longjmp(jmps[h].buf, 1); }
}

void rt_badjump(uint32_t target, uint32_t func) {
    target &= ~3u;
    if (!rt_interp_disabled && target && !(target & 3)) {	/* tier 0: a jump-table target the translator missed */
        static int logged;
        if (logged++ < 32) rt_log("[ppcx] jump to %08x inside %08x: interpreting\n", target, func);
        if (target == (C.lr & ~3u)) { C.ret = C.lr; return; }
        rt_interp(target);
        return;
    }
    rt_fatal("indirect jump to 0x%08x inside function 0x%08x has no translation", target, func);
}

/* C++ exceptions (gcc 2.95 dwarf2 unwinder in libgcc/keymgr): the unwinder restores the catching frame's registers
 * (r1 included) and "returns" to a landing pad inside that frame's function. A translated call site then sees
 * C.ret != the address it expected. Landing pads are translated as entry points of their own (the __exception_tab
 * roots), so: run the landing pad -- it finishes the catching function and returns to that function's caller -- and
 * repeat while C.ret names translated code; then, unless this call site is the one now expected, report "stale frame"
 * (1): CHECKRET returns from this host function and the check repeats one host frame up, until a call site expects
 * C.ret and execution simply continues there. */
/* CoreGraphics __Launch (in Finder, Dock and loginwindow; generated code patched to call this): where an app launch
 * stops. stage 0 entry (path), 1 credentials check result (0 = refused: error 1001), 2 fork result (-1: error 1004;
 * 0 in the child), 3 return code. */
void rt_launch_note(int stage, uint32_t path, uint32_t v) {
    static const char *what[] = {"launch", "credentials ->", "fork ->", "result ->"};
    char p[160]; int i = 0;
    if (path) for (; i < 159 && HP(path)[i]; i++) p[i] = (char)HP(path)[i];
    p[i] = 0;
    rt_log("[launch] %s %s %d\n", what[stage & 3], p, (int)v);
}
int rt_unwinding;
int rt_badret(uint32_t expected) {
    for (int n = 0; n < 64 && C.ret != expected; n++) {
        void (*fn)(void) = lookup(C.ret);
        if (!fn) break;
        if (rt_trace) rt_log("[eh] resume at 0x%08x (call site expected 0x%08x)\n", C.ret, expected);
        uint32_t lp = C.ret;
        ENTER(fn);
        if (C.ret == lp) break;		/* no progress */
    }
    if (C.ret == expected) { rt_unwinding = 0; return 0; }
    /* a catch of Metrowerks C++ (rt_cfm.c, rt_eh_frags): it has no translation of its own. When this host frame is the catching function's,
     * the interpreter runs the rest of that function from the catch on -- here, so the native stack does not grow with every catch, and
     * the frames outside go on natively. Several catches one after the other in a function (an event loop) come round here again. */
    { extern uint32_t rt_eh_func(uint32_t); uint32_t f;
      while (!rt_interp_disabled && C.ret && !(C.ret & 3) && C.ret != expected && C.ret != RET_MAGIC && !lookup(C.ret) && (f = rt_eh_func(C.ret)) && f == rt_eh_func(expected)) {
        uint32_t lp = C.ret; static int logged; if (logged++ < 40) rt_log("[eh] caught at %08x in the function at %08x (r1 %08x)\n", lp, f, C.r[1]);
        rt_unwinding = 0; rt_interp(lp); if (C.ret == lp) break;
      }
      if (C.ret == expected) { rt_unwinding = 0; return 0; } }
    if (!rt_unwinding && rt_trace) rt_log("[eh] unwinding host frames toward 0x%08x\n", C.ret);
    rt_unwinding = 1;
    return 1;
}

void rt_altivec(uint32_t pc, uint32_t word) { rt_fatal("AltiVec instruction %08x at 0x%08x", word, pc); }
void rt_illegal(uint32_t pc, uint32_t word) { rt_fatal("illegal/unsupported instruction %08x at 0x%08x", word, pc); }
void rt_trap(uint32_t pc) {
    rt_log("[cheetah-rt] trap at 0x%08x\n", pc);
    rt_raise_guest_signal(5 /* SIGTRAP */);
}

/* ------------------------------------------------------------------ helpers */
/* lwarx / stwcx.: a compare-and-swap alone succeeds after another thread popped and pushed the same word back
 * (ABA), which a real PowerPC reservation would refuse. Open Transport's lock-free queues are built on lwarx/stwcx.
 * and threads here really run in parallel on several cores: IE's OT request queue ended up linked into OT's own code
 * (boots 41-47). Every successful stwcx. bumps a sequence number for its word (256 striped buckets, each with a
 * spinlock); a stwcx. succeeds only if that sequence is unchanged since its lwarx and the word still holds the value
 * lwarx read. C.resv_valid carries the sequence + 1. */
static volatile uint32_t rt_resv_seq[256];
static volatile int rt_resv_lock[256];
static inline void resv_acquire(unsigned h) { RT_LOCK(rt_resv_lock[h]); }
static inline void resv_release(unsigned h) { __sync_lock_release(&rt_resv_lock[h]); }
uint32_t rt_lwarx(uint32_t ea) {
    unsigned h = (ea >> 2) & 255;
    resv_acquire(h);
    C.resv = ea;
    __builtin_memcpy(&C.resv_raw, HP(ea), 4);
    C.resv_valid = (int)((rt_resv_seq[h] & 0x3fffffffu) + 1);
    resv_release(h);
    return __builtin_bswap32(C.resv_raw);
}
int rt_stwcx(uint32_t ea, uint32_t val) {
    unsigned h = (ea >> 2) & 255;
    int ok = 0;
    resv_acquire(h);
    if (C.resv_valid && C.resv == ea && (int)((rt_resv_seq[h] & 0x3fffffffu) + 1) == C.resv_valid &&
        __sync_bool_compare_and_swap((uint32_t *)HP(ea), C.resv_raw, __builtin_bswap32(val))) {
        rt_resv_seq[h]++;
        ok = 1;
    }
    resv_release(h);
    C.resv_valid = 0;
    return ok;
}

uint32_t rt_mftb(int upper) {
    uint64_t tb = rt_host_timebase();
    return upper ? (uint32_t)(tb >> 32) : (uint32_t)tb;
}

void rt_set_fpscr(uint32_t v) {
    C.fpscr = v;
    static const int modes[4] = {FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD};
    fesetround(modes[v & 3]);
}

int32_t rt_fctiw(double x, int toward_zero) {
    if (x != x) return INT32_MIN;
#if defined(__i386__)	/* inline, SSE/integer only (no x87 return path) */
    double r;
    if (toward_zero) {
        uint64_t u = rt_dbits(x); int e = (int)((u >> 52) & 0x7ff) - 1023;
        if (e >= 52) r = x;
        else if (e < 0) { u &= 0x8000000000000000ull; __builtin_memcpy(&r, &u, 8); }
        else { u &= ~((1ull << (52 - e)) - 1); __builtin_memcpy(&r, &u, 8); }
    } else if (!(x > -4503599627370496.0 && x < 4503599627370496.0)) r = x;
    else { volatile double big = x < 0 ? -4503599627370496.0 : 4503599627370496.0; volatile double t = x + big; r = t - big; }
#else
    double r = toward_zero ? trunc(x) : nearbyint(x);
#endif
    if (r >= 2147483647.0) return 2147483647;
    if (r <= -2147483648.0) return INT32_MIN;
    return (int32_t)r;
}

void rt_dcbz(uint32_t ea) { memset(HP(ea & ~31u), 0, 32); }

void rt_lswi(int rd, uint32_t ea, uint32_t nb) {
    int r = rd - 1, i = 0;
    while (nb > 0) {
        if (i == 0) { r = (r + 1) & 31; C.r[r] = 0; }
        C.r[r] |= (uint32_t)*HP(ea) << (24 - 8 * i);
        ea++; nb--; i = (i + 1) & 3;
    }
}

void rt_stswi(int rs, uint32_t ea, uint32_t nb) {
    int r = rs - 1, i = 0;
    while (nb > 0) {
        if (i == 0) r = (r + 1) & 31;
        *HP(ea) = (uint8_t)(C.r[r] >> (24 - 8 * i));
        ea++; nb--; i = (i + 1) & 3;
    }
}

/* ------------------------------------------------------------------ commpage */
static void commpage_build(void) {
    uint32_t b = COMMPAGE_EA(COMMPAGE_BASE);   /* data copy (remapped on i386) */
    rt_guest_map_fixed(b, 0x2000, 3);
    memcpy(HP(b), "commpage 32-bit", 16);
    S16(b + 0x1E, 1);
    uint32_t caps = 0x00000004 /*kCache32*/ | 0x00008000 /*kUP*/ | (1u << 16) |
                    0x08000000 /*graphics ops*/ | 0x10000000 /*stfiwx*/ | 0x20000000 /*fsqrt*/;
    S32(b + 0x20, caps);
    S8(b + 0x24, 0);   /* no AltiVec: libraries take scalar paths */
    S8(b + 0x25, 0);   /* 32-bit */
    S16(b + 0x26, 32); /* cache line */
    fpr_t t;
    t.d = 4503599627370496.0; S64(b + 0x40, t.u);
    t.d = 1e6; S64(b + 0x48, t.u);
    S64(b + 0x60, 0);  /* timebase 0 => gettimeofday falls back to syscall */
}

static void commpage_call(uint32_t addr) {
    uint32_t off = addr - COMMPAGE_BASE;
    switch (off) {
    case 0x200: { uint64_t tb = rt_host_timebase(); C.r[3] = (uint32_t)(tb >> 32); C.r[4] = (uint32_t)tb; break; }
    case 0x220: { uint32_t l = C.r[3]; if (L32(l) == 0) { S32(l, 1); C.r[3] = 1; } else C.r[3] = 0; break; }
    case 0x260: { uint32_t l = C.r[3]; while (L32(l) != 0) rt_host_yield(); S32(l, 1); break; }
    case 0x2a0: S32(C.r[3], 0); break;
    case 0x2c0: C.r[3] = L32(C.cthread_self + C.r[4] + 4 * C.r[3]); break;
    case 0x2e0: C.r[3] = rt_host_gettimeofday(C.r[3]); break;
    case 0x4e0: case 0x520: break;
    case 0x580: C.r[3] = C.cthread_self; break;
    case 0x5c0: rt_host_yield(); break;
    case 0x600: memset(HP(C.r[3]), 0, C.r[4]); break;
    case 0x780: memmove(HP(C.r[4]), HP(C.r[3]), C.r[5]); break;
    case 0x7a0: memmove(HP(C.r[3]), HP(C.r[4]), C.r[5]); break;
    case 0x1000: memmove(HP(C.r[3]), HP(C.r[4]), C.r[5]); break;
    default: rt_fatal("unknown commpage routine 0x%08x", addr);
    }
    C.ret = C.lr;
}

/* ------------------------------------------------------------------ pseudo-dyld */
/* ppcx (rt_macho.c): an app loaded at run time replaces this program as image 0 */
static int ppcx_app, mx_viewed;		/* mx_viewed: mx_view is the image list (an app or a plug-in was loaded at run time) */
static struct rt_image mx_view[600];
static uint32_t mx_nview;
static uint32_t mxe_find(const char *name);
static void mx_call_inits(void);
static void mx_need_start(void);
static uint32_t mx_need_addr(uint32_t a);
#define IMGV(i) (mx_viewed ? mx_view[i] : IMG_IMAGES[i])
static uint32_t nimages(void) { return mx_viewed ? mx_nview : N_IMG_IMAGES; }

uint32_t rt_guest_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    uint32_t g = rt_guest_alloc(n);
    memcpy(HP(g), s, n);
    return g;
}

static uint32_t image_name_ptr[600];	/* one per image: a fixed 64 overflowed for Setup Assistant (82 images) */

static void call_inits(void) {
    static int done;
    if (done) return;
    done = 1;
    if (ppcx_app) { mx_need_start(); mx_call_inits(); return; }	/* only the libraries the app uses */
    for (const uint32_t *p = IMG_INITS; *p; p++) {
        if (rt_trace) rt_log("[dyld] init 0x%08x\n", *p);
        rt_guest_call(*p, 0, 0);
    }
}

int rt_ppcx_running(void) { return ppcx_app; }	/* a PowerPC app runs in this program (bridge_posix.c: [exit]) */
static uint32_t find_export(const char *name) {
    if (mx_viewed) { uint32_t a = mxe_find(name); if (a) return a; }
#ifdef RT_TX
    uint32_t h = rt_name_hash(name);
    for (unsigned k = 0; k < rt_prog.nexps; k++) {
        const struct rt_exname *v = rt_prog.exps[k].v; unsigned n = rt_prog.exps[k].n, lo = 0, hi = n;
        while (lo < hi) { unsigned mid = (lo + hi) / 2; if (v[mid].hash < h) lo = mid + 1; else hi = mid; }
        for (; lo < n && v[lo].hash == h; lo++) if (!strcmp(v[lo].name, name)) return v[lo].addr;
    }
#else
    unsigned lo = 0, hi = N_IMG_EXPORTS;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        int c = strcmp(IMG_EXPORTS[mid].name, name);
        if (c == 0) return IMG_EXPORTS[mid].addr;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
#endif
    if (!strcmp(name, "__mh_execute_header")) return IMGV(0).header;	/* the executable's own header */
    if (rt_trace) rt_log("[dyld] symbol %s not found\n", name);
    return 0;
}
/* an external symbol defined in one loaded Mach-O image (its own LC_SYMTAB, __LINKEDIT is mapped); 0 if absent */
static int module_private;		/* module_symbol: a private name will do as well (gcc_helper) */
static uint32_t module_symbol(uint32_t hdr, const char *want) {
    if (!hdr || L32(hdr) != 0xfeedfaceu) return 0;
    uint32_t ncmds = L32(hdr + 16), lc = hdr + 28, text = 0, le_vm = 0, le_off = 0, symoff = 0, nsyms = 0, stroff = 0;
    int have_text = 0, have_le = 0;
    for (uint32_t k = 0; k < ncmds && k < 64; k++) {
        uint32_t cmd = L32(lc), sz = L32(lc + 4);
        if (cmd == 1) {
            const char *sn = (const char *)HP(lc + 8);
            if (!strncmp(sn, "__TEXT", 16)) { text = L32(lc + 24); have_text = 1; }
            if (!strncmp(sn, "__LINKEDIT", 16)) { le_vm = L32(lc + 24); le_off = L32(lc + 32); have_le = 1; }
        } else if (cmd == 2) { symoff = L32(lc + 8); nsyms = L32(lc + 12); stroff = L32(lc + 16); }
        if (sz < 8) break;
        lc += sz;
    }
    if (!have_text || !have_le || !nsyms) return 0;
    uint32_t slide = hdr - text;
    uint32_t st = le_vm + slide + (symoff - le_off), str = le_vm + slide + (stroff - le_off);
    for (uint32_t i = 0; i < nsyms; i++) {
        uint32_t n = st + 12 * i;
        uint8_t type = *(const uint8_t *)HP(n + 4);
        if ((type & 0xee) != 0x0e || !(type & (module_private ? 0x11 : 1))) continue;	/* defined in a section, external */
        if (!strcmp((const char *)HP(str + L32(n)), want)) return L32(n + 8) + slide;
    }
    return 0;
}
/* a framework path without its /Versions/X parts: .../CoreServices.framework/Frameworks/CarbonCore.framework/CarbonCore
 * (the symlink path a program asks for) and the Versions/A path the translation recorded compare equal */
/* Follow symlinks of a library path on the disk (System.framework/System -> ./Versions/B/System ->
 * ../../../../../../usr/lib/libSystem.B.dylib): the translation records install names, not link paths.
 * Returns 1 and the resolved, normalised path in out if anything changed. */
static int resolve_links(const char *path, char out[1024]) {
    char cur[1024], t[1024];
    snprintf(cur, sizeof cur, "%s", path);
    int changed = 0;
    for (int hop = 0; hop < 8; hop++) {
        ssize_t n = readlink(cur, t, sizeof t - 1);
        if (n <= 0) break;
        t[n] = 0;
        if (t[0] == '/') snprintf(cur, sizeof cur, "%s", t);
        else {
            char *slash = strrchr(cur, '/');
            if (!slash) break;
            slash[1] = 0;
            size_t cl = strlen(cur), tl = strlen(t);
            if (cl + tl >= sizeof cur) break;
            memcpy(cur + cl, t, tl + 1);
        }
        changed = 1;
    }
    if (!changed) return 0;
    /* normalise "." and ".." components (the tiny libc has no strtok) */
    char *parts[128]; int np = 0;
    for (char *s = cur; *s && np < 128; ) {
        while (*s == '/') *s++ = 0;
        if (!*s) break;
        char *e = s;
        while (*e && *e != '/') e++;
        char end = *e;
        *e = 0;
        if (!strcmp(s, "..")) { if (np) np--; }
        else if (strcmp(s, ".")) parts[np++] = s;
        if (!end) break;
        s = e + 1;
    }
    size_t o = 0;
    for (int k = 0; k < np && o < 1000; k++) o += snprintf(out + o, 1024 - o, "/%s", parts[k]);
    if (!np) snprintf(out, 1024, "/");
    return 1;
}

static void fw_canon(const char *p, char out[1024]) {
    size_t o = 0;
    while (*p && o < 1023) {
        if (!strncmp(p, "/Versions/", 10)) { p += 10; while (*p && *p != '/') p++; continue; }
        if (p[0] == '/' && p[1] == '/') { p++; continue; }		/* ".../PrivateFrameworks//DiscRecording..." */
        if (p[0] == '.' && p[1] >= 'A' && p[1] <= 'Z' && !strcmp(p + 2, ".dylib")) { p += 2; continue; }	/* libX.B.dylib = libX.dylib */
        out[o++] = *p++;
    }
    out[o] = 0;
}


#include "rt_macho.c"

static uint32_t add_image_funcs[32];
static int n_add_image_funcs;
static uint32_t link_module_funcs[16];
static int n_link_module_funcs;

/* Plug-in bundles are translated ahead of time but, as under dyld, stay out of the image list until
 * NSLinkModule links them (NSBundle registers their classes then; earlier would make them duplicates). */
static uint8_t img_hidden[512];
static int img_hidden_init;
static int img_is_hidden(uint32_t i) {
    if (!img_hidden_init) {
        img_hidden_init = 1;
        for (uint32_t k = 0; k < nimages() && k < 512; k++)
            img_hidden[k] = IMGV(k).header && L32(IMGV(k).header + 12) == 8;	/* MH_BUNDLE */
    }
    return i < 512 && img_hidden[i];
}
/* new images (rt_macho.c mx_load_running): tell the functions registered for added images -- the Objective-C runtime registers
 * the classes there -- then those for linked modules, then run the images' initialisers, libraries first */
static void mx_announce(int first_new, int module) {
    for (int j = nmx - 1; j >= first_new; j--)
        for (int k = 0; mx[j].header && k < n_add_image_funcs; k++) {
            uint32_t a[2] = {mx[j].header, 0};
            rt_guest_call(add_image_funcs[k], 2, a);
        }
    for (int k = 0; module && k < n_link_module_funcs; k++) {
        uint32_t a[1] = {(uint32_t)module};
        rt_guest_call(link_module_funcs[k], 1, a);
    }
    for (int j = nmx - 1; j >= first_new; j--)
        for (int k = 0; mx[j].header && k < mx[j].ninits; k++) rt_guest_call(mx[j].inits[k], 0, 0);
}
static void mx_reinit(int i, uint32_t module) {		/* a module that was unlinked is linked again (rt_macho.c) */
    for (int k = 0; k < n_link_module_funcs; k++) { uint32_t a[1] = {module}; rt_guest_call(link_module_funcs[k], 1, a); }
    for (int k = 0; k < mx[i].ninits; k++) rt_guest_call(mx[i].inits[k], 0, 0);
}
static uint32_t vis_count(void) { uint32_t n = 0; for (uint32_t i = 0; i < nimages(); i++) n += !img_is_hidden(i); return n; }
static uint32_t vis_index(uint32_t k) {		/* k-th visible image -> IMG_IMAGES index (nimages() if none) */
    for (uint32_t i = 0; i < nimages(); i++) if (!img_is_hidden(i) && k-- == 0) return i;
    return nimages();
}

#ifdef RT_PLUGTEST
static void dyld_func(int idx);
static int plug_idx(const char *n) { for (int i = 0; i < (int)N_IMG_DYLD_FUNCS; i++) if (!strcmp(IMG_DYLD_FUNCS[i], n)) return i; rt_fatal("no %s", n); return 0; }
static void rt_plugtest(void) {
    char *t = getenv("RT_PLUGS"), *sv = 0;
    if (!t) return;
    t = strdup(t);
    for (char *p = strtok_r(t, " ", &sv); p; p = strtok_r(0, " ", &sv)) {
        char *sym = strchr(p, ':'), *arg; *sym++ = 0; arg = strchr(sym, ':'); if (arg) *arg++ = 0;
        cpu_t keep = C;
        uint32_t n; uint8_t *f = mx_read_file(p, &n); uint32_t g = rt_guest_alloc(n); memcpy(HP(g), f, n); free(f);
        C.r[3] = g; C.r[4] = n; C.r[5] = rt_guest_strdup(p); C.r[6] = 0;
        dyld_func(plug_idx("__dyld_link_module"));
        uint32_t mod = C.r[3], hdr = mod ? IMGV(mod - 1).header : 0;
        memset(HP(g), 0xEE, n);				/* nothing may still point into the file */
        C.r[3] = mod; C.r[4] = rt_guest_strdup(sym);
        uint32_t fn = mod ? module_symbol(hdr, sym) : 0;
        uint32_t a[2] = {arg ? rt_guest_strdup(arg) : 0, arg && strchr(arg, '/') ? rt_guest_strdup(strchr(arg, '/') + 1) : 0};
        uint32_t r = fn ? rt_guest_call(fn, 2, a) : 0;
        fprintf(stderr, "PLUG %s: module %u header %08x %s at %08x -> %d (flat name now %08x)\n", strrchr(p, '/') + 1, mod, hdr, sym, fn, (int)r, find_export(sym));
        C = keep;
    }
}
#endif
static void dyld_func(int idx) {
    const char *name = IMG_DYLD_FUNCS[idx];
    if (rt_trace == 1) rt_log("[dyld] %s(%08x, %08x, %08x)\n", name, C.r[3], C.r[4], C.r[5]);
    if (!strcmp(name, "__dyld_make_delayed_module_initializer_calls")) {
        call_inits();
#ifdef RT_PLUGTEST	/* host test of run-time plug-in loading: RT_PLUGS="bundle:symbol:string argument ..." through the real entry points */
        rt_plugtest();
#endif
        return;
    }
    if (!strcmp(name, "__dyld_image_count")) { C.r[3] = vis_count(); return; }
    if (!strcmp(name, "__dyld_get_image_header")) { uint32_t i = vis_index(C.r[3]); C.r[3] = i < nimages() ? IMGV(i).header : 0; return; }
    if (!strcmp(name, "__dyld_get_image_vmaddr_slide")) { C.r[3] = 0; return; }
    if (!strcmp(name, "__dyld_get_image_name")) {
        uint32_t i = vis_index(C.r[3]);
        if (i >= nimages()) { C.r[3] = 0; return; }
        if (!image_name_ptr[i]) image_name_ptr[i] = rt_guest_strdup(IMGV(i).name);
        C.r[3] = image_name_ptr[i];
        return;
    }
    if (!strcmp(name, "__dyld_register_func_for_link_module")) {
        if (n_link_module_funcs < 16) link_module_funcs[n_link_module_funcs++] = C.r[3];
        return;
    }
    if (!strcmp(name, "__dyld_register_func_for_add_image")) {
        uint32_t fn = C.r[3];
        if (n_add_image_funcs < 32) add_image_funcs[n_add_image_funcs++] = fn;
        for (uint32_t i = 0; i < nimages(); i++) {
            if (img_is_hidden(i)) continue;
            uint32_t a[2] = {IMGV(i).header, 0};
            rt_guest_call(fn, 2, a);
        }
        return;
    }
    if (!strcmp(name, "__dyld__NSGetExecutablePath")) {
        const char *p = rt_exec_path;
        uint32_t buf = C.r[3], szp = C.r[4];
        uint32_t need = (uint32_t)strlen(p) + 1;
        if (L32(szp) < need) { S32(szp, need); C.r[3] = (uint32_t)-1; return; }
        memcpy(HP(buf), p, need);
        C.r[3] = 0;
        return;
    }
    if (!strcmp(name, "__dyld_image_containing_address")) {
        uint32_t a = C.r[3];
        C.r[3] = 0;
        for (unsigned i = 0; i < N_IMG_SEGS; i++)
            if (a >= IMG_SEGS[i].vmaddr && a < IMG_SEGS[i].vmaddr + IMG_SEGS[i].vmsize && IMG_SEGS[i].vmaddr) C.r[3] = 1;
        for (int i = 0; i < nmx; i++) if (mx_has(&mx[i], a)) C.r[3] = 1;
        return;
    }
    if (!strcmp(name, "__dyld_lookup_and_bind") || !strcmp(name, "__dyld_lookup_and_bind_fully") ||
        !strcmp(name, "__dyld_lookup_and_bind_objc")) {
        uint32_t p4 = C.r[4], p5 = C.r[5], a = mx_need_addr(find_export((const char *)HP(C.r[3])));
        C.r[4] = p4; C.r[5] = p5;
        if (C.r[4]) S32(C.r[4], a);
        if (C.r[5]) S32(C.r[5], 0);
        return;
    }
    if (!strcmp(name, "__dyld_lookup_and_bind_with_hint")) {
        uint32_t p5 = C.r[5], p6 = C.r[6], a = mx_need_addr(find_export((const char *)HP(C.r[3])));
        C.r[5] = p5; C.r[6] = p6;
        if (C.r[5]) S32(C.r[5], a);
        if (C.r[6]) S32(C.r[6], 0);
        return;
    }
    if (!strcmp(name, "__dyld_NSLookupAndBindSymbol") || !strcmp(name, "__dyld_NSLookupAndBindSymbolWithHint")) {
        uint32_t a = mx_need_addr(find_export((const char *)HP(C.r[3])));
        C.r[3] = a;
        return;
    }
    if (!strcmp(name, "__dyld_NSLookupSymbolInModule") && C.r[3] && C.r[3] <= nimages() &&
        !strncmp((const char *)HP(C.r[4]), "__mh_", 5)) {	/* a module's own Mach-O header */
        C.r[3] = IMGV(C.r[3] - 1).header;
        return;
    }
    if (!strcmp(name, "__dyld_NSLookupSymbolInImage") || !strcmp(name, "__dyld_NSLookupSymbolInModule")) {
        /* bundles export the same names (every Dock extra has _DocklingInit): look in that module first */
        const char *sym = (const char *)HP(C.r[4]);
        uint32_t a = 0;
        if (name[23] == 'M' ? (C.r[3] && C.r[3] <= nimages()) : 1) {
            uint32_t hdr = name[23] == 'M' ? IMGV(C.r[3] - 1).header : C.r[3];
            a = module_symbol(hdr, sym);
        }
        a = mx_need_addr(a ? a : find_export(sym));
        C.r[3] = a;
        return;
    }
    if (!strcmp(name, "__dyld_NSIsSymbolNameDefined") || !strcmp(name, "__dyld_NSIsSymbolNameDefinedWithHint")) {
        C.r[3] = find_export((const char *)HP(C.r[3])) != 0;
        return;
    }
    if (!strcmp(name, "__dyld_NSIsSymbolNameDefinedInImage")) {
        C.r[3] = find_export((const char *)HP(C.r[4])) != 0;
        return;
    }
    if (!strcmp(name, "__dyld_NSAddressOfSymbol")) { return; }  /* NSSymbol handle == address */
    if (!strcmp(name, "__dyld_NSNameOfModule") || !strcmp(name, "__dyld_NSLibraryNameForModule")) {	/* Dec 23: Java asks (Applet Launcher quit at start) */
        uint32_t i = C.r[3] - 1;	/* module handle == image number + 1 */
        if (i >= nimages()) { C.r[3] = 0; return; }
        if (!image_name_ptr[i]) image_name_ptr[i] = rt_guest_strdup(IMGV(i).name);
        C.r[3] = image_name_ptr[i];
        return;
    }
    if (!strcmp(name, "__dyld_NSModuleForSymbol")) {
        uint32_t a = C.r[3];
        C.r[3] = 1;
        for (int i = 0; i < nmx; i++)
            if (mx_has(&mx[i], a))
                for (uint32_t v = 0; v < nimages(); v++) if (IMGV(v).header == mx[i].header) C.r[3] = v + 1;
        return;
    }
    if (!strcmp(name, "__dyld_bind_fully_image_containing_address")) { C.r[3] = 1; return; } /* all pre-bound */
    if (!strcmp(name, "__dyld_launched_prebound") || !strcmp(name, "__dyld_all_twolevel_modules_prebound")) { C.r[3] = 1; return; }
    if (!strncmp(name, "__dyld_fork_", 12) || !strcmp(name, "__dyld_install_handlers") ||
        !strcmp(name, "__dyld_moninit") || !strcmp(name, "__dyld_register_func_for_remove_image") ||
        !strcmp(name, "__dyld_register_func_for_unlink_module") ||
        !strcmp(name, "__dyld_register_func_for_replace_module") || !strcmp(name, "__dyld_install_link_edit_symbol_handlers")) {
        C.r[3] = 0;
        return;
    }
    if (!strcmp(name, "__dyld_mod_term_funcs")) { C.r[3] = 0; return; }
    if (!strcmp(name, "__dyld_link_module") || !strcmp(name, "__dyld_unlink_module")) {
        /* NSLinkModule(ofi, moduleName, options) -> _dyld_link_module(object_addr, object_size, moduleName, opts).
         * Bundles are translated ahead of time (see .libs): find this one by name; its classes were
         * registered with objc through the add-image callbacks at start-up. */
        if (name[7] == 'u') { mx_unlink(C.r[3]); C.r[3] = 1; return; }
        const char *mod = C.r[5] ? (const char *)HP(C.r[5]) : "";
        char want[1024], have[1024];
        fw_canon(mod, want);
        size_t ml = strlen(want);
        for (uint32_t i = 0; i < nimages(); i++) {
            fw_canon(IMGV(i).name, have);
            size_t hl = strlen(have);
            if (!strcmp(have, want) || (ml > hl && !strcmp(want + ml - hl, have)) || (hl > ml && ml && !strcmp(have + hl - ml, want))) {
                if (img_is_hidden(i)) {		/* first link: the image appears, as dyld would add it */
                    img_hidden[i] = 0;
                    for (int k = 0; k < n_add_image_funcs; k++) {
                        uint32_t a[2] = {IMGV(i).header, 0};
                        rt_guest_call(add_image_funcs[k], 2, a);
                    }
                    for (int k = 0; k < n_link_module_funcs; k++) {
                        uint32_t a[1] = {i + 1};
                        rt_guest_call(link_module_funcs[k], 1, a);
                    }
                }
                mx_link_again(i + 1);
                C.r[3] = i + 1;	/* NSModule */
                return;
            }
        }
        {
            char keep[1024]; snprintf(keep, sizeof keep, "%s", mod);	/* the callbacks run guest code */
            uint32_t m = mx_load_running(keep, C.r[3], C.r[4], 1);
            if (!m) rt_log("[cheetah-rt] %s: NSLinkModule(\"%s\"): not in this translation, and could not be loaded\n", rt_exec_path, keep);
            C.r[3] = m;
        }
        return;
    }
    if (!strcmp(name, "__dyld_link_edit_error")) {	/* NSLinkEditError(&c, &errno, &file, &msg): no error text */
        uint32_t zero = C.r[4];			/* *errorNumber = 0 doubles as an empty string */
        if (C.r[3]) S32(C.r[3], 0);
        if (C.r[4]) S32(C.r[4], 0);
        if (C.r[5]) S32(C.r[5], zero);
        if (C.r[6]) S32(C.r[6], zero);
        return;
    }
    if (!strcmp(name, "__dyld_NSAddLibrary") || !strcmp(name, "__dyld_NSAddLibraryWithSearching") ||
        !strcmp(name, "__dyld_NSAddImage")) {
        /* Everything was translated ahead of time: a run-time load succeeds if that image is part
         * of this program. Otherwise record it so the next translation includes it. */
        const char *asked = (const char *)HP(C.r[3]);
        char resolved[1024];
        const char *tries[2] = {asked, resolve_links(asked, resolved) ? resolved : 0};
        for (int t = 0; t < 2 && tries[t]; t++) {	/* as asked, then with its symlinks followed */
            const char *path = tries[t];
            size_t pl = strlen(path);
            char want[1024], have[1024];
            fw_canon(path, want);
            for (uint32_t i = 0; i < nimages(); i++) {
                const char *n = IMGV(i).name;
                size_t nl = strlen(n);
                if (!strcmp(n, path) || (pl >= nl && !strcmp(path + pl - nl, n)) || (nl >= pl && !strcmp(n + nl - pl, path)) ||
                    (fw_canon(n, have), !strcmp(have, want))) {
                    mx_need_addr(IMGV(i).header);
                    C.r[3] = strcmp(name, "__dyld_NSAddImage") ? 1 : IMGV(i).header;
                    return;
                }
            }
        }
        char path[1024]; snprintf(path, sizeof path, "%s", tries[1] ? tries[1] : asked);
        int whole = !strcmp(name, "__dyld_NSAddImage");
        uint32_t m = path[0] == '/' ? mx_load_running(path, 0, 0, 0) : 0;
        if (m) { C.r[3] = whole ? IMGV(m - 1).header : 1; return; }
        rt_log("[cheetah-rt] %s: %s(\"%s\"): not in this translation\n", rt_exec_path, name, path);
#ifdef ROOTS_PATH
        { char lp[1024]; snprintf(lp, sizeof lp, "%.*s.libs", (int)(strlen(ROOTS_PATH) - 6), ROOTS_PATH);
          FILE *lf = fopen(lp, "a"); if (lf) { fprintf(lf, "%s\n", path); fclose(lf); } }
#endif
        C.r[3] = 0;
        return;
    }
    rt_fatal("pseudo-dyld: %s not implemented", name);
}

static void hostcall(uint32_t addr) {
    uint32_t id = (addr - HOSTCALL_BASE) / 4;
    if (id == 0) rt_fatal("lazy binder called (lazy pointer not pre-bound) r11=0x%08x", C.r[11]);
    if (id == 1) {
        /* int _dyld_func_lookup(const char *name, unsigned long *address) */
        const char *name = (const char *)HP(C.r[3]);
        C.r[3] = 0;
        for (int i = 0; IMG_DYLD_FUNCS[i]; i++) {
            if (!strcmp(IMG_DYLD_FUNCS[i], name)) {
                S32(C.r[4], HOSTCALL_BASE + 4 * (2 + i));
                C.r[3] = 1;
                break;
            }
        }
        if (!C.r[3]) { rt_log("[dyld] unknown func lookup %s\n", name); S32(C.r[4], 0); }
    } else if (ppcx_app && id >= MX_MISSING_FIRST && id < MX_MISSING_FIRST + mx_nmissing) {
        rt_fatal("%s called %s, which Mac OS X 10.0 does not have", rt_exec_path, mx_missing[id - MX_MISSING_FIRST]);
    } else if (id >= 2 && id < IMG_MISSING_FIRST) {
        dyld_func(id - 2);
    } else if (id >= IMG_MISSING_FIRST) {
        rt_fatal("call to unresolved symbol %s", IMG_MISSING[id - IMG_MISSING_FIRST]);
    } else if (addr == RET_MAGIC) {
        rt_fatal("RET_MAGIC called");
    }
    C.ret = C.lr;
}

/* ------------------------------------------------------------------ startup */
const char *rt_exec_path = "/bin/unknown";

#ifdef TINYLIBC
void rt_host_map_shared(uint32_t addr, uint32_t size, uint32_t off);	/* i386/rt_host_i386.c */
void rt_host_map_shared_done(void);
#endif
static void load_image(void) {
    const uint8_t *blob = rt_host_image_blob();
    /* map everything first, then copy: segments that share a page (PEF code + data sections of a small container)
     * would otherwise be wiped by the next segment's fresh anonymous mapping (IE's MS Internet Library#7d460 code
     * was all zeros, so rt_cfm_redirect could not find it) */
    for (unsigned i = 0; i < N_IMG_SEGS; i++) {
        const struct rt_seg *s = &IMG_SEGS[i];
        if (s->vmsize && s->prot) rt_guest_map_fixed(s->vmaddr, s->vmsize, 3);
    }
    for (unsigned i = 0; i < N_IMG_SEGS; i++) {
        const struct rt_seg *s = &IMG_SEGS[i];
#ifdef TINYLIBC
        /* a piece of a library that is in the shared file (tools/recomp/shared/slim_image.py): its pages come from there when they are first
         * used and stay one copy for all programs; a page this program writes to becomes its own */
        if (s->vmsize && s->prot && (s->off & 0x80000000u)) { rt_host_map_shared(s->vmaddr, s->filesize, s->off & 0x7fffffffu); continue; }
#endif
        if (s->vmsize && s->prot) memcpy(HP(s->vmaddr), blob + s->off, s->filesize);
    }
#ifdef TINYLIBC
    rt_host_map_shared_done();
#endif
    /* Open Transport's code is read-only on a real Mac. Something in IE's run writes a heap address into OT's __TEXT
     * (0x706537a8) and links a stack slot into OT's lists; here the page is writable, so the damage only shows when OT
     * shuts down (boots 41-51). Write-protect it so the bad store faults on the spot and the crash report names it. */
    for (unsigned i = 0; i < N_IMG_SEGS; i++) {
        const struct rt_seg *s = &IMG_SEGS[i];
        if (s->vmsize && !strcmp(s->name, "OT:__TEXT")) {
            int r = mprotect(HP(s->vmaddr), s->vmsize, 5 /* PROT_READ | PROT_EXEC */);
            rt_log("[cheetah-rt] OT __TEXT %08x+%x write-protected (%d)\n", s->vmaddr, s->vmsize, r);
        }
    }
}

static uint32_t push_strings(uint32_t *sp, int n, char **v, uint32_t *out) {
    for (int i = 0; i < n; i++) {
        size_t len = strlen(v[i]) + 1;
        *sp -= (uint32_t)len;
        memcpy(HP(*sp), v[i], len);
        out[i] = *sp;
    }
    return *sp;
}

/* Dec 19: set when this process is Internet Explorer (LaunchCFMApp argv names it): its web connections go to
 * WebBridge (bridge_posix.c, connect), so IE needs no proxy setting -- nothing for a TenLives user to configure. */
int rt_ie_process;

/* Dec 19: media keys for iTunes. 10.0 has no play/next/previous key events and iTunes 1.1 has no AppleScript, so the
 * kernel queues the keys (kern.cheetah_media) and, inside iTunes, this runtime turns each one into the keystroke
 * iTunes itself uses -- Space (play/pause), Command-Right (next song), Command-Left (previous song) -- posted to its
 * own Carbon event queue, so it works while iTunes is in the background. mach_darwin1.c polls while iTunes waits. */
int rt_itunes_process;
volatile uint32_t rt_media_pending;
int rt_media_check(void) {
    extern long long tiny_sc(long n, ...); extern int tiny_err;
    int name[2] = { 1 /* CTL_KERN */, 63 }, m = 0; uint32_t len = sizeof m;
    tiny_sc(202L, (uint32_t)(uintptr_t)name, 2, (uint32_t)(uintptr_t)&m, (uint32_t)(uintptr_t)&len, 0, 0);
    if (tiny_err || len != sizeof m) return 0;
    if (m & 7) rt_media_pending |= (uint32_t)(m & 7);
    return (m & 7) != 0;	/* Dec 20: only new keys interrupt a wait (pending ones made iTunes spin forever) */
}
static void media_key(uint32_t fc, uint32_t fs, uint32_t fp, uint32_t fr, uint32_t q, uint32_t kind, uint8_t ch, uint32_t code, uint32_t mods) {
    static uint32_t out, v32; static uint8_t v8[4];
    out = 0;
    C.f[1].d = 0.0;					/* EventTime when (f1; r6/r7 are its GPR shadow) */
    uint32_t a[7] = { 0, 0x6b657962u /* 'keyb' */, kind, 0, 0, 1 /* kEventAttributeUserEvent */, (uint32_t)(uintptr_t)&out };
    if (rt_guest_call(fc, 7, a)) return;
    uint32_t ev = __builtin_bswap32(out);
    if (!ev) return;
    v8[0] = ch;
    uint32_t p1[5] = { ev, 0x6b636872u /* kEventParamKeyMacCharCodes 'kchr' */, 0x54455854u /* 'TEXT' */, 1, (uint32_t)(uintptr_t)v8 };
    rt_guest_call(fs, 5, p1);
    v32 = __builtin_bswap32(code);
    uint32_t p2[5] = { ev, 0x6b636f64u /* kEventParamKeyCode 'kcod' */, 0x6d61676eu /* typeUInt32 'magn' */, 4, (uint32_t)(uintptr_t)&v32 };
    rt_guest_call(fs, 5, p2);
    static uint32_t m32; m32 = __builtin_bswap32(mods);
    uint32_t p3[5] = { ev, 0x6b6d6f64u /* kEventParamKeyModifiers 'kmod' */, 0x6d61676eu, 4, (uint32_t)(uintptr_t)&m32 };
    rt_guest_call(fs, 5, p3);
    uint32_t p4[3] = { q, ev, 1 /* kEventPriorityStandard */ };
    rt_guest_call(fp, 3, p4);
    uint32_t p5[1] = { ev };
    rt_guest_call(fr, 1, p5);
}
void rt_media_post(void) {
    uint32_t m = rt_media_pending;
    if (!m) return;
    rt_media_pending = 0;
    static uint32_t fc, fs, fp, fr, fq; static int looked;
    if (!looked) {
        looked = 1;
        fc = find_export("_CreateEvent"); fs = find_export("_SetEventParameter"); fp = find_export("_PostEventToQueue");
        fr = find_export("_ReleaseEvent"); fq = find_export("_GetMainEventQueue");
        rt_log("[media] CreateEvent %08x SetEventParameter %08x PostEventToQueue %08x ReleaseEvent %08x GetMainEventQueue %08x\n", fc, fs, fp, fr, fq);
    }
    if (!fc || !fs || !fp || !fr || !fq) return;
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    uint32_t q = rt_guest_call(fq, 0, 0);
    static const struct { uint8_t ch; uint32_t code, mods; const char *what; } k[3] = {
        { ' ', 49, 0, "play/pause (Space)" }, { 0x1d, 124, 0x0100, "next song (Command-Right)" }, { 0x1c, 123, 0x0100, "previous song (Command-Left)" } };
    for (int i = 0; i < 3; i++) {
        if (!(m & (1u << i))) continue;
        rt_log("[media] %s -> iTunes\n", k[i].what);
        media_key(fc, fs, fp, fr, q, 1 /* kEventRawKeyDown */, k[i].ch, k[i].code, k[i].mods);
        media_key(fc, fs, fp, fr, q, 3 /* kEventRawKeyUp */, k[i].ch, k[i].code, k[i].mods);
    }
    C = saved;
}

/* Dec 20: two-finger scrolling in Carbon apps. Cocoa apps (TextEdit) scroll by themselves; Carbon apps of 2001
 * (Finder, iTunes...) ignore scroll-wheel events. The kernel logs every scroll step with the pointer position
 * (kern.cheetah_scroll, sysctl 66); while a Carbon app waits for events, mach_darwin1.c checks that log, and at the
 * next mach_msg this finds the app's window and scroll bar under the pointer and clicks the bar's up / down (left /
 * right) arrow for it -- one posted mouse-down + mouse-up per line, handled by the app's own scroll-bar code.
 * Off: /Library/TenLives/no-carbon-scroll. Log: "[scroll] ..." */
int rt_carbon_scroll = -1;			/* -1 not decided yet, 0 off (Cocoa / no Carbon / switched off), 1 on */
volatile int rt_scroll_pending;
static int scroll_seen = -1;
static uint32_t rt_synth_ctl; static int rt_synth_part, rt_synth_n, rt_synth_left;	/* the scroll click in flight */
static long rt_synth_sec, rt_synth_usec;					/* posted at (a real click 1 s later is not ours) */
static int rt_synth_vert, rt_synth_from;					/* up / down?, and the scroll step before it (rt_scroll.c) */
static struct { uint32_t FindWindow, FindControl, GetPort, SetPort, SetPortWindowPort, GlobalToLocal, LocalToGlobal,
                GetControlBounds, GetWindowPortBounds, CreateEvent, SetEventParameter, PostEventToQueue, ReleaseEvent,
                GetMainEventQueue, IsWindowHilited, RunInMode, SetOrigin; } cs;
#define RT_SCROLL_READ
#include "rt_scroll.c"
#undef RT_SCROLL_READ
static void sm_take(void);
int rt_scroll_decide(void) {
    if (rt_carbon_scroll >= 0) return rt_carbon_scroll;
    if (find_export("_NSApplicationMain")) { rt_carbon_scroll = 0; return 0; }	/* AppKit: scrolls itself */
    cs.FindWindow = find_export("_FindWindow"); cs.FindControl = find_export("_FindControl");
    cs.GetPort = find_export("_GetPort"); cs.SetPort = find_export("_SetPort");
    cs.SetPortWindowPort = find_export("_SetPortWindowPort"); cs.GlobalToLocal = find_export("_GlobalToLocal");
    cs.LocalToGlobal = find_export("_LocalToGlobal"); cs.GetControlBounds = find_export("_GetControlBounds");
    cs.GetWindowPortBounds = find_export("_GetWindowPortBounds"); cs.CreateEvent = find_export("_CreateEvent");
    cs.SetEventParameter = find_export("_SetEventParameter"); cs.PostEventToQueue = find_export("_PostEventToQueue");
    cs.ReleaseEvent = find_export("_ReleaseEvent"); cs.GetMainEventQueue = find_export("_GetMainEventQueue");
    cs.IsWindowHilited = find_export("_IsWindowHilited"); cs.RunInMode = find_export("_CFRunLoopRunInMode"); cs.SetOrigin = find_export("_SetOrigin");
    const uint32_t *f = &cs.FindWindow;
    static int tries;
    for (unsigned i = 0; i < sizeof cs / 4; i++)
        if (!f[i]) { if (++tries > 40) rt_carbon_scroll = 0; return -1; }	/* Carbon not loaded (yet): decide later; daemons give up */
    int fd = open("/Library/TenLives/no-carbon-scroll", 0, 0);
    if (fd >= 0) { close(fd); rt_carbon_scroll = 0; return 0; }
    rt_carbon_scroll = 1;
    { static int32_t b[4 + FINE_N * 5]; scroll_is_fine = scroll_fine(b); }
    sm_take();
    rt_log("[scroll] Carbon app: two fingers scroll it (%s)\n", scroll_is_fine ? "fine steps" : "whole lines");
    return 1;
}
static int scroll_read(int32_t *buf) {			/* {seq, 32 x {seq, lines, cols, x, y}} */
    extern long long tiny_sc(long n, ...); extern int tiny_err;
    int name[2] = { 1 /* CTL_KERN */, 66 }; uint32_t len = 4 + 32 * 20;
    tiny_sc(202L, (uint32_t)(uintptr_t)name, 2, (uint32_t)(uintptr_t)buf, (uint32_t)(uintptr_t)&len, 0, 0);
    return !tiny_err && len == 4 + 32 * 20;
}
/* Dec 21: is a menu (menu bar, pop-up, contextual) being tracked right now? Then scrolling must not touch the app:
 * interrupting its waits and calling FindWindow/SetPort/posting clicks inside the menu's own tracking loop froze
 * Finder and the Dock (contextual menu stopped following the pointer). GetMenuTrackingData(NULL) = noErr while the
 * user is in a menu. */
int rt_carbon_menu_open(void) {
    static uint32_t gmtd; static int tried;
    if (!tried) { tried = 1; gmtd = find_export("_GetMenuTrackingData"); }
    if (!gmtd) return 0;
    static uint8_t data[64];
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    uint32_t a[2] = { 0, (uint32_t)(uintptr_t)data };
    int32_t r = (int32_t)rt_guest_call(gmtd, 2, a);
    C = saved;
    return r == 0;
}
/* Dec 22: where the app may be called from inside its own mach_msg: only in the run loop's wait for events. Posting a click from any other message
 * (a wake-up, a request: CoreFoundation holds its run loop lock there) came back to the run loop, which waited for that lock forever -- Internet
 * Explorer froze while scrolling. The wait is mach_msg called at __CFRunLoopRun + 0x300 (CFRunLoopRunInMode + 0x648), from HIToolbox. */
int rt_scroll_spot(void) {
    if (rt_carbon_scroll != 1 || !cs.RunInMode) return 0;
    uint32_t f = L32(C.r[1]); if (!f || L32(f + 8) != cs.RunInMode + 0x64c) return 0;
    f = L32(f); if (!f) return 0; uint32_t l = L32(f + 8); return l > cs.RunInMode && l < cs.RunInMode + 0xf8;
}
/* Our clicks on their way to the app. One at a time: while Internet Explorer was busy with a page, a new one was posted for every movement; the
 * first became smooth scrolling, the others came more than a second late, counted as real clicks on the arrow and the page ran away (Dec 22:
 * 2000 pixels for a small movement). What the fingers do meanwhile stays in the kernel's list, sm_run takes it from there. */
static int rt_synth_out; static uint32_t rt_synth_last; static int rt_synth_gv, rt_synth_gh;	/* the last one: control and place */
static int sm_again(void);
static double rt_synth_age(void) { struct timeval tv; gettimeofday(&tv, 0); return (tv.tv_sec - rt_synth_sec) * 1000.0 + (tv.tv_usec - rt_synth_usec) / 1000.0; }
static int rt_synth_wait(void) { if (rt_synth_out <= 0) return 0; double a = rt_synth_age(); return a >= 0 && a < 3000; }	/* 3 s: the app may have thrown it away */
static int rt_synth_take(uint32_t ctl) {			/* is the click on this control one of ours? */
    if (rt_synth_out <= 0 || !rt_synth_ctl) return 0; double a = rt_synth_age(); if (a < 0 || a > 10000) { rt_synth_out = 0; rt_synth_ctl = 0; return 0; }
    if (ctl != rt_synth_ctl) return 0; if (--rt_synth_out == 0) rt_synth_ctl = 0; return 1;
}
int rt_scroll_check(void) {				/* receive slices: new scroll steps? */
    if (rt_carbon_scroll != 1 || rt_synth_wait()) return 0;
    if (sm_again()) { rt_scroll_pending = 1; return 1; }	/* rt_scroll.c: the rest of a long way */
    static int32_t b[4 + FINE_N * 5];
    if (scroll_is_fine ? !scroll_fine(b) : !scroll_read(b)) return 0;
    if (scroll_seen < 0) { scroll_seen = b[0]; return 0; }	/* older steps were for someone else */
    if (b[0] == scroll_seen) return 0;
    if (scroll_is_fine) {				/* fingers that landed or lifted are no movement */
        int mv = 0; for (int s = b[0] - scroll_seen > FINE_N ? b[0] - FINE_N + 1 : scroll_seen + 1; s <= b[0]; s++) { const int32_t *e = &b[4 + 5 * (s & (FINE_N - 1))]; if (e[0] == s && (e[1] == 1 || e[1] == 4)) mv = 1; }
        if (!mv) { scroll_seen = b[0]; return 0; }
    }
    /* no guest code here: this runs INSIDE the app's own mach_msg (between receive slices); a Carbon call from here
     * (the menu check) broke the outer request -- Finder crashed in Security at launch, later waited forever. The
     * menu check happens at the retry's mach_msg entry (rt_scroll_handle), where calling the app is safe. */
    rt_scroll_pending = 1;
    return 1;
}
static uint32_t pt_pack(int v, int h) { return ((uint32_t)(uint16_t)v << 16) | (uint16_t)h; }
static int cs_findcontrol(uint32_t win, int v, int h, uint32_t *ctl) {	/* part code at a local point */
    static uint32_t out; out = 0;
    uint32_t a[3] = { pt_pack(v, h), win, (uint32_t)(uintptr_t)&out };
    int part = (int16_t)rt_guest_call(cs.FindControl, 3, a);
    *ctl = __builtin_bswap32(out);
    return *ctl ? part : 0;
}
static void cs_click(int v, int h) {			/* global point: mouse down + up */
    static uint32_t out, loc, cnt, mods; static uint16_t btn;
    uint32_t q = rt_guest_call(cs.GetMainEventQueue, 0, 0);
    for (int kind = 1; kind <= 2; kind++) {		/* kEventMouseDown, kEventMouseUp */
        out = 0; C.f[1].d = 0.0;
        uint32_t a[7] = { 0, 0x6d6f7573u /* 'mous' */, (uint32_t)kind, 0, 0, 1 /* kEventAttributeUserEvent */, (uint32_t)(uintptr_t)&out };
        if (rt_guest_call(cs.CreateEvent, 7, a)) return;
        uint32_t ev = __builtin_bswap32(out);
        if (!ev) return;
        loc = __builtin_bswap32(pt_pack(v, h)); btn = __builtin_bswap16(1); cnt = __builtin_bswap32(1); mods = 0;
        uint32_t p1[5] = { ev, 0x6d6c6f63u /* 'mloc' */, 0x51447074u /* 'QDpt' */, 4, (uint32_t)(uintptr_t)&loc };
        uint32_t p2[5] = { ev, 0x6d62746eu /* 'mbtn' */, 0x6d62746eu /* typeMouseButton 'mbtn' */, 2, (uint32_t)(uintptr_t)&btn };
        uint32_t p3[5] = { ev, 0x63636e74u /* 'ccnt' */, 0x6d61676eu /* typeUInt32 'magn' */, 4, (uint32_t)(uintptr_t)&cnt };
        uint32_t p4[5] = { ev, 0x6b6d6f64u /* 'kmod' */, 0x6d61676eu, 4, (uint32_t)(uintptr_t)&mods };
        rt_guest_call(cs.SetEventParameter, 5, p1); rt_guest_call(cs.SetEventParameter, 5, p2);
        rt_guest_call(cs.SetEventParameter, 5, p3); rt_guest_call(cs.SetEventParameter, 5, p4);
        uint32_t p5[3] = { q, ev, 1 /* kEventPriorityStandard */ };
        rt_guest_call(cs.PostEventToQueue, 3, p5);
        uint32_t p6[1] = { ev }; rt_guest_call(cs.ReleaseEvent, 1, p6);
    }
}
/* a scroll bar of this direction? (a pop-up menu or slider answers with the same part codes) */
static int cs_is_bar(uint32_t ctl, int vertical) {
    static int16_t r[4]; uint32_t b[2] = { ctl, (uint32_t)(uintptr_t)r }; rt_guest_call(cs.GetControlBounds, 2, b);
    int h = (int16_t)__builtin_bswap16(r[2]) - (int16_t)__builtin_bswap16(r[0]), w = (int16_t)__builtin_bswap16(r[3]) - (int16_t)__builtin_bswap16(r[1]);
    return vertical ? w <= 20 && h > 2 * w : h <= 20 && w > 2 * h;
}
static int sm_browser(uint32_t win, uint32_t ctl, int vertical);
/* one axis: the scroll bar under / right of (or below) the pointer, then n clicks on its arrow (part 20 up/left,
 * 21 down/right) */
static void cs_scroll_axis(uint32_t win, int lv, int lh, int vertical, int n) {
    static int16_t pr[4];					/* port bounds: top, left, bottom, right */
    uint32_t a[2] = { win, (uint32_t)(uintptr_t)pr };
    rt_guest_call(cs.GetWindowPortBounds, 2, a);
    int top = (int16_t)__builtin_bswap16(pr[0]), left = (int16_t)__builtin_bswap16(pr[1]),
        bottom = (int16_t)__builtin_bswap16(pr[2]), right = (int16_t)__builtin_bswap16(pr[3]);
    uint32_t ctl = 0; int part = 0;
    cs_findcontrol(win, lv, lh, &ctl); if (ctl && sm_browser(win, ctl, vertical)) return; ctl = 0;	/* a list of the Data Browser */
    /* 1. on the pointer's row (column), towards the right (bottom) edge; 2. rows further and further away, still from the pointer on: a list with a
     * title above, a page shorter than its panel; 3. the whole window, for a window with one list whose pointer is right of (below) it */
    for (int pass = 0; pass < 2 && !part; pass++) {
        int span = vertical ? bottom - top : right - left, end = vertical ? right : bottom;
        for (int k = 0; k <= 2 * (span / 24 + 1) && !part; k++) {
            int d = ((k + 1) / 2) * 24 * (k & 1 ? 1 : -1), row = (vertical ? lv : lh) + d; if (row < (vertical ? top : left) || row >= (vertical ? bottom : right)) continue;
            for (int c = pass ? (vertical ? left : top) : (vertical ? lh : lv); c < end && !part; c += k ? 7 : 4) {
                part = vertical ? cs_findcontrol(win, row, c, &ctl) : cs_findcontrol(win, c, row, &ctl);
                if (part < 20 || (part > 23 && part != 129) || !cs_is_bar(ctl, vertical)) part = 0;
            }
        }
    }
    if (!part) { static int said; if (said++ < 5) rt_log("[scroll] no scroll bar near (%d, %d)\n", lh, lv); return; }
    static int16_t cr[4]; uint32_t b[2] = { ctl, (uint32_t)(uintptr_t)cr };
    rt_guest_call(cs.GetControlBounds, 2, b);
    int ct = (int16_t)__builtin_bswap16(cr[0]), cl = (int16_t)__builtin_bswap16(cr[1]),
        cb = (int16_t)__builtin_bswap16(cr[2]), cr2 = (int16_t)__builtin_bswap16(cr[3]);
    int want = n > 0 ? 20 : 21;
    /* Dec 21: posted arrow clicks alone never scrolled: Finder's HandleControlClick tracks the REAL pointer and
     * button (the pointer is over the content, the button is up), so it decided the click left the arrow. Now one
     * click goes to the up/left arrow (part 20, which Finder's scroll bars always answer; their down arrow area
     * answered 0) and rt_scroll_hcc(), patched in before Finder's HandleControlClick calls (Finder.cpatch), runs
     * Finder's own scroll action for the wanted direction n times instead of tracking the mouse. Apps without that
     * patch get the plain clicks as before. */
    int av = 0, ah = 0, found = 0;
    uint32_t c2;
    for (int k = 0; k < 2 && !found; k++) {
        int p = k == 0 ? want : 20;
        if (vertical) { for (int v = ct + 1; v < cb && !found; v += 2) if (cs_findcontrol(win, v, (cl + cr2) / 2, &c2) == p && c2 == ctl) { av = v; ah = (cl + cr2) / 2; found = p; } }
        else { for (int h = cl + 1; h < cr2 && !found; h += 2) if (cs_findcontrol(win, (ct + cb) / 2, h, &c2) == p && c2 == ctl) { av = (ct + cb) / 2; ah = h; found = p; } }
    }
    if (!found) { static int said; if (said++ < 5) rt_log("[scroll] scroll bar without arrows\n"); return; }
    static uint32_t gp; gp = __builtin_bswap32(pt_pack(av, ah));
    uint32_t c[1] = { (uint32_t)(uintptr_t)&gp }; rt_guest_call(cs.LocalToGlobal, 1, c);
    uint32_t g = __builtin_bswap32(gp);
    int gv = (int16_t)(g >> 16), gh = (int16_t)(g & 0xffff);
    if (n < 0) n = -n;
    if (n > 8) n = 8;
    if (rt_synth_ctl != ctl) rt_synth_out = 0; rt_synth_out++;
    rt_synth_ctl = ctl; rt_synth_part = want; rt_synth_n = n; rt_synth_left = 3;	/* for rt_scroll_hcc */
    rt_synth_vert = vertical;
    { struct timeval tv; gettimeofday(&tv, 0); rt_synth_sec = (long)tv.tv_sec; rt_synth_usec = (long)tv.tv_usec; }
    rt_synth_last = ctl; rt_synth_gv = gv; rt_synth_gh = gh;
    cs_click(gv, gh);
    static int said; if (said++ < 20) rt_log("[scroll] %d line(s) %s: click on part %d at (%d, %d)\n", n, want == 20 ? "up/left" : "down/right", found, gh, gv);
}
#include "rt_scroll.c"
/* Finder.cpatch, before its HandleControlClick(control r3, point r4, modifiers r5, action r6) calls: our posted
 * click on that control -> Finder's scroll action proc n times with the wanted part, the call is skipped (r3 =
 * the part, as HandleControlClick returns). 1 = handled. */
int rt_scroll_hcc(void) {
    uint32_t ctl = C.r[3], act = C.r[6];
    if (!rt_synth_take(ctl)) { if (rt_synth_left > 0 && --rt_synth_left == 0) { rt_synth_ctl = 0; rt_synth_out = 0; } return 0; }
    static uint32_t getAct, invoke;
    if (!getAct) getAct = find_export("_GetControlAction");
    if (!invoke) invoke = find_export("_InvokeControlActionUPP");
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    if ((!act || act == 0xffffffffu) && getAct) { uint32_t a[1] = { ctl }; act = rt_guest_call(getAct, 1, a); }
    int done = 0;
    if (act && act != 0xffffffffu && sm_ready()) done = sm_run(ctl, act, rt_synth_vert, rt_synth_from);
    if (!done && act && act != 0xffffffffu && invoke)
        for (int i = 0; i < rt_synth_n; i++) { uint32_t a[3] = { ctl, (uint32_t)rt_synth_part, act }; rt_guest_call(invoke, 3, a); done++; }
    C = saved;
    static int said; if (said++ < 10) rt_log("[scroll] Finder scroll action %08x x%d, part %d\n", act, done, rt_synth_part);
    if (!done) return 0;					/* no action proc: let Finder track as usual */
    C.r[3] = (uint32_t)rt_synth_part;
    return 1;
}
/* returns 1 when it scrolled (no menu open): the caller learns the port this event loop waits on (see mach_darwin1.c) */
int rt_scroll_handle(void) {				/* at a mach_msg entry, main thread, rt_scroll_spot() */
    if (!rt_scroll_pending || rt_carbon_scroll != 1) return 0;
    rt_scroll_pending = 0; if (rt_synth_wait()) return 0;
    if (sm_again() && rt_synth_last && !rt_carbon_menu_open()) {	/* the same click as before */
        cpu_t saved = C; C.r[1] = (C.r[1] - 2048) & ~15u; rt_synth_ctl = rt_synth_last; rt_synth_out = 1; rt_synth_left = 3; { struct timeval tv; gettimeofday(&tv, 0); rt_synth_sec = (long)tv.tv_sec; rt_synth_usec = (long)tv.tv_usec; }
        rt_synth_from = scroll_seen; cs_click(rt_synth_gv, rt_synth_gh); C = saved; return 1;
    }
    static int32_t b[4 + FINE_N * 5];
    if ((scroll_is_fine ? !scroll_fine(b) : !scroll_read(b)) || scroll_seen < 0) return 0;
    int lines = 0, cols = 0, x = 0, y = 0, newest = b[0];
    rt_synth_from = scroll_seen;
    if (scroll_is_fine) {
        int dx = 0, dy = 0; if (newest - scroll_seen > FINE_N) rt_synth_from = newest - FINE_N;
        for (int s = rt_synth_from + 1; s <= newest; s++) { const int32_t *e = &b[4 + 5 * (s & (FINE_N - 1))]; if (e[0] != s) continue; if (e[1] == 1) { dx += e[2]; dy += e[3]; } else if (e[1] == 4) { dx -= e[2] * 250; dy += e[3] * 250; } }
        int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy; x = b[2]; y = b[3];
        if (ax > ay + ay / 2) cols = dx > 0 ? -((ax + 249) / 250) : (ax + 249) / 250; else if (ay) lines = dy > 0 ? (ay + 249) / 250 : -((ay + 249) / 250);	/* one direction for the whole gesture; + = up, + = left */
    } else
    for (int i = 0; i < 32; i++) {
        const int32_t *e = &b[1 + 5 * i];
        if (e[0] > scroll_seen && e[0] <= newest && newest - e[0] < 32) { lines += e[1]; cols += e[2]; if (e[0] == newest) { x = e[3]; y = e[4]; } }
    }
    scroll_seen = newest;
    if (!lines && !cols) return 0;
    if (rt_carbon_menu_open()) { static int said; if (said++ < 5) rt_log("[scroll] a menu is open: %d line(s) dropped\n", lines); return 0; }
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 2048) & ~15u;
    static uint32_t wout; wout = 0;
    uint32_t a[2] = { pt_pack(y, x), (uint32_t)(uintptr_t)&wout };
    int part = (int16_t)rt_guest_call(cs.FindWindow, 2, a);
    uint32_t win = __builtin_bswap32(wout);
    if (part == 3 && win && cs.IsWindowHilited) { uint32_t h[1] = { win }; if (!(rt_guest_call(cs.IsWindowHilited, 1, h) & 255)) part = 0; }	/* a click would bring a window behind to the front */
    if (part == 3 /* inContent */ && win) {
        static uint32_t oldport; uint32_t g[1] = { (uint32_t)(uintptr_t)&oldport }; rt_guest_call(cs.GetPort, 1, g);
        uint32_t s1[1] = { win }; rt_guest_call(cs.SetPortWindowPort, 1, s1);
        /* Internet Explorer leaves the origin of its window at the place in the page now and then: scroll bars are at their place only with 0, 0 */
        static int16_t ob[4]; uint32_t o1[2] = { win, (uint32_t)(uintptr_t)ob }; rt_guest_call(cs.GetWindowPortBounds, 2, o1); int ot = (int16_t)__builtin_bswap16(ob[0]), ol = (int16_t)__builtin_bswap16(ob[1]);
        if (ot || ol) { uint32_t z[2] = { 0, 0 }; rt_guest_call(cs.SetOrigin, 2, z); }
        static uint32_t lp; lp = __builtin_bswap32(pt_pack(y, x));
        uint32_t l[1] = { (uint32_t)(uintptr_t)&lp }; rt_guest_call(cs.GlobalToLocal, 1, l);
        uint32_t lv32 = __builtin_bswap32(lp);
        int lv = (int16_t)(lv32 >> 16), lh = (int16_t)(lv32 & 0xffff);
        if (lines) cs_scroll_axis(win, lv, lh, 1, lines);
        if (cols && !lines) cs_scroll_axis(win, lv, lh, 0, scroll_is_fine ? cols : -cols);
        if (ot || ol) { rt_guest_call(cs.SetPortWindowPort, 1, s1); uint32_t z[2] = { (uint32_t)ol, (uint32_t)ot }; rt_guest_call(cs.SetOrigin, 2, z); }
        uint32_t s2[1] = { __builtin_bswap32(oldport) }; rt_guest_call(cs.SetPort, 1, s2);
    }
    C = saved;
    return 1;
}
#include "rt_addon.h"
static void addon_enter(void (*fn)(void)) { ENTER(fn); }
static void addon_over(uint32_t a, void (*fn)(void)) { if (a && rt_nover < 48) { rt_overs[rt_nover].fn = fn; rt_overs[rt_nover].a = a; rt_nover++; lk2_tab[((a >> 2) ^ (a >> 15)) & 8191].check = 0; lk2_tab[((a >> 2) ^ (a >> 15)) & 8191].a = 1; } }
static uint32_t addon_find(const char *n) { return find_export(n); }
static long addon_read(int fd, void *p, size_t n) { return (long)read(fd, p, n); }
static long long addon_size(int fd) { long long z = lseek(fd, 0, SEEK_END); lseek(fd, 0, SEEK_SET); return z; }
/* a small i386 program linked at a fixed address: put its segments there and call its entry with the table of rt_addon.h */
static void *addon_map(int fd, size_t n) { void *p = mmap(0, n, PROT_READ, MAP_PRIVATE, fd, 0); return p == MAP_FAILED ? 0 : p; }
static void rt_addon_load(const char *path) {
    static struct rt_addon api; uint8_t h[4096]; int fd = open(path, O_RDONLY); if (fd < 0) return; long n = (long)read(fd, h, sizeof h); uint32_t *w = (uint32_t *)h, lo = 0xffffffffu, hi = 0, entry = 0;
    if (n < 512 || w[0] != 0xfeedfaceu || w[1] != 7) { close(fd); rt_log("[addon] %s is not a program\n", path); return; }
    for (int pass = 0; pass < 2; pass++) { uint8_t *c = h + 28; for (uint32_t i = 0; i < w[4] && c + 56 < h + n; i++, c += ((uint32_t *)c)[1]) { uint32_t *q = (uint32_t *)c;
            if (q[0] == 5) entry = q[4 + 10]; if (q[0] != 1 || !q[7] || !q[6]) continue; uint32_t va = q[6], vs = q[7], fo = q[8], fs = q[9]; if (!pass) { if (va < lo) lo = va; if (va + vs > hi) hi = va + vs; continue; }
            lseek(fd, fo, SEEK_SET); for (uint32_t g = 0; g < fs; ) { long r = (long)read(fd, (void *)(uintptr_t)(va + g), fs - g); if (r <= 0) { close(fd); rt_log("[addon] %s: short file\n", path); return; } g += (uint32_t)r; } }
        if (!pass) { int hit = 0; for (unsigned k = 0; k < N_IMG_SEGS; k++) if (IMG_SEGS[k].vmsize && IMG_SEGS[k].vmaddr < hi && IMG_SEGS[k].vmaddr + IMG_SEGS[k].vmsize > lo) hit = 1;
            if (hit || lo < 0x60000000u) { close(fd); rt_log("[addon] %08x-%08x is taken\n", lo, hi); return; } rt_guest_map_fixed(lo, hi - lo, 7); } }
    close(fd); if (entry < lo || entry >= hi) { rt_log("[addon] no entry\n"); return; }
    api.version = RT_ADDON_VERSION; api.find = addon_find; api.over = addon_over; api.orig = lookup_raw; api.call = rt_call; api.log = rt_log; api.alloc = malloc; api.free_ = free; api.open_ = open; api.read_ = addon_read; api.close_ = close; api.size = addon_size; api.map = addon_map; api.enter = addon_enter;
    int r = ((int (*)(const struct rt_addon *))(uintptr_t)entry)(&api); rt_log("[addon] %s at %08x-%08x: %d calls taken over\n", path, lo, hi, r);
}

int rt_main(int argc, char **argv, char **envp, const char *guest_path) {
#ifdef RT_THREADS
    __builtin_memset(&C, 0, sizeof C);   /* main thread CPU state at the base of the kernel stack */
#endif
    rt_trace = getenv("CHEETAH_TRACE") != 0;
#ifdef DARWIN1_KERNEL
    {   /* no environment for pid 1: /.cheetah_trace turns tracing on; if it lists names, only for those */
        int fd = open("/.cheetah_trace", 0, 0);
        if (fd >= 0) {
            char want[512]; int n = (int)read(fd, want, sizeof want - 1); close(fd);
            const char *base = strrchr(guest_path, '/'); base = base ? base + 1 : guest_path;
            want[n > 0 ? n : 0] = 0;
            if (n <= 0 || strstr(want, base)) rt_trace = strstr(want, "files") ? 2 : 1;	/* "files": only file paths */
        }
    }
#endif
    rt_exec_path = guest_path;
    for (int i = 0; i < argc; i++) if (argv[i] && strstr(argv[i], "Internet Explorer")) rt_ie_process = 1;
    for (int i = 0; i < argc; i++) if (argv[i] && strstr(argv[i], "/iTunes.app/Contents/MacOS/iTunes")) rt_itunes_process = 1;
#ifdef DARWIN1_KERNEL
    extern int getpid(void);
    /* xnu-124 starts pid 1 with argv = {path, "-s -v"}: one string that mach_init splits itself.
     * When another program stands in for mach_init, split it the same way. */
    static char *split[16];
    if (getpid() == 1 && argc == 2) {
        int n = 0; split[n++] = argv[0];
        for (char *t = argv[1]; *t && n < 15; ) {
            while (*t == ' ') *t++ = 0;
            if (!*t) break;
            split[n++] = t;
            while (*t && *t != ' ') t++;
        }
        split[n] = 0; argc = n; argv = split;
    }
#endif
    rt_guest_vm_init();
    ppcx_early(argc, argv, guest_path);	/* ppcx-launch: reserve the app's addresses before anything is allocated */
    load_image();
    commpage_build();
    uint32_t app_entry = ppcx_load_app(&argc, &argv, &guest_path);	/* ppcx-launch <PowerPC app> */
    if (app_entry) rt_exec_path = guest_path;
    /* guest stack: 8 MB below 0xC0000000, like Panther */
    uint32_t size = 8u << 20, top;
#ifdef RT_IDENTITY
    { int err; top = rt_guest_vm_allocate(size, 0, 1, &err) + size; if (err) rt_fatal("no guest stack"); }
#else
    top = 0xC0000000u;
    rt_guest_map_fixed(top - size, size, 3);
#endif
    int envc = 0;
    while (envp[envc]) envc++;
    uint32_t *aptr = calloc(argc + 1, 4), *eptr = calloc(envc + 1, 4), pathp;
    uint32_t sp = top - 16;
    char *gp = (char *)guest_path;
    push_strings(&sp, 1, &gp, &pathp);
    push_strings(&sp, envc, envp, eptr);
    push_strings(&sp, argc, argv, aptr);
    sp &= ~15u;
    /* argc, argv[], 0, envp[], 0, exec_path, 0 */
    uint32_t words = 1 + argc + 1 + envc + 1 + 2;
    sp -= words * 4;
    sp &= ~15u;
    uint32_t p = sp;
    S32(p, argc); p += 4;
    for (int i = 0; i < argc; i++, p += 4) S32(p, aptr[i]);
    S32(p, 0); p += 4;
    for (int i = 0; i < envc; i++, p += 4) S32(p, eptr[i]);
    S32(p, 0); p += 4;
    S32(p, pathp); p += 4;
    S32(p, 0);
    memset(&C, 0, sizeof C);
    C.r[1] = sp;
    C.stack_top = top; C.stack_size = size;
    C.lr = RET_MAGIC;
    rt_set_fpscr(0);
    rt_bridge_init();
    interp_init(argc, argv);
    if (rt_ie_process) rt_addon_load("/usr/libexec/webtext");
    rt_call(app_entry ? app_entry : IMG_ENTRY);
    /* ppcx: an exception (or longjmp) caught in code with no translation (Mozilla 0.9.4, boot 63) unwinds every host
     * frame; the guest state (registers, guest stack) is intact, so continue the guest at the landing pad in the
     * interpreter, and keep following its returns up the guest stack until the program returns for good. */
    for (int n = 0; rt_unwinding && !rt_interp_disabled && C.ret && !(C.ret & 3) && C.ret != RET_MAGIC && n < 100000; n++) {
        uint32_t lp = C.ret;
        static int logged;
        if (logged++ < 32) rt_log("[eh] no host frame expects 0x%08x: continuing there in the interpreter\n", lp);
        rt_unwinding = 0;
        rt_interp(lp);
        if (C.ret == lp) break;
        if (!rt_unwinding && C.ret != RET_MAGIC) rt_unwinding = 1;	/* a plain return into an outer guest frame */
    }
    if (C.ret == RET_MAGIC && !rt_unwinding) { extern void rt_cfm_exit_frames(int); fflush(stdout); _exit((int)C.r[3]); }
    if (rt_unwinding) rt_fatal("C++ exception unwound past the program entry (resume address 0x%08x)", C.ret);
    rt_fatal("program entry returned");
}

/* CFM / PEF support (redirect into translated PEF code, run-time glue): compiled as part of the runtime */
#include "rt_cfm.c"

#include "rt_interp.c"
