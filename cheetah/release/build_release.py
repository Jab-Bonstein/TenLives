#!/usr/bin/env python3
"""TenLives 1.0 (Cheetah): from the user's own Mac OS X 10.0.3 disc to a finished installer, all on this Mac. The TenLives app runs this.
A stage whose output is there and current is skipped; stopping (SIGTERM, Ctrl-C, the app's Stop) is safe at any moment: images are ejected,
finished work is kept, and what was being made has a mark in build/cheetah/.unfinished, so the next run makes it again.

  read       the disc: sysroot/ (the disc's own files and everything its packages install), Apple's file lists, small resource files
  download   what may not come with TenLives: menu icons and pop-ups from Apple's free Lion download, Wi-Fi firmware
  kernel     joined here from two compiled parts: Apple's open source (APSL) and Linux' Wi-Fi drivers (GPL) may not be passed on as one finished program
  system     the translator (cheetah/translate.py): every library once, every program, Internet Explorer & co.; seconds
  apps       the user's own PowerPC apps (build/cheetah/extras): cheetah/translate/translate.c, the same translator the new system uses
  film       the welcome film, sharper and smoother (cheetah/setup/upscale.c, any Mac)
  parts      TenLives' own programs (they come compiled: prebuilt/, make_prebuilt.py), the boot loader with the disc's Happy Mac, this Mac's fonts
  pack       cheetah/release/stage_system.py     installer   cheetah/release/build_installer.py

usage: build_release.py --image DISC.iso [--plan] [--only STAGE[,STAGE]]
Progress for the app, build/release-progress.json: {"steps": [{"name", "state", "left" (seconds, or null while that is not known yet), "lane", "kept" (nothing
to do), "label" ("8.3 MB/s"), "detail"}], "remaining" (seconds, or null), "message", "done"}. How the app makes even bars of it: evenbar.py, EvenBar.swift."""
import argparse, contextlib, ctypes, errno, glob, hashlib, json, os, plistlib, re, shutil, signal, struct, subprocess, sys, threading, time, urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT); sys.path.insert(0, ROOT + "/cheetah/release")
import evenbar
B = "build/cheetah"; PROG = "build/release-progress.json"; LOG = B + "/build_release.log"; CD = "sysroot/cheetah-10.0.3"; FULL = CD + "-full"
FW = "build/wifi/firmware"; DL = "build/downloads"; KERNEL = B + "/mach_kernel.power102"; EXTRAS = B + "/extras"; PTX = B + "/apps-ptx"
CORES = int(os.environ.get("TL_JOBS") or os.cpu_count() or 4)
if os.uname().machine == "x86_64": CORES = min(CORES, 8)		# Intel programs need more memory each: at most 8 at once keeps the build under 512 MB
if CORES < 10: os.environ.setdefault("TX_JOBS", str(CORES))
# name, the row of work it belongs to, and its parts: evenbar.py knows how long each takes (c one core, m all cores, d disk, n network)
STAGES = {"read": ("Reading Your Mac OS X Disc", "main", [("open", "d"), ("copy", "d"), ("lists", "d"), ("clone", "d"), ("unpack", "d"), ("image", "d")]),
          "download": ("Downloading External Tools", "net", [("net", "n"), ("icons", "c"), ("firmware", "c")]),
          "system": ("Translating Mac OS X", "main", [("list", "c"), ("libraries", "m"), ("programs", "m")]), "apps": ("Translating Your Apps", "main", [("apps", "m")]),
          "film": ("Upscaling the Welcome Video", "main", [("open", "m"), ("pictures", "m")]),
          "parts": ("Adding TenLives", "main", [("kernel", "c"), ("files", "d"), ("fonts", "c")]), "pack": ("Packing the System", "last", [("list", "c"), ("pack", "d")]),
          "installer": ("Making the Installer", "last", [("copy", "d"), ("programs", "d"), ("system", "d"), ("check", "d")]),
          "prepare": ("Preparing Disk", "last", [("prepare", "d")]), "flash": ("Flashing Disk", "last", [("write", "n", 60.0), ("check", "n", 10.0), ("eject", "d")])}
KIT = not os.path.exists("cheetah/release/make_kit.py")			# on a user's Mac: nothing is compiled there
PRE = "prebuilt"


class Stopped(BaseException): pass


class Stage:
    def __init__(self, key):
        self.key = key; self.name, self.lane, p = STAGES[key]; self.state = "waiting"; self.detail = ""; self.label = ""; self.began = self.took = None; self.net = []; self.kept = False; self.told = 0.0; self.plan(*p)

    def plan(self, *parts): self.row = parts; self.parts = None		# what this time needs

    def part(self, name, detail=None):
        if self.parts.part(name): trace(self.key, "part", name)
        if detail is not None: self.detail = detail

    def start(self): self.parts = evenbar.Parts(self.key, SPEED, self.row)

    def at(self, frac, detail=None):
        """how much of the part that runs is done"""
        self.parts.at(frac)
        if abs(frac - self.told) >= 0.004: self.told = frac; trace(self.key, "at", f"{frac:.4f}")
        if detail is not None: self.detail = detail

    def left(self):
        if self.state in ("done", "failed"): return 0.0
        if self.state == "active": return self.parts.left()
        return sum(SPEED.expect(f"{self.key}.{n}", k, *r) for n, k, *r in self.row)

    def bytes(self, got, total, detail=None):
        """a download: megabytes a second over the last few seconds"""
        now = CLOCK(); self.net = [x for x in self.net if now - x[0] < 4] + [(now, got)]; a = self.net[0]; self.at(got / max(1, total))
        if now - a[0] > 0.4: self.label = f"{(got - a[1]) / (now - a[0]) / 1e6:.1f} MB/s"
        elif not self.label: self.label = "0.0 MB/s"
        if detail is not None: self.detail = f"{detail}: {got / 1e6:.0f} of {total / 1e6:.0f} MB"

    def json(self):
        l = self.left() if self.state != "active" or self.parts.sure() else None
        return {"name": self.name, "state": self.state, "left": None if l is None else round(l, 2), "lane": self.lane, "kept": self.kept, "label": self.label if self.state == "active" else "", "detail": self.detail}


S = {k: Stage(k) for k in STAGES}
SHOWN = list(STAGES)		# without the apps when there are none, without the movie when it isn't sharpened
T0 = time.time(); message = "Getting ready"; finished = False; lock = threading.Lock(); procs = set(); stopping = threading.Event()
_active = [0.0, time.monotonic()]
def CLOCK():
    """seconds this script was really running: a pause (SIGSTOP) or the lid closed does not count"""
    n = time.monotonic(); d = n - _active[1]; _active[1] = n; _active[0] += d if d < 5 else 0.2; return _active[0]


TRACE = B + "/.stamps/trace.tsv"
def trace(*a):
    """when what began, for judging the bars: seconds, step, ..."""
    with contextlib.suppress(OSError), open(TRACE, "a") as f: f.write(f"{CLOCK():.2f}\t" + "\t".join(map(str, a)) + "\n")

def log(*a):
    with lock, open(LOG, "a") as f: f.write(time.strftime("%H:%M:%S ") + " ".join(map(str, a)) + "\n")
    print(*a, flush=True)


