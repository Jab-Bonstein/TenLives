#!/bin/zsh
# Build netstat for Cheetah x86 -> build/cheetah/remote/netstat 
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/remote; mkdir -p $O
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -DCHEETAH)
clang ${T386[@]} cheetah/native/netstat.c -o $O/netstat.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/netstat_compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/netstat_tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/netstat_crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/netstat --entry start $O/netstat_crt.o $O/netstat.o $O/netstat_compat.o $O/netstat_tinylibc.o || exit 1
echo "built $O/netstat"
