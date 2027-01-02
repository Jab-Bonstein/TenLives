#!/usr/bin/env python3
"""Makes the small start volume of a TenLives disk as a file: FAT32 "CHEETAHEFI" with the boot loader, the kernel, the start menu and the Wi-Fi firmware
-> build/cheetah/system/start.fat. Part of the build (build_installer.py), so that writing a disk only has to copy (write_disk.py).
Written directly, without macOS's FAT driver: nothing is mounted, no administrator needed, the same on every macOS. The geometry is what newfs_msdos -F 32 gives.
The menu has the line of the startup disk in it; write_disk.py turns it into a comment for an installer-only disk. It is only seen when a key is held
down (cheetah/efi/loader.c). In the Mac's own start-up menu (Option key) this volume is the installer: the CD and "Install Mac OS X", or the name the
user gave it."""
import os, struct, sys, unicodedata

SIZE = 200_003_584; BEGINS = 1 << 20			# as diskutil makes it; where it starts on the disk (cheetah/release/write_disk.py)
STARTLINE = b"Start Mac OS X|rd=disk0s3 himem=2\n"
MENU = b"""# TenLives start: label|kernel flags. The first one starts by itself; hold Space or Shift for this menu. diskNsM: partition M of this drive
Install Mac OS X|rd=disk0s2 himem=2 ahciwrite=1
Install Mac OS X (show messages)|rd=disk0s2 -v keepconsole=1 himem=2 ahciwrite=1
Install Mac OS X (safe: basic drivers, less memory)|rd=disk0s2 -v keepconsole=1 ahciwrite=1 nonew=1
""" + STARTLINE + b"timeout=0\n"
ONCE = b"used".ljust(127) + b"\n"			# cheetah/once.txt: what to start instead, one time. The Installer writes it (release/files/bootfiles.sh)
ART = "cheetah/assets/boot/"; NAME = "Install Mac OS X"
RESERVED, FATS, ROOT = 32, 2, 2; TOTAL = SIZE // 512
STAMP = struct.pack("<HH", 12 << 11, (2026 - 1980) << 9 | 12 << 5 | 25)		# time and date of every file

def labels(name):
    """the name as the start-up menu wants it, a picture 12 and one 24 pixels high (as cheetah/tools/tlbless.c does for an installed system)"""
    with open(ART + "label.font", "rb") as f: d = f.read()
    n = struct.unpack(">H", d[4:6])[0]; font = {}
    for k in range(n): c, w1, w2, a, b = struct.unpack(">HBBII", d[10 + 12 * k:22 + 12 * k]); font[chr(c)] = ((w1, a), (w2, b))
    g = [font[c] for c in unicodedata.normalize("NFC", name) if c in font][:40] or [font[c] for c in NAME]; out = []
    for m in (1, 2):
        h = 12 * m; w = sum(x[m - 1][0] for x in g) + 2 * m
        out.append(b"\1" + struct.pack(">HH", w, h) + b"".join(bytes(m) + b"".join(d[a + y * gw:a + (y + 1) * gw] for gw, a in (x[m - 1] for x in g)) + bytes(m) for y in range(h)))
    return out

def fat_sectors():			# one sector is one cluster; the table has an entry of 4 bytes for each
    n = 1
    while n * 128 < TOTAL - RESERVED - FATS * n + 2: n += 1
    return n

def entries(name, attr, cluster, size, taken):
    """A name's directory entries: its long name in pieces of 13 characters, last piece first, then the short one."""
    base, dot, ext = name.lstrip(".").rpartition("."); base, ext = (base, ext) if dot else (name.lstrip("."), "")
    clean = lambda s: "".join(c if c.isalnum() or c in "_-" else "_" for c in s.upper())
    b, x = clean(base), clean(ext)[:3]; short = b.ljust(8) + x.ljust(3); long = name != (b + "." + x if x else b) or len(b) > 8 or len(ext) > 3
    if long:
        for k in range(1, 1000):
            t = f"~{k}"; short = (b[:8 - len(t)] + t).ljust(8) + x.ljust(3)
            if short not in taken: break
    if short in taken: raise SystemExit("start volume: two files are both called " + name)
    taken.add(short); s = short.encode("ascii"); out = b""
    if long:
        c = 0
        for ch in s: c = ((c & 1) << 7) + (c >> 1) + ch & 255
        u = [ord(ch) for ch in name]; u += [0] if len(u) % 13 else []; u += [0xffff] * (-len(u) % 13); n = len(u) // 13
        for k in range(n, 0, -1):
            p = u[13 * (k - 1):13 * k]; out += struct.pack("<B5HBBB6HH2H", k | (64 if k == n else 0), *p[:5], 15, 0, c, *p[5:11], 0, *p[11:])
    return out + s + bytes([attr, 0, 0]) + STAMP + STAMP[2:] + struct.pack("<H", cluster >> 16) + STAMP + struct.pack("<HI", cluster & 0xffff, size)

