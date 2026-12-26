#!/usr/bin/env python3
"""Fetch only the on-screen-display and menu-bar artwork of Mac OS X Lion straight from Apple's own download (the free
Lion 10.7.5 installer, InstallMacOSX.dmg on updates.cdn-apple.com) -- by HTTP byte ranges, never the whole 4.7 GB --
and turn it into /Library/TenLives/HUDArt.bin for the Cheetah overlay. TenLives itself ships no Apple artwork: each
user's own Mac downloads it from Apple. Without it the overlay keeps TenLives' own icons.

Chain: HTTP ranges -> UDIF disk image (koly + XML blkx, per-chunk zlib/bzip2/ADC/LZFSE/LZMA) -> HFS+ ->
InstallMacOSX.pkg (xar) -> InstallESD.dmg (UDIF) -> HFS+ -> Packages/Essentials.pkg (xar) -> Payload (gzip cpio,
streamed until the wanted files are out).

usage: lion_art.py [--map | --repack] [--out DIR] [--url URL]
  --map   only list the chain (sizes, offsets, compression), download as little as possible
  --out   where the extracted PDFs go (default build/lionart); then render + pack HUDArt.bin there
Prints the bytes downloaded. Needs macOS (sips renders the PDFs, libcompression for LZFSE).
"""
import base64, bz2, math, ctypes, ctypes.util, gzip, io, os, plistlib, re, struct, subprocess, sys, time, urllib.request, zlib
import xml.etree.ElementTree as ET

URL = ("https://updates.cdn-apple.com/2021/macos/041-7683-20210614-E610947E-C7CE-46EB-8860-D26D71F0D3EA/"
       "InstallMacOSX.dmg")
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# which package holds what (found from the packages' Bom file lists), as cpio names the folders
# Wi-Fi bars (Lion keeps them in CoreWLANKit, not AirPort.menu): plain files inside BaseSystem.dmg, read directly
DIRECT = [("BaseSystem.dmg", "System/Library/PrivateFrameworks/CoreWLANKit.framework/Versions/A/Resources")]
SOURCES = [("Essentials.pkg", ["./System/Library/LoginPlugins/BezelServices.loginPlugin/Contents/Resources/",
                               "./System/Library/CoreServices/Menu Extras/Battery.menu/Contents/Resources/"])]
EXT = (".pdf", ".png", ".tif", ".tiff")


def log(*a):
    print(*a, flush=True)


# ------------------------------------------------------------------ sources
class HTTP:
    BLK = 1 << 20

    def __init__(self, url):
        self.url = url; self.cache = {}; self.order = []; self.got = 0; self.reqs = 0
        req = urllib.request.Request(url, method="HEAD", headers={"User-Agent": "TenLives"})
        with urllib.request.urlopen(req, timeout=60) as r:
            self.size = int(r.headers["Content-Length"])
            if r.headers.get("Accept-Ranges", "") != "bytes":
                raise SystemExit("the server does not do byte ranges")

    def _block(self, i):
        if i in self.cache:
            return self.cache[i]
        a = i * self.BLK; b = min(self.size, a + self.BLK) - 1
        for attempt in range(5):
            try:
                req = urllib.request.Request(self.url, headers={"Range": f"bytes={a}-{b}", "User-Agent": "TenLives"})
                with urllib.request.urlopen(req, timeout=120) as r:
                    d = bytearray()
                    while True:
                        k = r.read(131072)
                        if not k: break
                        d += k; print("@bytes", self.got + len(d), flush=True)
                    d = bytes(d)
                break
            except Exception as e:
                if attempt == 4:
                    raise
                time.sleep(2 + 3 * attempt)
        self.got += len(d); self.reqs += 1; print("@bytes", self.got, flush=True)		# the TenLives app shows megabytes a second
        self.cache[i] = d; self.order.append(i)
        if len(self.order) > 12:		# (12 MB: the build has to do with little memory)
            self.cache.pop(self.order.pop(0), None)
        return d

    def read(self, off, n):
        out = bytearray()
        while n > 0:
            i = off // self.BLK; d = self._block(i); o = off - i * self.BLK
            take = min(n, len(d) - o)
            if take <= 0:
                break
            out += d[o:o + take]; off += take; n -= take
        return bytes(out)


