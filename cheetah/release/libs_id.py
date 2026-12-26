"""Do these programs go with this libs.img? Each one remembers the ids of the shared file it was linked for and stops at launch with any other
(runtime/i386/rt_host_i386.c). For init that means a Mac that does not start, so it is looked at before anything is packed (Dec 25)."""
import mmap, os, re
PROG = 0x3000; HEX = re.compile(rb"[0-9a-f]{40}").fullmatch
MARK = b"is a different build than this program"


def ids(libs):
    h = open(libs, "rb").read(104); return h[8:48], h[64:104]


def fits(path, libs):
    lib, guest = ids(libs)
    if os.path.getsize(path) < 4096: return True
    with open(path, "rb") as f:			# those of tools/recomp/native have both ids at a fixed place (link.c, struct rt_prog)
        f.seek(PROG); h = f.read(172)
        if len(h) == 172 and h[:4] != bytes(4) and HEX(h[84:124]) and h[124:128] == bytes(4) and HEX(h[128:168]): return (h[84:124], h[128:168]) == (lib, guest)
    with open(path, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
        if m[:4] != b"\xce\xfa\xed\xfe" or m.find(MARK) < 0: return True		# not one of ours
        if m.find(lib) < 0: return False
        return m.find(b"cannot map 0x%08x from ") < 0 or m.find(guest) >= 0		# (older ones do not know the second part)


def tested(old, new, libs):
    """the version that ran on the real Macs, if it is there and goes with this libs.img; else the one of this build"""
    return old if os.path.isfile(old) and fits(old, libs) else new


def check(paths, libs):
    from concurrent.futures import ThreadPoolExecutor
    paths = sorted({p for p in paths if p and os.path.isfile(p)})
    with ThreadPoolExecutor(8) as ex: bad = [p for p, ok in zip(paths, ex.map(lambda p: fits(p, libs), paths)) if not ok]
    if bad: raise SystemExit(f"{len(bad)} programs were made for another libs.img and would not start: " + ", ".join(bad[:5]))
    return len(paths)
