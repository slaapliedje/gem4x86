/* Hosted bindings: no trap, call the dispatcher with a pointer to the
 * cdecl arguments (fn first), exactly what the PC gate hands it.
 * gemdos() is in gemdos/gate.S: it switches stacks like the PC gate. */
	.text
	.macro GATE name, target, skip
	.global \name
\name:	lea  \skip(%esp), %eax
	push %eax
	call \target
	add  $4, %esp
	ret
	.endm
	/* called directly by the kernel */
	GATE bios, bios_dispatch, 4
	GATE xbios, xbios_dispatch, 4
	/* a program's int 0x82/0x8D/0x8E, redirected by trap_segv (one more return address) */
	GATE h_int8d, bios_trap, 8
	GATE h_int8e, xbios_dispatch, 8
	GATE h_int82, trap2_dispatch, 8
	.section .note.GNU-stack,"",@progbits