class Sub:
    def __init__(self, src, off, size):
        self.src, self.off, self.size = src, off, size

    def read(self, off, n):
        n = max(0, min(n, self.size - off))
        return self.src.read(self.off + off, n)


# ------------------------------------------------------------------ decompressors
_lc = None


def libcompression(data, outlen, algo):
    global _lc
    if _lc is None:
        _lc = ctypes.CDLL(ctypes.util.find_library("compression") or "/usr/lib/libcompression.dylib")
        _lc.compression_decode_buffer.restype = ctypes.c_size_t
        _lc.compression_decode_buffer.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t,
                                                  ctypes.c_void_p, ctypes.c_int]
    dst = ctypes.create_string_buffer(outlen)
    n = _lc.compression_decode_buffer(dst, outlen, data, len(data), None, algo)
    return dst.raw[:n]


def adc(src, outlen):
    o = bytearray(); i = 0
    while i < len(src) and len(o) < outlen:
        c = src[i]
        if c & 0x80:
            n = (c & 0x7f) + 1; o += src[i + 1:i + 1 + n]; i += 1 + n
        elif c & 0x40:
            n = (c & 0x3f) + 4; off = (src[i + 1] << 8 | src[i + 2]); i += 3
            for _ in range(n): o.append(o[-off - 1])
        else:
            n = ((c >> 2) & 0xf) + 3; off = ((c & 3) << 8 | src[i + 1]); i += 2
            for _ in range(n): o.append(o[-off - 1])
    return bytes(o)


# ------------------------------------------------------------------ UDIF
class UDIF:
    def __init__(self, src, name):
        self.src = src; self.cache = {}; self.order = []; self.stats = {}
        k = src.read(src.size - 512, 512)
        if k[:4] != b"koly":
            raise SystemExit(f"{name}: not a UDIF image")
        self.dfo = struct.unpack(">Q", k[24:32])[0]
        xo, xl = struct.unpack(">QQ", k[216:232])
        self.chunks = []				# (out_start, out_len, type, comp_off, comp_len)
        self.parts = []
        if xl:
            pl = plistlib.loads(src.read(xo, xl))
            for e in pl["resource-fork"]["blkx"]:
                d = e["Data"]
                self.parts.append((e.get("Name", ""), struct.unpack(">Q", d[8:16])[0] * 512)); self._mish(d)
        else:
            raise SystemExit(f"{name}: old UDIF without XML (not expected for this image)")
        self.chunks.sort()
        self.starts = [c[0] for c in self.chunks]
        self.size = max(c[0] + c[1] for c in self.chunks)
        log(f"{name}: {len(self.chunks)} chunks, {self.size >> 20} MB uncompressed, compression "
            + ", ".join(f"{hex(t)}x{n}" for t, n in sorted(self.stats.items())))

    def _mish(self, data):
        sec0 = struct.unpack(">Q", data[8:16])[0]; dbase = struct.unpack(">Q", data[24:32])[0]
        n = struct.unpack(">I", data[200:204])[0]
        for c in range(n):
            ct, _, sn, sc, co, cl = struct.unpack(">IIQQQQ", data[204 + 40 * c:244 + 40 * c])
            if ct == 0xffffffff:
                break
            if ct == 0x7ffffffe:
                continue
            self.stats[ct] = self.stats.get(ct, 0) + 1
            self.chunks.append(((sec0 + sn) * 512, sc * 512, ct, self.dfo + dbase + co, cl))

    def _chunk(self, i):
        if i in self.cache:
            return self.cache[i]
        start, ln, ct, co, cl = self.chunks[i]
        if ct in (0, 2):
            d = b"\0" * ln
        else:
            raw = self.src.read(co, cl)
            if ct == 1: d = raw
            elif ct == 0x80000004: d = adc(raw, ln)
            elif ct == 0x80000005: d = zlib.decompress(raw)
            elif ct == 0x80000006: d = bz2.decompress(raw)
            elif ct == 0x80000007: d = libcompression(raw, ln, 0x801)		# LZFSE
            elif ct == 0x80000008: d = libcompression(raw, ln, 0x306)		# LZMA
            else: raise SystemExit(f"chunk type {hex(ct)} not supported")
        d = d[:ln].ljust(ln, b"\0")
        self.cache[i] = d; self.order.append(i)
        if len(self.order) > 6:
            self.cache.pop(self.order.pop(0), None)
        return d

    def read(self, off, n):
        import bisect
        out = bytearray()
        while n > 0:
            i = bisect.bisect_right(self.starts, off) - 1
            if i < 0:
                break
            start, ln = self.chunks[i][0], self.chunks[i][1]
            if off >= start + ln:				# a gap: zeros up to the next chunk
                nxt = self.starts[i + 1] if i + 1 < len(self.starts) else off + n
                take = min(n, nxt - off); out += b"\0" * take
            else:
                d = self._chunk(i); o = off - start; take = min(n, ln - o); out += d[o:o + take]
            off += take; n -= take
        return bytes(out)


