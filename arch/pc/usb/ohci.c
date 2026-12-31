/* OHCI: USB 1 on the chipsets that are not Intel's or VIA's (ALi, SiS, AMD,
 * nVidia, ServerWorks) and on most plug-in cards. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "usb.h"

#define R_CONTROL  0x04
#define R_CMDSTS   0x08
#define R_INTSTS   0x0C
#define R_INTDIS   0x14
#define R_HCCA     0x18
#define R_CTLHEAD  0x20
#define R_CTLCUR   0x24
#define R_BULKHEAD 0x28
#define R_BULKCUR  0x2C
#define R_FMINT    0x34
#define R_PERIODIC 0x40
#define R_LSTHRESH 0x44
#define R_RHA      0x48
#define R_RHSTS    0x50
#define R_PORT     0x54

#define NTD 31

struct ed { volatile ULONG ctl, tail, head, next; };
struct td { volatile ULONG flags, buf, next, end; };
struct bpipe { struct ed ed; struct td td[NTD]; };      /* a ring; the free one at tail is the next */
struct pipe { struct ed ed; struct td td[2]; struct usbin *x; int cur; ULONG halts; int tail; };     /* 64 bytes */

struct ohci {
	volatile UBYTE *r;
	volatile ULONG *hcca;               /* the first 32 words: the interrupt list's heads */
	struct ed *ctl;
	struct td *tds;
	UBYTE *setup;
	struct pipe *pipes;
	int npipes;
};

static ULONG ed_ctl(const struct usbdev *d, int ep, int dir, int mps)
{
	return d->addr | (ULONG)ep << 7 | (ULONG)dir << 11 | (d->speed == USB_LOW ? 1u << 13 : 0) | (ULONG)mps << 16;
}

static void put(struct td *t, int pid, int toggle, void *p, int len, struct td *next)
{
	t->flags = 0xF0000000u | (ULONG)toggle << 24 | 7u << 21 | (ULONG)pid << 19 | 1u << 18;
	t->buf = len ? bus(p) : 0;
	t->end = len ? bus(p) + (ULONG)len - 1 : 0;
	t->next = bus(next);
}

static int control(struct usbdev *d, const UBYTE s[8], void *data, int len)
{
	struct ohci *o = d->hc->priv;
	bool in = s[0] & 0x80;
	struct td *t = o->tds, *end = t + 3, *dt = NULL;

	memcpy(o->setup, s, 8);
	put(&t[0], 0, 2, o->setup, 8, &t[1]);
	if (len) {
		dt = &t[1];
		put(&t[1], in ? 2 : 1, 3, data, len, &t[2]);
		put(&t[2], in ? 1 : 2, 3, NULL, 0, end);
	} else
		put(&t[1], 2, 3, NULL, 0, end);
	o->ctl->ctl = ed_ctl(d, 0, 0, d->mps0) | 1u << 14;      /* skipped while it changes */
	o->ctl->tail = bus(end);
	o->ctl->head = bus(t);
	barrier();
	o->ctl->ctl &= ~(1u << 14);
	mmio_w(o->r, R_CMDSTS, 2);                              /* the control list has work */

	ULONG t0 = sv.hz_200;
	bool ok = false;
	for (;;) {
		ULONG h = o->ctl->head;
		if (h & 1)
			break;                          /* halted: an error */
		if ((h & ~0xFu) == bus(end)) {
			ok = true;
			break;
		}
		if (sv.hz_200 - t0 > 200u)
			break;
		__asm__ volatile("pause");
	}
	o->ctl->ctl |= 1u << 14;
	usb_wait(1);
	if (!ok)
		return -1;
	return dt ? (dt->buf ? (int)(dt->buf - bus(data)) : len) : 0;
}

static int bulk_open(struct usbbulk *p)
{
	struct ohci *o = p->dev->hc->priv;
	struct bpipe *b = usb_page();
	if (!b)
		return -1;
	p->hcd = b;
	p->n = 0;
	b->ed.ctl = ed_ctl(p->dev, p->ep & 15, p->ep & 0x80 ? 2 : 1, p->mps);
	b->ed.head = b->ed.tail = bus(&b->td[0]);
	b->ed.next = mmio_r(o->r, R_BULKHEAD);
	barrier();
	mmio_w(o->r, R_BULKHEAD, bus(&b->ed));
	return 0;
}

