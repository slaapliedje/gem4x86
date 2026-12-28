ENTRY(_start)
SECTIONS
{
	. = 0x10000;
	.all : { *(.entry) *(.text .text.*) *(.rodata .rodata.*) *(.data .data.*) *(.bss .bss.* COMMON) . = ALIGN(4); }
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
	ASSERT(. < 0x1C000, "vesa.bin: no room for the real-mode stack")
}
