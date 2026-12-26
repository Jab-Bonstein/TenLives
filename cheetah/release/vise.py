"""Reads Installer VISE installers ('SVCT', type APPL creator VIS3), the most common Mac installer around 2001: list and unpack the files inside,
without running anything.

  0      'SVCT', version ...; +36: where the catalog is
  files  each fork packed on its own, or several small files together ("solid": one block with all their forks, offsets in the catalog)
         bytes go through a fixed table, every two bytes are swapped, then it is raw deflate
  end    'CVCT' + 96 bytes, then the catalog (deflate, bytes swapped, no table): DVCT = folder, FVCT = file (or an action: a message, an alias;
         or a second mention of a file, without data)"""
import ctypes, struct, zlib
TABLE = bytes.fromhex(
    "6ab736ec15d9c873e8389adf2125d0ccfddc16d7e34305c58f48daf23f10236c777cf9a0a3e9ed468bd8ac54ce2d195e6d7d875dfa5b9be0c7ee9f52a9b90ad1"
    "fe78764a3d445a96901f269d581b8e5759c30b6bfc1de6a27f924f40b406724df434aad249adef221ab5babf296889933e3204f5dee16ffb67e47e08aff0ab41"
    "82ea500f2ac635b3a8cae54c458a97aed6662753c91c3c0399c1092e69378d2f60c2a6184e7ab8cfa73a17d59ef184510da464c41eb13098bb7901f6620eb263"
    "91cbff8071e7d400db752cbd393394bc8c3bb6208524882b70836e7b9cbe1447654b5681f8121128eb5574a131f7b01386dd5f42d30261950c5ca5cdc007e2f3")


def swap(d):
    d = bytearray(d + b"\0" * (len(d) & 1)); d[0::2], d[1::2] = d[1::2], d[0::2]; return bytes(d)


class Stream(ctypes.Structure):
    _fields_ = [("next_in", ctypes.c_void_p), ("avail_in", ctypes.c_uint), ("total_in", ctypes.c_ulong), ("next_out", ctypes.c_void_p), ("avail_out", ctypes.c_uint), ("total_out", ctypes.c_ulong),
                ("msg", ctypes.c_char_p), ("state", ctypes.c_void_p), ("zalloc", ctypes.c_void_p), ("zfree", ctypes.c_void_p), ("opaque", ctypes.c_void_p), ("data_type", ctypes.c_int), ("adler", ctypes.c_ulong), ("reserved", ctypes.c_ulong)]


def inflate(d, limit):
    """raw deflate whose stored blocks start at an even byte (ordinary ones: at any byte), so it goes block by block"""
    d = swap(d)
    try:
        z = zlib.decompressobj(-15); o = z.decompress(d, limit)
        if z.eof or len(o) >= limit: return o
    except zlib.error: pass
    Z = ctypes.CDLL("/usr/lib/libz.1.dylib"); src = ctypes.create_string_buffer(d, len(d)); base = ctypes.addressof(src); buf = ctypes.create_string_buffer(1 << 18)
    out = bytearray(); bit = 0
    while len(out) < limit:
        if bit + 3 > len(d) * 8: raise ValueError("cut off")
        w = int.from_bytes(d[bit >> 3:(bit >> 3) + 2], "little") >> (bit & 7); last = w & 1; kind = w >> 1 & 3
        if kind == 0:
            p = (bit + 3 + 15) // 16 * 2; n, m = struct.unpack("<2H", d[p:p + 4])
            if n ^ m != 0xFFFF or p + 4 + n > len(d): raise ValueError("damaged stored block")
            out += d[p + 4:p + 4 + n]; bit = (p + 4 + n) * 8
        elif kind == 3: raise ValueError("damaged")
        else:							# one block, through zlib: Z_BLOCK stops behind it
            s = Stream(); at = bit >> 3
            if Z.inflateInit2_(ctypes.byref(s), -15, b"1.2.11", ctypes.sizeof(s)): raise ValueError("zlib")
            try:
                if out: h = bytes(out[-32768:]); Z.inflateSetDictionary(ctypes.byref(s), h, len(h))
                if bit & 7: Z.inflatePrime(ctypes.byref(s), 8 - (bit & 7), d[at] >> (bit & 7)); at += 1
                s.next_in = base + at; s.avail_in = len(d) - at; first = True
                while True:
                    s.next_out = ctypes.addressof(buf); s.avail_out = len(buf); r = Z.inflate(ctypes.byref(s), 5); out += buf.raw[:len(buf) - s.avail_out]
                    if r < 0: raise ValueError("damaged")
                    if r == 1 or s.data_type & 128 and s.total_in + s.total_out: break
                    if len(out) >= limit: break
                bit = (len(d) - s.avail_in) * 8 - (s.data_type & 7)
            finally: Z.inflateEnd(ctypes.byref(s))
        if last: break
    return bytes(out)


