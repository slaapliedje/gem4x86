/* Multiboot (v1) entry for the PC back end. QEMU's -kernel and GRUB both load
 * this ELF at 1 MB, in 32-bit protected mode, paging off, interrupts off. */
#define MB_MAGIC  0x1BADB002
#define MB_FLAGS  0x00000007        /* align modules, memory map, video mode */

	.section .multiboot, "a"
	.balign 4
	.long MB_MAGIC
	.long MB_FLAGS
	.long -(MB_MAGIC + MB_FLAGS)
	.long 0, 0, 0, 0, 0         /* address fields: unused for an ELF */
	.long 0                     /* GRUB: a linear framebuffer, */
	.long 640, 480, 32          /* 640x480x32 preferred (QEMU's -kernel sets none) */

	.section .bss
	.balign 16
stack_bottom:
	.skip 16384
stack_top:

	.section .text
	.global _start
	.type _start, @function
_start:
	cld
	mov  $stack_top, %esp
	xor  %ebp, %ebp
	call vesa_run               /* the screen mode, from the card's BIOS */
	push %ebx                   /* multiboot info */
	push %eax                   /* multiboot magic */
	call pc_entry
1:	cli
	hlt
	jmp 1b
	.size _start, . - _start
