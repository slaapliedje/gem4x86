/*
 * A 3dfx card for DOS programs that drive it themselves (Glide, linked in or as GLIDE2X.OVL). They look for
 * it on the PCI bus by ports CF8h and CFCh. The first such look asks the kernel for the card (X_GLIDE,
 * tos/glide.h); it is then the only device on the bus. Its registers and memory are where the program
 * finds them: DPMI's 0800h leaves addresses as they are. Its ports go through here, whole, not by bytes.
 */
#include <osbind.h>
typedef long LONG;
typedef unsigned long ULONG;
#include <tos/glide.h>
#include "rundos.h"

static struct glide_card card;
static int asked;

static int is_card(u32 p, int size)
{
	if (p == 0xCF8 && size == 4 && !asked && hw) {
		asked = 1;
		card.size = sizeof card;
		if (__x86_trap14((long)X_GLIDE, 0L, (long)&card, 0L) != 1)
			card.size = 0;
	}
	return card.size && ((p == 0xCF8 && size == 4) || (p >= 0xCFC && p <= 0xCFF) || (p >= card.io && p < card.io + 0x100));
}

int voodoo_in(u32 p, int size, u32 *v)
{
	if (!is_card(p, size))
		return 0;
	*v = (u32)__x86_trap14((long)X_GLIDE, 1L, (long)(p | (u32)size << 16), 0L);
	return 1;
}

int voodoo_out(u32 p, u32 v, int size)
{
	if (!is_card(p, size))
		return 0;
	(void)__x86_trap14((long)X_GLIDE, 1L, (long)(p | (u32)size << 16 | 1u << 24), (long)v);
	return 1;
}
