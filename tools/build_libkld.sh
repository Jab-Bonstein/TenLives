#!/bin/zsh
# hosttools/lib/libkld.a: the part of the kernel that links kernel extensions (Apple's cctools-573.1, APSL), compiled as i386 kernel code
# with the kernel's own headers, after `tools/xnu124_make.sh exporthdrs`.
ROOT=${0:A:h:h}; C=$ROOT/src/cctools-573.1; X=$ROOT/src/xnu-124.7; O=$ROOT/build/kld; H=$ROOT/hosttools/bin; mkdir -p $O $ROOT/hosttools/lib; : > $O/err.log
E=$ROOT/build/xnu124/obj/EXPORT_HDRS
INC=(-nostdinc -I$C/include -I$X/EXTERNAL_HEADERS -I$X/EXTERNAL_HEADERS/bsd -I$X/libsa/libsa -I$X/bsd -I$E/osfmk -I$X/osfmk -I$X/osfmk/libsa)
DEF=(-fno-builtin -DKERNEL -DKERNEL_PRIVATE -DAPPLE -DNeXT -DLIBSA_PRIVATE -D__APPLE__ -D__MACH__ -O)
# cctools also knows the G5's 64-bit registers, which the 10.0 kernel's headers do not have yet
{ print '#pragma pack(4)\ntypedef struct ppc_thread_state64 { unsigned long long srr0, srr1'; for i in {0..31}; do print ", r$i"; done
  print '; unsigned int cr; unsigned long long xer, lr, ctr; unsigned int vrsave; } ppc_thread_state64_t;\n#pragma pack()'
  print '#define PPC_THREAD_STATE64 5\n#define PPC_THREAD_STATE64_COUNT (sizeof(ppc_thread_state64_t) / sizeof(int))' } > $O/ppc64.h
INC+=(-include $O/ppc64.h); fails=0; objs=()
cc1() { local o=$O/$1; shift; objs+=$o; $H/kcc -arch i386 -static -c $DEF $INC "$@" -o $o 2>> $O/err.log || fails=$((fails + 1)) }
for f in ${=$(sed -n '/^CFILES/,/^OBJS/p' $C/ld/Makefile | tr -d '\\' | sed 's/CFILES =//;/OBJS/d')}; do cc1 ld_${f%.c}.o -DRLD -DKLD -I$C/ld $C/ld/$f; done
for f in errors arch bytesex round hppa swap_headers reloc version_number get_toc_byte_sex best_arch fatals arch_usage ofile ofile_error print set_arch_flag_name seg_addr_table dylib_table breakout writeout checkout fatal_arch ofile_get_word vm_flush_cache hash_string dylib_roots guess_short_name SymLoc get_arch_from_host crc32 macosx_deployment_target symbol_list unix_standard_mode; do cc1 stuff_$f.o -DRLD -DSA_RLD $C/libstuff/$f.c; done
for f in arch getsecbyname getsegbyname get_end swap hppa_swap i386_swap m68k_swap sparc_swap ppc_swap i860_swap m88k_swap; do cc1 macho_$f.o -DRLD -DKLD $C/libmacho/$f.c; done
(( fails )) && { grep "error:" $O/err.log | sort -u | head -20; print "$fails files of libkld failed"; exit 1 }
rm -f $O/libkld.a; python3 -B -c 'import os, sys; sys.path.insert(0, sys.argv[1] + "/tools"); import arlib
arlib.write_archive(sys.argv[2], [(os.path.basename(f), open(f, "rb").read()) for f in sys.argv[3:]])' $ROOT $O/libkld.a ${(o)objs} || exit 1
$H/seg_hack __KLD $O/libkld.a -o $ROOT/hosttools/lib/libkld.a && print "libkld: $#objs parts"
