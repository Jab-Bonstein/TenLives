/*
 * Cheetah x86 EFI loader: boots the Mac OS X 10.0.3 i386 kernel (xnu-124) on 64-bit EFI Macs
 * (target: 2011 Mac mini) and on QEMU + OVMF.
 *
 * xnu-124 was written for a BIOS booter: it expects to be entered in 32-bit protected mode,
 * paging off, flat segments (code 0x28, data 0x20), with the old KERNBOOTSTRUCT at physical
 * 0x11000 and its Mach-O segments at their vmaddr (0x100000...). This loader:
 *   1. reads \cheetah\boot.txt and \cheetah\mach_kernel from its own (FAT) partition,
 *   2. starts the first entry at once (timeout=0); Space, Shift, V, M or Escape held down while it starts shows a small menu,
 *   3. picks a 32 bpp GOP mode (1024x768 preferred) for the kernel's boot framebuffer; where there is only the older UGA, the screen as it is,
 *   4. sizes extended memory from the EFI memory map,
 *   5. ExitBootServices, puts the interrupt hardware in the legacy state the 2001 kernel assumes
 *      (local APIC virtual-wire, I/O APIC masked, HPET legacy routing off),
 *   6. copies the kernel and the boot struct into place and drops to 32-bit protected mode.
 *
 * boot.txt (one entry per line, the first is the default, '#' comments):
 *   Install Mac OS X|rd=disk0s2 -v
 *   Start Mac OS X|rd=disk0s3
 *   timeout=0
 *   own=3		partition 3 of this disk has a Mac OS X that starts by itself (its own boot.efi, its own icon in the Mac's start-up menu).
 *			Where the Mac's firmware can't read that partition, the menu comes up with it as the default, 5 s
 * rd=diskNsM means partition M of the disk this loader was started from (N is only a guess: disks get their numbers as they
 * are found); rd=self is the volume the loader itself is on (a system with its own \cheetah folder). The kernel is told
 * which volume that is by what is written on it, see find_root.
 */
#include "efi.h"

