/* The Ethernet in Nvidia's MCP79 chipset (GeForce 9400M), as in the MacBooks of 2008 to 2010.
 * No emulator has it and Nvidia published nothing: the registers are as Linux's forcedeth
 * names them. Polled like the others; the link's speed is looked after from r_recv. */
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "net.h"

struct desc { volatile ULONG hi, lo, vlan, flags; };
#define NR 32u
#define NT 64u                          /* Linux never has fewer; */
#define NB 16u                          /* they share this many buffers */
#define RXLEN 1564u

enum {
	IrqStatus = 0x000, IrqMask = 0x004, Setup6 = 0x008, Polling = 0x00C, MacReset = 0x034, Misc1 = 0x080, TxControl = 0x084,
	TxStatus = 0x088, Filter = 0x08C, Offload = 0x090, RxControl = 0x094, RxStatus = 0x098, SlotTime = 0x09C, TxDeferral = 0x0A0,
	RxDeferral = 0x0A4, MacA = 0x0A8, MacB = 0x0AC, McastA = 0x0B0, McastB = 0x0B4, McastMaskA = 0x0B8, McastMaskB = 0x0BC,
	PhyIf = 0x0C0, BackOff = 0x0C4, TxRing = 0x100, RxRing = 0x104, RingSizes = 0x108, TxPoll = 0x10C, LinkSpeed = 0x110,
	Setup5 = 0x130, TxWater = 0x13C, TxRx = 0x144, TxRingHi = 0x148, RxRingHi = 0x14C, TxPause = 0x170, MiiStatus = 0x180,
	MiiMask = 0x184, Adapter = 0x188, MiiSpeed = 0x18C, MiiControl = 0x190, MiiData = 0x194, WakeUp = 0x200, Power = 0x26C,
	Vlan = 0x300, Power2 = 0x600
};
#define TXRX 0xC02600u                  /* the long descriptors, and checksums looked at */
#define S10 (0x10000u | 1000)
#define S100 (0x10000u | 100)
#define S1000 (0x10000u | 50)

static volatile UBYTE *r;
static struct desc *rx, *tx;
static UBYTE *rb, *tb;
static ULONG ri, ti, hole, speed, looked;
static bool full, up, slow;             /* slow: gigabit is not offered */
static ULONG sent;                      /* when the last frame was given to it */
static ULONG lost;                      /* when the link went, or the last attempt began */
static int phy;

static ULONG g(ULONG o) { return nr(r, o); }
static void p(ULONG o, ULONG v) { nw(r, o, v); }
static void push(void) { (void)g(IrqStatus); }

static bool until(ULONG o, ULONG mask, ULONG want, int tries, int us)
{
	for (; tries > 0; tries--) {
		if ((g(o) & mask) == want)
			return true;
		net_us(us);
	}
	return false;
}

/* a register of the PHY, the chip at the cable; -1: no answer */
static int mii(int at, int reg, int value)
{
	p(MiiStatus, 7);
	if (g(MiiControl) & 0x8000) {
		p(MiiControl, 0x8000);
		net_us(50);
	}
	if (value >= 0)
		p(MiiData, (ULONG)value);
	p(MiiControl, (ULONG)(at << 5 | reg) | (value >= 0 ? 0x400u : 0));
	if (!until(MiiControl, 0x8000, 0, 1000, 10))
		return -1;
	if (value >= 0)
		return 0;
	return g(MiiStatus) & 1 ? -1 : (int)(g(MiiData) & 0xFFFF);
}

static void ms(int n) { while (n-- > 0) net_us(1000); }

static void stop(void)
{
	p(RxControl, g(RxControl) & ~1u);
	until(RxStatus, 1, 0, 2000, 10);
	p(TxControl, g(TxControl) & ~1u);
	until(TxStatus, 1, 0, 2000, 10);
	net_us(100);
	p(LinkSpeed, 0);
	p(TxPoll, g(TxPoll) & 0x8000);
}

static void give(ULONG i)               /* the chip writes over the address too */
{
	rx[i].hi = 0;
	rx[i].lo = (ULONG)(uintptr_t)(rb + i * 2048);
	rx[i].vlan = 0;
	fence();
	rx[i].flags = 1u << 31 | RXLEN;
}

/* The chip from nothing to ready, but for the starts of the two halves (link() does that): with
 * empty rings, as after every loss of the link. A frame given to it without one hangs in the
 * transmitter for good. */
