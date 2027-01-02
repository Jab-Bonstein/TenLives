#!/usr/bin/env python3
"""Makes the TenLives installer volume from the user's own Mac OS X 10.0.3 disc: a new HFS+ volume with everything of the disc, today's Intel
programs for what runs while installing, and one archive with the complete system (stage_system.py) that tlinstall puts on the new disk after
Apple's packages and then checks.

usage: [sudo] python3 -B cheetah/release/build_installer.py [--dev] [--size BYTES] [--out FILE] [--iso FILE] [--name NAME]
  --name  what the volume is called, also in the Mac's start-up menu (without: Apple's name for the disc, and "Install Mac OS X" in the menu)
  Not an administrator: owners and permissions are written into the finished image (hfsowners.py), the result is the same.
  --dev   remote control over Ethernet while installing (test Macs only, never a release)
The result is a raw volume image: write_installer.sh puts it on the drive's installer partition."""
import ctypes, json, os, re, shutil, stat, subprocess, sys, unicodedata
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT); sys.path.insert(0, ROOT + "/cheetah/release")
import hfsowners, start_volume
ADMIN = not os.getuid(); WHO = {}		# path on the volume -> (uid, gid, mode)
def told(part, f=0.0, what=""): print(f"@{part} {f:.3f} {what}", flush=True)
def chown(t, u, g, follow_symlinks=True):
    if ADMIN: os.chown(t, u, g, follow_symlinks=follow_symlinks)
    else:
        q = t[len(V):] or "/"; m = os.stat(t, follow_symlinks=False).st_mode; WHO[q] = (u, g, WHO[q][2] if q in WHO else m & 0o7777)
def chmod(t, m):
    if ADMIN: os.chmod(t, m)
    else: q = t[len(V):] or "/"; WHO[q] = (*(WHO[q][:2] if q in WHO else (0, 0)), m); os.chmod(t, m & 0o777 | 0o600 | (0o100 if os.path.isdir(t) else 0))	# (still readable for the rest of this script)
def opt(n, d): return sys.argv[sys.argv.index(n) + 1] if n in sys.argv else d
DEV = "--dev" in sys.argv; B = "build/cheetah"; ISO = opt("--iso", B + "/cd/orig.iso"); OUT = opt("--out", B + "/system/installer.hfs"); SIZE = int(opt("--size", 0)) or (1_500_000_000 + os.path.getsize(B + "/system/system.tlz")) // 1048576 * 1048576		# the disc and the programs take 1.0 GB, half a GB stays free
NAME = unicodedata.normalize("NFC", opt("--name", "Mac OS X Install CD")); TMP = opt("--tmp", "/private/tmp/tl-installer" + ("" if not os.getuid() else f"-{os.getuid()}")); os.makedirs(TMP, exist_ok=True)
def run(*a, **k): return subprocess.run(a, capture_output=True, text=True, **k)
def must(*a, **k):
    r = run(*a, **k)
    if r.returncode: sys.exit(f"failed: {' '.join(a)[:200]}\n{r.stdout[-500:]}{r.stderr[-800:]}")
    return r.stdout
libc = ctypes.CDLL(None, use_errno=True)
def finfo(p):
    b = ctypes.create_string_buffer(32); n = libc.getxattr(os.fsencode(p), b"com.apple.FinderInfo", b, ctypes.c_size_t(32), 0, 1); return b.raw if n == 32 else None
def setfinfo(p, b): return libc.setxattr(os.fsencode(p), b"com.apple.FinderInfo", b, ctypes.c_size_t(32), 0, 1)

# ---------------------------------------------------------------- the disc, read-only; the new volume
NEW = OUT + ".new.img"		# the name has to end like an image: on macOS 15 the option below didn't help ("image not recognized", issue 7), and without it hdiutil goes by the name
def attach(img, *more):
    r = run("hdiutil", "attach", "-nomount", "-imagekey", "diskimage-class=CRawDiskImage", *more, img)
    return [l.split() for l in (must("hdiutil", "attach", "-nomount", *more, img) if r.returncode else r.stdout).splitlines()]
