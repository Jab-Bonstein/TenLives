/*
 * iokit_host.c -- a fake IOKit for Cheetah-on-Mac (host mode).
 *
 * Translated 10.0 WindowServer talks to "the kernel's" IOKit through MIG subsystem 2800 (xnu-124
 * osfmk/device/device.defs) on the master port from host_get_io_master (205). The objects are emulated here:
 *   IOHIDSystem      -- the event queue (EvGlobals, big-endian, exactly as the TenLives kernel's IPANTHER_BE_SHMEM
 *                       layout) fed from the Cheetah Display window's mouse/keyboard events
 *   IOFramebuffer    -- one display mode; VRAM and the shared cursor block live in a file the Cheetah Display
 *                       window maps (CHEETAH_DISPLAY, default /tmp/cheetah-display.shm)
 * Object names are fake port names 0x7f2xxx03 (never real host ports); requests to them are answered in-process.
 * The user-client method tables follow iokit/Families/IOHIDSystem/IOHIDUserClient.cpp and
 * iokit/Families/IOGraphics/IOFramebufferUserClient.cpp (with the TenLives big-endian conversions).
 */
#include "rt.h"
#include "rt_internal.h"
#include <mach/mach.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/mman.h>

#define IO_MASTER 0x7f000603u
#define kIOReturnSuccess     0
#define kIOReturnError       0xe00002bcu
#define kIOReturnNoDevice    0xe00002c0u
#define kIOReturnBadArgument 0xe00002c2u
#define kIOReturnUnsupported 0xe00002c7u
#define kIOReturnNotFound    0xe00002f0u

/* ------------------------------------------------------------------ display file shared with the viewer */
/* header (page 0): see cheetah/host/display/CheetahDisplay.swift -- keep in sync */
struct disp_hdr {
    uint32_t magic, version, width, height, rowbytes, vram_off, cursor_off, frame;	/* frame: bumped by WS flushes */
    uint32_t ring_head, ring_tail, pad[6];						/* viewer writes head, WS reads tail */
    struct disp_ev { uint32_t type; int32_t x, y; uint32_t keycode, chr, flags, pad; } ring[256];
};
#define DISP_MAGIC 0x43484554u	/* 'CHET' */
#define CURSOR_OFF 0x4000u	/* StdFBShmem_t, 16K-aligned so it can be mapped into the guest */
#define VRAM_OFF   0x10000u
static int dispW = 1024, dispH = 768;
static int disp_fd = -1;
static struct disp_hdr *dh;
static size_t disp_size;

static void disp_open(void) {
    if (dh) return;
    const char *sz = getenv("CHEETAH_SIZE");
    if (sz) sscanf(sz, "%dx%d", &dispW, &dispH);
    const char *path = getenv("CHEETAH_DISPLAY"); if (!path) path = "/tmp/cheetah-display.shm";
    disp_size = VRAM_OFF + (size_t)dispW * dispH * 4;
    disp_size = (disp_size + 0x3fff) & ~(size_t)0x3fff;
    disp_fd = open(path, O_RDWR | O_CREAT, 0644);
    if (disp_fd < 0 || ftruncate(disp_fd, (off_t)disp_size) < 0) { rt_log("[iokit] cannot create %s\n", path); return; }
    dh = mmap(0, disp_size, PROT_READ | PROT_WRITE, MAP_SHARED, disp_fd, 0);
    if (dh == MAP_FAILED) { dh = 0; return; }
    memset(dh, 0, CURSOR_OFF);
    dh->version = 1; dh->width = dispW; dh->height = dispH; dh->rowbytes = dispW * 4;
    dh->vram_off = VRAM_OFF; dh->cursor_off = CURSOR_OFF;
    __sync_synchronize();
    dh->magic = DISP_MAGIC;
    rt_log("[iokit] display %dx%d in %s\n", dispW, dispH, path);
}

/* map a region of the display file into the guest window (16K aligned); returns the guest address */
static uint32_t disp_map(uint32_t off, uint32_t size) {
    disp_open();
    if (!dh) return 0;
    uint32_t hsize = (size + 0x3fff) & ~0x3fffu; int err = 0;
    uint32_t g = rt_guest_vm_allocate(hsize, 0, 1, &err);
    if (err || (g & 0x3fff)) return 0;
    if (mmap(HP(g), hsize, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, disp_fd, off) == MAP_FAILED) return 0;
    return g;
}

