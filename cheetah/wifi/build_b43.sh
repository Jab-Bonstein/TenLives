#!/bin/zsh
# Build the Broadcom SoftMAC Wi-Fi part (Linux b43 + bcma + ssb on lkc / mac80211_lite, plus b43_net.c on net80211)
# into build/wifi/b43_module.o, linked into the kernel next to athn_module.o.   usage: cheetah/wifi/build_b43.sh [-k]
ROOT=${0:A:h:h:h}; S=$ROOT/src/xnu-124.7/iokit/Drivers/wifi/b43; A=$ROOT/src/xnu-124.7/iokit/Drivers/wifi/athn
O=$ROOT/build/wifi/b43; mkdir -p $O
BASE=(-ffile-prefix-map=$ROOT=/cheetah -target i386-apple-macos10.3 -std=gnu11 -ffreestanding -fno-builtin -nostdinc -fno-pic -mno-sse -mno-sse2
      -mno-mmx -fno-stack-protector -fno-common -fno-strict-aliasing -fwrapv -fno-asynchronous-unwind-tables -Os -w -Wno-error
      -Werror=implicit-function-declaration -Werror=incompatible-pointer-types -Werror=int-conversion)
LINUX=(-I$S/include -I$S -include $S/lkc.h -D__KERNEL__)
SRCS=()
for f in $(sed -n 's/^b43: //p' $S/SOURCES); do SRCS+=($S/b43/$f); done
for f in $(sed -n 's/^bcma: //p' $S/SOURCES); do SRCS+=($S/bcma/$f); done
for f in $(sed -n 's/^ssb: //p' $S/SOURCES); do SRCS+=($S/ssb/$f); done
SRCS+=($S/lkc.c(N) $S/mac80211_lite.c(N))
fail=0; objs=(); : > $O/allerr.txt
for f in $SRCS; do
  o=$O/${${f#$S/}//\//_}.o; objs+=$o
  [[ $o -nt $f && $o -nt $S/lkc.h && $o -nt $S/mac80211_lite.h && $o -nt $S/skbuff_lite.h ]] && continue
  if ! clang $BASE $LINUX -c $f -o $o 2> $O/err.txt; then
    fail=1; echo "== ${f#$S/} ($(grep -c 'error:' $O/err.txt) errors)"; grep "error:" $O/err.txt | sed "s#$S/##" >> $O/allerr.txt
    [[ $1 == -k ]] || exit 1
  fi
done
# the net80211 side (OpenBSD environment, shared athc layer)
if [[ -f $S/b43_net.c ]]; then
  o=$O/b43_net.o; objs+=$o
  clang $BASE -I$A -c $S/b43_net.c -o $o 2> $O/err.txt || { fail=1; echo "== b43_net.c"; grep "error:" $O/err.txt | sed "s#$S/##" >> $O/allerr.txt; }
fi
(( fail )) && { echo '-- unique errors:'; sed 's/^[^:]*:[0-9]*:[0-9]*: //' $O/allerr.txt | sort | uniq -c | sort -rn | head -${B43_MAXERR:-80}; exit 1; }
$ROOT/hosttools/bin/ld -static -r -arch i386 -o $ROOT/build/wifi/b43_module.o $objs && echo "module: $ROOT/build/wifi/b43_module.o"
