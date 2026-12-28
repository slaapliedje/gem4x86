/* 3Com EtherLink III and XL. All have the same registers, eight windows of
 * them: the 3C509 on ISA and the first PCI ones (3C590, 3C595) pass frames
 * through a port, the later ones (3C900, 3C905, 3C905B, 3C905C, 3C980 and
 * those on mainboards, 3C920) fetch and store them themselves. */
#include <tos/kstring.h>
#include "net.h"

/* commands, to register 0x0E */
#define TOTAL_RESET  (0 << 11)
#define WINDOW       (1 << 11)
#define START_COAX   (2 << 11)
#define RX_DISABLE   (3 << 11)
#define RX_ENABLE    (4 << 11)
#define RX_RESET     (5 << 11)
#define UP_STALL     (6 << 11)
#define UP_GO        ((6 << 11) | 1)
#define RX_DISCARD   (8 << 11)
#define TX_ENABLE    (9 << 11)
#define TX_RESET     (11 << 11)
#define ACK_INTR     (13 << 11)
#define SET_INTR     (14 << 11)
#define SET_STATUS   (15 << 11)
#define RX_FILTER    (16 << 11)
#define TX_START     (19 << 11)
#define STATS_OFF    (22 << 11)

#define COAX  3                         /* connectors, as InternalConfig numbers them */
#define TX100 4
#define FX100 5
#define MII   6
#define AUTO  8

struct updesc { volatile ULONG next, status, buf, len; };
struct dndesc { volatile ULONG next, status, buf, len; };
#define NR 32u

static UWORD io, fifo;                  /* fifo: 0 on ISA, 0x10 on PCI, where window 1's registers are */
static int phy = -1, conn;
static struct updesc *up;
static struct dndesc *dn;
static UBYTE *rb, *tb;
static ULONG ri;

static UBYTE r8(int r) { return inb((UWORD)(io + r)); }
static UWORD r16(int r) { return inw((UWORD)(io + r)); }
static ULONG r32(int r) { return inl((UWORD)(io + r)); }
static void w8(int r, int v) { outb((UWORD)(io + r), (UBYTE)v); }
static void w16(int r, int v) { outw((UWORD)(io + r), (UWORD)v); }
static void w32(int r, ULONG v) { outl((UWORD)(io + r), v); }

static void cmd(int c)                  /* and wait until it is done */
{
	w16(0x0E, c);
	for (int i = 0; i < 20000 && (r16(0x0E) & 0x1000); i++)
		net_us(1);
}
static void window(int n) { w16(0x0E, WINDOW | n); }

/* The sender stops after an error until it is told to go on. */
static void tx_errors(int reg)
{
	for (int i = 0; i < 32; i++) {
		UBYTE st = r8(reg);
		if (!(st & 0x80))
			return;
		if (st & 0x30)                  /* underrun, jabber */
			cmd(TX_RESET);
		if (st & 0x3C)
			w16(0x0E, TX_ENABLE);
		w8(reg, 0);
	}
}

/* ---- through the port ---------------------------------------------------------------- */

static bool f_send(const void *f, int len)
{
	const ULONG *p = f;
	int n = len < 60 ? 60 : len;
	tx_errors(fifo + 0x0B);
	if (r16(fifo + 0x0C) < n + 8)
		return false;
	w32(fifo, (ULONG)n);
	for (int i = 0; i < n; i += 4)
		w32(fifo, i < len ? *p++ : 0);
	return true;
}

static int f_recv(void *f, int max)
{
	UWORD st = r16(fifo + 0x08);
	int len = st & 0x7FF, ok = !(st & 0x4000) && len >= 14 && len <= max - 3;
	ULONG *p = f;
	if (st & 0x8000)                        /* none, or not all of it yet */
		return 0;
	if (!len && !(st & 0x4000))
		return 0;
	for (int i = 0; ok && i < len; i += 4)
		*p++ = r32(fifo);
	cmd(RX_DISCARD);
	return ok ? len : -1;
}

