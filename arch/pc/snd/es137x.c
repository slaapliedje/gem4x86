/* Ensoniq AudioPCI and the Creative cards that are one (Sound Blaster PCI
 * 64, 128): ES1370 with its AK4531 codec, ES1371/1373 and CT5880 with AC'97. */
#include <tos/kstring.h>
#include "../io.h"
#include "snd.h"

#define R_CTRL   0x00
#define R_STAT   0x04
#define R_PAGE   0x0C
#define R_CODEC  0x10                   /* ES1370 */
#define R_SRC    0x10                   /* ES1371: the rate converter */
#define R_AC97   0x14
#define R_SCTRL  0x20
#define R_COUNT2 0x28                   /* frames between its interrupts, which stay off */
#define R_ADDR2  0x38                   /* on page 12 */
#define R_SIZE2  0x3C
#define DAC2_EN  0x20u

static UWORD io;

static ULONG es_pos(void)
{
	outl((UWORD)(io + R_PAGE), 12);
	return (inl((UWORD)(io + R_SIZE2)) >> 16) % RING;
}

static const struct sndcard c1370 = { "Ensoniq ES1370", 44100, RING, es_pos, snd_put16, NULL };
static const struct sndcard c1371 = { "Ensoniq ES1371", 48000, RING, es_pos, snd_put16, NULL };

static void clear_wait(int reg, ULONG bit)
{
	for (int i = 0; i < 5000 && (inl((UWORD)(io + reg)) & bit); i++)
		snd_udelay(1);
}

static void ak4531(int reg, int v)
{
	clear_wait(R_STAT, 0x400);
	outw((UWORD)(io + R_CODEC), (UWORD)(reg << 8 | v));
}

static void ac97(int reg, int v)
{
	clear_wait(R_AC97, 0x40000000u);
	outl((UWORD)(io + R_AC97), (ULONG)reg << 16 | (ULONG)v);
	clear_wait(R_AC97, 0x40000000u);
}

static void src(ULONG reg, ULONG v)     /* the converter's RAM, while it stands still */
{
	clear_wait(R_SRC, 0x00800000u);
	outl((UWORD)(io + R_SRC), 0x00400000u | reg << 25 | 0x01000000u | v);
}

const struct sndcard *es137x_probe(const struct pcidev *d)
{
	bool isio = false, old = d->vendor == 0x1274 && d->device == 0x5000;
	ULONG ctrl = 0;
	if (!old && !(d->vendor == 0x1274 && (d->device == 0x1371 || d->device == 0x5880)) &&
	    !(d->vendor == 0x1102 && d->device == 0x8938))
		return NULL;
	io = (UWORD)pci_bar(d, 0, &isio, NULL);
	if (!io || !isio)
		return NULL;
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
	outl((UWORD)(io + R_SCTRL), 0);
	if (old) {
		ctrl = 30u << 16 | 2;           /* 1411200 / (30 + 2) Hz; codec on */
		outl((UWORD)(io + R_CTRL), ctrl);
		ak4531(0x16, 3);                /* out of reset, powered */
		snd_wait(1);
		ak4531(0x17, 0);                /* clocks: DAC2's */
		for (int r = 0; r < 4; r++)
			ak4531(r, 0);           /* master and PCM volume: 0 dB */
	} else {
		outl((UWORD)(io + R_CTRL), 0);
		if (pci_read8(d, 8) >= 2) {     /* the later chips hold their codec in reset */
			outl((UWORD)(io + R_STAT), 0x20000000u);
			snd_wait(4);
		}
		outl((UWORD)(io + R_CTRL), 0x4000);     /* AC-link reset */
		snd_udelay(20);
		outl((UWORD)(io + R_CTRL), 0);
		snd_wait(4);
		outl((UWORD)(io + R_SRC), 0x00400000u);
		for (ULONG r = 0; r < 0x80; r++)
			src(r, 0);
		for (ULONG r = 0x70; r <= 0x74; r += 4) {       /* DAC1, DAC2: 48000 Hz */
			src(r, 16u << 4);
			src(r + 1, 16u << 10);
		}
		for (ULONG r = 0x7C; r < 0x80; r++)
			src(r, 1u << 12);       /* volumes: 1 */
		clear_wait(R_SRC, 0x00800000u);
		outl((UWORD)(io + R_SRC), 0);
		ac97(0x00, 0);
		snd_wait(4);
		ac97(0x26, 0);
		ac97(0x02, 0);
		ac97(0x04, 0);
		ac97(0x18, 0x0808);
	}
	outl((UWORD)(io + R_PAGE), 12);
	outl((UWORD)(io + R_ADDR2), (ULONG)(uintptr_t)snd_ring);
	outl((UWORD)(io + R_SIZE2), RING - 1);          /* a frame is 4 bytes, its unit */
	outl((UWORD)(io + R_COUNT2), RING / 4 - 1);
	outl((UWORD)(io + R_SCTRL), 2u << 19 | 3u << 2);        /* DAC2: 16-bit stereo, for ever */
	outl((UWORD)(io + R_CTRL), ctrl | DAC2_EN);
	return old ? &c1370 : &c1371;
}
