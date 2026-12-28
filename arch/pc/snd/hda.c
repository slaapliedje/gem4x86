/* Intel High Definition Audio: nearly every PC since 2004. Commands go to
 * the codec through a ring in memory (CORB), answers come back in another
 * (RIRB). The codec is a graph; every output pin that is wired to something
 * gets a way to a converter, and all converters play the same stream. */
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "snd.h"

#define GCAP     0x00
#define GCTL     0x08
#define STATESTS 0x0E
#define INTCTL   0x20
#define CORBLBASE 0x40
#define CORBWP   0x48
#define CORBRP   0x4A
#define CORBCTL  0x4C
#define CORBSIZE 0x4E
#define RIRBLBASE 0x50
#define RIRBWP   0x58
#define RINTCNT  0x5A
#define RIRBCTL  0x5C
#define RIRBSTS  0x5D
#define RIRBSIZE 0x5E
#define DPLBASE  0x70
/* a stream's registers */
#define SD_CTL   0x00
#define SD_STS   0x03
#define SD_LPIB  0x04
#define SD_CBL   0x08
#define SD_LVI   0x0C
#define SD_FMT   0x12
#define SD_BDPL  0x18
#define SD_BDPU  0x1C

#define FORMAT   0x0011u                /* 48 kHz, 16-bit, stereo */
#define TAG      1u

/* widget types */
enum { W_DAC = 0, W_ADC, W_MIX, W_SEL, W_PIN };
#define TYPE(c)  ((c) >> 20 & 15)

static volatile UBYTE *hc, *sd;
struct shared {                         /* one page */
	ULONG corb[256];
	ULONG rirb[256][2];
	ULONG bdl[4][4];
};
static struct shared *m;
static UWORD corb_n, rirb_n, corb_wp, rirb_rp;
static ULONG cad, fg_out, fg_in;        /* the codec; its function group's amplifiers */

static UBYTE r8(volatile UBYTE *b, int r) { return b[r]; }
static UWORD r16(volatile UBYTE *b, int r) { return *(volatile UWORD *)(volatile void *)(b + r); }
static ULONG r32(volatile UBYTE *b, int r) { return *(volatile ULONG *)(volatile void *)(b + r); }
static void w8(volatile UBYTE *b, int r, UBYTE v) { b[r] = v; }
static void w16(volatile UBYTE *b, int r, UWORD v) { *(volatile UWORD *)(volatile void *)(b + r) = v; }
static void w32(volatile UBYTE *b, int r, ULONG v) { *(volatile ULONG *)(volatile void *)(b + r) = v; }

static ULONG hda_pos(void) { return r32(sd, SD_LPIB) / 4 % RING; }
static const struct sndcard card = { "Intel HD Audio", 48000, RING, hda_pos, snd_put16, NULL };

/* ---- commands ---------------------------------------------------------------------- */

static ULONG verb(ULONG nid, ULONG v)   /* v: 20 bits; 0 also when nothing answers */
{
	corb_wp = (UWORD)((corb_wp + 1) % corb_n);
	m->corb[corb_wp] = cad << 28 | nid << 20 | v;
	__asm__ volatile("" : : : "memory");
	w16(hc, CORBWP, corb_wp);
	for (int i = 0; i < 20000; i++) {
		if (r16(hc, RIRBWP) % rirb_n != rirb_rp) {
			rirb_rp = (UWORD)((rirb_rp + 1) % rirb_n);
			w8(hc, RIRBSTS, 5);
			if (m->rirb[rirb_rp][1] & 0x10) {       /* not asked for: a jack */
				i = 0;
				continue;
			}
			return *(volatile ULONG *)&m->rirb[rirb_rp][0];
		}
		snd_udelay(1);
	}
	return 0;
}

static ULONG param(ULONG nid, ULONG p) { return verb(nid, 0xF0000 | p); }

/* ---- the codec's graph --------------------------------------------------------------- */

