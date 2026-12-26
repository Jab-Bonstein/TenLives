#!/bin/zsh
# (build.sh test: a version that first draws through a cut-off mask on purpose, webtext.test)
# build the text add-on for Internet Explorer: build/webbridge/cheetah/webtext (goes to /usr/libexec/webtext)
cd ${0:A:h:h:h}; O=build/webbridge/cheetah; N=webtext; X=(); [ "$1" = test ] && { N=webtext.test; X=(-DMASKTEST); }; mkdir -p $O/obj
clang -target i386-apple-macos10.4 -c -O2 -fno-pic -static -msse3 -mfpmath=sse -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables -fno-exceptions -fno-math-errno -fwrapv -fno-strict-aliasing -w -Werror=implicit-function-declaration \
  -nostdlibinc -isystem runtime/i386/include -Iruntime -Iwebbridge/text -DGUEST_DARWIN1 -DDARWIN1_KERNEL -DMACH_PASSTHRU -DRT_THREADS -DRT_IDENTITY -DTINYLIBC $X webbridge/text/ie_text.c -o $O/obj/$N.o || exit 1
python3 -I tools/ld386.py --thread-flavor -1 --base 0x6c000000 -o $O/$N --entry start $O/obj/$N.o || exit 1
ls -l $O/$N