/* ------------------------------------------------------------------ objects */
enum { K_NONE, K_ROOT, K_ITER, K_HIDSYS, K_FB, K_DISPLAY, K_HIDCONN, K_HIDPARAM, K_FBCONN, K_FBSHARED };
static const char *kind_class[] = { "", "IORegistryEntry", "IOIterator", "IOHIDSystem", "IOBootFramebuffer",
    "IODisplay", "IOHIDUserClient", "IOHIDParamUserClient", "IOFramebufferUserClient", "IOFramebufferSharedUserClient" };
#define MAXOBJ 256
static struct obj { int kind; uint32_t items[8]; int n, pos; } objs[MAXOBJ];
static int nobj = 1;
static uint32_t name_of(int i) { return 0x7f200003u + ((uint32_t)i << 8); }
static int index_of(uint32_t p) { if ((p & 0xfff000ffu) != 0x7f200003u) return 0; int i = (p >> 8) & 0xfff; return i < nobj ? i : 0; }
static int new_obj(int kind) { if (nobj >= MAXOBJ) return 0; memset(&objs[nobj], 0, sizeof objs[0]); objs[nobj].kind = kind; return nobj++; }
static int singleton(int kind) { static int s[16]; if (!s[kind]) s[kind] = new_obj(kind); return s[kind]; }

int rt_iokit_is_port(uint32_t p) { return p == IO_MASTER || (p & 0xfff00000u) == 0x7f200000u; }
uint32_t rt_iokit_master(void) { return IO_MASTER; }

/* ------------------------------------------------------------------ reply helpers (guest format, big-endian) */
static uint32_t R_msg, R_reply, R_id;
static void hdr(uint32_t bits, uint32_t size) {
    S32(R_msg, bits); S32(R_msg + 4, size); S32(R_msg + 8, 0); S32(R_msg + 12, R_reply); S32(R_msg + 16, 0); S32(R_msg + 20, R_id + 100);
}
static void reply_ret(uint32_t kr, int n, const uint32_t *ex) {		/* NDR, RetCode, words */
    hdr(18, 36 + 4 * n); memset(HP(R_msg + 24), 0, 8); S32(R_msg + 32, kr);
    for (int i = 0; i < n; i++) S32(R_msg + 36 + 4 * i, ex[i]);
}
static void reply_port(uint32_t port) {				/* complex: one port, MOVE_SEND */
    hdr(0x80000000u | 18, 40); S32(R_msg + 24, 1); S32(R_msg + 28, port); S32(R_msg + 32, 0); S32(R_msg + 36, (17u << 8) | 0);
}
static void reply_bytes(uint32_t kr, const void *p, uint32_t n, int cstring) {	/* NDR RetCode [offset] count bytes */
    uint32_t q = R_msg + 36;
    memset(HP(R_msg + 24), 0, 8); S32(R_msg + 32, kr);
    if (cstring) { S32(q, 0); q += 4; }
    S32(q, n); q += 4;
    memcpy(HP(q), p, n); q += (n + 3) & ~3u;
    hdr(18, q - R_msg);
}
static void reply_ool(const char *data, uint32_t n) {			/* complex: OOL bytes, NDR, count */
    int err = 0; uint32_t g = rt_guest_vm_allocate(n ? n : 1, 0, 1, &err);
    if (err) { reply_ret(kIOReturnError, 0, 0); return; }
    memcpy(HP(g), data, n);
    hdr(0x80000000u | 18, 52); S32(R_msg + 24, 1);
    S32(R_msg + 28, g); S32(R_msg + 32, n); S32(R_msg + 36, (1u << 24) | (1u << 16) | 1u);
    memset(HP(R_msg + 40), 0, 8); S32(R_msg + 48, n);
}
/* variable c_string / byte array in a request: {offset (c_string only), count, bytes padded} */
static uint32_t req_str(uint32_t q, char *out, uint32_t cap) {
    uint32_t n = L32(q + 4); if (n > 4096) n = 0;
    uint32_t c = n < cap - 1 ? n : cap - 1;
    memcpy(out, HP(q + 8), c); out[c] = 0;
    return q + 8 + ((n + 3) & ~3u);
}