static void engine(void)
{
	ULONG ma, mb, v;
	stop();
	p(TxRx, TXRX | 0x14);                   /* reset; it forgets three registers */
	push();
	ma = g(MacA);
	mb = g(MacB);
	v = g(TxPoll);
	p(MacReset, 0xF3);
	push();
	net_us(64);
	p(MacReset, 0);
	push();
	net_us(64);
	p(MacA, ma);
	p(MacB, mb);
	p(TxPoll, v);
	p(TxRx, TXRX | 4);
	push();
	p(McastA, 1);
	p(McastB, 0);
	p(McastMaskA, 0xFFFFFFFFu);
	p(McastMaskB, 0xFFFF);
	p(Filter, 0);
	p(TxControl, 0);
	p(RxControl, 0);
	p(Adapter, 0);
	p(TxPause, 0x0FFF0080);
	ri = ti = 0;
	hole = NR - 1;
	for (ULONG i = 0; i < NT; i++)
		tx[i].flags = 0;
	rx[NR - 1].flags = 0;
	for (ULONG i = 0; i < NR - 1; i++)
		give(i);
	p(LinkSpeed, 0);
	p(TxPoll, g(TxPoll) & 0x8000);
	p(TxRx, TXRX | 0x14);
	push();
	net_us(4);
	p(TxRx, TXRX | 4);
	push();
	p(Setup6, 0);
	p(RxRing, (ULONG)(uintptr_t)rx);
	p(RxRingHi, 0);
	p(TxRing, (ULONG)(uintptr_t)tx);
	p(TxRingHi, 0);
	p(RingSizes, (NR - 1) << 16 | (NT - 1));
	speed = S10;
	full = false;
	p(LinkSpeed, speed);
	p(TxWater, 0x1E08000);
	p(TxRx, TXRX);
	p(Vlan, 0);
	push();
	p(TxRx, TXRX | 2);
	if (!until(Setup5, 1u << 31, 1u << 31, 10000, 5))
		kprintf("net: Nvidia MCP79: not ready (%08lx)\n", g(Setup5));
	p(MiiMask, 0);
	p(IrqStatus, 0x83FF);
	p(MiiStatus, 15);
	p(Misc1, 0x3B0F3E);
	p(TxStatus, g(TxStatus));
	p(Filter, 0x7F0000);
	p(Offload, RXLEN);
	p(RxStatus, g(RxStatus));
	p(SlotTime, 0x7F00);
	p(BackOff, 0x70000000u | (ma >> 8 & 0x3FF) | 8);        /* only used on half duplex */
	p(TxDeferral, 0x15050F);
	p(RxDeferral, 0x16);
	p(Polling, 65535);
	p(Setup6, 3);
	p(Adapter, (ULONG)phy << 24 | 0x140000);
	p(MiiSpeed, 0x105);
	v = g(Power);
	if (!(v & 0x8000))
		p(Power, v | 0x8000);
	push();
	net_us(10);
	p(Power, g(Power) | 0x100);
	p(IrqMask, 0);
	p(MiiStatus, 15);
	p(IrqStatus, 0x83FF);
	p(Filter, 0x7F0020);                    /* ours, and broadcasts */
	push();
}

