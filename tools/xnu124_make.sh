#!/bin/zsh
# Drive xnu-124.7 (Mac OS X 10.0.3 is xnu-124.8, untagged; 124.7 is closest) makefiles for i386 with the rebuilt Darwin host tools.
ROOT=${0:A:h:h}
H=$ROOT/hosttools/bin
SRC=$ROOT/src/xnu-124.7
B=$ROOT/build/xnu124
mkdir -p $B/obj $B/sym $B/dst
export KCC_NOMACROS=$(clang -fno-define-target-os-macros -E -x c /dev/null >/dev/null 2>&1 && print -- -fno-define-target-os-macros)		# (see hosttools/bin/kcc)
export XNU_KEXTSYMBOLTOOL=$H/kextsymboltool XNU_KCC=$H/kcc XNU_KCXX=$H/kc++ XNU_CONFIG_DIR=$H PATH=$H:$PATH SRCROOT=$SRC OBJROOT=$B/obj SYMROOT=$B/sym DSTROOT=$B/dst
# Cheetah: the Wi-Fi module (OpenBSD athn + net80211, built in its own environment) links into the iokit component
$ROOT/cheetah/wifi/build_module.sh >/dev/null || { echo "Wi-Fi module build failed"; $ROOT/cheetah/wifi/build_module.sh -k | tail -20; exit 1; }
# Dec 31: and the two Broadcom ones; without this a full build linked whatever b43_module.o was lying there (a week old: no 5 GHz)
for part in b43 b43next; do $ROOT/cheetah/wifi/build_$part.sh > $ROOT/build/wifi/$part.log 2>&1 || { echo "Wi-Fi part $part failed"; tail -20 $ROOT/build/wifi/$part.log; exit 1; }; done
export CHEETAH_EXTRA_OBJS="$ROOT/build/wifi/athn_module.o $ROOT/build/wifi/b43_module.o $ROOT/build/wifi/b43n_module.o"
# Dec 20: these makefiles ignore included files (.inc / local headers): a .cpp whose include changed kept its old
# object (power14-18 shipped a 15:57 AppleCheetahUSB without the SMC fix or the pop-up calls). Touch the .cpp first.
O=$B/obj/RELEASE_I386/iokit/RELEASE
for pair in "iokit/Drivers/usb/AppleCheetahUSB.cpp:iokit/Drivers/usb/CheetahInput.inc iokit/Drivers/usb/CheetahSPI.inc" \
            "iokit/Families/IOGraphics/IOBootFramebuffer.cpp:iokit/Families/IOGraphics/CheetahHUDIcons.h"; do
  cpp=${pair%%:*}; obj=$O/${${cpp:t}:r}.cpo
  for inc in ${=pair#*:}; do
    [[ -f $SRC/$inc && ( ! -f $obj || $SRC/$inc -nt $obj ) ]] && { touch $SRC/$cpp; echo "rebuilding ${cpp:t} (${inc:t} changed)"; break; }
  done
done
cd $SRC
exec make SHELL=/bin/bash ARCH_CONFIGS=I386 KERNEL_CONFIGS=RELEASE \
  KCC=$H/kcc "KC++=$H/kc++" S_KCC=$H/kcc AS=$H/kcc LD=$H/ld MIG=$H/mig26 MD=$H/md \
  RELPATH=$H/relpath DECOMMENT=$H/decomment SEG_HACK=$H/seg_hack STRIP=$H/strip TAR=/usr/bin/tar \
  NEXT_ROOT= "$@"