def unpack(d, limit): return inflate((d + b"\xc7" * (len(d) & 1)).translate(TABLE), limit)


def catalog(b):
    c = struct.unpack(">I", b[36:40])[0]
    if b[:4] != b"SVCT" or b[c:c + 4] != b"CVCT": raise ValueError("not an Installer VISE file")
    z = inflate(b[c + 100:], 64 << 20); n = struct.unpack(">H", b[c + 16:c + 18])[0]; dirs, files, p = {}, [], 0
    for _ in range(n):
        k = z[p:p + 4]; u = lambda o: struct.unpack(">I", z[p + o:p + o + 4])[0]
        if k == b"DVCT": l = z[p + 80]; q = p + 152; dirs[u(28)] = (z[q:q + l].decode("mac_roman"), u(32))
        elif k == b"FVCT":
            l = z[p + 122]; q = p + 190
            if l and not z[p + 40] & 0x80 and z[p + 98:p + 100] != b"\0\0": files.append(dict(name=z[q:q + l].decode("mac_roman"), info=z[p + 44:p + 60], dir=u(88), at=u(100), cd=u(68), ud=u(72), cr=u(76), ur=u(80), od=u(104), our=u(108)))
        else: raise ValueError("unknown catalog entry")
        a = min((x for x in (z.find(b"DVCT", q + l), z.find(b"FVCT", q + l)) if x > 0), default=len(z)); p = a
    return dirs, [f for f in files if f["at"] + f["cd"] <= c], c


def extract(b, limit=1 << 31):
    """yields (folders, name, data fork, resource fork, Finder information)"""
    dirs, files, c = catalog(b); blocks, left = {}, limit; shared = {}
    for f in files: shared[f["at"]] = shared.get(f["at"], 0) + 1
    for f in files:
        way, d, seen = [], f["dir"], set()
        while d in dirs and d not in seen: seen.add(d); way.insert(0, dirs[d][0]); d = dirs[d][1]
        solid = shared[f["at"]] > 1 or f["at"] + f["cd"] + f["cr"] > c
        if not solid and f["od"] + f["ud"] <= f["cr"] and f["our"] + f["ur"] <= f["cr"] and f["ud"] + f["ur"] and f["od"] + f["our"] and f["cd"]:	# one file left of a shared block
            try: solid = len(unpack(b[f["at"]:f["at"] + f["cd"]], limit)) == f["cr"] != f["ud"]
            except (zlib.error, ValueError): solid = False
        if solid:
            k = f["at"]
            if k not in blocks: blocks.clear(); blocks[k] = unpack(b[k:k + f["cd"]], f["cr"] + 1)
            w = blocks[k]; data, rsrc = w[f["od"]:f["od"] + f["ud"]] if f["ud"] else b"", w[f["our"]:f["our"] + f["ur"]] if f["ur"] else b""
        else:
            data = unpack(b[f["at"]:f["at"] + f["cd"]], f["ud"] + 1) if f["ud"] else b""; o = f["at"] + f["cd"]
            rsrc = unpack(b[o:o + f["cr"]], f["ur"] + 1) if f["ur"] else b""
        if len(data) != f["ud"] or len(rsrc) != f["ur"]: raise ValueError("damaged file in the installer: " + f["name"])
        left -= len(data) + len(rsrc)
        if left < 0: raise ValueError("too big")
        yield way, f["name"], data, rsrc, f["info"]
