/* The way down to the video BIOS and back: this file and vesa.c are linked
 * on their own at 0x10000 (arch/pc/vesablob.S puts them there and calls the
 * first instruction, in 32-bit protected mode with paging off). */
#define BASE 0x10000
	.section .entry, "awx"          /* all in here: 16-bit addresses are differences */
	.code32
	.global _start
_start:	jmp  vesa_main

/* void real_int10(struct rm *r): INT 10h with r's registers, which come back */
	.global real_int10
real_int10:
	pushal
	mov  36(%esp), %esi
	mov  $rm, %edi
	mov  $7, %ecx
	rep movsw
	mov  %esp, saved_esp
	cli
	sidt saved_idt
	lgdt gdtr
	ljmp $0x08, $1f
1:	ljmp $0x18, $2f - _start
	.code16
2:	mov  $0x20, %ax                 /* 16-bit segments, then real mode */
	mov  %ax, %ds
	mov  %ax, %es
	mov  %ax, %fs
	mov  %ax, %gs
	mov  %ax, %ss
	mov  %cr0, %eax
	and  $0xFE, %al
	mov  %eax, %cr0
	ljmp $BASE >> 4, $3f - _start
3:	mov  $BASE >> 4, %ax
	mov  %ax, %ds
	mov  %ax, %ss
	mov  $0xFFF0, %sp
	lidtl ivt - _start
	mov  rm - _start + 10, %es
	mov  rm - _start + 0, %ax
	mov  rm - _start + 2, %bx
	mov  rm - _start + 4, %cx
	mov  rm - _start + 6, %dx
	mov  rm - _start + 8, %di
	int  $0x10
	cli
	mov  %ax, %cs:rm - _start + 0
	mov  %bx, %cs:rm - _start + 2
	mov  %cx, %cs:rm - _start + 4
	mov  %dx, %cs:rm - _start + 6
	mov  %di, %cs:rm - _start + 8
	mov  %es, %cs:rm - _start + 10
	mov  %bp, %cs:rm - _start + 12
	mov  %cr0, %eax
	or   $1, %al
	mov  %eax, %cr0
	ljmpl $0x08, $4f
	.code32
4:	mov  $0x10, %ax
	mov  %ax, %ds
	mov  %ax, %es
	mov  %ax, %fs
	mov  %ax, %gs
	mov  %ax, %ss
	mov  saved_esp, %esp
	lidt saved_idt
	cld
	mov  36(%esp), %edi
	mov  $rm, %esi
	mov  $7, %ecx
	rep movsw
	popal
	ret

	.balign 8
gdt:	.quad 0
	.quad 0x00CF9A000000FFFF        /* 0x08 code, 32-bit, flat */
	.quad 0x00CF92000000FFFF        /* 0x10 data, flat */
	.quad 0x00009A010000FFFF        /* 0x18 code, 16-bit, at BASE */
	.quad 0x000092010000FFFF        /* 0x20 data, 16-bit, at BASE */
gdtr:	.word . - gdt - 1
	.long gdt
ivt:	.word 0x3FF
	.long 0
saved_idt:
	.skip 8
saved_esp:
	.long 0
rm:	.skip 14
