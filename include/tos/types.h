/* Atari TOS base types for the x86 port.
 * The 68k sources assume 16-bit int; here int is 32 bits, so WORD and LONG
 * are fixed-width and every Atari structure must use them, never int. */
#ifndef TOS_TYPES_H
#define TOS_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef int8_t   BYTE;
typedef uint8_t  UBYTE;
typedef int16_t  WORD;
typedef uint16_t UWORD;
typedef long     LONG;           /* as in Atari portab.h; 32 bits on ILP32 */
typedef unsigned long ULONG;

/* Track B decision 1: ILP32. AES objects store pointers in LONG fields. */
_Static_assert(sizeof(void *) == 4, "gem4x86 is ILP32: pointers must fit a LONG");
_Static_assert(sizeof(long) == 4, "gem4x86 is ILP32");
_Static_assert(sizeof(WORD) == 2 && sizeof(LONG) == 4, "WORD/LONG widths");

/* Atari files (RSC, FNT, IMG, PRG headers) are big-endian on disk. */
static inline UWORD be16(UWORD v) { return (UWORD)((v >> 8) | (v << 8)); }
static inline ULONG be32(ULONG v)
{
	return (v >> 24) | ((v >> 8) & 0xff00u) | ((v << 8) & 0xff0000u) | (v << 24);
}

#endif
