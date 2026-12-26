#!/usr/bin/env python3
"""Turn 2001-era Mac disk images that current macOS no longer opens into plain raw images (reads only its input).
Handles NDIF ('bcem' resource: Disk Copy 6 .img / .smi) and early UDIF ('koly' trailer with the block table in an
embedded resource fork), with ADC, zlib, raw and zero blocks.      usage: olddmg.py IN OUT.raw"""
import struct, sys, zlib


def adc(src, want):
    o = bytearray(); i = 0; n = len(src)
    while i < n and len(o) < want:
        c = src[i]
        if c & 0x80:
            k = (c & 0x7F) + 1; o += src[i + 1:i + 1 + k]; i += 1 + k; continue
        if c & 0x40: k = (c & 0x3F) + 4; off = (src[i + 1] << 8 | src[i + 2]) + 1; i += 3
        else: k = ((c >> 2) & 0x0F) + 3; off = ((c & 3) << 8 | src[i + 1]) + 1; i += 2
        p = len(o) - off
        if p < 0: raise ValueError("bad ADC data")
        if off >= k: o += o[p:p + k]
        else:
            pat = bytes(o[p:]); o += (pat * (k // off + 1))[:k]
    return bytes(o[:want]).ljust(want, b"\0")


def resources(f):
    do, mo, dl, ml = struct.unpack(">IIII", f[:16]); m = f[mo:mo + ml]
    tl, _ = struct.unpack(">HH", m[24:28]); out = []
    for i in range((struct.unpack(">H", m[tl:tl + 2])[0] + 1) & 0xFFFF):
        e = m[tl + 2 + 8 * i:tl + 10 + 8 * i]; c, ro = struct.unpack(">HH", e[4:8])
        for j in range(c + 1):
            r = m[tl + ro + 12 * j:tl + ro + 12 * j + 12]; a = do + int.from_bytes(r[5:8], "big")
            out.append((e[:4], struct.unpack(">h", r[:2])[0], f[a + 4:a + 4 + struct.unpack(">I", f[a:a + 4])[0]]))
    return out


def block(typ, src, want):
    if typ in (0, 2 << 30): return b"\0" * want
    if typ in (1, 2): return src[:want].ljust(want, b"\0")
    if typ in (0x83, 0x80000004): return adc(src, want)
    if typ == 0x80000005: return zlib.decompress(src).ljust(want, b"\0")
    raise ValueError("unknown block type %x" % typ)


def convert(path, dst):
    d = open(path, "rb").read(); parts = {}
    if d[-512:-508] == b"koly":
        k = d[-512:]; dfo, dfl, rfo, rfl = struct.unpack(">QQQQ", k[24:56])
        if rfl: tabs = [r[2] for r in resources(d[rfo:rfo + rfl]) if r[0] == b"blkx"]
        else:
            import plistlib
            xo, xl = struct.unpack(">QQ", k[216:232]); tabs = [b["Data"] for b in plistlib.loads(d[xo:xo + xl])["resource-fork"]["blkx"]]
        for t in tabs:
            first, count, base = struct.unpack(">QQQ", t[8:32]); n = struct.unpack(">I", t[200:204])[0]
            for i in range(n):
                typ, _, s, c, o, l = struct.unpack(">IIQQQQ", t[204 + 40 * i:244 + 40 * i])
                if typ in (0xFFFFFFFF, 0x7FFFFFFE) or not c: continue
                o += dfo + base; parts[first + s] = block(typ if typ else 0, d[o:o + l], c * 512) if typ else b"\0" * (c * 512)
        raw = bool(tabs)
        if not raw: open(dst, "wb").write(d[dfo:dfo + dfl]); return "raw"
    else:
        rs = resources(open(path + "/..namedfork/rsrc", "rb").read()); b = [r[2] for r in rs if r[0] == b"bcem"]
        if not b: raise ValueError("no block table")
        t = b[0]; total, chunk, back = struct.unpack(">III", t[68:80]); n = struct.unpack(">I", t[124:128])[0]
        ent = [struct.unpack(">III", t[128 + 12 * i:140 + 12 * i]) for i in range(n)]
        for i, (a, o, l) in enumerate(ent):
            typ = a & 0xFF; s = a >> 8
            if typ == 0xFF: break
            e = ent[i + 1][0] >> 8 if i + 1 < n else total
            parts[s] = block(typ, d[back + o:back + o + l], (e - s) * 512)
    with open(dst, "wb") as f:
        for s in sorted(parts): f.seek(s * 512); f.write(parts[s])
    return "%d blocks" % len(parts)


if __name__ == "__main__": print(convert(sys.argv[1], sys.argv[2]))