/* what the two ends have agreed on, into the chip */
static void link(void)
{
	ULONG s = S10, v;
	bool f = false, on = false;
	(void)mii(phy, 1, -1);                  /* the link bit remembers a loss: the second reading counts */
	int st = mii(phy, 1, -1);
	if (st >= 0 && (st & 0x24) == 0x24) {
		int a = mii(phy, 4, -1) & mii(phy, 5, -1);
		on = true;
		if ((mii(phy, 9, -1) & 0x200) && (mii(phy, 10, -1) & 0x800)) {
			s = S1000;
			f = true;
		} else if (a & 0x100) {
			s = S100;
			f = true;
		} else if (a & 0x80)
			s = S100;
		else if (a & 0x40)
			f = true;
	}
	if (on)
		lost = 0;
	else if (!lost)
		lost = sv.hz_200 | 1;
	else if (sv.hz_200 - lost > 900) {      /* gigabit needs all eight wires of the cable, 100 Mbit four: by turns */
		slow = !slow;
		lost = sv.hz_200 | 1;
		mii(phy, 9, slow ? 0 : 0x200);
		mii(phy, 0, 0x1200);
	}
	if (!on && up && speed == S1000 && !slow) {      /* gigabit did not last */
		slow = true;
		mii(phy, 9, 0);
		mii(phy, 0, 0x1200);
	}
	bool fresh = on && !up;
	if (fresh && slow)
		kprintf("net: 100 Mbit: the cable does not do gigabit\n");
	up = on;
	if (on && tx[(ti + NT - 1) % NT].flags >> 31 && sv.hz_200 - sent > 400)
		fresh = true;                   /* what was sent two seconds ago is still there */
	if (s == speed && f == full && !fresh)
		return;
	stop();
	if (fresh)
		engine();
	speed = s;
	full = f;
	p(SlotTime, (g(SlotTime) & ~0x3FF00u) | (s == S1000 ? 0x3FF00 : 0x7F00));
	v = (g(PhyIf) & ~0x103u) | (f ? 0 : 0x100) | (s == S100 ? 1 : s == S1000 ? 2 : 0);
	p(PhyIf, v);
	p(TxDeferral, !(v & 0x10000000) ? 0x15050F : s == S1000 ? 0x14050F : 0x16070F);
	p(TxWater, s == S1000 ? 0xFE08000 : 0x1E08000);
	p(Misc1, 0x3B0F3C | (f ? 0 : 2));
	push();
	p(LinkSpeed, s);
	push();
	p(TxControl, g(TxControl) | 1);
	p(RxControl, g(RxControl) | 1);
	push();
}

static bool r_send(const void *f, int len)
{
	struct desc *t = &tx[ti];
	if (!up)
		return true;                    /* gone, as on a cable that isn't there */
	if ((t->flags | tx[(ti + NT - NB) % NT].flags) & 1u << 31)
		return false;
	int n = len < 60 ? 60 : len;
	memset(tb + ti % NB * NF, 0, 60);
	memcpy(tb + ti % NB * NF, f, (size_t)len);
	t->hi = 0;
	t->lo = (ULONG)(uintptr_t)(tb + ti % NB * NF);
	t->vlan = 0;
	fence();
	t->flags = 1u << 31 | 1u << 29 | (ULONG)(n - 1);
	fence();
	p(TxRx, TXRX | 1);
	sent = sv.hz_200;
	ti = (ti + 1) % NT;
	return true;
}

static int r_recv(void *f, int max)
{
	ULONG o = rx[ri].flags;
	int len = 0;
	if (ri == hole || (o & 1u << 31)) {
		if (sv.hz_200 - looked >= (up ? 200u : 50u)) {
			looked = sv.hz_200;
			link();
		}
		return 0;
	}
	fence();
	if ((o & 1u << 29) && !(o & 1u << 30)) {
		len = (int)(o & 0x3FFF);
		if (len > max || len < 14)
			len = 0;
		memcpy(f, rb + ri * 2048, (size_t)len);
	}
	give(hole);                             /* one is always kept back */
	hole = ri;
	ri = (ri + 1) % NR;
	return len ? len : -1;
}

static bool r_link(void) { return up; }
static void r_tell(void)
{
	kprintf("net: phy %04x %04x %04x %04x %04x, speed %lx%s, tx %lx/%lx rx %lx/%lx irq %lx\n", mii(phy, 0, -1) & 0xFFFF, mii(phy, 1, -1) & 0xFFFF,
	        mii(phy, 5, -1) & 0xFFFF, mii(phy, 9, -1) & 0xFFFF, mii(phy, 10, -1) & 0xFFFF, speed, full ? " full" : " half",
	        g(TxControl), g(TxStatus), g(RxControl), g(RxStatus), g(IrqStatus));
	kprintf("net: filter %lx, if %lx, ctl %lx, sent %lu: %08lx, rx %lu/%lu: %08lx %08lx\n", g(Filter), g(PhyIf), g(TxRx), ti,
	        tx[(ti + NT - 1) % NT].flags, ri, hole, rx[ri].flags, rx[ri].lo);
}

static struct netcard card = { "Nvidia MCP79", { 0 }, r_send, r_recv, r_link, 0, r_tell, NULL };

