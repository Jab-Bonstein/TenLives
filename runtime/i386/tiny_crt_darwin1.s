# tinylibc startup and kernel entry stubs -- Darwin 1.x variant (Mac OS X 10.0, xnu-124 i386).
#   BSD syscalls: eax = number, args at user esp+4, `lcall $0x2b,$0` (GDT call gate 0x28 ->
#                 trap_unix_syscall), CF set on error. ERESTART backs eip up 7 bytes (the lcall).
#   Mach traps:   eax = -number, args at user esp+4, `int $0x80` (syscall_int80), kern_return_t in eax.
#   Signals:      kernel calls the sigaction handler as handler(sig, code, scp) with return address
#                 0xffffffff; it must leave through sigreturn(scp) = BSD 103.
# Original header (xnu-792 .. xnu-1699, 32-bit process):
#   BSD syscalls: eax = number, args at user esp+4, `int $0x80`, CF set on error (eax = errno),
#                 results in eax (and edx for 64-bit/pair results).
#   Mach traps:   eax = -number, args at user esp+4, `int $0x81`, kern_return_t in eax.

	.text
	.globl	start
start:
	pushl	$0
	movl	%esp, %ebp
	andl	$-16, %esp
	subl	$16, %esp
	movl	4(%ebp), %eax		# argc
	movl	%eax, 0(%esp)
	leal	8(%ebp), %ecx		# argv
	movl	%ecx, 4(%esp)
	leal	4(%ecx,%eax,4), %edx	# envp = &argv[argc + 1]
	movl	%edx, 8(%esp)
	call	_tiny_main
	hlt

# long long _tiny_sc(long n, a1..a8): eax:edx result, _tiny_err = errno or 0
	.globl	_tiny_sc
_tiny_sc:
	popl	%ecx			# return address; [esp] = n, [esp+4] = a1 (kernel layout)
	movl	(%esp), %eax
	lcall	$0x2b, $0
	pushl	%ecx
	jnc	1f
	movl	%eax, _tiny_err
	movl	$-1, %eax
	movl	$-1, %edx
	ret
1:	movl	$0, _tiny_err
	ret

# long _tiny_mach(long n, a1..a8)   (n negative)
	.globl	_tiny_mach
_tiny_mach:
	popl	%ecx
	movl	(%esp), %eax
	int	$0x80
	pushl	%ecx
	ret

# Signal trampoline (xnu-124): entered as tramp(sig, code, scp) with a fake return address.
	.globl	_tiny_sigtramp
_tiny_sigtramp:
	movl	12(%esp), %ebx		# scp (callee-saved)
	movl	4(%esp), %eax		# sig
	movl	_tiny_sighandlers(,%eax,4), %ecx
# Dec 21: the kernel's signal frame has no floating-point state, and translated code keeps live doubles in xmm: a signal
# (SIGCHLD, ...) whose handler touched them changed numbers in the interrupted code. Save and restore them here. The
# handler also gets its real 2nd and 3rd arguments now (code = fault address, scp); they were stack garbage before.
	movl	%esp, %esi
	subl	$560, %esp
	andl	$-16, %esp
	fxsave	32(%esp)
	movl	%eax, 0(%esp)
	movl	8(%esi), %edx
	movl	%edx, 4(%esp)
	movl	%ebx, 8(%esp)
	call	*%ecx
	fxrstor	32(%esp)
	movl	%esi, %esp
	pushl	%ebx			# sigreturn(scp)
	pushl	$0			# fake return slot
	movl	$103, %eax
	lcall	$0x2b, $0
	hlt
	.globl	_tiny_sighandlers
	.data
_tiny_sighandlers:	.space	128
	.text
	.globl	__setjmp
__setjmp:
	movl	4(%esp), %ecx
	movl	(%esp), %edx
	movl	%ebx, 0(%ecx)
	movl	%esi, 4(%ecx)
	movl	%edi, 8(%ecx)
	movl	%ebp, 12(%ecx)
	leal	4(%esp), %eax
	movl	%eax, 16(%ecx)
	movl	%edx, 20(%ecx)
	xorl	%eax, %eax
	ret

	.globl	__longjmp
__longjmp:
	movl	4(%esp), %ecx
	movl	8(%esp), %eax
	testl	%eax, %eax
	jnz	1f
	movl	$1, %eax
1:	movl	0(%ecx), %ebx
	movl	4(%ecx), %esi
	movl	8(%ecx), %edi
	movl	12(%ecx), %ebp
	movl	16(%ecx), %esp
	jmp	*20(%ecx)

	.data
	.globl	_tiny_err
_tiny_err:	.long 0
