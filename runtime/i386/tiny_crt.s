# tinylibc startup and kernel entry stubs for static i386 Darwin executables.
# Kernel ABI (xnu-792 .. xnu-1699, 32-bit process):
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
	int	$0x80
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
	int	$0x81
	pushl	%ecx
	ret

# Signal trampoline: kernel enters with [esp] = fake return, then
# (catcher, infostyle, sig, siginfo *, ucontext *) like a cdecl call.
	.globl	_tiny_sigtramp
_tiny_sigtramp:
	movl	4(%esp), %eax		# catcher
	movl	20(%esp), %ebx		# uctx   (keep in callee-saved regs)
	movl	8(%esp), %esi		# infostyle
	subl	$12, %esp
	movl	(12+12)(%esp), %ecx	# sig
	movl	%ecx, 0(%esp)
	movl	(16+12)(%esp), %ecx	# siginfo
	movl	%ecx, 4(%esp)
	movl	%ebx, 8(%esp)
	call	*%eax
	addl	$12, %esp
	# sigreturn(uctx, infostyle)
	pushl	%esi
	pushl	%ebx
	pushl	$0			# fake return slot
	movl	$184, %eax
	int	$0x80
	hlt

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