static bool phy_start(void)
{
	int a = 0, b = 0, i;
	for (i = 1; i <= 32; i++) {
		phy = i & 31;
		a = mii(phy, 2, -1);
		b = mii(phy, 3, -1);
		if (a >= 0 && a != 0xFFFF && b >= 0 && b != 0xFFFF && (a || b))
			break;
	}
	if (i > 32) {
		kprintf("net: Nvidia MCP79: no PHY answers\n");
		return false;
	}
	bool realtek = ((a == 0x001C && (b & 0xFC00) == 0xC800) || (!a && (b & 0xFC00) == 0x8000)) && (b & 0x3F0) == 0x110;
	bool c8211 = realtek && (mii(phy, 0x17, -1) & 1);
	kprintf("net: PHY %d is %04x:%04x%s\n", phy, a, b, c8211 ? " (Realtek 8211C)" : realtek ? " (Realtek 8211B)" : "");
	if (c8211) {                            /* a reset by its pin, and what Linux sets after it */
		ULONG v = g(Power2);
		p(Power2, v | 4);
		push();
		ms(25);
		p(Power2, v & ~4u);
		push();
		ms(25);
		mii(phy, 0x11, (mii(phy, 0x11, -1) & 0xFFFF) | 8);
		mii(phy, 0x1F, 5);
		mii(phy, 1, (mii(phy, 1, -1) & 0xFFFF) | 0x200);
		mii(phy, 0x1F, 0);
	} else {
		mii(phy, 0, 0x9000);            /* a reset by its register */
		for (i = 0; i < 100 && (mii(phy, 0, -1) & 0x8000); i++)
			ms(10);
		if (realtek) {
			static const UWORD set[][2] = { { 0x1F, 0 }, { 0x19, 0x8E00 }, { 0x1F, 1 }, { 0x13, 0xAD17 },
				{ 0x14, 0xFB54 }, { 0x18, 0xF5C7 }, { 0x1F, 0 } };
			for (i = 0; i < 7; i++)
				mii(phy, set[i][0], set[i][1]);
		}
	}
	int adv = mii(phy, 4, -1), c;
	mii(phy, 4, ((adv < 0 ? 1 : adv) & ~0xC00) | 0x1E1);    /* 10 and 100; no pause frames */
	if (mii(phy, 1, -1) & 0x100) {
		c = mii(phy, 9, -1);
		mii(phy, 9, (c < 0 ? 0 : c & ~0x100) | 0x200);
	}
	c = mii(phy, 0, -1);
	mii(phy, 0, ((c < 0 ? 0 : c) & ~0x0C00) | 0x1200);      /* awake; agree on a speed */
	return true;
}

struct netcard *nforce_probe(const struct pcidev *d)
{
	bool isio = false;
	ULONG a = 0;
	if (d->vendor != 0x10DE || d->device < 0x0AB0 || d->device > 0x0AB3)
		return NULL;
	for (int i = 0; i < 6 && !a; i++)
		if ((a = pci_bar(d, i, &isio, NULL)) != 0 && isio)
			a = 0;
	if (!a || !(r = mmu_map_io(a, 0x1000)))
		return NULL;
	int cap = pci_read16(d, 6) & 0x10 ? pci_read8(d, 0x34) & 0xFC : 0;
	for (int n = 0; cap && n < 20; n++, cap = pci_read8(d, cap + 1) & 0xFC)
		if (pci_read8(d, cap) == 1 && (pci_read16(d, cap + 4) & 3)) {   /* asleep */
			pci_write16(d, cap + 4, (UWORD)(pci_read16(d, cap + 4) & ~3));
			ms(20);
		}
	pci_enable(d, PCI_CMD_MEM | PCI_CMD_MASTER);
	ULONG ma = g(MacA), mb = g(MacB);
	if (ma == 0xFFFFFFFFu || (!ma && !(mb & 0xFFFF))) {
		kprintf("net: Nvidia MCP79 at %08lx does not answer (%08lx)\n", a, ma);
		return NULL;
	}
	for (int i = 0; i < 6; i++)
		card.mac[i] = (UBYTE)(i < 4 ? ma >> 8 * i : mb >> 8 * (i - 4));
	UBYTE *m = dma_alloc(4096), *b = dma_alloc(NR * 2048 + NB * NF);
	if (!m || !b)
		return NULL;
	p(IrqMask, 0);
	p(WakeUp, 0);
	p(Power2, g(Power2) & ~0xF15u);         /* everything awake, the clocks on */
	push();
	p(MiiMask, 0);
	p(Adapter, g(Adapter) & ~0x100000u);
	p(MiiStatus, 15);
	if (!phy_start())
		return NULL;
	rx = (struct desc *)(void *)m;
	tx = (struct desc *)(void *)(m + 1024);
	rb = b;
	tb = b + NR * 2048;
	engine();
	looked = sv.hz_200;
	return &card;
}
