#!/usr/bin/env python3
"""Makes a TenLives disk out of the finished installer: ERASES the whole disk it is given. Run as administrator (macOS asks once), or with --ask.

  write_disk.py diskN "Media Name" SIZE_IN_BYTES installerOnly|startup [--with PID] [--ask] [--virtual [--slow=MB_A_SECOND]]
--ask: not as administrator. For Macs that keep disks from every program, administrators included ("Operation not permitted", TenLives issue 3): macOS's own authopen
opens the disk, after macOS has asked for the password and whether TenLives may use removable volumes. That happens at once, so the disk is unmounted from then on.
--with: started by the build (build_release.py, that PID) when it begins, so the password is asked for before anyone walks away. It looks at the disk, says
"ready", and touches nothing until build/write-control says "go". It stands still while the build is paused and ends when that says "stop" or the build is gone.
name and size have to be exactly what macOS says about diskN right now, so a disk that was swapped or renumbered is never touched.

Layout (MBR: Mac OS X 10.0 reads no GPT), the same numbers as diskutil's:
  1  FAT32 "CHEETAHEFI", 200 MB   build/cheetah/system/start.fat: the boot loader, kernel, start menu, Wi-Fi firmware
  2  HFS+  "Mac OS X Install CD"  build/cheetah/system/installer.hfs, as it is
  3  HFS+  "Macintosh HD"         only on a startup disk: all the rest, empty. The Installer puts Mac OS X there and makes it the first start entry
Fast: macOS partitions and formats nothing on the disk. All volumes are ready before anything is erased, and go onto the disk in one stream, only
the parts that have something in them (fastwrite.py). Then they are read back: the volumes' tables, the start volume and as much of the rest as goes in
10 seconds (all of it on a fast disk, at least a quarter on a slow one); the Installer checks every file it puts on a Mac anyway (tlinstall.c).
The partition table comes last: a disk that was unplugged too early is an empty disk, never half an installer.
Refused: internal disks, the disk this Mac started from or this project is on, disk images (but for tests: --virtual), disks that are too small.
Progress: build/write-progress.json: {"phase": ready, prepare, write, check, eject, done or failed, "f": how much of it, "detail", "read": MB/s it reads, "plan": [seconds to write,
to check, MB/s it writes], as measured while it was prepared}."""
import contextlib, ctypes, errno, json, os, plistlib, re, signal, socket, struct, subprocess, sys, tempfile, time, unicodedata

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT); sys.path.insert(0, ROOT + "/cheetah/release")
import fastwrite, start_volume
B = "build/cheetah"; IMG = B + "/system/installer.hfs"; START = B + "/system/start.fat"; PROG = "build/write-progress.json"
MB = 1 << 20; ONE, TWO = start_volume.BEGINS, 192 * MB; CHECK = 10; OWNER = os.stat("build")
T0 = time.time(); CONTROL = "build/write-control"; WITH = int(sys.argv[sys.argv.index("--with") + 1]) if "--with" in sys.argv else 0
now = ["prepare", 0.0, ""]; began = [T0]; reads = [0]; plan = []
class Halt(Exception): pass
ASK = "--ask" in sys.argv; held = None			# the open disk, when macOS opened it for us
away = False			# unmounted by us, and nothing is written yet
PRIVACY = "macOS doesn’t let TenLives write to this disk. Turn on TenLives under Full Disk Access in the privacy settings, then try again."

def show(phase, f=0.0, detail=""):
    t = time.time(); new = phase != now[0]; now[:] = [phase, f, detail]
    if new: began[0] = t
    elif t - show.last < 0.15 and f < 1: return
    show.last = t; tmp = f"{PROG}.{os.getpid()}"
    with open(tmp, "w") as o: json.dump({"phase": phase, "f": round(f, 4), "detail": detail, "read": reads[0], "plan": plan}, o)
    os.chown(tmp, OWNER.st_uid, OWNER.st_gid); os.replace(tmp, PROG)