/* ------------------------------------------------------------------ IOHIDSystem (EvGlobals, big-endian) */
/* EvOffsets(8) + EvGlobals; offsets within EvGlobals (IOHIDShared.h, PPC layout) */
#define EVG 8
#define G_cursorSema 0
#define G_LLEHead 4
#define G_LLETail 8
#define G_LLELast 12
#define G_eNum 16
#define G_buttons 20
#define G_eventFlags 24
#define G_VertRetraceClock 28
#define G_cursorLoc 32
#define G_frame 36
#define G_workBounds 40
#define G_mouseRect 48
#define G_version 56
#define G_structSize 60
#define G_flagWord 192
#define G_movedMask 196
#define G_waitCursorEnabled 217
#define G_globalWaitCursorEnabled 218
#define G_waitThreshold 220
#define G_lleq 224
#define LLEQSIZE 80
#define EQ_SIZE 68	/* next, sema, NXEvent{type, x, y, time(8), flags, window, data[32]} */
#define EVG_SIZE (G_lleq + LLEQSIZE * EQ_SIZE)
static uint32_t evg_g;			/* guest address of the shared block (EvOffsets first) */
static uint32_t event_port;		/* WindowServer's port for "events available" */
static uint32_t fb_cursor_g;		/* guest address of the framebuffer's StdFBShmem_t */
static int events_enabled = 1;
static pthread_mutex_t ev_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t E(uint32_t off) { return evg_g + EVG + off; }
static void hid_create_shmem(void) {
    if (!evg_g) { int err = 0; evg_g = rt_guest_vm_allocate((8 + EVG_SIZE + 0x3fff) & ~0x3fffu, 0, 1, &err); if (err) { evg_g = 0; return; } }
    memset(HP(evg_g), 0, 8 + EVG_SIZE);
    S32(evg_g, 8); S32(evg_g + 4, 8 + EVG_SIZE);
    S32(E(G_version), 2); S32(E(G_structSize), EVG_SIZE);
    HP(E(G_waitCursorEnabled))[0] = 1; HP(E(G_globalWaitCursorEnabled))[0] = 1;
    S32(E(G_waitThreshold), 72);			/* 1.2 s in 60 Hz ticks */
    for (int i = 0; i < LLEQSIZE; i++) S32(E(G_lleq) + i * EQ_SIZE, (i + 1) % LLEQSIZE);
    S32(E(G_LLELast), 0);
    S32(E(G_LLEHead), 1); S32(E(G_LLETail), 1);
    S32(E(G_eNum), 13);
    S32(E(G_VertRetraceClock), 1);
    S16(E(G_cursorLoc), dispW / 2); S16(E(G_cursorLoc) + 2, dispH / 2);
    S16(E(G_workBounds), 0); S16(E(G_workBounds) + 2, dispW); S16(E(G_workBounds) + 4, 0); S16(E(G_workBounds) + 6, dispH);
    rt_log("[iokit] HID shared memory at %08x\n", evg_g);
}
static void kick(void) {
    if (!event_port) return;
    mach_msg_header_t h = {0};
    h.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0); h.msgh_size = sizeof h; h.msgh_remote_port = event_port;
    mach_msg(&h, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof h, 0, 0, 0, 0);	/* a pending one is enough */
}
/* postEvent: store at the tail (no coalescing), wake WindowServer if the queue was empty */
static void post(int what, int x, int y, const uint32_t data[8], int flags) {
    if (!evg_g || !events_enabled) return;
    pthread_mutex_lock(&ev_lock);
    uint32_t head = L32(E(G_LLEHead)), tail = L32(E(G_LLETail)), last = L32(E(G_LLELast));
    uint32_t t = E(G_lleq) + tail * EQ_SIZE, l = E(G_lleq) + last * EQ_SIZE;
    int were = head != tail;
    if (L32(t) == head) { pthread_mutex_unlock(&ev_lock); kick(); return; }	/* full */
    uint64_t now = rt_host_timebase();
    S32(t + 8, what); S32(t + 12, x); S32(t + 16, y);
    S32(t + 20, (uint32_t)(now >> 32)); S32(t + 24, (uint32_t)now);
    S32(t + 28, flags); S32(t + 32, 0);
    for (int i = 0; i < 8; i++) S32(t + 36 + 4 * i, data ? data[i] : 0);
    S32(E(G_LLETail), L32(t));
    S32(E(G_LLELast), L32(l));
    S32(E(G_VertRetraceClock), (uint32_t)(now / 416667));	/* 60 Hz ticks of the 25 MHz guest timebase */
    pthread_mutex_unlock(&ev_lock);
    if (!were) kick();
}
static void set_cursor(int x, int y) {
    if (x < 0) x = 0; if (y < 0) y = 0; if (x >= dispW) x = dispW - 1; if (y >= dispH) y = dispH - 1;
    if (evg_g) { S16(E(G_cursorLoc), x); S16(E(G_cursorLoc) + 2, y); }
    if (fb_cursor_g) { S16(fb_cursor_g + 28, x); S16(fb_cursor_g + 30, y); }
}

