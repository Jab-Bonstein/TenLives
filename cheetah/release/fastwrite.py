#!/usr/bin/env python3
"""Copies volumes to a disk as fast as the disk goes: only the parts that have something in them, in one go from the front to the back, always a piece waiting.
  volume(path)  the used parts of an HFS+ volume image: [(offset, bytes)], from its own table of used blocks; those of its tables; its size
  Disk(fd)      write(parts), check(parts): several pieces under way at once
Used by write_disk.py. By itself, for a partition that exists already (cheetah/release/write_installer.sh):
  fastwrite.py /dev/rdiskNsM VOLUME.hfs PARTITION_SIZE"""
import fcntl, os, struct, sys, threading, time

PIECE = 4 << 20					# flash memory likes whole blocks at whole multiples
GAP = 256 << 10					# a hole smaller than this is written with the rest: faster than starting again behind it

class Broken(Exception): pass

def volume(path):
    """The parts of an HFS+ image that are in use, in order; those of the volume's own tables; its size."""
    with open(path, "rb") as f:
        size = os.fstat(f.fileno()).st_size; f.seek(1024); h = f.read(512)
        if h[:2] != b"H+": raise Broken("not an HFS+ volume: " + path)
        bs, total, free = struct.unpack(">III", h[40:52]); files = []
        for o in (112, 192, 272, 352, 432): files.append([struct.unpack(">II", h[o + 16 + 8 * k:o + 24 + 8 * k]) for k in range(8)])
        table = b""
        for a, n in files[0]: f.seek(a * bs); table += f.read(n * bs)
    need = GAP // bs or 1; runs = []; full = b"\xff" * 512; none = bytes(512); i = 0; bits = memoryview(table)[:(total + 7) // 8]
    def add(a, b):				# blocks a up to b
        if runs and a - runs[-1][1] < need: runs[-1][1] = max(b, runs[-1][1])
        else: runs.append([a, b])
    while i < len(bits):
        c = bytes(bits[i:i + 512])
        if c == full: add(i * 8, (i + 512) * 8)
        elif c != none[:len(c)]:
            for k, x in enumerate(c):
                if x == 255: add((i + k) * 8, (i + k) * 8 + 8)
                elif x:
                    for j in range(8):
                        if x & 128 >> j: add((i + k) * 8 + j, (i + k) * 8 + j + 1)
        i += 512
    used = sum(bin(x).count("1") for x in table[:len(bits)])
    if used != total - free: raise Broken(f"the volume's table of used blocks is wrong ({used}, {total - free})")
    parts = [(a * bs, min(size, b * bs) - a * bs) for a, b in runs if a * bs < size]
    if parts[0][0]: parts.insert(0, (0, 4096))
    if parts[-1][0] + parts[-1][1] < size: parts.append((size - 4096, 4096))		# the second volume header is at the very end
    return parts, [(0, 4096)] + [(a * bs, n * bs) for x in files for a, n in x if n] + [(size - 4096, 4096)], size

def pieces(parts):
    """[(where on the disk, source, where in it, bytes)] cut at whole multiples of PIECE on the disk; source: a file's number, or bytes."""
    for at, src, off, n in parts:
        while n:
            k = min(n, PIECE - at % PIECE); yield at, src, off, k; at += k; off += k; n -= k

