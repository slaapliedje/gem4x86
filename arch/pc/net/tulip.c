/* DEC's 21040, 21041, 21140, 21142 and 21143 ("Tulip"), on many cards of the 1990s, and their register-alike kin.
 * From DEC's 21143 hardware reference manual. The first two are 10 Mbit; the others are used through their MII port, where
 * the PHY agrees on a speed by itself. Cards whose 100 Mbit side hangs on the chip without a PHY are not switched over.
 * Tried in QEMU (tulip) and 86Box (21040, 21143); the 21041, 21140 and 21142 are from the manual alone. */
#include <tos/kstring.h>
#include "net.h"

#define NRX 16
#define NTX 8
#define OWN 0x80000000u
struct desc { volatile ULONG status, ctl, buf, buf2; };

static UWORD io;
static struct desc *rx, *tx;
static UBYTE *rb, *tb;
static int ri, ti;

static ULONG r(int csr) { return inl((UWORD)(io + 8 * csr)); }
static void w(int csr, ULONG v) { outl((UWORD)(io + 8 * csr), v); }

/* a word of the card's serial memory, `bits' address lines */
static UWORD srom(int at, int bits)
{
	ULONG v = 0, cmd = (6u << bits | (ULONG)at), sel = 0x4801;       /* read, this memory, chip select */
	w(9, 0x4800);
	w(9, sel);
	for (int i = bits + 2; i >= 0; i--) {
		ULONG d = sel | (cmd >> i & 1) << 2;
		w(9, d);
		net_us(2);
		w(9, d | 2);
		net_us(2);
	}
	w(9, sel);
	for (int i = 0; i < 16; i++) {
		w(9, sel | 2);
		net_us(2);
		v = v << 1 | (r(9) >> 3 & 1);
		w(9, sel);
		net_us(2);
	}
	w(9, 0x4800);
	return (UWORD)v;
}

static bool t_send(const void *f, int len)
{
	struct desc *d = &tx[ti];
	if (d->status & OWN)
		return false;
	memcpy(tb + ti * NF, f, (size_t)len);
	if (len < 60) {
		memset(tb + ti * NF + len, 0, (size_t)(60 - len));
		len = 60;
	}
	d->ctl = 0x60000000u | (ti == NTX - 1 ? 1u << 25 : 0) | (ULONG)len;       /* first and last part; the ring's end */
	fence();
	d->status = OWN;
	fence();
	w(1, 1);
	ti = (ti + 1) % NTX;
	return true;
}

static int t_recv(void *f, int max)
{
	struct desc *d = &rx[ri];
	ULONG st = d->status;
	int n;
	if (st & OWN)
		return 0;
	n = (int)(st >> 16 & 0x3FFF) - 4;
	if (st & 0x8000 || (st & 0x300) != 0x300 || n <= 0 || n > max)          /* an error, or not in one piece */
		n = -1;
	else
		memcpy(f, rb + ri * NF, (size_t)n);
	fence();
	d->status = OWN;
	ri = (ri + 1) % NRX;
	w(2, 1);                                /* in case it had found none free */
	return n;
}

static struct netcard card = { "DEC Tulip", { 0 }, t_send, t_recv, NULL, NRX, NULL, NULL };

/* Whose frames it takes is told in a "setup" frame of 16 addresses: ours, and everybody's in all the others */
static void filter(void)
{
	ULONG *s = (ULONG *)(void *)tb;
	for (int i = 0; i < 48; i++)
		s[i] = 0xFFFF;
	for (int i = 0; i < 3; i++)
		s[i] = (ULONG)card.mac[2 * i] | (ULONG)card.mac[2 * i + 1] << 8;
	tx[0].ctl = 1u << 27 | 192;
	fence();
	tx[0].status = OWN;
	ti = 1;
	w(1, 1);
	for (int i = 0; i < 1000 && tx[0].status & OWN; i++)
		net_us(10);
}

struct netcard *tulip_probe(const struct pcidev *d)
{
	bool isio = false, slow = d->device == 0x0002 || d->device == 0x0014;
	if (d->vendor != 0x1011 || !(slow || d->device == 0x0009 || d->device == 0x0019))
		return NULL;
	io = (UWORD)pci_bar(d, 0, &isio, NULL);
	UBYTE *m = dma_alloc((NRX + NTX) * (NF + sizeof(struct desc)));
	if (!io || !isio || !m)
		return NULL;
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
	pci_write32(d, 0x40, pci_read32(d, 0x40) & ~0xC0000000u);       /* awake */
	rx = (struct desc *)(void *)m;
	tx = rx + NRX;
	rb = (UBYTE *)(tx + NTX);
	tb = rb + NRX * NF;
	w(0, 1);                                /* reset */
	net_us(100);
	w(0, 0);

	bool ok = false;
	if (d->device == 0x0002) {              /* the 21040 gives its address byte by byte */
		w(9, 0);
		for (int i = 0; i < 6; i++) {
			ULONG v = OWN;
			for (int k = 0; k < 1000 && (v = r(9)) & OWN; k++)
				net_us(10);
			card.mac[i] = (UBYTE)v;
		}
		ok = true;
	}
	/* the others have it in their serial memory: 64 or 256 words; at word 10, or with old cards at the start */
	for (int bits = 6; !ok && bits <= 8; bits += 2)
		for (int at = 10; !ok && at >= 0; at -= 10) {
			UBYTE sum = 0, all = 0xFF;
			for (int i = 0; i < 3; i++) {
				UWORD v = srom(at + i, bits);
				card.mac[2 * i] = (UBYTE)v;
				card.mac[2 * i + 1] = (UBYTE)(v >> 8);
			}
			for (int i = 0; i < 6; i++) {
				sum |= card.mac[i];
				all &= card.mac[i];
			}
			ok = sum && all != 0xFF && !(card.mac[0] & 1);
		}
	if (!ok)
		return NULL;

	for (int i = 0; i < NRX; i++) {
		rx[i].buf = (ULONG)(uintptr_t)(rb + i * NF);
		rx[i].ctl = NF | (i == NRX - 1 ? 1u << 25 : 0);
		rx[i].status = OWN;
	}
	for (int i = 0; i < NTX; i++) {
		tx[i].buf = (ULONG)(uintptr_t)(tb + i * NF);
		tx[i].ctl = i == NTX - 1 ? 1u << 25 : 0;
		tx[i].status = 0;
	}
	ri = 0;
	w(3, (ULONG)(uintptr_t)rx);
	w(4, (ULONG)(uintptr_t)tx);
	w(7, 0);                                /* no interrupts */
	w(5, 0xFFFFFFFF);
	ULONG mode = slow ? 0x00200000u : 0x022C0000u;  /* whole frames before sending; and the MII port */
	w(6, mode | 0x2000);                    /* send */
	filter();
	w(6, mode | 0x2002);                    /* and receive */
	w(2, 1);
	return &card;
}
