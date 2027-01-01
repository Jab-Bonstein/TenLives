#!/usr/bin/env python3
"""Packs everything a TenLives 1.0 system has on top of Apple's packages into one archive for tlinstall (cheetah/release/tlinstall.c), with a
list of every file the finished system must have, Apple's own included, so that the installer can check itself.

usage: python3 -B cheetah/release/stage_system.py [--dev] [--plan] [--no-film] [--jobs N]
  --dev    adds the remote control (cheetahd) and its key: our own test Macs only, NEVER a release
  --plan   makes the list and the audit, packs nothing
  --no-film  the sharper welcome film is not wanted, or could not be made: Apple's plays, by QuickTime
Out: build/cheetah/system/{system.tlz, list.tsv, report.json}.  Sources, all on this Mac:
  programs    build/install.pairs (build file -> installed path, 644 programs) + the few with their own builder
  scripts     cheetah/release/textpatches.py, applied to the disc's files (sysroot/cheetah-10.0.3-full)
  own parts   WebBridge, menus, Wi-Fi, clock, updates, fonts of this Mac, Lion's menu art (downloaded here)
  repairs     files Apple's Installer leaves empty (hard links), data files Setup Assistant only finds next to itself
iTunes is not part of it: it was never on the 10.0.3 disc."""
import collections, concurrent.futures as cf, contextlib, ctypes, hashlib, io, json, os, plistlib, shutil, struct, subprocess, sys, time, zlib
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT); sys.path.insert(0, ROOT + "/cheetah/release")
import textpatches, libs_id
DEV, PLAN = "--dev" in sys.argv, "--plan" in sys.argv
JOBS = int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 5
B = "build/cheetah"; FULL = "sysroot/cheetah-10.0.3-full"; OUT = B + "/system"; shutil.rmtree(OUT + "/parts", ignore_errors=True)		# (what an earlier TenLives left half packed)
KERNEL = B + "/mach_kernel.power103"			# pinned by name, not "whatever was built last" (89 without our test recorder; 93: asks a base station more than once; 97: Retina, keyboards of 2015, says so when the start disk is missing)
CARBON = "/System/Library/Frameworks/Carbon.framework/Versions/A/Support/"
items = {}		# path -> dict(type, mode, uid, gid, flags, src | data | link)
warn = []

# ---------------------------------------------------------------- Apple's lists: every installed file with owner and permissions
BOMS = ["AdditionalPrinterDrivers", "Min", "BSD", "Essentials"]		# Min = the base system, copied from the disc itself; the last one counts
bom = {}
def readbom(name):
    p = f"build/bom-perms/{name}.bom"
    r = subprocess.run(["lsbom", "-p", "fmugscl", p], capture_output=True).stdout.decode("utf8", "surrogateescape")
    for l in r.split("\n"):
        q = l.split("\t")
        if len(q) >= 4 and q[0].startswith("./"): yield q[0][1:], int(q[1], 8), int(q[2]), int(q[3]), q[4] if len(q) > 4 else "", q[5] if len(q) > 5 else "", q[6] if len(q) > 6 else ""
for n in BOMS:
    for path, m, u, g, size, ck, link in readbom(n): bom[path] = (m, u, g, size, ck, link, n)
NOPERM = ("/Applications/System Preferences.app", "/Applications/Utilities/Print Center.app")
def perms(path, mode, uid=0, gid=0):		# owner and permissions after Apple's setPerms: /Applications and /Library belong to the admin group
    if path in bom: m, uid, gid = bom[path][:3]; mode = m & 0o7777
    if path.startswith(("/Applications/", "/Library/")) and not path.startswith(("/Library/TenLives/",) + NOPERM) and gid == 0 and not mode & 0o6000: uid, gid, mode = 0, 80, mode | 0o020	# (setuid programs stay root:wheel)
    return mode, uid, gid

def add(path, src=None, data=None, mode=0o755, flags="-", exact=False):
    if src is not None and not os.path.isfile(src): warn.append(f"missing: {src} -> {path}"); return
    m, u, g = (mode, 0, 0) if exact else perms(path, mode)
    items[path] = dict(type="f", mode=m, uid=u, gid=g, flags=flags, src=src, data=data)
