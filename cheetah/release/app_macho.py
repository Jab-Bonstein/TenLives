"""Small readers for old PowerPC programs (Mach-O and PEF/CFM) and resource forks, for app_check.py and make_app_index.py. They only read."""
import struct

PPC = 18
CPUS = {7: "Intel", 0x1000007: "64-bit Intel", 0x1000012: "64-bit PowerPC", 12: "ARM", 0x100000C: "Apple silicon", 6: "68K"}


def archs(b):
    """[(cputype, subtype, offset, size)] of a Mach-O file, thin or universal"""
    if b[:4] == b"\xca\xfe\xba\xbe":
        n = struct.unpack(">I", b[4:8])[0]
        return [struct.unpack(">4I", b[8 + 20 * i:24 + 20 * i]) for i in range(n)] if 0 < n < 20 and len(b) >= 8 + 20 * n else []
    if b[:4] in (b"\xfe\xed\xfa\xce", b"\xfe\xed\xfa\xcf"): return [struct.unpack(">2I", b[4:12]) + (0, len(b))]
    if b[:4] in (b"\xce\xfa\xed\xfe", b"\xcf\xfa\xed\xfe"): return [struct.unpack("<2I", b[4:12]) + (0, len(b))]
    return []


class MachO:
    """the 32-bit PowerPC part of a Mach-O file"""
    def __init__(self, blob):
        a = [x for x in archs(blob) if x[0] == PPC]
        if not a: raise ValueError("no PowerPC code")
        self.sub, o, z = a[0][1], a[0][2], a[0][3]
        b = self.b = blob[o:o + z]
        if len(b) < z: raise ValueError("the program file is cut off")
        if b[:4] != b"\xfe\xed\xfa\xce": raise ValueError("no PowerPC code")
        self.filetype, ncmds, _, self.flags = struct.unpack(">4I", b[12:28])
        self.libs, self.id, self.secs, self.cmds, self.sym, self.dy, self.cut = [], None, [], set(), None, None, False
        o = 28
        for _ in range(ncmds):
            c, s = struct.unpack(">2I", b[o:o + 8])
            if s < 8 or o + s > len(b): raise ValueError("damaged load commands")
            self.cmds.add(c)
            if c == 1:
                fo, fs = struct.unpack(">2I", b[o + 32:o + 40]); self.cut |= fo + fs > len(b)
                for j in range(struct.unpack(">I", b[o + 48:o + 52])[0]):
                    q = o + 56 + 68 * j; r = struct.unpack(">9I", b[q + 32:q + 68])
                    self.secs.append((b[q:q + 16].rstrip(b"\0").decode("latin1"), b[q + 16:q + 32].rstrip(b"\0").decode("latin1")) + r[:3] + (r[6] & 255, r[7]))	# name, segment, addr, size, offset, type, first indirect
            elif c in (0xC, 0xD, 0x80000018, 0x8000001F):
                no, _, cur, comp = struct.unpack(">4I", b[o + 8:o + 24]); e = (b[o + no:o + s].split(b"\0")[0].decode("utf8", "replace"), cur, comp, c != 0xC)
                if c == 0xD: self.id = e
                else: self.libs.append(e)
            elif c == 2: self.sym = struct.unpack(">4I", b[o + 8:o + 24])
            elif c == 0xB: self.dy = struct.unpack(">18I", b[o + 8:o + 80])
            o += s
        self.names = []
        if self.sym:
            so, n, st, sz = self.sym; t = b[st:st + sz]
            for i in range(n):
                x, ty, se, d, v = struct.unpack(">IBBHI", b[so + 12 * i:so + 12 * i + 12]); e = t.find(b"\0", x)
                self.names.append((t[x:e].decode("latin1"), ty, d, v))

    def exported(self): return {n for n, t, d, v in self.names if t & 1 and not t & 0xE0 and not t & 0x10 and (t & 0xE or v)}
    def private(self): return {n for n, t, d, v in self.names if t & 0x10 and not t & 0xE0 and t & 0xE}
    def undefined(self): return {n: bool(d & 0x40) for n, t, d, v in self.names if t & 1 and not t & 0xE0 and (t & 0xE == 0 and not v or t & 0xE == 0xC)}	# name -> weak

    def at(self, addr, n=None):
        for name, seg, a, size, off, ty, _ in self.secs:
            if a <= addr < a + size and ty not in (1,):
                p = off + addr - a; return self.b[p:p + n] if n else self.b[p:self.b.find(b"\0", p)]
        return b""

    def selectors(self):
        """(methods this file has, methods it sends)"""
        have, used = set(), set()
        for name, seg, a, size, off, ty, _ in self.secs:
            if seg != "__OBJC": continue
            if name in ("__inst_meth", "__cls_meth", "__cat_inst_meth", "__cat_cls_meth"):
                p, e = off, off + size
                while p + 8 <= e:
                    n = struct.unpack(">I", self.b[p + 4:p + 8])[0]
                    if n > (e - p) // 12 or not n: p += 4; continue
                    for i in range(n): have.add(self.at(struct.unpack(">I", self.b[p + 8 + 12 * i:p + 12 + 12 * i])[0]).decode("latin1"))
                    p += 8 + 12 * n
            elif name == "__message_refs":
                for i in range(size // 4): used.add(self.at(struct.unpack(">I", self.b[off + 4 * i:off + 4 * i + 4])[0]).decode("latin1"))
        return have - {""}, used - {""}


class PEF:
    """a Code Fragment Manager program: what it imports and exports"""
    def __init__(self, b):
        if b[:8] != b"Joy!peff": raise ValueError("not a PEF file")
        self.arch = b[8:12]; nsec = struct.unpack(">H", b[32:34])[0]; self.libs, self.exports, self.cut = [], set(), False
        for k in range(nsec):
            _, _, tot, unp, clen, coff, kind = struct.unpack(">iIIIIIB", b[40 + 28 * k:65 + 28 * k]); self.cut |= coff + clen > len(b)
            if kind != 4: continue
            L = b[coff:coff + clen]
            nlib, nimp, nrel, _, strs, ho, hp, nexp = struct.unpack(">8I", L[24:56])
            s = lambda o: L[strs + o:L.find(b"\0", strs + o)].decode("mac_roman")
            imp = [struct.unpack(">I", L[56 + 24 * nlib + 4 * i:60 + 24 * nlib + 4 * i])[0] for i in range(nimp)]
            for i in range(nlib):
                no, old, cur, cnt, first, opt = struct.unpack(">5IB", L[56 + 24 * i:77 + 24 * i])
                self.libs.append((s(no), bool(opt & 0x40), [(s(w & 0xFFFFFF), bool(w >> 31)) for w in imp[first:first + cnt]]))
            keys = ho + 4 * (1 << hp); syms = keys + 4 * nexp
            for i in range(nexp):
                ln = struct.unpack(">H", L[keys + 4 * i:keys + 4 * i + 2])[0]; o = strs + (struct.unpack(">I", L[syms + 10 * i:syms + 10 * i + 4])[0] & 0xFFFFFF)
                self.exports.add(L[o:o + ln].decode("mac_roman"))


def fork(p):
    try:
        with open(p + "/..namedfork/rsrc", "rb") as f: return f.read()
    except OSError: return b""


def resources(f):
    """{type: [(id, data)]} of a resource fork"""
    out = {}
    try:
        do, mo, dl, ml = struct.unpack(">4I", f[:16]); m = f[mo:mo + ml]; tl = struct.unpack(">H", m[24:26])[0]
        for i in range((struct.unpack(">H", m[tl:tl + 2])[0] + 1) & 0xFFFF):
            e = m[tl + 2 + 8 * i:tl + 10 + 8 * i]; c, ro = struct.unpack(">HH", e[4:8])
            for j in range(c + 1):
                r = m[tl + ro + 12 * j:tl + ro + 12 * j + 12]; a = do + int.from_bytes(r[5:8], "big")
                out.setdefault(e[:4], []).append((struct.unpack(">h", r[:2])[0], f[a + 4:a + 4 + struct.unpack(">I", f[a:a + 4])[0]]))
    except struct.error: pass
    return out


def cfrg(d):
    """[(architecture, usage: 0 library, 1 app, 2 extra part; where, offset, length, name)] of a 'cfrg' resource"""
    out = []
    try:
        o = 32
        for _ in range(struct.unpack(">I", d[28:32])[0]):
            z = struct.unpack(">H", d[o + 40:o + 42])[0]; off, ln = struct.unpack(">2I", d[o + 24:o + 32])
            out.append((d[o:o + 4], d[o + 22], d[o + 23], off, ln, d[o + 43:o + 43 + d[o + 42]].decode("mac_roman"))); o += z
            if not z: break
    except (struct.error, IndexError): pass
    return out


def fragments(p, data=None, rs=None):
    """[(name, usage, PEF)]: a CFM file can hold several programs one after the other (its 'cfrg' resource says where)"""
    b = data if data is not None else open(p, "rb").read(); out = []
    for _, d in (rs if rs is not None else resources(fork(p))).get(b"cfrg", []):
        for arch, use, where, off, ln, name in cfrg(d):
            if arch == b"pwpc" and where == 1 and b[off:off + 8] == b"Joy!peff": out.append((name, use, PEF(b[off:off + ln] if ln else b[off:])))
    if not out and b[:8] == b"Joy!peff": out.append((p.split("/")[-1], 1, PEF(b)))
    return out
