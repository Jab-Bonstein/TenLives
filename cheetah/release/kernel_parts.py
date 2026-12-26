#!/usr/bin/env python3
"""The kernel in two parts that come with TenLives already compiled, and are joined on the user's own Mac (the last step of building a kernel, seconds
instead of five minutes): Apple's open source with our changes (APSL), and Linux' Broadcom Wi-Fi drivers (GPL). The two licenses do not allow one
finished program with both to be passed on; each part with its own sources is fine, and what somebody joins for themselves is theirs.

usage: kernel_parts.py make DIR       from build/xnu124 (after tools/xnu124_make.sh all): DIR/{darwin-1,wifi-gpl,darwin-2}.a.xz + sha1 of the finished kernel
       kernel_parts.py join DIR OUT"""
import hashlib, lzma, os, shutil, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); sys.path.insert(0, ROOT + "/tools"); sys.dont_write_bytecode = True
import arlib
O = ROOT + "/build/xnu124/obj/RELEASE_I386/"; NAMES = ("darwin-1.a", "wifi-gpl.a", "darwin-2.a")


def make(d):
    gpl = {hashlib.sha1(b).digest() for m in ("b43", "b43n") for _, b in arlib.read_members(f"{ROOT}/build/wifi/{m}_module.o")}
    parts = [[], [], []]; k = 0
    for c in ("osfmk/RELEASE/osfmk", "bsd/RELEASE/bsd", "iokit/RELEASE/iokit", "pexpert/RELEASE/pexpert", "libkern/RELEASE/libkern", "libsa/RELEASE/libsa", "kernel_vers", None):
        for n, b in arlib.read_members(f"{O}{c}.o" if c else ROOT + "/hosttools/lib/libcc_kext.a"):
            w = hashlib.sha1(b).digest() in gpl
            if w and k == 0: k = 1
            if not w and k == 1: k = 2
            if w and k == 2: sys.exit(n + ": the drivers are not next to each other")
            parts[k].append((n, b))
    if k != 2: sys.exit("no Wi-Fi drivers in this kernel")
    os.makedirs(d, exist_ok=True)
    for n, m in zip(NAMES, parts): arlib.write_archive(f"{d}/{n}", m); b = open(f"{d}/{n}", "rb").read(); open(f"{d}/{n}.xz", "wb").write(lzma.compress(b, preset=6)); os.unlink(f"{d}/{n}")
    open(d + "/kernel.sha1", "w").write(hashlib.sha1(open(O + "mach_kernel", "rb").read()).hexdigest() + "\n"); join(d, d + "/.test"); os.unlink(d + "/.test"); print(*(f"{n}: {len(m)} objects, {os.path.getsize(d + '/' + n + '.xz') / 1e6:.1f} MB" for n, m in zip(NAMES, parts)), sep="\n")


def join(d, out):
    w = out + ".parts"; os.makedirs(w, exist_ok=True)
    for n in NAMES:
        with lzma.open(f"{d}/{n}.xz") as a, open(f"{w}/{n}", "wb") as b: shutil.copyfileobj(a, b, 1 << 20)
    r = subprocess.run([sys.executable, "-I", ROOT + "/tools/ld386.py", "-o", out + ".tmp", "--no-pagezero", "--symtab", "--allow-multiple", "--gcc3-ctors", "--base", "0x100000", "--entry", "_pstart"] + [f"{w}/{n}" for n in NAMES], capture_output=True, text=True)
    shutil.rmtree(w)
    if r.returncode: sys.exit(r.stdout + r.stderr)
    if hashlib.sha1(open(out + ".tmp", "rb").read()).hexdigest() != open(d + "/kernel.sha1").read().strip(): sys.exit("the joined kernel is not the tested one")
    if os.path.exists(out + ".tmp.map"): os.unlink(out + ".tmp.map")		# the linker's list of addresses
    os.chmod(out + ".tmp", 0o755); os.replace(out + ".tmp", out)


if __name__ == "__main__": (make if sys.argv[1] == "make" else join)(*sys.argv[2:])