show.last = 0
def follow(until_go=False):
    """as the build goes: paused with it, stopped with it, gone with it"""
    while WITH:
        try:
            os.kill(WITH, 0); age = time.time() - os.stat(CONTROL).st_mtime
            with open(CONTROL) as c: word = c.read(8)
        except OSError: raise Halt("The build is gone.")
        if word == "stop": raise Halt("Stopped.")
        if age < 3 and (word == "go" or not until_go): return			# (it touches that file four times a second)
        time.sleep(0.2)

def run(*a): return subprocess.run(a, capture_output=True, text=True)
def die(why):
    print("write_disk:", why, flush=True)
    if away:							# as it was: back in the Finder
        if held is not None: os.close(held)
        run("diskutil", "mountDisk", DISK)
    show("failed", 0, why); sys.exit(1)
def unmount(*how):
    global away
    for _ in range(20):
        if not run("diskutil", "unmountDisk", *how, DISK).returncode: away = True; return
        time.sleep(0.5)
    die("The disk is in use by another app. Close everything that is open on it and try again.")

# macOS's authopen opens the disk for us (man authopen): it wants the right to this one file, and hands the open file back through a socket
class Item(ctypes.Structure): _fields_ = [("name", ctypes.c_char_p), ("n", ctypes.c_size_t), ("value", ctypes.c_char_p), ("flags", ctypes.c_uint32)]
class Items(ctypes.Structure): _fields_ = [("count", ctypes.c_uint32), ("items", ctypes.POINTER(Item))]
def permission(path, words):
    """the administrator's password, in macOS's own window -> that permission in 32 bytes, or None when Cancel was pressed"""
    sec = ctypes.CDLL("/System/Library/Frameworks/Security.framework/Security"); ref = ctypes.c_void_p(); form = ctypes.create_string_buffer(32); w = words.encode()
    right = Items(1, ctypes.pointer(Item(b"sys.openfile.readwrite." + path.encode(), 0, None, 0))); prompt = Items(1, ctypes.pointer(Item(b"prompt", len(w), w, 0)))
    r = sec.AuthorizationCreate(ctypes.byref(right), ctypes.byref(prompt), 1 | 2 | 16, ctypes.byref(ref))			# may ask, extend, beforehand
    if r == -60006: return None
    if r or sec.AuthorizationMakeExternalForm(ref, form): die(f"macOS did not give the permission to write to this disk ({r}).")
    return form.raw
def authopen(path, form):
    ours, its = socket.socketpair(); p = subprocess.Popen(["/usr/libexec/authopen", "-stdoutpipe", "-extauth", "-o", str(os.O_RDWR), path], stdin=subprocess.PIPE, stdout=its, stderr=subprocess.PIPE); its.close()
    with contextlib.suppress(OSError): p.stdin.write(form); p.stdin.flush()
    _, got, _, _ = ours.recvmsg(16, socket.CMSG_SPACE(4)); fd = next((struct.unpack("i", d[:4])[0] for lv, ty, d in got if (lv, ty) == (socket.SOL_SOCKET, socket.SCM_RIGHTS)), None); ours.close()
    said = p.communicate()[1].decode(errors="replace").strip()
    if fd is None: print("authopen:", p.returncode, said, flush=True)
    return fd
def ask():
    path = "/dev/r" + DISK; form = permission(path, f"TenLives wants to erase “{NAME}” when the installer is ready, and write it to that disk.")
    if form is None: print("Cancel was pressed (-128)", flush=True); sys.exit(1)
    signal.signal(signal.SIGTERM, lambda *_: die("Stopped."))		# macOS may be asking now: when that is stopped, the disk comes back
    unmount(); fd = authopen(path, form)
    if fd is None: die(PRIVACY)
    signal.signal(signal.SIGTERM, signal.SIG_DFL)
    return fd
def must(why, *a):
    r = run(*a)
    if r.returncode: print(" ".join(a), "\n", r.stdout[-600:], r.stderr[-600:], flush=True); die(why)
    return r.stdout
