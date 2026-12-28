/* Sound Blaster: 16 (16-bit stereo), Pro (8-bit stereo) and 2.0 (8-bit mono)
 * on the ISA bus, played by auto-initialised DMA. The 1.x cards can't do
 * that. The settings are the usual ones: port 220-280, DMA 1; a 16 says
 * which DMA channels it is set to. Its interrupt stays masked: we ask the
 * DMA controller where it is. */
#include <tos/kstring.h>
#include <tos/kprintf.h>
#include "../io.h"
#include "snd.h"

static UWORD base;
static int chan;
static bool wide, stereo;
LONG pc_cpu_cookie(void);              /* arch/pc/cpu.c */
static struct sndcard card = { NULL, 0, RING, NULL, NULL, NULL };

static bool dsp_out(int v)
{
	for (int i = 0; i < 20000; i++)
		if (!(inb((UWORD)(base + 0xC)) & 0x80)) {
			outb((UWORD)(base + 0xC), (UBYTE)v);
			return true;
		}
	return false;
}

static int dsp_in(void)
{
	for (int i = 0; i < 20000; i++)
		if (inb((UWORD)(base + 0xE)) & 0x80)
			return inb((UWORD)(base + 0xA));
	return -1;
}

static bool dsp_reset(void)
{
	outb((UWORD)(base + 6), 1);
	snd_udelay(10);
	outb((UWORD)(base + 6), 0);
	for (int i = 0; i < 400; i++) {
		if ((inb((UWORD)(base + 0xE)) & 0x80) && inb((UWORD)(base + 0xA)) == 0xAA)
			return true;
		snd_udelay(1);
	}
	return false;
}

static void mixer(int r, int v)
{
	outb((UWORD)(base + 4), (UBYTE)r);
	snd_udelay(2);
	outb((UWORD)(base + 5), (UBYTE)v);
}

static int mixer_in(int r)
{
	outb((UWORD)(base + 4), (UBYTE)r);
	snd_udelay(2);
	return inb((UWORD)(base + 5));
}

static ULONG sb_pos(void)
{
	ULONG a, b, per = stereo ? 2 : 1, all = RING * per;
	int tries = 0;
	do {                                    /* the two halves are read apart */
		a = snd_dma_left(chan);
		b = snd_dma_left(chan);
	} while (a - b > 64 && ++tries < 8);
	(void)inb((UWORD)(base + 0xE));         /* its interrupt: seen */
	if (wide)
		(void)inb((UWORD)(base + 0xF));
	return ((all - 1 - b) & (all - 1)) / per;
}

static void put8(ULONG at, const WORD *lr, ULONG n)
{
	UBYTE *o = (UBYTE *)snd_ring + (stereo ? 2 * at : at);
	if (!lr) {
		memset(o, 0x80, stereo ? 2 * n : n);
		return;
	}
	for (ULONG i = 0; i < n; i++, lr += 2) {
		if (stereo) {
			*o++ = (UBYTE)((lr[0] >> 8) + 128);
			*o++ = (UBYTE)((lr[1] >> 8) + 128);
		} else
			*o++ = (UBYTE)((lr[0] + lr[1]) / 512 + 128);
	}
}

const struct sndcard *sb_probe(void)
{
	static const UWORD ports[4] = { 0x220, 0x240, 0x260, 0x280 };
	int i, major, minor;
	for (i = 0; i < 4; i++) {
		base = ports[i];
		if (dsp_reset())
			break;
	}
	if (i == 4 || !dsp_out(0xE1) || (major = dsp_in()) < 2 || (minor = dsp_in()) < 0) {
		if (i < 4)
			kprintf("sound: a Sound Blaster 1.x at %x, not supported\n", base);
		return NULL;
	}
	/* What the CPU can mix without noticing: 11 kHz on a 386, 22 on a 486 */
	int family = (int)(pc_cpu_cookie() & 0xFF);
	ULONG rate = family <= 3 ? 11025 : family == 4 ? 22050 : 44100;
	int us = family <= 3 ? 90 : 45;         /* a sample, on the 8-bit cards */
	chan = 1;
	card.put = put8;
	card.pos = sb_pos;
	if (major >= 4) {
		int d = mixer_in(0x81);
		card.name = "Sound Blaster 16";
		card.rate = rate;
		stereo = true;
		if (d & 0xE0) {
			wide = true;
			chan = d & 0x20 ? 5 : d & 0x40 ? 6 : 7;
			card.put = snd_put16;
		} else
			chan = d & 1 ? 0 : d & 8 ? 3 : 1;
		mixer(0x30, 0xF8);              /* master and voice: 0 dB */
		mixer(0x31, 0xF8);
		mixer(0x32, 0xF8);
		mixer(0x33, 0xF8);
	} else if (major == 3) {
		card.name = "Sound Blaster Pro";
		us /= 2;                        /* for each side */
		card.rate = 1000000u / (ULONG)us / 2;
		stereo = true;
		mixer(0x22, 0xEE);
		mixer(0x04, 0xEE);
		mixer(0x0E, 0x22);              /* stereo, no filter */
	} else {
		card.name = "Sound Blaster 2.0";
		card.rate = 1000000u / (ULONG)us;
	}
	card.put(0, NULL, RING);
	dsp_out(0xD1);                          /* speaker on */
	if (major == 3) {
		/* A Pro gives its first byte to the right side: one of silence
		 * first, and then left and right are where they belong. */
		snd_dma_start(chan, RING * 2u);
		dsp_out(0x40);
		dsp_out(256 - us);
		dsp_out(0x14);
		dsp_out(0);
		dsp_out(0);
		snd_wait(2);
		(void)inb((UWORD)(base + 0xE));
	}
	snd_dma_start(chan, RING * (stereo ? 2u : 1u) * (wide ? 2u : 1u));
	ULONG n = RING / 4 * (stereo ? 2 : 1) - 1;      /* samples between its interrupts */
	if (major >= 4) {
		dsp_out(0x41);
		dsp_out((int)(rate >> 8));
		dsp_out((int)(rate & 0xFF));
		dsp_out(wide ? 0xB6 : 0xC6);
		dsp_out(wide ? 0x30 : 0x20);
		dsp_out((int)(n & 0xFF));
		dsp_out((int)(n >> 8));
	} else {
		dsp_out(0x40);                  /* 256 - 1000000 / rate */
		dsp_out(256 - us);
		dsp_out(0x48);
		dsp_out((int)(n & 0xFF));
		dsp_out((int)(n >> 8));
		dsp_out(stereo ? 0x90 : 0x1C);
	}
	return &card;
}