SPEED = None
def remaining():
    """What is left, by this Mac's own speed so far. The download runs beside the others; the last two wait for all of them."""
    return max(sum(S[k].left() for k in ("read", "system", "apps", "film", "parts")), S["download"].left()) + sum(S[k].left() for k in ("pack", "installer", "prepare", "flash") if k in SHOWN)


def progress(done=False):
    steps = [S[k].json() for k in SHOWN]; r = None if done or DISK and not DISK.known or any(S[k].state == "failed" for k in SHOWN) or any(x["left"] is None for x in steps) and CLOCK() < 8 and not progress.known else remaining(); progress.known = progress.known or r is not None
    for k, x in zip(SHOWN, steps):
        if x["state"] == "active": trace(k, "left", x["left"])
    trace("all", "left", 0 if done else r)
    st = {"title": "TenLives: build Cheetah", "started": T0, "done": done,
          "remaining": None if r is None else round(r, 2), "message": message, "steps": steps}
    with lock:
        with open(PROG + ".tmp", "w") as f: json.dump(st, f)
        os.replace(PROG + ".tmp", PROG)


progress.known = False


def ticker():
    while not finished:
        with contextlib.suppress(OSError): progress(); DISK and DISK.alive()
        time.sleep(0.25)


# ---------------------------------------------------------------- running programs
ENV = dict(os.environ, PATH="/usr/bin:/bin:/usr/sbin:/sbin" + (":" + os.environ["TENLIVES_PATH"] if os.environ.get("TENLIVES_PATH") else ""), PYTHONDONTWRITEBYTECODE="1", LC_ALL="en_US.UTF-8")
if os.path.exists("/Library/Developer/CommandLineTools/usr/bin/clang"): ENV["DEVELOPER_DIR"] = "/Library/Developer/CommandLineTools"	# the same tools on every Mac, and no Xcode license in the way
PY = sys.executable						# the translator is Python: a newer one than Apple's 3.9, when this Mac happens to have it, saves a third of the time
if not os.environ.get("TENLIVES_PLAIN"):
    q = "/opt/homebrew/bin/python3" if os.uname().machine == "arm64" else "/usr/local/bin/python3"
    if os.path.exists(q) and subprocess.run([q, "-Ic", "import sys; sys.exit(sys.version_info < (3, 11))"], capture_output=True).returncode == 0: PY = q
FFMPEG = "tools/ffmpeg/ffmpeg"					# comes with TenLives (LGPL, tools/build_ffmpeg.sh)

def run(cmd, line=None, env=None, poll=None, ok=(0,), hush=False, **kw):
    """runs a program, everything it says goes to the log (not with hush, or lines with @); line(text) sees each line, poll() is called three times a second"""
    if stopping.is_set(): raise Stopped
    log("$", " ".join(cmd)); trace("$", " ".join(cmd)[:90]); p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=dict(ENV, **(env or {})), **kw); procs.add(p); last = []
    def read():
        with open(LOG, "ab") as f:
            for l in p.stdout:
                t = l.decode("utf8", "replace").rstrip(); last.append(t); del last[:-12]
                if not hush and not t.startswith("@"): f.write(l); f.flush()
                if line:
                    with contextlib.suppress(Exception): line(t)		# (whatever is wrong with a number: a reader that ends here would leave the program waiting)
    th = threading.Thread(target=read, daemon=True); th.start()
    while p.poll() is None:
        if poll:
            with contextlib.suppress(Exception): poll()		# the numbers on the screen must never stop a build
        with contextlib.suppress(subprocess.TimeoutExpired): p.wait(0.3)
    th.join(5); procs.discard(p)
    if stopping.is_set(): raise Stopped
    if p.returncode not in ok: raise Failure(next((l for l in reversed(last) if l.strip() and not l.startswith("@")), "it stopped"), cmd)
    return p.returncode

class Failure(Exception):
    def __init__(self, why, cmd=()): super().__init__(why); self.cmd = cmd


def mark(name): return f"{B}/.unfinished/{name.replace('/', '_')}"
def unfinished(name): return os.path.exists(mark(name))
@contextlib.contextmanager
def making(name):
    """the mark stays when the work inside is stopped or fails"""
    os.makedirs(B + "/.unfinished", exist_ok=True)
    if not unfinished(name): open(mark(name), "w").write(time.ctime() + "\n")
    yield
    os.unlink(mark(name))

def sha(paths):
    h = hashlib.sha1()
    for p in sorted(set(paths)):
        if os.path.isfile(p): h.update(p.encode() + b"\0" + open(p, "rb").read())
    return h.hexdigest()
def stamp(name, value=None):
    f = f"{B}/.stamps/{name}"
    if value is None: return open(f).read().strip() if os.path.exists(f) else ""
    os.makedirs(os.path.dirname(f), exist_ok=True); open(f, "w").write(value + "\n")


# ---------------------------------------------------------------- 1. the disc
@contextlib.contextmanager
def attached(image):
    o = subprocess.run(["hdiutil", "attach", "-readonly", "-nobrowse", "-noverify", "-noautoopen", "-plist", image], capture_output=True)
    if o.returncode: raise Failure("the disc image can't be opened: " + o.stderr.decode("utf8", "replace").strip()[-200:])
    ents = plistlib.loads(o.stdout)["system-entities"]; dev = min((e["dev-entry"] for e in ents), key=len)
    close = ["hdiutil", "detach", dev, "-quiet", "-force"]
    try: yield next((e["mount-point"] for e in ents if e.get("mount-point") and os.path.exists(e["mount-point"] + "/System/Library/CoreServices/SystemVersion.plist")), None)
    except BaseException: subprocess.run(close); raise
    subprocess.Popen(close, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)		# macOS asks every program first and waits up to ten seconds for one that doesn't answer (seen Dec 26): nothing here has to wait for that

def discard(d):
    """a half-made folder of an earlier run of this script"""
    if os.path.isdir(d): subprocess.run(["chmod", "-R", "u+rwX", d]); shutil.rmtree(d, ignore_errors=True)

def apply_patches(root):
    for p in json.load(open("cheetah/release/installer_patches.json")):
        f = root + p["path"]; d = bytearray(open(f, "rb").read())
        for x in p["patches"]:
            o, old, new = x["offset"], bytes.fromhex(x["old"]), bytes.fromhex(x["new"])
            if d[o:o + len(new)] == new: continue
            if d[o:o + len(old)] != old: raise Failure(f"{p['path']}: not the file of Mac OS X 10.0.3")
            d[o:o + len(new)] = new
        if not os.path.exists(f + ".orig"): shutil.copyfile(f, f + ".orig")
        os.chmod(f, os.stat(f).st_mode | 0o200); open(f, "wb").write(d)

PKGS = ("Essentials", "BSD", "AdditionalPrinterDrivers"); PK = "/System/Installation/Packages/"; AD = B + "/system/ad"; ISO = B + "/cd/orig.iso"
def need_read():
    return [n for n, ok in (("disc files", os.path.isdir(CD + "/System")), ("system", os.path.isdir(FULL + "/System")), ("lists", len(glob.glob("build/bom-perms/*.bom")) == 4),
                            ("resources", os.path.isdir(AD) and not unfinished("resources")), ("image", os.path.isfile(ISO))) if not ok]

