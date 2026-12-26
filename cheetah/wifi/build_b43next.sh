#!/bin/zsh
# Build b43-next's AC-PHY driver (BCM4360/4352, 2013-14 Macs) into build/wifi/b43n_module.o, on the b43 port's lkc /
# mac80211_lite (shared, not duplicated). Its global symbols get a b43nx_ prefix (generated rename.h, two passes) so they
# cannot collide with the mainline b43 / bcma in build/wifi/b43_module.o.   usage: cheetah/wifi/build_b43next.sh [-k]
ROOT=${0:A:h:h:h}; S=$ROOT/src/xnu-124.7/iokit/Drivers/wifi/b43n; L=$ROOT/src/xnu-124.7/iokit/Drivers/wifi/b43
O=$ROOT/build/wifi/b43n; mkdir -p $O
BASE=(-ffile-prefix-map=$ROOT=/cheetah -target i386-apple-macos10.3 -std=gnu11 -ffreestanding -fno-builtin -nostdinc -fno-pic -mno-sse -mno-sse2
      -mno-mmx -fno-stack-protector -fno-common -fno-strict-aliasing -fwrapv -fno-asynchronous-unwind-tables -Os -w -Wno-error
      -Werror=implicit-function-declaration -Werror=incompatible-pointer-types -Werror=int-conversion)
DEFS=(-DCONFIG_B43_NEXT_BCMA=1 -DCONFIG_B43_NEXT_PHY_AC=1 -DCONFIG_B43_NEXT_PCI_AUTOSELECT=1
      -DCONFIG_BCMN_HOST_PCI=1 -DCONFIG_BCMN_DRIVER_PCI=1 -DCONFIG_BCMN_BLOCKIO=1 -DLKC_B43NEXT=1)
[[ -f $O/rename.h ]] || : > $O/rename.h
LINUX=(-I$S/include -I$S -I$L/include -I$L -include $O/rename.h -include $L/lkc.h -include $S/compat/compat.h -D__KERNEL__ $DEFS)
SRCS=()
for f in $(sed -n 's/^b43-next: //p' $S/SOURCES); do SRCS+=($S/b43-next/$f); done
for f in $(sed -n 's/^bcma-next: //p' $S/SOURCES); do SRCS+=($S/bcma-next/$f); done
SRCS+=($L/lkc.c $L/mac80211_lite.c)		# its own copy of the Linux services, 6.18 mode (LKC_B43NEXT), renamed with it
build() {
  fail=0; objs=(); : > $O/allerr.txt
  for f in $SRCS; do
    o=$O/${${${f#$S/}#$L/}//\//_}.o; objs+=$o
    [[ $o -nt $f && $o -nt $L/lkc.h && $o -nt $L/mac80211_lite.h && $o -nt $L/skbuff_lite.h && $o -nt $O/rename.h ]] && continue
    if ! clang $BASE $LINUX -c $f -o $o 2> $O/err.txt; then
      fail=1; echo "== ${f#$S/} ($(grep -c 'error:' $O/err.txt) errors)"; grep "error:" $O/err.txt | sed "s#$S/##" >> $O/allerr.txt
      [[ $1 == -k ]] || return 1
    fi
  done
  (( fail )) && { echo '-- unique errors:'; sed 's/^[^:]*:[0-9]*:[0-9]*: //' $O/allerr.txt | sort | uniq -c | sort -rn | head -${B43_MAXERR:-80}; return 1; }
  return 0
}
build $1 || exit 1
# rename pass: every global this tree defines -> b43nx_<name> (the entry points called from mac80211_lite.c included)
new=$(nm -g $O/*.o | awk '$2 ~ /^[TDBSC]$/ {print substr($3, 2)}' | grep -v '^b43nx_' | grep -v '^__' | sort -u | awk '{print "#define " $1 " b43nx_" $1}')
if [[ -n $new ]]; then
  { cat $O/rename.h; echo "$new"; } | sort -u > $O/rename.h.new && mv $O/rename.h.new $O/rename.h
  echo "renamed $(echo "$new" | wc -l | tr -d ' ') symbols; rebuilding"
  build $1 || exit 1
fi
$ROOT/hosttools/bin/ld -static -r -arch i386 -o $ROOT/build/wifi/b43n_module.o $objs && echo "module: $ROOT/build/wifi/b43n_module.o"
