#!/bin/zsh
# tiny.sh SOURCE.c OUT [clang options]: one small native program for Cheetah x86 (our own little C library, nothing of Apple's)
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/${2:h}; N=${2:t}; W=$O/.o-$N; mkdir -p $W
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH ${@:3})
clang ${T386[@]} $1 -o $W/main.o && clang ${T386[@]} webbridge/wb_compat.c -o $W/compat.o && clang ${T386[@]} runtime/i386/tinylibc.c -o $W/tinylibc.o &&
clang -target i386-apple-macos10.4 -c runtime/i386/tiny_crt_darwin1.s -o $W/crt.o &&
python3 -I tools/ld386.py --thread-flavor -1 -o $O/$N --entry start $W/crt.o $W/main.o $W/compat.o $W/tinylibc.o || exit 1
echo "built $2"
