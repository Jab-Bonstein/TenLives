#!/bin/zsh
# Build the Cheetah Wi-Fi module (athn + net80211 + crypto + athc glue) into one relocatable object that the
# kernel's iokit component links: build/wifi/athn_module.o.  usage: cheetah/wifi/build_module.sh [-k]
ROOT=${0:A:h:h:h}; S=$ROOT/src/xnu-124.7/iokit/Drivers/wifi/athn; O=$ROOT/build/wifi; mkdir -p $O/obj
CF=(-ffile-prefix-map=$ROOT=/cheetah -target i386-apple-macos10.3 -std=gnu99 -ffreestanding -fno-builtin -nostdinc -fno-pic -mno-sse -mno-sse2 -mno-mmx
    -fno-stack-protector -fno-common -fno-strict-aliasing -fwrapv -fno-asynchronous-unwind-tables -Os -w
    -Wno-error -Werror=implicit-function-declaration -Werror=incompatible-pointer-types -I$S -I$S/bge)
SRCS=($S/athn.c $S/ar*.c $S/bwfm.c(N) $S/if_bwfm_pci.c(N) $S/athc.c(N) $S/athc_glue.c(N) $S/net80211/*.c(N) $S/crypto/*.c(N) $S/sys/subr_tree.c $S/bge/if_bge.c $S/bge/brgphy.c $S/bge/mii.c $S/bge/mii_physubr.c)
fail=0; objs=(); : > $O/obj/allerr.txt
for f in $SRCS; do
  o=$O/obj/${${f#$S/}//\//_}.o; objs+=$o
  [[ $o -nt $f && $o -nt $S/athc.h && $o -nt $S/bge/bge_compat.h ]] && continue
  if ! clang $CF -c $f -o $o 2> $O/obj/err.txt; then
    fail=1; echo "== ${f#$S/}"; grep "error:" $O/obj/err.txt | sed "s#$S/##; s#\.\./##g" >> $O/obj/allerr.txt
    [[ $1 == -k ]] || exit 1
  fi
done
(( fail )) && { echo '-- unique errors:'; sed 's/^[^:]*:[0-9]*:[0-9]*: //' $O/obj/allerr.txt | sort | uniq -c | sort -rn | head -${ATHC_MAXERR:-60}; exit 1; }
$ROOT/hosttools/bin/ld -static -r -arch i386 -o $O/athn_module.o $objs && echo "module: $O/athn_module.o"
