#!/bin/zsh
# Build the LaunchCFMApp dispatcher for Cheetah x86 -> build/cheetah/cfmlaunch/LaunchCFMApp (installed over
# Carbon.framework/Versions/A/Support/LaunchCFMApp; the translated launchers sit next to it as .ie/.dec19/.media)
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/cfmlaunch; mkdir -p $O
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH)
clang ${T386[@]} cheetah/cfmlaunch/cfmlaunch.c -o $O/cfmlaunch.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/LaunchCFMApp --entry start $O/crt.o $O/cfmlaunch.o $O/compat.o $O/tinylibc.o || exit 1
echo "built $O/LaunchCFMApp"