/* ---- by itself ----------------------------------------------------------------------- */

static bool x_send(const void *f, int len)
{
	int n = len < 60 ? 60 : len;
	tx_errors(0x1B);
	if (r32(0x24))                          /* the last one isn't in the card yet */
		return false;
	memcpy(tb, f, (size_t)len);
	if (n > len)
		memset(tb + len, 0, (size_t)(n - len));
	dn->next = 0;
	dn->status = (ULONG)n;
	dn->buf = (ULONG)(uintptr_t)tb;
	dn->len = (ULONG)n | 0x80000000u;
	fence();
	w32(0x24, (ULONG)(uintptr_t)dn);
	return true;
}

static int x_recv(void *f, int max)
{
	struct updesc *d = &up[ri];
	ULONG st = d->status;
	if (!(st & 0x8000)) {
		w16(0x0E, UP_GO);               /* it stops when all are full */
		return 0;
	}
	fence();
	int len = (int)(st & 0x1FFF), ok = !(st & 0x4000) && len >= 14 && len <= max;
	if (ok)
		memcpy(f, rb + ri * NF, (size_t)len);
	d->status = 0;
	fence();
	ri = (ri + 1) % NR;
	return ok ? len : -1;
}

/* ---- the PHY of the 100 Mbit ones, bit by bit in window 4 ----------------------------- */

static int mbit(int v)                  /* a clock; v: 0, 1, or -1 to read */
{
	int d = v < 0 ? 0 : 4 | (v ? 2 : 0);
	w16(8, d);
	net_us(1);
	int r = r16(8) & 2;
	w16(8, d | 1);
	net_us(1);
	return r != 0;
}

static int mii(int p, int reg)
{
	ULONG c = 0x6u << 10 | (ULONG)p << 5 | (ULONG)reg;
	int v = 0;
	window(4);
	for (int i = 0; i < 32; i++)
		mbit(1);
	for (int i = 13; i >= 0; i--)
		mbit((int)(c >> i & 1));
	mbit(-1);
	int none = mbit(-1);                    /* a PHY pulls it down */
	for (int i = 0; i < 16; i++)
		v = v << 1 | mbit(-1);
	mbit(-1);
	return none ? -1 : v;
}

static bool e_link(void)
{
	int v;
	if (conn == COAX || conn == 1)
		return true;                    /* can't tell */
	if (phy >= 0) {
		(void)mii(phy, 1);
		v = mii(phy, 1);
		v = v >= 0 && (v & 4);
	} else {
		window(4);
		v = r16(0x0A) & 0x0800;
	}
	window(1);
	return v != 0;
}

static int e_speed(void)                /* what both ends can do; without a transceiver of that kind nobody knows */
{
	int a = phy >= 0 && conn != COAX && conn != 1 ? mii(phy, 4) & mii(phy, 5) : 0;
	window(1);
	return a <= 0 ? 0 : a & 0x100 ? 100 | NET_FULL : a & 0x80 ? 100 : a & 0x40 ? 10 | NET_FULL : a & 0x20 ? 10 : 0;
}
static struct netcard card = { "3Com", { 0 }, NULL, NULL, e_link, 0, NULL, e_speed };

static UWORD eeprom(int i)              /* window 0 */
{
	w16(0x0A, 0x80 | i);
	for (int k = 0; k < 500 && (r16(0x0A) & 0x8000); k++)
		net_us(1);
	return r16(0x0C);
}

static bool address(int first)
{
	int all = 0xFF, any = 0;
	for (int i = 0; i < 3; i++) {
		UWORD w = eeprom(first + i);
		card.mac[2 * i] = (UBYTE)(w >> 8);
		card.mac[2 * i + 1] = (UBYTE)w;
	}
	for (int i = 0; i < 6; i++)
		all &= card.mac[i], any |= card.mac[i];
	return any && all != 0xFF && !(card.mac[0] & 1);
}