def detach(d): run("hdiutil", "detach", d, "-force")
src = attach(ISO, "-readonly"); sdev = next(l[0] for l in src if len(l) > 1 and l[1] == "Apple_HFS"); swhole = src[0][0]
SM, V = TMP + "/disc", TMP + "/new"; os.makedirs(SM, exist_ok=True); os.makedirs(V, exist_ok=True)
ddev = None
try:
    must("mount", "-t", "hfs", "-o", "rdonly,nobrowse" + ("" if ADMIN else ",noowners"), sdev, SM)
    if ADMIN: must("mount", "-u", "-o", "rdonly,nobrowse,owners", sdev, SM)
    else: first = hfsowners.owners(ISO)			# whose the disc's files really are
    told("copy", 0, "Copying the disc")
    if os.path.exists(OUT + ".tmp"): os.unlink(OUT + ".tmp")		# left by TenLives 1.0.3 and before
    with open(NEW, "wb") as f: f.truncate(SIZE)
    ddev = attach(NEW)[0][0]
    must("newfs_hfs", "-v", NAME, "-b", "4096", ddev.replace("/dev/disk", "/dev/rdisk"))
    must("mount", "-t", "hfs", "-o", "nobrowse,owners" if ADMIN else "nobrowse,noowners", ddev, V)
    run("mdutil", "-i", "off", V); open(V + "/.metadata_never_index", "w").close()

    # ------------------------------------------------------------ everything of the disc: contents, resource forks, Finder information, owners, dates
    SKIP = {".fseventsd", ".Spotlight-V100", ".DocumentRevisions-V100", ".TemporaryItems", ".Trashes", ".DS_Store", ".vol", "Volumes"}
    links = {}; late = []; n = 0
    def attrs(s, d, st, follow=True):
        u, g, m = (st.st_uid, st.st_gid, stat.S_IMODE(st.st_mode)) if ADMIN else (lambda w: (w[0], w[1], w[2] & 0o7777))(first.get(hfsowners.norm(s[len(SM):] or "/"), (0, 0, stat.S_IMODE(st.st_mode))))
        chown(d, u, g, follow_symlinks=False)
        if not stat.S_ISLNK(st.st_mode): chmod(d, m); fi = finfo(s); fi and any(fi) and setfinfo(d, fi)
        os.utime(d, ns=(st.st_mtime_ns, st.st_mtime_ns), follow_symlinks=False)
    many = max(1, sum(len(fs) for _, _, fs in os.walk(SM)))
    for d, ds, fs in os.walk(SM):
        rel = d[len(SM):]
        if not rel: ds[:] = [x for x in ds if x not in SKIP]; fs = [x for x in fs if x not in SKIP]
        if rel: os.makedirs(V + rel, exist_ok=True)
        late.append((d, V + rel, os.lstat(d)))
        for f in fs + [x for x in ds if os.path.islink(d + "/" + x)]:
            s, t = d + "/" + f, V + rel + "/" + f; st = os.lstat(s); n += 1
            if n % 100 == 0: told("copy", min(1, n / many))
            if stat.S_ISLNK(st.st_mode): os.symlink(os.readlink(s), t); attrs(s, t, st); continue
            if not stat.S_ISREG(st.st_mode): continue
            if st.st_nlink > 1 and st.st_ino in links: os.link(links[st.st_ino], t); w = WHO.get(links[st.st_ino][len(V):]); w and WHO.__setitem__(t[len(V):], w); continue
            links[st.st_ino] = t
            with open(s, "rb") as i, open(t, "wb") as o: shutil.copyfileobj(i, o, 1 << 20)
            r = s + "/..namedfork/rsrc"
            if os.path.getsize(r): open(t + "/..namedfork/rsrc", "wb").write(open(r, "rb").read())
            attrs(s, t, st)
    for x in ("/.vol", "/Volumes"): os.makedirs(V + x, exist_ok=True)
    print(f"copied {n} files from the disc")

    # ------------------------------------------------------------ the Intel programs that run while installing (today's builds), over their originals
    pairs = {b: a for a, b in (l.rstrip("\n").split("\t") for l in open("build/install.pairs"))}
    def put(src, dst, mode=None):
        t = V + dst; own = (0, 0); m = mode or 0o755
        if os.path.islink(t): t = os.path.realpath(t)
        if os.path.exists(t):
            st = os.stat(t); own = (st.st_uid, st.st_gid); m = mode or stat.S_IMODE(st.st_mode)
            if not ADMIN: w = WHO.get(t[len(V):], (0, 0, m)); own = w[:2]; m = mode or w[2]
        os.makedirs(os.path.dirname(t), exist_ok=True); tmp = t + ".tl"; shutil.copyfile(src, tmp)
        if ADMIN: chown(tmp, *own); chmod(tmp, m); os.rename(tmp, t)
        else: os.rename(tmp, t); chown(t, *own); chmod(t, m)
    told("programs", 0, "Adding the Intel programs"); prog = 0; ATS = "/System/Library/Frameworks/ApplicationServices.framework/Versions/A/Frameworks/ATS.framework/Versions/A/Support/ATSServer"
    sys.path.insert(0, "cheetah/release"); import libs_id; LIBS = B + "/shared/libs.img"
    def tested(old, new): return libs_id.tested(f"{B}/{old}", f"{B}/{new}", LIBS)
    fixed = {ATS: tested("backup-dec22c/recomp/ATSServer", "recomp/i386/ATSServer"), "/sbin/init": tested("backup-dec22/recomp/init", "recomp/i386/init"), "/sbin/mach_init": tested("backup-dec22/recomp/mach_init", "recomp/i386/mach_init"), "/sbin/fasthalt": B + "/native/haltreboot",
             "/sbin/halt": B + "/native/haltreboot", "/sbin/reboot": B + "/native/haltreboot", "/usr/libexec/ppcx-launch": B + "/recomp-rc/progs/usr__libexec__ppcx-launch/i386/ppcx-launch"}
    KEEP_PPC = tuple(f"/System/Library/Filesystems/{u}.fs/{u}.util" for u in ("msdos", "ufs", "cd9660", "udf"))	# native ones made the Installer crash (Dec 13)
    want = [(l.split("|")[-1] or l.split("|")[0]).strip() for l in open("cheetah/recomp.list") if l.strip() and l[0] != "#"]
    # and every other program of the disc there is an Intel build for: nothing has to be translated while installing
    for d in sorted(set(want) | {p for p in pairs if os.path.isfile(V + p) and not os.path.islink(V + p)} | set(fixed)):
        if d in KEEP_PPC: continue
        s = fixed.get(d) or pairs.get(d)
        if not s or not os.path.exists(s): sys.exit("no Intel build for " + d)
        if not libs_id.fits(s, LIBS): sys.exit(s + " was made for another libs.img and would not start")
        put(s, d); prog += 1
    # the Installer has its panels built in: this one must have no password page and "Restart" at the end (Installer.cpatch), or nobody can install
    q = pairs["/Applications/Utilities/Installer.app/Contents/MacOS/Installer"]; m = open(q, "rb").read()	# (two of its changes set this address: Apple's program only has it the other way around)
    if q != B + "/recomp/i386/Installer" or m.count(bytes.fromhex("28413060")) != 2 or b"/private/tmp/tl.progress" not in m: sys.exit("the Installer has lost its changes (cheetah/hints/recomp/Installer.cpatch)")
    # disk arbitration waits 3 s, not 15, for programs that do not answer: Disk Utility gives up on an unmount after 10 (Dec 13)
    adm = open("sysroot/cheetah-10.0.3/sbin/autodiskmount", "rb").read()[41100:41132]
    if bytes.fromhex("3bc00bb8") not in adm or adm not in open(B + "/recomp/i386/autodiskmount", "rb").read(): sys.exit("autodiskmount has lost its shorter wait (installer_patches.json)")
    put(LIBS, "/System/Library/CheetahX86/libs.img", 0o644); put(B + "/mach_kernel.power104", "/mach_kernel", 0o644)
    print(f"{prog} Intel programs for the installer")

    # ------------------------------------------------------------ small changes to Apple's programs and scripts
    for p in json.load(open("cheetah/release/installer_patches.json")):
        if p["path"] == "/sbin/autodiskmount": continue		# the translated one was made from the changed original
        with open(V + p["path"], "r+b") as f:
            for q in p["patches"]:
                f.seek(q["offset"]); old = f.read(len(q["old"]) // 2)
                if old.hex() != q["old"]: sys.exit("unexpected contents: " + p["path"])
                f.seek(q["offset"]); f.write(bytes.fromhex(q["new"]))
    def edit(path, subs):
        s = open(V + path, encoding="latin1").read()
        for a, b in subs:
            if s.count(a) != 1: sys.exit(f"{path}: {a!r} found {s.count(a)} times")
            s = s.replace(a, b)
        with open(V + path, "w", encoding="latin1") as f: f.write(s)
    edit("/private/etc/rc.cdrom", [
        ("if [ -f /System/Installation/CDIS/preheat.sh ]; then", "if false; then	# TenLives: it reads the big Intel programs twice"),
        ("\nkextd\n", "\nkextd & KP=$!; i=0; while kill -0 $KP 2>/dev/null && [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done	# TenLives: its parent can hang\n"),
        ("\nmount_volfs /.vol\n", "\nmount_volfs /.vol\nDEBUGDEST=LOG_AUTHPRIV /System/Library/CoreServices/SecurityServer &	# TenLives\n"),
        ("\nsleep 5\n", "\n"),
        ('if [ -f "${START_PBS}" ]; then', "if false; then	# TenLives: the installer needs no pasteboard"),
        ("\nsleep 2\n", "\nsleep 2; cp /Volumes/*/Library/TenLives/install.log /private/var/tmp/ 2>/dev/null; sync\n"
                       "if [ ${err} = 0 -o -f /private/tmp/tl.done ]; then /sbin/reboot; sleep 60; fi	# TenLives: it was quit, or everything is installed\n")])
    def text(path, s, mode=0o755):
        t = V + path; os.makedirs(os.path.dirname(t), exist_ok=True); os.path.lexists(t) and os.unlink(t); open(t, "w").write(s); chown(t, 0, 0); chmod(t, mode)
    X = "/System/Installation/CheetahX86"; PK = "/System/Installation/Packages"
    text("/private/etc/rc.cdrom.local", open("cheetah/release/files/rc.cdrom.local").read())
    if os.path.isfile("build/lionart/HUDArt.bin"):	# made on this Mac from Apple's own download (stage_system.py does the same for the installed system)
        put(B + "/hudart/tenlives-hudart", "/usr/libexec/tenlives-hudart", 0o755); put("build/lionart/HUDArt.bin", "/Library/TenLives/HUDArt.bin", 0o644)
    # blue rows in the installer's lists (this display has no Apple graphics driver: AppKit would pick grey)
    text("/private/var/root/Library/Preferences/.GlobalPreferences.plist", '<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE plist SYSTEM "file://localhost/System/Library/DTDs/PropertyList.dtd">\n<plist version="0.9">\n<dict>\n\t<key>AppleHighlightColor</key>\n\t<string>0.709800 0.835300 1.000000</string>\n</dict>\n</plist>\n', 0o644)
    text(X + "/efi-offset", f"{start_volume.BEGINS}\n", 0o644)	# where partition 1 begins: the Installer changes the start menu there later
    text(X + "/bootfiles.sh", open("cheetah/release/files/bootfiles.sh").read())
    text(PK + "/OSInstall.mpkg/Contents/Resources/postflight", open("cheetah/release/files/postflight").read())
    # Apple's other scripts only set owners and permissions with PowerPC tools (and stop at the space in "Macintosh HD"); tlinstall does all of it
    for p in ("BSD.pkg/Contents/Resources/BSD.post_install", "AdditionalPrinterDrivers.pkg/Contents/Resources/AdditionalPrinterDrivers.post_install"):
        text(f"{PK}/{p}", "#!/bin/sh\n# TenLives: tlinstall gives every file its owner and permissions (OSInstall.mpkg's postflight)\nexit 0\n")
    # before the first package: an external disk is mounted with its owners ignored
    text(f"{PK}/OSInstall.mpkg/Contents/Resources/preflight", f'#!/bin/sh\n# TenLives: files on an external disk get their owners too.  $3 = the new disk\n{X}/tlinstall "$3" --owners\nexit 0\n')
    edit(PK + "/OSInstall.mpkg/Contents/Resources/OSInstall.list", [("BSD.pkg\n", "BSD.pkg:required\n")])		# our own parts use its commands

    # ------------------------------------------------------------ the complete system and what puts it on the disk
    told("system", 0, "Adding the packed system")
    rep = json.load(open(B + "/system/report.json"))
    if rep["dev"] and not DEV: sys.exit("the packed system has the remote control in it: run stage_system.py without --dev for a release")
    put(B + "/system/system.tlz", X + "/system.tlz", 0o644); put(B + "/tools/tlinstall", X + "/tlinstall"); put(B + "/tools/tlbless", X + "/tlbless"); put(B + "/menus/tenlives-menus", X + "/tlwindow")
    put(B + "/remote/fatput", X + "/fatput"); put(B + "/efi/BOOTX64.EFI", X + "/boot/boot.efi", 0o644); put(B + "/mach_kernel.power104", X + "/boot/mach_kernel", 0o644)
    for f in ("cheetah.icns", "label.font"): put("cheetah/assets/boot/" + f, X + "/boot/" + f, 0o644)		# the new system in the Mac's start-up menu
    text(X + "/boot/version", re.search(r"mach_kernel\.(power\d+)", open(__file__).read()).group(1) + "\n", 0o644)	# what disk-update.sh compares
    if DEV: text(X + "/disk-update.sh", open("cheetah/release/files/disk-update.sh").read())
    for f in sorted(os.listdir("build/wifi/firmware")): put("build/wifi/firmware/" + f, X + "/boot/firmware/" + f, 0o644)
    kb = rep["bytes"] // 1024 + 1100 * 1024			# and room for 960 MB of swap space
    def bigger(m): return f"InstalledSize {int(m.group(1)) + kb}"
    p = PK + "/Essentials.pkg/Contents/Resources/Essentials.sizes"; s = open(V + p).read(); text(p, re.sub(r"InstalledSize (\d+)", bigger, s), 0o644)
    if DEV:
        for t in ("cheetahd", "fbshot", "crashnet", "unpk", "cks", "fatput", "inj"): put(f"{B}/remote/{t}", "/usr/sbin/" + t)
        text("/private/etc/cheetahd.conf", "key %s\naddr en0 10.77.0.2\n" % open(os.path.expanduser(f"~{os.environ.get('SUDO_USER', '')}/.cheetahd.key")).read().strip(), 0o600)
    for s, t, st in reversed(late):
        if t == V: chown(t, 0, 0); chmod(t, 0o755); fi = finfo(s); fi and setfinfo(t, fi); continue
        attrs(s, t, st)
    u = os.statvfs(V); print(f"{(u.f_blocks - u.f_bfree) * u.f_frsize / 1e6:.0f} MB used, {u.f_bavail * u.f_frsize / 1e6:.0f} MB free")
    must("sync"); told("check", 0, "Checking the volume"); fine = True
finally:
    run("umount", SM); detach(swhole)
    if ddev:
        r = run("umount", V)
        if r.returncode: run("diskutil", "unmount", "force", V)
        if "fine" in globals() and not ADMIN: detach(ddev); n, lost = hfsowners.set_owners(NEW, WHO); print(f"owners and permissions: {n} files, {len(lost)} not found {lost[:4]}"); ddev = attach(NEW, "-readonly")[0][0]
        c = run("fsck_hfs", "-fn", ddev.replace("/dev/disk", "/dev/rdisk")); detach(ddev); good = "appears to be OK" in c.stdout + c.stderr
        print("volume check:", "appears to be OK" if good else (c.stdout + c.stderr)[-600:])
if not good: sys.exit("the new volume has errors")
n = start_volume.make(os.path.dirname(OUT) + "/start.fat", B + "/efi/BOOTX64.EFI", B + "/mach_kernel.power104", "build/wifi/firmware", opt("--name", start_volume.NAME)); print(f"start volume: {n} files")
os.rename(NEW, OUT); uid = int(os.environ.get("SUDO_UID", 0)); uid and os.chown(OUT, uid, int(os.environ.get("SUDO_GID", 20)))
print(f"installer volume: {OUT}{' (TEST BUILD with remote control)' if DEV else ''}")
