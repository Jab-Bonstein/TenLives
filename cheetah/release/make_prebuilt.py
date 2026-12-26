#!/usr/bin/env python3
"""prebuilt/: everything of TenLives that has to be compiled, compiled on the developer's Mac, so that a build needs no compiler (Dec 25: minutes less,
and hundreds of MB of memory). All of it is our own or open source: nothing made from Apple's disc is in here.

  host/     small tools for the user's Mac, Apple silicon and Intel: tx (the translator), translate-app, fwcutter, unpax, webbridge (makes its certificate), upscale
  rt/       the runtime every translated program carries
  files/    our finished programs for the new system, under the names build_release.py's OWN list has for them
  kernel/   the kernel in two parts, joined on the user's Mac (kernel_parts.py)
usage: make_prebuilt.py        (in the project; make_kit.py calls it. Only what is older than its sources is made again)"""
import glob, hashlib, lzma, os, shutil, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT); sys.path.insert(0, ROOT + "/cheetah/release"); sys.dont_write_bytecode = True
import build_release as br, kernel_parts
P = "prebuilt"; ARCH = ["-arch", "arm64", "-arch", "x86_64", "-mmacosx-version-min=11.0"]
def run(*c, **k): subprocess.run(c, check=True, **k)
def old(t, *src): return not os.path.isfile(t) or any(os.path.getmtime(x) > os.path.getmtime(t) for g in src for x in glob.glob(g, recursive=True))
def put(a, b):
    os.makedirs(os.path.dirname(b), exist_ok=True)
    if not os.path.isfile(b) or open(a, "rb").read() != open(b, "rb").read(): shutil.copyfile(a, b)
    os.chmod(b, 0o755)


def main():
    H = P + "/host"; T = "third_party/b43-fwcutter/"; os.makedirs(H, exist_ok=True)
    run("zsh", "tools/recomp/native/build.sh"); put("tools/recomp/native/bin/tx", H + "/tx")
    for o in glob.glob("tools/recomp/native/bin/rt/*.o"): put(o, f"{P}/rt/{os.path.basename(o)}")
    if old(H + "/translate-app", "cheetah/translate/*.[ch]", "runtime/xlat_emit.c", "runtime/rt.h"): run("clang", *ARCH, "-O2", "-w", '-DPPCX_DIR="."', "cheetah/translate/translate.c", "-o", H + "/translate-app")
    if old(H + "/unpax", "tools/recomp/native/unpax.c"): run("clang", *ARCH, "-O2", "-w", "tools/recomp/native/unpax.c", "-lz", "-o", H + "/unpax")
    if old(H + "/fwcutter", T + "*.[ch]"): run("clang", *ARCH, "-O2", "-w", "-DFWCUTTER_VERSION_=019", '-DFWCUTTER_VERSION="019"', T + "fwcutter.c", T + "md5.c", "-o", H + "/fwcutter")
    if old(H + "/upscale", "cheetah/setup/upscale.c"):		# three versions in one file, macOS starts the right one: Apple silicon, Intel from 2013 on (x86_64h: AVX2), older Intel (the 2013 Mac Pro, OpenCore)
        A = ("arm64", "x86_64", "x86_64h"); [run("clang", "-arch", x, "-mmacosx-version-min=11.0", "-O3", "-w", "cheetah/setup/upscale.c", "-o", f"{H}/upscale.{x}") for x in A]
        run("lipo", "-create", *(f"{H}/upscale.{x}" for x in A), "-output", H + "/upscale"); [os.remove(f"{H}/upscale.{x}") for x in A]
    if old(H + "/webbridge", "webbridge/*.[ch]", "webbridge/engine/*", "third_party/cacert/cacert.pem"):
        run("zsh", "webbridge/build.sh", "host", env=dict(os.environ, WB_HOSTARCH=" ".join(ARCH), WB_HOSTOUT=ROOT + "/build/webbridge/host-universal")); put("build/webbridge/host-universal/webbridge", H + "/webbridge")
    if not os.path.isfile(br.KERNEL): os.makedirs(os.path.dirname(br.KERNEL), exist_ok=True); shutil.copyfile(kernel_parts.O + "mach_kernel", br.KERNEL)	# a fresh checkout: the kernel that was just built
    for what, f, cmd in br.old_parts():
        if f in br.MADEHERE and not os.path.isdir(br.FULL): continue		# (needs somebody's own disc; the app makes it there)
        print("making", what, flush=True); os.makedirs(os.path.dirname(f), exist_ok=True); run(*cmd, stdout=subprocess.DEVNULL); os.utime(f)
    for what, f, *_ in br.OWN:
        if f not in br.MADEHERE: put(f, f"{P}/files/{f}")
    K = P + "/kernel"; want = hashlib.sha1(open(br.KERNEL, "rb").read()).hexdigest()
    if not os.path.isfile(K + "/kernel.sha1") or open(K + "/kernel.sha1").read().strip() != want:
        kernel_parts.make(K)
        if open(K + "/kernel.sha1").read().strip() != want: sys.exit("build/xnu124 is not " + br.KERNEL)
    for x in glob.glob(H + "/*"): run("strip", "-x", x, stderr=subprocess.DEVNULL); run("codesign", "-f", "-s", "-", x, stderr=subprocess.DEVNULL)
    print(f"{P}: {sum(os.path.getsize(d + '/' + f) for d, _, fs in os.walk(P) for f in fs) / 1e6:.0f} MB")


if __name__ == "__main__": main()