static void plug(int c)                 /* use this connector */
{
	conn = c;
	if (fifo) {
		window(3);
		w32(0, (r32(0) & ~0x01F00000u) | (ULONG)c << 20);
	}
	if (c == AUTO)
		return;                         /* it looks after itself */
	window(4);
	w16(0x0A, c == 0 ? 0xC0 : c == TX100 || c == FX100 ? 0x80 : 0);         /* link pulses, jabber guard */
	cmd(c == COAX ? START_COAX : 23 << 11);
	net_us(1000);
}

static void start(void)
{
	window(2);
	for (int i = 0; i < 6; i++)
		w8(i, card.mac[i]);
	if (fifo)
		for (int i = 6; i < 12; i += 2)
			w16(i, 0);
	cmd(RX_RESET | 4);                      /* the PHY goes on */
	cmd(TX_RESET);
	cmd(STATS_OFF);
	w16(0x0E, SET_INTR);                    /* no interrupts */
	w16(0x0E, SET_STATUS | 0xFF);
	w16(0x0E, ACK_INTR | 0xFF);
	window(1);
	w16(0x0E, RX_FILTER | 5);               /* ours and broadcasts */
}

struct netcard *el3_probe(const struct pcidev *d)
{
	static const UWORD ids[] = { 0x5900, 0x5950, 0x5951, 0x5952,                            /* these through the port */
	        0x9000, 0x9001, 0x9004, 0x9005, 0x9006, 0x900A, 0x9050, 0x9051, 0x9055, 0x9056, 0x9058, 0x905A,
	        0x9200, 0x9201, 0x9202, 0x9210, 0x7646, 0x9800, 0x9805 };
	unsigned i;
	bool isio = false;
	if (d->vendor != 0x10B7)
		return NULL;
	for (i = 0; i < sizeof ids / sizeof *ids && ids[i] != d->device; i++)
		;
	if (i == sizeof ids / sizeof *ids || !(io = (UWORD)pci_bar(d, 0, &isio, NULL)) || !isio)
		return NULL;
	bool dma = i >= 4;
	for (int c = pci_read16(d, 6) & 0x10 ? pci_read8(d, 0x34) & 0xFC : 0, k = 0; c && k < 16; c = pci_read8(d, c + 1) & 0xFC, k++)
		if (pci_read8(d, c) == 1 && (pci_read16(d, c + 4) & 3)) {               /* asleep: wake it, it forgets its addresses */
			ULONG was[16];
			for (int r = 1; r < 16; r++)
				was[r] = pci_read32(d, 4 * r);
			pci_write16(d, c + 4, 0);
			net_wait(4);
			for (int r = 1; r < 16; r++)
				pci_write32(d, 4 * r, was[r]);
		}
	pci_enable(d, dma ? PCI_CMD_IO | PCI_CMD_MASTER : PCI_CMD_IO);
	fifo = 0x10;
	cmd(TOTAL_RESET | 0x14);                /* but not the PHY, which may have settled with the other end */
	net_wait(2);                            /* it reads its EEPROM */
	window(0);
	if (!address(10) && !address(0))
		return NULL;
	window(3);
	ULONG cfg = r32(0);
	int c = (int)(cfg >> 20 & 15), media = r16(8);
	if (i >= 12 && (cfg >> 24 & 1))
		c = AUTO;                       /* the 905B and later negotiate */
	if ((c == 0 || c == TX100) && (cfg >> 24 & 1) && (media & 2)) {          /* no PHY and free to choose: 100, or else 10 */
		plug(TX100);
		net_wait(100);
		if (!e_link())
			plug(0);
	} else
		plug(c);
	if (c == MII || c == AUTO || c == 9) {
		for (int k = 0; k < 32 && phy < 0; k++) {
			int p = (k + 24) & 31, v = mii(p, 1);     /* its own is number 24 */
			if (v > 0 && v != 0xFFFF)
				phy = p;
		}
		for (int k = 0; k < 500 && phy >= 0 && !(mii(phy, 1) & 0x20); k++)       /* until both ends agree, 2.5 s */
			net_wait(1);
		int a = phy >= 0 ? mii(phy, 4) & mii(phy, 5) : 0;
		window(3);
		w16(6, (r16(6) & ~0x20) | ((a & 0x100) || (a & 0xC0) == 0x40 ? 0x20 : 0));       /* both ways at once */
	}
	start();
	card.name = dma ? (d->device < 0x9050 || d->device == 0x900A ? "3Com EtherLink XL" : "3Com Fast EtherLink XL") : "3Com EtherLink III PCI";
	card.send = dma ? x_send : f_send;
	card.recv = dma ? x_recv : f_recv;
	card.room = dma ? 0 : 3;
	if (dma) {
		UBYTE *m = dma_alloc(4096);
		rb = m ? dma_alloc(NR * NF) : NULL;
		tb = rb ? dma_alloc(4096) : NULL;
		if (!tb)
			return NULL;
		up = (struct updesc *)(void *)m;
		dn = (struct dndesc *)(void *)(m + 1024);
		for (ULONG k = 0; k < NR; k++) {
			up[k].next = (ULONG)(uintptr_t)&up[(k + 1) % NR];
			up[k].status = 0;
			up[k].buf = (ULONG)(uintptr_t)(rb + k * NF);
			up[k].len = NF | 0x80000000u;
		}
		ri = 0;
		cmd(UP_STALL);
		w32(0x38, (ULONG)(uintptr_t)up);
		w16(0x0E, UP_GO);
		w32(0x24, 0);
		w32(0x20, 0x20);
		w16(0x0E, (17 << 11) | (1536 >> 2));    /* no early receiving */
		if (d->device == 0x9000 || d->device == 0x9001 || d->device == 0x9050 || d->device == 0x9051)
			w8(0x2F, NF >> 8);      /* room for a frame before it fetches one */
	} else
		w16(0x0E, TX_START | (1536 >> 2));      /* send when it is all there */
	w16(0x0E, RX_ENABLE);
	w16(0x0E, TX_ENABLE);
	return &card;
}

