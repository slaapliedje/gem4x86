/* AMD PCnet on PCI (79C970 to 79C973), in its 32-bit way. */
#include <tos/kstring.h>
#include "net.h"

struct desc { volatile ULONG buf, status, misc, res; };
#define NR 32u
#define NT 8u
static UWORD io;
static struct desc *rx, *tx;
static UBYTE *rb, *tb;
static ULONG ri, ti;

static void csr(ULONG i, ULONG v) { outl((UWORD)(io + 0x14), i); outl((UWORD)(io + 0x10), v); }
static ULONG rcsr(ULONG i) { outl((UWORD)(io + 0x14), i); return inl((UWORD)(io + 0x10)); }
static void bcr(ULONG i, ULONG v) { outl((UWORD)(io + 0x14), i); outl((UWORD)(io + 0x1C), v); }

static bool p_send(const void *f, int len)
{
	struct desc *t = &tx[ti];
	if (t->status & 0x80000000u)
		return false;
	memcpy(tb + ti * NF, f, (size_t)len);
	t->misc = 0;
	fence();
	t->status = 0x8300F000u | ((ULONG)-len & 0xFFF);
	fence();
	csr(0, 0x0008);                         /* look now */
	ti = (ti + 1) % NT;
	return true;
}

static int p_recv(void *f, int max)
{
	struct desc *d = &rx[ri];
	int len = 0;
	if (d->status & 0x80000000u)
		return 0;
	fence();
	if ((d->status >> 24 & 0x43) == 3)
		len = (int)(d->misc & 0xFFF) - 4;
	if (len > max || len < 0)
		len = 0;
	memcpy(f, rb + ri * NF, (size_t)len);
	d->misc = 0;
	fence();
	d->status = 0x8000F000u | ((ULONG)-NF & 0xFFF);
	ri = (ri + 1) % NR;
	return len ? len : -1;
}

static struct netcard card = { "AMD PCnet", { 0 }, p_send, p_recv, NULL, 0, NULL, NULL };

struct netcard *pcnet_probe(const struct pcidev *d)
{
	bool isio = false;
	if (d->vendor != 0x1022 || (d->device != 0x2000 && d->device != 0x2001))
		return NULL;
	io = (UWORD)pci_bar(d, 0, &isio, NULL);
	UBYTE *m = io && isio ? dma_alloc(4096) : NULL, *b = m ? dma_alloc((NR + NT) * NF) : NULL;
	if (!b)
		return NULL;
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
	(void)inl((UWORD)(io + 0x18));          /* reset, from either width */
	(void)inw((UWORD)(io + 0x14));
	net_wait(1);
	outl((UWORD)(io + 0x10), 0);            /* 32-bit accesses from here on */
	for (int i = 0; i < 6; i++)
		card.mac[i] = (UBYTE)(inl((UWORD)(io + (i & ~3))) >> (8 * (i & 3)));
	bcr(20, 2);                             /* 32-bit structures */
	bcr(2, 2);                              /* finds its connector itself */
	rx = (struct desc *)(void *)(m + 64);
	tx = rx + NR;
	rb = b;
	tb = b + NR * NF;
	for (ULONG i = 0; i < NR; i++) {
		rx[i].buf = (ULONG)(uintptr_t)(rb + i * NF);
		rx[i].status = 0x8000F000u | ((ULONG)-NF & 0xFFF);
	}
	for (ULONG i = 0; i < NT; i++)
		tx[i].buf = (ULONG)(uintptr_t)(tb + i * NF);
	ULONG *init = (ULONG *)(void *)m;
	init[0] = 5u << 20 | 3u << 28;          /* 32 and 8 descriptors */
	memcpy(init + 1, card.mac, 6);
	init[3] = init[4] = 0;
	init[5] = (ULONG)(uintptr_t)rx;
	init[6] = (ULONG)(uintptr_t)tx;
	ri = ti = 0;
	fence();
	csr(1, (ULONG)(uintptr_t)init & 0xFFFF);
	csr(2, (ULONG)(uintptr_t)init >> 16);
	csr(4, 0x0915);                         /* short frames are filled up */
	csr(0, 1);
	for (int i = 0; i < 10000 && !(rcsr(0) & 0x100); i++)
		net_us(1);
	csr(0, 0x0102);                         /* start, no interrupts */
	return &card;
}
