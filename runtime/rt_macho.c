/* ppcx: run-time Mach-O loader for PowerPC apps that were never translated ahead of time.
 *
 * Included by rt_core.c. Used by ppcx-launch (tools/ppcx/make_launcher.py): a program whose translation carries
 * the system frameworks and whose own code is never run. Launched as `ppcx-launch <app executable> [args]`
 * (bridge_posix.c's execve does that for a PowerPC Mach-O the kernel cannot run), the runtime maps the app in
 * place of the launcher -- plus any dylibs it brings along (@executable_path/...) -- binds its imports by name
 * against the frameworks (flat namespace, as everything here), makes it image 0 for dyld/objc/NSBundle and
 * starts it at its LC_UNIXTHREAD entry. Its code has no translation: tier 0 runs it and tier 1 translates it in
 * the background (rt_interp.c / rt_xlat.c), applied when the app quits.
 *
 * Loaded at their own (prebound) addresses only: no sliding. Anything already mapped there is a clash -> refuse.
 */

#define MX_MAX 96
struct mx_image {
    char path[256];
    char want[256];			/* the name others ask for it by, when it was found elsewhere (DYLD_FRAMEWORK_PATH) */
    uint32_t header, entry;
    uint32_t lo, hi;			/* address range of its segments (slid) */
    uint32_t sa[12], sb[12]; int ns;	/* each segment's own range: a library with split segments has 256 MB between its code and its data */
    uint32_t slide;			/* load address - preferred address (dylibs built at 0 must move) */
    uint32_t inits[64]; int ninits;
    int bundle;				/* MH_BUNDLE: its own symbols come first for itself, and only new names are visible to others */
};
static struct mx_image mx[MX_MAX];
static int nmx;				/* mx[0] is the app when ppcx_app is set */
static int mx_rt;			/* loading while the program runs (a plug-in): names already defined stay as they are */
static uint32_t mx_launcher_lo, mx_launcher_hi;	/* the launcher's own guest segments: its translation is unused */
static uint32_t mx_resv_lo, mx_resv_hi;		/* the app's range, reserved before anything is allocated */

/* dynamic exports (the loaded images' own symbols): open addressing */
#define MXE_CAP 65536u
static struct { const char *name; uint32_t addr; } *mxe;
static uint32_t mxe_n;
static uint32_t mx_hash(const char *s) { uint32_t h = 2166136261u; while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; } return h; }
static void mxe_add(const char *name, uint32_t addr) {
    if (!mxe) { mxe = calloc(MXE_CAP, sizeof *mxe); if (!mxe) return; }
    if (mxe_n * 2 >= MXE_CAP) return;
    uint32_t h = mx_hash(name) % MXE_CAP;
    while (mxe[h].name) { if (!strcmp(mxe[h].name, name)) return; h = (h + 1) % MXE_CAP; }	/* first definition wins */
    mxe[h].name = name; mxe[h].addr = addr; mxe_n++;
}
static uint32_t mxe_find(const char *name) {
    if (!mxe) return 0;
    uint32_t h = mx_hash(name) % MXE_CAP;
    while (mxe[h].name) { if (!strcmp(mxe[h].name, name)) return mxe[h].addr; h = (h + 1) % MXE_CAP; }
    return 0;
}

/* unresolved functions: each gets its own host-call slot so a call names the symbol */
#define MX_MISSING_FIRST 0x3000u
static const char *mx_missing[2048];
static uint32_t mx_nmissing;
static uint32_t mx_missing_stub(const char *name) {
    for (uint32_t i = 0; i < mx_nmissing; i++) if (!strcmp(mx_missing[i], name)) return HOSTCALL_BASE + 4 * (MX_MISSING_FIRST + i);
    if (mx_nmissing >= 2048) return 0;
    { size_t L = strlen(name) + 1; char *nm = malloc(L); if (!nm) return 0; __builtin_memcpy(nm, name, L); mx_missing[mx_nmissing] = nm; }	/* the file it points into is freed after loading */
    return HOSTCALL_BASE + 4 * (MX_MISSING_FIRST + mx_nmissing++);
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static uint8_t *mx_read_file(const char *path, uint32_t *len) {
    int fd = open(path, 0);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) || st.st_size <= 0 || st.st_size > (256 << 20)) { close(fd); return 0; }
    uint8_t *b = malloc((size_t)st.st_size);
    if (!b) { close(fd); return 0; }
    long got = 0;
    while (got < st.st_size) { long n = read(fd, b + got, (size_t)(st.st_size - got)); if (n <= 0) break; got += n; }
    close(fd);
    if (got != st.st_size) { free(b); return 0; }
    *len = (uint32_t)st.st_size;
    return b;
}

/* the PowerPC slice of a fat file, or the file itself */
static const uint8_t *mx_slice(const uint8_t *f, uint32_t len, uint32_t *slen) {
    if (len >= 8 && be32(f) == 0xCAFEBABEu) {
        uint32_t n = be32(f + 4);
        for (uint32_t i = 0; i < n && 8 + 20 * (i + 1) <= len; i++) {
            const uint8_t *a = f + 8 + 20 * i;
            if (be32(a) == 18 && be32(a + 8) + be32(a + 12) <= len) { *slen = be32(a + 12); return f + be32(a + 8); }
        }
        return 0;
    }
    *slen = len;
    return f;
}

static int mx_name_loaded(const char *want);
/* the compiler's helpers for 64-bit numbers. 10.0's libSystem has all of them but keeps them private; programs built on a slightly
 * newer system expect to find them there (OmniWeb 4.0.1: ___lshrdi3; Fire's plug-ins: ___cmpdi2, ___ashldi3, ___floatdidf) */
