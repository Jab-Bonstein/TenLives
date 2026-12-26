#!/usr/bin/env python3
"""Read-only classic HFS ('BD') reader for old Mac CD images (modern macOS cannot mount HFS standard).

  hfsread.py IMAGE ls [PREFIX]              every file/folder: kind, type/creator, data+rsrc size, path
  hfsread.py IMAGE get PATH OUTDIR          extract a file or a whole folder tree into OUTDIR
Finds the Apple_HFS partition in an Apple partition map (or a bare HFS volume). Extracted files keep their
resource fork (xattr com.apple.ResourceFork) and Finder info (com.apple.FinderInfo). Never writes the image."""
import os, struct, sys

ROOT_ID = 2


class HFS:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.base = self._find_volume()
        mdb = self.rd(self.base + 1024, 162)
        if mdb[:2] != b"BD":
            raise SystemExit("not an HFS volume")
        self.blk = struct.unpack(">I", mdb[0x14:0x18])[0]
        self.alst = struct.unpack(">H", mdb[0x1C:0x1E])[0] * 512
        self.name = mdb[0x25:0x25 + mdb[0x24]].decode("mac_roman")
        self.ovf = {}		# (fileID, fork) -> extra extents from the extents-overflow file
        xt = self._ext(mdb[0x86:0x92])
        self.xt = self._fork_bytes(xt, struct.unpack(">I", mdb[0x82:0x86])[0])
        self._load_overflow()
        ct = self._ext(mdb[0x96:0xA2])
        ct += self.ovf.get((4, 0), [])
        self.ct = self._fork_bytes(ct, struct.unpack(">I", mdb[0x92:0x96])[0])
        self._load_catalog()

    def rd(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def _find_volume(self):
        b = self.rd(0, 2048)
        if b[512:514] == b"PM":
            n = struct.unpack(">I", b[516:520])[0]
            for i in range(n):
                e = self.rd(512 * (i + 1), 512)
                if e[48:80].split(b"\0")[0] == b"Apple_HFS":
                    return struct.unpack(">I", e[8:12])[0] * 512
        return 0

    @staticmethod
    def _ext(b):
        return [struct.unpack(">HH", b[i:i + 4]) for i in range(0, 12, 4) if struct.unpack(">HH", b[i:i + 4])[1]]

    def _fork_bytes(self, exts, size):
        out = bytearray()
        for start, count in exts:
            out += self.rd(self.base + self.alst + start * self.blk, count * self.blk)
        return bytes(out[:size])

    def _leaves(self, data):
        hdr = data[14:14 + 106]
        node_size = struct.unpack(">H", hdr[18:20])[0]
        node = struct.unpack(">I", hdr[10:14])[0]	# first leaf
        while node:
            nd = data[node * node_size:(node + 1) * node_size]
            flink = struct.unpack(">I", nd[0:4])[0]
            nrec = struct.unpack(">H", nd[10:12])[0]
            offs = [struct.unpack(">H", nd[node_size - 2 * (i + 1):node_size - 2 * i])[0] for i in range(nrec)]
            for o in offs:
                yield nd, o
            node = flink

    def _load_overflow(self):
        if not self.xt:
            return
        for nd, o in self._leaves(self.xt):
            kl = nd[o]
            fork, fid, start = nd[o + 1], struct.unpack(">I", nd[o + 2:o + 6])[0], struct.unpack(">H", nd[o + 6:o + 8])[0]
            d = o + 1 + kl
            d += d & 1
            self.ovf.setdefault((fid, 0 if fork == 0 else 1), []).extend(self._ext(nd[d:d + 12]))

    def _load_catalog(self):
        self.dirs = {}		# dirID -> (parentID, name)
        self.items = {}		# parentID -> list of entries
        for nd, o in self._leaves(self.ct):
            kl = nd[o]
            if kl == 0:
                continue
            parent = struct.unpack(">I", nd[o + 2:o + 6])[0]
            nl = nd[o + 6]
            name = nd[o + 7:o + 7 + nl].decode("mac_roman")
            d = o + 1 + kl
            d += d & 1
            t = nd[d]
            if t == 1:
                did = struct.unpack(">I", nd[d + 6:d + 10])[0]
                self.dirs[did] = (parent, name)
                self.items.setdefault(parent, []).append(("dir", name, did, None))
            elif t == 2:
                r = nd[d:d + 102]
                e = dict(fid=struct.unpack(">I", r[20:24])[0], finfo=r[4:20], fxinfo=r[56:72],
                         dsize=struct.unpack(">I", r[26:30])[0], rsize=struct.unpack(">I", r[36:40])[0],
                         dext=self._ext(r[74:86]), rext=self._ext(r[86:98]))
                self.items.setdefault(parent, []).append(("file", name, e["fid"], e))

    def fork(self, e, which):
        exts = list(e["dext" if which == 0 else "rext"]) + self.ovf.get((e["fid"], which), [])
        return self._fork_bytes(exts, e["dsize" if which == 0 else "rsize"])

    def walk(self, did=ROOT_ID, path=""):
        for kind, name, ident, e in sorted(self.items.get(did, []), key=lambda x: x[1].lower()):
            p = path + "/" + name
            yield kind, p, e
            if kind == "dir":
                yield from self.walk(ident, p)

    def lookup(self, path):
        did = ROOT_ID
        parts = [x for x in path.strip("/").split("/") if x]
        for i, part in enumerate(parts):
            hit = [x for x in self.items.get(did, []) if x[1] == part]
            if not hit:
                return None
            kind, name, ident, e = hit[0]
            if i == len(parts) - 1:
                return hit[0]
            if kind != "dir":
                return None
            did = ident
        return ("dir", "", ROOT_ID, None)


def safe(name):
    return name.replace("/", ":")


def extract(h, entry, out):
    kind, name, ident, e = entry
    if kind == "dir":
        d = os.path.join(out, safe(name)) if name else out
        os.makedirs(d, exist_ok=True)
        for x in h.items.get(ident, []):
            extract(h, x, d)
        return
    p = os.path.join(out, safe(name))
    with open(p, "wb") as f:
        f.write(h.fork(e, 0))
    if e["rsize"]:
        setx(p, "com.apple.ResourceFork", h.fork(e, 1))
    fi = e["finfo"] + e["fxinfo"]
    if any(fi):
        setx(p, "com.apple.FinderInfo", fi)


def setx(path, name, data):
    """macOS setxattr (Python has os.setxattr on Linux only)"""
    import ctypes
    lib = ctypes.CDLL(None, use_errno=True)
    lib.setxattr.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_int]
    if lib.setxattr(path.encode(), name.encode(), data, len(data), 0, 0):
        raise OSError(ctypes.get_errno(), "setxattr " + name + " " + path)


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    h = HFS(sys.argv[1])
    cmd = sys.argv[2]
    if cmd == "ls":
        pre = sys.argv[3] if len(sys.argv) > 3 else ""
        print(f"# volume {h.name}")
        for kind, p, e in h.walk():
            if not p.startswith(pre):
                continue
            if kind == "dir":
                print(f"D\t\t\t\t{p}")
            else:
                tc = e["finfo"][0:8].decode("mac_roman")
                print(f"F\t{tc[:4]}\t{tc[4:]}\t{e['dsize']}\t{e['rsize']}\t{p}")
    elif cmd == "get":
        ent = h.lookup(sys.argv[3])
        if not ent:
            raise SystemExit("not found: " + sys.argv[3])
        os.makedirs(sys.argv[4], exist_ok=True)
        extract(h, ent, sys.argv[4])
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
