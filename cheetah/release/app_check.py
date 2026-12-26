#!/usr/bin/env python3
"""app_check.py PATH WORKDIR [--limit BYTES]: will this app work on Mac OS X 10.0.3 with TenLives?
With --split: when there are several apps in PATH, each with its own files, the last line is {"units": [paths below WORKDIR]} instead: check each one by itself.
app_check.py --units FOLDER lists the apps and archives in a folder.

PATH is anything an old Mac app comes in: .app, a folder, .smi .img .dmg .iso .toast, .bin .hqx .sit .sea .cpt, .zip .7z .rar .tar .gz .bz2 .xz, .pkg, or an installer
(Installer VISE, StuffIt InstallerMaker, an installer .app): those are opened too, and the app inside is what gets checked and added.
It is unpacked below WORKDIR (the original is only read) and nothing in it is ever started. One JSON object per line:
{"now": "..."} what is being done, at the end {"result": {ok, name, version, reason, checks: [{title, ok, detail}], stage, bytes, notes}}.

app_check.py --stage DEST ITEMS.json: copies the apps that passed to DEST/Applications (what stage_system.py puts on the new system) and
takes away the ones an earlier run put there.

What 10.0.3 offers comes from app_index.json.gz (make_app_index.py). An app is only refused for something that is known to stop it."""
import ctypes, gzip, hashlib, json, os, plistlib, re, shutil, signal, struct, subprocess, sys, tempfile, time, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from app_macho import MachO, PEF, archs, CPUS, fork, resources, cfrg, fragments
import olddmg, hfsread, vise
ROOT = os.path.dirname(os.path.dirname(HERE)); TRANSLATE = ROOT + "/build/cheetah/translate/host/translate"
LIMIT = 4 << 30
SPLIT = False
IMG = (".dmg", ".img", ".smi", ".iso", ".toast", ".cdr", ".ndif", ".image")
MACARC = (".sit", ".sitx", ".sea", ".cpt", ".dd", ".pit")
TARS = (".zip", ".7z", ".rar", ".tar", ".tgz", ".tbz", ".tbz2", ".txz", ".cpio", ".pax", ".xar", ".lha", ".lzh", ".cab", ".z", ".gz", ".bz2", ".xz", ".lzma")


class Stop(Exception): pass
def now(t): print(json.dumps({"now": t}), flush=True)


# ---------------------------------------------------------------- unpacking
def size_of(p):
    if not os.path.isdir(p) or os.path.islink(p): return os.lstat(p).st_size + len(fork(p))
    n = 0
    for d, _, fs in os.walk(p):
        for f in fs:
            q = os.path.join(d, f)
            if not os.path.islink(q):
                n += os.lstat(q).st_size
                try: n += os.stat(q + "/..namedfork/rsrc").st_size
                except OSError: pass
    return n


def run(cmd, out, t=600):
    """a tool that writes below out: stopped when it takes too long or would fill the disk (an archive can hold far more than its own size)"""
    err = tempfile.TemporaryFile(); p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=err, stderr=subprocess.STDOUT); t0 = look = time.time()
    while p.poll() is None:
        time.sleep(0.05)
        if time.time() - t0 > t: p.kill(); p.wait(); raise Stop("It takes too long to unpack")
        if time.time() - look > 2:
            if size_of(out) > LIMIT: p.kill(); p.wait(); raise Stop("It is too big when unpacked")
            look = time.time()
    err.seek(0); return p.returncode, err.read().decode("utf8", "replace")


def setx(p, name, data):
    lib = ctypes.CDLL(None, use_errno=True); lib.setxattr.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_int]
    if lib.setxattr(os.fsencode(p), name.encode(), data, len(data), 0, 0): raise OSError(ctypes.get_errno(), "setxattr")
def getx(p, name):
    lib = ctypes.CDLL(None); lib.getxattr.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_int]; lib.getxattr.restype = ctypes.c_ssize_t
    b = ctypes.create_string_buffer(65536); n = lib.getxattr(os.fsencode(p), name.encode(), b, 65536, 0, 0); return b.raw[:n] if n > 0 else b""


def safe(n): return (n.replace("/", ":").replace("\0", "").strip() or "file")[:200] if n not in (".", "..") else "file"
def mac_file(out, name, data, rsrc, finfo):
    os.makedirs(out, exist_ok=True); p = os.path.join(out, safe(name))
    with open(p, "wb") as f: f.write(data)
    if rsrc: setx(p, "com.apple.ResourceFork", rsrc)
    if any(finfo): setx(p, "com.apple.FinderInfo", (finfo + bytes(32))[:32])
    return p


def crc16(d, c=0):
    import binascii; return binascii.crc_hqx(d, c)
def macbinary(b):
    """MacBinary I-III: (name, data, resources, finder info) or None"""
    if len(b) < 128 or b[0] or b[74] or not 1 <= b[1] <= 63 or b[82]: return None
    dl, rl = struct.unpack(">2I", b[83:91]); x = struct.unpack(">H", b[120:122])[0]
    ok = b[102:106] == b"mBIN" or crc16(b[:124]) == struct.unpack(">H", b[124:126])[0] or (not any(b[99:128]) and dl + rl)
    s = 128 + (x + 127) // 128 * 128; r = s + (dl + 127) // 128 * 128
    if not ok or not dl + rl or r + rl > len(b) + 127 or dl > len(b): return None
    return b[2:2 + b[1]].decode("mac_roman"), b[s:s + dl], b[r:r + rl], b[65:73] + b[73:74] + b[101:102] + b[75:81]


def binhex(b):
    """BinHex 4.0: the same, or None"""
    i = b[:200000].find(b"(This file must be converted")
    if i < 0: return None
    i = b.find(b":", i); e = b.find(b":", i + 1); T = b"!\"#$%&'()*+,-012345689@ABCDEFGHIJKLMNPQRSTUVXYZ[`abcdefhijklmpqr"
    s = bytes(c for c in b[i + 1:e if e > 0 else len(b)] if c not in b"\r\n\t "); m = {c: k for k, c in enumerate(T)}; o = bytearray(); a = n = 0
    for c in s:
        if c not in m: raise Stop("The BinHex file is damaged")
        a = (a << 6 | m[c]) & 0xFFFFFF; n += 6
        if n >= 8: n -= 8; o.append(a >> n & 255)
    d = bytearray(); k = 0
    while k < len(o):
        if o[k] == 0x90 and k + 1 < len(o):
            if o[k + 1]: d += d[-1:] * (o[k + 1] - 1)
            else: d.append(0x90)
            k += 2
        else: d.append(o[k]); k += 1
    n = d[0]; h = n + 2; fi = bytes(d[h:h + 10]); dl, rl = struct.unpack(">2I", d[h + 10:h + 18]); s = h + 20
    if s + dl + 2 + rl > len(d): raise Stop("The BinHex file is cut off")
    if crc16(bytes(d[s:s + dl]) + b"\0\0") != struct.unpack(">H", d[s + dl:s + dl + 2])[0] and crc16(bytes(d[s:s + dl])) != struct.unpack(">H", d[s + dl:s + dl + 2])[0]: raise Stop("The BinHex file is damaged")
    return bytes(d[1:1 + n]).decode("mac_roman"), bytes(d[s:s + dl]), bytes(d[s + dl + 2:s + dl + 2 + rl]), fi


def tool(n):
    for d in (ROOT + "/tools/" + n, "/usr/local/bin", "/opt/homebrew/bin"):			# our own copy first
        if os.access(d + "/" + n, os.X_OK): return d + "/" + n