def own(path, src, mode=0o755, **k): add(path, src, mode=mode, exact=True, **k)
def text(path, body, mode=0o755, **k): add(path, data=body.encode() if isinstance(body, str) else body, mode=mode, exact=True, **k)

# ---------------------------------------------------------------- translated programs
CDONLY = ("/System/Installation/", "/Applications/Utilities/Password Reset.app/")		# on the disc only, Apple does not install them
KOTOERI = ("/System/Library/Components/Kotoeri.component", "/System/Library/Components/KotoeriUIServer.app")	# Japanese input: off since Dec 1 (crashed the login)
for l in open("build/install.pairs"):
    s, d = l.rstrip("\n").split("\t")
    if not d.startswith(CDONLY + KOTOERI): add(d, s)
# the versions that ran on the real Macs, where a later build has never been started there (init, mach_init, ATSServer: Dec 23)
for t in ("bin/sudo", "sbin/visudo"): add("/usr/" + t, f"{B}/recomp-rc/progs/usr__{t.replace('/', '__')}/i386/{t.split('/')[1]}")
LIBS = B + "/shared/libs.img"
def tested(old, new): return libs_id.tested(f"{B}/{old}", f"{B}/{new}", LIBS)		# (only the developers' Mac has the older ones)
for n in ("init", "mach_init"): add("/sbin/" + n, tested("backup-dec22/recomp/" + n, "recomp/i386/" + n))
nprog = len(items)
for d, s in (("/System/Library/Frameworks/ApplicationServices.framework/Versions/A/Frameworks/ATS.framework/Versions/A/Support/ATSServer", tested("backup-dec22c/recomp/ATSServer", "recomp/i386/ATSServer")),
             (CARBON + "LaunchCFMApp", B + "/cfmlaunch/LaunchCFMApp"), (CARBON + "LaunchCFMApp.ie", B + "/cfm/i386/LaunchCFMApp"),
             ("/usr/libexec/ppcx-launch", B + "/recomp-rc/progs/usr__libexec__ppcx-launch/i386/ppcx-launch")): add(d, s, exact=True)
for n in ("apps", "media"): items[CARBON + "LaunchCFMApp." + n] = dict(type="l", mode=0o755, uid=0, gid=0, flags="-", link="LaunchCFMApp.ie")
add("/System/Library/CheetahX86/libs.img", B + "/shared/libs.img", mode=0o644, exact=True)
# native replacements of programs that read kernel memory or stop the Mac
own("/sbin/fasthalt", B + "/native/haltreboot"); own("/sbin/dmesg", B + "/remote/dmesg"); own("/usr/sbin/netstat", B + "/remote/netstat")

# ---------------------------------------------------------------- changed scripts, and the two edited files
for p in textpatches.EDITS: add(p, data=textpatches.patched(p, open(FULL + p, "rb").read()))
for e in json.load(open("cheetah/release/file_edits.json")): add(e["path"], data=textpatches.edited(e["path"], open(FULL + e["path"], "rb").read()), mode=0o644)

# ---------------------------------------------------------------- the first start: welcome film and sound made on this Mac (cheetah/setup/make_film.py), pages
FILM = B + "/setup/film/"; SAR = "/System/Library/PrivateFrameworks/SetupAssistant.framework/Versions/A/Resources/"; SAA = "/Applications/Utilities/SetupAssistant.app/Contents/"
for l in ("English", "Dutch", "French", "German", "Italian", "Japanese", "Spanish"):
    # the English film is the whole one, played from Resources/ in every language; the others only hold the pictures that differ (tlfilm.c, rt_setup.inc)
    if "--no-film" in sys.argv: continue
    if os.path.isfile(FILM + l + ".film"): own(SAR + ("" if l == "English" else l + ".lproj/") + "intro.film", FILM + l + ".film", mode=0o644)
    else: warn.append("no sharper welcome film for " + l + " (Apple's plays)")
