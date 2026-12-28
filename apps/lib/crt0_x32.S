/* Program start for gem4x86 in long mode (x32; crt0.S for i386). GEMDOS
 * starts a program like a call _start(basepage), the basepage in rdi, with
 * all free memory as its TPA: keep only what the program needs (its stack
 * is in the BSS), then main(), then Pterm.
 * The AES starts a desk accessory the same way but with p_parent NULL (the
 * 68000's a0 test); its TPA is already shrunk, so it skips the Mshrink.
 * _app is 1 for a program, 0 for an accessory. */
	.section .text.start, "ax"
	.global _start
_start:
	mov  %edi, _base(%rip)
	mov  $__stack_top, %esp
	cmpl $0, 0x24(%rdi)         /* p_parent */
	je   1f
	movl $1, _app(%rip)
	mov  0x0c(%rdi), %ecx       /* p_tlen + p_dlen + p_blen + basepage */
	add  0x14(%rdi), %ecx
	add  0x1c(%rdi), %ecx
	add  $0x100, %ecx
	mov  %edi, %edx             /* Mshrink(0, base, size) */
	xor  %esi, %esi
	mov  $0x4A, %edi
	call gemdos
1:	call __main
	mov  %eax, %esi             /* Pterm(main's return value) */
	mov  $0x4C, %edi
	call gemdos
	ud2

/* The TOS gates: x32 passes the function number and arguments in rdi, rsi,
 * rdx, rcx, r8, r9, then on the stack; the kernel reads them from there. */
	.text
	.global gemdos, bios, xbios, trap2
gemdos:	int  $0x81
	ret
trap2:	int  $0x82              /* trap2(0x73, pb): the VDI */
	ret
bios:	int  $0x8D
	ret
xbios:	int  $0x8E
	ret

	.bss
	.global _app
	.align 4
_app:	.space 4
	.align 16
	.space 16384
__stack_top:
