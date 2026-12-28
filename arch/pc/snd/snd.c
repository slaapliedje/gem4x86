/* Finding the sound card: PCI first, then on the ISA bus a Crystal or a Sound Blaster. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kstring.h>
#include <tos/panic.h>
#include "../io.h"
#include "snd.h"

WORD *snd_ring;

void snd_put16(ULONG at, const WORD *lr, ULONG n)
{
	if (lr)
		memcpy(snd_ring + 2 * at, lr, 4 * n);
	else
		memset(snd_ring + 2 * at, 0, 4 * n);
}

void snd_wait(ULONG ticks)
{
	for (ULONG t = sv.hz_200; sv.hz_200 - t <= ticks;)
		arch_idle();
}

void snd_udelay(int us)                 /* at least: a port read takes about 1 us */
{
	while (us-- > 0)
		(void)inb(0x61);
}

/* ---- the DMA controllers: 0-3 count bytes, 5-7 words ----------------------------- */

void snd_dma_start(int chan, ULONG bytes)
{
	bool wide = chan > 3;
	static const UBYTE page[8] = { 0x87, 0x83, 0x81, 0x82, 0, 0x8B, 0x89, 0x8A };
	ULONG a = (ULONG)(uintptr_t)snd_ring, n = bytes;
	int c = chan & 3;
	UWORD reg = (UWORD)(wide ? 0xC0 + 4 * c : 2 * c), cnt = (UWORD)(wide ? reg + 2 : reg + 1);
	if (wide) {
		n /= 2;
		a = (a & 0xFF0000) | (a >> 1 & 0xFFFF);
	}
	n--;
	outb(wide ? 0xD4 : 0x0A, (UBYTE)(4 | c));
	outb(wide ? 0xD8 : 0x0C, 0);
	outb(wide ? 0xD6 : 0x0B, (UBYTE)(0x58 | c));    /* single, auto-init, memory to card */
	outb(reg, (UBYTE)a);
	outb(reg, (UBYTE)(a >> 8));
	outb(page[chan], (UBYTE)(a >> 16));
	outb(cnt, (UBYTE)n);
	outb(cnt, (UBYTE)(n >> 8));
	outb(wide ? 0xD4 : 0x0A, (UBYTE)c);
}

ULONG snd_dma_left(int chan)
{
	bool wide = chan > 3;
	UWORD cnt = (UWORD)(wide ? 0xC2 + 4 * (chan & 3) : 2 * chan + 1);
	outb(wide ? 0xD8 : 0x0C, 0);
	ULONG v = inb(cnt);
	return v | (ULONG)inb(cnt) << 8;
}

void snd_init(void);
void snd_init(void)
{
	const struct sndcard *c = NULL;
	struct pcidev *p;

	if (cmdline_has("nosound"))
		return;
	ULONG r = (ULONG)(uintptr_t)dma_alloc(4 * RING);
	if (r && (r & 0xFFFF) > 0x10000 - 4 * RING)     /* ISA DMA stays in its 64 KB */
		r = (ULONG)(uintptr_t)dma_alloc(4 * RING);
	if (!r || (r & 0xFFFF) > 0x10000 - 4 * RING)
		return;
	snd_ring = (WORD *)(uintptr_t)r;
	mpu_init();
	const struct sndcard *isa = cs423x_probe();     /* finds an UltraSound, too */
	for (int i = 0; !c && (p = pci_class(0x040300, 0xFFFF00, i)) != NULL; i++)
		c = hda_probe(p);
	for (int i = 0; !c && (p = pci_class(0x040100, 0xFFFF00, i)) != NULL; i++) {
		c = es137x_probe(p);
		if (!c)
			c = ac97_probe(p);
	}
	if (!c)
		c = isa;
	if (!c)
		c = sb_probe();
	if (c)
		snd_start(c);
}