static void bulk_close(struct usbbulk *p)
{
	struct ohci *o = p->dev->hc->priv;
	struct bpipe *b = p->hcd;
	b->ed.ctl |= 1u << 14;
	mmio_w(o->r, R_CONTROL, mmio_r(o->r, R_CONTROL) & ~0x20u);      /* the list rests while it is taken out */
	usb_wait(3);
	if (mmio_r(o->r, R_BULKHEAD) == bus(&b->ed))
		mmio_w(o->r, R_BULKHEAD, b->ed.next);
	else
		for (struct ed *e = (struct ed *)(uintptr_t)mmio_r(o->r, R_BULKHEAD); e; e = (struct ed *)(uintptr_t)e->next)
			if (e->next == bus(&b->ed)) {
				e->next = b->ed.next;
				break;
			}
	mmio_w(o->r, R_BULKCUR, 0);
	mmio_w(o->r, R_CONTROL, mmio_r(o->r, R_CONTROL) | 0x20);
	usb_page_free(b);
}

static void bulk_reset(struct usbbulk *p)
{
	struct bpipe *b = p->hcd;
	b->ed.head = b->ed.tail;                                /* no halt, toggle 0 */
}

static int move(struct usbbulk *p, void *data, int len, ULONG ms)
{
	struct ohci *o = p->dev->hc->priv;
	struct bpipe *b = p->hcd;
	int first = p->n, n = 0;
	for (int at = 0; at < len; n++) {                       /* 64 KB: 16 of them */
		int k = len - at > 4096 ? 4096 : len - at;      /* a descriptor may cross one page boundary */
		int next = (p->n + 1) % NTD;
		put(&b->td[p->n], p->ep & 0x80 ? 2 : 1, 0, (UBYTE *)data + at, k, &b->td[next]);
		at += k;
		if (at < len)
			b->td[p->n].flags &= ~(1u << 18);       /* a short packet stops here, not in the next one */
		p->n = next;
	}
	barrier();
	b->ed.tail = bus(&b->td[p->n]);
	barrier();
	mmio_w(o->r, R_CMDSTS, 4);                              /* the bulk list has work */

	ULONG t0 = sv.hz_200, h;
	while (!((h = b->ed.head) & 1) && (h & ~0xFu) != b->ed.tail) {
		if (sv.hz_200 - t0 > ms / 5 + 1) {
			b->ed.ctl |= 1u << 14;
			usb_wait(3);
			b->ed.head = b->ed.tail | (b->ed.head & 2);
			b->ed.ctl &= ~(1u << 14);
			return -1;
		}
		__asm__ volatile("pause");
	}
	int moved = 0;
	ULONG code = 0;
	for (int i = 0; i < n; i++) {
		struct td *t = &b->td[(first + i) % NTD];
		int k = len - i * 4096 > 4096 ? 4096 : len - i * 4096;
		code = t->flags >> 28;
		if (code >= 14)                                 /* not reached */
			break;
		if (t->buf) {                                   /* where it stopped; its page may be the second */
			moved += (int)(t->buf - (bus(data) + (ULONG)i * 4096));
			break;
		}
		moved += k;
		if (code)
			break;
	}
	if (h & 1) {
		b->ed.head = b->ed.tail | (h & 2);              /* go on after it */
		if (code == 4)
			return USB_STALL;
		if (code != 9)                                  /* 9: a short packet */
			return -1;
	}
	return moved;
}

static int bulk(struct usbbulk *p, void *data, int len, ULONG ms)
{
	/* QEMU's controller stops for good at more than 32 packets out of one
	 * queue in a millisecond; the real bus has room for 19. */
	int most = p->ep & 0x80 ? len : 32 * p->mps, at = 0;
	do {
		int k = len - at > most ? most : len - at, r = move(p, (UBYTE *)data + at, k, ms);
		if (r < 0)
			return r;
		at += r;
		if (r < k)
			break;
	} while (at < len);
	return at;
}

static void queue(struct pipe *p)               /* the free descriptor becomes the tail, the old tail the next report */
{
	struct td *t = &p->td[p->cur], *next = &p->td[p->cur ^ 1];
	put(t, 2, 0, p->x->buf, p->x->size, next);
	barrier();
	p->ed.tail = bus(next);
}

