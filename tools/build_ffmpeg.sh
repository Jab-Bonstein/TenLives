#!/bin/zsh
# TenLives' own small ffmpeg, for the welcome movie (cheetah/setup/make_film.py): only what that needs, no GPL parts (LGPL 2.1), no other libraries.
# Source: https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz, unchanged. usage: tools/build_ffmpeg.sh [configure|all]  -> tools/ffmpeg/ffmpeg (Apple silicon + Intel)
set -e
ROOT=${0:A:h:h}; cd $ROOT; V=9.0.2; SHA=8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e
T=third_party/dl-ffmpeg/ffmpeg-$V.tar.xz; [[ $(shasum -a 256 $T | cut -d' ' -f1) == $SHA ]] || { echo "error: $T is not the file from ffmpeg.org"; exit 1; }
[[ -d third_party/dl-ffmpeg/ffmpeg-$V ]] || tar -xf $T -C third_party/dl-ffmpeg
MIN=11.0; OUT=tools/ffmpeg; mkdir -p $OUT
C=(--disable-everything --disable-autodetect --disable-doc --disable-debug --disable-network --disable-ffplay --disable-ffprobe --disable-avdevice
   --enable-protocol=file,pipe --enable-demuxer=mov,aiff --enable-muxer=rawvideo,aiff --enable-decoder=svq1,pcm_s16be --enable-encoder=rawvideo,pcm_s16be
   --enable-filter=trim,format,scale,aresample,aformat,null,anull)
for a in arm64 x86_64; do
  D=build/ffmpeg11/$a; mkdir -p $D
  X=(); [[ $a == x86_64 ]] && { X=(--enable-cross-compile --target-os=darwin); whence nasm >/dev/null || X+=(--disable-x86asm); }
  ( cd $D; [[ -f config.h && -z $AGAIN ]] || ../../../third_party/dl-ffmpeg/ffmpeg-$V/configure $C $X --arch=$a --cc="clang -arch $a" --extra-cflags="-mmacosx-version-min=$MIN" --extra-ldflags="-mmacosx-version-min=$MIN" > configure.out
    command grep -q "^#define CONFIG_GPL 0" config.h && command grep -q "^#define CONFIG_NONFREE 0" config.h || { echo "error: GPL parts are on"; exit 1; }
    [[ $1 == configure ]] || { nice -n 15 make -j${JOBS:-4} ffmpeg > make.out 2>&1 || { tail -5 make.out; exit 1; } } )
done
[[ $1 == configure ]] && { command grep -h "^License" build/ffmpeg11/*/configure.out; exit 0; }
lipo -create build/ffmpeg11/arm64/ffmpeg build/ffmpeg11/x86_64/ffmpeg -output $OUT/ffmpeg.new; strip -x $OUT/ffmpeg.new 2>/dev/null; codesign -f -s - $OUT/ffmpeg.new; mv $OUT/ffmpeg.new $OUT/ffmpeg
cp third_party/dl-ffmpeg/ffmpeg-$V/COPYING.LGPLv2.1 $OUT/COPYING.LGPLv2.1
cat > $OUT/README.txt <<R
This is ffmpeg $V, a program of the FFmpeg project (https://ffmpeg.org), compiled by TenLives. It is a separate program that TenLives starts.
License: GNU Lesser General Public License 2.1 or later (COPYING.LGPLv2.1). No GPL and no "nonfree" parts are in it. The source is unchanged:
https://ffmpeg.org/releases/ffmpeg-$V.tar.xz  (SHA-256 $SHA)
TenLives' releases carry a copy of that file. How it was compiled: tools/build_ffmpeg.sh. You may put your own ffmpeg in its place.
R
ls -la $OUT/ffmpeg; lipo -archs $OUT/ffmpeg
