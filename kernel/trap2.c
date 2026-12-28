/* Trap #2 in the free kernel, which has no VDI and AES of its own: a program takes the vector (Setexc 34) and is
 * both, as XGEM does. A handler is LONG vec(LONG d0, LONG d1), called in ring 0. */
#include <tos/vdi.h>

extern const char tos_free[];
const char tos_free[] = "no Atari in here";     /* tests/gem68.py looks for it */

static LONG nobody(LONG d0, LONG d1)
{
	(void)d1;
	return d0 == 0x73 ? 0 : d0 == -2 ? -2 : -32;    /* the VDI; "is there a GDOS?"; the AES */
}

static LONG (*vec)(LONG d0, LONG d1) = nobody;

LONG trap2_setvec(LONG v)
{
	LONG old = (LONG)(uintptr_t)vec;
	if (v != -1 && v)
		vec = (LONG (*)(LONG, LONG))(uintptr_t)v;
	return old;
}

__attribute__((no_sanitize("function")))       /* a program's function has no type signature */
LONG trap2_dispatch(const LONG *args)
{
	return vec(args[0], args[1]);
}
