#!/bin/zsh
# Builds tlinstall: build/cheetah/tools/tlinstall (Cheetah, i386) and build/cheetah/tools/tlinstall.host (this Mac, for tests).
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/tools; mkdir -p $O/o
NOW=$(date +%s); T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH -DBUILD_UNIX=$NOW)
clang ${T386[@]} cheetah/release/tlinstall.c -o $O/o/tlinstall.o || exit 1
clang ${T386[@]} webbridge/wb_compat.c -o $O/o/compat.o || exit 1
clang ${T386[@]} runtime/i386/tinylibc.c -o $O/o/tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c runtime/i386/tiny_crt_darwin1.s -o $O/o/crt.o || exit 1
python3 -I tools/ld386.py --thread-flavor -1 -o $O/tlinstall --entry start $O/o/crt.o $O/o/tlinstall.o $O/o/compat.o $O/o/tinylibc.o || exit 1
clang -O2 -Wall -Wno-unused-function -Iwebbridge cheetah/release/tlinstall.c -o $O/tlinstall.host || exit 1
ls -la $O/tlinstall $O/tlinstall.host
