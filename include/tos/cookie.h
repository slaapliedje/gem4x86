#ifndef TOS_COOKIE_H
#define TOS_COOKIE_H

#include <tos/types.h>

/* Cookie IDs are LONGs, compared as LONGs: '_CPU' is 0x5F435055 here as on
 * the 68k (the bytes in memory differ; programs never look at those). */
#define COOKIE(a, b, c, d) ((LONG)((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d)))

struct cookie {
	LONG id, value;
};

void cookie_init(void);                 /* empty jar of DEFCSIZE (32) slots */
bool cookie_add(LONG id, LONG value);   /* replaces an existing id */
bool cookie_get(LONG id, LONG *value);
LONG k_ssystem(WORD mode, ULONG arg1, ULONG arg2);  /* GEMDOS Ssystem */

/* gem4x86 cookies. _MCH and _X86 values are ours, chosen to stay clear of
 * Atari's (0 ST, 1 STe, 2 TT, 3 Falcon) and ARAnyM's (5). */
#define MCH_PC      0x00080000L         /* _MCH: IBM PC compatible */
#define MCH_PI      0x00090000L         /* _MCH: Raspberry Pi (gem4pi) */
/* _X86: bits 0-7 CPU family (3 = 386, 4 = 486, 5, 6, 15+ext), then features */
#define X86_FPU     0x0100L
#define X86_CPUID   0x0200L
#define X86_TSC     0x0400L
#define X86_PAE     0x0800L
#define X86_APIC    0x1000L
#define X86_SSE2    0x2000L
#define X86_LM      0x4000L             /* long mode capable */

#endif
