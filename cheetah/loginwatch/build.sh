#!/bin/zsh
# Build tenlives-loginwatch for Cheetah x86 -> build/cheetah/loginwatch/tenlives-loginwatch
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/loginwatch; mkdir -p $O
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH)
clang ${T386[@]} cheetah/loginwatch/loginwatch.c -o $O/loginwatch.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/tenlives-loginwatch --entry start $O/crt.o $O/loginwatch.o $O/compat.o $O/tinylibc.o || exit 1
echo "built $O/tenlives-loginwatch"