static uint32_t gcc_helper(const char *name) {
    static const char *const N[] = {"ashldi3", "ashrdi3", "lshrdi3", "cmpdi2", "ucmpdi2", "divdi3", "udivdi3", "moddi3", "umoddi3", "udivmoddi4", "muldi3", "negdi2", "ffsdi2",
        "fixdfdi", "fixsfdi", "fixunsdfdi", "fixunsdfsi", "fixunssfdi", "fixunssfsi", "floatdidf", "floatdisf"};
    if (name[0] != '_' || name[1] != '_' || name[2] != '_') return 0;
    for (unsigned i = 0; i < sizeof N / sizeof N[0]; i++) if (!strcmp(name + 3, N[i])) {
        for (uint32_t k = 1; k < N_IMG_IMAGES; k++) if (!strcmp(IMG_IMAGES[k].name, "/usr/lib/libSystem.B.dylib")) {
            module_private = 1; uint32_t a = module_symbol(IMG_IMAGES[k].header, name); module_private = 0; return a;
        }
    }
    return 0;
}
static uint32_t mx_resolve(const char *name) {
    uint32_t a = mxe_find(name);
    if (a) return a;
    a = find_export(name);
    return a ? a : gcc_helper(name);
}

static int mx_load(const char *path, int is_main, const char *exe_dir);
static const char *mx_wanted;		/* the name the next mx_load_mem was asked for by */

static int mx_has(const struct mx_image *m, uint32_t a) { for (int i = 0; i < m->ns; i++) if (a >= m->sa[i] && a < m->sb[i]) return 1; return 0; }
/* is [a0, a1) free for an image (not the frameworks', not another loaded image's)? */
static int mx_range_free(struct mx_image *m, uint32_t a0, uint32_t a1) {
    if (a0 < 0x1000) return 0;
    for (unsigned k = 0; k < N_IMG_SEGS; k++) {
        const struct rt_seg *s = &IMG_SEGS[k];
        if (s->vmsize && s->vmaddr < a1 && s->vmaddr + s->vmsize > a0 &&
            !(s->vmaddr >= mx_launcher_lo && s->vmaddr + s->vmsize <= mx_launcher_hi)) return 0;
    }
    for (int k = 0; k < nmx; k++) if (&mx[k] != m) for (int i = 0; i < mx[k].ns; i++) if (mx[k].sa[i] < a1 && mx[k].sb[i] > a0) return 0;
    return 1;
}

/* local relocations of a slid image (PowerPC: pointers, lazy pointers, hi/lo/ha16 halves in code) */
static void mx_relocate(struct mx_image *m, const uint8_t *f, uint32_t flen, uint32_t locoff, uint32_t nloc, uint32_t base) {
    uint32_t S = m->slide;
    for (uint32_t i = 0; i < nloc && locoff + 8 * (i + 1) <= flen; i++) {
        const uint8_t *r = f + locoff + 8 * i;
        uint32_t w0 = be32(r), w1 = be32(r + 4), addr, type, len;
        int scattered = (w0 >> 31) & 1;
        if (scattered) { type = (w0 >> 24) & 15; len = (w0 >> 28) & 3; addr = w0 & 0xFFFFFF; }
        else { addr = w0; type = w1 & 15; len = (w1 >> 5) & 3; }
        uint32_t at = base + S + addr;
        const uint8_t *pair = (i + 1 < nloc) ? r + 8 : 0;
        uint32_t other = 0;
        if (pair) other = (be32(pair) >> 31) ? (be32(pair) & 0xFFFFFF) : be32(pair);	/* PAIR: r_address holds the other half */
        switch (type) {
        case 0: case 9:					/* VANILLA, PB_LA_PTR */
            if (len == 2) S32(at, L32(at) + S);
            break;
        case 4: case 5: case 6: {			/* HI16, LO16, HA16 (+ PAIR) */
            uint32_t ins = L32(at), half = ins & 0xFFFF, v;
            if (type == 4) v = (half << 16) | (other & 0xFFFF);
            else if (type == 5) v = ((other & 0xFFFF) << 16) | half;
            else v = (half << 16) + (uint32_t)(int32_t)(int16_t)(other & 0xFFFF);
            v += S;
            uint32_t nh = type == 4 ? v >> 16 : type == 5 ? v & 0xFFFF : ((v + 0x8000) >> 16) & 0xFFFF;
            S32(at, (ins & 0xFFFF0000u) | nh);
            i++;					/* the PAIR */
            break; }
        case 8: case 10: case 11: case 12: case 14:	/* differences inside the image: unchanged; skip the PAIR */
            i++;
            break;
        default:
            break;
        }
    }
}

/* every segment of m, moved by S, in memory of its own. 0: something is in the way */
static int mx_place(struct mx_image *m, uint32_t S) {
    int k = 0, err = 1;
    for (; k < m->ns; k++) if (!mx_range_free(m, m->sa[k] + S, m->sb[k] + S)) return 0;
    for (k = 0; k < m->ns; k++) {
        uint32_t a = m->sa[k] + S, n = m->sb[k] - m->sa[k], got = rt_guest_vm_allocate(n, a, 0, &err);
        if (err) break;
        if (got != a) { rt_guest_vm_deallocate(got, n); break; }
    }
    if (k == m->ns) return 1;
    while (k > 0) { k--; rt_guest_vm_deallocate(m->sa[k] + S, m->sb[k] - m->sa[k]); }
    return 0;
}