/* input thread: the viewer's ring -> NX events */
enum { NX_LMOUSEDOWN = 1, NX_LMOUSEUP, NX_RMOUSEDOWN, NX_RMOUSEUP, NX_MOUSEMOVED, NX_LMOUSEDRAGGED, NX_RMOUSEDRAGGED,
       NX_KEYDOWN = 10, NX_KEYUP, NX_FLAGSCHANGED, NX_SCROLLWHEELMOVED = 22 };
static void *input_thread(void *arg) {
    (void)arg;
    int lastx = dispW / 2, lasty = dispH / 2, buttons = 0;
    static uint32_t enum_ = 14, left_num, right_num;
    for (;;) {
        usleep(4000);
        if (!dh || !evg_g) continue;
        while (dh->ring_tail != dh->ring_head) {
            struct disp_ev e = dh->ring[dh->ring_tail & 255];
            __sync_synchronize(); dh->ring_tail++;
            uint32_t d[8] = {0};
            int flags = (int)e.flags;
            switch (e.type) {
            case NX_MOUSEMOVED: {			/* absolute position from the window */
                int dx = e.x - lastx, dy = e.y - lasty; lastx = e.x; lasty = e.y;
                set_cursor(e.x, e.y);
                int what = (buttons & 1) ? NX_LMOUSEDRAGGED : (buttons & 2) ? NX_RMOUSEDRAGGED : NX_MOUSEMOVED;
                d[0] = dx; d[1] = dy;
                if (L32(E(G_movedMask)) & (1u << what)) post(what, e.x, e.y, d, flags);
                break; }
            case NX_LMOUSEDOWN: case NX_RMOUSEDOWN: case NX_LMOUSEUP: case NX_RMOUSEUP: {
                int right = e.type == NX_RMOUSEDOWN || e.type == NX_RMOUSEUP, down = e.type == NX_LMOUSEDOWN || e.type == NX_RMOUSEDOWN;
                uint32_t *num = right ? &right_num : &left_num;
                if (down) *num = enum_++;
                buttons = down ? buttons | (right ? 2 : 1) : buttons & ~(right ? 2 : 1);
                S32(E(G_buttons), buttons);
                /* mouse: subx suby eventNum(16) | click | pressure ... (big-endian words) */
                d[0] = *num & 0xffff; d[1] = e.chr ? e.chr : 1; d[2] = down ? 0xff000000u : 0;
                post(e.type, e.x, e.y, d, flags);
                break; }
            case NX_KEYDOWN: case NX_KEYUP:		/* key: origCharSet repeat | charSet charCode | keyCode origCharCode | r1 | kbdType */
                d[0] = 0 << 16 | (e.pad & 1); d[1] = 0 << 16 | (e.chr & 0xffff); d[2] = (e.keycode & 0xffff) << 16 | (e.chr & 0xffff);
                d[4] = 2;
                S32(E(G_eventFlags), flags);
                post(e.type, lastx, lasty, d, flags);
                break;
            case NX_FLAGSCHANGED:
                d[2] = (e.keycode & 0xffff) << 16; d[4] = 2;
                S32(E(G_eventFlags), flags);
                post(NX_FLAGSCHANGED, lastx, lasty, d, flags);
                break;
            case NX_SCROLLWHEELMOVED:
                d[0] = ((uint32_t)(e.y & 0xffff) << 16) | (uint32_t)(e.x & 0xffff);
                post(NX_SCROLLWHEELMOVED, lastx, lasty, d, flags);
                break;
            }
        }
    }
    return 0;
}
static void start_input(void) {
    static int started; if (started) return; started = 1;
    pthread_t t; pthread_create(&t, 0, input_thread, 0); pthread_detach(t);
}

