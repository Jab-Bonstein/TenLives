#!/bin/zsh
# Build wifipower for Cheetah x86 -> build/cheetah/remote/wifipower 
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/remote; mkdir -p $O
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH)
clang ${T386[@]} cheetah/remote/wifipower.c -o $O/wifipower.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/wifipower_compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/wifipower_tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/wifipower_crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/wifipower --entry start $O/wifipower_crt.o $O/wifipower.o $O/wifipower_compat.o $O/wifipower_tinylibc.o || exit 1
echo "built $O/wifipower"