/* map segments (at the preferred address, else -- dylibs and bundles -- anywhere); returns 0 on success */
static int mx_map(struct mx_image *m, const uint8_t *f, uint32_t flen) {
    uint32_t ncmds = be32(f + 16), off = 28, ftype = be32(f + 12);
    uint32_t span_lo = 0xFFFFFFFFu, span_hi = 0;
    for (uint32_t i = 0; i < ncmds && off + 8 <= flen; i++) {		/* the image's span */
        uint32_t cmd = be32(f + off), sz = be32(f + off + 4);
        if (cmd == 1) {
            const uint8_t *c = f + off;
            uint32_t vm = be32(c + 24), vms = be32(c + 28), fs = be32(c + 36);
            if (vms && !(vm == 0 && fs == 0 && ftype == 2)) {
                if (vm < span_lo) span_lo = vm;
                if (vm + vms > span_hi) span_hi = vm + vms;
            }
        }
        off += sz;
    }
    if (span_hi <= span_lo) return -1;
    span_lo &= ~0xFFFu; span_hi = (span_hi + 0xFFFu) & ~0xFFFu;
    for (uint32_t i = 0, o = 28; i < ncmds && o + 8 <= flen; o += be32(f + o + 4), i++) {
        const uint8_t *c = f + o;
        if (be32(c) != 1 || !be32(c + 28) || (be32(c + 24) == 0 && be32(c + 36) == 0 && ftype == 2)) continue;
        if (m->ns == 12) { rt_log("[ppcx] %s: too many segments\n", m->path); return -1; }
        m->sa[m->ns] = be32(c + 24) & ~0xFFFu; m->sb[m->ns++] = (be32(c + 24) + be32(c + 28) + 0xFFFu) & ~0xFFFu;
    }
    int launcher = ftype == 2 && span_lo >= mx_launcher_lo && span_hi <= mx_launcher_hi && mx_launcher_hi;
    m->slide = 0;
    if (launcher) rt_guest_map_fixed(span_lo, span_hi - span_lo, 3);
    else if (ftype == 2 && span_lo >= mx_resv_lo && span_hi <= mx_resv_hi) { /* reserved by mx_reserve_main */ }
    else {
        int err = 1; uint32_t got = 0; int placed = 0;
        /* split segments (Dec 22): each one goes to its own address. Taking the whole span and clearing it cost 256 MB of real memory per
         * library: a Java app brought several, and the Mac stood still. */
        uint32_t moved = 0;
        if (be32(f + 24) & 0x20) {
            placed = mx_place(m, 0);
            /* taken: code and data move by the same distance, to the nearest place where both are free. (Looking for one hole of 256 MB for them
             * found none: CoreAudio stayed out, and Internet Connect quit at its first beep.) */
            for (uint32_t k = 1; !placed && ftype != 2 && k < 0xF0; k++) {
                uint32_t up = k << 20, lo = m->sa[0]; for (int i = 1; i < m->ns; i++) if (m->sa[i] < lo) lo = m->sa[i];
                if ((lo >> 28) == ((lo + up) >> 28) && mx_place(m, up)) { placed = 1; moved = up; }
                else if ((lo >> 28) == ((lo - up) >> 28) && mx_place(m, 0u - up)) { placed = 1; moved = 0u - up; }
            }
        }
        err = 1; got = 0;
        if (placed) { err = 0; got = span_lo; m->slide = moved; }
        else if (mx_range_free(m, span_lo, span_hi)) got = rt_guest_vm_allocate(span_hi - span_lo, span_lo, 0, &err);
        if (err || got != span_lo) {
            if (ftype == 2) { rt_log("[ppcx] %s: %08x-%08x is already in use\n", m->path, span_lo, span_hi); return -1; }
            got = rt_guest_vm_allocate(span_hi - span_lo, 0, 1, &err);	/* a dylib/bundle: move it */
            if (err) { rt_log("[ppcx] %s: no room (%u bytes)\n", m->path, span_hi - span_lo); return -1; }
            m->slide = got - span_lo;
        }
    }
    uint32_t S = m->slide;
    for (int i = 0; i < m->ns; i++) { __builtin_memset(HP(m->sa[i] + S), 0, m->sb[i] - m->sa[i]); m->sa[i] += S; m->sb[i] += S; }
    m->lo = span_lo + S; m->hi = span_hi + S;
    uint32_t locoff = 0, nloc = 0, first = 0xFFFFFFFFu;	/* (split segments: from the first writable one; checked on AppKit's 3992) */
    off = 28;
    for (uint32_t i = 0; i < ncmds && off + 8 <= flen; i++) {
        uint32_t cmd = be32(f + off), sz = be32(f + off + 4);
        const uint8_t *c = f + off;
        if (cmd == 1) {
            uint32_t vm = be32(c + 24), fo = be32(c + 32), fs = be32(c + 36);
            if (first == 0xFFFFFFFFu && (!(be32(f + 24) & 0x20) || (be32(c + 44) & 2))) first = vm;	/* relocations count from here, page zero included */
            if (!(vm == 0 && fs == 0 && ftype == 2)) {
                if (fs && fo + fs <= flen) __builtin_memcpy(HP(vm + S), f + fo, fs);
                if (fo == 0 && fs) m->header = vm + S;
            }
        }
        if (cmd == 0xB) { locoff = be32(c + 72); nloc = be32(c + 76); }
        off += sz;
    }
    if (S && nloc) mx_relocate(m, f, flen, locoff, nloc, first);
    if (S) rt_log("[ppcx] %s loaded at %08x (moved by %08x)\n", m->path, m->lo, S);
    return m->header ? 0 : -1;
}

/* where dyld looks for a library (Dec 22): DYLD_FRAMEWORK_PATH and DYLD_LIBRARY_PATH first, then the name itself, then the usual places. The
 * Omni Group's apps are a small launcher that points DYLD_FRAMEWORK_PATH at the frameworks inside the app and starts the real program. */
