#!/bin/zsh
# Build nettime for Cheetah x86 (build/cheetah/remote/nettime) and for this Mac (build/cheetah/remote/host/nettime).
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/remote; mkdir -p $O/host
NOW=$(date +%s)
clang -O1 -Wall -Wno-unused-function -I$ROOT/webbridge -DBUILD_UNIX=$NOW cheetah/remote/nettime.c -o $O/host/nettime || exit 1
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH -DBUILD_UNIX=$NOW)
clang ${T386[@]} cheetah/remote/nettime.c -o $O/nettime.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/nettime_compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/nettime_tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/nettime_crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/nettime --entry start $O/nettime_crt.o $O/nettime.o $O/nettime_compat.o $O/nettime_tinylibc.o || exit 1
echo "built $O/nettime and $O/host/nettime"
