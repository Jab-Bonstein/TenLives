#!/usr/bin/env python3
"""The welcome film of Setup Assistant, sharper and smoother: made on the user's own Mac, any Mac, from the film on their own Mac OS X disc. The
film is Apple's, so neither the pictures nor the sound may ever be in the repository or in a download.
usage: python3 -B cheetah/setup/make_film.py [--out DIR]
Apple's film: 400x300, 30 pictures a second, 24 s of it used. Ours: 800x600 (what its window shows on the screen), 60 a second. ffmpeg (tools/ffmpeg)
only decodes it; upscale (cheetah/setup/upscale.c) does the rest with film.net.xz: two small networks of ours and the motion as numbers, both only
for this film, which is why its checksum is looked at. The other languages only hold the pictures that differ (the sentence at the end).
The sound is Apple's uncompressed original at the sound chip's own 44.1 kHz, nothing added."""
import lzma, os, shutil, subprocess, sys, zlib, concurrent.futures as cf
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT)
OUT = sys.argv[sys.argv.index("--out") + 1] if "--out" in sys.argv else "build/cheetah/setup/film"; WORK = "build/cheetah/setup/work"; FULL = "sysroot/cheetah-10.0.3-full"
RES = FULL + "/System/Library/PrivateFrameworks/SetupAssistant.framework/Versions/A/Resources/"
SUMS = {'English': '58a8c0fd', 'Dutch': 'd0644044', 'French': '7516c3f9', 'German': 'bc0af21c', 'Italian': 'f00948bc', 'Japanese': '4608e3e4', 'Spanish': '41be9382'}		# of the pictures as ffmpeg decodes them
FF = [os.path.abspath("tools/ffmpeg/ffmpeg"), "-v", "error", "-nostdin", "-y"]
def run(*a, **k):
    r = subprocess.run(a, stderr=subprocess.PIPE, text=True, **k)
    if r.returncode: sys.exit(f"failed: {' '.join(a)[:200]}\n{r.stderr[-600:]}")
def decode(l):		# (the languages: from picture 588 to 698, all that is needed)
    f = f"{WORK}/raw_{l}.yuv"; run(*FF, "-i", f"{RES}{l}.lproj/intro.mov", "-vf", "trim=" + ("end_frame=806" if l == "English" else "start_frame=588:end_frame=699"), "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "yuv410p", f); c = 0
    with open(f, "rb") as i:
        while b := i.read(1 << 20): c = zlib.crc32(b, c)
    if f"{c:08x}" != SUMS[l]: sys.exit(f"another welcome film than the one of Mac OS X 10.0 ({l}: {c:08x})")
shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK); os.makedirs(OUT, exist_ok=True)
try:
    print("@0.000 Preparing the welcome video", flush=True)
    run(*FF, "-i", FULL + "/Applications/Utilities/SetupAssistant.app/Contents/Resources/intro-sound.aiff", "-af", "aresample=44100:filter_size=256:phase_shift=14:cutoff=0.995:osf=s16:dither_method=triangular_hp", "-c:a", "pcm_s16be", OUT + "/intro-sound.aiff")
    with cf.ThreadPoolExecutor(3) as ex: list(ex.map(decode, SUMS))
    with lzma.open("cheetah/setup/film.net.xz") as i, open(WORK + "/film.net", "wb") as o: shutil.copyfileobj(i, o)
    run("prebuilt/host/upscale", WORK + "/film.net", WORK, OUT)
finally: shutil.rmtree(WORK, ignore_errors=True)
