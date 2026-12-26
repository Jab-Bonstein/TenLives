#!/usr/bin/env python3
"""Owners and permissions inside an HFS+ volume image, read and written without being an administrator.

A new volume's files belong to whoever copied them there; only root may give them to somebody else. An image file, however, belongs to the user:
this changes owner, group and mode in the volume's catalog itself (the unmounted image), which is all chown and chmod do.

  owners(path)              {"/path": (uid, gid, mode)} of a raw image, or of a disc image with an Apple partition map
  set_owners(path, table)   writes them; files not in the table become root:wheel and keep their mode
usage: hfsowners.py IMAGE [OTHER_IMAGE]     lists, or compares two volumes"""
import struct, sys, unicodedata

ROOT_PARENT, ROOT = 1, 2
def norm(s): return unicodedata.normalize("NFD", s)


class Volume:
    def __init__(self, path, write=False):
        self.f = open(path, "r+b" if write else "rb"); self.base = self.find()
        h = self.at(self.base + 1024, 512)
        if h[:2] not in (b"H+", b"HX"): raise SystemExit(path + ": not an HFS+ volume")
        self.block = struct.unpack(">I", h[40:44])[0]; self.cat = self.extents(h[272:352])
        n0 = self.read(0, 512); self.node = struct.unpack(">H", n0[14 + 18:14 + 20])[0]; self.first = struct.unpack(">I", n0[14 + 10:14 + 14])[0]
        size = struct.unpack(">Q", h[272:280])[0]
        if sum(c for _, c in self.cat) * self.block < size: raise SystemExit(path + ": the catalog is in more than eight pieces")

    def at(self, o, n): self.f.seek(o); return self.f.read(n)

    def find(self):
        """where the HFS+ volume starts: a bare one, the Apple_HFS partition of a disc, or inside an old HFS wrapper"""
        b = self.at(0, 1024); base = 0
        if b[512:514] == b"PM":
            for i in range(struct.unpack(">I", b[516:520])[0]):
                e = self.at(512 * (i + 1), 512)
                if e[48:80].split(b"\0")[0] in (b"Apple_HFS", b"Apple_HFSX"): base = struct.unpack(">I", e[8:12])[0] * 512; break
        m = self.at(base + 1024, 162)
        if m[:2] == b"BD" and m[0x7C:0x7E] == b"H+":
            return base + struct.unpack(">H", m[0x1C:0x1E])[0] * 512 + struct.unpack(">H", m[0x7E:0x80])[0] * struct.unpack(">I", m[0x14:0x18])[0]
        return base

    @staticmethod
    def extents(fork): return [e for e in (struct.unpack(">II", fork[16 + 8 * i:24 + 8 * i]) for i in range(8)) if e[1]]

    def where(self, o):
        """image offset of a byte of the catalog, and how much follows it in one piece"""
        for s, c in self.cat:
            if o < c * self.block: return self.base + s * self.block + o, c * self.block - o
            o -= c * self.block
        raise SystemExit("catalog: past the end")

    def read(self, o, n):
        out = b""
        while n: a, k = self.where(o); k = min(k, n); out += self.at(a, k); o += k; n -= k
        return out

    def write(self, o, d):
        while d: a, k = self.where(o); self.f.seek(a); self.f.write(d[:k]); o += k; d = d[k:]

    def records(self):
        """(offset of the owner fields in the catalog, parent, name, id, is folder, hard link's number or None)"""
        n = self.first
        while n:
            b = self.read(n * self.node, self.node); link, _, kind, _, count = struct.unpack(">IIbBH", b[:12])
            if kind != -1: raise SystemExit("catalog: not a leaf")
            for i in range(count):
                o = struct.unpack(">H", b[self.node - 2 * (i + 1):self.node - 2 * i])[0]; kl, parent, nl = struct.unpack(">HIH", b[o:o + 8]); d = o + 2 + kl
                t = struct.unpack(">h", b[d:d + 2])[0]
                if t in (1, 2):
                    hl = struct.unpack(">I", b[d + 44:d + 48])[0] if t == 2 and b[d + 48:d + 56] == b"hlnkhfs+" else None
                    yield n * self.node + d + 32, parent, b[o + 8:o + 8 + 2 * nl].decode("utf-16-be", "surrogatepass"), struct.unpack(">I", b[d + 8:d + 12])[0], t == 1, hl, b[d + 32:d + 44]
            n = link

    def tree(self):
        """[(path, offset, uid, gid, mode, flags bytes, link number, private inode number)]"""
        R = list(self.records()); up = {i: (p, name) for _, p, name, i, folder, _, _ in R if folder}; known = {ROOT: ""}
        def path(i):
            if i not in known: p, name = up[i]; known[i] = path(p) + "/" + name.replace("/", ":")
            return known[i]
        out = []
        for o, p, name, i, folder, hl, own in R:
            uid, gid, fl, mode = struct.unpack(">IIHH", own); q = "/" if i == ROOT and folder else path(p) + "/" + name.replace("/", ":")
            inode = int(name[5:]) if name.startswith("iNode") and name[5:].isdigit() and "HFS+ Private" in q else None
            out.append((norm(q), o, uid, gid, mode, fl, hl, inode))
        return out


def pieces(path, name):
    """[(offset in the image, bytes)] of the first file with this name, read straight from the image; None when it is in more than eight pieces"""
    v = Volume(path)
    for o, _, n, _, folder, _, _ in v.records():
        if n == name and not folder:
            f = v.read(o + 56, 80); size = struct.unpack(">Q", f[:8])[0]; out = []			# (the owner fields are 32 bytes into the record, its data fork 88)
            for s, c in v.extents(f): k = min(size, c * v.block); out.append((v.base + s * v.block, k)); size -= k
            return None if size else [x for x in out if x[1]]
    return None


def owners(path):
    T = Volume(path).tree(); real = {i: (u, g, m) for _, _, u, g, m, _, _, i in T if i is not None}
    return {p: real.get(hl, (u, g, m)) if hl is not None else (u, g, m) for p, _, u, g, m, _, hl, i in T if "HFS+ Private" not in p}


def set_owners(path, table):
    v = Volume(path, write=True); table = {norm(k): t for k, t in table.items()}; T = v.tree(); inode = {}; n = 0
    for p, o, u, g, m, fl, hl, i in T:
        if hl is not None and p in table: inode[hl] = table[p]
    for p, o, u, g, m, fl, hl, i in T:
        t = inode.get(i) if i is not None else table.get(p)
        if t is None:
            if "HFS+ Private" in p: continue				# the volume's own folders
            t = (0, 0, m & 0o7777)
        v.write(o, struct.pack(">IIHH", t[0], t[1], fl, m & 0o170000 | t[2] & 0o7777)); n += 1
    v.f.flush(); v.f.close(); return n, sorted(k for k in table if k not in {x[0] for x in T})


if __name__ == "__main__":
    a = owners(sys.argv[1])
    if len(sys.argv) < 3:
        for p, (u, g, m) in sorted(a.items()): print(f"{m:o} {u}:{g} {p}")
    else:
        b = owners(sys.argv[2]); d = [p for p in a if p in b and a[p] != b[p]]
        print(f"{len(a)} and {len(b)} entries; only in the first: {len(a.keys() - b.keys())} {sorted(a.keys() - b.keys())[:6]}; only in the second: {len(b.keys() - a.keys())} {sorted(b.keys() - a.keys())[:6]}; other owner or mode: {len(d)}")
        for p in d[:12]: print("  ", p, "%d:%d %o" % a[p], "->", "%d:%d %o" % b[p])
        sys.exit(1 if d or a.keys() != b.keys() else 0)