# ------------------------------------------------------------------ HFS+
class HFS:
    def __init__(self, src, name):
        self.src = src; self.name = name
        self.base = self._find_volume()
        vh = src.read(self.base + 1024, 512)
        self.bs = struct.unpack(">I", vh[40:44])[0]
        self.catalog = self._fork(vh[272:352])
        self.extents = self._fork(vh[192:272]); self._ovf = None
        node = self._read_fork(self.catalog, 0, 512)
        self.nodesize = struct.unpack(">H", node[14 + 18:14 + 20])[0]
        self.first_leaf = struct.unpack(">I", node[14 + 10:14 + 14])[0]
        log(f"{name}: HFS+ at {self.base}, block {self.bs}, catalog node {self.nodesize}")

    def _find_volume(self):
        cands = [0] + [s * 512 for s in self._apm_starts()] + [b for n, b in getattr(self.src, "parts", [])]
        for base in cands:
            sig = self.src.read(base + 1024, 2)
            if sig in (b"H+", b"HX"):
                return base
        raise SystemExit(f"{self.name}: no HFS+ volume (partitions: {getattr(self.src, 'parts', [])})")

    def _apm_starts(self):
        d = self.src.read(512, 512)
        if d[:2] != b"PM":
            return []
        n = struct.unpack(">I", d[4:8])[0]; out = []
        for i in range(n):
            e = self.src.read(512 * (1 + i), 512)
            out.append(struct.unpack(">I", e[8:12])[0])
        return out

    def _fork(self, fd):
        size = struct.unpack(">Q", fd[0:8])[0]
        ext = [struct.unpack(">II", fd[16 + 8 * i:24 + 8 * i]) for i in range(8)]
        return size, [e for e in ext if e[1]]

    def _overflow(self, file_id):
        """extra extents of a file's data fork from the extents-overflow B-tree (leaf records, by start block)"""
        if self._ovf is None:
            self._ovf = {}
            hdr = self._read_fork(self.extents, 0, 512)
            ns = struct.unpack(">H", hdr[14 + 18:14 + 20])[0]; node = struct.unpack(">I", hdr[14 + 10:14 + 14])[0]
            while node:
                d = self._read_fork(self.extents, node * ns, ns)
                flink = struct.unpack(">I", d[0:4])[0]; nrec = struct.unpack(">H", d[10:12])[0]
                for i in range(nrec):
                    o = struct.unpack(">H", d[ns - 2 * (i + 1):ns - 2 * i])[0]
                    klen = struct.unpack(">H", d[o:o + 2])[0]
                    fork_type = d[o + 2]; fid, start = struct.unpack(">II", d[o + 4:o + 12])
                    if fork_type != 0: continue
                    r = o + 2 + klen
                    ext = [struct.unpack(">II", d[r + 8 * k:r + 8 + 8 * k]) for k in range(8)]
                    self._ovf.setdefault(fid, []).append((start, [e for e in ext if e[1]]))
                node = flink
        return [e for _, ex in sorted(self._ovf.get(file_id, [])) for e in ex]

    def _read_fork(self, fork, off, n):
        size, ext = fork[0], list(fork[1])
        if len(fork) > 2 and sum(c for _, c in ext) * self.bs < size:
            ext += self._overflow(fork[2])
        out = bytearray(); pos = 0
        n = min(n, size - off)
        for start, count in ext:
            elen = count * self.bs
            if off < pos + elen and n > 0:
                o = off - pos; take = min(n, elen - o)
                out += self.src.read(self.base + start * self.bs + o, take); off += take; n -= take
            pos += elen
        if n > 0:
            raise SystemExit(f"{self.name}: file needs the extents-overflow file (not handled)")
        return bytes(out)

    def files(self):
        """every catalog leaf record: (parent, name, kind, fork)"""
        node = self.first_leaf; out = []
        while node:
            d = self._read_fork(self.catalog, node * self.nodesize, self.nodesize)
            flink = struct.unpack(">I", d[0:4])[0]; nrec = struct.unpack(">H", d[10:12])[0]
            offs = [struct.unpack(">H", d[self.nodesize - 2 * (i + 1):self.nodesize - 2 * i])[0] for i in range(nrec)]
            for o in offs:
                klen = struct.unpack(">H", d[o:o + 2])[0]
                parent = struct.unpack(">I", d[o + 2:o + 6])[0]
                nl = struct.unpack(">H", d[o + 6:o + 8])[0]
                name = d[o + 8:o + 8 + 2 * nl].decode("utf-16-be", "replace")
                r = o + 2 + klen
                rt = struct.unpack(">h", d[r:r + 2])[0]
                if rt == 1:					# folder
                    out.append((parent, name, "dir", struct.unpack(">I", d[r + 8:r + 12])[0]))
                elif rt == 2:					# file: data fork at +88
                    fid = struct.unpack(">I", d[r + 8:r + 12])[0]
                    out.append((parent, name, "file", (fid, self._fork(d[r + 88:r + 168]) + (fid,))))
            node = flink
        return out

    def open(self, path):
        recs = self.files(); cur = 2			# root folder id
        parts = [p for p in path.split("/") if p]
        for i, p in enumerate(parts):
            hit = [r for r in recs if r[0] == cur and r[1] == p]
            if not hit:
                raise SystemExit(f"{self.name}: {path} not found (at {p}); here: " +
                                 ", ".join(r[1] for r in recs if r[0] == cur)[:400])
            r = hit[0]
            if i == len(parts) - 1:
                if r[2] != "file": raise SystemExit(f"{path} is a folder")
                fork = r[3][1]
                return ForkSrc(self, fork)
            cur = r[3]