def info(d):
    r = subprocess.run(["diskutil", "info", "-plist", d], capture_output=True)
    try: return plistlib.loads(r.stdout) if not r.returncode else {}
    except Exception: return {}
def whole(path): i = info(path); return i.get("ParentWholeDisk"), [s.get("APFSPhysicalStore", "") for s in i.get("APFSPhysicalStores", [])]

if len(sys.argv) < 5 or sys.argv[4] not in ("installerOnly", "startup"): sys.exit(__doc__)
DISK, NAME, SIZE, KIND = sys.argv[1].removeprefix("/dev/") if hasattr(str, "removeprefix") else sys.argv[1].replace("/dev/", ""), sys.argv[2], int(sys.argv[3]), sys.argv[4]; VIRTUAL = "--virtual" in sys.argv; SLOW = max([float(a[7:]) * 1e6 for a in sys.argv if a.startswith("--slow=")] or [0]) if VIRTUAL else 0
if os.getuid() and not ASK: sys.exit("run as administrator")
def named(o, d): return unicodedata.normalize("NFC", next((a[len(o) + 1:] for a in sys.argv if a.startswith(o + "=")), "") or d)
CD, HD = named("--installer-name", "Mac OS X Install CD"), named("--disk-name", "Macintosh HD")			# (the installer's image has its name already: build_installer.py)

# ---------------------------------------------------------------- 1. nothing is written before all of this is right
def look(built):
    i = info(DISK)
    if not i or not i.get("WholeDisk"): die(f"“{NAME}” is not connected any more.")
    if i.get("Internal") is not False: die("This is an internal disk. TenLives only writes to external disks.")
    if i.get("VirtualOrPhysical") == "Virtual" and not VIRTUAL: die("This is a disk image, not a disk.")
    if i.get("MediaName") != NAME and not (not i.get("MediaName") and NAME == DISK) or i.get("TotalSize", i.get("Size")) != SIZE: die(f"The disks have changed: {DISK} is not “{NAME}” any more. Choose the disk again.")
    if i.get("WritableMedia") is False: die("This disk is write-protected.")
    if i.get("DeviceBlockSize", 512) != 512: die("Mac OS X 10.0 can’t read this kind of disk (its sectors are not 512 bytes). Choose another one.")
    busy = set()
    for p in ("/", "/System/Volumes/Data", subprocess.run(["df", ROOT], capture_output=True, text=True).stdout.splitlines()[-1].split()[0]):
        w, stores = whole(p); busy.add(w); busy |= {s.rsplit("s", 1)[0] for s in stores}
    if DISK in busy: die("This disk is in use by this Mac (its system or TenLives itself is on it).")
    if not built: return
    if not all(map(os.path.isfile, (IMG, START))): die("The installer is not built yet.")
    least = TWO + os.path.getsize(IMG) + 8_000_000 + (12_000_000_000 if KIND == "startup" else 0)
    if SIZE < least: die(f"This disk is too small: it needs {least / 1e9:.1f} GB.")
try:
    if WITH:
        look(False)
        if ASK: held = ask()
        t = time.time(); n = 0
        try:								# how fast it is, for the time left: half a second of reading
            fd = os.open("/dev/r" + DISK, os.O_RDONLY) if held is None else held
            while time.time() - t < 0.5 and n < SIZE - 4 * MB: n += len(os.pread(fd, 4 * MB, n))
            if held is None: os.close(fd)
            reads[0] = max(1, round(min(n / (time.time() - t), SLOW or 1e12) / 1e6))
        except OSError as x:
            if x.errno == errno.EPERM: die(PRIVACY)				# better now than after the whole build
        show("ready"); follow(until_go=True)
    show("prepare", 0.05); look(True); isz = os.path.getsize(IMG)
except Halt as x: die(str(x))

