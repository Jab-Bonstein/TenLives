#!/usr/bin/env python3
"""Every license notice of what comes with TenLives, in one text. usage: licenses.py OUT.txt   (make_kit.py calls it)"""
import os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.chdir(ROOT)
def text(p): return open(p, encoding="utf8", errors="replace").read().strip()
def comment(p, start, end="*/"):			# the notice at the head of a source file
    s = text(p); i = s.index(start); s = s[i:s.index(end, i)]; return re.sub(r"(?m)^[ \t]*\*[ \t]?", "", s).strip()
MIT = '''Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.'''
def holders(p): return "\n".join(sorted({m.strip(" */") for m in re.findall(r"(?im)^.*copyright \(c\).*$", text(p)) if len(m) < 120}))
def bsd_heads():						# the Ethernet and Wi-Fi files of OpenBSD carry their notices themselves
    out = {}
    for top in ("src/xnu-124.7/iokit/Drivers/wifi/athn", "third_party/openbsd-net"):
        for d, _, fs in os.walk(top):
            for f in sorted(fs):
                if not f.endswith((".c", ".h")) or ".pre-" in f: continue
                s = open(os.path.join(d, f), encoding="latin1").read(6000)
                m = re.search(r"/\*(?:(?!\*/).)*?Copyright \(c\)(?:(?!\*/).)*?\*/", s, re.S)
                if m: out.setdefault(re.sub(r"(?m)^[ \t]*\*[ \t]?", "", m[0].strip("/*")).strip(), []).append(f)
    return "\n\n".join(", ".join(v) + ":\n" + k for k, v in out.items())
PARTS = [
    ("Darwin 1.3 kernel (xnu 124.7) and IOAudioFamily, changed by TenLives", "Apple Public Source License 1.1. The changed source comes with TenLives.", lambda: text("src/xnu-124.7/APPLE_LICENSE")),
    ("bootstrap_cmds (config, migcom), decomment, relpath: tools that build the kernel", "Apple Public Source License; see above.", lambda: ""),
    ("Linux b43 and b43-next Wi-Fi drivers", "GNU General Public License 2. The source comes with TenLives; the finished driver is compiled on your Mac.", lambda: text("third_party/b43-next/LICENSE")),
    ("b43-fwcutter", "BSD", lambda: text("third_party/b43-fwcutter/COPYING")),
    ("OpenBSD Wi-Fi and Ethernet drivers", "ISC and BSD", bsd_heads),
    ("BearSSL", "MIT", lambda: text("third_party/dl-bearssl/bearssl-0.6/LICENSE.txt")),
    ("QuickJS-ng", "MIT", lambda: holders("third_party/dl-quickjs/quickjs-amalgam.c") + "\n\n" + MIT),
    ("libwebp", "BSD", lambda: text("third_party/dl-libwebp/COPYING") + "\n\n" + text("third_party/dl-libwebp/PATENTS")),
    ("nanosvg", "zlib", lambda: text("third_party/dl-nanosvg/LICENSE.txt")),
    ("stb_image, stb_image_write", "MIT", lambda: "Copyright (c) 2017 Sean Barrett\n\n" + MIT),
    ("ffmpeg (tools/ffmpeg, a separate program that works on the welcome movie)", "GNU Lesser General Public License 2.1 or later. Unchanged; source and recipe: see tools/ffmpeg/README.txt.", lambda: text("tools/ffmpeg/README.txt") + "\n\n" + text("tools/ffmpeg/COPYING.LGPLv2.1")),
    ("unar, The Unarchiver's command line tool (tools/unar, a separate program that opens old archives)", "GNU Lesser General Public License 2.1 or later. Unchanged; source and recipe: see tools/unar/README.txt.", lambda: text("tools/unar/README.txt") + "\n\n" + text("tools/unar/COPYING.LGPLv2.1")),
    ("Tables of Brotli", "MIT", lambda: "Copyright (c) 2009, 2010, 2013-2016 by the Brotli Authors.\n\n" + MIT),
    ("Mozilla's list of certificate authorities (cacert.pem)", "Mozilla Public License 2.0", lambda: "This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.\nIf a copy of the MPL was not distributed with this file, You can obtain one at https://mozilla.org/MPL/2.0/."),
]
def make():
    out = ["TenLives is made with these works of others. Mac OS X, Internet Explorer and other programs of Apple and Microsoft do not come with\nTenLives: they are read from your own disc."]
    for name, kind, f in PARTS: out.append("=" * 100 + f"\n{name}\n{kind}\n" + "=" * 100 + "\n\n" + f())
    return "\n\n".join(x.rstrip() for x in out) + "\n"
if __name__ == "__main__":
    t = make(); open(sys.argv[1], "w").write(t); print(len(t.splitlines()), "lines")