def small_files(vol):
    """Apple's packages carry resource forks and Finder information as "._" files (unpax puts them aside); the disc has a few like that itself. Kept as AD_ files (a Mac would merge them)"""
    c = "/System/Library/Frameworks/Carbon.framework/Versions/A/Resources"
    for d, _, fs in os.walk(vol + c):
        for x in fs:
            if x.startswith("._"): o = f"{AD}{d[len(vol):]}/AD_{x[2:]}"; os.makedirs(os.path.dirname(o), exist_ok=True); shutil.copyfile(d + "/" + x, o)

def do_read(s, a):
    need = need_read()
    if not a.image: raise Failure("choose the Mac OS X 10.0.3 disc again")
    with contextlib.suppress(OSError): moved = "image" in need and os.stat(a.image).st_dev != os.stat(B).st_dev; s.plan(*[(n, k, 40.0 if n == "image" and moved else 1.0) for n, k in STAGES["read"][2] if n in ("open", "lists") or n == "image" and "image" in need or
        n == "copy" and ("disc files" in need or "system" in need) or n == "clone" and "system" in need or n == "unpack" and ("system" in need or "resources" in need)]); s.start()
    s.part("open", "Opening the disc")
    with attached(a.image) as vol:
        if not vol: raise Failure("this is not a Mac OS X disc")
        v = plistlib.load(open(vol + "/System/Library/CoreServices/SystemVersion.plist", "rb"))["ProductVersion"]
        if v != "10.0.3": raise Failure(f"this is Mac OS X {v}: TenLives 1.0 needs a 10.0.3 disc")
        part = CD + ".part"; new = FULL + ".part"
        if "disc files" in need or "system" in need:
            s.part("copy", "Copying the disc"); discard(part); v = os.statvfs(vol); size = max(1, (v.f_blocks - v.f_bfree) * v.f_frsize); got = [0]
            def line(t):
                m = re.match(r"(\d+) bytes for ", t)
                if m: got[0] += int(m[1]); s.at(got[0] / size)
            run(["ditto", "-V", vol, part], line, ok=(0, 1), hush=True); run(["chmod", "-R", "u+rwX", part], ok=(0, 1))
        s.part("lists", "Reading Apple’s lists"); os.makedirs("build/bom-perms", exist_ok=True)
        for k in PKGS: shutil.copyfile(f"{vol}{PK}{k}.pkg/Contents/Resources/{k}.bom", f"build/bom-perms/{k}.bom")
        shutil.copyfile(vol + "/System/Library/CoreServices/BaseSystem.bom", "build/bom-perms/Min.bom")
        if "system" in need or "resources" in need:		# the disc's own system with Apple's packages on top, as after an installation
            discard(new); discard(AD)
            if "system" in need: s.part("clone", "Unpacking the system"); run(["cp", "-cRp", part, new], ok=(0, 1)); [discard(d + "/" + x) for d, ds, _ in os.walk(new) for x in ds if x.endswith((".pkg", ".mpkg"))]
            else: os.makedirs(new)
            def line(t):
                if t.startswith("@"): a, b = t[1:].split(); s.at(int(a) / int(b))
            s.part("unpack", "Unpacking the system")
            with making("resources"): run([PRE + "/host/unpax", new, AD] + [f"{vol}{PK}{k}.pkg/Contents/Resources/{k}.pax.gz" for k in PKGS], line); small_files(vol)
            if "system" in need: discard(FULL); os.rename(new, FULL)
            else: discard(new)
        if "disc files" in need: apply_patches(part); discard(CD); os.rename(part, CD)
        else: discard(part)
    if "image" in need:
        s.part("image", "Keeping a copy of the disc"); os.makedirs(os.path.dirname(ISO), exist_ok=True)
        with open(a.image, "rb") as f: b = f.read(1026)
        if b[512:514] == b"PM" or b[1024:1026] in (b"H+", b"BD"): run(["cp", "-c", a.image, ISO + ".part"], ok=(0, 1)); os.path.exists(ISO + ".part") or shutil.copyfile(a.image, ISO + ".part")
        else: run(["hdiutil", "convert", a.image, "-format", "UDTO", "-o", ISO + ".part"]); os.path.exists(ISO + ".part.cdr") and os.replace(ISO + ".part.cdr", ISO + ".part")
        os.replace(ISO + ".part", ISO)
    return "Mac OS X 10.0.3"


# ---------------------------------------------------------------- 2. downloads
LINUX = "https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/brcm/"; WL = "broadcom-wl-6.30.163.46.tar.bz2"
FILES = [(WL, 7684610, "a07c3b6b277833c7dbe61daa511f908cd66c5e2763eb7a0859abc36cd9335c2d", ["https://distfiles.gentoo.org/distfiles/c5/" + WL, "https://web.archive.org/web/20230402023752id_/https://www.lwfinger.com/b43-firmware/" + WL]),
         ("brcmfmac4350-pcie.bin", 626140, "5691d1e0ceb70baf18efb7a0ec6cb84feb9edd2d0700c525b42930c4e7e4b845", [LINUX + "brcmfmac4350-pcie.bin"]),
         ("brcmfmac4350c2-pcie.bin", 623304, "423c2373faf403ce39c822312f8f4810e63f5b67ea62bfd60552af119591b115", [LINUX + "brcmfmac4350c2-pcie.bin"]),
         ("brcmfmac43602-pcie.bin", 635449, "bf4cfc23ee952a3d82ef33a0f5f87853201c98f1bed034876a910f354f37862d", [LINUX + "brcmfmac43602-pcie.bin"]),
         ("brcmfmac4371-pcie.bin", 623448, "ffb7180db84dfa77171ab920412f68bfc801b4c5d0f89252b9effdedafb3ff7c", [LINUX + "brcmfmac4371-pcie.bin"])]
LION = 61_000_000; LIONTOOL = "tools/lionart/lion_art.py"; HUD = "build/lionart/HUDArt.bin"
def have(name, size, digest): f = f"{DL}/{name}"; return os.path.isfile(f) and os.path.getsize(f) == size and hashlib.sha256(open(f, "rb").read()).hexdigest() == digest
def firmware_ready(): return os.path.isfile(FW + "/ucode29_mimo.fw") and os.path.isfile(FW + "/brcmfmac43602-pcie.bin") and not unfinished("firmware")
def lion_ready(): return os.path.isfile(HUD) and not unfinished("artwork") and os.path.getmtime(HUD) >= os.path.getmtime(LIONTOOL)
def need_download(): return ([] if firmware_ready() else ["firmware"]) + ([] if lion_ready() else ["artwork"])

