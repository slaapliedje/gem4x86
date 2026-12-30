/* Crystal CS4232 to CS4239 on ISA (the Orpheus cards, many mainboards), by
 * their Windows Sound System half: 16-bit stereo, played by auto-initialised
 * DMA. The chip is plug and play: a BIOS that does that has given it its
 * addresses, or else we do. We ask the DMA controller where it is and use no
 * interrupt, so it gets none: a line it drives can't be shared. */
#include <tos/arch.h>
#include <tos/kstring.h>
#include <tos/kprintf.h>
#include "../io.h"
#include <tos/panic.h>
#include "snd.h"

LONG pc_cpu_cookie(void);               /* arch/pc/cpu.c */

/* ---- ISA plug and play ---------------------------------------------------------------- */

static UWORD rport;

static void pw(int reg, int v)
{
	outb(0x279, (UBYTE)reg);
	outb(0xA79, (UBYTE)v);
}
static int pr(int reg)
{
	outb(0x279, (UBYTE)reg);
	return inb(rport);
}

static void key(void)                   /* all cards listen after these 32 bytes */
{
	int c = 0x6A;
	outb(0x279, 0);
	outb(0x279, 0);
	for (int i = 0; i < 32; i++) {
		outb(0x279, (UBYTE)c);
		c = c >> 1 | ((c ^ c >> 1) & 1) << 7;
	}
}

/* One card wins: the others hear its serial number's bits and step back. */
static bool isolate(int number, UBYTE *id)
{
	int sum = 0x6A, given = 0;
	bool any = false;
	pw(3, 0);
	pw(0, rport >> 2);
	snd_udelay(1000);
	outb(0x279, 1);
	snd_udelay(1000);
	for (int i = 0; i < 72; i++) {
		int a = inb(rport);
		snd_udelay(250);
		int b = inb(rport), bit = a == 0x55 && b == 0xAA;
		snd_udelay(250);
		any |= bit;
		if (i < 32)
			id[i / 8] = (UBYTE)(id[i / 8] >> 1 | bit << 7);
		if (i < 64)
			sum = (((sum ^ sum >> 1) & 1) ^ bit) << 7 | sum >> 1;
		else
			given |= bit << (i - 64);
	}
	if (!any || sum != given)
		return false;
	pw(6, number);
	snd_udelay(250);
	return true;
}

static int resource(void)
{
	for (int i = 0; i < 100; i++) {
		if (pr(5) & 1)
			return pr(4);
		snd_udelay(100);
	}
	return -1;
}

/* The logical device with this name on the card just woken, or -1 */
static int logical(const UBYTE *name)
{
	int n = -1, tag, len, c;
	UBYTE d[4];
	for (int i = 0; i < 9; i++)
		(void)resource();               /* its serial number again */
	for (int count = 0; count < 400; count++) {
		if ((tag = resource()) < 0)
			return -1;
		if (tag & 0x80) {
			if ((len = resource()) < 0 || (c = resource()) < 0)
				return -1;
			len |= c << 8;
		} else
			len = tag & 7;
		if ((tag & 0xF8) == 0x78)       /* the end */
			return -1;
		for (int i = 0; i < len; i++) {
			if ((c = resource()) < 0)
				return -1;
			if (i < 4)
				d[i] = (UBYTE)c;
		}
		if ((tag & 0xF8) == 0x10) {
			n++;
			if (len >= 4 && !memcmp(d, name, 4))
				return n;
		}
	}
	return -1;
}

/* A CS4237B without an EEPROM of its own (the Orpheus cards) starts with settings that leave its output
 * nearly silent. This gives it the ones its DOS software does: the hardware configuration of the
 * datasheet's table 2, with external synthesis off the data bus. The chip has a second way to be set
 * up for this, by a key of its own; afterwards all its addresses have to be given again. */
#define CONTROL 0x538

static void own_way(const UBYTE *p, unsigned n)
{
	static const UBYTE k[32] = { 0x96, 0x35, 0x9A, 0xCD, 0xE6, 0xF3, 0x79, 0xBC, 0x5E, 0xAF, 0x57, 0x2B, 0x15, 0x8A, 0xC5, 0xE2,
	                             0xF1, 0xF8, 0x7C, 0x3E, 0x9F, 0x4F, 0x27, 0x13, 0x09, 0x84, 0x42, 0xA1, 0xD0, 0x68, 0x34, 0x1A };
	for (int i = 0; i < 32; i++)
		outb(0x279, k[i]);
	for (; n--; snd_udelay(5))
		outb(0x279, *p++);
	snd_udelay(5000);
}

