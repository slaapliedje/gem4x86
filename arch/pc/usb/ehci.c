/* EHCI: USB 2, about 2002 to 2013. It only talks to high-speed devices itself.
 * A keyboard or mouse on one of its ports goes to the UHCI or OHCI controller
 * beside it; behind a high-speed hub (which later Intel chipsets have built
 * in, instead of those) the hub translates, with split transactions. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "usb.h"
#include "../io.h"

#define O_CMD    0x00
#define O_STS    0x04
#define O_INTR   0x08
#define O_SEG    0x10
#define O_PLIST  0x14
#define O_ALIST  0x18
#define O_CONFIG 0x40
#define O_PORT   0x44

#define LAST 1u
#define QH   2u
#define ACTIVE 0x80u
#define HALTED 0x40u

struct qtd { volatile ULONG next, alt, token, buf[5], hi[5]; ULONG pad[3]; };          /* 64 bytes */
struct qh { volatile ULONG link, chr, caps, cur, next, alt, token, buf[5], hi[5]; ULONG pad[15]; };    /* 128 */
struct pipe { struct qh qh; struct qtd td; struct usbin *x; int cur; ULONG pad[14]; };          /* 256 */

struct bpipe { struct qh qh; struct qtd stop, td[5]; };                               /* 512 */

struct ehci {
	volatile UBYTE *op;
	volatile ULONG *frames;
	struct qh *head, *ctl;
	struct qtd *tds;
	UBYTE *setup;
	struct pipe *pipes;
	int npipes;
};

static ULONG qh_chr(const struct usbdev *d, int ep, int mps, bool ctl)
{
	static const ULONG eps[3] = { 0, 1, 2 };                /* full, low, high */
	return d->addr | (ULONG)ep << 8 | eps[d->speed] << 12 | (ctl ? 1u << 14 : 0) | (ULONG)mps << 16 |
	       (ctl && d->speed != USB_HIGH ? 1u << 27 : 0);
}
static ULONG qh_caps(const struct usbdev *d)
{
	return 1u << 30 | (d->speed != USB_HIGH ? (ULONG)d->tt_addr << 16 | (ULONG)d->tt_port << 23 : 0);
}

static void put(struct qtd *t, int pid, int toggle, const void *p, int len, const struct qtd *next)
{
	memset((void *)(uintptr_t)t, 0, sizeof *t);
	t->next = next ? bus(next) : LAST;
	t->alt = LAST;
	ULONG a = bus(p);
	t->buf[0] = a;
	for (int i = 1; i < 5; i++)
		t->buf[i] = (a & ~0xFFFu) + 0x1000u * (ULONG)i;
	t->token = ACTIVE | (ULONG)pid << 8 | 3u << 10 | (ULONG)len << 16 | (ULONG)toggle << 31;
}

static int control(struct usbdev *d, const UBYTE s[8], void *data, int len)
{
	struct ehci *e = d->hc->priv;
	bool in = s[0] & 0x80;
	struct qtd *t = e->tds, *st = &t[2];

	memcpy(e->setup, s, 8);
	put(st, in && len ? 0 : 1, 1, NULL, 0, NULL);
	if (len) {
		put(&t[1], in ? 1 : 0, 1, data, len, st);
		t[1].alt = bus(st);                     /* a short answer: on to the status stage */
	}
	put(&t[0], 2, 0, e->setup, 8, len ? &t[1] : st);

	struct qh *q = e->ctl;
	q->chr = qh_chr(d, 0, d->mps0, true);
	q->caps = qh_caps(d);
	q->cur = 0;
	q->alt = LAST;
	q->next = bus(&t[0]);
	barrier();
	q->token = 0;                                   /* not active, not halted: takes the next one */

	ULONG t0 = sv.hz_200;
	bool ok = false;
	for (;;) {
		if (!(st->token & (ACTIVE | HALTED))) {
			ok = true;
			break;
		}
		if ((q->token & HALTED) || (st->token & HALTED) || sv.hz_200 - t0 > 200u)
			break;
		__asm__ volatile("pause");
	}
	q->next = LAST;
	q->alt = LAST;
	barrier();
	q->token = HALTED;
	usb_wait(1);
	if (!ok)
		return -1;
	return len ? len - (int)(t[1].token >> 16 & 0x7FFF) : 0;
}