def make(out, loader, kernel, firmware, name=NAME):
    def read(p):
        with open(p, "rb") as f: return f.read()
    small, big = labels(name); k = read(kernel); fw = {f: read(f"{firmware}/{f}") for f in sorted(os.listdir(firmware)) if not f.startswith(".")}
    tree = {"EFI": {"BOOT": {"BOOTX64.EFI": read(loader), ".disk_label": small, ".disk_label_2x": big,
                             ".contentDetails": name.encode(), ".disk_label.contentDetails": name.encode()}},
            "cheetah": {"mach_kernel": k, "mach_kernel.good": k, "boot.txt": MENU, "once.txt": ONCE, "firmware": fw}, ".VolumeIcon.icns": read(ART + "installer.icns")}
    spf = fat_sectors(); data = RESERVED + FATS * spf; clusters = TOTAL - data; fat = [0x0ffffff0, 0x0fffffff]; blobs = []; count = [0]
    def chain(n):				# n clusters in a row
        a = len(fat); fat.extend(range(a + 1, a + n)); fat.append(0x0fffffff); return a
    def folder(t, me, parent):			# me: its first cluster; the children come after it
        own = b"" if me == ROOT else b"".join(n + bytes([16, 0, 0]) + STAMP + STAMP[2:] + struct.pack("<H", c >> 16) + STAMP + struct.pack("<HI", c & 0xffff, 0)
                                              for n, c in ((b".          ", me), (b"..         ", 0 if parent == ROOT else parent)))
        if me == ROOT: own = b"CHEETAHEFI " + bytes([8, 0, 0]) + STAMP + STAMP[2:] + b"\0\0" + STAMP + bytes(6)
        taken = set()
        for name, v in t.items():
            if isinstance(v, dict): c = chain(room(v, True)); folder(v, c, me); own += entries(name, 16, c, 0, taken)
            else: c = chain(-(-len(v) // 512)) if v else 0; v and blobs.append((c, v)); own += entries(name, 32, c, len(v), taken); count[0] += 1
        blobs.append((me, own))
    def room(t, sub): return -(-(sum(32 * (1 + -(-(len(n) + 1) // 13)) for n in t) + 32 * (2 if sub else 1) + 32) // 512)		# clusters of a folder, with a free entry at its end
    folder(tree, chain(room(tree, False)), 0)
    if len(fat) > clusters: raise SystemExit("start volume: too small")
    boot = bytearray(512); boot[:11] = b"\xeb\x58\x90TENLIVES"
    boot[11:90] = struct.pack("<HBHBHHBHHHIIIHHIHH12xBBBI11s8s", 512, 1, RESERVED, FATS, 0, 0, 0xf0, 0, 32, 32, BEGINS // 512, TOTAL, spf, 0, 0, ROOT, 1, 6, 0x80, 0, 0x29, 0x20011003, b"CHEETAHEFI ", b"FAT32   ")
    boot[90:92] = b"\xeb\xfe"; boot[510:] = b"\x55\xaa"
    info = bytearray(512); info[:4] = b"RRaA"; info[484:496] = struct.pack("<4sII", b"rrAa", clusters - (len(fat) - 2), len(fat)); info[510:] = b"\x55\xaa"
    table = struct.pack(f"<{len(fat)}I", *fat); tmp = out + ".tmp"
    with open(tmp, "wb") as f:
        f.truncate(SIZE)
        for s in (0, 6): f.seek(s * 512); f.write(bytes(boot) + bytes(info) + bytes(508) + b"\0\0\x55\xaa")
        for i in range(FATS): f.seek((RESERVED + i * spf) * 512); f.write(table)
        for c, b in blobs: f.seek((data + c - 2) * 512); f.write(b)
    os.rename(tmp, out); return count[0]

def used(path):
    """How much of the volume, from its beginning, has something in it (the rest needs not be written)."""
    with open(path, "rb") as f:
        b = f.read(512); rsv, n = struct.unpack("<HB", b[14:17]); spf = struct.unpack("<I", b[36:40])[0]; f.seek(512); free, nxt = struct.unpack("<II", f.read(512)[488:496]); return (rsv + n * spf + nxt - 2) * 512

if __name__ == "__main__":
    os.chdir(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))); B = "build/cheetah"; o = B + "/system/start.fat"
    print(make(o, B + "/efi/BOOTX64.EFI", B + "/mach_kernel.power105", "build/wifi/firmware"), "files on the start volume,", used(o), "bytes used")
