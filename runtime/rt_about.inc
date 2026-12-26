/* rt_about.inc (part of rt_core.c): what this Mac really is, for About This Mac (loginwindow.cpatch) and Apple System Profiler
 * ("Apple System Profiler.cpatch"). The model, serial number, caches and memory come from the firmware through the boot loader
 * and the kernel (sysctl hw.200), the processor's name from CPUID. */
#include "mac_models.h"

/* field k of "model|serial|boot rom|bus MHz|memory MHz|memory type|modules|L2 KB|L3 KB|cpu MHz|total MB"; 0: not known */
static int mac_field(int k, char *out, int max) {
    static char id[192]; static int got;
    if (!got) {
        int m[2] = {6, 200}; size_t l = sizeof id - 1;
        if (sysctl(m, 2, id, &l, 0, 0) < 0) id[0] = 0;
        got = 1;
    }
    const char *p = id; int n = 0;
    for (; k > 0; k--) { while (*p && *p != '|') p++; if (!*p) return 0; p++; }
    while (*p && *p != '|' && n < max - 1) out[n++] = *p++;
    out[n] = 0;
    return n;
}
static int mac_number(int k) {
    char t[12]; int v = 0;
    if (!mac_field(k, t, sizeof t)) return 0;
    for (const char *p = t; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0');
    return v;
}
static int mac_memory_mb(void) {	/* what is installed: the loader's total lacks what the graphics chip and firmware keep */
    int mb = mac_number(10), step = mb > 4096 ? 1024 : mb > 1024 ? 512 : 256;
    return mb < 128 ? 0 : (mb + step - 1) / step * step;
}
/* cache size in KB from the processor itself (CPUID leaf 4: Intel since 2004), else what the firmware says; a MacBookPro8,1's firmware says "3" for its 3 MB */
static int mac_cache_kb(int level) {
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0), "c"(0));
    if (a >= 4 && b == 0x756e6547)
        for (uint32_t i = 0; i < 8; i++) {
            __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(4), "c"(i));
            if (!(a & 31)) break;
            if ((int)(a >> 5 & 7) == level && (a & 31) != 2) return (int)((uint64_t)((b >> 22) + 1) * ((b >> 12 & 1023) + 1) * ((b & 4095) + 1) * (c + 1) >> 10);
        }
    int kb = mac_number(level == 3 ? 8 : 7);
    return kb && kb < 64 ? kb * 1024 : kb;
}
static const char *mac_name(void) {	/* "MacBook Pro (13-inch, Late 2011)", else the identifier; 0: a loader that does not tell */
    static char id[64], raw[64];
    int comma = 0;							/* "MacBookPro8,1", not "i386" */
    mac_field(0, id, sizeof id);
    for (const char *p = id; *p; p++) comma |= *p == ',';
    if (!comma) return 0;
    cpu_raw(raw);
    const char *m = rt_mac_marketing(id, raw);
    return m ? m : id;
}

/* "Intel Core i5-2435M" -> "Intel Core i5", "Intel Core2 Duo P8600" -> "Intel Core 2 Duo", "Genuine Intel T2400" -> "Intel Core Duo":
 * the names Apple uses */
static void cpu_short(char *s) {
    char o[64]; int n = 0;
    if (!strncmp(s, "Genuine Intel", 13)) { int solo = strstr(s, " T1") != 0; memcpy(s, solo ? "Intel Core Solo" : "Intel Core Duo", solo ? 16 : 15); return; }
    for (const char *p = s; *p; ) {
        const char *w = p; int len = 0, dig = 0, dash = 0;
        while (p[len] && p[len] != ' ') { dig += p[len] >= '0' && p[len] <= '9'; if (p[len] == '-' && !dash) dash = len; len++; }
        p += len; while (*p == ' ') p++;
        if (dig >= 3) {					/* the part number: keep what is before its dash, drop the rest */
            if (dash) { if (n) o[n++] = ' '; memcpy(o + n, w, dash); n += dash; }
            else if (w[0] >= '0' && w[0] <= '9' && n > 2 && o[n - 2] == ' ') n -= 2;	/* "Core i7 M 620" */
            break;
        }
        if (n) o[n++] = ' ';
        if (len == 5 && !strncmp(w, "Core2", 5)) { memcpy(o + n, "Core 2", 6); n += 6; }
        else { memcpy(o + n, w, len); n += len; }
    }
    o[n] = 0; memcpy(s, o, n + 1);
}