if os.path.isfile(FILM + "intro-sound.aiff") and "--no-film" not in sys.argv: add(SAA + "Resources/intro-sound.aiff", FILM + "intro-sound.aiff", mode=0o644)
s = open(FULL + SAA + "Info.plist").read()		# our Wi-Fi page is for everybody: no questions about modems, providers, local networks and iTools
for x in ("WantInternetSection", "NoInternetSection", "ISPSection", "LANSection", "iToolsSection"):
    q = "\t\t<string>" + x + "</string>\n"; assert s.count(q) == 1, x; s = s.replace(q, "")
add(SAA + "Info.plist", data=s.encode(), mode=0o644)
text("/private/var/root/Library/Preferences/.GlobalPreferences.plist", '<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE plist SYSTEM "file://localhost/System/Library/DTDs/PropertyList.dtd">\n<plist version="0.9">\n<dict>\n\t<key>AppleHighlightColor</key>\n\t<string>0.709800 0.835300 1.000000</string>\n</dict>\n</plist>\n', 0o644, flags="k")	# blue rows in Setup Assistant's lists

# ---------------------------------------------------------------- repairs
SA = "/System/Library/PrivateFrameworks/"
for dst, src in json.load(open("cheetah/release/copies.json")).items(): add(dst, FULL + src, mode=0o644)
# hard links inside a package come out empty from Apple's pax on this kernel: the contents go in as separate files
for p, (m, u, g, size, ck, link, pk) in bom.items():
    if m >> 12 == 8 and p not in items and os.path.isfile(FULL + p) and os.stat(FULL + p, follow_symlinks=False).st_nlink > 1: add(p, FULL + p)
for p in json.load(open("cheetah/release/emptied.json")):
    if p not in items: add(p, FULL + p, mode=0o644)

add("/Applications/Utilities/Installer.app/Contents/Resources/Splash.bundle/Contents/MacOS/Splash", FULL + "/Applications/Utilities/Installer.app/Contents/Resources/Splash.bundle/Contents/MacOS/Splash", mode=0o444)	# the installer volume has a changed one

# resource forks and Finder information: Apple's packages carry them as "._" files; extras/ (below) as ordinary Mac files
def double(path, blob, src=None):
    n = struct.unpack(">H", blob[24:26])[0]; rl = sum(l for i, o, l in (struct.unpack(">III", blob[26 + 12 * k:38 + 12 * k]) for k in range(n)) if i == 2)
    items[path + "\0ad"] = dict(type="a", mode=0, uid=0, gid=0, flags="-", data=None if src else blob, src=src, link=str(rl))
for d, _, fs in os.walk(OUT + "/ad"):		# (they stay on the disk: 40 MB in all)
    for f in fs:
        with open(os.path.join(d, f), "rb") as o: double(os.path.join(d, f)[len(OUT) + 3:].replace("/AD_", "/"), o.read(4096), os.path.join(d, f))
def finder_info(p):
    """the 32 bytes of Finder information of a file (type, creator, ...), asked for directly: /usr/bin/xattr is a Python script on Big Sur, half a second for every file"""
    b = ctypes.create_string_buffer(32); f = ctypes.CDLL(None).getxattr; f.restype = ctypes.c_ssize_t; f.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_int]
    return b.raw if f(os.fsencode(p), b"com.apple.FinderInfo", b, 32, 0, 0) == 32 else bytes(32)
# more programs: everything in build/cheetah/extras goes to the same place on the new system (Applications/..., as on a Mac OS X disk)
EX = B + "/extras"; EXP = tuple()
for d, ds, fs in os.walk(EX):
    for f in fs + [x for x in ds if os.path.islink(os.path.join(d, x))]:
        s = os.path.join(d, f); p = s[len(EX):]
        if f in (".DS_Store", "README", ".tenlives-apps.json") or f.startswith("._"): continue
        EXP += (p,)
        if os.path.islink(s): items[p] = dict(type="l", mode=0o755, uid=0, gid=80, flags="-", link=os.readlink(s)); continue
        add(p, s, mode=0o775 if os.access(s, os.X_OK) else 0o664, exact=True); items[p]["gid"] = 80
        r = open(s + "/..namedfork/rsrc", "rb").read() if os.path.exists(s + "/..namedfork/rsrc") else b""
        fi = finder_info(s)
        if r or any(fi): double(p, struct.pack(">II16xH", 0x00051607, 0x00020000, 2) + struct.pack(">IIIIII", 9, 50, 32, 2, 82, len(r)) + fi[:32] + r)