static int bulk_open(struct usbbulk *p)
{
	struct ehci *e = p->dev->hc->priv;
	struct bpipe *b = usb_page();
	if (!b)
		return -1;
	p->hcd = b;
	b->qh.chr = qh_chr(p->dev, p->ep & 15, p->mps, false) & ~(1u << 14);    /* the toggle is the queue's */
	b->qh.caps = qh_caps(p->dev);
	b->qh.next = b->qh.alt = LAST;
	b->stop.next = b->stop.alt = LAST;
	b->stop.token = HALTED;
	b->qh.link = e->head->link;
	barrier();
	e->head->link = bus(&b->qh) | QH;
	return 0;
}

static void bulk_close(struct usbbulk *p)
{
	struct ehci *e = p->dev->hc->priv;
	struct bpipe *b = p->hcd;
	ULONG me = bus(&b->qh) | QH;
	for (struct qh *q = e->head; ; ) {                      /* out of the ring */
		if (q->link == me) {
			q->link = b->qh.link;
			break;
		}
		q = (struct qh *)(uintptr_t)(q->link & ~0x1Fu);
		if (q == e->head)
			break;
	}
	barrier();
	mmio_w(e->op, O_STS, 0x20);
	mmio_w(e->op, O_CMD, mmio_r(e->op, O_CMD) | 0x40);      /* tell me when you have forgotten it */
	for (int i = 0; i < 20 && !(mmio_r(e->op, O_STS) & 0x20); i++)
		usb_wait(1);
	mmio_w(e->op, O_STS, 0x20);
	usb_page_free(b);
}

static void bulk_reset(struct usbbulk *p)
{
	struct bpipe *b = p->hcd;
	b->qh.next = LAST;
	b->qh.alt = LAST;
	barrier();
	b->qh.token = 0;
}

static void settle(const struct qh *q)  /* until the controller is through with it (at most about 10 ms) */
{
	for (int i = 0; i < 10000 && (q->token & (ACTIVE | HALTED)) == ACTIVE; i++)
		(void)inb(0x61);
	for (int i = 0; i < 2; i++)
		(void)inb(0x61);
}

static int bulk(struct usbbulk *p, void *data, int len, ULONG ms)
{
	struct bpipe *b = p->hcd;
	int n = 0, size[5];
	for (int at = 0; at < len; at += size[n++]) {
		size[n] = len - at > 16384 ? 16384 : len - at;          /* fits its five pages wherever it starts */
		put(&b->td[n], p->ep & 0x80 ? 1 : 0, 0, (UBYTE *)data + at, size[n], at + size[n] < len ? &b->td[n + 1] : NULL);
		b->td[n].alt = bus(&b->stop);                           /* a short packet: not on to the next */
	}
	/* The queue is idle; the controller looks at next last. A controller may report a transfer done before
	 * it has put the queue's own copy back in memory (Nvidia's, with a fast processor): a data toggle
	 * read or written in between is the wrong one, and the stick's answers are out of step from then on. */
	settle(&b->qh);
	b->qh.next = LAST;
	b->qh.alt = LAST;
	barrier();
	b->qh.token &= 0x80000000u;
	barrier();
	b->qh.next = bus(&b->td[0]);

	ULONG t0 = sv.hz_200;
	int moved = 0;
	for (int i = 0; i < n; i++) {
		ULONG t;
		while ((t = b->td[i].token) & ACTIVE) {
			if (sv.hz_200 - t0 > ms / 5 + 1) {
				b->qh.next = b->qh.alt = LAST;
				b->qh.token = HALTED;
				usb_wait(3);
				b->qh.next = b->qh.alt = LAST;
				b->qh.token = HALTED;
				return -1;
			}
			__asm__ volatile("pause");
		}
		int left = (int)(t >> 16 & 0x7FFF);
		if (t & HALTED)                                         /* babble, or errors until the count ran out? */
			return (t & 0x10) || !(t >> 10 & 3) ? -1 : USB_STALL;
		moved += size[i] - left;
		if (left)
			break;
	}
	settle(&b->qh);
	return moved;
}

static void arm(struct pipe *p)
{
	put(&p->td, 1, 0, p->x->buf, p->x->size, NULL);
	p->qh.alt = LAST;
	p->qh.next = bus(&p->td);
	barrier();
	p->qh.token &= 0x80000000u;                     /* keeps the data toggle */
}

/* Several reports ahead (usb.h, depth): a ring; the controller waits at one that isn't active */
static struct qtd *deep_td(const struct usbin *x, int k) { return (struct qtd *)(void *)(x->deep + DEEP_TD) + k; }