/* ---- the 3C509 on ISA: it listens at port 0x110 for a pattern, then tells its settings ---- */

#define ID 0x110

struct netcard *el3_isa(void)
{
	static const UBYTE conns[4] = { 0, 1, 0, COAX };
	int lrs = 0xFF, w[2] = { 0, 0 };
	outb(ID, 0);
	outb(ID, 0);
	for (int i = 0; i < 255; i++) {
		outb(ID, (UBYTE)lrs);
		lrs <<= 1;
		if (lrs & 0x100)
			lrs ^= 0x1CF;
	}
	outb(ID, 0xD0);                         /* all without a number */
	for (int k = 0; k < 2; k++) {
		outb(ID, (UBYTE)(0x80 | (7 + k)));      /* the maker, then the address settings */
		net_us(400);
		for (int i = 0; i < 16; i++)
			w[k] = w[k] << 1 | (inb(ID) & 1);
	}
	if (w[0] != 0x6D50 || (w[1] & 0x1F) == 0x1F)
		return NULL;
	io = (UWORD)(0x200 + ((w[1] & 0x1F) << 4));
	outb(ID, 0xD1);                         /* a number, and on at its address */
	outb(ID, (UBYTE)(0xE0 | (w[1] & 0x1F)));
	fifo = 0;
	window(0);
	if (r16(0) != 0x6D50)
		return NULL;
	w16(4, 1);                              /* the adapter on */
	if (!address(0))
		return NULL;
	plug(conns[w[1] >> 14 & 3]);
	start();
	card.name = "3Com EtherLink III";
	card.send = f_send;
	card.recv = f_recv;
	card.room = 3;
	w16(0x0E, TX_START | (1536 >> 2));
	w16(0x0E, RX_ENABLE);
	w16(0x0E, TX_ENABLE);
	return &card;
}