def fetch(name, size, digest, urls, seen):
    """a big file in three pieces at once: the Internet Archive sends each one slowly (and refuses more than a few connections a minute), whatever the line can do"""
    os.makedirs(DL, exist_ok=True); err = None; n = 3 if size > 3_000_000 else 1; cut = [size * k // n for k in range(n + 1)]; got = [0] * n; part = f"{DL}/{name}.part"
    def piece(k, u):
        for again in range(3):
            try:
                a = cut[k] + got[k]; q = urllib.request.Request(u, headers=dict({"User-Agent": "TenLives"}, **({"Range": f"bytes={a}-{cut[k + 1] - 1}"} if n > 1 else {})))
                if n == 1: got[k] = 0
                with urllib.request.urlopen(q, timeout=30) as r, open(part, "r+b") as f:
                    if n > 1 and r.status != 206: raise OSError("no pieces from this server")
                    f.seek(cut[k] + got[k])
                    while got[k] < cut[k + 1] - cut[k]:
                        if stopping.is_set(): return
                        b = r.read(65536)
                        if not b: raise OSError("it ended early")
                        f.write(b); got[k] += len(b); seen(sum(got))
                return
            except (OSError, ValueError) as x: log("download:", u, x); time.sleep(1 + 4 * again); wrong.append(x) if again == 2 else None
    for u in urls * 2:
        got[:] = [0] * n; wrong = []
        with open(part, "wb") as f: f.truncate(size)
        T = [threading.Thread(target=piece, args=(k, u)) for k in range(n)]; [t.start() for t in T]; [t.join() for t in T]
        if stopping.is_set(): raise Stopped
        if not wrong and hashlib.sha256(open(part, "rb").read()).hexdigest() == digest: os.replace(part, f"{DL}/{name}"); return
        err = wrong[0] if wrong else "the file is damaged"
    raise Failure(f"The Wi-Fi firmware could not be downloaded ({err}). Check the internet connection, then press Try Again.")

def cut_firmware():
    """Broadcom's driver holds the firmware of the older Macs' Wi-Fi; b43-fwcutter (BSD license) takes it out, as Linux systems do"""
    W = DL + "/wl"; shutil.rmtree(W, ignore_errors=True); os.makedirs(W); os.makedirs(FW, exist_ok=True); T = "third_party/b43-fwcutter/"
    run(["tar", "xjf", f"{DL}/{WL}", "-C", W]); obj = next(os.path.join(d, f) for d, _, fs in os.walk(W) for f in fs if f.endswith("wl_apsta.o"))
    run(["clang", "-O2", "-w", "-DFWCUTTER_VERSION_=019", "-DFWCUTTER_VERSION=\"019\"", T + "fwcutter.c", T + "md5.c", "-o", W + "/fwcutter"]) if not os.path.isfile(PRE + "/host/fwcutter") else shutil.copy(PRE + "/host/fwcutter", W + "/fwcutter"); os.makedirs(W + "/out"); run([W + "/fwcutter", "-w", W + "/out", obj])
    for n in json.load(open("cheetah/wifi/firmware.json")): shutil.copyfile(f"{W}/out/b43/{n}", f"{FW}/{n}")
    for n, *_ in FILES[1:]: shutil.copyfile(f"{DL}/{n}", f"{FW}/{n}")

def do_download(s, a):
    need = need_download(); todo = [f for f in FILES if "firmware" in need and not have(*f[:3])]; art = "artwork" in need; again = os.path.isdir("build/lionart/files") and any(os.scandir("build/lionart/files")); note = ""
    s.plan(*[(n, k) for n, k in STAGES["download"][2] if n == "net" and (todo or art and not again) or n == "icons" and art or n == "firmware" and "firmware" in need]); s.start()
    if s.row[0][0] == "net": s.part("net")
    total = sum(f[1] for f in todo) + (LION if art and not again else 0); got = {}; lk = threading.Lock(); failed = []; lion = "Lion menu icons and pop-ups"
    def seen(what, n):
        with lk:
            got[what] = n
            if s.parts.now and s.parts.now[1] != "n": return
            s.bytes(sum(got.values()), max(total, sum(got.values())), "Wi-Fi firmware and Lion artwork" if art and todo else lion if art else "Wi-Fi firmware")
    def safely(f, *x):
        def go():
            try: f(*x)
            except BaseException as e: failed.append(e)
        t = threading.Thread(target=go); t.start(); return t
    def artwork():
        nonlocal note
        def line(t):
            if t.startswith("@bytes "): seen("art", int(t.split()[1]))
            elif t.startswith("@icon "): i, n = t.split()[1:]; s.part("icons", "Lion menu icons and pop-ups"); s.at(int(i) / int(n))
        try:
            with making("artwork"): run([sys.executable, "-I", LIONTOOL] + (["--repack"] if again else []), line)
        except Failure as x: log("Lion art:", x); note = "Lion’s icons were not available: TenLives’ own are used"	# Apple may move the file one day: the build goes on
    T = [safely(fetch, n, size, digest, urls, lambda k, n=n: seen(n, k)) for n, size, digest, urls in todo] + ([safely(artwork)] if art else [])
    for t in T: t.join()
    if failed: raise next((x for x in failed if not isinstance(x, Stopped)), failed[0])
    if "firmware" in need:
        s.part("firmware", "Wi-Fi firmware")
        with making("firmware"): cut_firmware()
    got = total - (LION if art and not again else 0)
    return note or f"{(got + (LION if art and not again else 0)) / 1e6:.0f} MB"


# ---------------------------------------------------------------- 3. kernel (part of "Adding TenLives": half a second)
def need_kernel(): return not os.path.isfile(KERNEL) or os.path.isfile(PRE + "/kernel/kernel.sha1") and hashlib.sha1(open(KERNEL, "rb").read()).hexdigest() != open(PRE + "/kernel/kernel.sha1").read().strip()


# ---------------------------------------------------------------- 4. translate
LAUNCH = B + "/recomp-rc/progs/usr__libexec__ppcx-launch/i386/ppcx-launch"; PAIRS = "build/install.pairs"; NATIVE = "tools/recomp/native"
def translate_key():
    a = added_list(); key = sha([os.path.join(d, x) for t in ("cheetah/hints", NATIVE + "/bin", PRE + "/rt") for d, _, fs in os.walk(t) for x in fs] + [PRE + "/host/tx", "cheetah/translate.py", "cheetah/recomp.list", "cheetah/shared-libraries.txt", "cheetah/cfm/containers.txt",
                "cheetah/hd-relink/relink_map.json", "cheetah/release/installer_patches.json", "tools/ppcx/make_launcher.py"] + ([] if KIT else [x for g in ("*.c", "*.h", "*.inc") for x in glob.glob(NATIVE + "/" + g)] + glob.glob("runtime/*.[ch]") + glob.glob("runtime/*/*.[chs]")))
    return key if not a else hashlib.sha1((key + a + "".join(f"{p} {os.path.getsize(p)} {int(os.path.getmtime(p))}\n" for p in app_programs())).encode("utf8", "surrogateescape")).hexdigest()
def added_list():
    """the added apps that are made like Internet Explorer, for cheetah/translate.py: where they are, and their place on the new system"""
    out = {}
    for p in app_programs():
        with open(p, "rb") as f: old = f.read(12) == b"Joy!peffpwpc"
        at = p.split(".app/")[0] + ".app" if ".app/" in p else p
        if old and "\n" not in at: out[at] = at[len(EXTRAS):]
    return "".join(f"{at}\n{to}\0" for at, to in sorted(out.items()))
def programs(): return [l.split("\t")[0] for l in open(PAIRS).read().splitlines()] if os.path.exists(PAIRS) else []
def need_system():
    p = programs(); return unfinished("translation") or stamp("translate") != translate_key() or len(p) < 600 or not all(map(os.path.isfile, p + [LAUNCH, B + "/cfm/i386/LaunchCFMApp", B + "/shared/libs.img"]))
def do_system(s, a):
    def line(t):
        if "programs listed (" in t: s.part("libraries")
        elif t.endswith("libraries written"): s.part("programs")
    s.part("list")
    os.makedirs(B + "/translate-work", exist_ok=True)
    with open(B + "/translate-work/added", "w", encoding="utf8", errors="surrogateescape") as f: f.write(added_list())
    with making("translation"): run([sys.executable, "-I", "cheetah/translate.py"], line); stamp("translate", translate_key())
    return f"124 libraries, {len(set(programs()))} programs"


# ---------------------------------------------------------------- 5. the user's own apps
def code_of(app):
    """the program file of an .app, or None"""
    try: n = plistlib.load(open(app + "/Contents/Info.plist", "rb")).get("CFBundleExecutable")
    except Exception: n = None
    if not n and os.path.exists(app + "/Contents/Info.plist"):
        m = re.search(rb"CFBundleExecutable\"?\s*(?:=|</key>\s*<string>)\s*\"?([^\";<]+)", open(app + "/Contents/Info.plist", "rb").read()); n = m and m[1].decode("utf8", "replace").strip()
    base = os.path.basename(app)[:-4]
    for q in ([f"{app}/Contents/MacOS/{n}", f"{app}/Contents/MacOSClassic/{n}", f"{app}/{n}"] if n else []) + [f"{app}/Contents/MacOS/{base}", f"{app}/{base}"]:
        if os.path.isfile(q): return q
def is_code(p):
    with open(p, "rb") as f: h = f.read(12)
    return h[:4] in (b"\xfe\xed\xfa\xce", b"\xca\xfe\xba\xbe") or h == b"Joy!peffpwpc"
def finder_info(p):
    """the 32 bytes of Finder information of a file (type, creator, ...), asked for directly: /usr/bin/xattr is a Python script on Big Sur, half a second for every file"""
    b = ctypes.create_string_buffer(32); f = ctypes.CDLL(None).getxattr; f.restype = ctypes.c_ssize_t; f.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_int]
    return b.raw if f(os.fsencode(p), b"com.apple.FinderInfo", b, 32, 0, 0) == 32 else bytes(32)