static int mx_try(const char *dirs, const char *tail, char *o, size_t n) {
    while (dirs && *dirs) {
        int l = 0, fd; while (dirs[l] && dirs[l] != ':') l++;
        const char *e = dirs[l] ? dirs + l : 0;
        if (l) { snprintf(o, n, "%.*s/%s", l, dirs, tail); if ((fd = open(o, 0)) >= 0) { close(fd); return 1; } }
        dirs = e ? e + 1 : 0;
    }
    return 0;
}
static void mx_find(const char *dn, const char *exe_dir, char *o, size_t n) {
    const char *base = strrchr(dn, '/'), *fw = 0, *q; int fd; char home[300]; const char *h = getenv("HOME");
    base = base ? base + 1 : dn;
    for (q = strstr(dn, ".framework/"); q; q = strstr(q + 1, ".framework/")) { const char *b = q; while (b > dn && b[-1] != '/') b--; fw = b; }
    if (fw && mx_try(getenv("DYLD_FRAMEWORK_PATH"), fw, o, n)) return;
    if (mx_try(getenv("DYLD_LIBRARY_PATH"), base, o, n)) return;
    if (!strncmp(dn, "@executable_path/", 17)) snprintf(o, n, "%s/%s", exe_dir, dn + 17); else snprintf(o, n, "%s", dn);
    if ((fd = open(o, 0)) >= 0) { close(fd); return; }
    if (fw) {
        if (mx_try(getenv("DYLD_FALLBACK_FRAMEWORK_PATH"), fw, o, n)) return;
        snprintf(home, sizeof home, "%s/Library/Frameworks:/Library/Frameworks:/Network/Library/Frameworks:/System/Library/Frameworks", h ? h : "");
        if (mx_try(home, fw, o, n)) return;
        snprintf(home, sizeof home, "%s/../Frameworks", exe_dir);	/* an app that is not where it was built to be: its own copy */
        if (mx_try(home, fw, o, n)) return;
    } else {
        if (mx_try(getenv("DYLD_FALLBACK_LIBRARY_PATH"), base, o, n)) return;
        snprintf(home, sizeof home, "%s/lib:/usr/local/lib:/lib:/usr/lib", h ? h : "");
        if (mx_try(home, base, o, n)) return;
    }
    snprintf(o, n, "%s", dn);
}

/* does a reference to this symbol-table entry mean the image's own copy? Yes for everything a bundle defines, and in any image
 * for private symbols (defined, not exported: C++ templates and the gcc 2.95 exception code inside CoreAudio, 91 of them; they
 * were looked up by name among the exports, "not found", and the first call crashed: every alert sound, Dec 22) */
static int mx_own(const struct mx_image *m, uint8_t type) { return (type & 0x0E) == 0x0E && (m->bundle || !(type & 1)); }