def hfs_listdir(hfs, path):
    """(name, ForkSrc or None for folders) in a folder"""
    recs = hfs.files(); cur = 2
    for p in [p for p in path.split("/") if p]:
        hit = [r for r in recs if r[0] == cur and r[1] == p and r[2] == "dir"]
        if not hit:
            raise SystemExit(f"{hfs.name}: folder {path} not found (at {p})")
        cur = hit[0][3]
    return [(r[1], ForkSrc(hfs, r[3][1]) if r[2] == "file" else None) for r in recs if r[0] == cur]


class ForkSrc:
    def __init__(self, hfs, fork):
        self.hfs, self.fork, self.size = hfs, fork, fork[0]

    def read(self, off, n):
        return self.hfs._read_fork(self.fork, off, n)


# ------------------------------------------------------------------ xar
class XAR:
    def __init__(self, src, name):
        self.src = src
        h = src.read(0, 28)
        if h[:4] != b"xar!":
            raise SystemExit(f"{name}: not a xar archive")
        hs = struct.unpack(">H", h[4:6])[0]
        tc = struct.unpack(">Q", h[8:16])[0]
        self.heap = hs + tc
        self.toc = ET.fromstring(zlib.decompress(src.read(hs, tc)))
        log(f"{name}: xar, toc {tc} bytes")

    def entry(self, path):
        def walk(el, prefix):
            for f in el.findall("file"):
                n = prefix + f.findtext("name")
                if n == path:
                    d = f.find("data")
                    enc = d.find("encoding").get("style")
                    return int(d.findtext("offset")), int(d.findtext("length")), int(d.findtext("size")), enc
                r = walk(f, n + "/")
                if r: return r
        r = walk(self.toc.find("toc"), "")
        if not r:
            names = [f.findtext("name") for f in self.toc.iter("file")]
            raise SystemExit(f"{path} not in the archive: {names[:40]}")
        off, ln, size, enc = r
        log(f"  {path}: {ln >> 20} MB at heap+{off}, {enc}")
        return Sub(self.src, self.heap + off, ln), enc


