/* The DOS runner's program file (dos/), for Pexec to load in place of a DOS
 * program. Empty in the kernels that can't run it (hosted, long mode). */
	.section .blobs, "a"
	.global dos_prg, dos_prg_end
	.align 4
dos_prg:
#ifdef BLOBFILE
	.incbin BLOBFILE
#endif
dos_prg_end:
	.section .note.GNU-stack,"",@progbits