/* exports, dependencies, binding, inits */
static int mx_link(struct mx_image *m, const uint8_t *f, uint32_t flen, const char *exe_dir) {
    uint32_t ncmds = be32(f + 16), off = 28;
    uint32_t symoff = 0, nsyms = 0, stroff = 0, strsize = 0, indoff = 0, nind = 0, extreloff = 0, nextrel = 0;
    uint32_t first_seg = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < ncmds && off + 8 <= flen; i++) {
        uint32_t cmd = be32(f + off), sz = be32(f + off + 4);
        const uint8_t *c = f + off;
        if (cmd == 2) { symoff = be32(c + 8); nsyms = be32(c + 12); stroff = be32(c + 16); strsize = be32(c + 20); }
        if (cmd == 0xB) { indoff = be32(c + 56); nind = be32(c + 60); extreloff = be32(c + 64); nextrel = be32(c + 68); }
        /* relocation addresses count from the first segment, page zero included: skipping it put every imported data
         * pointer of an executable 4 KB too high (Dec 21; checked on 57 programs) */
        if (cmd == 1 && first_seg == 0xFFFFFFFFu && (!(be32(f + 24) & 0x20) || (be32(c + 44) & 2))) first_seg = be32(c + 24) + m->slide;
        if (cmd == 5 && be32(c + 8) == 1) m->entry = be32(c + 16);			/* LC_UNIXTHREAD PPC srr0 */
        if (cmd == 0x11 && m->ninits < 64 && be32(c + 8)) m->inits[m->ninits++] = be32(c + 8) + m->slide;	/* LC_ROUTINES */
        off += sz;
    }
    if (symoff + 12 * nsyms > flen || stroff + strsize > flen) return -1;
    const char *strs = (const char *)(f + stroff);
    /* this image's exports, before the libraries it needs are bound: they may use functions of the app itself (the C++
     * runtime of gcc 2.95 -- __builtin_new, __throw -- lives in the executable; Celestia's libjpeg found none of it) */
    for (uint32_t i = 0; i < nsyms; i++) {
        const uint8_t *n = f + symoff + 12 * i;
        uint32_t strx = be32(n); uint8_t type = n[4];
        if ((type & 0x0E) == 0x0E && (type & 1) && strx < strsize) {		/* N_SECT | N_EXT */
            if (mx_rt && find_export(strs + strx)) continue;
            size_t L = strlen(strs + strx) + 1; char *nm = malloc(L); if (nm) __builtin_memcpy(nm, strs + strx, L);
            if (nm) mxe_add(nm, be32(n + 8) + m->slide);
        }
    }
    /* dependencies first: anything the frameworks image list does not have */
    off = 28;
    for (uint32_t i = 0; i < ncmds && off + 8 <= flen; i++) {
        uint32_t cmd = be32(f + off), sz = be32(f + off + 4);
        if (cmd == 0xC || cmd == 0x18 /* LC_LOAD_WEAK_DYLIB */) {
            const char *dn = (const char *)(f + off + be32(f + off + 8));
            if (!mx_name_loaded(dn)) {
                char p[512];
                mx_find(dn, exe_dir, p, sizeof p); mx_wanted = dn;
                if (mx_load(p, 0, exe_dir)) rt_log("[ppcx] %s needs %s: not available\n", m->path, dn);
            }
        }
        off += sz;
    }
    /* pointer sections */
    uint32_t missing = 0;
    off = 28;
    for (uint32_t i = 0; i < ncmds && off + 8 <= flen; i++) {
        uint32_t cmd = be32(f + off), sz = be32(f + off + 4);
        if (cmd == 1) {
            const uint8_t *c = f + off;
            uint32_t ns = be32(c + 48);
            for (uint32_t k = 0; k < ns; k++) {
                const uint8_t *s = c + 56 + 68 * k;
                uint32_t addr = be32(s + 32) + m->slide, size = be32(s + 36), flags = be32(s + 56), r1 = be32(s + 60), type = flags & 0xFF;
                if (!strncmp((const char *)s, "__dyld", 16) && size >= 8) {	/* lazy binder, _dyld_func_lookup */
                    S32(addr, HOSTCALL_BASE); S32(addr + 4, HOSTCALL_BASE + 4);
                }
                if (type == 9)							/* S_MOD_INIT_FUNC_POINTERS */
                    for (uint32_t q = 0; q + 4 <= size && m->ninits < 64; q += 4) m->inits[m->ninits++] = L32(addr + q);
                if (type != 6 && type != 7) continue;			/* non-lazy / lazy symbol pointers */
                for (uint32_t q = 0; q < size / 4; q++) {
                    if ((r1 + q) * 4 + indoff + 4 > flen || r1 + q >= nind) break;
                    uint32_t isym = be32(f + indoff + 4 * (r1 + q));
                    if (isym & 0xC0000000u) {				/* local: slides with the image; absolute: as is */
                        if ((isym & 0x80000000u) && !(isym & 0x40000000u) && type == 6 && m->slide) S32(addr + 4 * q, L32(addr + 4 * q) + m->slide);
                        continue;
                    }
                    if (isym >= nsyms) continue;
                    uint32_t strx = be32(f + symoff + 12 * isym);
                    const char *name = strx < strsize ? strs + strx : "";
                    const uint8_t *nl = f + symoff + 12 * isym;
                    uint32_t v = mx_own(m, nl[4]) ? be32(nl + 8) + m->slide : mx_resolve(name);
                    if (!v) {
                        if (type == 7) v = mx_missing_stub(name);
                        if (missing++ < 40) rt_log("[ppcx] %s: %s not found%s\n", m->path, name, type == 7 ? " (fatal if called)" : "");
                    }
                    S32(addr + 4 * q, v);
                }
            }
        }
        off += sz;
    }
    /* external relocations: pointers in data to other images' symbols (GENERIC_RELOC_VANILLA, 4 bytes) */
    for (uint32_t i = 0; i < nextrel && extreloff + 8 * (i + 1) <= flen; i++) {
        const uint8_t *r = f + extreloff + 8 * i;
        int32_t ra = (int32_t)be32(r); uint32_t w = be32(r + 4);
        if (ra < 0) continue;					/* scattered */
        uint32_t symnum = w >> 8, pcrel = (w >> 7) & 1, length = (w >> 5) & 3, ext = (w >> 4) & 1, type = w & 15;
        if (!ext || pcrel || length != 2 || type != 0 || symnum >= nsyms) continue;
        uint32_t strx = be32(f + symoff + 12 * symnum);
        const uint8_t *nl = f + symoff + 12 * symnum;
        uint32_t v = mx_own(m, nl[4]) ? be32(nl + 8) + m->slide : mx_resolve(strx < strsize ? strs + strx : "");
        uint32_t at = first_seg + (uint32_t)ra;
        /* prebound (Dec 22; nearly every app of 2001): the pointer already holds the address the symbol had in the Mac OS X
         * it was linked on, which the symbol table repeats. Take that out first: constant strings had a wild class pointer. */
        /* The same for a prebound library's pointers to its own symbols (Tux Racer's libtcl jumped to twice the address). Checked on all
         * 105 prebound libraries here: 16,491 of 16,491 hold it; in the 19 that are not prebound none does. */
        if ((nl[4] & 0x0E) == 0x0C || ((nl[4] & 0x0E) == 0x0E && (be32(f + 24) & 0x10))) S32(at, L32(at) - be32(nl + 8));
        S32(at, L32(at) + v);
    }
    if (missing) rt_log("[ppcx] %s: %u symbols not found (this app may need a newer Mac OS X)\n", m->path, missing);
    return 0;
}


/* a moved image: its header, sections and symbols in memory say where it really is, so that everyone who reads them (the
 * Objective-C runtime, getsectdata, NSLookupSymbolInModule) can take its slide as 0, like every other image here */
static void mx_rebase_header(struct mx_image *m) {
    uint32_t S = m->slide, h = m->header, ncmds = L32(h + 16), lc = h + 28, le_vm = 0, le_off = 0, symoff = 0, nsyms = 0;
    if (!S) return;
    for (uint32_t i = 0; i < ncmds; i++) {
        uint32_t cmd = L32(lc), sz = L32(lc + 4);
        if (sz < 8) return;
        if (cmd == 1) {
            uint32_t ns = L32(lc + 48);
            S32(lc + 24, L32(lc + 24) + S);
            for (uint32_t k = 0; k < ns; k++) S32(lc + 56 + 68 * k + 32, L32(lc + 56 + 68 * k + 32) + S);
            if (!strncmp((const char *)HP(lc + 8), "__LINKEDIT", 16)) { le_vm = L32(lc + 24); le_off = L32(lc + 32); }
        } else if (cmd == 2) { symoff = L32(lc + 8); nsyms = L32(lc + 12); }
        lc += sz;
    }
    if (!le_vm || symoff < le_off) return;
    for (uint32_t i = 0, n = le_vm + (symoff - le_off); i < nsyms; i++, n += 12) {
        uint8_t type = *(const uint8_t *)HP(n + 4);
        if (!(type & 0xE0) && (type & 0x0E) == 0x0E) S32(n + 8, L32(n + 8) + S);
    }
}