# those programs already translated on this Mac (build_release.py, do_apps): what the new system would make itself at the first start of each
PTX = B + "/apps-ptx"
if EXP and os.path.isdir(PTX) and os.listdir(PTX):
    for f in sorted(os.listdir(PTX)): own("/private/var/tmp/ppcx/" + f, PTX + "/" + f, mode=0o644); EXP += ("/private/var/tmp/ppcx/" + f,)

# ---------------------------------------------------------------- TenLives' own parts
own("/mach_kernel", KERNEL, mode=0o644); own("/Library/TenLives/Current/mach_kernel", KERNEL, mode=0o644)
for d, s in {"webbridge": "build/webbridge/cheetah/webbridge", "webtext": "build/webbridge/cheetah/webtext", "tenlives-dnsfirst": "webbridge/tenlives-dnsfirst",
             "tenlives-fatput": B + "/remote/fatput", "tenlives-loginwatch": B + "/loginwatch/tenlives-loginwatch", "tenlives-keep": "cheetah/loginwatch/tenlives-keep",
             "tenlives-hudart": B + "/hudart/tenlives-hudart", "tenlives-swap": B + "/remote/swapfiles", "tenlives-nidb": "cheetah/startupitems/tenlives-nidb", "tenlives-home": "cheetah/startupitems/tenlives-home", "tenlives-menus": B + "/menus/tenlives-menus",
             "tenlives-translate": B + "/translate/tenlives-translate", "tenlives-film": B + "/setup/tlfilm"}.items(): own("/usr/libexec/" + d, s)
own("/usr/bin/wifijoin", B + "/remote/wifijoin", mode=0o4755); own("/usr/sbin/nettime", B + "/remote/nettime"); own("/usr/sbin/wifipower", B + "/remote/wifipower")
SI = "/Library/StartupItems/"
for n, d, f in (("NetTime", "cheetah/nettime", "NetTime"), ("LoginWatch", "cheetah/loginwatch", "LoginWatch"), ("AirPort", "cheetah/airport", "AirPort")):
    own(SI + n + "/" + f, f"{d}/{f}"); own(SI + n + "/StartupParameters.plist", d + "/StartupParameters.plist", mode=0o644)
for n in ("WebBridge", "TenLivesUpdate"):
    text(SI + f"{n}/{n}", open(f"cheetah/startupitems/{n}/{n}").read()); text(SI + n + "/StartupParameters.plist", open(f"cheetah/startupitems/{n}/StartupParameters.plist").read(), 0o644)
TL = "/Library/TenLives/"
text(TL + "version", os.environ.get("TENLIVES_VERSION", "1.1.2") + "\n", 0o644); text(TL + "menus.conf", "battery=percent\n", 0o644, flags="k")
if os.path.isfile("build/lionart/HUDArt.bin"): own(TL + "HUDArt.bin", "build/lionart/HUDArt.bin", mode=0o644)
else: warn.append("no Lion menu art (TenLives' own icons are used)")
if os.path.isfile("build/macfonts/index"):
    for f in sorted(os.listdir("build/macfonts")): own(TL + "Fonts/" + f, "build/macfonts/" + f, mode=0o644)