static void configure(void)
{
	static const UBYTE addresses[] = { 6, 1, 0x15, 0, 0x33, 0, 0x15, 2, 0x33, 0, 0x15, 2, 0x47, CONTROL >> 8, CONTROL & 0xFF, 0x33, 1,
	                                   0x15, 0, 0x47, 5, 0x34, 0x48, 3, 0x88, 0x42, 2, 0x20, 0x2A, 1, 0x25, 4, 0x33, 1,
	                                   0x15, 1, 0x47, 0x02, 0x00, 0x33, 1, 0x79 };       /* and the game port */
	static const UBYTE load[] = { 0x57, 0xAA, 0x00, 0x40, 0x00, 0x03, 0x02, 0x0C, 0x0B, 0x20, 0x04, 0x08, 0x10, 0x80, 0x00, 0x00, 0x00,
	                              0x48, 0x75, 0xB9, 0xFC, 0x10, 0x03 };
	own_way(addresses, sizeof addresses);
	for (unsigned i = 0; i < sizeof load; i++, snd_udelay(5))
		outb(CONTROL + 5, load[i]);
	outb(CONTROL + 6, 0);
	snd_udelay(100);
	outb(CONTROL + 5, 0x5A);                /* use it */
	snd_udelay(50000);
	own_way(addresses, sizeof addresses);
	snd_udelay(20000);
	outb(CONTROL + 3, 8);                   /* the wavetable's and the digital port: off */
	outb(CONTROL + 4, 0);
	outb(CONTROL + 2, 0);                   /* everything has power */
	outb(CONTROL, 0);
}

static bool orpheus;

static bool pnp_find(UWORD *base, int *dma)
{
	static const UBYTE name[4] = { 0x0E, 0x63, 0x00, 0x00 };        /* CSC0000 */
	static const UWORD ports[] = { 0x213, 0x233, 0x253, 0x273, 0x293, 0x2B3, 0x3E3 };
	bool found = false, bare = false;
	int cards = 0;
	UBYTE id[9][4];
	key();
	pw(2, 4);                               /* forget the numbers, keep the settings */
	snd_udelay(2000);
	for (unsigned i = 0; !cards && i < sizeof ports / sizeof *ports; i++) {
		rport = ports[i];
		while (cards < 8 && isolate(cards + 1, id[cards + 1])) {
			const UBYTE *v = id[++cards];
			kprintf("isa pnp: card %d is %c%c%c%02x%02x\n", cards, '@' + (v[0] >> 2 & 31), '@' + ((v[0] & 3) << 3 | v[1] >> 5), '@' + (v[1] & 31), v[2], v[3]);
		}
	}
	for (int k = 1; k <= cards; k++)
		if (id[k][0] == 0x1E && id[k][1] == 0x56 && id[k][2] == 0 && id[k][3] == 1) {     /* GRV0001 */
			pw(3, k);
			snd_udelay(250);
			gus_pnp(pw);
		}
	for (int k = 1; k <= cards && !found; k++) {
		pw(3, k);
		snd_udelay(250);
		int n = logical(name);
		if (n < 0 && id[k][0] == name[0] && id[k][1] == name[1])
			n = 0;                          /* Crystal's, by another name */
		if (n < 0)
			continue;
		pw(7, n);
		*base = (UWORD)(pr(0x60) << 8 | pr(0x61));
		*dma = pr(0x74) & 7;
		if (!(pr(0x30) & 1) || !*base || (*dma != 0 && *dma != 1 && *dma != 3)) {
			static const UBYTE set[][2] = { { 0x30, 0 }, { 0x60, 0x05 }, { 0x61, 0x34 }, { 0x62, 0x03 }, { 0x63, 0x88 },
			        { 0x64, 0x02 }, { 0x65, 0x20 }, { 0x70, 0 }, { 0x74, 1 }, { 0x75, 4 }, { 0x30, 1 } };
			for (unsigned i = 0; i < sizeof set / sizeof *set; i++)
				pw(set[i][0], set[i][1]);
			*base = 0x534;
			*dma = 1;
			snd_udelay(1000);
		}
		if (id[k][0] == name[0] && id[k][1] == name[1]) {      /* the game port, Crystal's second device */
			pw(7, 1);
			pw(0x60, 0x02);
			pw(0x61, 0x00);
			pw(0x30, 1);
		}
		found = true;
		bare = id[k][0] == 0x0E && id[k][1] == 0x63 && id[k][2] == 0x75 && id[k][3] == 0x37;
	}
	pw(2, 2);                               /* no longer listening */
	orpheus = bare;
	if (bare) {
		configure();
		*base = 0x534;
		*dma = 1;
	}
	return found;
}

/* ---- the codec ------------------------------------------------------------------------- */

static UWORD base;
static int chan;