static int mx_load_mem(const char *path, const uint8_t *f, uint32_t slen, const char *exe_dir) {
    if (nmx >= MX_MAX) { rt_log("[ppcx] %s: too many images\n", path); return -1; }
    if (!f || slen < 28 || be32(f) != 0xFEEDFACEu || be32(f + 4) != 18) { rt_log("[ppcx] %s: not a PowerPC Mach-O\n", path); return -1; }
    int me = nmx++;
    struct mx_image *m = &mx[me];
    __builtin_memset(m, 0, sizeof *m);
    snprintf(m->path, sizeof m->path, "%s", path);
    if (mx_wanted && strcmp(mx_wanted, path)) snprintf(m->want, sizeof m->want, "%s", mx_wanted);
    mx_wanted = 0;
    m->bundle = be32(f + 12) == 8;
    if (mx_map(m, f, slen) || mx_link(m, f, slen, exe_dir)) {
        rt_log("[ppcx] %s: could not load\n", path);
        if (nmx == me + 1) nmx--; else { m->path[0] = 0; m->header = 0; }	/* a library it brought along stays */
        return -1;
    }
    mx_rebase_header(m);
    return 0;
}
static int mx_load(const char *path, int is_main, const char *exe_dir) {
    (void)is_main;
    uint32_t flen, slen = 0;
    uint8_t *file = mx_read_file(path, &flen);
    if (!file) { mx_wanted = 0; rt_log("[ppcx] cannot read %s\n", path); return -1; }
    int r = mx_load_mem(path, mx_slice(file, flen, &slen), slen, exe_dir);
    free(file);	/* the image is in guest memory now (header and __LINKEDIT included) */
    return r;
}

static int img_is_hidden(uint32_t i);
static void mx_list_append(int from);
static int need_on;
static void need_deps(uint32_t h);
static int need_run(void);
static void mx_announce(int first_new, int module);
static void mx_reinit(int i, uint32_t module);
/* Dec 22: a PowerPC plug-in (or library) that is not in this program's translation, loaded while the program runs: NSLinkModule
 * hands over the file as NSCreateObjectFileImageFromFile mapped it (mem, size), NSAddImage / NSAddLibrary only a path. It is
 * mapped, bound, shown to the registered add-image functions (Objective-C classes), then its initialisers run; its code is
 * interpreted and translated in the background like an app's. Returns the image's place in the image list + 1, or 0. */
/* Dec 23: NSUnLinkModule, then NSLinkModule of the same file, must give a module as new (Apache loads its modules twice when it starts). An unlinked
 * module stays where it is; its data gets the state it had right after binding, and its initialisers run again. */
static struct mx_snap { uint32_t a, n; uint8_t *copy; } mx_snaps[MX_MAX][4];
static uint8_t mx_gone[MX_MAX];
static void mx_snapshot(int i) {
    uint32_t h = mx[i].header, nc = L32(h + 16), o = h + 28; int k = 0;
    for (uint32_t c = 0; c < nc && k < 4; c++, o += L32(o + 4))
        if (L32(o) == 1 && (L32(o + 44) & 2) && L32(o + 28) && L32(o + 28) <= 4u << 20) {	/* a segment one may write to; the header already has the real addresses */
            struct mx_snap *q = &mx_snaps[i][k++]; q->a = L32(o + 24); q->n = L32(o + 28);
            if ((q->copy = malloc(q->n))) memcpy(q->copy, HP(q->a), q->n);
        }
}
static void mx_unlink(uint32_t module) {
    for (int i = 0; module && module <= nimages() && i < nmx; i++) if (mx[i].header && mx[i].header == IMGV(module - 1).header) { mx_gone[i] = 1; rt_log("[ppcx] %s: unlinked %s\n", rt_exec_path, mx[i].path); }
}
static void mx_relink(int i, uint32_t module) {
    mx_gone[i] = 0;
    for (int k = 0; k < 4; k++) if (mx_snaps[i][k].copy) memcpy(HP(mx_snaps[i][k].a), mx_snaps[i][k].copy, mx_snaps[i][k].n);
    mx_reinit(i, module);
    rt_log("[ppcx] %s: linked %s again, as new\n", rt_exec_path, mx[i].path);
}
static void mx_link_again(uint32_t module) {
    for (int i = 0; module && module <= nimages() && i < nmx; i++) if (mx_gone[i] && mx[i].header == IMGV(module - 1).header) mx_relink(i, module);
}
static uint32_t mx_load_running(const char *path, uint32_t mem, uint32_t size, int module) {
    for (int i = 0; i < nmx; i++)
        if (mx[i].header && !strcmp(mx[i].path, path))
            for (uint32_t v = 0; v < nimages(); v++) if (IMGV(v).header == mx[i].header) { if (module && mx_gone[i]) mx_relink(i, v + 1); return v + 1; }
    static volatile int busy;
    RT_LOCK(busy);
    char dir[512]; snprintf(dir, sizeof dir, "%s", rt_exec_path);
    char *sl = strrchr(dir, '/'); if (sl) *sl = 0;
    int first = nmx, r;
    img_is_hidden(0);		/* the hidden (not yet linked) bundles are decided before the list grows */
    mx_rt = 1;
    r = mem && size ? mx_load_mem(path, (const uint8_t *)HP(mem), size, dir) : mx_load(path, 0, dir);
    mx_rt = 0;
    uint32_t v0 = nimages();
    if (nmx > first) mx_list_append(first);
    __sync_lock_release(&busy);
    if (nmx > first && need_on) { for (int i = first; i < nmx; i++) need_deps(mx[i].header); need_run(); }
    if (nmx > first && module && !r) mx_snapshot(first);
    if (nmx > first) mx_announce(first, r ? 0 : v0 + 1 * module);
    if (r) return 0;
    rt_log("[ppcx] %s: loaded %s at %08x while running (%d image%s)\n", rt_exec_path, path, mx[first].header, nmx - first, nmx - first > 1 ? "s" : "");
    return v0 + 1;
}