else: warn.append("no fonts from this Mac")
# Internet Explorer trusts this Mac's own WebBridge authority from the first launch: keys and list made on the building Mac
RS = "/Applications/Internet Explorer/Internet Explorer.app/Contents/Frameworks/MS Internet Library.cfm/Contents/Resources/MS Internet Library.rsrc"
kd = B + "/webbridge-keys"; os.makedirs(kd, exist_ok=True); os.chmod(kd, 0o700); os.makedirs(B + "/ie", exist_ok=True)
r1 = subprocess.run([next(x for x in ("build/webbridge/host/webbridge", "prebuilt/host/webbridge") if os.path.isfile(x)), "--ca-cert", kd, kd + "/ca.der"], capture_output=True)
r2 = subprocess.run([sys.executable, "-I", "tools/iecerts/ie_add_ca.py", FULL + RS, kd + "/ca.der", B + "/ie/MS Internet Library.rsrc"], capture_output=True)
if r1.returncode or r2.returncode: warn.append("Internet Explorer would show certificate errors: the authority could not be added")
else:
    add(RS, B + "/ie/MS Internet Library.rsrc", mode=0o644)
    own(TL + "webbridge-ca.key", kd + "/webbridge-ca.key", mode=0o600); own(TL + "webbridge-site.key", kd + "/webbridge-site.key", mode=0o600)
# the first network settings: every port listed, address from the router (Setup Assistant and the Network pane change it later)
def service(name, dev, port, hw): return {"AirPort": {"PowerEnabled": 1}, "AppleTalk": {"__INACTIVE__": 1}, "DNS": {}, "Interface": {"DeviceName": dev, "Hardware": hw, "PortName": port, "Type": "Ethernet"},
                                          "IPv4": {"ConfigMethod": "DHCP"}, "Proxies": {}, "UserDefinedName": name} if hw == "AirPort" else \
                                         {"AppleTalk": {"__INACTIVE__": 1}, "DNS": {}, "Interface": {"DeviceName": dev, "Hardware": hw, "PortName": port, "Type": "Ethernet"}, "IPv4": {"ConfigMethod": "DHCP"}, "Proxies": {}, "UserDefinedName": name}
net = {"CurrentSet": "/Sets/0", "NetworkServices": {"0": service("Built-in Ethernet", "en0", "Built-in Ethernet", "Ethernet"), "1": service("AirPort", "en1", "AirPort", "AirPort")},
       "Sets": {"0": {"Network": {"Global": {"IPv4": {"PPPOverridePrimary": 0, "ServiceOrder": ["0", "1"]}, "NetInfo": {}},
                                  "Service": {k: {"__LINK__": "/NetworkServices/" + k} for k in ("0", "1")}}, "UserDefinedName": "Automatic"}},
       "System": {"System": {"ComputerName": "Mac OS X", "ComputerNameEncoding": 0}}}
text("/private/var/db/SystemConfiguration/preferences.xml", plistlib.dumps(net), 0o644, flags="k")
dev = set(items)
if DEV:
    own("/usr/sbin/cheetahd", B + "/remote/cheetahd"); own("/usr/sbin/cheetahd-start", "cheetah/remote/startup/cheetahd-start")
    own("/usr/sbin/crashnet", B + "/remote/crashnet"); own("/usr/sbin/unpk", B + "/remote/unpk"); own("/usr/sbin/cks", B + "/remote/cks"); own("/usr/sbin/fbshot", B + "/remote/fbshot")
    text("/private/etc/cheetahd.conf", "key %s\naddr en0 10.77.0.2\n" % open(os.path.expanduser("~/.cheetahd.key")).read().strip(), 0o600)
    for f, m in (("cheetahd", 0o755), ("StartupParameters.plist", 0o644)): own(SI + "cheetahd/" + f, "cheetah/remote/startup/" + f, mode=m)

dev = set(items) - dev if DEV else set()

