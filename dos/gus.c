/*
 * An UltraSound that is really there (an InterWave: arch/pc/snd/gus.c). The
 * program works its ports itself; its interrupts and the DMA controller go
 * through us, as the controller needs true addresses and serves TOS as well.
 */
#include <stdlib.h>
#include <osbind.h>
#include "rundos.h"
#include <tos/vm86.h>

static u32 card;                        /* what the kernel said; 0: none */
static int going;                       /* a transfer of the real controller */

static long ask(long op, long a, long b, long c) { return __x86_trap14((long)X_VMGUS, op, a, b, c); }

int gus_wanted(void)                    /* before the megabyte is chosen: DMA needs it on a 128 KB boundary */
{
	card = getenv("NOGUS") ? 0 : (u32)ask(0, 0, 0, 0);
	return card != 0;
}

void gus_open(void)
{
	if (card && (cpu.mem & 0x1FFFF || cpu.mem + 0x100000 > 0x1000000 || !ask(1, (long)&cpu, 0, 0)))
		card = 0;
}

u32 gus_card(void) { return card; }
u32 midi_card(void) { return (u32)ask(100, 0, 0, 0); }
long fm_ask(long op, long port, long v) { return ask(op, port, v, 0); }
int gus_channel(void) { return card ? (int)(card >> 16 & 7) : -1; }

void gus_dma(const struct dmach *d, int start)
{
	if (!start) {
		if (going)
			(void)ask(4, 0, 0, 0);
		going = 0;
		return;
	}
	going = (int)ask(3, (long)(cpu.mem + ((u32)(d->page & 0x0E) << 16) + ((u32)d->addr0 << 1)), (long)(d->count0 * 2u + 1), d->mode);
}

/* What is left of the transfer, in words less one, + 0x10000 when it is through; -1: none is going */
long gus_left(void) { return going ? ask(5, 0, 0, 0) : -1; }

void gus_eoi(u32 done)                  /* these interrupts are over */
{
	if (card && done >> (card >> 12 & 15) & 1)
		(void)ask(6, 0, 0, 0);
}

void gus_irq(void)
{
	if (card)
		irq_raise((int)(card >> 12 & 15));
}
