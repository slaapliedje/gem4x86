/* AC'97: the sound of Intel's chipsets from the ICH (1999) on, and of the
 * AMD and nVidia ones made alike. The codec runs at its fixed 48 kHz. */
#include <tos/kstring.h>
#include "../io.h"
#include "snd.h"

#define PO_BDBAR 0x10                   /* bus master registers, PCM out */
#define PO_CIV   0x14
#define PO_LVI   0x15
#define PO_PICB  0x18
#define PO_CR    0x1B
#define GLOB_CNT 0x2C
#define GLOB_STA 0x30

#define NBUF 32u
#define PART (RING / NBUF)              /* frames in each */

static UWORD bm;
static struct { ULONG addr, len; } *bdl;

static ULONG ac97_pos(void)
{
	UBYTE i;
	UWORD left;
	do {
		i = inb((UWORD)(bm + PO_CIV));
		left = inw((UWORD)(bm + PO_PICB));
	} while (i != inb((UWORD)(bm + PO_CIV)));
	outb((UWORD)(bm + PO_LVI), (UBYTE)((i + NBUF - 1) % NBUF));     /* never the last one */
	return (i % NBUF * PART + PART - left / 2u) % RING;
}

static const struct sndcard card = { "AC'97", 48000, RING, ac97_pos, snd_put16, NULL };

const struct sndcard *ac97_probe(const struct pcidev *d)
{
	bool io0 = false, io1 = false;
	if (d->vendor != 0x8086 && d->vendor != 0x1022 && d->vendor != 0x10DE)
		return NULL;
	if (d->vendor == 0x8086)                /* ICH4 on: the I/O ports can be off */
		pci_write8(d, 0x41, (UBYTE)(pci_read8(d, 0x41) | 1));
	UWORD mix = (UWORD)pci_bar(d, 0, &io0, NULL);
	bm = (UWORD)pci_bar(d, 1, &io1, NULL);
	if (!mix || !bm || !io0 || !io1 || !(bdl = dma_alloc(NBUF * 8)))
		return NULL;
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);

	outl((UWORD)(bm + GLOB_CNT), 2);        /* out of reset, no interrupts */
	for (int i = 0; i < 200 && !(inl((UWORD)(bm + GLOB_STA)) & 0x100); i++)
		snd_wait(1);
	if (!(inl((UWORD)(bm + GLOB_STA)) & 0x100))
		return NULL;                    /* no codec */
	outw(mix, 0);                           /* reset; then all on, 0 dB */
	snd_wait(2);
	outw((UWORD)(mix + 0x26), 0);
	outw((UWORD)(mix + 0x02), 0);           /* master, headphones, mono */
	outw((UWORD)(mix + 0x04), 0);
	outw((UWORD)(mix + 0x06), 0);
	outw((UWORD)(mix + 0x18), 0x0808);      /* PCM */

	outb((UWORD)(bm + PO_CR), 0);
	outb((UWORD)(bm + PO_CR), 2);
	for (int i = 0; i < 1000 && (inb((UWORD)(bm + PO_CR)) & 2); i++)
		snd_udelay(10);
	for (ULONG i = 0; i < NBUF; i++) {
		bdl[i].addr = (ULONG)(uintptr_t)(snd_ring + 2 * PART * i);
		bdl[i].len = 2 * PART;          /* samples */
	}
	outl((UWORD)(bm + PO_BDBAR), (ULONG)(uintptr_t)bdl);
	outb((UWORD)(bm + PO_LVI), NBUF - 1);
	outb((UWORD)(bm + PO_CR), 1);
	return &card;
}