# ---------------------------------------------------------------- the list
L = []		# (line without data, bytes source or None)
def line(t, mode, uid, gid, size, crc, mtime, flags, path, link=""): return "\t".join([t, f"{mode:o}", str(uid), str(gid), str(size), f"{crc:x}", str(mtime), flags, path] + ([link] if link else []))
def body(i): return i["data"] if i.get("data") is not None else open(i["src"], "rb").read()
OFF = ["/System/Library/StartupItems/JavaCleanup/JavaCleanup", "/System/Library/StartupItems/JavaCleanup/StartupParameters.plist", "/Library/Desktop Pictures/Aqua Blue.jpg"]
OFF += [p for p, v in bom.items() if p.startswith(tuple(k + "/" for k in KOTOERI)) and v[0] >> 12 != 4]
OFFDIR = sorted((p for p, v in bom.items() if v[0] >> 12 == 4 and (p in KOTOERI or p.startswith(tuple(k + "/" for k in KOTOERI)) or p == "/System/Library/StartupItems/JavaCleanup")), reverse=True)
for p in OFF: L.append((line("x", 0, 0, 0, 0, 0, 0, "-", p), None)); items.pop(p, None)
dirs = {}
for p in list(items):
    d = os.path.dirname(p)
    while len(d) > 1 and d not in dirs:
        if d not in bom and not os.path.isdir(FULL + d) or d.startswith(("/Library/TenLives", "/Library/StartupItems")): dirs[d] = (0o755, 0, 0)
        d = os.path.dirname(d)
dirs["/Library/TenLives"] = (0o755, 0, 0)
if "/private/var/tmp/ppcx" in dirs: dirs["/private/var/tmp/ppcx"] = (0o777, 0, 0)		# every user's programs are kept there
for d in sorted(dirs): L.append((line("d", *dirs[d], 0, 0, 0, "-", d), None))
for p, i in sorted(items.items()):
    if i["type"] == "l": L.append((line("l", i["mode"], i["uid"], i["gid"], 0, 0, 0, i["flags"], p, i["link"]), None))
# contents: similar files next to each other, so that the packer finds the repeats (it remembers the last 2 MB)
def own_part(p): return "/Fonts/" not in p and (p == "/mach_kernel" or p.startswith(("/Library/TenLives/", "/Library/StartupItems/", "/usr/libexec/webbridge", "/usr/libexec/webtext", "/usr/libexec/tenlives", "/private/")) or items[p].get("data") is not None)
def stored(p): return "/Fonts/" in p or p.endswith(".film")		# hardly smaller when packed, and half of the packing's time: as they are
def key(p):
    i = items[p]; n = len(i["data"]) if i.get("data") is not None else os.path.getsize(i["src"])
    if i["type"] == "a": return (9, 0, p)		# after every file they belong to
    if p in dev: return (8, 0, p)
    if p.startswith(EXP): return (7, 0, p)
    if own_part(p): return (6, n, p)			# what changes often: in parts of its own, the others need no packing again
    if stored(p): return (5, 0, p)
    return (0 if n < 100_000 else 2 if n > 100_000_000 else 1, n, p)
files = sorted((p for p, i in items.items() if i["type"] in "fa"), key=key)
libs_id.check([items[p].get("src") for p in files if items[p].get("src") != LIBS], LIBS)
blocks = [[]]; size = 0; info = {}
for p in files:
    i = items[p]; n = len(i["data"]) if i.get("data") is not None else os.path.getsize(i["src"])
    if blocks[-1] and (size + n > (1_000_000_000 if stored(p) and stored(blocks[-1][-1]) else 32_000_000) or key(p)[0] >= 5 and key(p)[0] != key(blocks[-1][-1])[0]): blocks.append([]); size = 0
    blocks[-1].append(p); size += n
def pieces(i):			# never a whole file at once: the build has to do with 512 MB of memory
    if i.get("data") is not None: yield i["data"]; return
    with open(i["src"], "rb", buffering=0) as f:
        while True:
            b = f.read(1 << 20)
            if not b: return
            yield b
