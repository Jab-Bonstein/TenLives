#!/usr/bin/env python3
"""One picture of the welcome film as it is on the user's own Mac OS X disc, and the same picture upscaled: for "What's the difference?" in the app.
usage: python3 -I cheetah/setup/compare.py IMAGE OUTDIR      -> OUTDIR/before.bmp (400x300) and OUTDIR/after.jpg (800x600)
Made on the spot, on the user's Mac: the film is Apple's, so no picture of it comes with TenLives. A plain disc image is read without opening it."""
import contextlib, lzma, os, plistlib, shutil, signal, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT); sys.path.insert(0, ROOT + "/cheetah/release")
import hfsowners
PICTURE = 244			# "Welcome", all of it and standing still
FILM = "/System/Library/PrivateFrameworks/SetupAssistant.framework/Versions/A/Resources/English.lproj/intro.mov"; PAX = "Essentials.pax.gz"
IMAGE, OUT = sys.argv[1], os.path.abspath(sys.argv[2]); signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
with contextlib.suppress(OSError): os.nice(5)

def unpack(source, to):
    """the film out of Apple's archive; source: a function that gives it in pieces"""
    with open(to, "wb") as o: p = subprocess.Popen(["/usr/bin/tar", "-xqOf", "-", "." + FILM], stdin=subprocess.PIPE, stdout=o, stderr=subprocess.DEVNULL)
    with contextlib.suppress(BrokenPipeError):			# it stops as soon as it has the film
        for b in source(): p.stdin.write(b)
    with contextlib.suppress(BrokenPipeError): p.stdin.close()
    p.wait(); return os.path.getsize(to) > 1000

def straight():
    with open(IMAGE, "rb") as f:
        for at, n in P:
            f.seek(at)
            while n: b = f.read(min(n, 1 << 20)); n -= len(b); yield b

def opened():				# a compressed image has to be opened
    r = subprocess.run(["hdiutil", "attach", "-readonly", "-nobrowse", "-noverify", "-noautoopen", "-plist", IMAGE], capture_output=True); ents = plistlib.loads(r.stdout)["system-entities"]
    try:
        with open(next(e["mount-point"] for e in ents if e.get("mount-point")) + "/System/Installation/Packages/Essentials.pkg/Contents/Resources/" + PAX, "rb") as f:
            while True:
                b = f.read(1 << 20)
                if not b: break
                yield b
    finally: subprocess.run(["hdiutil", "detach", min((e["dev-entry"] for e in ents), key=len), "-quiet", "-force"])

T = tempfile.mkdtemp(prefix="tl-film-")
try:
    mov = "sysroot/cheetah-10.0.3-full" + FILM
    if not os.path.isfile(mov):
        mov = T + "/film.mov"
        try: P = hfsowners.pieces(IMAGE, PAX)
        except (SystemExit, Exception): P = None
        if not (P and unpack(straight, mov)) and not unpack(opened, mov): sys.exit("the welcome film was not found")
    r = subprocess.run([os.path.abspath("tools/ffmpeg/ffmpeg"), "-v", "error", "-nostdin", "-y", "-i", mov, "-vf", f"trim=start_frame={PICTURE - 1}:end_frame={PICTURE + 2}", "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "yuv410p", T + "/raw"], capture_output=True, text=True)
    if r.returncode: sys.exit("ffmpeg: " + r.stderr[-300:])
    with lzma.open("cheetah/setup/film.net.xz") as i, open(T + "/net", "wb") as o: shutil.copyfileobj(i, o)
    r = subprocess.run(["prebuilt/host/upscale", "--one", T + "/net", T + "/raw", str(PICTURE - 1), str(PICTURE), T + "/before.bmp", T + "/after.jpg"], capture_output=True, text=True)
    if r.returncode: sys.exit("upscale: " + r.stderr[-300:])
    os.makedirs(OUT, exist_ok=True)
    for n in ("before.bmp", "after.jpg"): shutil.copyfile(T + "/" + n, OUT + "/" + n + ".part"); os.replace(OUT + "/" + n + ".part", OUT + "/" + n)
finally: shutil.rmtree(T, ignore_errors=True)
