#!/bin/zsh
# Build wifijoin for Cheetah x86 -> build/cheetah/remote/wifijoin (install setuid root at /usr/bin/wifijoin)
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/remote; mkdir -p $O
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH)
clang ${T386[@]} cheetah/remote/wifijoin.c -o $O/wifijoin.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/wifijoin_compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/wifijoin_tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/wifijoin_crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/wifijoin --entry start $O/wifijoin_crt.o $O/wifijoin.o $O/wifijoin_compat.o $O/wifijoin_tinylibc.o || exit 1
echo "built $O/wifijoin"