def copy_out(vol, dst):
    """everything on a mounted volume that can belong to an app"""
    os.makedirs(dst, exist_ok=True)
    for n in os.listdir(vol):
        if n.startswith(".") or os.path.islink(vol + "/" + n) or n in ("Desktop DB", "Desktop DF", "Desktop Folder", "Trash", "TheFindByContentFolder", "TheVolumeSettingsFolder"): continue
        r, e = run(["/usr/bin/ditto", "--rsrc", vol + "/" + n, dst + "/" + n], dst)


def hfs_parts(p):
    """[(offset, size)] of the Mac volumes in a raw disk image: from its partition map, or the whole file"""
    n = os.path.getsize(p); out = []
    with open(p, "rb") as f:
        for bs in (512, 2048):
            k = 1; total = 1
            while k <= min(total, 63):
                f.seek(bs * k); e = f.read(512)
                if e[:2] != b"PM": break
                total, start, cnt = struct.unpack(">3I", e[4:16]); k += 1
                if e[48:80].split(b"\0")[0] == b"Apple_HFS" and (start * bs, cnt * bs) not in out: out.append((start * bs, min(cnt * bs, n - start * bs)))
            if out: break
    return out or [(0, n)]


def image(path, dst, work):
    raw = tempfile.mktemp(suffix=".img", dir=work); mnt = tempfile.mkdtemp(prefix="mnt", dir=work); why = ""
    def mount(f, *more):
        r = subprocess.run(["/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-noautoopen", "-noverify", "-noautofsck", "-plist", "-mountroot", mnt, *more, f], stdin=subprocess.DEVNULL, capture_output=True, timeout=120)
        if r.returncode: return False
        ents = plistlib.loads(r.stdout)["system-entities"]; dev = min((x["dev-entry"] for x in ents), key=len)
        try:
            for x in ents:
                if x.get("mount-point"): copy_out(x["mount-point"], dst)
        finally: subprocess.run(["/usr/bin/hdiutil", "detach", "-force", "-quiet", dev], stdin=subprocess.DEVNULL)
        return any(x.get("mount-point") for x in ents)
    try:
        src = path; old = done = False
        try:
            n = os.path.getsize(path)
            with open(path, "rb") as f: f.seek(max(0, n - 512)); koly = f.read(4) == b"koly"
            if (koly or b"bcem" in resources(fork(path))) and n < LIMIT: olddmg.convert(path, raw); src = raw; old = True
        except Exception as x: why = str(x)
        for at, size in hfs_parts(src):						# each Mac volume in it, cut out when it isn't the whole file
            with open(src, "rb") as f:
                f.seek(at + 1024); mdb = f.read(162); plus = mdb[:2] == b"H+"
                if mdb[:2] == b"BD" and mdb[0x7C:0x7E] == b"H+":			# an HFS+ volume in an HFS wrapper
                    es, ec = struct.unpack(">HH", mdb[0x7E:0x82]); bs = struct.unpack(">I", mdb[0x14:0x18])[0]; at += struct.unpack(">H", mdb[0x1C:0x1E])[0] * 512 + es * bs; size = ec * bs; plus = True
                if mdb[:2] not in (b"BD", b"H+"): continue
                one = src
                if at or old:
                    one = raw + ".v"; f.seek(at)
                    with open(one, "wb") as g:
                        while size > 0:
                            c = f.read(min(size, 1 << 24))
                            if not c: break
                            g.write(c); size -= len(c)
            if not plus:
                try: h = hfsread.HFS(one); os.makedirs(dst, exist_ok=True); hfsread.extract(h, ("dir", "", hfsread.ROOT_ID, None), dst); done = True
                except (SystemExit, Exception): pass
            elif mount(one, "-imagekey", "diskimage-class=CRawDiskImage"): done = True
        if done: return
        if mount(path): return
        if path.lower().endswith((".img", ".smi")) and not fork(path): raise Stop("The disk image has lost its resource fork, so it can't be opened")
        if b"Apple_UFS" in open(src, "rb").read(65536): raise Stop("The disk image has a UNIX (UFS) volume, which this Mac can't read")
        raise Stop("The disk image can't be opened")
    finally:
        for f in (raw, raw + ".v"):
            if os.path.exists(f): os.unlink(f)
        shutil.rmtree(mnt, ignore_errors=True) if not os.path.ismount(mnt) else None


def sea(b):
    i = b.find(b"rLau")
    while i >= 10:
        if b[i - 10:i - 8] in (b"ST", b"SI"): return i - 10
        i = b.find(b"rLau", i + 1)
    return b.find(b"StuffIt (c)1997")


def unpack(path, out, work, depth=0):
    """what is in the file path, below out; False when it is not a container"""
    if depth > 15: return False
    low = path.lower(); name = os.path.basename(path); n = os.path.getsize(path); stem = re.sub(r"\.\w{1,6}$", "", name) or name
    with open(path, "rb") as f: head = f.read(65536); f.seek(max(0, n - 512)); tail = f.read(512)
    inner = tempfile.mkdtemp(prefix="inner", dir=work) if n else ""
    def deeper(p):								# a file that was inside: opened too, or kept when it is the app
        if not unpack(p, out, work, depth + 1): os.makedirs(out, exist_ok=True); os.replace(p, os.path.join(out, os.path.basename(p)))
        shutil.rmtree(inner, ignore_errors=True); return True
    if n < 1 << 30:
        x = macbinary(open(path, "rb").read()) if not head[:1].strip(b"\0") else None
        x = x or (binhex(open(path, "rb").read()) if low.endswith((".hqx", ".txt", ".hcx")) or b"(This file must be converted" in head[:4096] else None)
        if x: now("Decoding " + name); return deeper(mac_file(inner, x[0], *x[1:]))
    if is_installer(path):
        now("Opening the installer"); cr = getx(path, "com.apple.FinderInfo")[4:8]
        if head[:4] == b"SVCT" or cr != b"STi0": open_vise(path, out)
        else:
            b = open(path, "rb").read(); o = 0 if head[10:14] == b"rLau" else sea(b); arc = inner + "/archive.sit"
            if o < 0: raise Stop("TenLives can't open this installer (StuffIt InstallerMaker)")
            open(arc, "wb").write(b[o:]); stuffit(arc, out); os.unlink(arc)
        nested(out, work, depth); return True
    ty = resources(fork(path)) if n < LIMIT else {}
    if tail[:4] == b"koly" or b"bcem" in ty or low.endswith(IMG) or head[1024:1026] in (b"BD", b"H+") or head[512:516] == b"PM\0\0":
        now("Opening the disk image"); to = out + "/" + safe(stem) + " contents" if depth else out; image(path, to, work); nested(to, work, depth); return True
    if head[:8] == b"Joy!peff":								# a program: only a self-extracting StuffIt archive is opened
        b = open(path, "rb").read(); o = sea(b)
        if o < 0: return False
        arc = out + "/_archive.sit"; os.makedirs(out, exist_ok=True); open(arc, "wb").write(b[o:])
        try: stuffit(arc, out)
        finally: os.unlink(arc)
        nested(out, work, depth); return True
    if low.endswith(MACARC) or head[:4] == b"SIT!" or head[:15] == b"StuffIt (c)1997" or b"SIT!" in ty: now("Unstuffing"); stuffit(path, out); nested(out, work, depth); return True
    if archs(head) or head[:2] == b"#!": return False
    sig = head[:4] in (b"PK\3\4", b"Rar!", b"xar!", b"MSCF") or head[:6] in (b"7z\xbc\xaf\x27\x1c", b"\xfd7zXZ\0", b"070707") or head[:2] in (b"\x1f\x8b", b"\x1f\x9d") or head[:3] == b"BZh" or head[257:262] == b"ustar" or head[2:5] in (b"-lh", b"-lz")
    if sig or low.endswith(TARS):
        now("Unpacking"); os.makedirs(out, exist_ok=True); r = 1
        if head[:4] == b"PK\3\4": r, e = run(["/usr/bin/ditto", "-x", "-k", "--sequesterRsrc", path, out], out) if False else run(["/usr/bin/ditto", "-x", "-k", path, out], out)	# puts resource forks back (__MACOSX)
        if r: r, e = run(["/usr/bin/bsdtar", "-x", "-f", path, "-C", out, "--no-same-owner"], out)
        if r and not os.listdir(out) or (r and head[:2] in (b"\x1f\x8b", b"BZ") or head[:6] == b"\xfd7zXZ\0" and r):		# one compressed file, not an archive
            import bz2, lzma; mod = gzip if head[:2] == b"\x1f\x8b" else bz2 if head[:3] == b"BZh" else lzma if head[:6] == b"\xfd7zXZ\0" else None
            if mod:
                p = inner + "/" + safe(stem); left = LIMIT
                try:
                    with mod.open(path, "rb") as f, open(p, "wb") as g:
                        while True:
                            c = f.read(1 << 20)
                            if not c: break
                            g.write(c); left -= len(c)
                            if left < 0: raise Stop("It is too big when unpacked")
                except (OSError, EOFError, lzma.LZMAError): raise Stop("The archive is damaged")
                return deeper(p)
        if r and tool("unar"): r, e = run([tool("unar"), "-q", "-f", "-D", "-p", "", "-o", out, path], out)
        if r and re.search("password|passphrase|encrypt", e, re.I): raise Stop("The archive has a password")
        if r and (not os.listdir(out) or re.search("truncated|unexpected end|premature|corrupt|damaged|couldn't read pkzip", e, re.I)): raise Stop("The archive is damaged or not complete")
        nested(out, work, depth); return True
    return False