HERE = len(L)			# the files' own lines go in here: their checksums are known when they have been packed
# Apple's own files: checked after the installation
CHANGES = ("/private/var/", "/System/Library/CoreServices/BaseSystem.bom", "/private/etc/hostconfig", "/private/etc/master.passwd", "/Library/Preferences/", "/System/Library/Caches/", "/Library/Caches/", "/dev/", "/System/Library/CoreServices/Classic Startup.app")
v = 0; nolocal = []
def apple(p):
    m, u, g, size, ck, link, pk = bom[p]; f = FULL + p; n = os.path.basename(p)
    if p in items or p in OFF or n.startswith("._") or p.startswith(CHANGES) or p in OFFDIR: return None
    fl = "P" if pk == "AdditionalPrinterDrivers" else "-"
    if m >> 12 == 4: return line("d", m & 0o7777, u, g, 0, 0, 0, "kP" if fl == "P" else "k", p)		# exists, permissions left alone
    if m >> 12 == 10: return line("l", 0o755, u, g, 0, 0, 0, "kP" if fl == "P" else "k", p, link or (os.readlink(f) if os.path.islink(f) else "?"))
    if m >> 12 != 8 or not size or not ck: return p, size
    m, u, g = perms(p, 0); return line("v", m, u, g, int(size), int(ck), 0, fl.replace("-", "k") if p.endswith("/libhotspot.dylib") else fl, p)		# (that one: Apple's list and package disagree)
for r in map(apple, sorted(bom)):
    if isinstance(r, str):
        if "\t?" in r: nolocal.append(r); continue
        L.append((r, None)); v += 1
    elif r: nolocal.append(r)
L.append((line("d", 0o755, 0, 0, 0, 0, 0, "-", "/usr/local"), None)); L.append((line("d", 0o755, 0, 0, 0, 0, 0, "-", "/cheetah"), None))		# the loader's files (bootfiles.sh); hidden below
for n in ("bin", "cores", "dev", "etc", "mach", "mach_kernel", "private", "sbin", "tmp", "usr", "var", "Network", "Volumes", "cheetah", "Desktop DB", "Desktop DF"): L.append((line("i", 0, 0, 0, 0, 0, 0, "-", "/" + n), None))
for d in OFFDIR: L.append((line("r", 0, 0, 0, 0, 0, 0, "-", d), None))
assert len(blocks) < 255		# (tlinstall.c)
FILMS = "/SetupAssistant.framework/Versions/A/Resources/intro.film"
if not any(p.endswith(FILMS) for p in files) and "--no-film" not in sys.argv: sys.exit("the welcome film is missing: cheetah/setup/make_film.py")	# only a note in Setup otherwise: the picture stood still (Dec 24)
sizes = {p: len(items[p]["data"]) if items[p].get("data") is not None else os.path.getsize(items[p]["src"]) for p in files}; total = sum(sizes.values())
print(f"{len(files)} files to install ({nprog} translated programs), {total / 1e9:.2f} GB; {v} of Apple's files, folders and links checked afterwards ({len(nolocal)} without a local copy); {len(blocks)} parts{'; WITH REMOTE CONTROL (test build)' if DEV else ''}")
for w in warn: print("  warning:", w)
if any(w.startswith("missing") for w in warn): sys.exit(1)
if PLAN: sys.exit(0)

# ---------------------------------------------------------------- packing. Every file is read once, checked, packed and written in one go. LZ4 (macOS has it built in) needs a fortieth of LZMA's work:
# an old Intel Mac with two cores was busy for minutes with that (Dec 27), and the disk is written faster than those 200 MB less were worth
CHUNK = 1 << 20; LZ4 = 0x101
LIB = ctypes.CDLL("/usr/lib/libcompression.dylib"); LIB.compression_encode_buffer.restype = ctypes.c_size_t
LIB.compression_encode_buffer.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int]
def squeeze(b):
    """one piece: its packed length in front, with the top bit when it is as it was"""
    o = ctypes.create_string_buffer(len(b)); n = LIB.compression_encode_buffer(o, len(b), b, len(b), None, LZ4) if len(b) > 64 else 0
    return struct.pack("<I", n) + o.raw[:n] if 0 < n < len(b) else struct.pack("<I", len(b) | 1 << 31) + b