# ---------------------------------------------------------------- 2. everything that goes on the disk, still without touching it
def cut(n, to): return n // to * to
START3 = -(-(TWO + isz) // fastwrite.PIECE) * fastwrite.PIECE; size3 = cut(min(SIZE - MB, 0xffffffff * 512) - START3, 4096) if KIND == "startup" else 0
start = open(START, "rb").read(start_volume.used(START)); line = start_volume.STARTLINE
if start.count(line) != 1 or os.path.getsize(START) > TWO - ONE: die("The installer's start volume is damaged. Create the installer again.")
if KIND != "startup": start = start.replace(line, b"#" * (len(line) - 1) + b"\n")		# no Macintosh HD on this disk
try:
    parts, tables, _ = fastwrite.volume(IMG); src = os.open(IMG, os.O_RDONLY)
    W = [(0, None, 0, ONE), (ONE, start, 0, len(start)), (ONE + os.path.getsize(START), None, 0, TWO - ONE - os.path.getsize(START))]		# (the first megabyte: no old partition table)
    W += [(TWO + a, src, a, n) for a, n in parts] + ([(TWO + isz, None, 0, START3 - TWO - isz)] if START3 + MB < SIZE else []); FIRST = [W[1]] + [(TWO + a, src, a, n) for a, n in fastwrite.aligned(tables)]
    if size3:
        show("prepare", 0.3, "Macintosh HD"); d = tempfile.mkdtemp(prefix="tl-hd-", dir="/private/tmp"); hd = d + "/hd.img"; dev = None		# (.img: see build_installer.py)
        try:
            with open(hd, "wb") as f: f.truncate(size3)				# takes no room: only what is written into it
            r = run("hdiutil", "attach", "-nomount", "-imagekey", "diskimage-class=CRawDiskImage", hd)
            dev = (must("The new Macintosh HD could not be prepared.", "hdiutil", "attach", "-nomount", hd) if r.returncode else r.stdout).split()[0]
            # a catalog of 32 MB to begin with (it grows), and no room for what Mac OS X 10.0 doesn't know (attributes): 45 MB to write instead of 200
            must("The new Macintosh HD could not be prepared.", "newfs_hfs", "-v", HD, "-b", "4096", "-c", "c=8192,a=256", dev.replace("/dev/disk", "/dev/rdisk")); run("hdiutil", "detach", dev); dev = None
            three = [(START3 + a, n) for a, n in fastwrite.volume(hd)[0]]; hsrc = os.open(hd, os.O_RDONLY)
        finally:
            if dev: run("hdiutil", "detach", dev, "-force")
            if os.path.exists(hd): os.unlink(hd)						# stays readable while it is open
            os.rmdir(d)
        X = [(a, hsrc, a - START3, n) for a, n in three]; W += X; FIRST += X
    W.append((cut(SIZE - MB, 512), None, 0, SIZE - cut(SIZE - MB, 512)))		# an old GPT has its copy at the very end
except (OSError, fastwrite.Broken) as x: die(f"The installer could not be read ({x}). Create it again.")
def entry(kind, at, n): return struct.pack("<B3sB3sII", 0, b"\xfe\xff\xff", kind, b"\xfe\xff\xff", at // 512, n // 512)
mbr = bytes(446) + entry(0x0b, ONE, os.path.getsize(START)) + entry(0xaf, TWO, isz) + (entry(0xaf, START3, size3) if size3 else bytes(16)) + bytes(16) + b"\x55\xaa"

# ---------------------------------------------------------------- 3. onto the disk
lap = [("prepared", time.time() - T0)]
def mark(what): lap.append((what, time.time() - T0 - sum(t for _, t in lap)))
try: follow()
except Halt as x: die(str(x))
show("prepare", 0.6, "Erasing")
mine = {DISK}			# and the disks macOS makes out of its APFS containers
for c in plistlib.loads(subprocess.run(["diskutil", "apfs", "list", "-plist"], capture_output=True).stdout or b"<plist><dict/></plist>").get("Containers", []):
    if any(re.match(DISK + "s\\d+$", p.get("DeviceIdentifier", "")) for p in c.get("PhysicalStores", [])): mine.add(c["ContainerReference"])
if held is None:
    if ASK: held = ask()
    else:
        for l in run("mount").stdout.splitlines():		# straight away: diskutil asks every program first and waits up to ten seconds for the answers
            m = re.match(r"/dev/(disk\d+)(s\d+)* on (.*) \(", l)
            if m and m[1] in mine: run("umount", "-f", m[3])
        unmount("force")
mark("unmounted"); total = sum(w[3] for w in W)
try:
    fd = os.open("/dev/r" + DISK, os.O_RDWR) if held is None else held; disk = fastwrite.Disk(fd, SLOW)
    def told(n): follow(); show("write", n / total, f"{n / 1e9:.1f} of {total / 1e9:.1f} GB")
    f0 = sum(w[3] for w in FIRST); hfs = [w for w in W if w[1] is src]; every = f0 + sum(w[3] for w in hfs)
    away = False
    if WITH:			# a disk that reads fast may write slowly: the time left comes from the first part of the installer, which is written again below
        t = time.time(); show("prepare", 0.7, "Erasing"); n = disk.write(hfs, lambda n: (follow(), show("prepare", min(0.99, 0.7 + 0.3 * (time.time() - t) / 0.8), "Erasing")), 0.7); disk.flush(); speed = n / (time.time() - t)
        r = max(speed, min(1e9, reads[0] * 1e6)); plan[:] = [round(total / speed, 1), round(max(min(CHECK, every / r), (f0 + 0.25 * (every - f0)) / r) + 0.3, 1), round(speed / 1e6)]
    show("write"); disk.write(W, told); disk.flush(); wrote = time.time() - began[0]
    show("check"); t = time.time(); most = max(plan[1] if plan else CHECK, 1)
    def told(n): follow(); show("check", max(n / every, min(0.97, 0.97 * (time.time() - t) / most)), "Reading it back")
    a, b, all_ = disk.check(FIRST, hfs, CHECK, 0.25, told); checked = time.time() - t
    disk.write([(0, mbr, 0, 512)]); disk.flush(); disk.check([(0, mbr, 0, 512)], [])
    mark("written and checked"); os.close(fd); mark("closed")
except Halt as x: die(f"{x} The disk is not finished: it can’t be used until it is written again.")
except fastwrite.Broken as x: die(f"The disk is not right: {x}. It is worn out or its connection is bad. Try another disk or port.")
except OSError as x: die(PRIVACY if x.errno == errno.EPERM else f"Writing stopped ({x.strerror}). Was the disk unplugged?")
print(f"{total / 1e6:.0f} MB written in {wrote:.1f} s ({total / 1e6 / wrote:.0f} MB/s), {(a + b) / 1e6:.0f} MB read back in {checked:.1f} s ({100 * b / all_:.0f}% of the installer and all of the rest)", flush=True)

# ---------------------------------------------------------------- 4. macOS has to see it as it was meant
show("eject"); names = ["CHEETAHEFI", CD] + ([HD] if size3 else [])
for _ in range(40):
    seen = [unicodedata.normalize("NFC", info(f"{DISK}s{k + 1}").get("VolumeName") or "") for k in range(len(names))]
    if seen == names: break
    time.sleep(0.25)
else: die("macOS can’t read the new disk. Try another disk or port.")
mark("seen by macOS")
if not VIRTUAL:
    for l in run("mount").stdout.splitlines():		# straight away, as above: from here on it is safe to pull it out
        m = re.match(r"/dev/(disk\d+)(s\d+)* on (.*) \(", l)
        if m and m[1] == DISK: run("umount", m[3])
    for _ in range(5):
        p = subprocess.Popen(["diskutil", "eject", DISK], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        try:
            if not p.wait(3): break
        except subprocess.TimeoutExpired:			# some program doesn't answer macOS: it goes on by itself
            if not any(l.startswith(f"/dev/{DISK}s") for l in run("mount").stdout.splitlines()): break
        time.sleep(1)
mark("ejected"); print(", ".join(f"{w} {t:.1f} s" for w, t in lap), flush=True); show("done", 1); print(f"{NAME}: ready ({time.time() - T0:.0f} s)", flush=True)