/* ------------------------------------------------------------------ IOFramebuffer */
#define FB_MODE 1
static void fb_create_cursor(void) {
    if (!fb_cursor_g) fb_cursor_g = disp_map(CURSOR_OFF, VRAM_OFF - CURSOR_OFF);
    if (!fb_cursor_g) return;
    memset(HP(fb_cursor_g), 0, 5356);
    HP(fb_cursor_g + 8)[0] = 1;				/* cursorShow: a hide count, 0 = visible */
    S16(fb_cursor_g + 28, dispW / 2); S16(fb_cursor_g + 30, dispH / 2);
    S16(fb_cursor_g + 48, 0); S16(fb_cursor_g + 50, dispW); S16(fb_cursor_g + 52, 0); S16(fb_cursor_g + 54, dispH);	/* screenBounds */
    S32(fb_cursor_g + 56, 2);	/* kIOFBCurrentShmemVersion */
    S32(fb_cursor_g + 60, 5356);
    for (int i = 0; i < 4; i++) { S16(fb_cursor_g + 204 + 4 * i, 16); S16(fb_cursor_g + 206 + 4 * i, 16); }
    rt_log("[iokit] framebuffer cursor block at %08x\n", fb_cursor_g);
}
static void pixel_info(uint32_t *w) {		/* IOPixelInformation, 172 bytes, big-endian words */
    memset(w, 0, 172);
    w[0] = __builtin_bswap32(dispW * 4); w[1] = 0; w[2] = __builtin_bswap32(32); w[3] = __builtin_bswap32(2);	/* RGB direct */
    w[4] = __builtin_bswap32(3); w[5] = __builtin_bswap32(8);
    w[6] = __builtin_bswap32(0x00ff0000); w[7] = __builtin_bswap32(0x0000ff00); w[8] = __builtin_bswap32(0x000000ff);
    strcpy((char *)&w[22], "--------RRRRRRRRGGGGGGGGBBBBBBBB");			/* IO32BitDirectPixels */
    w[38] = 0; w[39] = __builtin_bswap32(dispW); w[40] = __builtin_bswap32(dispH);
}

/* ------------------------------------------------------------------ properties */
static char xml[2048];
static const char *prop_xml(int kind, const char *key) {
    #define INT(v) (snprintf(xml, sizeof xml, "<integer size=\"32\">0x%x</integer>", (unsigned)(v)), xml)
    #define STR(v) (snprintf(xml, sizeof xml, "<string>%s</string>", v), xml)
    if (kind == K_FB) {
        if (!strcmp(key, "IOFBMemorySize")) return INT(disp_size);
        if (!strcmp(key, "IOFBDependentID") || !strcmp(key, "IOFBDependentIndex")) return 0;
        if (!strcmp(key, "IOFBConfig")) return 0;
        if (!strcmp(key, "IOFramebufferOpenGLIndex")) return INT(0);
        if (!strcmp(key, "IOFBGammaWidth")) return INT(8);
        if (!strcmp(key, "IOFBGammaCount")) return INT(256);
        if (!strcmp(key, "IOFBCLUTDefer")) return 0;
        if (!strcmp(key, "IOFBUserClientClass")) return STR("IOFramebufferUserClient");
        if (!strcmp(key, "IOFBCursorInfo")) return 0;
        if (!strcmp(key, "IOFBHWCursorSupported")) return 0;
        if (!strcmp(key, "IOFBTimingRange")) return 0;
        if (!strcmp(key, "IOFBDetailedTimings")) return 0;
        if (!strcmp(key, "AAPL,boot-display")) return "<data>AAAAAQ==</data>";
        if (!strcmp(key, "IOFBTransform")) return INT(0);
        if (!strcmp(key, "IOFBNumberOfConnections")) return INT(1);
        if (!strcmp(key, "IOFBProbeOptions")) return INT(0);
        if (!strcmp(key, "IOFBIsMainDisplay")) return "<true/>";
    }
    if (kind == K_HIDSYS) {
        if (!strcmp(key, "HIDKeyMapping")) return 0;
    }
    if (!strcmp(key, "IOClass")) return STR(kind_class[kind]);
    if (!strcmp(key, "IOProviderClass")) return STR("IOService");
    return 0;
    #undef INT
    #undef STR
}
static const char *props_xml(int kind) {
    static char all[4096];
    snprintf(all, sizeof all, "<dict ID=\"0\"><key>IOClass</key><string ID=\"1\">%s</string>%s</dict>", kind_class[kind],
             kind == K_FB ? "<key>IOFBMemorySize</key><integer size=\"32\" ID=\"2\">0x1000000</integer>"
                            "<key>IOFramebufferOpenGLIndex</key><integer size=\"32\" ID=\"3\">0x0</integer>" : "");
    return all;
}
static int conforms(int kind, const char *cls) {
    if (!strcmp(cls, kind_class[kind]) || !strcmp(cls, "IOService") || !strcmp(cls, "IORegistryEntry") || !strcmp(cls, "OSObject")) return 1;
    if (kind == K_FB) return !strcmp(cls, "IOFramebuffer") || !strcmp(cls, "IOGraphicsDevice");
    if (kind == K_HIDSYS) return !strcmp(cls, "IOService");
    if (kind >= K_HIDCONN) return !strcmp(cls, "IOUserClient");
    return 0;
}
static int match(const char *xmlm) {	/* -> kind of the single object matching, 0 for none */
    const char *p = strstr(xmlm, "IOProviderClass");
    char cls[128] = "";
    if (p && (p = strstr(p, "<string")) && (p = strchr(p, '>'))) { sscanf(p + 1, "%127[^<]", cls); }
    if (!strcmp(cls, "IOHIDSystem")) return K_HIDSYS;
    if (!strcmp(cls, "IOFramebuffer") || !strcmp(cls, "IOGraphicsDevice") || !strcmp(cls, "IOBootFramebuffer")) return K_FB;
    if (!strcmp(cls, "IODisplay")) return K_DISPLAY;
    return 0;
}

