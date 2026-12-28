/* Realtek 8139: the cheap 100 Mbit card of the years around 2000. */
#include <tos/kstring.h>
#include "net.h"

#define RB 32768u
static UWORD io;
static UBYTE *rb, *tb;                  /* received frames in a ring of 32 KB (and some behind it) */
static ULONG at;
static int ti;

static bool r_send(const void *f, int len)
{
	UWORD st = (UWORD)(io + 0x10 + 4 * ti);
	if (!(inl(st) & 1u << 13))
		return false;                   /* still going out */
	memcpy(tb + ti * NF, f, (size_t)len);
	outl((UWORD)(io + 0x20 + 4 * ti), (ULONG)(uintptr_t)(tb + ti * NF));
	fence();
	outl(st, (ULONG)(len < 60 ? 60 : len));
	ti = (ti + 1) & 3;
	return true;
}

static void r_start(void)
{
	outb((UWORD)(io + 0x37), 0x0C);
	outl((UWORD)(io + 0x30), (ULONG)(uintptr_t)rb);
	outl((UWORD)(io + 0x44), 0x0000F78A);   /* ours and broadcasts; ring of 32 KB, frames may run over its end */
	outl((UWORD)(io + 0x40), 0x03000700);
	at = 0;
}

static int r_recv(void *f, int max)
{
	if (inb((UWORD)(io + 0x37)) & 1)
		return 0;
	const volatile UWORD *h = (const volatile UWORD *)(const volatile void *)(rb + at);
	UWORD st = h[0], len = h[1];
	if (!(st & 1) || len < 8 || len > 1600) {               /* it has lost its way: start again */
		outb((UWORD)(io + 0x37), 0);
		r_start();
		return -1;
	}
	int n = len - 4;
	if (n <= max)
		memcpy(f, rb + at + 4, (size_t)n);
	at = (at + len + 4u + 3u) & ~3u;
	at %= RB;
	outw((UWORD)(io + 0x38), (UWORD)(at - 16));
	return n <= max ? n : -1;
}

static bool r_link(void) { return !(inb((UWORD)(io + 0x58)) & 4); }
static int r_speed(void)
{
	return (inb((UWORD)(io + 0x58)) & 8 ? 10 : 100) | (inw((UWORD)(io + 0x62)) & 0x100 ? NET_FULL : 0);
}
static struct netcard card = { "Realtek 8139", { 0 }, r_send, r_recv, r_link, 20, NULL, r_speed };

struct netcard *rtl8139_probe(const struct pcidev *d)
{
	bool isio = false;
	if (!(d->vendor == 0x10EC && (d->device == 0x8139 || d->device == 0x8138)) && !(d->vendor == 0x1186 && d->device == 0x1300) &&
	    !(d->vendor == 0x1113 && d->device == 0x1211))
		return NULL;
	io = (UWORD)pci_bar(d, 0, &isio, NULL);
	if (!io || !isio || !(rb = dma_alloc(RB + 16 + NF + 512)) || !(tb = dma_alloc(4 * NF)))
		return NULL;
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
	outb((UWORD)(io + 0x52), 0);            /* awake */
	outb((UWORD)(io + 0x37), 0x10);         /* reset */
	for (int i = 0; i < 1000 && (inb((UWORD)(io + 0x37)) & 0x10); i++)
		net_us(10);
	for (int i = 0; i < 6; i++)
		card.mac[i] = inb((UWORD)(io + i));
	outw((UWORD)(io + 0x3C), 0);
	r_start();
	return &card;
}
