/* Intel gigabit: the 8254x cards (e1000) and the chips in PCs since about 2006
 * (8257x, 82583, and the ones in the ICH and PCH, e1000e). */
#include <tos/kstring.h>
#include "net.h"

#define CTRL   0x0000
#define STATUS 0x0008
#define EERD   0x0014
#define IMC    0x00D8
#define RCTL   0x0100
#define TCTL   0x0400
#define TIPG   0x0410
#define RDBAL  0x2800
#define TDBAL  0x3800
#define RAL    0x5400
#define MTA    0x5200

#define NR 32u
#define NT 8u
struct rd { ULONG lo, hi; UWORD len, sum; UBYTE status, err; UWORD special; };
struct td { ULONG lo, hi; ULONG cmd; ULONG status; };

static volatile UBYTE *r;
static volatile struct rd *rx;
static volatile struct td *tx;
static UBYTE *rb, *tb;
static ULONG ri, ti;

static bool e_link(void) { return nr(r, STATUS) >> 1 & 1; }
static int e_speed(void)
{
	ULONG s = nr(r, STATUS);
	return (s & 0x80 ? 1000 : s & 0x40 ? 100 : 10) | (s & 1 ? NET_FULL : 0);
}

static bool e_send(const void *f, int len)
{
	volatile struct td *t = &tx[ti];
	if (!(t->status & 1))
		return false;
	memcpy(tb + ti * NF, f, (size_t)len);
	t->status = 0;
	t->cmd = (ULONG)len | 0x0B000000u;              /* end of packet, checksum, report */
	fence();
	ti = (ti + 1) % NT;
	nw(r, TDBAL + 0x18, ti);
	return true;
}

static int e_recv(void *f, int max)
{
	volatile struct rd *d = &rx[ri];
	int len = 0;
	if (!(d->status & 1))
		return 0;
	fence();
	if ((d->status & 2) && !d->err && d->len <= max) {
		len = d->len;
		memcpy(f, rb + ri * 2048, (size_t)len);
	}
	d->status = 0;
	fence();
	nw(r, RDBAL + 0x18, ri);
	ri = (ri + 1) % NR;
	return len ? len : -1;
}

static struct netcard card = { "Intel gigabit", { 0 }, e_send, e_recv, e_link, 0, NULL, e_speed };

static bool in(UWORD v, const UWORD *t, unsigned n)
{
	for (unsigned i = 0; i < n; i += 2)
		if (v >= t[i] && v <= t[i + 1])
			return true;
	return false;
}

/* the ones in Intel's ICH and PCH chips, from about 2007 */
static bool inpch(UWORD v)
{
	static const UWORD t[] = { 0x0D4C, 0x0D55, 0x1049, 0x104D, 0x10BD, 0x10BF, 0x10C0, 0x10C4, 0x10CB, 0x10CE, 0x10DE, 0x10DF, 0x10E5, 0x10E5,
		0x10EA, 0x10EB, 0x10EF, 0x10F0, 0x10F5, 0x10F5, 0x1501, 0x1503, 0x1525, 0x1525, 0x153A, 0x153B, 0x1559, 0x155A,
		0x156F, 0x1570, 0x15A0, 0x15A3, 0x15B7, 0x15BE, 0x15D6, 0x15D8, 0x15DF, 0x15E3, 0x15F4, 0x15F5, 0x15F9, 0x15FC,
		0x1A1C, 0x1A1F, 0x294C, 0x294C };
	return in(v, t, sizeof t / sizeof *t);
}

static bool known(UWORD v)              /* not the 100 Mbit ones (e100.c), the I210 and 2.5 gigabit families, or 10 gigabit */
{
	static const UWORD t[] = { 0x1000, 0x1028, 0x105E, 0x1060, 0x1075, 0x108C, 0x1096, 0x10A5, 0x10B5, 0x10B5, 0x10B9, 0x10BC,
		0x10D3, 0x10D5, 0x10D9, 0x10DA, 0x10F6, 0x10F6, 0x150C, 0x150C };
	return inpch(v) || in(v, t, sizeof t / sizeof *t);
}

struct netcard *e1000_probe(const struct pcidev *d)
{
	bool io = false;
	if (d->vendor != 0x8086 || d->class >> 8 != 0x0200)
		return NULL;
	if (!known(d->device))
		return NULL;
	ULONG a = pci_bar(d, 0, &io, NULL);
	if (!a || io || !(r = mmu_map_io(a, 0x20000)))
		return NULL;
	pci_enable(d, PCI_CMD_MEM | PCI_CMD_MASTER);
	bool pch = nr(r, RAL) != 0;             /* the BIOS has given it its address: some have no EEPROM to read it from */
	ULONG al = nr(r, RAL), ah = nr(r, RAL + 4);

	nw(r, IMC, 0xFFFFFFFFu);
	nw(r, RCTL, 0);
	nw(r, TCTL, 8);
	net_wait(2);
	if (!inpch(d->device)) {                /* those share their PHY with the management engine: left as they are */
		nw(r, CTRL, nr(r, CTRL) | 1u << 26);
		net_wait(4);
	}
	nw(r, IMC, 0xFFFFFFFFu);
	if (nr(r, RAL)) {
		al = nr(r, RAL);
		ah = nr(r, RAL + 4);
	} else if (!pch)
		for (ULONG i = 0; i < 3; i++) {         /* the 82544 and older: from the EEPROM */
			nw(r, EERD, i << 8 | 1);
			for (int k = 0; k < 10000 && !(nr(r, EERD) & 0x10); k++)
				net_us(1);
			ULONG v = nr(r, EERD) >> 16;
			if (i == 0) al = v;
			if (i == 1) al |= v << 16;
			if (i == 2) ah = v;
		}
	if (!al)
		return NULL;
	memcpy(card.mac, &al, 4);
	memcpy(card.mac + 4, &ah, 2);
	nw(r, RAL, al);
	nw(r, RAL + 4, (ah & 0xFFFF) | 0x80000000u);
	for (ULONG i = 0; i < 128; i++)
		nw(r, MTA + 4 * i, 0);
	nw(r, CTRL, (nr(r, CTRL) | 1u << 6 | 1u << 5) & ~(1u << 31 | 1u << 3 | 1u << 7));       /* link up, by itself */

	UBYTE *m = dma_alloc(4096), *b = dma_alloc(NR * 2048 + NT * NF);
	if (!m || !b)
		return NULL;
	rx = (void *)m;
	tx = (void *)(m + 2048);
	rb = b;
	tb = b + NR * 2048;
	for (ULONG i = 0; i < NR; i++)
		rx[i].lo = (ULONG)(uintptr_t)(rb + i * 2048);
	for (ULONG i = 0; i < NT; i++) {
		tx[i].lo = (ULONG)(uintptr_t)(tb + i * NF);
		tx[i].status = 1;
	}
	ri = ti = 0;
	nw(r, RDBAL, (ULONG)(uintptr_t)rx);
	nw(r, RDBAL + 4, 0);
	nw(r, RDBAL + 8, NR * 16);
	nw(r, RDBAL + 0x10, 0);
	nw(r, TDBAL, (ULONG)(uintptr_t)tx);
	nw(r, TDBAL + 4, 0);
	nw(r, TDBAL + 8, NT * 16);
	nw(r, TDBAL + 0x10, 0);
	nw(r, TDBAL + 0x18, 0);
	nw(r, TIPG, 0x0060200A);
	nw(r, TCTL, 0x0004010A);
	nw(r, RCTL, 0x04008002);                /* on, broadcasts, 2 KB buffers, no checksum */
	nw(r, RDBAL + 0x18, NR - 1);
	return &card;
}
