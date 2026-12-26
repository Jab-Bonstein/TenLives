#!/usr/bin/env python3
"""Puts the Happy Mac of the user's own Mac OS X 10.0.3 disc into TenLives' boot loader (which is ours, and comes without any picture).
usage: make_loader.py BootX blank-loader out      BootX: /System/Library/CoreServices/BootX of the disc"""
import hashlib, os, struct, sys
IMAGE, PALETTE, SHA1 = 0x18ce0, 0x13e62, "118dea318f895bcf844aeb2b9094deb4f597b152"		# where 10.0.3's BootX has the 32x32 icon and its 256 colours
TAG = b"TENLIVES-HAPPY1\0"

def loader(bootx, blank):
    at = blank.find(TAG)
    if at < 0 or blank.find(TAG, at + 1) >= 0: raise SystemExit("the loader has no place for the boot icon")
    if hashlib.sha1(bootx).hexdigest() != SHA1: return blank, False		# another version: a plain gray screen, everything else works
    pal = [bootx[PALETTE + 3 * i:PALETTE + 3 * i + 3] for i in range(256)]
    px = b"".join(struct.pack("<I", int.from_bytes(pal[c], "big")) for c in bootx[IMAGE:IMAGE + 1024])
    out = bytearray(blank); out[at + 16:at + 20 + len(px)] = struct.pack("<I", 1) + px
    return bytes(out), True

if __name__ == "__main__":
    b, ok = loader(open(sys.argv[1], "rb").read(), open(sys.argv[2], "rb").read())
    with open(sys.argv[3] + ".tmp", "wb") as f: f.write(b)
    os.replace(sys.argv[3] + ".tmp", sys.argv[3]); print("loader:", "with the disc's Happy Mac" if ok else "without a picture (another BootX)")