static void arm_deep(const struct usbin *x, int k)
{
	put(deep_td(x, k), 1, 0, deep_buf(x, k), x->size, deep_td(x, (k + 1) % USB_DEEP));
}

static void poll_deep(struct pipe *p)
{
	struct usbin *x = p->x;
	for (int n = 0; n < USB_DEEP; n++) {
		ULONG t = deep_td(x, p->cur)->token;
		if (t & (ACTIVE | HALTED))
			return;
		x->buf = deep_buf(x, p->cur);
		x->done(x, x->size - (int)(t >> 16 & 0x7FFF));
		arm_deep(x, p->cur);
		p->cur = (p->cur + 1) % USB_DEEP;
	}
}

static int input(struct usbin *x)
{
	struct ehci *e = x->dev->hc->priv;
	int k = 0;
	while (k < e->npipes && e->pipes[k].x)          /* one that was freed, or a new one */
		k++;
	if (k == 14)
		return -1;
	struct pipe *p = &e->pipes[k];
	bool high = x->dev->speed == USB_HIGH;
	ULONG f = arch_irq_save();
	memset(&p->qh, 0, sizeof p->qh);
	p->x = x;
	p->qh.chr = qh_chr(x->dev, x->ep, x->mps, false);
	p->qh.caps = qh_caps(x->dev) | 0x01 | (high ? 0 : 0x1C00);      /* start in microframe 0, complete in 2 to 4 */
	p->qh.token = 0;
	if (x->depth > 1) {
		p->cur = 0;
		for (int i = 0; i < USB_DEEP; i++)
			arm_deep(x, i);
		p->qh.alt = LAST;
		p->qh.next = bus(deep_td(x, 0));
	} else
		arm(p);
	p->qh.link = e->frames[0];
	barrier();
	for (int i = 0; i < 1024; i++)
		e->frames[i] = bus(&p->qh) | QH;
	if (k == e->npipes)
		e->npipes++;
	arch_irq_restore(f);
	return 0;
}

static void input_stop(struct usbin *x)
{
	struct ehci *e = x->dev->hc->priv;
	for (int k = 0; k < e->npipes; k++) {
		struct pipe *p = &e->pipes[k];
		if (p->x != x)
			continue;
		ULONG f = arch_irq_save(), me = bus(&p->qh) | QH;
		if (e->frames[0] == me)
			for (int i = 0; i < 1024; i++)
				e->frames[i] = p->qh.link;
		else
			for (int i = 0; i < e->npipes; i++)
				if (e->pipes[i].x && e->pipes[i].qh.link == me)
					e->pipes[i].qh.link = p->qh.link;
		p->x = NULL;
		arch_irq_restore(f);
		usb_wait(3);                                    /* the controller may still be at it */
	}
}

static void poll(struct usbhc *hc)
{
	struct ehci *e = hc->priv;
	for (int i = 0; i < e->npipes; i++) {
		struct pipe *p = &e->pipes[i];
		if (!p->x)
			continue;
		if (p->x->depth > 1) {
			poll_deep(p);
			continue;
		}
		ULONG t = p->td.token;
		if ((t & (ACTIVE | HALTED)) || (p->qh.token & (ACTIVE | HALTED)))
			continue;
		p->x->done(p->x, p->x->size - (int)(t >> 16 & 0x7FFF));
		arm(p);
	}
}

static int open_(struct usbdev *d) { (void)d; return 0; }

static int port_state(struct usbhc *hc, int port)
{
	struct ehci *e = hc->priv;
	ULONG r = O_PORT + 4 * (ULONG)(port - 1), st = mmio_r(e->op, r);
	if (st & 1u << 13)                              /* the other controller's, until it is unplugged there */
		return 0;
	if (st & 2)
		mmio_w(e->op, r, (st & ~0x2Au) | 2);
	return (int)(st & 3);
}

static int port_reset(struct usbhc *hc, int port)
{
	struct ehci *e = hc->priv;
	ULONG r = O_PORT + 4 * (ULONG)(port - 1), st = mmio_r(e->op, r);
	if (!(st & 1))
		return -1;
	kprintf("usb: %s port %d: %08lx", hc->name, port, st);
	if ((st >> 10 & 3) == 1) {                      /* low speed: the other controller's */
		mmio_w(e->op, r, (st & ~0x2Au) | 1u << 13);
		kprintf(", low speed\n");
		return -1;
	}
	mmio_w(e->op, r, (st & ~0x2Eu) | 1u << 8);
	usb_wait(50);
	mmio_w(e->op, r, mmio_r(e->op, r) & ~0x12Au);
	for (int i = 0; i < 20 && (mmio_r(e->op, r) & 0x100); i++)
		usb_wait(1);
	usb_wait(10);
	st = mmio_r(e->op, r);
	kprintf(", after a reset %08lx\n", st);
	if (!(st & 4)) {                                /* not enabled: a full-speed device */
		mmio_w(e->op, r, (st & ~0x2Au) | 1u << 13);
		return -1;
	}
	return USB_HIGH;
}

