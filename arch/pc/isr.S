/* Interrupt and trap entry stubs. Each pushes an error code (0 if the CPU
 * did not), then the vector number, then all registers, and calls pc_trap()
 * with a pointer to struct regs (arch/pc/cpu.h). */
	.macro ISR_NOERR n
	.global isr\n
isr\n:	push $0
	push $\n
	jmp isr_common
	.endm

	.macro ISR_ERR n
	.global isr\n
isr\n:	push $\n
	jmp isr_common
	.endm

	.text
	/* CPU exceptions; 8, 10-14, 17 push an error code. */
	ISR_NOERR 0
	ISR_NOERR 1
	ISR_NOERR 2
	ISR_NOERR 3
	ISR_NOERR 4
	ISR_NOERR 5
	ISR_NOERR 6
	ISR_NOERR 7
	ISR_ERR   8
	ISR_NOERR 9
	ISR_ERR   10
	ISR_ERR   11
	ISR_ERR   12
	ISR_ERR   13
	ISR_ERR   14
	ISR_NOERR 15
	ISR_NOERR 16
	ISR_ERR   17
	ISR_NOERR 18
	ISR_NOERR 19
	/* PIC IRQs 0-15 remapped to 0x20-0x2F */
	ISR_NOERR 32
	ISR_NOERR 33
	ISR_NOERR 34
	ISR_NOERR 35
	ISR_NOERR 36
	ISR_NOERR 37
	ISR_NOERR 38
	ISR_NOERR 39
	ISR_NOERR 40
	ISR_NOERR 41
	ISR_NOERR 42
	ISR_NOERR 43
	ISR_NOERR 44
	ISR_NOERR 45
	ISR_NOERR 46
	ISR_NOERR 47
	/* TOS gates: trap #n = int 0x80+n */
	ISR_NOERR 130
	ISR_NOERR 141
	ISR_NOERR 142

isr_common:
	pusha
	push %ds
	push %es
	push %fs
	push %gs
	mov  $0x23, %ax             /* arch/pc/cpu.c: user data in both rings */
	mov  %ax, %ds
	mov  %ax, %es
	cld
	push %esp
	call pc_trap
	add  $4, %esp
isr_return:
	pop  %gs
	pop  %fs
	pop  %es
	pop  %ds
	popa
	add  $8, %esp              /* vector number, error code */
	iret

/* v86_go(frame, bytes): return from a trap with this frame (struct regs, and
 * for virtual 8086 mode es ds fs gs after it), on a trap stack emptied for
 * it (arch/pc/v86.c). Interrupts are off. */
	.global v86_go
v86_go:	mov  4(%esp), %esi
	mov  8(%esp), %ecx
	mov  tss_esp0, %edi
	mov  (%edi), %edi
	sub  %ecx, %edi
	mov  %edi, %edx
	shr  $2, %ecx
	cld
	rep movsl
	mov  %edx, %esp
	jmp  isr_return
	.section .rodata
	.align 4
tss_esp0: .long tss_top
	.text

/* The gate bindings: bios(fn, ...) etc. The arguments are already on the
 * stack in cdecl order; the handler finds them above the return address. */
	.global bios, xbios, gemdos
bios:	int $0x8D
	ret
xbios:	int $0x8E
	ret
gemdos:	int $0x81
	ret