/* Several reports ahead (usb.h, depth): a ring of one descriptor more; the one at tail is free */
static struct td *deep_td(const struct pipe *p, int k) { return (struct td *)(void *)(p->x->deep + DEEP_TD) + k; }

static void queue_deep(struct pipe *p)
{
	int next = (p->tail + 1) % (USB_DEEP + 1);
	put(deep_td(p, p->tail), 2, 0, deep_buf(p->x, p->tail), p->x->size, deep_td(p, next));
	barrier();
	p->tail = next;
	p->ed.tail = bus(deep_td(p, next));
}

static void poll_deep(struct pipe *p)
{
	struct usbin *x = p->x;
	for (int n = 0; n < USB_DEEP; n++) {
		struct td *t = deep_td(p, p->cur);
		if ((p->ed.head & ~0xFu) == bus(t))     /* that is where the controller is */
			break;
		x->buf = deep_buf(x, p->cur);
		int len = t->buf ? (int)(t->buf - bus(x->buf)) : x->size;
		if (!(t->flags >> 28))
			x->done(x, len);
		p->cur = (p->cur + 1) % (USB_DEEP + 1);
		queue_deep(p);
	}
	if ((p->ed.head & 1) && !(++p->halts % 20))     /* halted by an error: on, with the next one */
		p->ed.head &= ~1u;
}

static int input(struct usbin *x)
{
	struct ohci *o = x->dev->hc->priv;
	int k = 0;
	while (k < o->npipes && o->pipes[k].x)          /* one that was freed, or a new one */
		k++;
	if (k == 16)
		return -1;
	struct pipe *p = &o->pipes[k];
	ULONG f = arch_irq_save();
	p->halts = 0;
	p->x = x;
	p->cur = 0;
	p->ed.ctl = ed_ctl(x->dev, x->ep, 2, x->mps);
	if (x->depth > 1) {
		p->tail = 0;
		p->ed.head = p->ed.tail = bus(deep_td(p, 0));
		for (int i = 0; i < USB_DEEP; i++)
			queue_deep(p);
	} else {
		p->ed.head = p->ed.tail = bus(&p->td[0]);
		queue(p);
	}
	p->ed.next = o->hcca[0];
	barrier();
	for (int i = 0; i < 32; i++)
		o->hcca[i] = bus(&p->ed);
	if (k == o->npipes)
		o->npipes++;
	arch_irq_restore(f);
	return 0;
}

static void input_stop(struct usbin *x)
{
	struct ohci *o = x->dev->hc->priv;
	for (int k = 0; k < o->npipes; k++) {
		struct pipe *p = &o->pipes[k];
		if (p->x != x)
			continue;
		ULONG f = arch_irq_save();
		p->ed.ctl |= 1u << 14;
		if (o->hcca[0] == bus(&p->ed))
			for (int i = 0; i < 32; i++)
				o->hcca[i] = p->ed.next;
		else
			for (int i = 0; i < o->npipes; i++)
				if (o->pipes[i].x && o->pipes[i].ed.next == bus(&p->ed))
					o->pipes[i].ed.next = p->ed.next;
		p->x = NULL;
		arch_irq_restore(f);
		usb_wait(3);                                    /* the controller may still be at it */
	}
}

static void poll(struct usbhc *hc)
{
	struct ohci *o = hc->priv;
	for (int i = 0; i < o->npipes; i++) {
		struct pipe *p = &o->pipes[i];
		if (!p->x)
			continue;
		if (p->x->depth > 1) {
			poll_deep(p);
			continue;
		}
		struct td *t = &p->td[p->cur];
		if (p->ed.head & 1) {                   /* an error: the controller has halted it. Ten times a second it may try again, */
			if (++p->halts % 20)            /* so that a mouse with one bad report isn't dead for ever (one that is gone just goes on failing) */
				continue;
			p->cur ^= 1;
			p->ed.head = p->ed.tail | (p->ed.head & 2);
			queue(p);
			continue;
		}
		if ((p->ed.head & ~0xFu) != p->ed.tail)
			continue;                       /* nothing yet */
		int len = t->buf ? (int)(t->buf - bus(p->x->buf)) : p->x->size;
		if (!(t->flags >> 28))
			p->x->done(p->x, len);
		p->cur ^= 1;
		queue(p);
	}
}