def stuffit(path, out):
    u = tool("unar")
    if not u: raise Stop("StuffIt archives can't be opened on this Mac")
    os.makedirs(out, exist_ok=True); r, e = run([u, "-q", "-f", "-D", "-p", "", "-o", out, path], out)
    if r and re.search("password|encrypt", e, re.I): raise Stop("The archive has a password")
    if r and not os.listdir(out): raise Stop("The StuffIt archive is damaged")


def is_installer(p):
    """an installer whose files can be taken out: Installer VISE, StuffIt InstallerMaker"""
    try:
        with open(p, "rb") as f: h = f.read(24)
    except OSError: return False
    return h[:4] == b"SVCT" or getx(p, "com.apple.FinderInfo")[4:8] in (b"VIS3", b"VISE", b"STi0")


def open_vise(path, out):
    b = open(path, "rb").read(); i = b.find(b"SVCT")
    if i < 0: raise Stop("The installer has lost its data")
    try:
        for way, name, data, rsrc, info in vise.extract(b[i:], LIMIT): mac_file(os.path.join(out, *[safe(x) for x in way]), name, data, rsrc, info)
    except (ValueError, zlib.error, struct.error, IndexError) as x: raise Stop("TenLives can't open this installer (Installer VISE)")


def nested(out, work, depth):
    """archives and images inside what was unpacked"""
    for d, ds, fs in os.walk(out):
        ds[:] = [x for x in ds if not is_bundle(os.path.join(d, x)) and not x.endswith(" contents")]
        for f in fs:
            p = os.path.join(d, f)
            if os.path.islink(p) or f.startswith("."): continue
            if f.lower().endswith(IMG) or f.lower().endswith(MACARC + TARS + (".bin", ".hqx")) and not is_app_file(p) or is_installer(p) or b"bcem" in resources(fork(p)):
                try:
                    if unpack(p, os.path.join(d, safe(re.sub(r"\.\w{1,6}$", "", f)) + " contents"), work, depth + 1): os.unlink(p)
                except Stop: pass							# something else in the archive may be the app


# ---------------------------------------------------------------- finding the app
def is_bundle(p): return p.lower().endswith((".app", ".pkg", ".mpkg", ".framework", ".bundle", ".kext")) or os.path.isdir(p + "/Contents")
def is_app_file(p):
    try:
        with open(p, "rb") as f: h = f.read(12)
    except OSError: return False
    r = resources(fork(p)) if h[:8] == b"Joy!peff" or os.path.getsize(p) == 0 or getx(p, "com.apple.FinderInfo")[:4] in (b"APPL", b"APPC") else {}
    if h[:8] == b"Joy!peff": return any(x[1] == 1 for i, d in r.get(b"cfrg", []) for x in cfrg(d)) or getx(p, "com.apple.FinderInfo")[:4] in (b"APPL", b"APPC")
    return b"CODE" in r and getx(p, "com.apple.FinderInfo")[:4] in (b"APPL", b"APPC")


def find_apps(top):
    apps, pkgs, other = [], [], {}
    if is_bundle(top) and not top.lower().endswith((".pkg", ".mpkg")): return [top], [], {}
    if os.path.isfile(top): return ([top], [], {}) if is_app_file(top) or archs(open(top, "rb").read(4096)) else ([], [], {})
    for d, ds, fs in os.walk(top):
        for x in list(ds):
            p = os.path.join(d, x); l = x.lower()
            if os.path.islink(p) or x in ("__MACOSX", ".Trashes"): ds.remove(x); continue
            if l.endswith((".pkg", ".mpkg")): pkgs.append(p); ds.remove(x)
            elif l.endswith(".app") or (os.path.isdir(p + "/Contents/MacOS") or os.path.isdir(p + "/Contents/MacOSClassic")) and "." not in x[-7:]: apps.append(p); ds.remove(x)
            elif os.path.isdir(p + "/Contents"): other[os.path.splitext(l)[1]] = x; ds.remove(x)
        for f in fs:
            p = os.path.join(d, f)
            if not f.startswith(".") and not os.path.islink(p) and is_app_file(p): apps.append(p)
            elif f.lower().endswith((".pkg", ".mpkg")): pkgs.append(p)
            elif not os.path.islink(p) and os.path.getsize(p) > 12 and open(p, "rb").read(8) == b"Joy!peff" and not fork(p): other["lost"] = f
            elif f.lower().endswith((".exe", ".msi", ".ipa", ".apk", ".deb")): other[os.path.splitext(f.lower())[1]] = f
    return apps, pkgs, other


# ---------------------------------------------------------------- the checks
IX = None
def index():
    global IX
    if IX is None:
        IX = json.load(gzip.open(HERE + "/app_index.json.gz", "rt"))
        for k in ("symbols", "selectors", "newer", "paths", "helpers", "cfm_missing"): IX[k] = set(IX[k])
        IX["cfm"] = {k: set(v) if v is not None else None for k, v in IX["cfm"].items()}
        IX["leaf"] = {p.split("/")[-1]: k for k in IX["libs"] for p in (k,)}
        IX["known"] = json.load(open(HERE + "/app_known.json")) if os.path.exists(HERE + "/app_known.json") else {}
    return IX


def ver(t):
    m = re.match(r"\s*(\d+)(?:\.(\d+))?(?:\.(\d+))?", str(t)); return tuple(int(x or 0) for x in m.groups()) if m else None
def words(l, n=3):
    l = sorted(l); return ", ".join(x.lstrip("_") for x in l[:n]) + (f" and {len(l) - n} more" if len(l) > n else "")
def count(n, w): return f"{n:,} {w}" + ("" if n == 1 else "s")


