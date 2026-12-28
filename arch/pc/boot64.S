/* Multiboot (v1) entry for the long-mode PC build (x32: 64-bit code, 32-bit
 * pointers). The loader starts us as it starts the i386 build: at 1 MB, in
 * 32-bit protected mode, paging off. Map the first 4 GB 1:1 with 2 MB pages,
 * turn on PAE and long mode, and go on in 64-bit code. arch/pc/mmu.c builds
 * the real page tables later. The ELF is converted to elf32-i386 after the
 * link (Makefile), since Multiboot loaders take only that. */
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

	/* Not in .bss: pc_entry clears that while these are in use. */
	.section .boottables, "aw", @nobits
	.balign 4096
boot_pml4:	.skip 4096
boot_pdpt:	.skip 4096
boot_pd:	.skip 4 * 4096          /* four directories of 2 MB pages: 4 GB */

	.section .bss
	.balign 16
stack_bottom:
	.skip 16384
stack_top:

	.section .rodata
	.balign 8
boot_gdt:
	.quad 0
	.quad 0x00AF9A000000FFFF    /* 0x08 code, 64-bit */
	.quad 0x00CF92000000FFFF    /* 0x10 data */
boot_gdt_end:
	.balign 4
boot_gdtr:
	.word boot_gdt_end - boot_gdt - 1
	.long boot_gdt
no_lm_msg:
	.asciz "gem4x86: this build needs a 64-bit CPU (long mode)"

	.section .text
	.code32
	.global _start
	.type _start, @function
_start:
	cli
	cld
	mov  $stack_top, %esp
	call vesa_run               /* the screen mode, from the card's BIOS */
	mov  %eax, %ebp             /* multiboot magic */
	mov  %ebx, %esi             /* multiboot info */

	mov  $0x80000000, %eax      /* long mode? */
	cpuid
	cmp  $0x80000001, %eax
	jb   no_lm
	mov  $0x80000001, %eax
	cpuid
	bt   $29, %edx
	jnc  no_lm

	mov  $boot_pml4, %edi       /* clear PML4 and PDPT */
	xor  %eax, %eax
	mov  $2048, %ecx
	rep stosl
	movl $boot_pdpt + 3, boot_pml4
	movl $boot_pd + 0x0003, boot_pdpt
	movl $boot_pd + 0x1003, boot_pdpt + 8
	movl $boot_pd + 0x2003, boot_pdpt + 16
	movl $boot_pd + 0x3003, boot_pdpt + 24
	mov  $boot_pd, %edi         /* 2048 entries: n * 2 MB, present, RW, large */
	mov  $0x83, %eax
	mov  $2048, %ecx
1:	mov  %eax, (%edi)
	movl $0, 4(%edi)
	add  $0x200000, %eax
	add  $8, %edi
	loop 1b

	mov  %cr4, %eax
	or   $0x20, %eax            /* PAE */
	mov  %eax, %cr4
	mov  $boot_pml4, %eax
	mov  %eax, %cr3
	mov  $0xC0000080, %ecx      /* EFER.LME */
	rdmsr
	or   $0x100, %eax
	wrmsr
	mov  %cr0, %eax
	or   $0x80000001, %eax      /* paging, protection */
	mov  %eax, %cr0
	lgdt boot_gdtr
	ljmp $0x08, $start64

no_lm:	mov  $no_lm_msg, %esi       /* on the VGA text screen and QEMU's debugcon */
	mov  $0xB8000, %edi
2:	lodsb
	test %al, %al
	jz   3f
	outb %al, $0xE9
	mov  $0x4F, %ah
	stosw
	jmp  2b
3:	cli
	hlt
	jmp  3b

	.code64
start64:
	mov  $0x10, %eax
	mov  %eax, %ds
	mov  %eax, %es
	mov  %eax, %ss
	xor  %eax, %eax
	mov  %eax, %fs
	mov  %eax, %gs
	mov  $stack_top, %esp       /* zero-extends: the upper halves are undefined after the switch */
	mov  %ebp, %edi             /* pc_entry(magic, mbi) */
	mov  %esi, %esi
	xor  %ebp, %ebp
	call pc_entry
4:	cli
	hlt
	jmp  4b
	.size _start, . - _start
