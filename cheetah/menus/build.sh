#!/bin/zsh
# Build tenlives-menus for Cheetah x86 -> build/cheetah/menus/tenlives-menus
# (host preview: clang -DHOST_TEST -Ithird_party/dl-stb -Icheetah/menus cheetah/menus/{menus,ttf}.c; run it with a
#  LucidaGrande.dfont and an output folder: it writes battery_menu.png, wifi_menu.png, password_dialog.png, join_other.png)
cd ${0:A:h:h:h}; ROOT=$PWD; O=$ROOT/build/cheetah/menus; mkdir -p $O
T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
      -nostdlibinc -isystem $ROOT/runtime/i386/include -I$ROOT/webbridge -I$ROOT/cheetah/menus -DCHEETAH)
clang ${T386[@]} cheetah/menus/menus.c -o $O/menus.o || exit 1
clang ${T386[@]} cheetah/menus/ttf.c -o $O/ttf.o || exit 1
clang ${T386[@]} $ROOT/webbridge/wb_compat.c -o $O/compat.o || exit 1
clang ${T386[@]} $ROOT/runtime/i386/tinylibc.c -o $O/tinylibc.o || exit 1
clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $O/crt.o || exit 1
python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $O/tenlives-menus --entry start $O/crt.o $O/menus.o $O/ttf.o $O/compat.o $O/tinylibc.o || exit 1
echo "built $O/tenlives-menus"