# ------------------------------------------------------------------ cpio (odc) out of a gzip stream
def stream_cpio(src, want, outdir, budget_note):
    head = src.read(0, 4)
    if head[:2] != b"\x1f\x8b":
        raise SystemExit(f"payload is not gzip ({head.hex()})")
    dec = zlib.decompressobj(16 + zlib.MAX_WBITS)
    pos = 0; buf = bytearray(); got = {}; entered = set(); done = set()
    STEP = 1 << 15		# small bites: some of it unpacks to a hundred times its size
    def need(n):
        nonlocal pos
        while len(buf) < n:
            if pos >= src.size:
                return False
            c = src.read(pos, min(STEP, src.size - pos)); pos += len(c)
            buf.extend(dec.decompress(c))
        return True
    t0 = time.time(); last = 0
    while True:
        if not need(76):
            break
        h = bytes(buf[:76])
        if h[:6] != b"070707":
            raise SystemExit(f"cpio: bad header at payload {pos}")
        namesize = int(h[59:65], 8); filesize = int(h[65:76], 8); mode = int(h[18:24], 8)
        if not need(76 + namesize):
            break
        name = bytes(buf[76:76 + namesize - 1]).decode("utf-8", "replace")
        if not name.startswith(tuple(want)):			# not ours: go past it without keeping it (some are 100 MB)
            left = 76 + namesize + filesize
            while left:
                if not buf and not need(1): break
                k = min(left, len(buf)); del buf[:k]; left -= k
            if name == "TRAILER!!!": break
            for w in want:
                if w in entered: done.add(w)
            if pos - last > (64 << 20):
                last = pos; log(f"  payload: {pos >> 20} MB read ({budget_note()}), {len(got)} files so far")
            if done >= set(want): break
            continue
        if not need(76 + namesize + filesize):
            break
        data = bytes(buf[76 + namesize:76 + namesize + filesize])
        del buf[:76 + namesize + filesize]
        if name == "TRAILER!!!":
            break
        for w in want:
            if name.startswith(w):
                entered.add(w)
                if (mode & 0o170000) == 0o100000 and name.lower().endswith(EXT):
                    rel = name[len("./"):]
                    p = os.path.join(outdir, rel); os.makedirs(os.path.dirname(p), exist_ok=True)
                    open(p, "wb").write(data); got[rel] = len(data)
            elif w in entered:
                done.add(w)
        if pos - last > (64 << 20):
            last = pos; log(f"  payload: {pos >> 20} MB read ({budget_note()}), {len(got)} files so far")
        if done >= set(want):
            break
    return got


# ------------------------------------------------------------------ render + pack
ITEMS = [  # id, file name candidates (first that exists), size hint
    (1, "volume", ["BezelUI/HiDPI/Volume.pdf", "BezelUI/Volume.pdf", "Volume.pdf"]),
    (2, "mute", ["BezelUI/HiDPI/Mute.pdf", "BezelUI/Mute.pdf", "Mute.pdf"]),
    (3, "brightness", ["BezelUI/HiDPI/Brightness.pdf", "BezelUI/Brightness.pdf", "Brightness.pdf"]),
    (4, "kbright", ["BezelUI/HiDPI/kBright.pdf", "BezelUI/kBright.pdf", "kBright.pdf"]),
    (5, "kbrightoff", ["BezelUI/HiDPI/kBrightOff.pdf", "BezelUI/kBrightOff.pdf", "kBrightOff.pdf"]),
] + [(10 + k, f"airport{k}", [f"AirPort{k}.pdf", f"AirPortInMenu{k}.pdf"]) for k in range(5)] + [
    (15, "airport_off", ["AirPortOff.pdf"])] + [(15 + k, f"airport_scan{k}", [f"AirPortScanning{k}.pdf"]) for k in range(1, 5)] + [
    (20, "battery_empty", ["BatteryEmpty.pdf"]), (21, "battery_charging", ["BatteryCharging.pdf"]),
    (22, "battery_charged", ["BatteryCharged.pdf"]), (23, "battery_none", ["BatteryNone.pdf"]),
    (24, "battery_dead", ["BatteryDeadCropped.pdf"])]