def app_programs():
    out = []
    for d, ds, fs in os.walk(EXTRAS):
        for x in ds:
            q = code_of(d + "/" + x) if x.endswith(".app") and not os.path.islink(d + "/" + x) else None
            if q and is_code(q): out.append(q)
            r = q and f"{os.path.dirname(q)}/.{os.path.basename(q)}"			# Omni's apps: a small starter, and the real program next to it with a dot
            if r and os.path.isfile(r) and is_code(r): out.append(r)
        ds[:] = [x for x in ds if not x.endswith(".app")]					# what is inside an app is translated with it (and files under its name)
        for x in fs:						# an app that is a single file
            p = d + "/" + x
            if ".app/" in p or os.path.islink(p) or x.startswith("."): continue
            if finder_info(p)[:4] == b"APPL" and is_code(p): out.append(p)
    return sorted(set(out))
def apps_key(ps): return hashlib.sha1("".join(f"{p}\0{os.path.getsize(p)}\0{int(os.path.getmtime(p))}\n" for p in ps).encode() + sha([PRE + "/host/translate-app"]).encode()).hexdigest()
def need_apps(): ps = app_programs(); return bool(ps) and (stamp("apps") != apps_key(ps) or unfinished("apps"))
def do_apps(s, a):
    """Our own translator writes Intel code directly, without a compiler: megabytes a second. What it makes is the file the new system would make
    itself at the first start of an app (same program, same format), so the app opens at once, like on a PowerPC Mac."""
    ps = app_programs(); T = os.path.abspath(PRE + "/host/translate-app"); total = sum(map(os.path.getsize, ps)) or 1; done = 0; bad = []
    s.plan(("apps", "m", total / 1e6)); s.start(); s.part("apps")
    with making("apps"):
        shutil.rmtree(PTX, ignore_errors=True); os.makedirs(PTX)
        for p in ps:
            name = os.path.basename(p.split(".app/")[0]) if ".app/" in p else os.path.basename(p); s.at(done / total, name)
            old = {f: os.stat(f"{PTX}/{f}").st_mtime_ns for f in os.listdir(PTX) if f.endswith(".done")}
            try:
                run([T, os.path.abspath(p)], cwd=PTX)
                same = [f for f in old if os.stat(f"{PTX}/{f}").st_mtime_ns != old[f]]			# the system files translations by name: of two with one name the last stays
                if same: bad.append(name); log("two added programs are called", same[0][:-5] + ": the other one is translated when it is first opened")
            except Failure as x: bad.append(name); log("not translated here (the new system does it at the first start):", p, x)
            done += os.path.getsize(p)
        for f in os.listdir(PTX):
            if not f.endswith((".ptx", ".done")): os.unlink(f"{PTX}/{f}")
        stamp("apps", apps_key(ps))
    n = len(ps) - len(bad); return f"{n} program{'' if n == 1 else 's'}" + (f"; {len(bad)} when first opened" if bad else "")


# ---------------------------------------------------------------- 6. welcome film
FILM = B + "/setup/film"; LANGS = ("English", "Dutch", "French", "German", "Italian", "Japanese", "Spanish")
PLAIN = [False]			# --plain-film: Apple's own video, as it is on the disc
def film_ready(): return not PLAIN[0] and all(os.path.isfile(f"{FILM}/{l}.film") for l in LANGS) and os.path.isfile(FILM + "/intro-sound.aiff") and not unfinished("film")
def need_film(): return not PLAIN[0] and not film_ready()
def do_film(s, a):
    def line(t):
        m = re.match(r"@(\d*\.?\d+)\s*(.*)", t)
        if m and "Upscaling" in m[2]: s.part("pictures"); s.at(float(m[1]), m[2])
    s.part("open", "Preparing the welcome video")
    try:
        with making("film"): run([sys.executable, "-B", "cheetah/setup/make_film.py"], line)
        return "800 × 600, 60 pictures a second"
    except Failure as x: log("film:", x); return "Apple’s own video"			# another film on the disc, for example: QuickTime plays it as in 2001


