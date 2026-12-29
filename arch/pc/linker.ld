ENTRY(_start)

SECTIONS
{
	/* 64 KB above 1 MB: a DOS program sees its own memory again there, as on an 8086,
	 * while the first instructions of a trap run on its page tables (arch/pc/v86.c) */
	. = 1M + 64K;
	__kernel_start = .;
	.text : ALIGN(4K) {
		KEEP(*(.multiboot))
		*(.text .text.*)
	}
	/* what programs in ring 3 may use of the kernel: code (gemdos/gate.S) and,
	 * read-only, what Keytbl and Getbpb hand them (.udata: kernel/kbd.c, disk.c) */
	.utext  : ALIGN(4K) {
		__utext_start = .;
		*(.utext) *(.udata)
		. = ALIGN(4K);
		__utext_end = .;
	}
	.rodata : ALIGN(4K) { *(.rodata .rodata.*) }
	.data   : ALIGN(4K) { *(.data .data.*) }
	.bss    : ALIGN(4K) {
		__bss_start = .;
		*(COMMON)
		*(.bss .bss.*)
		__bss_end = .;
	}
	.boottables (NOLOAD) : ALIGN(4K) { *(.boottables) }   /* boot64.S: in use while pc_entry clears .bss */
	/* The runners' programs (kernel/?blob.S), last: arch_memory() takes them out of the way */
	.blobs  : ALIGN(4K) { __blobs = .; KEEP(*(.blobs)) }
	__kernel_end = .;
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