def find_file(root, cands, sub):
    base = os.path.join(root, sub)
    for c in cands:
        p = os.path.join(base, c)
        if os.path.exists(p):
            return p
    for dp, dn, fn in os.walk(base):			# anywhere below, by base name
        for c in cands:
            if os.path.basename(c) in fn:
                return os.path.join(dp, os.path.basename(c))
    return None


def render(pdf, tmpdir):
    png = os.path.join(tmpdir, os.path.basename(pdf) + ".png")
    subprocess.run(["sips", "-s", "format", "png", pdf, "--out", png], check=True, capture_output=True)
    info = subprocess.run(["sips", "-g", "pixelWidth", "-g", "pixelHeight", png], capture_output=True, text=True).stdout
    w = int(float(info.split("pixelWidth:")[1].split()[0])); h = int(float(info.split("pixelHeight:")[1].split()[0]))
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-f", "rawvideo", "-pix_fmt", "ya8", "-"],
                         check=True, capture_output=True).stdout if have("ffmpeg") else ya8_from_png(png, w, h)
    assert len(raw) == w * h * 2, (pdf, len(raw), w, h)
    return w, h, raw


def have(tool):
    from shutil import which
    return which(tool) is not None


def ya8_from_png(png, w, h):
    """no ffmpeg: have sips write a TIFF... simplest portable route: decode the PNG ourselves (8-bit RGBA/GA)"""
    d = open(png, "rb").read(); i = 8; idat = b""; ct = bd = None
    while i < len(d):
        ln = struct.unpack(">I", d[i:i + 4])[0]; t = d[i + 4:i + 8]; c = d[i + 8:i + 8 + ln]
        if t == b"IHDR": bd, ct = c[8], c[9]
        elif t == b"IDAT": idat += c
        i += 12 + ln
    raw = zlib.decompress(idat); bpp = {6: 4, 4: 2, 2: 3, 0: 1}[ct]; stride = w * bpp
    out = bytearray(); prev = bytearray(stride); p = 0
    for y in range(h):
        f = raw[p]; line = bytearray(raw[p + 1:p + 1 + stride]); p += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0; b = prev[x]; c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        for x in range(w):
            px = line[x * bpp:(x + 1) * bpp]
            if ct == 6: g = (px[0] * 77 + px[1] * 150 + px[2] * 29) >> 8; al = px[3]
            elif ct == 4: g, al = px[0], px[1]
            elif ct == 2: g = (px[0] * 77 + px[1] * 150 + px[2] * 29) >> 8; al = 255
            else: g, al = px[0], 255
            out += bytes((g, al))
    return bytes(out)


def shadow(w, h, ga):
    """Lion draws the pop-up's glyph with a shadow (black 55%, 1 px down, blur 2 = Gaussian sigma 1): it is what keeps the white glyph
    readable on a light screen. Baked in here, so the kernel only has to lay the picture over the screen."""
    k = [math.exp(-d * d / 2) for d in range(-3, 4)]; s = sum(k); k = [v / s for v in k]
    al = [ga[2 * i + 1] / 255 for i in range(w * h)]
    t = [sum(k[d + 3] * al[y * w + x + d] for d in range(-3, 4) if 0 <= x + d < w) for y in range(h) for x in range(w)]
    out = bytearray(len(ga))
    for y in range(h):
        for x in range(w):
            i = y * w + x; sh = 0.55 * sum(k[d + 3] * t[(y - 1 + d) * w + x] for d in range(-3, 4) if 0 <= y - 1 + d < h)
            a = al[i]; r = a + sh * (1 - a)
            if r > 0: out[2 * i] = min(255, round(ga[2 * i] * a / r)); out[2 * i + 1] = min(255, round(255 * r))
    return bytes(out)