static void settle(void)
{
	for (int i = 0; i < 50000 && (inb(base) & 0x80); i++)
		snd_udelay(1);
}
static void cw(int r, int v)            /* r with 0x40: the clock may change */
{
	settle();
	outb(base, (UBYTE)r);
	outb((UWORD)(base + 1), (UBYTE)v);
}
static int cr(int r)
{
	settle();
	outb(base, (UBYTE)r);
	return inb((UWORD)(base + 1));
}

/* The chip's own FM synthesis, OPL3-compatible, at the address the card was given (388h). (The Yamaha
 * chip an Orpheus has besides is behind the Crystal's external bus, and doesn't answer there.) */
static bool has_fm;
static void own_fm(void)
{
	static const UBYTE sel[] = { 0x48, 0x68, 0x78 };        /* X4, X6, X7 */
	int x4;
	cw(12, 0x60);                           /* mode 3: the registers behind I23 */
	cw(23, sel[0]);
	x4 = inb((UWORD)(base + 1));
	outb((UWORD)(base + 1), (UBYTE)((x4 & ~4) | 0x10));     /* on, its volume in X6 and X7 alone */
	snd_udelay(2000);
	has_fm = fm_init();
	if (has_fm)
		for (int i = 1; i < 3; i++) {
			cw(23, sel[i]);
			outb((UWORD)(base + 1), 0);             /* 0 dB */
		}
	else {
		cw(23, sel[0]);
		outb((UWORD)(base + 1), (UBYTE)x4);
	}
	outb(base, 23);
	cw(12, 0x40);
}

static ULONG cs_pos(void)
{
	ULONG a, b, all = RING * 4;
	int tries = 0;
	do {                                    /* the two halves are read apart */
		a = snd_dma_left(chan);
		b = snd_dma_left(chan);
	} while (a - b > 64 && ++tries < 8);
	return ((all - 1 - b) & (all - 1)) / 4;
}

/* The FM chip (X6, X7: 1.5 dB steps down) and, on an Orpheus, what comes in by the line input (I18, I19: 8 is
 * 0 dB, 31 is -34.5; bit 7 off): its UltraSound part and its wavetable board. */
static bool line_in;
static void cs_music(UWORD f)
{
	int n = 0;
	ULONG v = 32768;
	while (n < 32 && v > f + 1000u * (f > 8000)) {  /* 1.5 dB at a time */
		v = v * 27571 >> 15;
		n++;
	}
	ULONG s = arch_irq_save();
	if (has_fm) {
		cw(12, 0x60);
		for (int i = 0; i < 2; i++) {
			cw(23, i ? 0x78 : 0x68);
			outb((UWORD)(base + 1), (UBYTE)(!f || n > 31 ? 0x80 : n));
		}
		outb(base, 23);
		cw(12, 0x40);
	}
	if (line_in) {
		int g = !f ? 0xE8 : 0x60 | (8 + n > 31 ? 31 : 8 + n);
		cw(18, g);
		cw(19, g);
	}
	arch_irq_restore(s);
}

static struct sndcard card = { "Crystal CS423x", 0, RING, cs_pos, snd_put16, cs_music };

const struct sndcard *cs423x_probe(void)
{
	bool found = pnp_find(&base, &chan), gus = gus_init();
	if (!found)
		return NULL;
	settle();
	cw(12, 0x40);
	if ((cr(12) & 0x8F) == 0x8F || (inb(base) & 0x80)) {
		kprintf("sound: the Crystal at %x does not answer\n", base);
		return NULL;
	}
	int family = (int)(pc_cpu_cookie() & 0xFF);     /* what the CPU can mix without noticing */
	card.rate = family <= 3 ? 11025 : family == 4 ? 22050 : 44100;
	cw(6, 0x80);                            /* silent meanwhile */
	cw(7, 0x80);
	cw(10, 0);                              /* no interrupts */
	cw(0x40 | 8, 0x50 | (family <= 3 ? 0x03 : family == 4 ? 0x07 : 0x0B));  /* 16-bit stereo */
	settle();
	cw(0x40 | 9, 0x0C);                     /* one DMA channel */
	settle();
	outb(base, 9);
	snd_udelay(100);
	for (int i = 0; i < 1000 && (cr(11) & 0x20); i++)       /* it calibrates itself */
		snd_udelay(100);
	card.put(0, NULL, RING);
	snd_dma_start(chan, 4 * RING);
	cw(15, (int)((RING - 1) & 0xFF));
	cw(14, (int)((RING - 1) >> 8));
	cw(9, 0x0D);                            /* play */
	cw(6, 0);
	cw(7, 0);
	if (gus) {                              /* on an Orpheus it comes in by the line input: 0 dB */
		line_in = true;
		cw(18, 0x68);
		cw(19, 0x68);
	}
	if (orpheus && !cmdline_has("softfm"))
		own_fm();
	return &card;
}
