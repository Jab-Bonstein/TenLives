#!/bin/zsh
# Builds TenLives.app from source -> TenLives/build/release/TenLives.app        (what you need: docs/building.md)
# Every step keeps what it has made: after a change, run it again and only what is older is built again.
set -e
cd ${0:A:h}; step() { print -P "\n%B$1%b" }
chmod +x hosttools/bin/*(.) cheetah/**/*.sh tools/**/*.sh webbridge/**/*.sh        # a download as a ZIP can lose this
step "Sources of others";                    zsh tools/fetch_sources.sh
step "Helpers for the kernel";               [[ -x hosttools/bin/config && -f hosttools/lib/libcc_kext.a ]] || zsh tools/build_hosttools.sh
step "Wi-Fi drivers for the kernel";         zsh cheetah/wifi/build_b43.sh; zsh cheetah/wifi/build_b43next.sh
step "Kernel (the longest step)";            mkdir -p build; { zsh tools/xnu124_make.sh exporthdrs && { [[ -f hosttools/lib/libkld.a ]] || zsh tools/build_libkld.sh } && zsh tools/xnu124_make.sh all } > build/kernel.log 2>&1 || { tail -30 build/kernel.log; exit 1 }
step "ffmpeg, for the welcome movie";        [[ -x tools/ffmpeg/ffmpeg ]] || zsh tools/build_ffmpeg.sh
step "unar, for old archives";               [[ -x tools/unar/unar ]] || zsh tools/build_unar.sh
step "TenLives' own programs, and the kit";  python3 -B cheetah/release/make_kit.py $PWD/build/kit/TenLives
step "The app";                              zsh TenLives/build_app.sh $PWD/build/kit/TenLives
