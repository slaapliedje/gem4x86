/* Interrupt and trap entry stubs, long mode (isr.S for the i386 build).
 * Each pushes an error code (0 if the CPU did not), then the vector number,
 * then the general registers, and calls pc_trap() with a pointer to struct
 * regs (arch/pc/cpu.h). The CPU aligned the stack to 16 before its frame,
 * so after 5 + 2 + 15 quadwords it is aligned again at the call. */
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
	push %rax
	push %rcx
	push %rdx
	push %rbx
	push %rbp
	push %rsi
	push %rdi
	push %r8
	push %r9
	push %r10
	push %r11
	push %r12
	push %r13
	push %r14
	push %r15
	cld
	mov  %rsp, %rdi
	call pc_trap
	pop  %r15
	pop  %r14
	pop  %r13
	pop  %r12
	pop  %r11
	pop  %r10
	pop  %r9
	pop  %r8
	pop  %rdi
	pop  %rsi
	pop  %rbp
	pop  %rbx
	pop  %rdx
	pop  %rcx
	pop  %rax
	add  $16, %rsp              /* vector number, error code */
	iretq

/* The gate bindings: bios(fn, ...) etc. In x32 the arguments are in rdi,
 * rsi, rdx, rcx, r8, r9 and then on the stack above the return address;
 * the handler reads them from the saved registers and the caller's rsp. */
	.global bios, xbios, gemdos
bios:	int $0x8D
	ret
xbios:	int $0x8E
	ret
gemdos:	int $0x81
	ret
