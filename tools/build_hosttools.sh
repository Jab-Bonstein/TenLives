#!/bin/zsh
# The kernel build's own little helpers (Apple's bootstrap_cmds, APSL), compiled on this Mac: hosttools/bin/{config,migcom26,decomment,relpath}
cd ${0:A:h:h}; S=hosttools/src; B=${1:-hosttools/bin}; mkdir -p $B
CC=(clang -O1 -w -std=gnu89 -fcommon -D_FORTIFY_SOURCE=0 -Wno-error=return-mismatch -Wno-error=return-type -Wno-error=implicit-function-declaration -Wno-error=implicit-int -Wno-error=int-conversion -Wno-error=incompatible-pointer-types -Wno-error=incompatible-function-pointer-types)
$CC -DNeXT -DCMU -DLOCALARCHITECTURE -include $S/config/pre.h -I$S/config $S/config/*.c -o $B/config || exit 1
$CC -include $S/migcom26/pre.h -I$S/migcom26 $S/migcom26/*.c -o $B/migcom26 || exit 1
$CC $S/decomment.c -o $B/decomment && $CC $S/relpath.c -o $B/relpath || exit 1
# the 64-bit arithmetic the compiler asks for: hosttools/lib/libcc_kext.a
if [[ $B == hosttools/bin && ! -f hosttools/lib/libcc_kext.a ]]; then
  mkdir -p hosttools/lib hosttools/obj; hosttools/bin/kcc -O2 -c $S/cc_kext.c -o hosttools/obj/cc_kext.o || exit 1
  python3 -B -c 'import sys; sys.path.insert(0, "tools"); import arlib; arlib.write_archive("hosttools/lib/libcc_kext.a", [("cc_kext.o", open("hosttools/obj/cc_kext.o", "rb").read())])' || exit 1
fi
echo "kernel build helpers: 4"