static int open_(struct usbdev *d) { (void)d; return 0; }

static int port_state(struct usbhc *hc, int port)
{
	struct ohci *o = hc->priv;
	ULONG r = R_PORT + 4 * (ULONG)(port - 1), st = mmio_r(o->r, r);
	if (st & 1u << 16)
		mmio_w(o->r, r, 1u << 16);
	return (int)(st & 1) | (int)(st >> 15 & 2);
}

static int port_reset(struct usbhc *hc, int port)
{
	struct ohci *o = hc->priv;
	ULONG r = R_PORT + 4 * (ULONG)(port - 1);
	if (!(mmio_r(o->r, r) & 1))
		return -1;
	mmio_w(o->r, r, 1u << 4);                               /* reset */
	for (int i = 0; i < 50 && !(mmio_r(o->r, r) & 1u << 20); i++)
		usb_wait(5);
	mmio_w(o->r, r, 1u << 20 | 1u << 16 | 1u << 17);
	usb_wait(20);
	ULONG st = mmio_r(o->r, r);
	return (st & 3) == 3 ? (st & 0x200 ? USB_LOW : USB_FULL) : -1;
}

struct usbhc *ohci_probe(const struct pcidev *d)
{
	static struct ohci os[8];
	static struct usbhc hs[8];
	static char names[8][8];
	static int n;
	ULONG a = pci_bar(d, 0, NULL, NULL);
	volatile UBYTE *r = a ? mmu_map_io(a, 0x100) : NULL;
	if (n == 8 || !r)
		return NULL;
	struct ohci *o = &os[n];
	pci_enable(d, PCI_CMD_MEM | PCI_CMD_MASTER);
	o->r = r;
	if (mmio_r(r, R_CONTROL) & 0x100) {     /* the BIOS has it: ask for it */
		mmio_w(r, R_CMDSTS, 8);
		for (int i = 0; i < 100 && (mmio_r(r, R_CONTROL) & 0x100); i++)
			usb_wait(10);
	}
	mmio_w(r, R_INTDIS, 0xFFFFFFFFu);
	mmio_w(r, R_CONTROL, 0);                /* reset the bus */
	usb_wait(50);
	ULONG fm = mmio_r(r, R_FMINT);
	mmio_w(r, R_CMDSTS, 1);                 /* reset the controller */
	usb_wait(1);

	UBYTE *m = dma_alloc(4096);
	if (!m)
		return NULL;
	o->hcca = (volatile ULONG *)(void *)m;
	o->ctl = (struct ed *)(void *)(m + 256);
	o->tds = (struct td *)(void *)(m + 320);
	o->setup = m + 448;
	o->pipes = (struct pipe *)(void *)(m + 512);
	o->ctl->ctl = 1u << 14;
	mmio_w(r, R_HCCA, bus(m));
	mmio_w(r, R_CTLHEAD, bus(o->ctl));
	mmio_w(r, R_CTLCUR, 0);
	mmio_w(r, R_BULKHEAD, 0);
	fm &= 0x3FFF;
	if (fm < 11000 || fm > 13000)
		fm = 11999;
	mmio_w(r, R_FMINT, fm | ((fm - 210) * 6 / 7) << 16 | 0x80000000u);
	mmio_w(r, R_PERIODIC, fm * 9 / 10);
	mmio_w(r, R_LSTHRESH, 0x628);
	mmio_w(r, R_CONTROL, 2u << 6 | 0x34 | 3);       /* operational; periodic, control and bulk lists */
	mmio_w(r, R_RHSTS, 1u << 16);                   /* power to the ports */
	int ports = (int)(mmio_r(r, R_RHA) & 0xFF);
	for (int p = 0; p < ports && p < 15; p++)
		mmio_w(r, R_PORT + 4 * (ULONG)p, 1u << 8);
	memcpy(names[n], "ohci0", 6);
	names[n][4] = (char)('0' + n);
	hs[n] = (struct usbhc){ .name = names[n], .ports = ports > 15 ? 15 : ports, .port_reset = port_reset, .open = open_,
	                        .control = control, .input = input, .bulk_open = bulk_open, .bulk = bulk, .bulk_reset = bulk_reset,
	                        .port_state = port_state, .input_stop = input_stop, .bulk_close = bulk_close, .poll = poll, .priv = o };
	return &hs[n++];
}
