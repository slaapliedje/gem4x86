/* Realtek gigabit: 8169, 8110, 8168, 8111 and their kin (8101 at 100 Mbit), on
 * most PCs from about 2005 on. No emulator has one: this is from the data
 * sheet alone, until somebody runs it. The PHY is left as the BIOS set it. */
#include <tos/kstring.h>
#include "net.h"

struct desc { volatile ULONG opts, vlan, lo, hi; };
#define NR 32u
#define NT 8u
#define OWN 0x80000000u
#define EOR 0x40000000u

static UWORD io;
static volatile UBYTE *r;
static struct desc *rx, *tx;
static UBYTE *rb, *tb;
static ULONG ri, ti;

static UBYTE r8(int o) { return io ? inb((UWORD)(io + o)) : r[o]; }
static ULONG r32(int o) { return io ? inl((UWORD)(io + o)) : nr(r, (ULONG)o); }
static void w8(int o, UBYTE v) { if (io) outb((UWORD)(io + o), v); else r[o] = v; }
static void w16(int o, UWORD v) { if (io) outw((UWORD)(io + o), v); else *(volatile UWORD *)(volatile void *)(r + o) = v; }
static void w32(int o, ULONG v) { if (io) outl((UWORD)(io + o), v); else nw(r, (ULONG)o, v); }

static bool r_send(const void *f, int len)
{
	struct desc *t = &tx[ti];
	if (t->opts & OWN)
		return false;
	int n = len < 60 ? 60 : len;
	memset(tb + ti * NF, 0, 60);
	memcpy(tb + ti * NF, f, (size_t)len);
	t->vlan = 0;
	fence();
	t->opts = OWN | (ti == NT - 1 ? EOR : 0) | 3u << 28 | (ULONG)n;         /* first and last piece */
	fence();
	w8(0x38, 0x40);
	ti = (ti + 1) % NT;
	return true;
}

static int r_recv(void *f, int max)
{
	struct desc *d = &rx[ri];
	ULONG o = d->opts;
	int len = 0;
	if (o & OWN)
		return 0;
	fence();
	if ((o & 3u << 28) == 3u << 28 && !(o & 1u << 21)) {
		len = (int)(o & 0x3FFF) - 4;
		if (len > max || len < 14)
			len = 0;
		memcpy(f, rb + ri * 2048, (size_t)len);
	}
	d->vlan = 0;
	fence();
	d->opts = OWN | (ri == NR - 1 ? EOR : 0) | 2048;
	ri = (ri + 1) % NR;
	return len ? len : -1;
}

static bool r_link(void) { return r8(0x6C) >> 1 & 1; }
static int r_speed(void)
{
	int s = r8(0x6C);
	return (s & 0x10 ? 1000 : s & 8 ? 100 : 10) | (s & 1 ? NET_FULL : 0);
}
static struct netcard card = { "Realtek gigabit", { 0 }, r_send, r_recv, r_link, 0, NULL, r_speed };

struct netcard *rtl8169_probe(const struct pcidev *d)
{
	bool isio = false;
	if (!(d->vendor == 0x10EC && (d->device == 0x8169 || d->device == 0x8167 || d->device == 0x8168 || d->device == 0x8161 ||
	                              d->device == 0x8136)) && !(d->vendor == 0x1186 && (d->device == 0x4300 || d->device == 0x4302)))
		return NULL;
	ULONG a = pci_bar(d, 0, &isio, NULL);
	io = isio ? (UWORD)a : 0;
	if (!a || (!isio && !(r = mmu_map_io(a, 256))))
		return NULL;
	UBYTE *m = dma_alloc(4096), *b = dma_alloc(NR * 2048 + NT * NF);
	if (!m || !b)
		return NULL;
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MEM | PCI_CMD_MASTER);
	w16(0x3C, 0);                           /* no interrupts */
	w8(0x37, 0x10);
	for (int i = 0; i < 2000 && (r8(0x37) & 0x10); i++)
		net_us(10);
	for (int i = 0; i < 6; i++)
		card.mac[i] = r8(i);
	rx = (struct desc *)(void *)m;
	tx = (struct desc *)(void *)(m + 1024);
	rb = b;
	tb = b + NR * 2048;
	for (ULONG i = 0; i < NR; i++) {
		rx[i].lo = (ULONG)(uintptr_t)(rb + i * 2048);
		rx[i].opts = OWN | (i == NR - 1 ? EOR : 0) | 2048;
	}
	for (ULONG i = 0; i < NT; i++) {
		tx[i].lo = (ULONG)(uintptr_t)(tb + i * NF);
		tx[i].opts = i == NT - 1 ? EOR : 0;
	}
	ri = ti = 0;
	fence();
	w8(0x50, 0xC0);                         /* the configuration registers open */
	w16(0xE0, 0x0020);                      /* C+ command: receive checksums; no VLAN, no 64-bit cycles */
	w16(0xE2, 0);
	w16(0xDA, 2048);                        /* the longest frame */
	w8(0xEC, 0x3B);
	w32(0x20, (ULONG)(uintptr_t)tx);
	w32(0x24, 0);
	w32(0xE4, (ULONG)(uintptr_t)rx);
	w32(0xE8, 0);
	w8(0x37, 0x0C);
	w32(0x40, 0x03000700);
	w32(0x44, (r32(0x44) & 0xFF7E1880u) | 0x0000E70A);      /* ours and broadcasts */
	w32(0x4C, 0);
	w8(0x50, 0);
	return &card;
}