def chunks(ps, whole):
    """the files of a part one after the other, in pieces of 1 MB; the last piece is what is left"""
    rest = bytearray()
    for p in ps:
        n = 0; h = hashlib.sha1(); c = 0; i = items[p]
        for b in pieces(i):
            n += len(b); c = zlib.crc32(b, c); h.update(b)
            if whole: yield b; continue
            rest += b
            while len(rest) >= CHUNK: yield bytes(rest[:CHUNK]); del rest[:CHUNK]
        if n != sizes[p]: raise SystemExit(p + " changed while it was packed")
        info[p] = (n, c, h.hexdigest(), int(os.path.getmtime(i["src"])) if i.get("src") and i["type"] != "a" else 989_000_000)
    if rest: yield bytes(rest)
done = [0, 0]; spent = {"reading": 0.0, "packing": 0.0, "writing": 0.0}
@contextlib.contextmanager
def timed(what):
    t = time.monotonic()
    try: yield
    finally: spent[what] += time.monotonic() - t
def told(n):
    done[0] += n
    if done[0] - done[1] >= total / 400 or done[0] >= total: done[1] = done[0]; print(f"@pack {done[0]} {total}", flush=True)
def write(o, source, whole, ex):
    """one part into the archive: (where, how long, how long unpacked)"""
    at = o.tell(); un = 0; line = collections.deque(); t0 = time.monotonic(); before = dict(spent)
    def out():
        f, n = line.popleft()
        with timed("packing"): b = f.result()
        with timed("writing"): o.write(b)
        told(n)
    while True:
        with timed("reading"): b = next(source, None)
        if b is None: break
        un += len(b)
        if whole:
            with timed("writing"): o.write(b)
            told(len(b)); continue
        line.append((ex.submit(squeeze, b), len(b)))
        while len(line) > 2 * JOBS: out()
    while line: out()
    print(f"  {un / 1e6:.1f} MB in {time.monotonic() - t0:.1f} s (" + ", ".join(f"{k} {spent[k] - before[k]:.1f}" for k in spent) + ")", flush=True)		# for the log: what was slow, when it was
    if not whole and o.tell() - at == un: o.write(bytes(4))		# (the same length means: not packed)
    return at, o.tell() - at, un
print(f"@pack 0 {total}", flush=True); n = len(blocks) + 1; table = [None] * n
with open(OUT + "/system.tlz.tmp", "wb", buffering=0) as raw, io.BufferedWriter(raw, 4 << 20) as o, cf.ThreadPoolExecutor(JOBS) as ex:
    o.write(bytes(16 + 16 * n))
    for k, ps in enumerate(blocks): table[k + 1] = write(o, chunks(ps, stored(ps[0])), stored(ps[0]), ex)
    L[HERE:HERE] = [(line(items[p]["type"], items[p]["mode"], items[p]["uid"], items[p]["gid"], info[p][0], info[p][1], info[p][3] if items[p]["type"] == "f" else 0, items[p]["flags"], p.split("\0")[0], items[p].get("link") or ""), p) for p in files]
    assert not any("\n" in l for l, _ in L); listing = ("\n".join(l for l, _ in L) + "\n").encode("utf8", "surrogateescape"); open(OUT + "/list.tsv", "wb").write(listing)
    total = done[0] + len(listing); table[0] = write(o, (listing[i:i + CHUNK] for i in range(0, len(listing), CHUNK)), False, ex)
    o.seek(0); o.write(b"TLZ2" + struct.pack("<III", 1, n, 0) + b"".join(struct.pack("<IIII", a & 0xffffffff, a >> 32, sz, us) for a, sz, us in table))
rep = {"programs": nprog, "files": len(files), "bytes": sum(sizes.values()), "apple_checked": v, "apple_not_checkable": [x if isinstance(x, str) else list(x) for x in nolocal], "blocks": len(blocks), "dev": DEV, "warnings": warn,
       "sha1": {p: info[p][2] for p in files}, "modes": {p: [items[p]["mode"], items[p]["uid"], items[p]["gid"]] for p in files}}
with open(OUT + "/report.json", "w") as f: json.dump(rep, f, indent=0)
os.rename(OUT + "/system.tlz.tmp", OUT + "/system.tlz")
print(f"packed: {OUT}/system.tlz, {os.path.getsize(OUT + '/system.tlz') / 1e6:.0f} MB")
