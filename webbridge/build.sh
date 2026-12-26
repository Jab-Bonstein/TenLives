#!/bin/zsh
# Build WebBridge: build/webbridge/host/webbridge (this Mac, for testing) and build/webbridge/cheetah/webbridge (Cheetah x86).
#   webbridge/build.sh [host|cheetah|all]   (default all)
set -e
cd ${0:A:h:h}; ROOT=$PWD
BS=$ROOT/third_party/dl-bearssl/bearssl-0.6
OUT=$ROOT/build/webbridge
mkdir -p $OUT/host $OUT/cheetah/obj $OUT/tools
what=${1:-all}
HA=(${=WB_HOSTARCH})	# e.g. "-arch arm64 -arch x86_64", into WB_HOSTOUT: the one that comes with TenLives (cheetah/release/make_prebuilt.py)
HO=${WB_HOSTOUT:-$OUT/host}; mkdir -p $HO
BR_DEFS=(-DBR_USE_URANDOM=0 -DBR_USE_UNIX_TIME=0 -DBR_USE_WIN32_RAND=0 -DBR_USE_WIN32_TIME=0 -DBR_RDRAND=0 -DBR_AES_X86NI=0
         -DBR_SSE2=0 -DBR_POWER8=0 -DBR_INT128=0 -DBR_UMUL128=0)
