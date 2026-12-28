#ifndef PC_IO_H
#define PC_IO_H

#include <tos/types.h>

static inline void outb(UWORD port, UBYTE v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port)); }
static inline void outw(UWORD port, UWORD v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port)); }
static inline UBYTE inb(UWORD port)
{
	UBYTE v;
	__asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
	return v;
}

static inline UWORD inw(UWORD port)
{
	UWORD v;
	__asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
	return v;
}
static inline void outl(UWORD port, ULONG v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port)); }
static inline ULONG inl(UWORD port)
{
	ULONG v;
	__asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
	return v;
}

#endif
