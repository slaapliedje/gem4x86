/* Program start for gem4x86. GEMDOS starts a program like a call
 * _start(basepage) with all free memory as its TPA: keep only what the
 * program needs (its stack is in the BSS), then main(), then Pterm.
 * The AES starts a desk accessory the same way but with p_parent NULL (the
 * 68000's a0 test); its TPA is already shrunk, so it skips the Mshrink.
 * _app is 1 for a program, 0 for an accessory. */
	.section .text.start, "ax"
	.global _start
_start:
	mov  4(%esp), %eax          /* basepage */
	mov  %eax, _base
	mov  $__stack_top, %esp
	cmpl $0, 0x24(%eax)         /* p_parent */
	je   1f
	movl $1, _app
	mov  0x0c(%eax), %ecx       /* p_tlen + p_dlen + p_blen + basepage */
	add  0x14(%eax), %ecx
	add  0x1c(%eax), %ecx
	add  $0x100, %ecx
	push %ecx
	push %eax
	push $0
	push $0x4A                  /* Mshrink(0, base, size) */
	call gemdos
	add  $16, %esp
1:	call __main
	push %eax
	push $0x4C                  /* Pterm(main's return value) */
	call gemdos
	ud2

/* The TOS gates: the arguments sit above this stub's return address. */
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