/* ------------------------------------------------------------------ user-client methods */
static uint32_t method(int kind, uint32_t sel, const uint32_t *in, int nin, const uint8_t *sin, uint32_t nsin,
                       uint32_t *out, uint32_t *nout, uint8_t *sout, uint32_t *nsout) {
    *nout = 0; if (nsout) *nsout = 0;
    if (kind == K_HIDCONN || kind == K_HIDPARAM) {
        switch (sel) {
        case 0: if (kind == K_HIDPARAM) break; if (in[0] != 2) return kIOReturnUnsupported; hid_create_shmem(); start_input(); return 0;
        case 1: events_enabled = nin ? in[0] : 1; return 0;
        case 2: return 0;						/* setCursorEnable */
        case 3: {							/* extPostEvent(evioLLEvent: type, location{x,y s16? int}, data) */
            if (nsin >= 12) {
                uint32_t type = __builtin_bswap32(*(uint32_t *)sin);
                int16_t x = (int16_t)__builtin_bswap16(*(uint16_t *)(sin + 4)), y = (int16_t)__builtin_bswap16(*(uint16_t *)(sin + 6));
                uint32_t d[8] = {0}; for (int i = 0; i < 8 && 8 + 4 * i + 4 <= nsin; i++) d[i] = __builtin_bswap32(*(uint32_t *)(sin + 8 + 4 * i));
                post(type, x, y, d, L32(E(G_eventFlags)));
            }
            return 0; }
        case 4: if (nsin >= 4) set_cursor((int16_t)__builtin_bswap16(*(uint16_t *)sin), (int16_t)__builtin_bswap16(*(uint16_t *)(sin + 2))); return 0;
        case 5: out[0] = 0; *nout = 1; return 0;
        }
        return kIOReturnUnsupported;
    }
    if (kind == K_FBCONN) {
        switch (sel) {
        case 0: fb_create_cursor(); return 0;			/* createSharedCursor(version, maxW, maxH) */
        case 1: pixel_info((uint32_t *)sout); *nsout = 172; return 0;
        case 2: out[0] = FB_MODE; out[1] = 0; *nout = 2; return 0;	/* current mode, depth index */
        case 3: case 4: return 0;
        case 5: {						/* IODisplayModeInformation, 36 bytes */
            uint32_t w[9] = { __builtin_bswap32(dispW), __builtin_bswap32(dispH), __builtin_bswap32(60u << 16), 0,
                              __builtin_bswap32(0x7), 0, 0, 0, 0 };
            memcpy(sout, w, 36); *nsout = 36; return 0; }
        case 6: out[0] = 1; *nout = 1; return 0;
        case 7: *(uint32_t *)sout = __builtin_bswap32(FB_MODE); *nsout = 4; return 0;
        case 8: out[0] = 0; *nout = 1; return 0;			/* VRAM map offset */
        case 9: case 10: case 11: case 14: case 15: case 16: return 0;
        case 12: if (fb_cursor_g) { uint8_t *c = HP(fb_cursor_g + 8); if (nin && in[0]) { if (*c) (*c)--; } else (*c)++; } return 0;
        case 13: if (nin >= 2) set_cursor((int)in[0], (int)in[1]); return 0;
        }
        return kIOReturnUnsupported;
    }
    return kIOReturnUnsupported;
}

