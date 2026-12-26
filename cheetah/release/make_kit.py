#!/usr/bin/env python3
"""The kit: everything the Build needs and that may come with TenLives (BUNDLING.md), copied from the project to a folder of its own.
Only what is listed here is copied. A file that is also on Apple's disc (same contents) stops it, so nothing of Apple's can slip in.

Nothing in it has to be compiled any more (prebuilt/, Dec 25): the sources are in the project, a user's Mac needs no compiler.
usage: make_kit.py DEST [--as-is]     --as-is: prebuilt/ as it is;            DEST is made anew; a build/ and sysroot/ already in it (a test build) stay"""
import hashlib, os, re, shutil, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT)
KIT = """
cheetah/release/{build_release,stage_system,build_installer,textpatches,libs_id,hfsowners,kernel_parts,app_check,app_macho,hfsread,olddmg,vise,write_disk,fastwrite,start_volume,evenbar}.py
cheetah/release/*.json cheetah/release/app_index.json.gz cheetah/release/files/*
cheetah/translate.py cheetah/{recomp.list,shared-libraries.txt} cheetah/cfm/containers.txt cheetah/hd-relink/relink_map.json cheetah/hints/**
cheetah/setup/{make_film.py,compare.py,film.net.xz} cheetah/efi/{make_loader.py,BOOTX64.blank.EFI} cheetah/loginwatch/{tenlives-keep,LoginWatch,StartupParameters.plist}
cheetah/{nettime,airport,startupitems}/** cheetah/assets/boot/* cheetah/wifi/firmware.json webbridge/tenlives-dnsfirst webbridge/text/mac_fonts.py
tools/{ld386,arlib}.py tools/ppcx/make_launcher.py tools/lionart/** tools/iecerts/** tools/ffmpeg/** tools/unar/** prebuilt/**
"""
SKIP = re.compile(r"(/\.git/|/\.git$|\.pre-|__pycache__|\.DS_Store$|\.dSYM/|\.pyc$|\.log$|\.rej$|\.orig$|/\.venv/|^runtime/ipod_|^webbridge/(tests?|samples|shots|install_drive)|\.old-|~$|^src/.*/BUILD/|\.xcuserstate$)")
OBJ = re.compile(r"\.(o|dylib|cpo|d)$")

def braces(p):
    m = re.search(r"\{([^{}]*)\}", p)
    return [q for x in m[1].split(",") for q in braces(p[:m.start()] + x + p[m.end():])] if m else [p]
def files():
    import glob
    out = set(); empty = []
    for pat in KIT.split():
        for p in braces(pat):
            n = 0
            if p.endswith("/**"):
                for d, ds, fs in os.walk(p[:-3]):
                    ds[:] = [x for x in ds if not SKIP.search(d + "/" + x + "/")]
                    for f in fs: q = d + "/" + f; n += 1; SKIP.search(q) or OBJ.search(q) and not q.startswith(("prebuilt/", "cheetah/hints/")) or out.add(q)
            else:
                for q in glob.glob(p):
                    if os.path.isfile(q): n += 1; SKIP.search(q) or out.add(q)
            if not n: empty.append(p)
    return sorted(out), empty

def sha(p): return hashlib.sha1(open(p, "rb").read()).digest()
def of_apple():
    """contents of every file of the disc and of the installed system"""
    sizes = {}
    for top in ("sysroot/cheetah-10.0.3-full", "sysroot/cheetah-10.0.3"):
        for d, _, fs in os.walk(top):
            for f in fs:
                p = d + "/" + f
                if os.path.isfile(p) and not os.path.islink(p): s = os.path.getsize(p); s > 40 and sizes.setdefault(s, []).append(p)
    return sizes

if __name__ == "__main__":
    import gzip, lzma, subprocess
    if "--as-is" not in sys.argv: subprocess.run([sys.executable, "-I", "cheetah/release/make_prebuilt.py"], check=True)
    dest = os.path.abspath(sys.argv[1]); fs, empty = files(); apple = of_apple(); bad = []; personal = []
    if empty: print("nothing there for:", *empty)
    for p in fs:
        s = os.path.getsize(p)
        if os.path.islink(p): continue
        h = sha(p) if s in apple else None
        q = next((x for x in apple.get(s, ()) if sha(x) == h), None)
        if q: bad.append((p, q.split("/", 2)[2]))
        b = open(p, "rb").read()
        if p.endswith((".xz", ".gz")): b = (lzma if p.endswith(".xz") else gzip).decompress(b)		# a packed file can carry the name too
        if re.search(os.path.basename(os.path.expanduser("~")).encode(), b): personal.append(p)
    if bad: print(f"also on Apple's disc ({len(bad)}):", *(f"\n  {a}  =  {b}" for a, b in bad[:40]))
    if personal: print(f"names this Mac or its owner ({len(personal)}):", *("\n  " + p for p in personal[:40]))
    if "--force" not in sys.argv and (bad or personal): sys.exit("not made")
    for x in os.listdir(dest) if os.path.isdir(dest) else []:
        if x not in ("build", "sysroot"): shutil.rmtree(dest + "/" + x) if os.path.isdir(dest + "/" + x) else os.unlink(dest + "/" + x)
    for p in fs:
        os.makedirs(os.path.dirname(dest + "/" + p), exist_ok=True); shutil.copy2(p, dest + "/" + p, follow_symlinks=False)
    sys.path.insert(0, "cheetah/release"); sys.dont_write_bytecode = True; import licenses; open(dest + "/LICENSES.txt", "w").write(licenses.make())
    print(f"{len(fs)} files, {sum(os.path.getsize(p) for p in fs if not os.path.islink(p)) / 1e6:.0f} MB -> {dest}")