struct usbhc *ehci_probe(const struct pcidev *d)
{
	static struct ehci es[4];
	static struct usbhc hs[4];
	static char names[4][8];
	static int n;
	ULONG a = pci_bar(d, 0, NULL, NULL);
	volatile UBYTE *c = a ? mmu_map_io(a, 0x400) : NULL;
	if (n == 4 || !c)
		return NULL;
	struct ehci *e = &es[n];
	pci_enable(d, PCI_CMD_MEM | PCI_CMD_MASTER);
	ULONG hcs = mmio_r(c, 4), hcc = mmio_r(c, 8);
	e->op = c + (mmio_r(c, 0) & 0xFF);
	int cap = (int)(hcc >> 8 & 0xFF);
	if (cap >= 0x40 && (pci_read32(d, cap) & 0xFF) == 1) {          /* take it from the BIOS */
		pci_write8(d, cap + 3, 1);
		for (int i = 0; i < 100 && (pci_read8(d, cap + 2) & 1); i++)
			usb_wait(10);
		pci_write32(d, cap + 4, 0);                             /* and no more system management interrupts */
	}
	mmio_w(e->op, O_CMD, mmio_r(e->op, O_CMD) & ~0x31u);
	for (int i = 0; i < 20 && !(mmio_r(e->op, O_STS) & 0x1000); i++)
		usb_wait(2);
	mmio_w(e->op, O_CMD, 2);
	for (int i = 0; i < 50 && (mmio_r(e->op, O_CMD) & 2); i++)
		usb_wait(5);

	e->frames = dma_alloc(4096);
	UBYTE *m = dma_alloc(4096);
	if (!e->frames || !m)
		return NULL;
	e->head = (struct qh *)(void *)m;
	e->ctl = (struct qh *)(void *)(m + 128);
	e->tds = (struct qtd *)(void *)(m + 256);
	e->setup = m + 448;
	e->pipes = (struct pipe *)(void *)(m + 512);
	for (int i = 0; i < 1024; i++)
		e->frames[i] = LAST;
	e->head->link = bus(e->ctl) | QH;               /* a ring of two: the head, which does nothing, */
	e->head->chr = 1u << 15 | 2u << 12;
	e->head->caps = 1u << 30;
	e->ctl->link = bus(e->head) | QH;               /* and the control pipe */
	e->ctl->chr = 2u << 12 | 1u << 14 | 64u << 16;
	e->ctl->caps = 1u << 30;
	e->head->next = e->head->alt = e->ctl->next = e->ctl->alt = LAST;
	e->head->token = e->ctl->token = HALTED;
	barrier();
	mmio_w(e->op, O_INTR, 0);
	mmio_w(e->op, O_SEG, 0);
	mmio_w(e->op, O_PLIST, bus((const void *)(uintptr_t)e->frames));
	mmio_w(e->op, O_ALIST, bus(e->head));
	mmio_w(e->op, O_CMD, 1u << 19 | 0x31);          /* run, both lists */
	mmio_w(e->op, O_CONFIG, 1);                     /* the ports are ours first */
	usb_wait(5);
	int ports = (int)(hcs & 15);
	if (hcs & 0x10)
		for (int p = 0; p < ports; p++)
			mmio_w(e->op, O_PORT + 4 * (ULONG)p, (mmio_r(e->op, O_PORT + 4 * (ULONG)p) & ~0x2Au) | 1u << 12);
	memcpy(names[n], "ehci0", 6);
	names[n][4] = (char)('0' + n);
	hs[n] = (struct usbhc){ .name = names[n], .ports = ports, .port_reset = port_reset, .open = open_, .control = control,
	                        .input = input, .bulk_open = bulk_open, .bulk = bulk, .bulk_reset = bulk_reset,
	                        .port_state = port_state, .input_stop = input_stop, .bulk_close = bulk_close, .poll = poll, .priv = e };
	return &hs[n++];
}