# ---------------------------------------------------------------- 7. TenLives' own parts
def tiny(src, out, more=()): return ["zsh", "cheetah/release/tiny.sh", src, out, *more]
OWN = [("boot loader", B + "/efi/BOOTX64.EFI", ["zsh", "cheetah/efi/build.sh"], ["cheetah/efi/BOOTX64.blank.EFI", "cheetah/efi/make_loader.py"]),
       ("web pages", "build/webbridge/cheetah/webbridge", ["zsh", "webbridge/build.sh", "cheetah"], ["webbridge/*.c", "webbridge/*.h", "webbridge/engine/*", "webbridge/build.sh", "third_party/cacert/cacert.pem"]),
       ("web pages", "build/webbridge/host/webbridge", ["zsh", "webbridge/build.sh", "host"], ["webbridge/*.c", "webbridge/*.h", "webbridge/engine/*", "webbridge/build.sh", "third_party/cacert/cacert.pem"]),
       ("web page text", "build/webbridge/cheetah/webtext", ["zsh", "webbridge/text/build.sh"], ["webbridge/text/*.c"]),
       ("joining Wi-Fi", B + "/remote/wifijoin", ["zsh", "cheetah/remote/build_wifijoin.sh"], ["cheetah/remote/wifijoin.c"]),
       ("Wi-Fi switch", B + "/remote/wifipower", ["zsh", "cheetah/remote/build_wifipower.sh"], ["cheetah/remote/wifipower.c"]),
       ("clock", B + "/remote/nettime", ["zsh", "cheetah/remote/build_nettime.sh"], ["cheetah/remote/nettime.c"]),
       ("boot files", B + "/remote/fatput", ["zsh", "cheetah/remote/build_fatput.sh"], ["cheetah/remote/fatput.c"]),
       ("swap space", B + "/remote/swapfiles", ["zsh", "cheetah/remote/build_swapfiles.sh"], ["cheetah/remote/swapfiles.c"]),
       ("restart", B + "/native/haltreboot", tiny("cheetah/native/haltreboot.c", B + "/native/haltreboot"), ["cheetah/native/haltreboot.c"]),
       ("dmesg", B + "/remote/dmesg", ["zsh", "cheetah/native/build_dmesg.sh"], ["cheetah/native/dmesg.c"]),
       ("netstat", B + "/remote/netstat", ["zsh", "cheetah/native/build_netstat.sh"], ["cheetah/native/netstat.c"]),
       ("startup disk", B + "/tools/tlbless", tiny("cheetah/tools/tlbless.c", B + "/tools/tlbless"), ["cheetah/tools/tlbless.c"]),
       ("installer", B + "/tools/tlinstall", ["zsh", "cheetah/release/build_tlinstall.sh"], ["cheetah/release/tlinstall.c"]),
       ("login window", B + "/loginwatch/tenlives-loginwatch", ["zsh", "cheetah/loginwatch/build.sh"], ["cheetah/loginwatch/*.c"]),
       ("volume and brightness", B + "/hudart/tenlives-hudart", ["zsh", "cheetah/hudart/build.sh"], ["cheetah/hudart/*.c"]),
       ("menus", B + "/menus/tenlives-menus", ["zsh", "cheetah/menus/build.sh"], ["cheetah/menus/*.c", "cheetah/menus/*.h", "cheetah/menus/*.inc"]),
       ("app translator", B + "/translate/tenlives-translate", ["zsh", "cheetah/translate/build.sh"], ["cheetah/translate/*.[ch]", "runtime/xlat_emit.c"]),
       ("app starter", B + "/cfmlaunch/LaunchCFMApp", ["zsh", "cheetah/cfmlaunch/build.sh"], ["cheetah/cfmlaunch/*.c"]),
       ("welcome movie player", B + "/setup/tlfilm", ["zsh", "cheetah/setup/build.sh"], ["cheetah/setup/tlfilm.c"])]
MADEHERE = (B + "/efi/BOOTX64.EFI", "build/webbridge/host/webbridge")		# with something of the user's own Mac or disc in it, or only for this Mac
if KIT: OWN = [("boot loader", B + "/efi/BOOTX64.EFI", [sys.executable, "-I", "cheetah/efi/make_loader.py", FULL + "/System/Library/CoreServices/BootX", "cheetah/efi/BOOTX64.blank.EFI", B + "/efi/BOOTX64.EFI"], ["cheetah/efi/BOOTX64.blank.EFI", "cheetah/efi/make_loader.py"])] + \
               [(n, f, ["cp", "-p", f"{PRE}/files/{f}", f], [f"{PRE}/files/{f}"]) for n, f, *_ in OWN if f not in MADEHERE]
MACF = "build/macfonts"; MACTOOL = "webbridge/text/mac_fonts.py"
def font_key(): return subprocess.run(["sw_vers", "-buildVersion"], capture_output=True, text=True).stdout.strip() + " " + hashlib.sha1(open(MACTOOL, "rb").read()).hexdigest()[:12]
def fonts_ready(): return os.path.exists(MACF + "/index") and os.path.exists(MACF + ".made-from") and open(MACF + ".made-from").read().strip() == font_key()
def old_parts():
    out = []
    for n, f, cmd, src in OWN:
        new = max([os.path.getmtime(x) for g in src for x in glob.glob(g)] or [0])
        if not os.path.isfile(f) or os.path.getmtime(f) < new or unfinished(f): out.append((n, f, cmd))
    return out
def need_parts(): return bool(old_parts()) or not fonts_ready() or need_kernel()
def do_parts(s, a):
    P = old_parts(); fonts = not fonts_ready(); n = len(P) + 3 * fonts + 1
    s.plan(*([("kernel", "c")] if need_kernel() else []), ("files", "d"), *([("fonts", "c")] if fonts else [])); s.start()
    if need_kernel(): s.part("kernel", "The kernel"); os.makedirs(os.path.dirname(KERNEL), exist_ok=True); run([sys.executable, "-I", "cheetah/release/kernel_parts.py", "join", PRE + "/kernel", KERNEL])
    s.part("files")
    for i, (what, f, cmd) in enumerate(P):
        s.at(i / n, what[0].upper() + what[1:]); os.makedirs(os.path.dirname(f), exist_ok=True)
        with making(f): shutil.copy2(cmd[2], cmd[3]) if cmd[0] == "cp" else run(cmd)
        if not os.path.isfile(f): raise Failure(f"{what} was not built")
        os.utime(f)
    if fonts:							# web sites count on the fonts of today's Macs: this Mac's own, for its own drive; TenLives ships none
        s.part("fonts", "This Mac’s fonts"); src = [d for d in ("/System/Library/Fonts", "/System/Library/Fonts/Supplemental") if os.path.isdir(d)]
        if len(src) == 1 and os.path.isdir("/Library/Fonts"): src.append("/Library/Fonts")	# before macOS 10.15 some of Apple's were there
        new = MACF + ".new"; shutil.rmtree(new, ignore_errors=True)
        try:
            def line(t):
                if t.startswith("@"): a, b = t[1:].split(); s.at(int(a) / int(b))
            run([sys.executable, "-I", MACTOOL, new, "--from"] + src, line)
            if sum(1 for _ in open(new + "/index", encoding="utf8")) < 50: raise Failure("too few fonts")
            shutil.rmtree(MACF, ignore_errors=True); os.rename(new, MACF); open(MACF + ".made-from", "w").write(font_key() + "\n")
        except (Failure, OSError) as x: log("fonts:", x); shutil.rmtree(new, ignore_errors=True)	# pages still work, their letters only look older
    return "web browsing, Wi-Fi, menus, fonts"


# ---------------------------------------------------------------- 8. pack, 9. installer
def pack_key():
    f = programs() + [f for _, f, _, _ in OWN] + [KERNEL, LAUNCH, B + "/cfm/i386/LaunchCFMApp", B + "/shared/libs.img", HUD, MACF + ".made-from", PAIRS] + glob.glob(FILM + "/*") + glob.glob("cheetah/release/*.json") + ["cheetah/release/stage_system.py", "cheetah/release/textpatches.py"] + glob.glob(PTX + "/*")
    if PLAIN[0]: f = [x for x in f if not x.startswith(FILM + "/")]
    f += [os.path.join(d, x) for d, _, fs in os.walk(EXTRAS) for x in fs]
    return hashlib.sha1("".join(f"{p} {os.path.getsize(p)} {int(os.path.getmtime(p))}\n" for p in sorted(set(f)) if os.path.isfile(p)).encode("utf8", "surrogateescape")).hexdigest()