def pack(root, out):
    """HUDArt.bin: "TLHUDART" u32 version 1, u32 count, then per image {u32 id, u32 w, u32 h, u32 offset}, then
    gray+alpha bytes. Little-endian (read by the kernel)."""
    import tempfile
    res = {"bezel": "System/Library/LoginPlugins/BezelServices.loginPlugin/Contents/Resources",
           "airport": "System/Library/CoreServices/Menu Extras/AirPort.menu/Contents/Resources",
           "battery": "System/Library/CoreServices/Menu Extras/Battery.menu/Contents/Resources"}
    imgs = []
    with tempfile.TemporaryDirectory() as tmp:
        for i, (iid, name, cands) in enumerate(ITEMS):
            print("@icon", i, len(ITEMS), flush=True); sub = res["bezel"] if iid < 10 else res["airport"] if iid < 20 else res["battery"]
            if iid >= 10 and iid < 20: sub = "System/Library/PrivateFrameworks/CoreWLANKit.framework/Versions/A/Resources"
            p = find_file(root, cands, sub)
            if not p:
                log(f"  {name}: not in this release, skipped"); continue
            w, h, raw = render(p, tmp)
            if iid < 10: raw = shadow(w, h, raw)
            imgs.append((iid, w, h, raw)); log(f"  {name}: {os.path.relpath(p, root)} {w}x{h}")
    hdr = b"TLHUDART" + struct.pack("<II", 1, len(imgs))
    off = len(hdr) + 16 * len(imgs); table = b""; blob = b""
    for iid, w, h, raw in imgs:
        table += struct.pack("<IIII", iid, w, h, off + len(blob)); blob += raw
    open(out, "wb").write(hdr + table + blob)
    log(f"wrote {out} ({len(hdr + table + blob)} bytes, {len(imgs)} images)")


def main():
    args = sys.argv[1:]
    url = args[args.index("--url") + 1] if "--url" in args else URL
    outdir = args[args.index("--out") + 1] if "--out" in args else os.path.join(ROOT, "build", "lionart")
    os.makedirs(outdir, exist_ok=True)
    if "--repack" in args:			# the pictures are here already: only make HUDArt.bin again
        pack(os.path.join(outdir, "files"), os.path.join(outdir, "HUDArt.bin")); return
    http = HTTP(url)
    note = lambda: f"{http.got >> 20} MB downloaded in {http.reqs} requests"
    log(f"{url.rsplit('/', 1)[-1]}: {http.size >> 20} MB on Apple's server")
    outer = UDIF(http, "InstallMacOSX.dmg"); ohfs = HFS(outer, "InstallMacOSX.dmg volume")
    names = [r[1] for r in ohfs.files() if r[0] == 2]
    log(f"  top level: {names}")
    pkgname = next((n for n in names if n.endswith(".pkg")), None)
    pkg = XAR(ohfs.open(pkgname), pkgname)
    esd_src, enc = pkg.entry("InstallMacOSX.pkg/InstallESD.dmg")
    esd = UDIF(esd_src, "InstallESD.dmg"); ehfs = HFS(esd, "InstallESD.dmg volume")
    got = {}
    for img, folder in DIRECT:
        u = UDIF(ehfs.open(img), img); h = HFS(u, img + " volume")
        for name, f in hfs_listdir(h, folder):
            if f is None or not name.lower().endswith(EXT):
                continue
            if f.size == 0:
                log(f"  {name}: empty data fork (HFS-compressed?)"); continue
            p = os.path.join(outdir, "files", folder, name); os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "wb").write(f.read(0, f.size)); got[os.path.join(folder, name)] = f.size
        log(f"{img}: {sum(1 for k in got if k.startswith(folder))} images; {note()}")
    for pkgname, want in SOURCES:
        x = XAR(ehfs.open("Packages/" + pkgname), pkgname)
        payload, enc = x.entry("Payload")
        if "--map" in args:
            continue
        g = stream_cpio(payload, want, os.path.join(outdir, "files"), note)
        log(f"{pkgname}: {len(g)} images; {note()}")
        got.update(g)
    if "--map" in args:
        log(f"after mapping: {note()}"); return
    pack(os.path.join(outdir, "files"), os.path.join(outdir, "HUDArt.bin"))


if __name__ == "__main__":
    main()
