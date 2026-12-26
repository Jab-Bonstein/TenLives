#!/bin/zsh
# Build swapfiles for Cheetah x86 (build/cheetah/remote/swapfiles) and for this Mac (build/cheetah/remote/host/swapfiles).
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/remote; mkdir -p $O/host
NOW=$(date +%s)
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH -DBUILD_UNIX=$NOW)
clang ${T386[@]} cheetah/remote/swapfiles.c -o $O/swapfiles.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/swapfiles_compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/swapfiles_tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/swapfiles_crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/swapfiles --entry start $O/swapfiles_crt.o $O/swapfiles.o $O/swapfiles_compat.o $O/swapfiles_tinylibc.o || exit 1
echo "built $O/swapfiles and $O/host/swapfiles"
