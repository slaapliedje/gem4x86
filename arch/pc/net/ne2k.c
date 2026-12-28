/* NE2000 and the many cards made like it: on ISA at the usual ports, and on
 * PCI (Realtek 8029 and others). The card's memory is reached by a port. */
#include <tos/kstring.h>
#include "net.h"

#define FIRST 0x40                      /* 256-byte pages: 6 to send, then the ring */
#define RX0   0x46
#define END   0x80
static UWORD io;
static UBYTE next;

static UBYTE in(int r) { return inb((UWORD)(io + r)); }
static void out(int r, int v) { outb((UWORD)(io + r), (UBYTE)v); }

static bool ready(void)                 /* the remote DMA is through */
{
	for (int i = 0; i < 20000; i++)
		if (in(7) & 0x40)
			return true;
	return false;
}

static void window(int cmd, int from, int len)
{
	out(0, 0x22);
	out(0x0A, len & 0xFF);
	out(0x0B, len >> 8);
	out(8, from & 0xFF);
	out(9, from >> 8);
	out(7, 0x40);
	out(0, cmd);
}

static void rd(int from, void *p, int len)
{
	UWORD *w = p;
	int n = (len + 1) & ~1;
	window(0x0A, from, n);
	for (; n; n -= 2)
		*w++ = inw((UWORD)(io + 0x10));
	(void)ready();
}

static bool n_send(const void *f, int len)
{
	const UWORD *w = f;
	int n = ((len < 60 ? 60 : len) + 1) & ~1;
	if (in(0) & 4)
		return false;
	window(0x12, FIRST << 8, n);
	for (int i = 0; i < n; i += 2)
		outw((UWORD)(io + 0x10), i < len ? *w++ : 0);
	(void)ready();
	out(4, FIRST);
	out(5, n & 0xFF);
	out(6, n >> 8);
	out(0, 0x26);
	return true;
}

static void start(void)
{
	out(0, 0x21);
	out(0x0E, 0x49);                        /* words, 8 bytes of FIFO */
	out(0x0A, 0);
	out(0x0B, 0);
	out(0x0C, 0x20);
	out(0x0D, 2);
	out(4, FIRST);
	out(1, RX0);
	out(2, END);
	out(3, RX0);
	out(7, 0xFF);
	out(0x0F, 0);
	out(0, 0x61);
	for (int i = 0; i < 6; i++)
		out(1 + i, 0);                  /* filled in below */
	for (int i = 0; i < 8; i++)
		out(8 + i, 0xFF);
	out(7, RX0 + 1);
	next = RX0 + 1;
	out(0, 0x22);
	out(0x0D, 0);
	out(0x0C, 0x04);                        /* ours and broadcasts */
}

static void address(const UBYTE *mac)
{
	out(0, 0x62);
	for (int i = 0; i < 6; i++)
		out(1 + i, mac[i]);
	out(0, 0x22);
}

static struct netcard card;
static int n_recv(void *f, int max)
{
	UBYTE h[4] __attribute__((aligned(2)));
	if (in(7) & 0x10) {                     /* overrun: begin again */
		start();
		address(card.mac);
		return -1;
	}
	out(0, 0x62);
	UBYTE cur = in(7);
	out(0, 0x22);
	if (cur == next)
		return 0;
	int at = next << 8, len;
	rd(at, h, 4);
	len = (h[2] | h[3] << 8) - 4;
	if (h[1] < RX0 || h[1] >= END || len < 14 || len > NF) {
		start();
		address(card.mac);
		return -1;
	}
	int first = (END << 8) - (at + 4), ok = len <= max && (h[0] & 1);
	if (ok) {
		if (first >= len)
			rd(at + 4, f, len);
		else {
			rd(at + 4, f, first);
			rd(RX0 << 8, (UBYTE *)f + first, len - first);
		}
	}
	next = h[1];
	out(3, next == RX0 ? END - 1 : next - 1);
	return ok ? len : -1;
}

static struct netcard card = { "NE2000", { 0 }, n_send, n_recv, NULL, 8, NULL, NULL };

struct netcard *ne2k_probe(const struct pcidev *d)
{
	static const struct { UWORD v, d; } ids[] = { { 0x10EC, 0x8029 }, { 0x1050, 0x0940 }, { 0x11F6, 0x1401 }, { 0x8E2E, 0x3000 },
	                                              { 0x4A14, 0x5000 }, { 0x1106, 0x0926 }, { 0x10BD, 0x0E34 }, { 0x1050, 0x5A5A } };
	static const UWORD ports[] = { 0x300, 0x280, 0x320, 0x340, 0x360 };
	UBYTE prom[32] __attribute__((aligned(2)));
	bool isio = false;
	unsigned i;
	if (d) {
		for (i = 0; i < sizeof ids / sizeof *ids && !(ids[i].v == d->vendor && ids[i].d == d->device); i++)
			;
		if (i == sizeof ids / sizeof *ids || !(io = (UWORD)pci_bar(d, 0, &isio, NULL)) || !isio)
			return NULL;
		pci_enable(d, PCI_CMD_IO);
	}
	for (i = 0; i < (d ? 1 : sizeof ports / sizeof *ports); i++) {
		if (!d) {
			io = ports[i];
			if (in(0) == 0xFF)
				continue;
			/* a chip like this one? page 1's registers can be told from page 0's */
			out(0, 0x61);
			UBYTE was = in(0x0D);
			out(0x0D, 0xFF);
			out(0, 0x21);
			(void)in(0x0D);
			if (in(0x0D)) {                 /* it clears a counter when it is read */
				out(0, 0x61);
				out(0x0D, was);
				continue;
			}
		}
		out(0x1F, in(0x1F));                    /* reset */
		net_wait(1);
		start();
		window(0x0A, 0, 32);
		for (int k = 0; k < 32; k += 2) {
			UWORD w = inw((UWORD)(io + 0x10));
			prom[k] = (UBYTE)w;
			prom[k + 1] = (UBYTE)(w >> 8);
		}
		(void)ready();
		if (!d && !((prom[28] == 0x57 && prom[30] == 0x57) || (prom[14] == 0x57 && prom[15] == 0x57)))
			continue;
		bool twice = prom[0] == prom[1] && prom[2] == prom[3] && prom[4] == prom[5];
		for (int k = 0; k < 6; k++)
			card.mac[k] = prom[twice ? 2 * k : k];
		address(card.mac);
		return &card;
	}
	return NULL;
}