static EFI_SYSTEM_TABLE *ST;
static EFI_BOOT_SERVICES *BS;
static EFI_GUID GOP_GUID  = {0x9042a9de,0x23dc,0x4a38,{0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
static EFI_GUID UGA_GUID  = {0x982c298b,0xf4fa,0x41cb,{0xb8,0x38,0x77,0xaa,0x68,0x8f,0xb8,0x39}};
static EFI_GUID AFB_GUID  = {0xe316e100,0x0751,0x4c49,{0x90,0x56,0x48,0x6c,0x7e,0x47,0x29,0x03}};
static EFI_GUID LIMG_GUID = {0x5b1b31a1,0x9562,0x11d2,{0x8e,0x3f,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static EFI_GUID SFS_GUID  = {0x964e5b22,0x6459,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static EFI_GUID CONCTL_GUID = {0xf42f7782,0x012e,0x4c12,{0x99,0x56,0x49,0xf9,0x43,0x04,0xf7,0x21}};

typedef struct { uint32_t Type, Pad; uint64_t PhysicalStart, VirtualStart, NumberOfPages, Attribute; } EFI_MEMORY_DESCRIPTOR;
#include "himem.h"
typedef EFI_STATUS (*GetMemoryMap_t)(UINTN *Size, EFI_MEMORY_DESCRIPTOR *Map, UINTN *Key, UINTN *DescSize, uint32_t *DescVer);
typedef EFI_STATUS (*ExitBootServices_t)(EFI_HANDLE, UINTN Key);

/* ---------------------------------------------------------------- small libc */
static void *mset(void *d, int c, UINTN n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }
static void *mcpy(void *d, const void *s, UINTN n) {
    uint8_t *p = d; const uint8_t *q = s;
    if (p < q) while (n--) *p++ = *q++; else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
void *memset(void *d, int c, UINTN n) { return mset(d, c, n); }
void *memcpy(void *d, const void *s, UINTN n) { return mcpy(d, s, n); }
static UINTN slen(const char *s) { UINTN n = 0; while (s[n]) n++; return n; }
static int mcmp(const char *a, const char *b, UINTN n) { for (UINTN i = 0; i < n; i++) if (a[i] != b[i]) return 1; return 0; }

static EFI_CONSOLE_CONTROL *conctl;	/* Apple firmware hides ConOut text unless asked for text mode */
static int quiet = 1;			/* nothing is written on the screen before the menu or an error needs it */
static void talk(void) { if (!quiet) return; quiet = 0; if (conctl) conctl->SetMode(conctl, CONSOLE_TEXT); ST->ConOut->ClearScreen(ST->ConOut); }
static void puts16(const char *s) {
    if (quiet) return;
    CHAR16 b[256]; UINTN i = 0;
    for (; *s && i < 254; s++) { if (*s == '\n') b[i++] = '\r'; b[i++] = (CHAR16)(uint8_t)*s; }
    b[i] = 0; ST->ConOut->OutputString(ST->ConOut, b);
}
static void puthex(uint64_t v) { char b[19] = "0x"; for (int i = 0; i < 16; i++) b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15]; b[18] = 0; puts16(b); }
static void putdec(uint64_t v) { char b[24]; int i = 23; b[i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); puts16(b + i); }
static void halt(const char *why) { talk(); puts16("\nCheetah loader: "); puts16(why); puts16("\n"); for (;;) BS->Stall(1000000); }

/* ---------------------------------------------------------------- files */
static EFI_FILE *root;
/* A volume's files, from the firmware itself. OpenCore (and so every Mac with OpenCore Legacy Patcher) puts itself in front of HandleProtocol,
 * looks into each file with "kernel" in its name and says "not found" when a 64-bit program like this one opens a 32-bit kernel.
 * It leaves OpenProtocol alone. (TL-20261228-77D4) */
static EFI_HANDLE me_image;
static EFI_SIMPLE_FS *files_of(EFI_HANDLE h) {
    EFI_SIMPLE_FS *fs = 0; if (!EFI_ERROR(BS->OpenProtocol(h, &SFS_GUID, (void **)&fs, me_image, 0, 2 /* GET_PROTOCOL */)) && fs) return fs;
    fs = 0; return EFI_ERROR(BS->HandleProtocol(h, &SFS_GUID, (void **)&fs)) ? 0 : fs;
}
static void *read_file(const CHAR16 *path, UINTN *size) {
    EFI_FILE *f; if (EFI_ERROR(root->Open(root, &f, path, EFI_FILE_MODE_READ, 0))) return 0;
    UINTN cap = 1 << 20, n = 0; uint8_t *buf = 0;
    for (;;) {
        uint8_t *nb; if (EFI_ERROR(BS->AllocatePool(EfiLoaderData, cap, (void **)&nb))) { f->Close(f); return 0; }
        if (buf) { mcpy(nb, buf, n); BS->FreePool(buf); }
        buf = nb;
        UINTN want = cap - n; if (EFI_ERROR(f->Read(f, &want, buf + n))) { f->Close(f); return 0; }
        n += want;
        if (n < cap) break;
        cap *= 2;
    }
    f->Close(f); *size = n; return buf;
}

static int arg_on(const char *args, const char *key) {	/* "key" is one of the words of args */
    UINTN n = slen(key);
    for (const char *a = args; *a; a++) if ((a == args || a[-1] == ' ') && !mcmp(a, key, n) && (!a[n] || a[n] == ' ')) return 1;
    return 0;
}
/* \cheetah\loader.log: the memory map and what was chosen from it (written before ExitBootServices) */
static char lg[24000]; static UINTN lgn;
static void lput(const char *s) { while (*s && lgn < sizeof lg - 1) lg[lgn++] = *s++; }
static void lhex(uint64_t v, int d) { char b[17]; for (int i = 0; i < d; i++) b[i] = "0123456789abcdef"[(v >> (4 * (d - 1 - i))) & 15]; b[d] = 0; lput(b); }
static void lsave(void) {
    EFI_FILE *f; if (!EFI_ERROR(root->Open(root, &f, L"\\cheetah\\loader.log", 3 /* read, write */, 0))) f->Delete(f);
    if (EFI_ERROR(root->Open(root, &f, L"\\cheetah\\loader.log", 0x8000000000000003ull /* + create */, 0))) return;
    UINTN n = lgn; f->Write(f, &n, lg); f->Close(f);
}
/* \cheetah\once.txt: "rd=... ": kernel flags for this one start (remote tests: fatput it, restart). It is overwritten with "used" first, and
 * that is checked: when the test hangs, the next start is a normal one */
static char once[128];
static void read_once(void) {
    UINTN n = 0, k = 0; char *t = read_file(L"\\cheetah\\once.txt", &n); EFI_FILE *f; if (!t || n < 3 || mcmp(t, "rd=", 3)) return;
    static char u[256]; UINTN w = n < sizeof u ? n : sizeof u; for (UINTN i = 0; i < w; i++) u[i] = i < 4 ? "used"[i] : i == w - 1 ? '\n' : ' ';
    if (EFI_ERROR(root->Open(root, &f, L"\\cheetah\\once.txt", 3 /* read, write */, 0))) return;
    UINTN m = w; EFI_STATUS e = f->Write(f, &m, u); f->Close(f); if (EFI_ERROR(e) || m != w) return;
    char *v = read_file(L"\\cheetah\\once.txt", &k); if (!v || k < 3 || !mcmp(v, "rd=", 3)) return;
    for (UINTN i = 0; i < n && i < sizeof once - 1 && t[i] >= ' '; i++) once[i] = t[i];
}

/* ---------------------------------------------------------------- Wi-Fi firmware
 * Every file in \cheetah\firmware\ (Broadcom brcmfmac*.bin / *.txt, b43 ucode, ...) is read now and, after
 * ExitBootServices, copied to the start of the high RAM region (above the kernel's 512 MB, below the disk cache) with
 * a table in front: "FWTB" n, then n x {char name[56]; u32 phys; u32 len}. A 16-byte pointer record at physical
 * 0x20F80 ("FWTB" phys len) tells the kernel's Wi-Fi drivers where it is. */
#define FW_MAX 63			/* 4 KB table: 8 + 63 x 64 bytes */
static struct { char name[56]; uint8_t *data; UINTN len; } fws[FW_MAX];
static int nfw; static UINTN fw_total;
static void read_firmware_dir(void) {
    EFI_FILE *d; if (EFI_ERROR(root->Open(root, &d, L"\\cheetah\\firmware", EFI_FILE_MODE_READ, 0))) return;
    static uint8_t info[1024];
    for (;;) {
        UINTN n = sizeof info;
        if (EFI_ERROR(d->Read(d, &n, info)) || n == 0) break;
        uint64_t attr = *(uint64_t *)(info + 72);
        CHAR16 *fn = (CHAR16 *)(info + 80);
        if ((attr & 0x10) || fn[0] == '.' || nfw >= FW_MAX) continue;
        CHAR16 path[128] = L"\\cheetah\\firmware\\"; UINTN pl = 0; while (path[pl]) pl++;
        UINTN k = 0; for (; fn[k] && k < 55 && pl + k < 126; k++) { path[pl + k] = fn[k]; fws[nfw].name[k] = (char)fn[k]; }
        path[pl + k] = 0; fws[nfw].name[k] = 0;
        UINTN len = 0; uint8_t *data = read_file(path, &len);
        if (!data || !len) continue;
        fws[nfw].data = data; fws[nfw].len = len; fw_total += (len + 4095) & ~(UINTN)4095; nfw++;
    }
    d->Close(d);
    if (nfw) { puts16("Wi-Fi firmware files: "); putdec(nfw); puts16("\n"); }
}
/* copy the firmware to dest (high RAM, free after ExitBootServices); returns the first byte after it */
static uint64_t place_firmware(uint64_t dest) {
    volatile uint32_t *ptr = (volatile uint32_t *)(UINTN)0x20F80;
    ptr[0] = 0;
    if (!nfw) return dest;
    UINTN table = 4096;
    for (int i = 0; i < nfw; i++) {		/* never copy over a source buffer that is still to be copied */
        uint64_t s = (uint64_t)(UINTN)fws[i].data, e = s + fws[i].len;
        if (s < dest + table + fw_total && e > dest) dest = (e + 4095) & ~4095ull;
    }
    uint8_t *t = (uint8_t *)(UINTN)dest; uint64_t at = dest + table;
    mset(t, 0, table);
    t[0] = 'F'; t[1] = 'W'; t[2] = 'T'; t[3] = 'B'; *(uint32_t *)(t + 4) = (uint32_t)nfw;
    for (int i = 0; i < nfw; i++) {
        uint8_t *e = t + 8 + 64 * i;
        mcpy(e, fws[i].name, 56);
        *(uint32_t *)(e + 56) = (uint32_t)at; *(uint32_t *)(e + 60) = (uint32_t)fws[i].len;
        mcpy((void *)(UINTN)at, fws[i].data, fws[i].len);
        at += (fws[i].len + 4095) & ~(UINTN)4095;
    }
    ptr[1] = (uint32_t)dest; ptr[2] = (uint32_t)(at - dest);
    ((volatile char *)ptr)[0] = 'F'; ((volatile char *)ptr)[1] = 'W'; ((volatile char *)ptr)[2] = 'T'; ((volatile char *)ptr)[3] = 'B';
    return at;
}

/* ---------------------------------------------------------------- Mach-O */
#define MH_MAGIC 0xfeedfaceu
#define FAT_MAGIC_BE 0xbebafecau	/* 0xcafebabe read little-endian */
#define LC_SEGMENT 1
#define LC_UNIXTHREAD 5
typedef struct { uint32_t magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags; } mach_header;
typedef struct { uint32_t cmd, cmdsize; char segname[16]; uint32_t vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects, flags; } segment_command;
#define MAXSEG 16
static struct { uint32_t vmaddr, vmsize, fileoff, filesize; } seg[MAXSEG];
static int nseg; static uint32_t kentry, klow = ~0u, khigh;

static uint32_t be32(uint32_t v) { return __builtin_bswap32(v); }
static const uint8_t *macho_slice(const uint8_t *k, UINTN n) {
    if (*(const uint32_t *)k == FAT_MAGIC_BE) {
        uint32_t na = be32(((const uint32_t *)k)[1]);
        for (uint32_t i = 0; i < na; i++) {
            const uint32_t *a = (const uint32_t *)(k + 8 + 20 * i);
            if (be32(a[0]) == 7) return k + be32(a[2]);	/* CPU_TYPE_I386 */
        }
        return 0;
    }
    return *(const uint32_t *)k == MH_MAGIC ? k : 0;
}
static int parse_kernel(const uint8_t *k) {
    const mach_header *h = (const mach_header *)k;
    const uint8_t *p = k + sizeof *h;
    for (uint32_t i = 0; i < h->ncmds; i++) {
        const segment_command *c = (const segment_command *)p;
        if (c->cmd == LC_SEGMENT && c->vmsize && nseg < MAXSEG) {
            seg[nseg].vmaddr = c->vmaddr; seg[nseg].vmsize = c->vmsize;
            seg[nseg].fileoff = c->fileoff; seg[nseg].filesize = c->filesize; nseg++;
            if (c->vmaddr < klow) klow = c->vmaddr;
            if (c->vmaddr + c->vmsize > khigh) khigh = c->vmaddr + c->vmsize;
        } else if (c->cmd == LC_UNIXTHREAD) {
            /* flavor, count, then i386_thread_state_t: eax ebx ecx edx edi esi ebp esp ss eflags eip */
            kentry = ((const uint32_t *)(p + 16))[10];
        }
        p += c->cmdsize;
    }
    return nseg && kentry;
}

/* ---------------------------------------------------------------- xnu-124 KERNBOOTSTRUCT (i386 layout) */
#define KBS_ADDR 0x11000u
enum { KBS_version = 0, KBS_bootString = 2, KBS_magicCookie = 164, KBS_numIDEs = 168, KBS_rootdev = 172,
       KBS_convmem = 176, KBS_extmem = 180, KBS_graphicsMode = 332, KBS_kernDev = 336, KBS_numBootDrivers = 340,
       KBS_configEnd = 344, KBS_kaddr = 348, KBS_ksize = 352, KBS_video = 8408, KBS_pciInfo = 8432,
       KBS_config = 9468, KBS_SIZE = 62716 };
#define KERNBOOTMAGIC 0xa7a7a7a7u
static void w32(uint32_t a, uint32_t v) { *(volatile uint32_t *)(UINTN)a = v; }

/* ---------------------------------------------------------------- boot.txt */
#define MAXENT 8
static char ent_label[MAXENT][64], ent_args[MAXENT][160];
static int nent, timeout_s = 5; static uint32_t own_part;
static uint32_t want_w, want_h;		/* boot.txt mode=WxH: preferred graphics mode */
static int window1024;
static int want_retina = -1;		/* boot.txt retina=0 or 1; otherwise the loader decides (retina()) */
static int show_bars;			/* boot.txt debug=1: progress bars instead of the Happy Mac */			/* boot.txt window=1024x768: centered 1024x768 instead of full screen */
static void parse_cfg(const char *t, UINTN n) {
    UINTN i = 0;
    while (i < n && nent < MAXENT) {
        UINTN e = i; while (e < n && t[e] != '\n' && t[e] != '\r') e++;
        if (e > i && t[i] != '#') {
            UINTN bar = i; while (bar < e && t[bar] != '|') bar++;
            if (bar < e) {
                UINTN l = bar - i < 63 ? bar - i : 63, a = e - bar - 1 < 159 ? e - bar - 1 : 159;
                mcpy(ent_label[nent], t + i, l); ent_label[nent][l] = 0;
                mcpy(ent_args[nent], t + bar + 1, a); ent_args[nent][a] = 0; nent++;
            } else if (e - i > 6 && t[i] == 'd' && t[i + 1] == 'e' && t[i + 5] == '=') {	/* debug=1 */
                show_bars = t[i + 6] == '1';
            } else if (e - i > 4 && t[i] == 'o' && t[i + 1] == 'w' && t[i + 3] == '=') {	/* own=3 */
                own_part = t[i + 4] >= '1' && t[i + 4] <= '9' ? (uint32_t)(t[i + 4] - '0') : 0;
            } else if (e - i > 7 && t[i] == 'w' && t[i + 1] == 'i' && t[i + 6] == '=') {	/* window=... */
                window1024 = 1;
            } else if (e - i > 7 && t[i] == 'r' && t[i + 1] == 'e' && t[i + 6] == '=') {	/* retina=0 */
                want_retina = t[i + 7] == '1';
            } else if (e - i > 5 && t[i] == 'm' && t[i + 1] == 'o' && t[i + 4] == '=') {	/* mode=WxH */
                UINTN k = i + 5; want_w = 0; want_h = 0;
                while (k < e && t[k] >= '0' && t[k] <= '9') want_w = want_w * 10 + t[k++] - '0';
                if (k < e && t[k] == 'x') k++;
                while (k < e && t[k] >= '0' && t[k] <= '9') want_h = want_h * 10 + t[k++] - '0';
            } else if (e - i > 8 && t[i] == 't' && t[i + 1] == 'i' && t[i + 7] == '=') {
                timeout_s = 0; for (UINTN k = i + 8; k < e && t[k] >= '0' && t[k] <= '9'; k++) timeout_s = timeout_s * 10 + t[k] - '0';
            }
        }
        i = e + 1;
    }
}
/* Is a key held down that asks for the menu? Apple's firmware knows which keys are down (Shift too); others only tell what was typed.
 * Return and the arrows were for the Mac's own start-up menu. */
static EFI_GUID KEYMAP_GUID = {0x5b213447,0x6e73,0x4901,{0xa4,0xf1,0xb8,0x64,0xf3,0xb7,0xa1,0x72}};
typedef struct KEYMAP { uint64_t Revision; EFI_STATUS (*GetKeyStrokes)(struct KEYMAP *, uint16_t *mods, UINTN *n, uint16_t *keys); } KEYMAP;
static int asked(void) {
    KEYMAP *m = 0; if (EFI_ERROR(BS->LocateProtocol(&KEYMAP_GUID, 0, (void **)&m))) m = 0;
    for (int t = 0; t < 6; t++) {
        EFI_INPUT_KEY k; uint16_t mods = 0, keys[16]; UINTN n = 16;
        if (m && !EFI_ERROR(m->GetKeyStrokes(m, &mods, &n, keys))) {
            if (mods & 0x22) return 1;							/* left, right Shift */
            for (UINTN i = 0; i < n && i < 16; i++) if (keys[i] == 0x72c || keys[i] == 0x729 || keys[i] == 0x719 || keys[i] == 0x710) return 1;	/* Space Esc V M */
        }
        while (!EFI_ERROR(ST->ConIn->ReadKeyStroke(ST->ConIn, &k)))
            if (k.UnicodeChar == ' ' || (k.UnicodeChar | 32) == 'v' || (k.UnicodeChar | 32) == 'm' || k.ScanCode == 0x17) return 1;
        BS->Stall(50000);
    }
    return 0;
}
static int menu(void) {
    if (nent <= 1 || (!timeout_s && !asked())) return 0;
    talk(); if (!timeout_s) timeout_s = 60;
    puts16("\nMac OS X 10.0.3 for Intel (Cheetah x86)\n\n");
    for (int i = 0; i < nent; i++) { char b[4] = {' ', '1' + i, ' ', 0}; puts16(b); puts16(ent_label[i]); puts16(i == 0 ? "   (default)\n" : "\n"); }
    puts16("\nPress a number, or wait "); putdec(timeout_s); puts16(" seconds.\n");
    for (int t = 0; t < timeout_s * 10; t++) {
        EFI_INPUT_KEY k;
        if (!EFI_ERROR(ST->ConIn->ReadKeyStroke(ST->ConIn, &k))) {
            if (k.UnicodeChar >= '1' && k.UnicodeChar < '1' + nent) return k.UnicodeChar - '1';
            if (k.UnicodeChar == '\r') return 0;
            t = 0;	/* any other key: stop the countdown at the menu */
            timeout_s = 1 << 20;
        }
        BS->Stall(100000);
    }
    return 0;
}

/* ---------------------------------------------------------------- the start volume
 * Which disk is "disk0" depends on what is plugged in and which driver is quicker, so the kernel gets a mark made from the
 * volume's own header (date it was made, size, volume ID) and looks for the partition that has it: "ROOT" id id flags at
 * physical 0x20FA0. Flag 1: the disk is inside the Mac (or anything but USB): the kernel's internal-disk drivers then
 * register at once and may write. */
static EFI_GUID DPATH_GUID = {0x09576e91,0x6d3f,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static EFI_GUID BIO_GUID = {0x964e5b21,0x6459,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static uint32_t root_id[2], root_flags; static int root_known;
static const uint8_t *dpath(EFI_HANDLE h) { void *p = 0; return EFI_ERROR(BS->HandleProtocol(h, &DPATH_GUID, &p)) ? 0 : p; }
static UINTN dp_len(const uint8_t *n) { return n[2] | n[3] << 8; }
/* offset of the partition node (type 4, 1); 0 = none. bus: 1 = USB seen, 2 = FireWire seen */
static UINTN dp_part(const uint8_t *p, int *bus) {
    UINTN o = 0, r = 0;
    while (p && p[o] != 0x7f && dp_len(p + o) >= 4 && o < 4096) {
        if (p[o] == 3 && (p[o + 1] == 5 || p[o + 1] == 15 || p[o + 1] == 16)) *bus |= 1;
        if (p[o] == 3 && p[o + 1] == 4) *bus |= 2;
        if (p[o] == 4 && p[o + 1] == 1) r = o;
        o += dp_len(p + o);
    }
    return r;
}
static int vol_mark(EFI_HANDLE h, uint32_t id[2]) {	/* the kernel does the same: IOKitBSDInit.cpp cheetah_vol_mark */
    EFI_BLOCK_IO *b = 0; uint64_t at = 0; if (EFI_ERROR(BS->HandleProtocol(h, &BIO_GUID, (void **)&b)) || !b || !b->Media || b->Media->BlockSize > 4096) return 0;
    if (EFI_ERROR(BS->AllocatePages(0, EfiLoaderData, 1, &at))) return 0;
    const uint8_t *v = (const uint8_t *)(UINTN)at + 1024; if (EFI_ERROR(b->ReadBlocks(b, b->Media->MediaId, 0, 4096, (void *)(UINTN)at))) return 0;
    static const uint8_t plus[] = { 16, 17, 18, 19, 40, 41, 42, 43, 44, 45, 46, 47, 104, 105, 106, 107, 108, 109, 110, 111 }, wrap[] = { 2, 3, 4, 5, 18, 19, 20, 21, 22, 23, 124, 125, 126, 127, 128, 129 };
    const uint8_t *w; int n; if (v[0] == 'H' && (v[1] == '+' || v[1] == 'X')) { w = plus; n = sizeof plus; } else if (v[0] == 'B' && v[1] == 'D') { w = wrap; n = sizeof wrap; } else return 0;
    uint32_t a = 0x811c9dc5u, c = 0x01000193u; for (int i = 0; i < n; i++) { a = (a ^ v[w[i]]) * 0x01000193u; c = (c + v[w[i]]) * 0x9e3779b1u; c ^= c >> 15; }
    id[0] = a; id[1] = c; return 1;
}
static EFI_HANDLE part_of(EFI_HANDLE self, uint32_t part) {	/* partition "part" of the disk that self is on */
    int bus = 0; const uint8_t *me = dpath(self); UINTN at = dp_part(me, &bus), n = 0; EFI_HANDLE *hs = 0;
    if (!me || !at || !part || EFI_ERROR(BS->LocateHandleBuffer(2 /* ByProtocol */, &BIO_GUID, 0, &n, &hs))) return 0;
    for (UINTN i = 0; i < n; i++) {
        int b2 = 0; const uint8_t *p = dpath(hs[i]); if (!p || dp_part(p, &b2) != at || mcmp((const char *)p, (const char *)me, at)) continue;
        if ((p[at + 4] | p[at + 5] << 8 | p[at + 6] << 16 | (uint32_t)p[at + 7] << 24) == part) return hs[i];
    }
    return 0;
}
static EFI_FILE *volume_of(EFI_HANDLE h) {
    EFI_SIMPLE_FS *fs = h ? files_of(h) : 0; EFI_FILE *r = 0; return fs && !EFI_ERROR(fs->OpenVolume(fs, &r)) ? r : 0;
}
/* The Mac OS X on partition "part" is in the Mac's start-up menu itself, if the firmware can read that partition. */
static int starts_itself(EFI_HANDLE self, uint32_t part) {
    EFI_HANDLE h = part_of(self, part); if (!h) return 0;
    BS->ConnectController(h, 0, 0, 1);
    EFI_FILE *r = volume_of(h), *f = 0; if (!r) return 0;
    int ok = !EFI_ERROR(r->Open(r, &f, L"\\System\\Library\\CoreServices\\boot.efi", EFI_FILE_MODE_READ, 0)); if (ok) f->Close(f);
    r->Close(r); return ok;
}
static void find_root(EFI_HANDLE self, const char *args) {
    const char *a = args; while (*a && !((a == args || a[-1] == ' ') && !mcmp(a, "rd=", 3))) a++;
    if (!*a) return; a += 3;
    int bus = 0; const uint8_t *me = dpath(self); UINTN at = dp_part(me, &bus); root_flags = me && !bus ? 1 : 0;
    if (!mcmp(a, "self", 4)) { root_known = vol_mark(self, root_id); }
    else if (!mcmp(a, "disk", 4) && me && at) {
        uint32_t part = 0; while (*a && *a != ' ' && *a != 's') a++; if (*a == 's') { a++; } while (*a && *a != ' ' && *a != 's') a++;	/* di-s-k, N, s */
        if (*a == 's') for (a++; *a >= '0' && *a <= '9'; a++) part = part * 10 + *a - '0';
        EFI_HANDLE h = part_of(self, part); if (!h) return;
        root_known = vol_mark(h, root_id);
    }
    puts16(root_known ? "start volume: " : "start volume: no mark\n"); if (root_known) { puthex((uint64_t)root_id[0] << 32 | root_id[1]); puts16(root_flags ? " (internal)\n" : "\n"); }
}

/* ---------------------------------------------------------------- graphics */
#include "happyslot.h"
static uint32_t fb_base, fb_w, fb_h, fb_rowbytes;
/* The screens Apple calls Retina (12-inch MacBook 2304x1440, 13-inch 2560x1600, 15-inch 2880x1800, iMac 4096x2304 and 5120x2880) and 4K ones.
 * Not 2560x1440: the 27-inch iMacs and displays before Retina. boot.txt: retina=0 or retina=1 decides instead. */
static int retina(void) {
    if (want_retina >= 0) return want_retina && fb_w >= 2048 && fb_h >= 1200;
    return fb_w >= 2304 && fb_h >= 1440 && !(fb_w == 2560 && fb_h == 1440);
}

/* Macs up to early 2008 (issue 8: MacBook Pro mid 2007 and early 2008) have no GOP, only its forerunner UGA. That one draws, but doesn't say
 * where the picture is in memory. Apple's firmware has a protocol of its own for that; its answer is checked by drawing a dot and looking for
 * it there, and if it is wrong or missing the dot is looked for in the memory of the graphics card. The screen keeps the size it has. */
static EFI_UGA *uga;
static void dot(uint32_t y, uint32_t c) {
    EFI_GOP_PIXEL p = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16), 0 };
    uga->Blt(uga, &p, EfiBltVideoFill, 0, 0, 0, y, 1, 1, 0);
}
static uint32_t at(uint64_t a) { return *(volatile uint32_t *)(UINTN)a & 0xffffff; }
/* is the first point of line y at this address? */
static int shows(uint64_t a, uint32_t y) { dot(y, 0x12a65c); if (at(a) != 0x12a65c) return 0; dot(y, 0xe35917); return at(a) == 0xe35917; }
static uint32_t line_len(uint64_t base, uint32_t w) {
    dot(1, 0x12a65c);
    for (uint32_t n = w * 4; n <= w * 4 + 16384; n += 4)
        if (at(base + n) == 0x12a65c) { if (shows(base + n, 1)) return n; dot(1, 0x12a65c); }
    return 0;
}
static uint32_t pci32(uint32_t dev, uint32_t reg) {
    uint32_t v; __asm__ volatile("outl %%eax, %%dx" :: "a"(0x80000000u | dev << 8 | reg), "d"((uint16_t)0xcf8));
    __asm__ volatile("inl %%dx, %%eax" : "=a"(v) : "d"((uint16_t)0xcfc)); return v;
}
static uint64_t find_picture(void) {
    for (uint32_t dev = 0; dev < 0x10000; dev++) {		/* bus, device, function */
        if ((dev & 7) && !(pci32(dev & ~7u, 0x0c) & 0x800000)) { dev |= 7; continue; }	/* only one function */
        if (pci32(dev, 0) == 0xffffffff) { if (!(dev & 7)) dev |= 7; continue; }
        if (pci32(dev, 8) >> 24 != 3 || !(pci32(dev, 4) & 2)) continue;		/* graphics cards whose memory is switched on */
        for (uint32_t r = 0x10; r < 0x28; r += 4) {
            uint32_t b = pci32(dev, r); int wide = !(b & 1) && (b & 6) == 4;
            uint32_t high = wide ? pci32(dev, r + 4) : 0; if (wide) r += 4;
            if ((b & 9) != 8 || !(b & ~15u) || high) continue;		/* picture memory is "prefetchable", registers are not */
            uint64_t from = b & ~15u; dot(0, 0x12a65c);
            for (uint64_t a = from; a < from + (16 << 20); a += 4096)
                if (at(a) == 0x12a65c) { if (shows(a, 0)) return a; dot(0, 0x12a65c); }
        }
    }
    return 0;
}
static int old_screen(void) {
    APPLE_FB_INFO *info = 0; uint64_t base = 0; uint32_t size = 0, row = 0, w = 0, h = 0, depth = 0, hz = 0; uga = 0;
    if (EFI_ERROR(BS->HandleProtocol(ST->ConsoleOutHandle, &UGA_GUID, (void **)&uga)) || !uga)
        if (EFI_ERROR(BS->LocateProtocol(&UGA_GUID, 0, (void **)&uga))) uga = 0;
    if (EFI_ERROR(BS->LocateProtocol(&AFB_GUID, 0, (void **)&info)) || !info || EFI_ERROR(info->GetInfo(info, &base, &size, &row, &w, &h, &depth))
        || depth != 32 || base >> 32 || w < 640 || h < 480 || row < w * 4) base = 0;
    if (uga) {
        if (!base && (EFI_ERROR(uga->GetMode(uga, &w, &h, &depth, &hz)) || w < 640 || h < 480 || w > 8192 || h > 8192)) return 0;
        if (!base || !shows(base, 0)) { base = find_picture(); row = 0; }
        if (base && (!row || !shows(base + row, 1))) row = line_len(base, w);
    }
    if (!base || !row) return 0;
    fb_base = (uint32_t)base; fb_w = w; fb_h = h; fb_rowbytes = row; return 1;
}

static void new_screen(EFI_GOP *gop) {
    int best = -1; uint32_t bestscore = 0;
    fb_w = gop->Mode->Info->HorizontalResolution; fb_h = gop->Mode->Info->VerticalResolution;
    int now = retina() ? (int)gop->Mode->Mode : -1;	/* the firmware shows a Retina screen's own size: keep that one, also when smaller ones are offered */
    for (uint32_t m = 0; m < gop->Mode->MaxMode; m++) {
        UINTN sz; EFI_GOP_MODE_INFO *mi;
        if (EFI_ERROR(gop->QueryMode(gop, m, &sz, &mi))) continue;
        if (mi->PixelFormat != 1 && mi->PixelFormat != 0) continue;	/* BGRX / RGBX 32 bpp only */
        uint32_t w = mi->HorizontalResolution, h = mi->VerticalResolution, score;
        if (want_w && w == want_w && h == want_h) score = 2000000;	/* boot.txt mode= */
        else if ((int)m == now) score = 1500000;
        else if (w == 1024 && h == 768) score = 1000000;		/* what the 10.0 WindowServer was tuned for */
        else if (w <= 1600 && h <= 1200) score = w * h / 4; else score = 1;
        if (mi->PixelFormat == 1) score += 1;
        if (score > bestscore) { bestscore = score; best = (int)m; }
    }
    if (best >= 0 && (uint32_t)best != gop->Mode->Mode) gop->SetMode(gop, (uint32_t)best);
    EFI_GOP_MODE_INFO *i = gop->Mode->Info;
    if (gop->Mode->FrameBufferBase >> 32) halt("framebuffer above 4 GB");
    fb_base = (uint32_t)gop->Mode->FrameBufferBase; fb_w = i->HorizontalResolution; fb_h = i->VerticalResolution;
    fb_rowbytes = i->PixelsPerScanLine * 4;
}

static void pick_mode(void) {
    EFI_GOP *gop = 0;
    if (EFI_ERROR(BS->HandleProtocol(ST->ConsoleOutHandle, &GOP_GUID, (void **)&gop)) || !gop)
        if (EFI_ERROR(BS->LocateProtocol(&GOP_GUID, 0, (void **)&gop))) gop = 0;
    if (gop) new_screen(gop); else if (!old_screen()) halt("no graphics (neither GOP nor UGA)");
    /* the Mac OS X 10.0 boot screen: gray, with the Happy Mac in the middle (2x) */
    for (uint32_t y = 0; y < fb_h; y++) {
        volatile uint32_t *row = (volatile uint32_t *)(UINTN)(fb_base + y * fb_rowbytes);
        for (uint32_t x = 0; x < fb_w; x++) row[x] = HAPPY_BG;
    }
    uint32_t sc = retina() ? (fb_h >= 1800 ? 6 : 4) : fb_h >= 900 ? 3 : 2, ox = (fb_w - 32 * sc) / 2, oy = (fb_h - 32 * sc) / 2;
    for (uint32_t y = 0; happy.have && y < 32 * sc; y++) {
        volatile uint32_t *row = (volatile uint32_t *)(UINTN)(fb_base + (oy + y) * fb_rowbytes) + ox;
        for (uint32_t x = 0; x < 32 * sc; x++) row[x] = happy.px[(y / sc) * 32 + x / sc];
    }
}

/* status bars (top-left), so a photo of the screen shows how far the hand-off got:
 *   row 0 white   loader running, graphics mode set (length: MB of RAM found above 1 MB / 4)
 *   row 1 green   kernel destination reserved in the firmware (red: not, the trampoline copies)
 *   row 2 blue    ExitBootServices done
 *   row 3 yellow  kernel and boot struct in place
 *   row 4 magenta 32-bit protected mode reached, jumping into the kernel */
static void bar(int row, uint32_t color, uint32_t len) {
    if (!fb_base || !show_bars) return;
    if (len > fb_w) len = fb_w;
    for (uint32_t y = 8 + row * 14; y < 8 + row * 14 + 10 && y < fb_h; y++) {
        volatile uint32_t *p = (volatile uint32_t *)(UINTN)(fb_base + y * fb_rowbytes);
        for (uint32_t x = 8; x < 8 + len; x++) p[x] = color;
    }
}

/* ---------------------------------------------------------------- legacy interrupt state */
static inline uint64_t rdmsr(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return ((uint64_t)hi << 32) | lo; }
static void legacy_irq_setup(void) {
    /* local APIC: virtual wire (LINT0 = ExtINT, LINT1 = NMI) so the 8259 PIC reaches the CPU */
    uint64_t apicbase = rdmsr(0x1b);
    if (apicbase & (1 << 11)) {
        volatile uint32_t *lapic = (volatile uint32_t *)(UINTN)(apicbase & 0xfffff000u);
        lapic[0xf0 / 4] = (lapic[0xf0 / 4] | 0x100) & ~0x200u;	/* SVR: enabled, focus check on */
        lapic[0x80 / 4] = 0;				/* TPR: accept everything */
        lapic[0x320 / 4] = 0x10000;			/* timer masked */
        lapic[0x340 / 4] = 0x10000;			/* perf counter masked */
        lapic[0x350 / 4] = 0x700;			/* LINT0: ExtINT, edge, unmasked */
        lapic[0x360 / 4] = 0x400;			/* LINT1: NMI */
        lapic[0x370 / 4] = 0x10000;			/* error masked */
    }
    /* I/O APIC at its usual address: mask every redirection entry (the PIC delivers instead) */
    volatile uint32_t *ioapic = (volatile uint32_t *)(UINTN)0xfec00000u;
    ioapic[0] = 1; uint32_t ver = ioapic[4];
    if (ver != 0xffffffffu) {
        uint32_t n = ((ver >> 16) & 0xff) + 1;
        for (uint32_t i = 0; i < n && i < 120; i++) { ioapic[0] = 0x10 + 2 * i; ioapic[4] = 0x10000; ioapic[0] = 0x11 + 2 * i; ioapic[4] = 0; }
    }
    /* HPET: if the firmware enabled legacy replacement routing it steals IRQ0 from the PIT */
    volatile uint32_t *hpet = (volatile uint32_t *)(UINTN)0xfed00000u;
    if (hpet[0] != 0xffffffffu && hpet[0] != 0) hpet[0x10 / 4] &= ~3u;
    /* 8259: fully masked until the kernel programs it */
    __asm__ volatile("outb %%al, $0x21; outb %%al, $0xa1" :: "a"(0xff));
}

/* ---------------------------------------------------------------- trampoline */
extern uint8_t tramp_start[], tramp_end[];
#define TRAMP_ADDR 0x10000u		/* code */
#define GDT_ADDR   0x10c00u
#define GDTR_ADDR  0x10d00u
#define STACK_TOP  0x10ff0u
__asm__(
    ".text\n.globl tramp_start\n.globl tramp_end\n"
    "tramp_start:\n"
    "  cli\n"
    "  lgdt (%rdx)\n"
    "  mov %r8, %rsp\n"
    "  mov %ecx, %ebx\n"			/* kernel entry, survives the mode switches */
    "  lea 1f(%rip), %rax\n"
    "  pushq $0x28\n"
    "  pushq %rax\n"
    "  lretq\n"
    ".code32\n"
    "1:\n"
    "  mov $0x20, %ax\n  mov %ax, %ds\n  mov %ax, %es\n  mov %ax, %ss\n  mov %ax, %fs\n  mov %ax, %gs\n"
    "  mov %cr0, %eax\n  and $0x7fffffff, %eax\n  mov %eax, %cr0\n"	/* paging off: leaves long mode */
    "  mov $0xc0000080, %ecx\n  rdmsr\n  and $0xfffffeff, %eax\n  wrmsr\n"	/* EFER.LME off */
    "  xor %eax, %eax\n  mov %eax, %cr4\n  mov %eax, %cr3\n"
    /* copy descriptor at 0x10e00: src, dst, len, fb, rowbytes (len 0: kernel already in place) */
    "  mov 0x10e08, %ecx\n  test %ecx, %ecx\n  jz 3f\n"
    "  mov 0x10e00, %esi\n  mov 0x10e04, %edi\n"
    "  cmp %esi, %edi\n  jb 2f\n"
    "  lea -1(%esi,%ecx), %esi\n  lea -1(%edi,%ecx), %edi\n  std\n  rep movsb\n  cld\n  jmp 3f\n"
    "2: cld\n  rep movsb\n"
    "3: mov 0x10e0c, %edi\n  test %edi, %edi\n  jz 5f\n"
    "  mov 0x10e10, %edx\n  lea (%edx,%edx,8), %eax\n  shl $4, %eax\n  add %eax, %edi\n"	/* row 4: y = 8 + 4*14 = 64 -> fb + 64*rowbytes (approx 9*16) */
    "  mov $10, %esi\n"
    "4: push %edi\n  mov $200, %ecx\n  mov $0x00ff00ff, %eax\n  rep stosl\n  pop %edi\n  add %edx, %edi\n  dec %esi\n  jnz 4b\n"
    "5: xor %eax, %eax\n"
    "  jmp *%ebx\n"
    ".code64\n"
    "tramp_end:\n");

/* ---------------------------------------------------------------- main */

#include "smbios.h"
static void mac_identity(void)
{
    static const uint8_t g[16] = { 0x31,0x2d,0x9d,0xeb,0x88,0x2d,0xd3,0x11,0x9a,0x16,0x00,0x90,0x27,0x3f,0xc1,0x4d };
    volatile struct cheetah_mac *m = (volatile struct cheetah_mac *)(UINTN)0x20f00;	/* 0x20f80 is the Wi-Fi firmware pointer: both were there until Dec 23 */
    for (UINTN i = 0; i < sizeof *m; i++) ((volatile uint8_t *)m)[i] = 0;
    struct cte { uint8_t guid[16]; void *table; } *ct = (struct cte *)ST->ConfigurationTable;
    const uint8_t *e = 0;
    for (UINTN i = 0; i < ST->NumberOfTableEntries && !e; i++)
        if (!mcmp((const char *)ct[i].guid, (const char *)g, 16)) e = ct[i].table;
    if (!e || mcmp((const char *)e, "_SM_", 4) || mcmp((const char *)e + 16, "_DMI_", 5)) return;
    uint32_t len = *(const uint16_t *)(e + 22), at = *(const uint32_t *)(e + 24);
    if (at < 0x1000 || len < 8) return;
    smb_parse((const uint8_t *)(UINTN)at, len, m);
    m->magic[1] = 'M'; m->magic[2] = 'B'; m->magic[3] = 'I'; m->magic[0] = 'S';
}

/* ---- ACPI power: what the kernel needs to restart and power off, read here while the tables are easy to reach.
 * Result at physical 0x207c0 (reserved low pages, after the big-RAM table):
 *   "ACPI", u8 reset_space (0 memory, 1 I/O, 2 PCI config, 0xff none), u8 reset_value, u8 s5a, u8 s5b (0xff = no _S5_),
 *   u64 reset_addr, u32 pm1a_cnt, u32 pm1b_cnt (I/O ports; 0 = none),
 *   u32 pm1a_evt, u32 pm1b_evt, u32 gpe0_blk, u32 gpe1_blk, u8 pm1_evt_len, u8 gpe0_len, u8 gpe1_len, u8 pad
 *   (event blocks: the kernel clears every wake source before S5, or the Mac powers straight back on) */
static int acpi_sig(const uint8_t *t, const char *sig) { return t && !mcmp((const char *)t, sig, 4); }
static void acpi_power(void)
{
    static const uint8_t g20[16] = { 0x71,0xe8,0x68,0x88,0xf1,0xe4,0xd3,0x11,0xbc,0x22,0x00,0x80,0xc7,0x3c,0x88,0x81 };
    static const uint8_t g10[16] = { 0x30,0x2d,0x9d,0xeb,0x88,0x2d,0xd3,0x11,0x9a,0x16,0x00,0x90,0x27,0x3f,0xc1,0x4d };
    volatile uint8_t *o = (volatile uint8_t *)(UINTN)0x207c0;
    o[0] = 0;
    const uint8_t *rsdp = 0;
    struct cte { uint8_t guid[16]; void *table; } *ct = (struct cte *)ST->ConfigurationTable;
    for (UINTN i = 0; i < ST->NumberOfTableEntries && !rsdp; i++)
        if (!mcmp((const char *)ct[i].guid, (const char *)g20, 16)) rsdp = ct[i].table;
    for (UINTN i = 0; i < ST->NumberOfTableEntries && !rsdp; i++)
        if (!mcmp((const char *)ct[i].guid, (const char *)g10, 16)) rsdp = ct[i].table;
    if (!rsdp || mcmp((const char *)rsdp, "RSD PTR ", 8)) return;
    const uint8_t *fadt = 0;
    uint64_t xsdt = rsdp[15] >= 2 ? *(const uint64_t *)(rsdp + 24) : 0;
    uint32_t rsdt = *(const uint32_t *)(rsdp + 16);
    if (xsdt && acpi_sig((const uint8_t *)(UINTN)xsdt, "XSDT")) {
        const uint8_t *x = (const uint8_t *)(UINTN)xsdt;
        uint32_t len = *(const uint32_t *)(x + 4);
        for (uint32_t k = 36; k + 8 <= len && !fadt; k += 8) {
            const uint8_t *t = (const uint8_t *)(UINTN)*(const uint64_t *)(x + k);
            if (acpi_sig(t, "FACP")) fadt = t;
        }
    }
    if (!fadt && rsdt && acpi_sig((const uint8_t *)(UINTN)rsdt, "RSDT")) {
        const uint8_t *r = (const uint8_t *)(UINTN)rsdt;
        uint32_t len = *(const uint32_t *)(r + 4);
        for (uint32_t k = 36; k + 4 <= len && !fadt; k += 4) {
            const uint8_t *t = (const uint8_t *)(UINTN)*(const uint32_t *)(r + k);
            if (acpi_sig(t, "FACP")) fadt = t;
        }
    }
    if (!fadt) return;
    uint32_t flen = *(const uint32_t *)(fadt + 4), flags = flen >= 116 ? *(const uint32_t *)(fadt + 112) : 0;
    uint8_t rspace = 0xff, rval = 0; uint64_t raddr = 0;
    if (flen >= 129 && (flags & (1u << 10))) {		/* RESET_REG_SUP */
        rspace = fadt[116]; raddr = *(const uint64_t *)(fadt + 120); rval = fadt[128];
    }
    uint32_t pm1a = *(const uint32_t *)(fadt + 64), pm1b = *(const uint32_t *)(fadt + 68);
    /* \_S5_ in the DSDT: NameOp '_S5_' PackageOp PkgLength NumElements, then SLP_TYPa, SLP_TYPb */
    uint8_t s5a = 0xff, s5b = 0xff;
    uint64_t dsdt = *(const uint32_t *)(fadt + 40);
    if (flen >= 148 && *(const uint64_t *)(fadt + 140)) dsdt = *(const uint64_t *)(fadt + 140);
    const uint8_t *d = (const uint8_t *)(UINTN)dsdt;
    if (acpi_sig(d, "DSDT")) {
        uint32_t len = *(const uint32_t *)(d + 4);
        for (uint32_t i = 36; i + 12 < len; i++) {
            if (d[i] != '_' || mcmp((const char *)d + i, "_S5_", 4)) continue;
            if (!(d[i - 1] == 0x08 || (d[i - 2] == 0x08 && d[i - 1] == '\\'))) continue;
            const uint8_t *q = d + i + 4;
            if (*q++ != 0x12) continue;			/* PackageOp */
            q += (*q >> 6) + 1;				/* PkgLength */
            q++;					/* NumElements */
            uint8_t v[2];
            for (int e = 0; e < 2; e++) {
                if (*q == 0x0a) { v[e] = q[1]; q += 2; }	/* BytePrefix */
                else if (*q == 0x00 || *q == 0x01) { v[e] = *q; q++; }	/* Zero / One */
                else if (*q == 0xff) { v[e] = 0; q++; }		/* Ones: unusual, treat as 0 */
                else { v[e] = *q; q++; }
            }
            s5a = v[0] & 7; s5b = v[1] & 7;
            break;
        }
    }
    o[4] = rspace; o[5] = rval; o[6] = s5a; o[7] = s5b;
    *(volatile uint64_t *)(o + 8) = raddr;
    *(volatile uint32_t *)(o + 16) = pm1a; *(volatile uint32_t *)(o + 20) = pm1b;
    *(volatile uint32_t *)(o + 24) = *(const uint32_t *)(fadt + 56);	/* PM1a_EVT_BLK */
    *(volatile uint32_t *)(o + 28) = *(const uint32_t *)(fadt + 60);	/* PM1b_EVT_BLK */
    *(volatile uint32_t *)(o + 32) = *(const uint32_t *)(fadt + 80);	/* GPE0_BLK */
    *(volatile uint32_t *)(o + 36) = *(const uint32_t *)(fadt + 84);	/* GPE1_BLK */
    o[40] = fadt[88]; o[41] = fadt[92]; o[42] = fadt[93]; o[43] = 0;	/* PM1_EVT_LEN, GPE0_BLK_LEN, GPE1_BLK_LEN */
    o[0] = 'A'; o[1] = 'C'; o[2] = 'P'; o[3] = 'I';
}

EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st) {
    ST = st; BS = st->BootServices; me_image = image;
    BS->SetWatchdogTimer(0, 0, 0, 0);
    if (EFI_ERROR(BS->LocateProtocol(&CONCTL_GUID, 0, (void **)&conctl))) conctl = 0;

    EFI_LOADED_IMAGE *li; EFI_SIMPLE_FS *fs;
    if (EFI_ERROR(BS->HandleProtocol(image, &LIMG_GUID, (void **)&li)) ||
        !(fs = files_of(li->DeviceHandle)) ||
        EFI_ERROR(fs->OpenVolume(fs, &root))) halt("cannot open the boot partition");

    UINTN cn = 0; char *cfg = read_file(L"\\cheetah\\boot.txt", &cn);
    if (cfg) parse_cfg(cfg, cn);
    if (!nent) { mcpy(ent_label[0], "Mac OS X", 9); mcpy(ent_args[0], "rd=disk0s2 -v", 14); nent = 1; }
    if (!mcmp(ent_args[0], "rd=self", 7)) {	/* this Mac OS X was chosen itself: what the installer on the same disk wanted started next is done */
        EFI_FILE *mine = root, *first = volume_of(part_of(li->DeviceHandle, 1));
        if (first) { root = first; read_once(); once[0] = 0; root = mine; first->Close(first); }
    }
    read_once();
    int own = own_part ? starts_itself(li->DeviceHandle, own_part) : 0;
    if (own_part && !own && !once[0]) {		/* it can't be in the Mac's own menu: ours, with it as the first entry */
        for (int i = 1; i < nent; i++) {
            const char *p = ent_args[i]; UINTN d = 0; while (p[d] && p[d] != ' ') d++;
            if (d < 9 || mcmp(p, "rd=disk", 7) || p[d - 2] != 's' || (uint32_t)(p[d - 1] - '0') != own_part) continue;
            static char l[64], g[160]; mcpy(l, ent_label[i], 64); mcpy(g, ent_args[i], 160);
            for (; i > 0; i--) { mcpy(ent_label[i], ent_label[i - 1], 64); mcpy(ent_args[i], ent_args[i - 1], 160); }
            mcpy(ent_label[0], l, 64); mcpy(ent_args[0], g, 160); timeout_s = 5; break;
        }
    }
    int choice = once[0] ? 0 : menu();
    const char *args = once[0] ? once : ent_args[choice];
    puts16("\nStarting: "); puts16(ent_label[choice]); puts16("  ["); puts16(args); puts16("]\n");
    if (quiet) { if (conctl) conctl->SetMode(conctl, CONSOLE_GRAPHICS); pick_mode(); }		/* the gray screen with the Happy Mac, before the slow part */

    /* Wi-Fi network for the kernel's Atheros driver: \cheetah\wifi.txt (SSID line, password line) */
    static char wifi[1904]; UINTN wn = 0;
    { char *wf = read_file(L"\\cheetah\\wifi.txt", &wn);	/* copy now: the kernel load may reuse that pool */
      if (wf) { if (wn > 1900) wn = 1900; for (UINTN i = 0; i < wn; i++) wifi[i] = wf[i]; } else wn = 0; }
    read_firmware_dir();
    find_root(li->DeviceHandle, args);

    /* Dec 19: an entry may name its own kernel file ("kernel=mach_kernel.good" in its flags), so a known-good kernel
     * stays one menu pick away while a new one is tested */
    static CHAR16 kpath[80] = L"\\cheetah\\mach_kernel";
    for (const char *a = args; *a; a++) {
        if ((a == args || a[-1] == ' ') && a[0] == 'k' && a[1] == 'e' && a[2] == 'r' && a[3] == 'n' && a[4] == 'e' && a[5] == 'l' && a[6] == '=') {
            const char *n = a + 7; int i = 9;		/* after "\cheetah\" */
            while (*n && *n != ' ' && i < 78) kpath[i++] = (CHAR16)*n++;
            kpath[i] = 0;
            break;
        }
    }
    UINTN kn = 0; uint8_t *kfile = read_file(kpath, &kn);
    if (!kfile) { puts16("\n"); puts16("kernel file not found, using \\cheetah\\mach_kernel\n");
                  kfile = read_file(L"\\cheetah\\mach_kernel", &kn); }
    if (!kfile) halt("\\cheetah\\mach_kernel not found\nTurn the Mac off, then hold Option while it starts and choose this disk in the Mac's own menu.");
    const uint8_t *k = macho_slice(kfile, kn);
    if (!k || !parse_kernel(k)) halt("mach_kernel is not an i386 Mach-O kernel");
    puts16("kernel "); puthex(klow); puts16("-"); puthex(khigh); puts16(" entry "); puthex(kentry); puts16("\n");

    /* Reserve the low pages (trampoline, GDT, boot struct) and the kernel's link range now, while the
     * firmware still tracks memory; then load the kernel straight into place. If the range belongs to
     * something (even this loader), build a flat copy elsewhere and let the trampoline move it. */
    uint64_t low = 0x10000;
    int low_ok = !EFI_ERROR(BS->AllocatePages(2 /* AllocateAddress */, EfiLoaderData, 0x11, &low));
    uint64_t kdst = klow;
    UINTN kpages = (khigh - klow + 4095) / 4096;
    int kres_ok = !EFI_ERROR(BS->AllocatePages(2, EfiLoaderData, kpages, &kdst));
    uint64_t flat = 0xFFFFFFFFull;
    if (!kres_ok && EFI_ERROR(BS->AllocatePages(1 /* AllocateMaxAddress */, EfiLoaderData, kpages, &flat)))
        halt("no memory below 4 GB for the kernel");
    uint8_t *kimage = kres_ok ? (uint8_t *)(UINTN)klow : (uint8_t *)(UINTN)flat;
    mset(kimage, 0, kpages * 4096);
    for (int i = 0; i < nseg; i++)
        mcpy(kimage + (seg[i].vmaddr - klow), k + seg[i].fileoff, seg[i].filesize);
    puts16(low_ok ? "low pages reserved\n" : "low pages busy (used anyway)\n");
    puts16(kres_ok ? "kernel loaded in place\n" : "kernel range busy: staged above, the trampoline moves it\n");

    if (!quiet) { if (conctl) conctl->SetMode(conctl, CONSOLE_GRAPHICS); pick_mode(); }

    /* 32 MB of RAM above the kernel's 512 MB for the big-endian shadow framebuffer (+ its compare copy): the 2001 kernel
     * can't find 8 MB physically contiguous for 1920x1080, and grabbing it early breaks init.
     * Passed as shadow=0x...; the kernel never treats this RAM as its own (extmem is capped below it). */
    static char argbuf[260];
    static uint64_t shadow_at;	/* RAM the shadow framebuffer took (32 MB); the high cache starts after it */
    {
        int n = 0; for (const char *a = args; *a && n < 130; a++) argbuf[n++] = *a;
        for (uint64_t at = 0x20000000; at < 0xF0000000ull; at += 0x2000000) {
            uint64_t sh = at; shadow_at = at;
            if (EFI_ERROR(BS->AllocatePages(2 /* AllocateAddress */, EfiLoaderData, 8192, &sh))) continue;
            const char *k2 = " shadow=0x"; while (*k2) argbuf[n++] = *k2++;
            for (int b = 28; b >= 0; b -= 4) argbuf[n++] = "0123456789abcdef"[(at >> b) & 15];
            break;
        }
        argbuf[n] = 0; args = argbuf;
        if (show_bars) { puts16("boot args: "); puts16(args); puts16("\n"); }
    }
    bar(1, kres_ok ? 0x0000c000 : 0x00c00000, 200);

    /* memory map -> extended memory: usable RAM contiguous from 1 MB, capped at 1 GB (the 2001 VM sizing) */
    UINTN msize = 0, key = 0, dsize = 0; uint32_t dver; EFI_MEMORY_DESCRIPTOR *map = 0;
    GetMemoryMap_t GetMemoryMap = (GetMemoryMap_t)BS->GetMemoryMap;
    ExitBootServices_t ExitBS = (ExitBootServices_t)BS->ExitBootServices;
    uint64_t extend = 0x100000; static hm_range hm_prog, hm_cache;
    for (int tries = 0; tries < 8; tries++) {
        msize = 0; GetMemoryMap(&msize, 0, &key, &dsize, &dver);
        msize += 8 * dsize;
        if (!map && EFI_ERROR(BS->AllocatePool(EfiLoaderData, msize + 64 * dsize, (void **)&map))) halt("no memory for the memory map");
        msize += 56 * dsize;
        if (EFI_ERROR(GetMemoryMap(&msize, map, &key, &dsize, &dver))) continue;
        /* usable after ExitBootServices: loader code/data, boot services code/data, conventional */
        extend = 0x100000;
        for (int grew = 1; grew; ) {
            grew = 0;
            for (UINTN o = 0; o < msize; o += dsize) {
                EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((uint8_t *)map + o);
                /* free after ExitBootServices: loader/boot-services code+data (1-4), conventional (7);
                 * RAM the firmware keeps but this kernel never calls back into: runtime code/data (5, 6),
                 * ACPI reclaim/NVS (9, 10), small reserved blocks (0) like OVMF's 0x800000 area.
                 * Stop at MMIO (11, 12), unusable (8) and gaps. */
                uint64_t s = d->PhysicalStart, e = s + d->NumberOfPages * 4096;
                int ok = (d->Type >= 1 && d->Type <= 7) || d->Type == 9 || d->Type == 10 ||
                         (d->Type == 0 && e - s <= (16u << 20));
                if (!ok) continue;
                if (s <= extend && e > extend) { extend = e; grew = 1; }
            }
        }
        /* Cheetah high cache: RAM above the shadow framebuffer that this kernel never maps (extmem is capped at
         * 512 MB). Only memory that is plainly free after ExitBootServices (types 1-4, 7), contiguous, below 4 GB.
         * The USB disk driver uses it as a disk cache through a small mapping window (boot-args hicache_*). */
        {
            uint64_t big = 0; UINTN fwb = nfw ? fw_total + 8192 : 0; int two = arg_on(args, "himem=2");
            for (UINTN o = 0; o < msize; o += dsize) { EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((uint8_t *)map + o); if (hm_free(d) && d->PhysicalStart >= 0x100000000ull) big += d->NumberOfPages * 4096; }
            if (two) hm_pick((uint8_t *)map, msize, dsize, shadow_at, big, fwb, &hm_prog, &hm_cache);
            else hm_before((uint8_t *)map, msize, dsize, shadow_at, arg_on(args, "himem=1"), &hm_prog, &hm_cache);
            if (tries == 0) {
                lgn = 0; if (own_part) { lput("own "); lhex(own_part, 1); lput(own ? " in the Mac's menu\n" : " not readable by the firmware\n"); }
                lput("args "); lput(args); lput("\nprograms "); lhex(hm_prog.s, 9); lput(" "); lhex(hm_prog.e, 9); lput("  cache "); lhex(hm_cache.s, 9); lput(" "); lhex(hm_cache.e, 9);
                lput("  above 4 GB "); lhex(big, 10); lput("  firmware "); lhex(fwb, 8); lput("  kernel "); lhex((uint64_t)(UINTN)kimage, 9); lput("  loader "); lhex((uint64_t)(UINTN)&lgn, 9); lput("\n");
                for (UINTN o = 0; o < msize; o += dsize) { EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((uint8_t *)map + o);
                    lhex(d->Type, 2); lput(" "); lhex(d->PhysicalStart, 10); lput(" "); lhex(d->PhysicalStart + d->NumberOfPages * 4096, 10); lput(" "); lhex(d->Attribute, 16); lput("\n"); }
                lsave();
            }
        }
        if (tries == 0) {	/* report once (drawing doesn't change the map, but be safe), then a fresh map */
            bar(0, 0x00ffffff, (uint32_t)((extend - 0x100000) >> 22));
            if (khigh + 0x100000 > extend) {
                talk();
                puts16("only "); putdec((extend - 0x100000) >> 10); puts16(" KB of RAM contiguous above 1 MB\n");
                for (UINTN o = 0; o < msize && o < 40 * dsize; o += dsize) {
                    EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((uint8_t *)map + o);
                    puthex(d->PhysicalStart); puts16(" "); putdec(d->NumberOfPages); puts16(" pages type "); putdec(d->Type); puts16("\n");
                }
                halt("not enough contiguous memory for the 2001 kernel");
            }
            continue;
        }
        if (!EFI_ERROR(ExitBS(image, key))) goto exited;
    }
    halt("ExitBootServices failed");
exited:
    /* 512 MB: with 1 GB this 2001 kernel has no virtual space left to map the framebuffer
     * (panic "pmap_map_bd: Invalid kernel address") */
    if (extend > 0x20000000) extend = 0x20000000;
    /* "himem=1" in the boot entry: the first part of the high RAM becomes ordinary VM pages (kernel boot-args
     * himem_base/himem_size, reached through copy windows), the rest stays the disk cache */
    uint64_t hm_size = 0;
    {
        int on = 0;
        on = arg_on(argbuf, "himem=1") || arg_on(argbuf, "himem=2");
        if (on) hm_size = hm_prog.e - hm_prog.s;
        else if (hm_prog.e - hm_prog.s > hm_cache.e - hm_cache.s) hm_cache = hm_prog;	/* 512 MB for programs: all the rest is disk cache */
    }
    uint64_t hi_start = hm_prog.s, hc_start = hm_cache.s, hi_end = hm_cache.e;
    if (nfw && hi_end > hc_start + fw_total + 8192)	/* Wi-Fi firmware at the start of the disk-cache region */
        hc_start = (place_firmware(hc_start) + 0xfffff) & ~0xfffffull;
    if (hi_end >= hc_start + (64u << 20) || hm_size) {	/* append himem_* and hicache_* (base/size) to the boot args */
        int n = 0; while (argbuf[n]) n++;
        const char *keys[4] = { " himem_base=0x", " himem_size=0x", " hicache_base=0x", " hicache_size=0x" };
        uint64_t v[4] = { hi_start, hm_size, hc_start, hi_end > hc_start ? (hi_end - hc_start) & ~0xffffull : 0 };
        for (int j = hm_size ? 0 : 2; j < 4 && n < 230; j++) {
            if (j >= 2 && v[3] < (64u << 20)) break;
            for (const char *k = keys[j]; *k; k++) argbuf[n++] = *k;
            for (int b = 28; b >= 0; b -= 4) argbuf[n++] = "0123456789abcdef"[(v[j] >> b) & 15];
        }
        argbuf[n] = 0; args = argbuf;
    }

    /* ---- no more firmware calls from here on ---- */
    bar(2, 0x000000ff, 200);
    legacy_irq_setup();
    bar(3, 0x00ffff00, 200);

    /* "big RAM": every free RAM range above 4 GB (the kernel's disk cache reaches it through 4 MB PSE-36 windows,
     * up to 1 TB), plus the Mac's total RAM, as a table at 0x20500 in the reserved low pages */
    {
        struct br { char magic[4]; uint32_t n, totalMB, pad; struct { uint64_t base, len; } r[40]; };
        volatile struct br *t = (volatile struct br *)(UINTN)0x20500;
        uint64_t total = 0; uint32_t n = 0;
        for (UINTN o = 0; o < msize; o += dsize) {
            EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((uint8_t *)map + o);
            uint64_t s0 = d->PhysicalStart, len = d->NumberOfPages * 4096, e0 = s0 + len;
            if ((d->Type >= 1 && d->Type <= 7) || d->Type == 9 || d->Type == 10) total += len;
            if (!((d->Type >= 1 && d->Type <= 4) || d->Type == 7) || e0 <= 0x100000000ull) continue;
            if (s0 < 0x100000000ull) s0 = 0x100000000ull;
            uint32_t k;
            for (k = 0; k < n; k++)				/* merge with a neighbour */
                if (t->r[k].base + t->r[k].len == s0) { t->r[k].len += e0 - s0; break; }
                else if (e0 == t->r[k].base) { t->r[k].base = s0; t->r[k].len += e0 - s0; break; }
            if (k == n && n < 40) { t->r[n].base = s0; t->r[n].len = e0 - s0; n++; }
        }
        t->n = n; t->totalMB = (uint32_t)(total >> 20); t->pad = 0;
        t->magic[0] = 'B'; t->magic[1] = 'R'; t->magic[2] = 'A'; t->magic[3] = 'M';
    }
    acpi_power();
    if (!arg_on(args, "nomac=1")) mac_identity();
    /* the Wi-Fi network, just after the boot struct in the reserved low pages: "WIFI" + text at 0x20800 */
    {
        volatile char *w = (volatile char *)(UINTN)0x20800;
        w[0] = 0;
        if (wn) {
            UINTN n = wn < 1700 ? wn : 1700;	/* ends below 0x20f00 */
            w[0] = 'W'; w[1] = 'I'; w[2] = 'F'; w[3] = 'I';
            for (UINTN i = 0; i < n; i++) w[4 + i] = wifi[i];
            w[4 + n] = 0;
        }
    }
    { volatile uint32_t *r = (volatile uint32_t *)(UINTN)0x20FA0; r[0] = root_known || root_flags ? 0x544f4f52 /* "ROOT" */ : 0; r[1] = root_id[0]; r[2] = root_id[1]; r[3] = root_flags | (root_known ? 2 : 0); }
    /* KERNBOOTSTRUCT */
    mset((void *)(UINTN)KBS_ADDR, 0, KBS_config);
    *(volatile uint16_t *)(UINTN)(KBS_ADDR + KBS_version) = 1;
    mcpy((void *)(UINTN)(KBS_ADDR + KBS_bootString), args, slen(args) < 159 ? slen(args) : 159);
    w32(KBS_ADDR + KBS_magicCookie, KERNBOOTMAGIC);
    w32(KBS_ADDR + KBS_rootdev, 0); w32(KBS_ADDR + KBS_kernDev, 0);
    w32(KBS_ADDR + KBS_convmem, 640);
    w32(KBS_ADDR + KBS_extmem, (uint32_t)((extend - 0x100000) / 1024));
    w32(KBS_ADDR + KBS_graphicsMode, 1);
    w32(KBS_ADDR + KBS_numBootDrivers, 0);
    w32(KBS_ADDR + KBS_configEnd, KBS_ADDR + KBS_config);
    w32(KBS_ADDR + KBS_kaddr, klow); w32(KBS_ADDR + KBS_ksize, khigh - klow);
    /* Mac OS X 10.0 gets a 1024x768 screen: on a bigger mode (a TV at 1920x1080) it is a centered
     * window into the real framebuffer -- the 2001 WindowServer stalls at 1920x1080 */
    uint32_t vb = fb_base, vw = fb_w, vh = fb_h;
    if (retina() && !window1024) { vw /= 2; vh /= 2; }	/* with the real bytes per row: the kernel draws every pixel as 2 x 2 */
    if (window1024 && fb_w > 1024 && fb_h > 768) {	/* boot.txt window=1024x768 */
        for (uint32_t y = 0; y < fb_h; y++) {		/* black letterbox */
            volatile uint32_t *row = (volatile uint32_t *)(UINTN)(fb_base + y * fb_rowbytes);
            for (uint32_t x = 0; x < fb_w; x++) row[x] = 0;
        }
        /* the kernel maps the framebuffer by pages: the window must start on a page boundary.
         * Pick the page-aligned (x, y) closest to centered (fallback: top-left). */
        uint32_t cy = (fb_h - 768) / 2, cx = (fb_w - 1024) / 2, best = ~0u;
        uint64_t off = 0;
        for (uint32_t y = 0; y <= fb_h - 768; y++) {
            uint32_t r = (uint32_t)(((uint64_t)y * fb_rowbytes + fb_base) % 4096);
            if (r % 4) continue;
            for (uint32_t x = ((4096 - r) % 4096) / 4; x <= fb_w - 1024; x += 1024) {
                uint32_t d = (y > cy ? y - cy : cy - y) + (x > cx ? x - cx : cx - x);
                if (d < best) { best = d; off = (uint64_t)y * fb_rowbytes + x * 4; }
            }
        }
        vb = fb_base + (uint32_t)off;
        vw = 1024; vh = 768;
    }
    w32(KBS_ADDR + KBS_video + 0, vb);
    w32(KBS_ADDR + KBS_video + 4, 1);		/* v_display: graphics */
    w32(KBS_ADDR + KBS_video + 8, fb_rowbytes);
    w32(KBS_ADDR + KBS_video + 12, vw);
    w32(KBS_ADDR + KBS_video + 16, vh);
    w32(KBS_ADDR + KBS_video + 20, 32);
    *(volatile uint8_t *)(UINTN)(KBS_ADDR + KBS_pciInfo + 0) = 0x01;	/* config mechanism #1 */
    *(volatile uint8_t *)(UINTN)(KBS_ADDR + KBS_pciInfo + 1) = 0xff;	/* max bus */
    *(volatile uint8_t *)(UINTN)(KBS_ADDR + KBS_pciInfo + 2) = 2;
    *(volatile uint8_t *)(UINTN)(KBS_ADDR + KBS_pciInfo + 3) = 0x10;

    /* GDT: 0x20 flat data, 0x28 flat 32-bit code (the selectors boot2 used) */
    volatile uint64_t *gdt = (volatile uint64_t *)(UINTN)GDT_ADDR;
    for (int i = 0; i < 8; i++) gdt[i] = 0;
    gdt[4] = 0x00cf92000000ffffull;
    gdt[5] = 0x00cf9a000000ffffull;
    volatile uint16_t *gdtr = (volatile uint16_t *)(UINTN)GDTR_ADDR;
    gdtr[0] = 8 * 8 - 1; *(volatile uint64_t *)(UINTN)(GDTR_ADDR + 2) = GDT_ADDR;

    volatile uint32_t *cd = (volatile uint32_t *)(UINTN)0x10e00;	/* trampoline copy descriptor */
    cd[0] = (uint32_t)flat; cd[1] = klow; cd[2] = kres_ok ? 0 : (uint32_t)(kpages * 4096);
    cd[3] = show_bars ? fb_base : 0; cd[4] = fb_rowbytes;	/* fb 0: no magenta bar */
    mcpy((void *)(UINTN)TRAMP_ADDR, tramp_start, (UINTN)(tramp_end - tramp_start));
    ((void (*)(uint64_t, uint64_t, uint64_t))(UINTN)TRAMP_ADDR)(kentry, GDTR_ADDR, STACK_TOP);
    for (;;) __asm__ volatile("hlt");
}
