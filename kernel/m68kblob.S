/* The 68k runner's program file (m68k/), for Pexec to load in place of a
 * program with 68k code. m68k/m68k.mk names the file for each kernel. */
	.section .blobs, "a"
	.global m68k_prg, m68k_prg_end
	.align 4
m68k_prg:
	.incbin BLOBFILE
m68k_prg_end:
	.section .note.GNU-stack,"",@progbits