static int mx_name_loaded(const char *want) {
    char a[1024], b[1024];
    fw_canon(want, a);
    for (uint32_t i = 0; i < N_IMG_IMAGES; i++) { fw_canon(IMG_IMAGES[i].name, b); if (!strcmp(a, b)) return 1; }
    for (int i = 0; i < nmx; i++) {
        fw_canon(mx[i].path, b);
        if (!strcmp(a, b)) return 1;
        if (mx[i].want[0]) { fw_canon(mx[i].want, b); if (!strcmp(a, b)) return 1; }
        const char *s1 = strrchr(a, '/'), *s2 = strrchr(b, '/');	/* @executable_path/libX.dylib vs /full/path/libX.dylib */
        if (s1 && s2 && !strcmp(s1, s2) && strstr(want, "@executable_path/")) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ the combined image list (dyld's view) */
static void mx_build_view(void) {
    uint32_t n = 0;
    mx_view[n].name = mx[0].path; mx_view[n].header = mx[0].header; n++;		/* the app is the main executable */
    for (uint32_t i = 1; i < N_IMG_IMAGES && n < 600; i++) mx_view[n++] = IMG_IMAGES[i];
    for (int i = 1; i < nmx && n < 600; i++) { mx_view[n].name = mx[i].path; mx_view[n].header = mx[i].header; n++; }
    mx_nview = n;
}

/* images loaded while the program runs go to the end of the list: the places of the others (NSModule handles) do not change */
static void mx_list_append(int from) {
    if (!mx_viewed) {
        uint32_t n = N_IMG_IMAGES;
        for (uint32_t i = 0; i < n && i < 600; i++) mx_view[i] = IMG_IMAGES[i];
        mx_nview = n < 600 ? n : 600; mx_viewed = 1;
    }
    for (int i = from; i < nmx && mx_nview < 600; i++)
        if (mx[i].header) { mx_view[mx_nview].name = mx[i].path; mx_view[mx_nview].header = mx[i].header; mx_nview++; }
}

/* is guest address a inside the launcher's own (unused) code? Its translations must not run for the app */
static inline int mx_shadowed(uint32_t a) { return ppcx_app && a >= mx_launcher_lo && a < mx_launcher_hi; }

/* Reserve the app's address range from its header alone (a small static buffer), before the file is read into
 * malloc'd memory: the first heap chunk would otherwise take the lowest free address -- where apps start (0x1000). */
static void mx_reserve_main(const char *path) {
    static uint8_t h[16384];
    int fd = open(path, 0);
    if (fd < 0) return;
    long n = read(fd, h, sizeof h);
    uint32_t base = 0;
    if (n >= 8 && be32(h) == 0xCAFEBABEu) {		/* fat: read the ppc slice's header */
        for (uint32_t i = 0; i < be32(h + 4) && 8 + 20 * (i + 1) <= (uint32_t)n; i++)
            if (be32(h + 8 + 20 * i) == 18) base = be32(h + 8 + 20 * i + 8);
        if (base) { lseek(fd, base, 0); n = read(fd, h, sizeof h); }
    }
    close(fd);
    if (n < 28 || be32(h) != 0xFEEDFACEu || be32(h + 12) != 2) return;
    uint32_t ncmds = be32(h + 16), off = 28, lo = 0xFFFFFFFFu, hi = 0;
    for (uint32_t i = 0; i < ncmds && off + 40 <= (uint32_t)n; i++) {
        uint32_t cmd = be32(h + off), sz = be32(h + off + 4);
        if (cmd == 1) {
            uint32_t vm = be32(h + off + 24), vms = be32(h + off + 28), fs = be32(h + off + 36);
            if (vms && !(vm == 0 && fs == 0)) { if (vm < lo) lo = vm; if (vm + vms > hi) hi = vm + vms; }
        }
        if (!sz) break;
        off += sz;
    }
    if (hi <= lo) return;
    lo &= ~0xFFFu; hi = (hi + 0xFFFu) & ~0xFFFu;
    if (!mx_range_free(&mx[0], lo, hi)) { rt_log("[ppcx] %s: its addresses %08x-%08x belong to the frameworks\n", path, lo, hi); return; }
    int err; uint32_t got = rt_guest_vm_allocate(hi - lo, lo, 0, &err);
    if (err || got != lo) { rt_log("[ppcx] %s: %08x-%08x already in use at startup\n", path, lo, hi); return; }
    mx_resv_lo = lo; mx_resv_hi = hi;
}

/* rt_main: if this program is ppcx-launch with an app argument, load the app; returns its entry (0: not ours) */
/* first thing in rt_main (before the runtime allocates anything): note the launcher's segments, reserve the app's */
static int ppcx_early(int argc, char **argv, const char *guest_path) {
    const char *b = strrchr(guest_path, '/'); b = b ? b + 1 : guest_path;
    if (strcmp(b, "ppcx-launch") || argc < 2) return 0;
    for (unsigned k = 0; k < N_IMG_SEGS; k++) {	/* the launcher's own segments */
        const struct rt_seg *s = &IMG_SEGS[k];
        if (!strncmp(s->name, "ppcx-launch:", 12) && s->vmsize) {
            if (!mx_launcher_lo || s->vmaddr < mx_launcher_lo) mx_launcher_lo = s->vmaddr;
            if (s->vmaddr + s->vmsize > mx_launcher_hi) mx_launcher_hi = s->vmaddr + s->vmsize;
        }
    }
    mx_reserve_main(argv[1]);
    return 1;
}
static uint32_t ppcx_load_app(int *argc, char ***argv, const char **guest_path) {
    const char *b = strrchr(*guest_path, '/'); b = b ? b + 1 : *guest_path;
    if (strcmp(b, "ppcx-launch") || *argc < 2) return 0;
    const char *app = (*argv)[1];
    char dir[512];
    snprintf(dir, sizeof dir, "%s", app);
    char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else snprintf(dir, sizeof dir, ".");
    if (mx_load(app, 1, dir)) rt_fatal("ppcx: %s could not be loaded", app);
    ppcx_app = mx_viewed = 1;
    mx_build_view();
    rt_log("[ppcx] loaded %s (entry %08x, %d images of its own, %u framework images)\n", app, mx[0].entry, nmx,
           (unsigned)(N_IMG_IMAGES - 1));
    *guest_path = app;
    /* the app's argv[0] is what its starter passed (bridge_posix.c, execve); run by hand it is the app's path */
    { const char *g = (*argv)[0], *gb = strrchr(g, '/'); gb = gb ? gb + 1 : g; if (strcmp(gb, "ppcx-launch")) (*argv)[1] = (*argv)[0]; }
    (*argv)++; (*argc)--;
    return mx[0].entry;
}

/* Which of the launcher's own libraries does the app use (Dec 22)? All 77 are in this program, but dyld would have loaded only those
 * the app names, and those they name. Starting all of them for a program that uses only libSystem had effects: the Omni Group's
 * starter registered HIToolbox's message port, turned itself into the real app with exec, and there the name was taken. A library
 * that is asked for later (a plug-in, NSAddLibrary, a symbol looked up by name) is started then. */
static uint8_t need_img[600], need_ran[4096];	/* per library; per initializer */
static uint32_t need_todo[600]; static int need_ntodo;
static int need_index(const char *want) {
    char a[1024], b[1024]; fw_canon(want, a);
    for (uint32_t i = 1; i < N_IMG_IMAGES && i < 600; i++) { fw_canon(IMG_IMAGES[i].name, b); if (!strcmp(a, b)) return (int)i; }
    return -1;
}
static void need_deps(uint32_t h) {	/* the libraries the image at h names */
    if (!h || L32(h) != 0xfeedfaceu) return;
    uint32_t n = L32(h + 16), lc = h + 28;
    for (uint32_t k = 0; k < n && k < 200; k++, lc += L32(lc + 4)) {
        uint32_t cmd = L32(lc);
        if (L32(lc + 4) < 8) break;
        if (cmd != 0x0C && (cmd & 0x7FFFFFFFu) != 0x18) continue;
        const char *dn = (const char *)HP(lc + L32(lc + 8));
        int i = need_index(dn);
        if (i < 0) { char o[1024]; if (resolve_links(dn, o)) i = need_index(o); }
        if (i > 0 && !need_img[i] && need_ntodo < 600) { need_img[i] = 1; need_todo[need_ntodo++] = IMG_IMAGES[i].header; }
    }
}
static int need_owner(uint32_t a) {	/* the library whose segments hold address a; 0 = none of them */
    for (uint32_t i = 1; i < N_IMG_IMAGES && i < 600; i++) {
        uint32_t h = IMG_IMAGES[i].header;
        if (!h || L32(h) != 0xfeedfaceu) continue;
        uint32_t n = L32(h + 16), lc = h + 28;
        for (uint32_t k = 0; k < n && k < 200 && L32(lc + 4) >= 8; k++, lc += L32(lc + 4))
            if (L32(lc) == 1 && a - L32(lc + 24) < L32(lc + 28)) return (int)i;
    }
    return 0;
}
static int need_run(void) {		/* start those that are needed and not started yet, in the usual order */
    while (need_ntodo) need_deps(need_todo[--need_ntodo]);
    int ran = 0;
    for (uint32_t k = 0; IMG_INITS[k] && k < sizeof need_ran; k++) {
        if (need_ran[k]) continue;
        int o = need_owner(IMG_INITS[k]);
        if (o && !need_img[o]) continue;
        need_ran[k] = 1; ran++;
        rt_guest_call(IMG_INITS[k], 0, 0);
    }
    return ran;
}
static int need_on;
static void mx_need_start(void) {
    need_on = 1;
    int i = need_index("/usr/lib/libSystem.B.dylib");
    if (i > 0) { need_img[i] = 1; need_todo[need_ntodo++] = IMG_IMAGES[i].header; }
    for (i = 0; i < nmx; i++) need_deps(mx[i].header);
    int ran = need_run(), n = 0;
    for (i = 1; i < 600; i++) n += need_img[i];
    rt_log("[ppcx] uses %d of %u system libraries (%d initializers)\n", n, (unsigned)(N_IMG_IMAGES - 1), ran);
}
/* the app got hold of address a by name: start its library if that has not happened. Returns a. */
static uint32_t mx_need_addr(uint32_t a) {
    if (!need_on || !a) return a;
    int i = need_owner(a);
    if (i > 0 && !need_img[i]) {
        need_img[i] = 1; need_todo[need_ntodo++] = IMG_IMAGES[i].header;
        int ran = need_run();
        rt_log("[ppcx] %s started later (%d initializers)\n", IMG_IMAGES[i].name, ran);
    }
    return a;
}

/* frameworks' initializers ran (call_inits): now the loaded images', dependencies first (load order is reverse) */
static void mx_call_inits(void) {
    for (int i = nmx - 1; i >= 0; i--)
        for (int k = 0; k < mx[i].ninits; k++) rt_guest_call(mx[i].inits[k], 0, 0);
}