SRCS=($BS/src/**/*.c)
# WebP decoder (libwebp, BSD) for IE 5 image transcoding; stb_image_write (public domain) for the JPEG side
WP=$ROOT/third_party/dl-libwebp
WSRCS=($WP/src/dec/*.c $WP/src/utils/{bit_reader_utils,color_cache_utils,filters_utils,huffman_utils,quant_levels_dec_utils,rescaler_utils,random_utils,thread_utils,utils,palette}.c(N)
      )
for f in $WP/src/dsp/*.c; do [[ ${f:t} == (alpha_processing|cpu|dec|dec_clip_tables|filters|lossless|rescaler|upsampling|yuv)*.c && ${f:t} != *_enc*.c ]] && WSRCS+=($f); done
WINC=(-I$WP/src -I$WP -I$ROOT/third_party/dl-stb -I$ROOT/third_party/dl-nanosvg)
WINC386=(-isystem $ROOT/webbridge/cheetah_inc)

# trust anchors: Mozilla's CA list as Mozilla has it -> C, with BearSSL's own converter built for this Mac. (Not Homebrew's cert.pem: that one also
# holds whatever certificates were added to the Mac it is on.)
CA=$ROOT/third_party/cacert/cacert.pem
if [[ ! -f $OUT/ta.c || $CA -nt $OUT/ta.c ]]; then
  if [[ ! -x $OUT/tools/brssl ]]; then
    clang -O1 -w -I$BS/inc -I$BS/src $BS/tools/*.c $SRCS -o $OUT/tools/brssl
  fi
  $OUT/tools/brssl ta -q $CA > $OUT/ta.c.tmp
  { echo '#include "bearssl.h"'; sed -e 's/^static const br_x509_trust_anchor TAs/const br_x509_trust_anchor TAs/' \
        -e 's/^#define TAs_NUM *\([0-9]*\)/const size_t TAs_NUM = \1;/' $OUT/ta.c.tmp; } > $OUT/ta.c
  rm -f $OUT/ta.c.tmp
  grep -c "^static const unsigned char TA[0-9]*_DN" $OUT/ta.c | sed 's/^/trust anchors: /'
fi

# JavaScript: QuickJS-ng (MIT); the browser around it is engine/browser.js, carried as a C array
QJ=$ROOT/third_party/dl-quickjs
if [[ $ROOT/webbridge/engine/browser.js -nt $OUT/browser_js.c || ! -f $OUT/browser_js.c ]]; then
  python3 -I -c 'import sys; d=open(sys.argv[1],"rb").read(); open(sys.argv[2],"w").write("const char wb_browser_js[] = {"+",".join(str(b if b<128 else b-256) for b in d)+",0};\nconst unsigned wb_browser_js_n = %d;\n"%len(d))' $ROOT/webbridge/engine/browser.js $OUT/browser_js.c
fi

if [[ $what == (host|all) ]]; then
  [[ -f $HO/quickjs.o ]] || clang $HA -O2 -w -c -I$QJ $QJ/quickjs-amalgam.c -o $HO/quickjs.o
  # the libraries once; our own files each time, side by side
  if [[ ! -f $HO/libs.a ]]; then
    mkdir -p $HO/lib; pids=()
    for f in $SRCS $WSRCS $OUT/ta.c; do
      clang $HA -O2 -w -I$BS/inc -I$BS/src $WINC ${BR_DEFS[@]} -c $f -o $HO/lib/${${f#$ROOT/}//\//_}.o & pids+=($!)
      (( ${#pids} >= 8 )) && { wait $pids[1]; pids=(${pids[2,-1]}); }
    done
    wait; rm -f $HO/libs.a; libtool -static -no_warning_for_no_symbols -o $HO/libs.a $HO/lib/*.o
  fi
  hp=(); ho=()
  for f in webbridge.c engine/wb_dom.c engine/wb_css.c engine/wb_out.c engine/wb_js.c wb_webp.c wb_image.c text/wt_font.c; do
    o=$HO/${f:t:r}.o; ho+=($o); clang $HA -O2 -g -w ${=HOSTFLAGS} -I$BS/inc -I$BS/src $WINC ${BR_DEFS[@]} -I$QJ -I$ROOT/webbridge/engine -c $ROOT/webbridge/$f -o $o & hp+=($!)
  done
  for p in $hp; do wait $p || exit 1; done
  clang $HA ${=HOSTFLAGS} $ho $OUT/browser_js.c $HO/quickjs.o $HO/libs.a -o $HO/webbridge
  echo "host: $HO/webbridge"
fi

if [[ $what == (cheetah|all) ]]; then rm -f $OUT/cheetah/webbridge
  T386=(-target i386-apple-macos10.4 -c -O2 -w -fno-pic -static -fno-stack-protector -fno-builtin-printf
        -nostdlibinc -isystem $ROOT/runtime/i386/include -I$BS/inc -I$BS/src -DCHEETAH ${BR_DEFS[@]} -DBR_64=0)
  # our own malloc (engine/wb_alloc.c); tinylibc keeps its never-freeing one for itself
  MEM=(-Dmalloc=wbm_malloc -Dfree=wbm_free -Drealloc=wbm_realloc -Dcalloc=wbm_calloc -Dstrdup=wbm_strdup)
  objs=()
  pids=()
  for f in $SRCS; do
    o=$OUT/cheetah/obj/br_${${f#$BS/src/}//\//_}.o; o=${o%.c.o}.o
    objs+=($o)
    [[ -f $o && $o -nt $f ]] && continue
    clang ${T386[@]} $f -o $o &
    pids+=($!)
    (( ${#pids} >= 8 )) && { wait $pids[1]; pids=(${pids[2,-1]}); }
  done
  wait
  wobjs=()
  for f in $WSRCS; do
    o=$OUT/cheetah/obj/wp_${${f#$WP/src/}//\//_}.o; wobjs+=($o)
    [[ -f $o && $o -nt $f ]] && continue
    clang $WINC386 ${T386[@]} ${MEM[@]} $WINC -DNDEBUG $f -o $o || exit 1
  done
  clang $WINC386 ${T386[@]} ${MEM[@]} $WINC -DNDEBUG $ROOT/webbridge/wb_webp.c -o $OUT/cheetah/obj/wb_webp.o || exit 1
  clang $WINC386 ${T386[@]} ${MEM[@]} $WINC -DNDEBUG $ROOT/webbridge/wb_image.c -o $OUT/cheetah/obj/wb_image.o || exit 1
  # the page engine and JavaScript: x87 / SSE2 math and the rest of a C library in wb_qjs_compat.c (wq_ names)
  WQ=(); for m in exp expm1 log log2 log10 log1p atan atan2 asin acos sin cos tan sinh cosh tanh asinh acosh atanh cbrt hypot fmod floor ceil trunc rint round lrint fmin fmax modf ldexp frexp pow; do WQ+=(-D$m=wq_$m); done
  ENG=($WINC386 ${T386[@]} ${MEM[@]} -Dmalloc_size=wbm_size -msse2 -mfpmath=sse -I$QJ -I$ROOT/webbridge/engine)
  cp=()
  clang ${ENG[@]} $ROOT/webbridge/webbridge.c -o $OUT/cheetah/obj/webbridge.o & cp+=($!)
  clang ${ENG[@]} ${WQ[@]} $ROOT/webbridge/text/wt_font.c -o $OUT/cheetah/obj/wt_font.o & cp+=($!)
  for e in dom css out; do clang ${ENG[@]} $ROOT/webbridge/engine/wb_$e.c -o $OUT/cheetah/obj/eng_$e.o & cp+=($!); done
  clang ${ENG[@]} ${WQ[@]} $ROOT/webbridge/engine/wb_js.c -o $OUT/cheetah/obj/eng_js.o & cp+=($!)
  clang ${T386[@]} $OUT/browser_js.c -o $OUT/cheetah/obj/browser_js.o & cp+=($!)
  clang -isystem $ROOT/webbridge/cheetah_inc ${T386[@]} -msse2 -fno-builtin $ROOT/webbridge/wb_qjs_compat.c -o $OUT/cheetah/obj/wb_qjs_compat.o & cp+=($!)
  if [[ ! -f $OUT/cheetah/obj/quickjs.o || $ROOT/webbridge/build.sh -nt $OUT/cheetah/obj/quickjs.o ]]; then
    mkdir -p $OUT/qjs; n=$(grep -n "QuickJS C library" $QJ/quickjs-amalgam.c | head -1 | cut -d: -f1)	# the engine without its C library (files, processes)
    head -n $((n-3)) $QJ/quickjs-amalgam.c | sed -E 's/^#undef (malloc|free|realloc)$/&\n#define \1 wbm_\1/' > $OUT/qjs/quickjs-amalgam.c	# (the #undefs undo our malloc names)
    clang ${ENG[@]} ${WQ[@]} $OUT/qjs/quickjs-amalgam.c -o $OUT/cheetah/obj/quickjs.o & cp+=($!)
  fi
  for p in $cp; do wait $p || exit 1; done
  clang ${T386[@]} $ROOT/webbridge/engine/wb_alloc.c -o $OUT/cheetah/obj/wb_alloc.o || exit 1
  clang ${T386[@]} $OUT/ta.c -o $OUT/cheetah/obj/ta.o
  # tinylibc's own slow copies give way to wb_qjs_compat.c's
  TLREN=(); for m in memmove memcpy memset memcmp strlen strstr strchr memchr vsnprintf snprintf; do TLREN+=(-D$m=tl_$m); done
  clang ${T386[@]} -fno-builtin ${TLREN[@]} $ROOT/webbridge/wb_compat.c -o $OUT/cheetah/obj/wb_compat.o || exit 1
  clang ${T386[@]} -fno-builtin ${TLREN[@]} $ROOT/runtime/i386/tinylibc.c -o $OUT/cheetah/obj/tinylibc.o || exit 1
  clang -target i386-apple-macos10.4 -c $ROOT/runtime/i386/tiny_crt_darwin1.s -o $OUT/cheetah/obj/tiny_crt.o
  python3 -I $ROOT/tools/ld386.py --thread-flavor -1 -o $OUT/cheetah/webbridge --entry start $OUT/cheetah/obj/tiny_crt.o \
    $OUT/cheetah/obj/webbridge.o $OUT/cheetah/obj/eng_{dom,css,out,js}.o $OUT/cheetah/obj/{browser_js,quickjs,wb_qjs_compat}.o $OUT/cheetah/obj/wt_font.o $OUT/cheetah/obj/wb_alloc.o $OUT/cheetah/obj/ta.o $OUT/cheetah/obj/wb_compat.o $OUT/cheetah/obj/wb_webp.o $OUT/cheetah/obj/wb_image.o $wobjs $OUT/cheetah/obj/tinylibc.o $objs
  echo "cheetah: $OUT/cheetah/webbridge"
fi