class Report:
    def __init__(self, app): self.app, self.checks, self.notes = app, [], []; self.name = re.sub(r"\.app$", "", os.path.basename(app)).replace(":", "/"); self.version = ""
    def add(self, title, ok, detail=""):
        self.checks.append(dict(title=title, ok=bool(ok), detail=detail)); return ok
    ok = property(lambda s: bool(s.checks) and all(c["ok"] for c in s.checks))
    reason = property(lambda s: next((c["detail"] for c in s.checks if not c["ok"]), ""))


def named_installer(n): return bool(re.search(r"\binstall(er)?\b", n, re.I))


def info_plist(c):
    """(dictionary, problem)"""
    for n in ("Info-macos.plist", "Info-macosx.plist", "Info.plist"):
        p = c + "/" + n
        if not os.path.isfile(p): continue
        b = open(p, "rb").read()
        if b[:6] == b"bplist": return plistlib.loads(b), "Its Info.plist is in a format Mac OS X 10.0 can't read (binary)"
        try: return plistlib.loads(b), None
        except Exception:
            t = b.decode("utf8", "replace"); d = dict(re.findall(r"<key>\s*([\w ]+?)\s*</key>\s*<string>([^<]*)</string>", t)) or {a or b2: c1 or c2 for a, b2, c1, c2 in re.findall(r'(?:"([\w ]+)"|(\w+))\s*=\s*(?:"([^"]*)"|([\w.]+))\s*;', t)}
            return d, None if d else "Its Info.plist can't be read"
    return {}, None


