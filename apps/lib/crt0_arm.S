/* Program start for gem4pi: 32-bit ARM (crt0.S for i386). GEMDOS starts a
 * program like a call _start(basepage), the basepage in r0, with all free
 * memory as its TPA: keep only what the program needs (its stack is in the
 * BSS), then main(), then Pterm.
 * The AES starts a desk accessory the same way but with p_parent NULL (the
 * 68000's a0 test); its TPA is already shrunk, so it skips the Mshrink.
 * _app is 1 for a program, 0 for an accessory. */
	.syntax unified
	.arm
	.section .text.start, "ax"
	.global _start
_start:
	ldr	r1, =_base
	str	r0, [r1]
	ldr	sp, =__stack_top
	ldr	r1, [r0, #0x24]                 @ p_parent
	cmp	r1, #0
	beq	1f
	ldr	r1, =_app
	mov	r2, #1
	str	r2, [r1]
	ldr	r3, [r0, #0x0c]                 @ p_tlen + p_dlen + p_blen + basepage
	ldr	r1, [r0, #0x14]
	add	r3, r3, r1
	ldr	r1, [r0, #0x1c]
	add	r3, r3, r1
	add	r3, r3, #0x100
	mov	r2, r0                          @ Mshrink(0, base, size)
	mov	r1, #0
	mov	r0, #0x4A
	bl	gemdos
1:	bl	__main
	mov	r1, r0                          @ Pterm(main's return value)
	mov	r0, #0x4C
	bl	gemdos
	udf	#0
	.ltorg

/* The TOS gates: the function number and the first three arguments in r0-r3,
 * the rest on the stack, as a C call has them; svc #1, #2, #13 or #14 (the
 * 68000's trap numbers). The result comes back in r0, every other register
 * as it was. In supervisor mode (after Super) the svc takes lr: r12 keeps it. */
	.text
	.global gemdos, bios, xbios, trap2
gemdos:	mov	r12, lr
	svc	#1
	bx	r12
trap2:	mov	r12, lr                         @ trap2(0x73, pb): the VDI
	svc	#2
	bx	r12
bios:	mov	r12, lr
	svc	#13
	bx	r12
xbios:	mov	r12, lr
	svc	#14
	bx	r12

	.bss
	.global _app
	.align 2
_app:	.space 4
	.align 4
	.space 16384
__stack_top:
