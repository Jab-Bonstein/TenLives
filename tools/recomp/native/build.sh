#!/bin/zsh
# build.sh: everything of the translator that has to be compiled, so that nothing is on the user's Mac: bin/tx (Apple silicon and Intel),
# bin/rt/*.o (the runtime every translated program carries) and cheetah/hints/**/*.patch.o (our changes to single programs). Only what is older than its sources.
set -e
D=${0:A:h}; ROOT=${D:h:h:h}; cd $ROOT; N=tools/recomp/native; mkdir -p $N/bin
newest() { print -r -- ${1}(Nom[1]) }
new() { local t=$1 f; shift; [[ -f $t ]] || return 0; for f in "$@"; do [[ $f -nt $t ]] && return 0; done; return 1 }		# is anything newer than the target?
if new $N/bin/tx $N/*.(c|h|inc) $0; then
  for a in arm64 x86_64; do clang -arch $a -mmacosx-version-min=11.0 -O2 -w -include $N/mem.h $N/{tx,link,prog,image,pef,gen,obj}.c -o $N/bin/tx.$a & done; wait
  lipo -create $N/bin/tx.arm64 $N/bin/tx.x86_64 -output $N/bin/tx.new; rm $N/bin/tx.arm64 $N/bin/tx.x86_64; codesign -f -s - $N/bin/tx.new 2>/dev/null; mv -f $N/bin/tx.new $N/bin/tx; echo "tx"
fi
P=(cheetah/hints/**/*.cpatch(N)); R=(runtime/*.(c|h|inc)(N) runtime/i386/*.(c|h|s|inc)(N) runtime/i386/include/**/*.h(N) runtime/shared/*.h(N) $N/mkrt.sh)
R=(${R:#runtime/ipod*}); O=($N/bin/rt/{rt_core,rt_host_i386,bridge_posix,mach_darwin1,tinylibc,tiny_crt}.o ${^P:r}.patch.o)
for o in $O; do s=(); [[ $o == *.patch.o ]] && s=(${o:r:r}.cpatch); if new $o $R $s; then zsh $N/mkrt.sh $N/bin/rt $P; rm -f cheetah/hints/**/*.patch.c(N); echo "runtime, ${#P} patches"; break; fi; done