TLZ = B + "/system/system.tlz"; IMG = B + "/system/installer.hfs"
def need_pack(): return not os.path.isfile(TLZ) or stamp("pack") != pack_key()
def do_pack(s, a):
    s.part("list", "Listing every file")
    def line(t):
        m = re.match(r"@(pack) (\d+) (\d+)", t)
        if m: s.part(m[1], "Packing"); s.at(int(m[2]) / max(1, int(m[3])))
    k = pack_key(); stamp("pack", "-"); run([sys.executable, "-B", "cheetah/release/stage_system.py", "--jobs", str(min(CORES, 10))] + (["--no-film"] if not film_ready() else []), line); stamp("pack", k); return f"{os.path.getsize(TLZ) / 1e6:.0f} MB"
LABEL = [None]			# --installer-name
def installer_key(): return stamp("pack") + (hashlib.sha1(LABEL[0].encode()).hexdigest()[:8] if LABEL[0] else "") + sha(["cheetah/release/build_installer.py", "cheetah/release/hfsowners.py", "cheetah/release/start_volume.py", "cheetah/release/installer_patches.json", *sorted(glob.glob("cheetah/release/files/*") + glob.glob("cheetah/assets/boot/*")), B + "/tools/tlbless", B + "/efi/BOOTX64.EFI", *glob.glob(FW + "/*")])
def need_installer(): return not os.path.isfile(IMG) or not os.path.isfile(B + "/system/start.fat") or stamp("installer") != installer_key()
def do_installer(s, a):
    def line(t):
        m = re.match(r"@(copy|programs|system|check) (\d*\.?\d+)\s*(.*)", t)
        if m: s.part(m[1], m[3] or None); s.at(float(m[2]))
    s.part("copy", "Copying the disc"); stamp("installer", "-"); run([sys.executable, "-B", "cheetah/release/build_installer.py"] + (["--name", LABEL[0]] if LABEL[0] else []), line); stamp("installer", installer_key()); return f"{os.path.getsize(IMG) / 1e9:.1f} GB, checked"


# ---------------------------------------------------------------- the whole build
# ---------------------------------------------------------------- onto the disk
class Password(Exception): pass			# Cancel was pressed

def kept_from_us(disk):
    """macOS lets no program write to this disk, not even an administrator's (its privacy protection). Everyone gets that answer, before any password:
    where disks are not protected like this, it is "Permission denied" (EACCES) instead."""
    try: os.close(os.open("/dev/r" + disk.replace("/dev/", ""), os.O_RDWR))
    except OSError as x: return x.errno == errno.EPERM
    return False

class Disk:
    """write_disk.py, which runs as administrator beside the build. It is started first, so macOS asks for the password while someone is there."""
    def __init__(self, args): self.args = args; self.p = None; self.known = False; self.file = "build/write-control"; self.prog = "build/write-progress.json"; self.word = ""
    def say(self, word):
        if self.word == "stop": return
        self.word = word
        with open(self.file + ".tmp", "w") as f: f.write(word)
        os.replace(self.file + ".tmp", self.file)
    def alive(self):					# it stands still when this isn't touched any more
        with contextlib.suppress(OSError): os.utime(self.file)
    def now(self):
        try:
            with open(self.prog) as f: return json.load(f)
        except (OSError, ValueError): return {"phase": "", "f": 0, "detail": ""}
    def start(self):
        kept = kept_from_us(self.args[0])
        try: self.open(kept)
        except Failure as x:
            if kept or "Full Disk Access" not in str(x): raise
            self.open(True)				# we would be let in, but administrators' programs aren't
    def open(self, ask):
        global message
        with contextlib.suppress(OSError): os.unlink(self.prog)
        self.say("wait"); cmd = ["/usr/bin/python3", "-I", ROOT + "/cheetah/release/write_disk.py"] + self.args + ["--with", str(os.getpid())]; self.err = open(B + "/write_disk.log", "w+")
        if ask: message = "Waiting for your permission"; cmd += ["--ask"]; log("[prepare] macOS protects this disk: asking for permission")
        elif subprocess.run(["sudo", "-n", "true"], capture_output=True).returncode == 0: cmd = ["sudo", "-n"] + cmd
        else:						# macOS's own password window
            message = "Waiting for your password"; q = lambda t: '"' + t.replace("\\", "\\\\").replace('"', '\\"') + '"'; import shlex
            cmd = ["osascript", "-e", f"do shell script {q(' '.join(map(shlex.quote, cmd)) + ' 2>&1')} with prompt {q(f'TenLives wants to erase “{self.args[1]}” when the installer is ready, and write it to that disk.')} with administrator privileges"]
        self.p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=self.err, stderr=self.err)
        while self.now()["phase"] != "ready":
            if stopping.is_set(): raise Stopped
            self.ended(); time.sleep(0.1)
        message = "Building"; mb = self.now().get("read") or 40; n = 1490 + (sum(map(os.path.getsize, app_programs())) / 1e6 if "apps" in SHOWN else 0)
        S["flash"].plan(("write", "n", n / min(300, mb * (0.95 if mb < 45 else 0.8))), ("check", "n", max(min(10, n / min(1000, mb)), 0.28 * n / mb) + 0.5), ("eject", "d")); self.known = True; log(f"[flash] “{self.args[1]}” is there and reads {mb} MB/s")
    def ended(self):
        """it stopped, although it isn't done"""
        x = self.now()
        if x["phase"] == "failed": raise Failure(x["detail"])
        if self.p.poll() is not None and x["phase"] != "done":
            self.err.seek(0); t = self.err.read()
            if "-128" in t: raise Password
            time.sleep(0.3); x = self.now(); raise Failure(x["detail"] if x["phase"] == "failed" else f"The disk could not be written. {t.strip()[-200:]}")
    def stop(self):
        if self.p and self.p.poll() is None:
            last = self.word; self.say("stop")
            for wait, then in ((0.5 if last == "wait" and message.startswith("Waiting") else 8, self.p.terminate), (3, lambda: None)):		# (macOS's password window only goes away this way)
                try: self.p.wait(wait); return
                except subprocess.TimeoutExpired: then()
DISK = None

def do_prepare(s, a):
    s.part("prepare", "Erasing"); DISK.say("go")
    while True:
        x = DISK.now()
        if x["phase"] == "prepare": s.at(x["f"], x["detail"] or None)
        elif x["phase"] != "ready" and x["phase"] != "failed": return
        if stopping.is_set(): raise Stopped
        DISK.ended(); time.sleep(0.1)
def do_flash(s, a):
    t = []; x = DISK.now().get("plan")
    if x: s.plan(("write", "n", x[0]), ("check", "n", x[1]), ("eject", "d")); s.start(); log(f"[flash] it writes {x[2]} MB/s: about {sum(x[:2]):.0f} s")		# measured while it was prepared
    while True:
        x = DISK.now(); ph = x["phase"]
        if ph in ("write", "check", "eject"): s.part(ph, x["detail"] or {"check": "Reading it back", "eject": "Ejecting"}.get(ph, "")); s.at(x["f"])
        if ph == "write":
            m = re.match(r"([\d.]+) of ([\d.]+)", x["detail"]); t = [q for q in t if CLOCK() - q[0] < 3] + ([(CLOCK(), x["f"] * float(m[2]) * 1e3)] if m else [])
            if len(t) > 2 and t[-1][0] - t[0][0] > 0.6: s.label = f"{(t[-1][1] - t[0][1]) / (t[-1][0] - t[0][0]):.0f} MB/s"
        else: s.label = ""
        if ph == "done": break
        if stopping.is_set(): raise Stopped
        DISK.ended(); time.sleep(0.1)
    DISK.p.wait(); return "written, read back and ejected"

