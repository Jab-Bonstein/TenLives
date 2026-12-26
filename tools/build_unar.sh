#!/bin/zsh
# TenLives' own copy of unar (The Unarchiver's command line tool), which opens StuffIt and other old Mac archives for the app checker
# (cheetah/release/app_check.py). LGPL 2.1 or later, source unchanged: the two archives named below, from the project's own GitHub pages.
# usage: tools/build_unar.sh  -> tools/unar/unar (Apple silicon + Intel, macOS 11 and later)
# Compiled directly: Xcode 27 refuses anything before macOS 12, its compiler does not. The files to compile are read from the project itself.
set -e
ROOT=${0:A:h:h}; cd $ROOT; D=third_party/dl-unar; OUT=tools/unar; W=build/unar; MIN=11.0
X=1.10.8 XS=652953d7988b3c33f4f52b61c357afd1a7c2fc170e5e6e2219f4432b0c4cd39f; U=1.1 US=8e8532111d0163628eb828a60d67b53133afad3f710b1967e69d3b8eee28a811
sha() { shasum -a 256 $1 | cut -d' ' -f1 }
[[ $(sha $D/XADMaster.tar.gz) == $XS && $(sha $D/universal-detector.tar.gz) == $US ]] || { echo "error: $D does not have the project's own files"; exit 1; }
rm -rf $W; mkdir -p $W/src $W/o $W/inc $OUT; tar -xzf $D/XADMaster.tar.gz -C $W/src; tar -xzf $D/universal-detector.tar.gz -C $W/src		# always from the archives
ln -s ../src/universal-detector-$U $W/inc/UniversalDetector
ln -s universal-detector-$U $W/src/UniversalDetector				# XADString.m asks for ../UniversalDetector/
/usr/bin/python3 -I - $W/src/XADMaster-$X/XADMaster.xcodeproj libXADMaster.a,unar $W/src/universal-detector-$U/UniversalDetector.xcodeproj libUniversalDetector.a > $W/files <<'P'
import json, os, subprocess, sys
for proj, names in zip(sys.argv[1::2], sys.argv[2::2]):
    O = json.loads(subprocess.run(["plutil", "-convert", "json", "-o", "-", proj + "/project.pbxproj"], capture_output=True, check=True).stdout)["objects"]; up = {c: k for k, v in O.items() for c in v.get("children", [])}
    def path(i):
        p = []
        while i in O:
            if O[i].get("path"): p.insert(0, O[i]["path"])
            if O[i].get("sourceTree") not in ("<group>", None): break
            i = up.get(i)
        return "/".join(p)
    for t in O.values():
        if t["isa"] == "PBXNativeTarget" and t["name"] in names.split(","):
            for p in t["buildPhases"]:
                if O[p]["isa"] == "PBXSourcesBuildPhase":
                    for b in O[p]["files"]:
                        f = os.path.dirname(proj) + "/" + path(O[b]["fileRef"])
                        if not os.path.isfile(f): sys.exit("missing: " + f)
                        print(f)
P
cat > $W/one.sh <<E
f=\$1; o=$W/o/\$(print -r -- \${f#$W/src/} | tr '/ ' '__').o
x=(-arch arm64 -arch x86_64 -mmacosx-version-min=$MIN -O2 -w -fno-objc-arc -fno-common -I$W/inc -I$W/src/XADMaster-$X -Wno-builtin-macro-redefined '-D__DATE__="Dec 25 2026"')
case \$f in *.cpp) x+=(-std=gnu++11 -stdlib=libc++);; *XADMaster*.m) x+=(-std=gnu99 -include $W/src/XADMaster-$X/XADMaster_Prefix.pch);; *) x+=(-std=gnu99);; esac
nice -n 15 xcrun clang \$x -c \$f -o \$o
E
xargs -n 1 -P ${JOBS:-6} zsh $W/one.sh < $W/files > $W/log 2>&1 || { command grep -m 8 "error:" $W/log; exit 1; }
xcrun clang++ -arch arm64 -arch x86_64 -mmacosx-version-min=$MIN -ObjC -Wl,-dead_strip $W/o/*.o -o $OUT/unar -framework Foundation -framework Carbon -lbz2 -lz
strip -x $OUT/unar 2>/dev/null; codesign -f -s - $OUT/unar 2>/dev/null; cp $W/src/XADMaster-$X/LICENSE $OUT/COPYING.LGPLv2.1
cat > $OUT/README.txt <<R
This is unar $X, the command line tool of The Unarchiver (https://theunarchiver.com/command-line), compiled by TenLives. It is a separate program
that TenLives starts. License: GNU Lesser General Public License 2.1 or later (COPYING.LGPLv2.1). The source is unchanged:
https://github.com/MacPaw/XADMaster/archive/refs/tags/v$X.tar.gz  (SHA-256 $XS)
https://github.com/MacPaw/universal-detector/archive/refs/tags/$U.tar.gz  (SHA-256 $US)
TenLives' releases carry a copy of these files. How it was compiled: tools/build_unar.sh. You may put your own unar in its place.
R
print "$OUT/unar: $(lipo -archs $OUT/unar), $(stat -f %z $OUT/unar) bytes, macOS $(vtool -show-build $OUT/unar | awk '/minos/{print $2}' | sort -u | tr '\n' ' ')"; rm -rf $W
