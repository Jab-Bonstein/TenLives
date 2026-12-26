#!/bin/zsh
# The Cheetah x86 EFI loader: cheetah/efi/BOOTX64.blank.EFI (ours, no Apple picture in it: this one ships) and, with the Happy Mac of the
# user's disc in it, build/cheetah/efi/BOOTX64.EFI. Apple's tools can't link EFI programs: without lld the finished blank one is used.
set -e
ROOT=${0:A:h:h:h}; O=$ROOT/build/cheetah/efi; mkdir -p $O; BLANK=$ROOT/cheetah/efi/BOOTX64.blank.EFI
LLD=; for p in /opt/homebrew/opt/lld/bin /usr/local/opt/lld/bin; do [[ -x $p/lld-link ]] && LLD=$p/lld-link && break; done
if [[ -n $LLD && ( ! -f $BLANK || $ROOT/cheetah/efi/loader.c -nt $BLANK || $ROOT/cheetah/efi/happyslot.h -nt $BLANK ) ]]; then
  clang -target x86_64-unknown-windows -ffreestanding -fshort-wchar -mno-red-zone -fno-stack-protector -fno-builtin \
    -mno-sse -mgeneral-regs-only -Wall -Wno-unused-function -O2 -c $ROOT/cheetah/efi/loader.c -o $O/loader.o
  $LLD -subsystem:efi_application -entry:efi_main -nodefaultlib -Brepro -out:$BLANK $O/loader.o
fi
[[ -f $BLANK ]] || { echo "no loader: BOOTX64.blank.EFI is missing and lld is not installed"; exit 1; }
python3 -I $ROOT/cheetah/efi/make_loader.py $ROOT/sysroot/cheetah-10.0.3-full/System/Library/CoreServices/BootX $BLANK $O/BOOTX64.EFI
ls -la $O/BOOTX64.EFI