def begin(s): trace(s.key, "begin"); s.start(); s.state = "active"; s.began = CLOCK(); log(f"[{s.key}] started")
def end(s, detail): trace(s.key, "end"); s.parts.end(); s.took = CLOCK() - s.began; s.state = "done"; s.detail = detail or ""; log(f"[{s.key}] {detail or 'done'} ({s.took:.0f} s)")
def skip(k, detail): s = S[k]; s.state = "done"; s.kept = True; s.detail = detail; log(f"[{k}] {detail}")
DO = {"read": do_read, "download": do_download, "system": do_system, "apps": do_apps, "film": do_film, "parts": do_parts, "pack": do_pack, "installer": do_installer, "prepare": do_prepare, "flash": do_flash}
NEED = {"read": need_read, "download": need_download, "system": need_system, "apps": need_apps, "film": need_film, "parts": need_parts, "pack": need_pack, "installer": need_installer, "prepare": lambda: True, "flash": lambda: True}

def main():
    global message, finished, FILM, SPEED, DISK
    ap = argparse.ArgumentParser(); ap.add_argument("--image"); ap.add_argument("--plan", action="store_true"); ap.add_argument("--only")
    ap.add_argument("--disk", nargs=4, metavar=("DISK", "NAME", "BYTES", "KIND"), help="erased and written at the end, as write_disk.py wants it"); ap.add_argument("--disk-args", default="")
    ap.add_argument("--installer-name", help="what the installer is called, on the disk and in the Mac's start-up menu"); ap.add_argument("--disk-name", help="what the disk Mac OS X is installed on is called (Macintosh HD)")
    ap.add_argument("--plain-film", action="store_true", help="don't upscale the welcome video"); a = ap.parse_args(); LABEL[0] = a.installer_name; PLAIN[0] = a.plain_film
    if a.disk: DISK = Disk(a.disk + a.disk_args.split() + ([f"--installer-name={a.installer_name}"] if a.installer_name else []) + ([f"--disk-name={a.disk_name}"] if a.disk_name else []))
    else: SHOWN.remove("prepare"); SHOWN.remove("flash"); skip("prepare", "no disk"); skip("flash", "no disk")
    if a.image: a.image = os.path.abspath(a.image)
    os.makedirs(B, exist_ok=True); only = a.only.split(",") if a.only else None
    if a.plain_film: SHOWN.remove("film"); skip("film", "not wanted")
    if not app_programs(): SHOWN.remove("apps"); skip("apps", "none added"); shutil.rmtree(PTX, ignore_errors=True)
    wanted = lambda k: only is None or k in only
    # what needs no work is known (and shown) at once, so the time left is right from the start
    for k in ("read", "download", "system", "film", "parts"):
        if S[k].state == "waiting" and not (wanted(k) and NEED[k]()): skip(k, {"film": "Already done"}.get(k, "Already done"))
    if S["apps"].state == "waiting" and not (wanted("apps") and need_apps()): skip("apps", "Already done")
    SPEED = evenbar.Speed(B + "/.stamps/parts.json", CORES, CLOCK)
    if S["apps"].state == "waiting": S["apps"].plan(("apps", "m", sum(map(os.path.getsize, app_programs())) / 1e6))
    if a.plan:
        for k in SHOWN: print(f"{S[k].name}: {S[k].state if S[k].state != 'waiting' else 'to do'}")
        return
    free = shutil.disk_usage(ROOT).free; want = 9e9 if S["read"].state == "waiting" else 6e9
    if free < want: raise Failure(f"This Mac needs {want / 1e9:.0f} GB of free space for the build ({free / 1e9:.0f} GB are free).")
    def stop(*_):
        stopping.set()
        for p in list(procs):
            with contextlib.suppress(OSError): p.send_signal(signal.SIGTERM)
    with contextlib.suppress(OSError): os.nice(8)			# every core is used, but whatever else the user does on this Mac goes first
    signal.signal(signal.SIGTERM, stop); signal.signal(signal.SIGINT, stop); boss = os.getppid()
    def watch():								# the app is gone (crash, forced quit): don't go on unseen
        while os.getppid() == boss: time.sleep(2)
        os.kill(os.getpid(), signal.SIGTERM)
    if os.environ.get("TENLIVES_APP"): threading.Thread(target=watch, daemon=True).start()
    os.makedirs(B + "/.stamps", exist_ok=True); open(TRACE, "w").close(); trace("bench", *SPEED.bench)
    tick = threading.Thread(target=ticker, daemon=True); tick.start(); wrong = []
    if DISK:
        try: DISK.start()
        except Password: finished = True; tick.join(); message = "No password"; progress(); sys.exit(4)
        except Stopped: DISK.stop(); finished = True; tick.join(); message = "Stopped. Everything finished so far is kept."; progress(); sys.exit(143)
        except Failure as x: DISK.stop(); finished = True; tick.join(); S["prepare"].state = "failed"; S["prepare"].detail = message = str(x); progress(); log(f"[prepare] FAILED: {x}"); sys.exit(1)
    message = "Building"

    def one(k):
        s = S[k]
        if s.state != "waiting": return
        begin(s)
        try: end(s, DO[k](s, a))
        except Stopped: s.state = "waiting"; s.detail = "Stopped here"; raise
        except Exception as x:
            why = str(x) if isinstance(x, Failure) else f"{type(x).__name__}: {x}"; s.state = "failed"; s.detail = why[:300]; log(f"[{k}] FAILED:", why, getattr(x, "cmd", "")); wrong.append((k, why)); stopping.set(); [p.terminate() for p in list(procs)]; raise Stopped
    def lane(*ks):
        with contextlib.suppress(Stopped):
            for k in ks: one(k)
    net = threading.Thread(target=lane, args=("download",)); net.start()
    code = 0
    try:
        for k in ("read", "system", "apps", "film", "parts"): one(k)		# one after the other: each uses every core by itself, and together they would need more than 512 MB
        net.join()
        if stopping.is_set(): raise Stopped
        for k in ("pack", "installer"):
            if wanted(k) and NEED[k](): one(k)
            else: skip(k, "Already done")
        if stopping.is_set(): raise Stopped
        for k in ("prepare", "flash"): one(k)
        if stopping.is_set(): raise Stopped
    except Stopped:
        stop(); net.join(); code = 1 if wrong else 143
    if DISK: DISK.stop()
    finished = True; tick.join()
    if code: message = wrong[0][1] if wrong else "Stopped. Everything finished so far is kept."
    else: message = "Your disk is ready." if DISK else "The installer is ready to be written to a disk."
    progress(done=not code); log(message, f"({time.time() - T0:.0f} s)")
    SPEED.keep()
    if not code:
        t = B + "/.stamps/times.json"; old = json.load(open(t)) if os.path.isfile(t) else {}		# what had nothing to do this time keeps its last real time
        json.dump({k: round(S[k].took, 1) if S[k].took else old.get(k, 0) for k in STAGES}, open(t, "w"))
    sys.exit(code)


if __name__ == "__main__":
    try: main()
    except Failure as x:
        message = str(x); f = next((k for k in SHOWN if S[k].state != "done"), SHOWN[0]); S[f].state = "failed"; S[f].detail = str(x); progress(); print(x); sys.exit(1)
