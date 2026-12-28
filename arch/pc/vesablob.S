/* vesa_run: called by the start-up code (boot.S, boot64.S) in 32-bit mode with
 * the loader's eax and ebx, which it keeps. Copies vesa.bin to 0x10000, where
 * real mode can run it, and puts back what was there: the loader may have
 * left its information in low memory. The result is in vesa_fb. */
#define BASE 0x10000
	.data
	.balign 4
	.global vesa_fb
vesa_fb:	.skip 20 + 9728 + 168                /* base, pitch, width, height, bits a pixel; base 0: none */
vesa_mbi:	.skip 120
	.global vesa_cmd, vesa_again
vesa_cmd:	.skip 256 + 96
vesa_again:	.long 1                 /* what vesa_rerun is for: 1 the same mode again, 2 the one now in vesa_cmd */
/* More boot words, written into the file (tools/remote.py kernel FILE "words"):
 * for a trial start whose command line isn't to be changed. */
	.global boot_words
boot_words:	.asciz "@WORDS@"
	.skip 88

	.section .boottables, "aw", @nobits
	.balign 4096
vesa_save:	.skip 65536
	.global vesa_low
vesa_low:	.skip 1536              /* the interrupt vectors and the BIOS's data, before we touch them */
	.global vesa_dummy
vesa_dummy:	.skip 20 + 9728 + 168

	.section .rodata
	.balign 4
vesa_bin:	.incbin BLOBFILE
	.balign 4
vesa_end:

	.section .text
	.code32
	.global vesa_run
vesa_run:
	pushal
	cld
	mov  %eax, %edx
	xor  %esi, %esi
	mov  $vesa_low, %edi
	mov  $384, %ecx
	rep movsl
	mov  %edx, %eax
	cmp  $0x2BADB002, %eax
	jne  9f
	mov  %ebx, %esi                 /* the loader's information may lie where we go */
	mov  $vesa_mbi, %edi
	mov  $30, %ecx
	rep movsl
	testl $4, vesa_mbi
	jz   2f
	mov  vesa_mbi + 16, %esi
	mov  $vesa_cmd, %edi
	mov  $255, %ecx
1:	lodsb
	stosb
	test %al, %al
	jz   3f
	loop 1b
	inc  %edi
3:	dec  %edi                       /* over the 0 */
	mov  $boot_words + 8, %esi
	mov  $88, %ecx
	rep movsb
	mov  $vesa_cmd, %esi            /* boot word "efi": there is no BIOS to ask */
4:	mov  (%esi), %eax
	and  $0xFFFFFF, %eax
	cmp  $0x696665, %eax            /* e f i */
	je   9f
	inc  %esi
	cmpb $0, (%esi)
	jne  4b
2:	mov  $BASE, %esi
	mov  $vesa_save, %edi
	mov  $16384, %ecx
	rep movsl
	mov  $vesa_bin, %esi
	mov  $BASE, %edi
	mov  $vesa_end, %ecx
	sub  %esi, %ecx
	shr  $2, %ecx
	rep movsl
	push $vesa_fb
	push $vesa_cmd
	push $vesa_mbi
	mov  $BASE, %eax
	call *%eax
	add  $12, %esp
	mov  $vesa_save, %esi
	mov  $BASE, %edi
	mov  $16384, %ecx
	rep movsl
9:	popal
	ret

#ifdef __i386__
/* vesa_rerun: the same mode once more, or another one, in the running kernel (arch/pc/fb.c, fb_again: interrupts
 * off, the BIOS's low memory in place, 0x10000 to 0x1FFFF free). The caller loads our GDT again. */
	.global vesa_rerun
vesa_rerun:
	pushal
	cld
	mov  $vesa_bin, %esi
	mov  $BASE, %edi
	mov  $vesa_end, %ecx
	sub  %esi, %ecx
	shr  $2, %ecx
	rep movsl
	mov  %cr0, %ebx
	mov  %ebx, %eax
	and  $0x7FFFFFFF, %eax
	mov  %eax, %cr0
	jmp  1f
1:	mov  vesa_again, %eax
	mov  %eax, vesa_dummy + 4       /* pitch 1: this is the second time */
	movl $0, vesa_dummy
	push $vesa_dummy
	push $vesa_cmd
	push $vesa_mbi
	mov  $BASE, %eax
	call *%eax
	add  $12, %esp
	mov  %cr3, %eax
	mov  %eax, %cr3
	mov  %ebx, %cr0
	jmp  1f
1:	popal
	ret
#endif