/* ---- About This Mac: -[ProcessPanel updateAboutBox] of loginwindow ---- */
static uint32_t ns_const(uint32_t *obj, uint32_t like, const char *s) {	/* an @"..." of our own (class taken from one of the program's) */
    uint32_t g = (uint32_t)(uintptr_t)obj;
    S32(g, L32(like)); S32(g + 4, (uint32_t)(uintptr_t)s); S32(g + 8, (uint32_t)strlen(s));
    return g;
}
void rt_about_memory(uint32_t mb_at) {	/* before the "more than 1024 MB?" test: r5 = MB, also kept at mb_at */
    int mb = mac_memory_mb();
    if (!mb) return;
    S32(mb_at, (uint32_t)mb); C.r[5] = mb == 1024 ? 1025u : (uint32_t)mb;	/* "1 GB" */
}
void rt_about_memory_format(uint32_t mb_at) {	/* before stringWithFormat:@"%.1f GB" */
    static uint32_t o[3];
    if (!(L32(mb_at) & 1023)) C.r[5] = ns_const(o, C.r[5], "%.0f GB");
}
void rt_about_version(void) {	/* before stringWithFormat:@"Version %@ (Build %@)": the Mac's name on a second line */
    static uint32_t o[3]; static char t[128];
    const char *m = mac_name();
    if (!m) return;
    snprintf(t, sizeof t, "Version %%@ (Build %%@)\n%s", m);
    C.r[5] = ns_const(o, C.r[5], t);
}
static float fbits(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t bitsf(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
/* before [version setFrame:] (r3 = the field, r6 = y, r8 = height): room for the second line; memory and processor go down with it */
void rt_about_frame(void) {
    float h = fbits(C.r[8]);
    if (!mac_name() || h >= 20) return;					/* done before: the window keeps its frames */
    C.r[6] = bitsf(fbits(C.r[6]) - 13); C.r[8] = bitsf(h + 13);
    uint32_t send = find_export("_objc_msgSend"), stret = find_export("_objc_msgSend_stret"), sel = find_export("_sel_registerName");
    if (!send || !stret || !sel) { rt_log("[about] no objc calls\n"); return; }
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    static uint32_t rect[4];
#define SEL(n) ({ uint32_t a_[1] = { (uint32_t)(uintptr_t)(n) }; rt_guest_call(sel, 1, a_); })
#define MSG(o, s, x, y) ({ uint32_t a_[4] = { (o), (s), (x), (y) }; rt_guest_call(send, 4, a_); })
    uint32_t box = MSG(saved.r[3], SEL("superview"), 0, 0), subs = MSG(box, SEL("subviews"), 0, 0), at = SEL("objectAtIndex:"),
             frame = SEL("frame"), move = SEL("setFrameOrigin:"), n = MSG(subs, SEL("count"), 0, 0);
    for (uint32_t i = 0; i < n && i < 40; i++) {
        uint32_t v = MSG(subs, at, i, 0), a[3] = { (uint32_t)(uintptr_t)rect, v, frame };
        if (!v || v == saved.r[3]) continue;
        rt_guest_call(stret, 3, a);
        float y = fbits(L32((uint32_t)(uintptr_t)rect + 4)), vh = fbits(L32((uint32_t)(uintptr_t)rect + 12));
        if (y >= 40 && y <= 75 && vh < 40) MSG(v, move, L32((uint32_t)(uintptr_t)rect), bitsf(y - 12));
    }
#undef SEL
#undef MSG
    C = saved;
}

/* [obj name] from a .cpatch line, every register kept (Preview.cpatch) */
void rt_app_msg(uint32_t obj, const char *name) {
    uint32_t send = find_export("_objc_msgSend"), sel = find_export("_sel_registerName"), a[2] = { (uint32_t)(uintptr_t)name, 0 };
    if (!obj || !send || !sel) return;
    cpu_t saved = C;
    C.r[1] = (C.r[1] - 1024) & ~15u;
    a[1] = rt_guest_call(sel, 1, a); a[0] = obj;
    rt_guest_call(send, 2, a);
    C = saved;
}

/* ---- Apple System Profiler: p = the Str255 a line of the window is about to show ---- */
void rt_profile_text(int what, uint32_t p) {
    char t[128]; int v;
    t[0] = 0;
    switch (what) {
    case 'm': { const char *m = mac_name(); if (m) snprintf(t, sizeof t, "%s", m); break; }
    case 'i': mac_field(0, t, sizeof t); break;
    case 'n': mac_field(1, t, sizeof t); break;
    case 'R': mac_field(2, t, sizeof t); break;
    case 'c': cpu_brand(t, sizeof t, 1, 0); break;
    case 's': cpu_brand(t, sizeof t, 0, 1); break;
    case 'r': if ((v = mac_memory_mb())) { if (v % 1024) snprintf(t, sizeof t, "%d MB", v); else snprintf(t, sizeof t, "%d GB", v / 1024); } break;
    case 'L': if (mac_cache_kb(3)) memcpy(t, "L3 cache:", 10); else if (mac_cache_kb(2)) memcpy(t, "L2 cache:", 10); break;
    case 'l': v = mac_cache_kb(3); if (!v) v = mac_cache_kb(2); if (v >= 1024 && !(v % 1024)) snprintf(t, sizeof t, "%d MB", v / 1024); else if (v) snprintf(t, sizeof t, "%dK", v); break;
    }
    if (rt_trace) rt_log("[profile] %c '%s'\n", what, what == 'n' ? "(serial number)" : t);
    if (!t[0]) return;
    int n = (int)strlen(t);
    S8(p, (uint8_t)n);
    for (int i = 0; i < n; i++) S8(p + 1 + i, (uint8_t)t[i]);
}
/* Apple's bug: a text of an application's Info.plist goes into a 276-byte buffer unchecked (strcpy, or CFStringGetCString with the text's own
 * length as the limit); a copyright line of more letters wrote over the caller's variables and System Profiler quit */
void rt_profile_cut(void) {		/* before strcpy(r3, r4) */
    static char cut[256]; uint32_t n = 0;
    while (n < 256 && L8(C.r[4] + n)) n++;
    if (n < 256) return;
    for (n = 0; n < 255; n++) cut[n] = (char)L8(C.r[4] + n);
    C.r[4] = (uint32_t)(uintptr_t)cut;
}
/* Dec 23: System Profiler refreshes its disk list whenever a window comes to the front (0x1aa28), also while Quit is closing them: the pointer to the already
 * deleted "Devices and Volumes" view (global data + 40) was followed into reused memory -> it hung, then "unexpectedly quit". The code checks for 0, so make it 0
 * when the view, its first list (view + 436) or their method tables (0x3d3000-0x3f0000, __DATA) are not what they must be. */
void rt_profile_window(void) {
    uint32_t box = L32(0x3c622c); if (!box) return;
    uint32_t v = L32(box + 40); if (!v) return;
    static uint32_t good, lgood;	/* the tables of the first, living view: every later one has the same */
    uint32_t cls = L32(v), l = !good || cls == good ? L32(v + 436) : 0;
    uint32_t near = l > v ? l - v : v - l, lc = l && !(l & 1) && near < 0x4000000 ? L32(l) : 0;
    if (!good && lc) { good = cls; lgood = lc; rt_log("[profile] disk view %08x, tables %08x %08x\n", v, cls, lc); }
    if (cls != good || lc != lgood) { rt_log("[profile] disk view %08x is gone (%08x %08x)\n", v, cls, lc); S32(box + 40, 0); }
}
void rt_profile_limit(void) { if ((int32_t)C.r[5] > 256) C.r[5] = 256; }	/* before CFStringGetCString(.., r5 = size, ..) */

/* The built-in memory line: 0x2b760 turned the slot's bytes into text (a Str255 at its frame + 56). A slot of 1 GB is this runtime's Gestalt answer
 * (32-bit programs overflow with more), so write what is installed. Called from 0x74944 (slots known) and 0x756cc (only the total, view 1151). */
void rt_profile_memory(void) {
    uint32_t f = C.r[30];
    uint32_t from = L32(f + 600);
    if ((from == 0x74948 || from == 0x756d0) && L32(f + 624) >= 0x3ff00000u) rt_profile_text('r', f + 56);
}
/* The machine ID's field is 65 dots wide, enough for "PowerMac3,1", and an empty field "blue" (the Blue and White G3's remark) starts right behind it and paints over
 * what is longer: "MacBookPro8,1" lost its end. In the window's layout, resource 'View' 1200, make the one wider and move the other; r3 = the handle just loaded. */
void rt_profile_layout(void) {
    uint32_t h = C.r[3], keep[10];
    if (!h) return;
    for (int i = 0; i < 10; i++) keep[i] = C.r[3 + i];
    uint32_t n = rt_guest_call(0x2137c0, 1, &h), d = L32(h);					/* GetHandleSize */
    for (int i = 0; i < 10; i++) C.r[3 + i] = keep[i];
    if (!d || n < 0x400 || n > 0x10000) return;
    for (uint32_t k = d; k + 33 <= d + n; k++) {
        if (L32(k) == 0x6d613030 && L8(k + 28) == 13 && L8(k + 32) == 65) S8(k + 32, 140);			/* 'ma00': height 13, width 65 */
        if (L32(k) == 0x626c7565 && L8(k + 28) == 13 && L8(k + 24) == 0x97) S8(k + 24, 0xe6);		/* 'blue': left 151 */
    }
}

/* Apple's bug in ASPGather.bundle (loaded at 0x60000000): its lists of FireWire devices, USB devices and USB interfaces grow by 10 when full, and the new part
 * is cleared with the size of the WHOLE new list: 780 bytes past its end at the 11th USB device. Nobody had 11 in 2001; a MacBook Pro has them built in, and the heap was
 * damaged at every start (Dec 23: crash on switching tabs or on Quit). r5 = that size, used = the old part's bytes; before memset(new + used, 0, r5). */
void rt_profile_grow(uint32_t used) { if (C.r[5] > used) C.r[5] -= used; }
