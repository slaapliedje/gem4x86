/* The Windows runner's program file (win/), for Pexec to load in place of a Windows
 * program. Empty in the kernels that can't run it (hosted, long mode). */
	.section .blobs, "a"
	.global win_prg, win_prg_end
	.align 4
win_prg:
#ifdef BLOBFILE
	.incbin BLOBFILE
#endif
win_prg_end:
	.section .note.GNU-stack,"",@progbits