class Disk:
    def __init__(self, fd, slow=0):		# slow: bytes a second, to try how a slower connection behaves (tests)
        self.fd = fd; self.slow = slow; self.lock = threading.Lock(); self.free = time.time()
    def _wait(self, n):
        if not self.slow: return
        with self.lock: self.free = max(self.free, time.time()) + n / self.slow; t = self.free
        time.sleep(max(0, t - time.time()))
    def _source(self, src, off, n):
        if isinstance(src, int): b = os.pread(src, n, off)
        elif src is None: b = bytes(n)
        else: b = src[off:off + n]
        if len(b) != n: raise Broken("the installer's files have changed")
        return b
    def _run(self, work, do, told, enough=None):
        work = list(work); whole = sum(w[3] for w in work); it = iter(work); wrong = []; done = [0]; guard = threading.Lock()
        def worker():
            while not wrong:
                with guard: w = next(it, None)
                if w is None or enough and enough(done[0]): return
                try:
                    do(w)
                    with guard: done[0] += w[3]; told(done[0])			# (told may end it: that is no success either)
                except BaseException as x: wrong.append(x); return
        T = [threading.Thread(target=worker, daemon=True) for _ in range(3)]; [t.start() for t in T]; [t.join() for t in T]
        if wrong: raise wrong[0]
        if not enough and done[0] != whole: raise Broken("not everything was written")
        return done[0]
    def write(self, parts, told=lambda n: None, seconds=None):		# seconds: only as much as goes in that time
        def do(w):
            at, src, off, n = w; b = memoryview(self._source(src, off, n)); self._wait(n)
            while b: k = os.pwrite(self.fd, b, at); at += k; b = b[k:]
        t0 = time.time(); return self._run(pieces(parts), do, told, seconds and (lambda n: time.time() - t0 > seconds))
    def flush(self):				# the disk's own memory too
        try: fcntl.ioctl(self.fd, 0x20006416, 0)				# DKIOCSYNCHRONIZECACHE
        except OSError: pass
    def check(self, first, rest, seconds=1e9, least=0.0, told=lambda n: None):
        """Reads back and compares: all of `first`; then `rest` from all over the disk, until everything is checked or the time is over and at least that share was."""
        def do(w):
            at, src, off, n = w; self._wait(n); got = b""
            while len(got) < n:
                b = os.pread(self.fd, n - len(got), at + len(got))
                if not b: raise Broken("nothing could be read back")
                got += b
            if got != self._source(src, off, n): raise Broken("what was written could not be read back correctly")
        t0 = time.time(); a = self._run(pieces(first), do, told); L = list(pieces(rest)); total = sum(w[3] for w in L)
        step = max(1, int(len(L) * 0.618)); step += next((k for k in range(len(L) + 1) if _gcd(step + k, len(L)) == 1), 0) if L else 0
        order = [L[k * step % len(L)] for k in range(len(L))]			# from all over, never the same twice
        return a, self._run(order, do, lambda n: told(a + n), lambda n: time.time() - t0 > seconds and n >= least * total), total

def _gcd(a, b):
    while b: a, b = b, a % b
    return a

def aligned(ranges, step=4096):
    out = []
    for a, n in sorted(ranges):
        b = -(-(a + n) // step) * step; a = a // step * step
        if out and a <= out[-1][1]: out[-1][1] = max(b, out[-1][1])
        else: out.append([a, b])
    return [(a, b - a) for a, b in out]

if __name__ == "__main__":
    dev, img, psize = sys.argv[1], sys.argv[2], int(sys.argv[3]); parts, tables, size = volume(img); assert size <= psize and size % 4096 == psize % 4096 == 0
    fd = os.open(dev, os.O_RDWR); src = os.open(img, os.O_RDONLY); d = Disk(fd); t0 = time.time(); W = [(a, src, a, n) for a, n in parts]
    if psize > size: W += [(size, None, 0, min(PIECE, psize - size)), (psize - 4096, src, size - 4096, 4096)]		# no traces of an older volume; its second header where it is looked for
    n = d.write(W); d.flush(); t1 = time.time(); print(f"written {n / 1e6:.0f} of {size / 1e6:.0f} MB in {t1 - t0:.1f} s ({n / 1e6 / (t1 - t0):.0f} MB/s)")
    a, b, total = d.check([], W); t2 = time.time(); print(f"read back and the same: {b / 1e6:.0f} MB in {t2 - t1:.1f} s ({b / 1e6 / (t2 - t1):.0f} MB/s)"); os.close(fd)
