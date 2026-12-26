#!/bin/zsh
# Build tlfilm (the welcome film's player) for Cheetah x86 -> build/cheetah/setup/tlfilm (install at /usr/libexec/tenlives-film)
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/setup; mkdir -p $O
T386=(-target i386-apple-macos10.4 -c -O3 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH)
clang ${T386[@]} -mstackrealign cheetah/setup/tlfilm.c -o $O/tlfilm.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/tlfilm --entry start $O/crt.o $O/tlfilm.o $O/compat.o $O/tinylibc.o || exit 1
echo "built $O/tlfilm"