static int inputs(ULONG nid, UBYTE *list, int max)
{
	ULONG len = param(nid, 0x0E), v = 0;
	bool wide = len >> 7 & 1;
	int n = 0;
	ULONG prev = 0;
	len &= 0x7F;
	for (ULONG i = 0; i < len && n < max; i++) {
		ULONG per = wide ? 2 : 4, e;
		if (i % per == 0)
			v = verb(nid, 0xF0200 | i);
		e = v >> (i % per * (wide ? 16 : 8)) & (wide ? 0xFFFF : 0xFF);
		bool range = e >> (wide ? 15 : 7) & 1;
		e &= 0x7F;
		if (range)
			while (prev && prev < e && n < max)
				list[n++] = (UBYTE)++prev;
		else
			list[n++] = (UBYTE)e;
		prev = e;
	}
	return n;
}

/* An amplifier on, at 0 dB: the output's, or that of input i. */
static void unmute(ULONG nid, ULONG caps, int i)
{
	if (!(caps & (i < 0 ? 4u : 2u)))
		return;
	ULONG amp = caps & 8 ? param(nid, i < 0 ? 0x12 : 0x0D) : i < 0 ? fg_out : fg_in;
	verb(nid, 0x30000 | (i < 0 ? 0xB000u : 0x7000u | (ULONG)i << 8) | (amp & 0x7F));
}

static bool route(ULONG nid, int depth) /* from here back to a converter */
{
	UBYTE in[32];
	ULONG caps = param(nid, 9), type = TYPE(caps);
	if (caps & 0x200)                       /* digital */
		return false;
	if (type == W_DAC) {
		verb(nid, 0x70500);
		verb(nid, 0x20000 | FORMAT);
		verb(nid, 0x70600 | TAG << 4);
		unmute(nid, caps, -1);
		return true;
	}
	if (depth > 5 || (type != W_MIX && type != W_SEL && !(type == W_PIN && depth == 0)))
		return false;
	int n = inputs(nid, in, 32);
	for (int i = 0; i < n; i++) {
		if (!route(in[i], depth + 1))
			continue;
		verb(nid, 0x70500);
		if (type != W_MIX && n > 1)
			verb(nid, 0x70100 | (ULONG)i);
		unmute(nid, caps, i);
		unmute(nid, caps, -1);
		return true;
	}
	return false;
}

static int codec_start(void)            /* how many outputs play */
{
	int outs = 0;
	ULONG sub = param(0, 4);
	for (ULONG f = sub >> 16 & 0xFF, fe = f + (sub & 0xFF); f < fe; f++) {
		if ((param(f, 5) & 0xFF) != 1)          /* audio */
			continue;
		verb(f, 0x70500);
		snd_wait(2);
		fg_in = param(f, 0x0D);
		fg_out = param(f, 0x12);
		ULONG ws = param(f, 4);
		for (ULONG w = ws >> 16 & 0xFF, we = w + (ws & 0xFF); w < we; w++) {
			ULONG caps = param(w, 9), pin, cfg, dev;
			if (TYPE(caps) != W_PIN || (caps & 0x200))
				continue;
			pin = param(w, 0x0C);
			cfg = verb(w, 0xF1C00);
			dev = cfg >> 20 & 15;
			if (!(pin & 0x10) || cfg >> 30 == 1 || dev > 2)
				continue;               /* line out, speaker, headphones */
			if (!route(w, 0))
				continue;
			verb(w, 0x70700 | (pin & 8 && dev == 2 ? 0xC0u : 0x40u));
			if (pin & 0x10000)
				verb(w, 0x70C02);       /* the amplifier outside */
			outs++;
		}
	}
	return outs;
}

/* ---- the controller -------------------------------------------------------------------- */

static bool wait8(volatile UBYTE *b, int r, UBYTE mask, UBYTE want)
{
	for (int i = 0; i < 10000; i++) {
		if ((r8(b, r) & mask) == want)
			return true;
		snd_udelay(1);
	}
	return false;
}

static UWORD ring_size(int reg)
{
	UBYTE c = r8(hc, reg);
	UBYTE s = c & 0x40 ? 2 : c & 0x20 ? 1 : 0;
	w8(hc, reg, (UBYTE)((c & 0xFC) | s));
	return s == 2 ? 256 : s == 1 ? 16 : 2;
}