def check(app, root=None):
    ix = index(); r = Report(app); folder = os.path.isdir(app); C = app + "/Contents" if os.path.isdir(app + "/Contents") else app
    pl, plbad = info_plist(C if C != app else app + "/Resources") if folder else ({}, None)
    r.version = str(pl.get("CFBundleShortVersionString") or pl.get("CFBundleVersion") or "").strip()[:24]
    if pl.get("CFBundleName") and not r.name: r.name = pl["CFBundleName"]

    # 1. everything there?
    now(f"{r.name}: is it complete?")
    exe = app
    if folder:
        want = str(pl.get("CFBundleExecutable") or ""); cand = []
        for sub in ("/MacOS", "/MacOSClassic", ""):
            d = C + sub
            if not os.path.isdir(d): continue
            fs = [f for f in os.listdir(d) if os.path.isfile(d + "/" + f) and not f.startswith(".")]
            for f in sorted(fs, key=lambda f: (f != want, f != r.name, -os.path.getsize(d + "/" + f))):
                h = open(d + "/" + f, "rb").read(4096)
                if archs(h) or h[:8] == b"Joy!peff" or (f == want and h[:2] == b"#!"): cand.append(d + "/" + f)
            if cand: break
        if not cand: r.add("Complete", False, "The program itself is missing from the app"); return r, {}
        exe = cand[0]
    b = open(exe, "rb").read(); pef = b[:8] == b"Joy!peff"; rs = resources(fork(exe)) if not folder else {}
    if plbad: r.add("Complete", False, plbad); return r, {}
    if folder and not pl and os.path.isdir(app + "/Contents"): r.add("Complete", False, "It has no Info.plist, so Mac OS X can't start it"); return r, {}
    if not folder and pef and not rs: r.add("Complete", False, "It has lost its resource fork, half of every old Mac app"); return r, {}
    if not folder and getx(exe, "com.apple.FinderInfo")[:4] not in (b"APPL", b"APPC") and pef: r.notes.append("Finder information was missing"); r.fix_type = True
    main = pl.get("NSMainNibFile")
    if main and folder:
        have = set()
        for d, ds, fs in os.walk(C + "/Resources"): have |= {x[:-4] for x in ds + fs if x.endswith(".nib")}
        if re.sub(r"\.nib$", "", str(main)) not in have: r.add("Complete", False, "Its main window file is missing"); return r, {}

    fi = getx(exe, "com.apple.FinderInfo") if not folder else b""
    if named_installer(r.name) and not folder: r.add("Open the installer", False, "TenLives can't look inside this maker's installer, so it can't check the app"); return r, {}
    # 2. the right processor and system
    now(f"{r.name}: which Mac was it made for?")
    if b[:2] == b"#!": r.add("Complete", True); r.add("PowerPC program", False, "It is a script, not a program"); return r, {}
    a = archs(b[:4096]) if not pef else []
    if not pef and not a: r.add("Complete", True); r.add("PowerPC program", False, "It was made for the first Macs (68K)" if b"CODE" in rs else "There is no Mac program in it"); return r, {}
    if a and 18 not in [x[0] for x in a]:
        r.add("Complete", True); r.add("PowerPC program", False, "Made for " + " and ".join(dict.fromkeys(CPUS.get(x[0], "another") for x in a)) + " Macs, not PowerPC"); return r, {}
    try:
        if pef:
            fr = fragments(exe, b, resources(fork(exe))); parts = {n: q for n, u, q in fr}; m = next((q for n, u, q in fr if u == 1), None)
            if m and [l for l, _, _ in m.libs][:1] == ["CodeFragmentMgr"] and len(fr) > 1:			# "FATCarbon": a Classic and a Carbon program in one file
                m = next((q for n, u, q in fr if u == 2 and any(l.startswith(("CarbonLib", "Apple;Carbon")) for l, _, _ in q.libs)), m)
            if m is None: r.add("Complete", True); r.add("PowerPC program", False, "It was made for the first Macs (68K)"); return r, {}
        else: m = MachO(b)
    except (ValueError, struct.error, IndexError) as x: r.add("Complete", False, "The program file is damaged"); return r, {}
    if m.cut: r.add("Complete", False, "The program file is cut off"); return r, {}
    r.add("Complete", True, "Program, resources and information are all there")
    if pef and m.arch != b"pwpc": r.add("PowerPC program", False, "It was made for the first Macs (68K)"); return r, {}
    if not pef and m.sub & 0xFFFFFF == 100: r.add("PowerPC program", False, "It only runs on a PowerPC G5"); return r, {}
    r.add("PowerPC program", True, "Old-style Carbon program (CFM)" if pef else "Mach-O program")
    libs = [x[0] for x in m.libs]
    if pef:
        beside = {}								# old-style libraries in the app or lying next to it
        for d2, ds, fs in os.walk(app if folder else os.path.dirname(app)):
            if d2.count("/") > app.count("/") + 6: ds[:] = []
            for f in fs:
                p = os.path.join(d2, f)
                try:
                    with open(p, "rb") as g:
                        if g.read(8) != b"Joy!peff" or p == exe: continue
                    for n, u, q in fragments(p): beside.setdefault(n, q); beside.setdefault(f, q)
                except (OSError, ValueError, struct.error, IndexError): pass
        need, todo = [m], [m]							# the program and every one of its own libraries it needs
        while todo:
            for l, weak, _ in todo.pop().libs:
                q = parts.get(l) or beside.get(l)
                if q and q not in need and l not in ix["cfm"]: need.append(q); todo.append(q)
        libs = list(dict.fromkeys(l for q in need for l, _, _ in q.libs))
        if not (folder or b"carb" in rs or b"plst" in rs) or not any(l.startswith(("CarbonLib", "Apple;Carbon")) or l == "StdCLib" for l in libs):
            r.add("Made for Mac OS X", False, "It is a Mac OS 9 app and needs Classic, which Intel Macs don't have"); return r, {}
    low = pl.get("LSMinimumSystemVersionByArchitecture", {}).get("ppc") if isinstance(pl.get("LSMinimumSystemVersionByArchitecture"), dict) else None
    low = low or pl.get("LSMinimumSystemVersion"); v = ver(low) if low else None
    if v and v[0] >= 10 and v > (10, 0, 3): r.add("Made for Mac OS X", False, f"It says it needs Mac OS X {low} or later"); return r, {}
    r.add("Made for Mac OS X", True, f"Says it needs {low}" if v else "No newer system is asked for")

    # 3. libraries, functions, methods: the program and everything PowerPC inside the app
    now(f"{r.name}: libraries and functions")
    files = [(exe, m)]
    if folder:
        for d, ds, fs in os.walk(app):
            ds[:] = [x for x in ds if not os.path.islink(os.path.join(d, x))]
            for f in fs:
                p = os.path.join(d, f)
                if p == exe or os.path.islink(p): continue
                try:
                    with open(p, "rb") as g: h = g.read(4096)
                    if h[:8] == b"Joy!peff" or any(x[0] == 18 for x in archs(h)):
                        q = open(p, "rb").read(); files.append((p, PEF(q) if h[:8] == b"Joy!peff" else MachO(q)))
                except (ValueError, struct.error, OSError, IndexError): pass
    machos = [(p, x) for p, x in files if isinstance(x, MachO)]
    if any(d.endswith(".kext") for _, ds, _ in os.walk(app) for d in ds) if folder else False: r.add("Libraries", False, "It needs its own driver, and PowerPC drivers can't run on Intel Macs"); return r, {}
    if os.path.basename(exe) == "JavaApplicationStub" or pl.get("Java"):
        r.add("Libraries", False, "It is a Java app, and Java doesn't work in TenLives yet"); return r, {}
    own_ids = {x.id[0].split("/")[-1] for p, x in machos if x.id} | {os.path.basename(p) for p, x in machos}
    gone, old = {}, {}
    for p, x in machos:
        for l, cur, comp, opt in x.libs:
            leaf = l.split("/")[-1]
            if l in ix["paths"] or l in ix["libs"]:
                k = l if l in ix["libs"] else ix["leaf"].get(leaf)
                if k and comp > ix["libs"][k][1] and p == exe: old[leaf] = comp
            elif l.startswith(("@rpath", "@loader_path")): gone[leaf] = p
            elif leaf in own_ids or root and os.path.exists(root + l): pass
            elif leaf in ix["leaf"] and ix["leaf"][leaf].startswith("/System/Library/Frameworks"): pass				# dyld looks there too
            else: gone[leaf] = p
    main_gone = [l for l, p in gone.items() if p == exe]
    lost = {}
    if pef:
        for q in need:
            for l, weak, imp in q.libs:
                e = ix["cfm"][l] if l in ix["cfm"] else parts[l].exports if l in parts else beside[l].exports if l in beside else ()
                if e is None or weak: continue
                if e == () and imp: main_gone.append(l) if q is m or not any(l in x for x in main_gone) else None; continue
                for n, w in imp:
                    if n not in e and not w: lost[n] = l
    if main_gone: r.add("Libraries", False, "Mac OS X 10.0 doesn't have " + words(main_gone, 2)); return r, {}
    if old: r.add("Libraries", False, "It needs a newer version of " + words(old, 2)); return r, {}
    r.add("Libraries", True, f"All {len(libs)} are in Mac OS X 10.0" if len(libs) > 1 else "It is in Mac OS X 10.0")

    total = 0; mine = set().union(*[x.exported() for p, x in machos]) if machos else set()
    for p, x in machos:
        und = x.undefined(); total += len(und)
        for n in und:
            if n not in ix["symbols"] and n not in mine and n not in ix["helpers"] and not n.startswith(("__dyld_", "dyld_")) and n != "__mh_execute_header" and p == exe: lost[n] = p
    if pef: total = len({n for q in need for l, _, i in q.libs if l in ix["cfm"] for n, _ in i})
    if lost: r.add("Functions", False, f"It uses {count(len(lost), 'function')} Mac OS X 10.0 doesn't have: {words(lost)}"); return r, {}
    r.add("Functions", True, f"All {total:,} it uses exist in 10.0")
    if machos:
        have, used = set(), set()
        for p, x in machos: h, u = x.selectors(); have |= h; used |= u if p == exe else set()
        miss = {s for s in used if s in ix["newer"] and s not in have}
        r.methods = sorted(miss); r.unknown = sorted(s for s in used if s not in ix["selectors"] and s not in ix["newer"] and s not in have)
        if used:
            if miss: r.add("Methods", False, f"It calls {count(len(miss), 'method')} that came after 10.0: {words(miss, 2)}"); return r, {}
            r.add("Methods", True, f"All {len(used):,} it calls exist in 10.0")

    # 4. windows
    if folder:
        now(f"{r.name}: windows"); n = 0; new = []; cls = set(); mineC = {s[17:] for s in mine if s.startswith(".objc_class_name_")}; sysC = {s[17:] for s in ix["symbols"] if s.startswith(".objc_class_name_")}
        for d, ds, fs in os.walk(C + "/Resources" if os.path.isdir(C + "/Resources") else app):
            ds[:] = [x for x in ds if not x.endswith((".app", ".framework"))]
            if d.endswith(".nib"):
                n += 1
                if "objects.nib" in fs: cls |= set(re.findall(rb"\x84\x84\x84?[\x01-\x40](NS[A-Z][A-Za-z]{2,40})", open(d + "/objects.nib", "rb").read()))
                elif "objects.xib" not in fs: new.append(os.path.basename(d))
            else:
                for f in fs:
                    if f.endswith(".nib"):
                        n += 1; h = open(d + "/" + f, "rb").read(16)
                        if h[:6] == b"bplist" or h[:9] == b"NIBArchiv": new.append(f)
        if new: r.add("Windows", False, f"{count(len(new), 'window file')} in a format 10.0 can't read ({new[0]})"); return r, {}
        if n: r.add("Windows", True, f"All {count(n, 'window file')} can be read by 10.0" if n > 1 else "Its window file can be read by 10.0")

    # 5. can TenLives translate it?
    now(f"{r.name}: translating it for Intel")
    if os.access(TRANSLATE, os.X_OK):
        try:
            t = subprocess.run([TRANSLATE, exe], stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace", timeout=300); g = re.search(r"(\d+) words, (\d+) regions", t.stdout)
            if t.returncode or not g: r.add("Translation", False, "TenLives can't translate its code"); return r, {}
            r.add("Translation", True, f"{int(g.group(1)):,} instructions translated for Intel")
        except subprocess.TimeoutExpired: r.add("Translation", False, "Its code takes too long to translate"); return r, {}

    # 6. what we know from real Macs, and kinds of programs whose content can't be judged
    k = ix["known"].get(hashlib.sha1(b).hexdigest())
    if k:
        r.add("Tested on a real Mac", k["ok"], k["note"])
    return r, {}


def mine(d): subprocess.run(["/bin/chmod", "-R", "u+rwX", d], stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL)		# old archives keep odd permissions


def package(p, out, work, root):
    """lays out what an Apple package installs, each file at its own place below root; returns (anything there?, its set-up scripts)"""
    now("Opening the package"); src, scripts, got = p, [], False
    if os.path.isfile(p):								# a flat package (10.5 and later)
        src = tempfile.mkdtemp(prefix="flat", dir=work); run(["/usr/bin/bsdtar", "-x", "-f", p, "-C", src, "--no-same-owner"], src); mine(src)
    for q, ds, fs in os.walk(src):
        info = "".join(open(os.path.join(q, f), encoding="utf8", errors="replace").read() for f in fs if f.endswith(".info") or f == "PackageInfo")
        scripts += [f for f in fs if re.search(r"(^|\.)(pre|post)_?(install|flight|upgrade)$", f)] + (["scripts"] if "<scripts" in info else [])
        for f in fs:
            if not (f.endswith((".pax.gz", ".pax", ".cpio.gz")) or f == "Payload"): continue
            m = re.search(r'^DefaultLocation[ \t]+(\S.*)$', info, re.M) or re.search(r'install-location="([^"]*)"', info); at = m.group(1).strip() if m else ""
            c = q
            while not at and len(c) >= len(src):
                if os.path.isfile(c + "/Info.plist"): at = str(info_plist(c)[0].get("IFPkgFlagDefaultLocation") or "")
                c = os.path.dirname(c)
            to = os.path.normpath(root + "/" + "/".join(x for x in at.split("/") if x not in ("", ".", ".."))); os.makedirs(to, exist_ok=True)
            run(["/usr/bin/bsdtar", "-x", "-f", os.path.join(q, f), "-C", to, "--no-same-owner"], root); mine(root); got |= bool(os.listdir(to))
    return got, scripts


def touches_system(root):
    """does the package change Mac OS X itself?"""
    for d in ("System", "usr/lib", "usr/bin", "usr/sbin", "usr/libexec", "bin", "sbin", "mach_kernel", "private/etc", "etc"):
        if os.path.isfile(root + "/" + d) or os.path.isdir(root + "/" + d) and any(fs for _, _, fs in os.walk(root + "/" + d)): return d
    return None


def icon(app, work):
    """the app's own icon as an .icns file for the list on the screen (today's Finder draws a "can't open" sign over these apps' icons)"""
    try:
        if os.path.isdir(app):
            c = app + "/Contents"; n = str(info_plist(c)[0].get("CFBundleIconFile") or "") if os.path.isdir(c) else ""
            for q in (c + "/Resources/" + n, c + "/Resources/" + n + ".icns"):
                if n and os.path.isfile(q): shutil.copyfile(q, work + "/icon.icns"); return work + "/icon.icns"
            return None
        rs = resources(fork(app)); by = lambda t: dict(rs.get(t, [])); want = []
        for _, b in rs.get(b"BNDL", []):					# "programs have icon n", with n looked up in the bundle's own list
            m, o = {}, 8
            for _ in range(struct.unpack(">H", b[6:8])[0] + 1):
                t, k = b[o:o + 4], struct.unpack(">H", b[o + 4:o + 6])[0] + 1; m[t] = dict(struct.unpack(">2h", b[o + 6 + 4 * i:o + 10 + 4 * i]) for i in range(k)); o += 6 + 4 * k
            for loc, rid in m.get(b"FREF", {}).items():
                f = by(b"FREF").get(rid, b"")
                if f[:4] in (b"APPL", b"APPC"): want.append(m.get(b"ICN#", {}).get(struct.unpack(">h", f[4:6])[0], 128))
        want = ([-16455] if getx(app, "com.apple.FinderInfo")[8:9] and getx(app, "com.apple.FinderInfo")[8] & 4 else []) + want + [128] + sorted(by(b"icns")) + sorted(by(b"ICN#"))
        for i in want:
            d = by(b"icns").get(i)
            if not d or len(d) < 200:						# the older kind: one resource for each size and depth
                e = [(t, by(t)[i]) for t in (b"ICN#", b"icl4", b"icl8", b"ics#", b"ics4", b"ics8") if i in by(t)]
                if not e: continue
                e = b"".join(t + struct.pack(">I", len(x) + 8) + x for t, x in e); d = b"icns" + struct.pack(">I", len(e) + 8) + e
            open(work + "/icon.icns", "wb").write(d); return work + "/icon.icns"
    except (OSError, struct.error, ValueError, IndexError, AttributeError): pass
    return None


DOCS = (".txt", ".rtf", ".rtfd", ".pdf", ".html", ".htm", ".doc", ".url", ".webloc", ".jpg", ".jpeg", ".gif", ".png", ".tiff", ".pict", ".md")
HELPER = re.compile(r"\b(un)?install(er)?\b|read ?me|regist(er|ration)|purchase|\border\b|\bbuy\b|\bset ?up\b|updater?\b|\bhelp\b|manual|guide|tutorial|example|sample|previewer", re.I)


def letters(t): return re.sub("[^a-z]", "", re.sub(r"\.(app|dmg|sit|bin|hqx|img|smi|zip|pkg)\b|\b(mac ?os ?x|os ?x|x|carbon|cocoa|classic|ppc|us|demo|trial|beta|shareware|freeware|installer|install|contents)\b", " ", t.lower().replace("_", " ")))
def alike(want, t): w, n = letters(want), letters(t); return len(n) > 3 and (w.startswith(n) or n.startswith(w) and len(w) > 3)		# the app an archive is named after


JUNK = {"Icon", "__MACOSX", "Desktop", "Desktop DB", "Desktop DF", "Desktop Folder", "Trash", "TheVolumeSettingsFolder", "Temporary Items", "TheFindByContentFolder", "Network Trash Folder", "OpenFolderListDF",
        ".DS_Store", ".Trashes", ".fseventsd", ".Spotlight-V100", ".TemporaryItems", ".VolumeIcon.icns", ".background", ".vol", ".hidden"}
def shown(d):
    """what a person sees in a folder, without the Mac's own invisible files"""
    hidden = lambda p: len(getx(p, "com.apple.FinderInfo")) > 9 and getx(p, "com.apple.FinderInfo")[8] & 0x40
    return [x for x in sorted(os.listdir(d)) if x[0] != "." and x.rstrip("\r") not in JUNK and not hidden(d + "/" + x) and not (os.path.islink(d + "/" + x) and (x == "Applications" or not os.path.exists(d + "/" + x)))]


def is_doc(p):
    n = os.path.basename(p).lower()
    return n.endswith(DOCS) or bool(re.search(r"read ?me|licen[sc]e|release notes|version history|what'?s new|\babout\b|changes|faq", n)) and not n.endswith(".app") and not is_app_file(p) or os.path.isfile(p) and getx(p, "com.apple.FinderInfo")[:4] in (b"TEXT", b"ttro", b"PDF ", b"ilht", b"ilaf", b"LINK")


def kind(p):
    """app (a bundle), file (an old one-file app), pack (still to be unpacked), pkg, folder (with one of these inside), doc, or None: something an app may need"""
    l = p.lower()
    if os.path.islink(p): return "doc"
    if os.path.isdir(p):
        if l.endswith((".pkg", ".mpkg")): return "pkg"
        if l.endswith(".app") or os.path.isdir(p + "/Contents/MacOS") or os.path.isdir(p + "/Contents/MacOSClassic"): return "app"
        if is_bundle(p): return "doc" if l.endswith(".rtfd") else None
        for n, (d, ds, fs) in enumerate(os.walk(p)):
            if n > 20000: return "folder"						# huge: looked through later, by itself
            if any(kind(os.path.join(d, x)) in ("app", "pkg") for x in ds if is_bundle(os.path.join(d, x))) or any(kind(os.path.join(d, x)) in ("file", "pack") for x in fs if x[0] != "."): return "folder"
            ds[:] = [x for x in ds if x[0] != "." and not is_bundle(os.path.join(d, x))]
        return "doc" if all(is_doc(os.path.join(p, x)) for x in shown(p)) else None
    if l.endswith((".pkg", ".mpkg")): return "pkg"
    if l.endswith(IMG + MACARC + TARS + (".bin", ".hqx")) or is_installer(p): return "pack"
    if is_app_file(p): return "file"
    return "doc" if is_doc(p) else None


def units(top, name, dropped=False):
    """The separate apps in a folder or an unpacked archive, each with what belongs to it, when there are several; else None: it is all one app
    (perhaps with helpers, plug-ins and documents, which stay together)."""
    if not os.path.isdir(top) or is_bundle(top): return None
    names = [name]
    while True:
        k = {x: kind(top + "/" + x) for x in shown(top)}; u = [x for x in k if k[x] not in ("doc", None)]
        if len(u) == 1 and k[u[0]] == "folder" and None not in k.values(): top += "/" + u[0]; names.append(u[0]); continue
        break
    real = [x for x in u if k[x] in ("pack", "pkg", "folder") or not HELPER.search(x)]; old = [x for x in real if k[x] == "file"]
    loose = [x for x in k if k[x] is None]; named = [x for x in real if any(alike(n, x) for n in names)]
    if len(real) < 2: return None
    if not dropped and all(k[x] == "pkg" for x in real): return None				# the parts of one product
    if dropped and sum(k[x] in ("pack", "pkg") for x in real) > 1: pass				# a folder of downloads
    elif named and (old or loose or all(k[x] == "folder" for x in real if x not in named)): return None	# "StickyBrain" with StickyBrain, HotKey and its Textures
    elif len(old) < 4 and old and (len(loose) > 2 or any(os.path.isdir(top + "/" + x) for x in loose)): return None	# old apps look for their plug-ins next to them
    return [top + "/" + x for x in u]


def all_units(path):
    """for a folder that is dropped on the list: the apps and archives in it, at any depth"""
    u = units(path, os.path.basename(path), True)
    return [path] if u is None else [y for x in u for y in (all_units(x) if os.path.isdir(x) else [x])]


def installer(app, inside, like):
    """an installer .app: it has to run on 10.0, and so does what it installs"""
    now("Checking the installer"); r = check(app)[0]
    if not inside: r.add("Open the installer", False, "TenLives can't look inside this maker's installer, so it can't check the app"); return r
    reps = [check(x)[0] for x in sorted(inside, key=lambda a: (not like(os.path.basename(a)), a.count("/"), -size_of(a)))[:4]]; m = reps[0]
    r.checks = [dict(c, title="Installer: " + c["title"]) for c in r.checks if not c["ok"]] + m.checks; r.version = m.version or r.version
    if m.ok: r.notes.append("It is an installer for " + m.name + ": open it once in Mac OS X")
    return r


def same(apps):
    """a mark of what is in these apps, to notice that one comes twice"""
    h = hashlib.sha1()
    for a in sorted(apps, key=os.path.basename):
        h.update(os.path.basename(a).encode("utf-8", "replace"))
        for d, ds, fs in os.walk(a) if os.path.isdir(a) else [(os.path.dirname(a), [], [os.path.basename(a)])]:
            ds.sort()
            for f in sorted(fs):
                p = d + "/" + f
                if f == ".DS_Store" or os.path.islink(p): continue
                h.update(f.encode("utf-8", "replace") + b"%d" % os.path.getsize(p)); h.update(fork(p))
                with open(p, "rb") as g:
                    for b in iter(lambda: g.read(1 << 20), b""): h.update(b)
    return h.hexdigest()


def verify(path, work):
    out = work + "/files"; os.makedirs(out, exist_ok=True); path = os.path.abspath(path); src = path; res = dict(ok=False, name=re.sub(r"\.\w{1,6}$", "", os.path.basename(path)), version="", checks=[], notes=[], stage=None, bytes=0, apps=0)
    try:
        if not os.path.exists(path): raise Stop("The file is not there any more")
        if os.path.isdir(path):
            if size_of(path) > LIMIT: raise Stop("It is bigger than the room on the drive")
            if not is_bundle(path):					# a folder: copied, because archives in it are opened in place
                now("Looking through the folder"); src = out + "/" + os.path.basename(path); run(["/usr/bin/ditto", "--rsrc", path, src], out); nested(src, work, 0)
        elif path.lower().endswith((".pkg", ".mpkg")): pass				# a package in one file: package() opens it
        elif unpack(path, out, work): src = out
        elif not is_app_file(path) and not archs(open(path, "rb").read(4096)): raise Stop("This is not an app or an archive with one")
        mine(out); now("Looking for the app"); apps, pkgs, other = find_apps(src)
        if src.lower().endswith((".pkg", ".mpkg")): apps, pkgs = [], [src]
        like = lambda t: alike(os.path.basename(path), t)
        many = units(src, os.path.basename(path)) if SPLIT and os.path.isdir(src) and apps else None
        if SPLIT and len(pkgs) > 1 and not apps and not any(x.lower().endswith(".mpkg") for x in pkgs):	# several packages: separate apps when each has its own
            for x in pkgs:
                one = tempfile.mkdtemp(prefix="one", dir=work)
                try: package(x, out, work, one); nested(one, work, 1)
                except Stop: pass
                if not find_apps(one)[0]: break
            else: many = pkgs
        if many: return dict(units=many)
        root = None; scripts = []
        if pkgs and not any(like(os.path.basename(x)) for x in apps):			# the app is in the package, perhaps with helpers next to it
            root = work + "/root"; os.makedirs(root, exist_ok=True); had = apps
            done = [package(x, out, work, root) for x in pkgs]; scripts = [y for g, x in done for y in x]; bad = touches_system(root)
            if bad: raise Stop("It is an update for Mac OS X itself, not an app" if os.path.isdir(root + "/System/Library/Frameworks") else "It installs a driver, and PowerPC drivers can't run on Intel Macs" if os.path.isdir(root + "/System/Library/Extensions") else "It changes parts of Mac OS X itself (/" + bad + ")")
            nested(root, work, 1); apps, _, other = find_apps(root)
            if not apps and not had: raise Stop("The package has no app in it")
            if not apps: apps, root = had, None
        shells = {}									# an installer .app: the app inside is checked as well
        for x in list(apps):
            if os.path.isdir(x) and named_installer(os.path.basename(x)[:-4]):
                now("Looking inside the installer"); i = tempfile.mkdtemp(prefix="inside", dir=work); run(["/usr/bin/ditto", "--rsrc", x + "/Contents" if os.path.isdir(x + "/Contents") else x, i], i); mine(i); nested(i, work, 1); shells[x] = find_apps(i)[0]
        if not apps:
            e = next(iter(other), "")
            raise Stop({"lost": "It has lost its resource fork, half of every old Mac app (use a .sit, .bin, .dmg or a .zip made on a Mac)", ".exe": "This is a Windows program", ".msi": "This is a Windows program", ".ipa": "This is an iPhone app", ".apk": "This is an Android app", ".prefpane": "This is a preference pane, not an app", ".dock": "This is a Dock extra, not an app"}.get(e, "There is no app in it"))
        reps = []
        for a in sorted(apps, key=lambda a: (not like(os.path.basename(a)), bool(re.search(r"install|read ?me|register|regist", os.path.basename(a), re.I)), a.count("/"), -size_of(a))): reps.append(installer(a, shells[a], like) if a in shells else check(a, root)[0])
        named = [x for x in reps if like(os.path.basename(x.app))]				# the app it is all about, not a helper next to it
        classic = lambda x: not x.ok and x.checks[-1]["title"] in ("PowerPC program", "Made for Mac OS X")
        main = next((x for x in named if not classic(x)), None) or (named or [x for x in reps if not classic(x)] or reps)[0]
        good = [x for x in reps if x.ok] if main.ok else []; bad = [x for x in reps if not x.ok]; best = main
        res.update(ok=bool(good), name=best.name, version=best.version, checks=best.checks, notes=best.notes, apps=len(good), reason=best.reason, methods=getattr(best, "methods", []), unknown=getattr(best, "unknown", []))
        res["icon"] = icon(best.app, work)
        if good and bad: res["notes"].append("Left out: " + words({x.name for x in bad}, 2))
        if good and root:
            # a package: its files go to their own places; with set-up scripts it has to be installed on the new system
            if scripts and not all(os.path.isdir(x) for x in pkgs): raise Stop("Its package has a set-up script that Mac OS X 10.0's Installer can't run")
            if scripts: res["pkgs"] = pkgs; res["stage"] = pkgs[0]; res["bytes"] = size_of(root) + sum(size_of(x) for x in pkgs); res["notes"].append("It has a set-up script: open its package in Applications/Installers once")
            else: res["root"] = res["stage"] = root; res["bytes"] = size_of(root)
        elif good:
            # the app alone, or everything around it when there is more (plug-ins, libraries and manuals lie next to old apps, and helpers)
            own = [x.app for x in good if x.app.startswith(out + "/")]; par = os.path.dirname(best.app)
            if src != best.app and best.app in own:
                par = os.path.commonpath([os.path.dirname(x) for x in own]); top = par == out or par.endswith(" contents")
                rest = [x for x in shown(par) if par + "/" + x != best.app]
                if not rest or top and len(own) == 1 and all(is_doc(par + "/" + x) for x in rest): par = None
                elif top:									# the archive has no folder of its own: it gets one, with the archive's name
                    new = work + "/named/" + safe(re.sub(r"\.\w{1,6}$", "", os.path.basename(path if par == out else par))); new = new[:-9] if new.endswith(" contents") else new
                    os.makedirs(work + "/named", exist_ok=True); os.rename(par, new)
                    for x in good + bad: x.app = new + x.app[len(par):] if x.app.startswith(par + "/") else x.app
                    par = new
            else: par = None
            if par:
                for x in os.listdir(par):
                    if x.rstrip("\r") in JUNK: shutil.rmtree(par + "/" + x, ignore_errors=True) if os.path.isdir(par + "/" + x) and not os.path.islink(par + "/" + x) else os.unlink(par + "/" + x)
            res["stage"] = par or best.app; res["skip"] = [x.app for x in bad if par and x.app.startswith(par + "/")]
            res["type"] = [x.app for x in good if getattr(x, "fix_type", 0)]; res["bytes"] = size_of(res["stage"]) - sum(size_of(x) for x in res["skip"])
        if good: res["same"] = same([x.app for x in good])
    except Stop as x: res["reason"] = str(x); res["checks"] = res["checks"] or [dict(title="Open it", ok=False, detail=str(x))]
    return res


def stage(dest, items):
    """put the apps that passed below DEST, where they go on the new system"""
    A = dest + "/Applications"; mark = dest + "/.tenlives-apps.json"; os.makedirs(A, exist_ok=True)
    for n in sorted(json.load(open(mark)) if os.path.exists(mark) else [], key=len, reverse=True):		# what an earlier run put there
        p = os.path.normpath(dest + "/" + n)
        if not p.startswith(os.path.normpath(dest) + "/") or not os.path.lexists(p): continue
        if n.endswith("/"):
            try: os.rmdir(p)								# a folder it made for a package's files: only when nothing else is in it
            except OSError: pass
        elif os.path.isdir(p) and not os.path.islink(p): shutil.rmtree(p)
        else: os.unlink(p)
    os.makedirs(A, exist_ok=True); done = []
    def note(n): done.append(n); json.dump(done, open(mark, "w"))
    def copy(src, to):
        if subprocess.run(["/usr/bin/ditto", "--rsrc", src, to], stdin=subprocess.DEVNULL).returncode: raise SystemExit("could not copy " + os.path.basename(src))
        for d, ds, fs in os.walk(to):							# archives often lose the "may be started" mark
            for f in fs:
                p = os.path.join(d, f)
                if not os.path.islink(p) and os.path.basename(d) in ("MacOS", "MacOSClassic"): os.chmod(p, 0o755)
    def free(folder, n):
        n = n[:-9] if n.endswith(" contents") else n; base, k = n, 2; stem, ext = os.path.splitext(base) if base.endswith((".app", ".pkg")) else (base, "")
        while os.path.lexists(folder + "/" + n): n = f"{stem} {k}{ext}"; k += 1
        return n
    for it in items:
        print(json.dumps({"now": "Adding " + it.get("name", "")}), flush=True)
        if it.get("root"):
            for d, ds, fs in os.walk(it["root"]):
                rel = os.path.relpath(d, it["root"]); rel = "" if rel == "." else rel + "/"
                for x in list(ds):
                    if x.endswith((".app", ".framework", ".bundle", ".plugin")) and not os.path.lexists(dest + "/" + rel + x): note(rel + x); copy(d + "/" + x, dest + "/" + rel + x); ds.remove(x)
                    elif os.path.islink(d + "/" + x): fs.append(x); ds.remove(x)
                    elif not os.path.isdir(dest + "/" + rel + x): os.makedirs(dest + "/" + rel + x); note(rel + x + "/")
                for x in fs:
                    if not os.path.lexists(dest + "/" + rel + x): note(rel + x); copy(d + "/" + x, dest + "/" + rel + x) if not os.path.islink(d + "/" + x) else os.symlink(os.readlink(d + "/" + x), dest + "/" + rel + x)
        elif it.get("pkgs"):
            if not os.path.isdir(A + "/Installers"): os.makedirs(A + "/Installers"); note("Applications/Installers/")
            for x in it["pkgs"]: n = free(A + "/Installers", os.path.basename(x)); note("Applications/Installers/" + n); copy(x, A + "/Installers/" + n)
        else:
            src = it["stage"]; n = free(A, os.path.basename(src)); note("Applications/" + n); copy(src, A + "/" + n)
            for x in it.get("skip", []):
                p = A + "/" + n + x[len(src):]; shutil.rmtree(p) if os.path.isdir(p) else os.path.exists(p) and os.unlink(p)
            for x in it.get("type", []): setx(A + "/" + n + x[len(src):], "com.apple.FinderInfo", b"APPL????" + bytes(24))
    print(json.dumps({"staged": done}))


def main():
    global LIMIT, SPLIT
    a = sys.argv[1:]
    if a[:1] == ["--units"]: return print(json.dumps({"units": all_units(os.path.abspath(a[1]))}))
    if a[:1] == ["--stage"]: return stage(a[1], json.load(open(a[2])))
    if len(a) < 2: raise SystemExit(__doc__)
    SPLIT = "--split" in a
    if "--limit" in a: LIMIT = max(1 << 28, int(a[a.index("--limit") + 1]))
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))			# "finally" still ejects images
    os.makedirs(a[1], exist_ok=True); LIMIT = max(1 << 28, min(LIMIT, shutil.disk_usage(a[1]).free - (2 << 30)))	# never fills this Mac's own disk
    try: res = verify(a[0], os.path.abspath(a[1]))
    except (OSError, ValueError, struct.error, IndexError, subprocess.SubprocessError, UnicodeError) as x: res = dict(ok=False, name=os.path.basename(a[0]), version="", checks=[dict(title="Open it", ok=False, detail="It can't be read")], reason="It can't be read", notes=[f"{type(x).__name__}: {x}"], stage=None, bytes=0, apps=0)
    print(json.dumps(res if "units" in res else {"result": res}), flush=True)


if __name__ == "__main__": main()
