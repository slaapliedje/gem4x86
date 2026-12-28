/* Intel 100 Mbit: 82557 to 82562, PRO/100, and the ones in the ICH. */
#include <tos/kstring.h>
#include "net.h"

struct cb { UWORD status, cmd; ULONG link; ULONG tbd; UWORD count; UBYTE thresh, tbds; UBYTE data[NF]; };
struct rfd { UWORD status, cmd; ULONG link, rbd; UWORD count, size; UBYTE data[NF]; };
#define NR 32u

static UWORD io;
static volatile struct cb *cb;
static UBYTE *rbase;
static ULONG ri;
#define RFD(i) ((volatile struct rfd *)(volatile void *)(rbase + (i) * 1600u))

static bool idle(void)                  /* the command register is taken */
{
	for (int i = 0; i < 2000; i++) {
		if (!inb((UWORD)(io + 2)))
			return true;
		net_us(1);
	}
	return false;
}

static bool run(UWORD cmd)              /* one command block, waited for */
{
	cb->status = 0;
	cb->cmd = (UWORD)(cmd | 0x8000);        /* the last one */
	cb->link = 0xFFFFFFFFu;
	fence();
	if (!idle())
		return false;
	outl((UWORD)(io + 4), (ULONG)(uintptr_t)cb);
	outb((UWORD)(io + 2), 0x10);            /* start */
	for (int i = 0; i < 20000 && !(cb->status & 0x8000); i++)
		net_us(1);
	return cb->status & 0x8000;
}

static void start_rx(void)
{
	for (ULONG i = 0; i < NR; i++) {
		volatile struct rfd *d = RFD(i);
		d->status = 0;
		d->cmd = i == NR - 1 ? 0x8000 : 0;
		d->link = (ULONG)(uintptr_t)RFD((i + 1) % NR);
		d->rbd = 0xFFFFFFFFu;
		d->count = 0;
		d->size = NF;
	}
	ri = 0;
	fence();
	(void)idle();
	outl((UWORD)(io + 4), (ULONG)(uintptr_t)RFD(0));
	outb((UWORD)(io + 2), 1);
}

static bool e_send(const void *f, int len)
{
	if (cb->cmd == 0x800C && !(cb->status & 0x8000))
		return false;
	memcpy((void *)(uintptr_t)cb->data, f, (size_t)len);
	cb->tbd = 0xFFFFFFFFu;
	cb->count = (UWORD)(len | 0x8000);
	cb->thresh = 0xE0;
	cb->tbds = 0;
	cb->status = 0;
	cb->cmd = 0x800C;
	cb->link = 0xFFFFFFFFu;
	fence();
	if (!idle())
		return false;
	outl((UWORD)(io + 4), (ULONG)(uintptr_t)cb);
	outb((UWORD)(io + 2), 0x10);
	return true;
}

static int e_recv(void *f, int max)
{
	volatile struct rfd *d = RFD(ri), *p = RFD((ri + NR - 1) % NR);
	int len = 0;
	if (!(d->status & 0x8000)) {
		if ((inb(io) >> 2 & 15) == 2 || (inb(io) >> 2 & 15) == 0)       /* out of buffers, or idle: again */
			start_rx();
		return 0;
	}
	fence();
	if (d->status & 0x2000)
		len = d->count & 0x3FFF;
	if (len > max)
		len = 0;
	memcpy(f, (const void *)(uintptr_t)d->data, (size_t)len);
	d->status = 0;
	d->count = 0;
	d->cmd = 0x8000;                        /* the end of the list goes along */
	fence();
	p->cmd = 0;
	ri = (ri + 1) % NR;
	return len ? len : -1;
}

static UWORD eeprom(int at, int bits)   /* bit by bit */
{
#define EE(v) (outw((UWORD)(io + 0x0E), (UWORD)(v)), net_us(4))
	ULONG cmd = 6u << bits | (ULONG)at;
	UWORD v = 0;
	EE(2);
	for (int i = bits + 2; i >= 0; i--) {
		int b = cmd >> i & 1 ? 4 : 0;
		EE(2 | b);
		EE(3 | b);
		EE(2 | b);
	}
	for (int i = 0; i < 16; i++) {
		EE(3);
		v = (UWORD)(v << 1 | (inw((UWORD)(io + 0x0E)) >> 3 & 1));
		EE(2);
	}
	EE(0);
	return v;
}

static struct netcard card = { "Intel PRO/100", { 0 }, e_send, e_recv, NULL, 0, NULL, NULL };

struct netcard *e100_probe(const struct pcidev *d)
{
	bool isio = false;
	if (d->vendor != 0x8086 || d->class >> 8 != 0x0200 ||
	    !(d->device == 0x1229 || d->device == 0x1209 || (d->device >= 0x1029 && d->device <= 0x1034) || (d->device >= 0x1038 && d->device <= 0x103E) ||
	      (d->device >= 0x1050 && d->device <= 0x1057) || d->device == 0x1059 || (d->device >= 0x1064 && d->device <= 0x106B) ||
	      (d->device >= 0x1091 && d->device <= 0x1095) || d->device == 0x2449 || d->device == 0x2459 || d->device == 0x245D || d->device == 0x27DC))
		return NULL;
	io = (UWORD)pci_bar(d, 1, &isio, NULL);
	UBYTE *m = io && isio ? dma_alloc(4096) : NULL;
	if (!m || !(rbase = dma_alloc(NR * 1600)))
		return NULL;
	cb = (volatile struct cb *)(volatile void *)m;
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
	outl((UWORD)(io + 8), 2);               /* stop, then reset */
	net_us(20);
	outl((UWORD)(io + 8), 0);
	net_wait(2);
	outb((UWORD)(io + 3), 1);               /* no interrupts */
	/* how many address bits the EEPROM has: 6 or 8. The right one gives an address that is not all ones */
	for (int bits = 6; bits <= 8; bits += 2) {
		for (int i = 0; i < 3; i++) {
			UWORD w = eeprom(i, bits);
			memcpy(card.mac + 2 * i, &w, 2);
		}
		if (!(card.mac[0] & 1) && (card.mac[0] | card.mac[1] | card.mac[2]) && (card.mac[3] | card.mac[4] | card.mac[5]))
			break;
	}
	(void)idle();
	outl((UWORD)(io + 4), 0);
	outb((UWORD)(io + 2), 0x60);            /* both bases: 0 */
	(void)idle();
	outl((UWORD)(io + 4), 0);
	outb((UWORD)(io + 2), 6);
	memcpy((void *)(uintptr_t)&cb->tbd, card.mac, 6);
	if (!run(1))
		return NULL;
	static const UBYTE conf[22] = { 22, 8, 0, 0, 0, 0, 0x32, 7, 1, 0, 0x2E, 0, 0x60, 0, 0xF2, 0x48, 0, 0x40, 0xF2, 0x80, 0x3F, 5 };
	memcpy((void *)(uintptr_t)&cb->tbd, conf, 22);
	if (!run(2))
		return NULL;
	start_rx();
	return &card;
}