const struct sndcard *hda_probe(const struct pcidev *d)
{
	bool isio = false;
	ULONG a = pci_bar(d, 0, &isio, NULL);
	if (!a || isio) {
		kprintf("sound: HD Audio out of reach\n");
		return NULL;
	}
	pci_enable(d, PCI_CMD_MEM | PCI_CMD_MASTER);
	/* The controller's reads must see what is in the CPU's cache. */
	if (d->vendor == 0x8086)
		pci_write8(d, 0x44, (UBYTE)(pci_read8(d, 0x44) & ~7));
	else if (d->vendor == 0x1002 || d->vendor == 0x1022)
		pci_write8(d, 0x42, (UBYTE)((pci_read8(d, 0x42) & ~7) | 2));
	else if (d->vendor == 0x10DE)
		pci_write8(d, 0x4E, (UBYTE)(pci_read8(d, 0x4E) | 0x0F));
	hc = mmu_map_io(a, 0x4000);
	if (!hc || (!m && !(m = dma_alloc(sizeof *m))))
		return NULL;

	w32(hc, GCTL, 0);
	if (!wait8(hc, GCTL, 1, 0))
		return NULL;
	snd_wait(1);
	w32(hc, GCTL, 1);
	if (!wait8(hc, GCTL, 1, 1))
		return NULL;
	snd_wait(2);                            /* the codecs report */
	UWORD there = r16(hc, STATESTS) & 0x7FFF;
	w32(hc, INTCTL, 0);
	w32(hc, DPLBASE, 0);

	w8(hc, CORBCTL, 0);
	w8(hc, RIRBCTL, 0);
	(void)wait8(hc, CORBCTL, 2, 0);
	(void)wait8(hc, RIRBCTL, 2, 0);
	corb_n = ring_size(CORBSIZE);
	rirb_n = ring_size(RIRBSIZE);
	w32(hc, CORBLBASE, (ULONG)(uintptr_t)m->corb);
	w32(hc, CORBLBASE + 4, 0);
	w32(hc, RIRBLBASE, (ULONG)(uintptr_t)m->rirb);
	w32(hc, RIRBLBASE + 4, 0);
	w16(hc, CORBWP, 0);
	w16(hc, CORBRP, 0x8000);                /* reset; some never show the bit */
	(void)wait8(hc, CORBRP + 1, 0x80, 0x80);
	w16(hc, CORBRP, 0);
	(void)wait8(hc, CORBRP + 1, 0x80, 0);
	w16(hc, RIRBWP, 0x8000);
	w16(hc, RINTCNT, 1);
	corb_wp = rirb_rp = 0;
	w8(hc, RIRBCTL, 3);                     /* run; it counts answers (no interrupt: INTCTL) */
	w8(hc, CORBCTL, 2);

	int outs = 0;
	for (cad = 0; cad < 15 && !outs; cad++)
		if (there >> cad & 1)
			outs = codec_start();
	if (!outs) {
		w8(hc, CORBCTL, 0);
		w8(hc, RIRBCTL, 0);
		return NULL;                    /* a graphics card's, for its monitor */
	}

	UWORD cap = r16(hc, GCAP);
	if (!(cap >> 12 & 15))
		return NULL;
	sd = hc + 0x80 + 0x20 * (cap >> 8 & 15);        /* the first output stream */
	w8(sd, SD_CTL, 0);
	w8(sd, SD_CTL, 1);
	(void)wait8(sd, SD_CTL, 1, 1);
	w8(sd, SD_CTL, 0);
	(void)wait8(sd, SD_CTL, 1, 0);
	for (ULONG i = 0; i < 4; i++) {
		m->bdl[i][0] = (ULONG)(uintptr_t)snd_ring + i * RING;
		m->bdl[i][1] = 0;
		m->bdl[i][2] = RING;            /* bytes: a quarter of the ring */
		m->bdl[i][3] = 0;
	}
	w32(sd, SD_BDPL, (ULONG)(uintptr_t)m->bdl);
	w32(sd, SD_BDPU, 0);
	w32(sd, SD_CBL, 4 * RING);
	w16(sd, SD_LVI, 3);
	w16(sd, SD_FMT, FORMAT);
	w8(sd, SD_CTL + 2, TAG << 4);
	w8(sd, SD_CTL, 2);
	return &card;
}