/* ------------------------------------------------------------------ MIG dispatcher */
int rt_iokit_msg(uint32_t msg, uint32_t send_size) {
    uint32_t remote = L32(msg + 8);
    R_msg = msg; R_reply = L32(msg + 12); R_id = L32(msg + 20);
    int oi = index_of(remote); struct obj *o = oi ? &objs[oi] : 0; int kind = o ? o->kind : (remote == IO_MASTER ? K_ROOT : 0);
    uint32_t q = msg + 32;		/* first argument of a simple request (after NDR) */
    char s[4096];
    if (rt_trace) rt_log("[iokit] %u to %s\n", R_id, kind_class[kind]);
    switch (R_id) {
    case 2800: { const char *c = kind_class[kind]; reply_bytes(0, c, strlen(c) + 1, 1); return 1; }	/* get_class */
    case 2801: req_str(q, s, sizeof s); { uint32_t ex[1] = { conforms(kind, s) }; reply_ret(0, 1, ex); } return 1;
    case 2802:							/* iterator_next */
        if (!o || o->kind != K_ITER || o->pos >= o->n) { reply_ret(kIOReturnNoDevice, 0, 0); return 1; }
        reply_port(name_of(o->items[o->pos++])); return 1;
    case 2803: if (o) o->pos = 0; reply_ret(0, 0, 0); return 1;
    case 2834: { uint32_t ex[1] = {1}; reply_ret(0, 1, ex); return 1; }			/* iterator_is_valid */
    case 2804: case 2806: case 2813: case 2814: case 2833: {	/* matching services / registry iterators */
        int it = new_obj(K_ITER);
        if (R_id == 2804) {
            req_str(q, s, sizeof s);
            int k = match(s);
            if (rt_trace) rt_log("[iokit] matching %s -> %s\n", s, k ? kind_class[k] : "nothing");
            if (k) { objs[it].items[0] = singleton(k); objs[it].n = 1; }
            if (k == K_FB) disp_open();
        } else if (R_id == 2814 && (kind == K_FB || kind == K_HIDSYS)) { objs[it].items[0] = singleton(K_ROOT); objs[it].n = 1; }
        else if (R_id == 2813 && kind == K_FB) { objs[it].items[0] = singleton(K_DISPLAY); objs[it].n = 1; }
        reply_port(name_of(it)); return 1; }
    case 2849: case 2805: {					/* add_notification: an empty iterator, nothing ever arrives */
        int it = new_obj(K_ITER); reply_port(name_of(it)); return 1; }
    case 2850: { int it = new_obj(K_ITER); reply_port(name_of(it)); return 1; }		/* interest notification */
    case 2827: reply_port(name_of(singleton(K_ROOT))); return 1;
    case 2809: req_str(q, s, sizeof s); if (rt_trace) rt_log("[iokit] from_path %s\n", s);
        reply_ret(kIOReturnNotFound, 0, 0); return 1;
    case 2810: case 2843: { const char *c = kind == K_FB ? "display" : kind_class[kind]; reply_bytes(0, c, strlen(c) + 1, 1); return 1; }
    case 2826: { const char *c = "IOService:/"; reply_bytes(0, c, strlen(c) + 1, 1); return 1; }
    case 2811: { const char *x = props_xml(kind); reply_ool(x, strlen(x) + 1); return 1; }
    case 2812: {
        req_str(q, s, sizeof s);
        const char *x = prop_xml(kind, s);
        if (rt_trace) rt_log("[iokit] %s property %s -> %s\n", kind_class[kind], s, x ? x : "(none)");
        if (!x) { reply_ret(kIOReturnNotFound, 0, 0); return 1; }
        reply_ool(x, strlen(x) + 1); return 1; }
    case 2829: { uint32_t ex[1] = {1}; reply_ret(0, 1, ex); return 1; }		/* in_plane */
    case 2830: { uint32_t ex[1] = {1}; reply_ret(0, 1, ex); return 1; }		/* retain count */
    case 2831: { uint32_t ex[1] = {0}; reply_ret(0, 1, ex); return 1; }		/* busy state */
    case 2832: case 2816: case 2853: case 2851: case 2842: reply_ret(0, 0, 0); return 1;
    case 2828: case 2821: { uint32_t ex[1] = {0}; reply_ret(0, R_id == 2821 ? 1 : 0, ex); return 1; }	/* set_properties: accept */
    case 2815: {							/* service_open(service, task, type) */
        uint32_t type = L32(msg + 48);
        int ck = kind == K_HIDSYS ? (type == 1 ? K_HIDPARAM : K_HIDCONN) : kind == K_FB ? (type == 1 ? K_FBSHARED : K_FBCONN) : 0;
        if (rt_trace) rt_log("[iokit] open %s type %u\n", kind_class[kind], type);
        if (!ck) { reply_ret(kIOReturnUnsupported, 0, 0); return 1; }
        int c = new_obj(ck); objs[c].items[0] = oi; reply_port(name_of(c)); return 1; }
    case 2817: if (o) { reply_port(name_of(o->items[0])); return 1; } break;	/* connect_get_service */
    case 2818: {							/* set_notification_port(type, port, ref) */
        uint32_t port = L32(msg + 28);
        if (kind == K_HIDCONN) event_port = port;
        reply_ret(0, 0, 0); return 1; }
    case 2820: reply_ret(0, 0, 0); return 1;			/* add_client: HID <- framebuffer bounds (already set) */
    case 2819: {							/* map_memory(type, task, addr, size, flags) */
        uint32_t type = L32(msg + 48), g = 0, size = 0;
        if (kind == K_HIDCONN && type == 0) { if (!evg_g) hid_create_shmem(); g = evg_g; size = 8 + EVG_SIZE; }
        else if (kind == K_FBCONN && type == 100) { if (!fb_cursor_g) fb_create_cursor(); g = fb_cursor_g; size = 5356; }
        else if ((kind == K_FBCONN || kind == K_FBSHARED) && (type == 110 || type == 0)) {
            static uint32_t vram_g; if (!vram_g) vram_g = disp_map(VRAM_OFF, dispW * dispH * 4); g = vram_g; size = dispW * dispH * 4; }
        if (rt_trace) rt_log("[iokit] map %s memory %u -> %08x size %x\n", kind_class[kind], type, g, size);
        if (!g) { reply_ret(kIOReturnBadArgument, 0, 0); return 1; }
        uint32_t ex[2] = { g, size }; reply_ret(0, 2, ex); return 1; }
    case 2852: reply_ret(kIOReturnUnsupported, 0, 0); return 1;	/* notification semaphore */
    case 2822: case 2823: case 2824: case 2825: {			/* io_connect_method_* */
        uint32_t sel = L32(q), p = q + 4, in[16] = {0}, out[16] = {0}, nout = 0, nsout = 0, ocnt = 0, nsin = 0;
        int nin = 0; static uint8_t sin[4096], sout[4096];
        if (R_id == 2825) { nsin = L32(p); if (nsin > 4096) nsin = 4096; memcpy(sin, HP(p + 4), nsin); p += 4 + ((nsin + 3) & ~3u); }
        else { nin = (int)L32(p); if (nin > 16) nin = 16; for (int i = 0; i < nin; i++) in[i] = L32(p + 4 + 4 * i); p += 4 + 4 * nin; }
        if (R_id == 2824) { nsin = L32(p); if (nsin > 4096) nsin = 4096; memcpy(sin, HP(p + 4), nsin); }
        else ocnt = L32(p);
        uint32_t kr = method(kind, sel, in, nin, sin, nsin, out, &nout, sout, &nsout);
        if (rt_trace) rt_log("[iokit] %s method %u (%d scalars, %u bytes in) -> %x\n", kind_class[kind], sel, nin, nsin, kr);
        if (kr) { reply_ret(kr, 0, 0); return 1; }
        if (R_id == 2822) { if (nout > ocnt) nout = ocnt; uint32_t ex[17]; ex[0] = nout; for (uint32_t i = 0; i < nout; i++) ex[1 + i] = out[i]; reply_ret(0, 1 + nout, ex); }
        else if (R_id == 2824) reply_ret(0, 0, 0);
        else { if (nsout > ocnt) nsout = ocnt; reply_bytes(0, sout, nsout, 0); }
        return 1; }
    }
    rt_log("[iokit] unhandled request %u to %s (%08x), %u bytes\n", R_id, kind_class[kind], remote, send_size);
    reply_ret(kIOReturnUnsupported, 0, 0);
    return 1;
}
