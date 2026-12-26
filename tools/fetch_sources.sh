#!/bin/zsh
# Gets the open source that TenLives is built with and that is not in this repository, each from its own project, checked by its SHA-256 (or git commit):
#   Apple's xnu-124.7 (the kernel of Mac OS X 10.0, APSL) with our patches put on, Apple's cctools-573.1 (APSL), BearSSL, libwebp, QuickJS-ng, and unar and ffmpeg.
# usage: tools/fetch_sources.sh        What is there already is kept.
set -e
cd ${0:A:h:h}
get() {   # get SHA256 FILE URL
  if [[ ! -f $2 ]]; then mkdir -p ${2:h}; print "downloading ${2:t}"; curl -sSfL -A TenLives -o $2.part $3; mv $2.part $2; fi
  [[ $(shasum -a 256 $2 | cut -d' ' -f1) == $1 ]] || { print "error: $2 is not the expected file"; exit 1 }
}
T=third_party

get 6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14 $T/dl-bearssl/bearssl-0.6.tar.gz https://www.bearssl.org/bearssl-0.6.tar.gz
[[ -d $T/dl-bearssl/bearssl-0.6 ]] || tar xzf $T/dl-bearssl/bearssl-0.6.tar.gz -C $T/dl-bearssl

if [[ ! -d $T/dl-libwebp/src ]]; then
  git clone -q --depth 1 --branch v1.4.0 -c advice.detachedHead=false https://chromium.googlesource.com/webm/libwebp $T/dl-libwebp
fi
[[ $(git -C $T/dl-libwebp rev-parse HEAD) == 845d5476a866141ba35ac133f856fa62f0b7445f ]] || { print "error: libwebp is not version 1.4.0"; exit 1 }

get 6c05066a6b62b483e2ba0f83d7a16688c6958182b214bfd693529434cef84a9e $T/dl-quickjs/quickjs-amalgam.zip https://github.com/quickjs-ng/quickjs/releases/download/v0.18.0/quickjs-amalgam.zip
[[ -f $T/dl-quickjs/quickjs-amalgam.c ]] || unzip -q -o $T/dl-quickjs/quickjs-amalgam.zip -d $T/dl-quickjs

get 652953d7988b3c33f4f52b61c357afd1a7c2fc170e5e6e2219f4432b0c4cd39f $T/dl-unar/XADMaster.tar.gz https://github.com/MacPaw/XADMaster/archive/refs/tags/v1.10.8.tar.gz
get 8e8532111d0163628eb828a60d67b53133afad3f710b1967e69d3b8eee28a811 $T/dl-unar/universal-detector.tar.gz https://github.com/MacPaw/universal-detector/archive/refs/tags/1.1.tar.gz
get 8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e $T/dl-ffmpeg/ffmpeg-9.0.2.tar.xz https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz

if [[ ! -d src/cctools-573.1 ]]; then
  print "downloading cctools-573.1"; mkdir -p src
  git clone -q --depth 1 --branch cctools-573.1 -c advice.detachedHead=false https://github.com/apple-oss-distributions/cctools src/cctools-573.1
fi
[[ $(git -C src/cctools-573.1 rev-parse HEAD) == f6956b47808c2cd812d29f4274020293e1ebedd5 ]] || { print "error: cctools is not version 573.1"; exit 1 }

K=src/xnu-124.7
if [[ ! -d $K ]]; then
  print "downloading xnu-124.7"; rm -rf $K.new; mkdir -p src
  git clone -q --depth 1 --branch xnu-124.7 -c advice.detachedHead=false https://github.com/apple-oss-distributions/xnu $K.new
  for p in patches/xnu-124.7/*.patch; do print "applying ${p:t}"; git -C $K.new apply --whitespace=nowarn $PWD/$p; done
  mv $K.new $K
fi
print "all sources are there"
