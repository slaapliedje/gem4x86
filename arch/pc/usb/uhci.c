/* UHCI: USB 1 on Intel and VIA chipsets, from the PIIX3 (1996) on.
 *
 * Every frame of the list starts at the same queues: the input pipes, one
 * queue head each, and then the control pipe's. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "../io.h"
#include "usb.h"

#define R_CMD   0x00
#define R_STS   0x02
#define R_INTR  0x04
#define R_FRNUM 0x06
#define R_FLBASE 0x08
#define R_SOF   0x0C
#define R_PORT  0x10

#define LAST 1u
#define QH   2u
#define ACTIVE 0x00800000u
#define ERRORS 0x007E0000u              /* stalled, buffer, babble, NAK is not one, timeout, bit stuffing */
#define SPD  0x20000000u
#define LOW  0x04000000u

struct td { volatile ULONG link, status, token, buf; ULONG sw[4]; };
struct qh { volatile ULONG head, elem; ULONG sw[2]; };
struct pipe { struct td td; struct qh qh; ULONG pad[4]; struct usbin *x; UBYTE toggle, cur; };

struct uhci {
	UWORD io;
	ULONG *frames;
	struct qh *ctl;
	struct td *tds;                     /* 128 of them, for control transfers */
	struct pipe *pipes[8];
	int npipes;
};

static void w16(const struct uhci *u, int r, UWORD v) { outw((UWORD)(u->io + r), v); }
static UWORD r16(const struct uhci *u, int r) { return inw((UWORD)(u->io + r)); }

static ULONG token(const struct usbdev *d, int pid, int ep, int toggle, int len)
{
	return (ULONG)pid | (ULONG)d->addr << 8 | (ULONG)ep << 15 | (ULONG)toggle << 19 | ((ULONG)(len - 1) & 0x7FF) << 21;
}

/* Run the control queue from its first descriptor to the one marked last. */
static int run(struct uhci *u, int n, ULONG ticks)
{
	ULONG t0 = sv.hz_200;
	int len = 0;
	barrier();
	u->ctl->elem = bus(u->tds);
	for (int i = 0; i < n; i++) {
		struct td *t = &u->tds[i];
		while (t->status & ACTIVE) {
			if (sv.hz_200 - t0 > ticks) {
				u->ctl->elem = LAST;
				usb_wait(2);
				return -1;
			}
			__asm__ volatile("pause");
		}
		if (t->status & ERRORS & ~0x00080000u) {        /* bit 19: NAK */
			u->ctl->elem = LAST;
			return -1;
		}
		int got = (int)((t->status + 1) & 0x7FF), want = (int)(((t->token >> 21) + 1) & 0x7FF);
		len += got;
		if (got < want)                         /* a short packet ends it */
			break;
	}
	u->ctl->elem = LAST;
	return len;
}

static void put(struct uhci *u, int i, ULONG tok, ULONG buf, bool low, bool spd, bool last)
{
	u->tds[i].link = last ? LAST : bus(&u->tds[i + 1]) | 4;         /* depth first */
	u->tds[i].status = ACTIVE | 3u << 27 | (low ? LOW : 0) | (spd ? SPD : 0);
	u->tds[i].token = tok;
	u->tds[i].buf = buf;
}

static int control(struct usbdev *d, const UBYTE s[8], void *data, int len)
{
	struct uhci *u = d->hc->priv;
	bool low = d->speed == USB_LOW, in = s[0] & 0x80;
	UBYTE *setup = (UBYTE *)u->tds + 4000;
	int n = 1, toggle = 1, r = 0;

	memcpy(setup, s, 8);
	put(u, 0, token(d, 0x2D, 0, 0, 8), bus(setup), low, false, !len);
	for (int at = 0; at < len; n++, toggle ^= 1) {
		int k = len - at > d->mps0 ? d->mps0 : len - at;
		if (n > 120)
			return -1;
		put(u, n, token(d, in ? 0x69 : 0xE1, 0, toggle, k), bus((UBYTE *)data + at), low, in, at + k >= len);
		at += k;
	}
	r = run(u, n, 200);
	if (r < 0)
		return -1;
	r -= 8;                                 /* the setup packet's */
	put(u, 0, token(d, in && len ? 0xE1 : 0x69, 0, 1, 0), 0, low, false, true);
	return run(u, 1, 200) < 0 ? -1 : r;
}

static int bulk_open(struct usbbulk *p) { p->toggle = 0; return 0; }
static void bulk_reset(struct usbbulk *p) { p->toggle = 0; }

/* The control queue's descriptors do for this too: one transfer at a time. */
static int bulk(struct usbbulk *p, void *data, int len, ULONG ms)
{
	struct uhci *u = p->dev->hc->priv;
	bool in = p->ep & 0x80;
	int at = 0;
	while (at < len) {
		int n = 0, first = at, t = p->toggle;
		for (; at < len && n < 120; n++, t ^= 1) {
			int k = len - at > p->mps ? p->mps : len - at;
			put(u, n, token(p->dev, in ? 0x69 : 0xE1, p->ep & 15, t, k), bus((UBYTE *)data + at), false, in,
			    at + k >= len || n == 119);
			at += k;
		}
		int r = run(u, n, ms / 5 + 1);
		for (int i = 0; i < n && !(u->tds[i].status & ACTIVE); i++) {
			if (u->tds[i].status & 0x00400000u)
				return u->tds[i].status & 0x00170000u ? -1 : USB_STALL; /* or it doesn't answer */
			p->toggle ^= 1;
		}
		if (r < 0)
			return -1;
		if (r < at - first)
			return first + r;
	}
	return len;
}

static void arm(struct pipe *p)
{
	const struct usbin *x = p->x;
	p->td.link = LAST;
	p->td.token = token(x->dev, 0x69, x->ep, p->toggle, x->mps);
	p->td.buf = bus(x->buf);
	p->td.status = ACTIVE | 3u << 27 | (x->dev->speed == USB_LOW ? LOW : 0) | SPD;
	barrier();
	p->qh.elem = bus(&p->td);
}

/* Several reports ahead (usb.h, depth): a ring; the controller takes one in each frame, and waits at one that isn't active */
static struct td *deep_td(const struct usbin *x, int k) { return (struct td *)(void *)(x->deep + DEEP_TD) + k; }

static void arm_deep(const struct usbin *x, int k)
{
	struct td *t = deep_td(x, k);
	t->link = bus(deep_td(x, (k + 1) % USB_DEEP));
	t->token = token(x->dev, 0x69, x->ep, k & 1, x->mps);
	t->buf = bus(deep_buf(x, k));
	barrier();
	t->status = ACTIVE | 3u << 27 | (x->dev->speed == USB_LOW ? LOW : 0);
}

static void poll_deep(struct pipe *p)
{
	struct usbin *x = p->x;
	for (int n = 0; n < USB_DEEP; n++) {
		ULONG st = deep_td(x, p->cur)->status;
		if (st & (ACTIVE | 0x00400000u))        /* not yet; or stalled or gone */
			return;
		x->buf = deep_buf(x, p->cur);
		if (!(st & ERRORS & ~0x00080000u))
			x->done(x, (int)((st + 1) & 0x7FF));
		arm_deep(x, p->cur);
		p->cur = (UBYTE)((p->cur + 1) % USB_DEEP);
	}
}

static int input(struct usbin *x)
{
	struct uhci *u = x->dev->hc->priv;
	int k = 0;
	while (k < u->npipes && u->pipes[k]->x)         /* one that was freed, or a new one */
		k++;
	if (k == 8)
		return -1;
	struct pipe *p = u->pipes[k];
	ULONG f = arch_irq_save();
	p->x = x;
	p->toggle = 0;
	if (x->depth > 1) {
		p->cur = 0;
		for (int i = 0; i < USB_DEEP; i++)
			arm_deep(x, i);
		barrier();
		p->qh.elem = bus(deep_td(x, 0));
	} else
		arm(p);
	/* in front of what the frames start with now */
	p->qh.head = u->frames[0];
	barrier();
	for (int i = 0; i < 1024; i++)
		((volatile ULONG *)u->frames)[i] = bus(&p->qh) | QH;
	if (k == u->npipes)
		u->npipes++;
	arch_irq_restore(f);
	return 0;
}

static void input_stop(struct usbin *x)
{
	struct uhci *u = x->dev->hc->priv;
	for (int k = 0; k < u->npipes; k++) {
		struct pipe *p = u->pipes[k];
		if (p->x != x)
			continue;
		ULONG f = arch_irq_save(), me = bus(&p->qh) | QH;
		if (u->frames[0] == me)
			for (int i = 0; i < 1024; i++)
				((volatile ULONG *)u->frames)[i] = p->qh.head;
		else
			for (int i = 0; i < u->npipes; i++)
				if (u->pipes[i]->x && u->pipes[i]->qh.head == me)
					u->pipes[i]->qh.head = p->qh.head;
		p->x = NULL;
		arch_irq_restore(f);
		usb_wait(3);                                    /* the controller may still be at it */
	}
}

static void poll(struct usbhc *hc)
{
	struct uhci *u = hc->priv;
	for (int i = 0; i < u->npipes; i++) {
		struct pipe *p = u->pipes[i];
		if (!p->x)
			continue;
		if (p->x->depth > 1) {
			poll_deep(p);
			continue;
		}
		ULONG st = p->td.status;
		if (st & ACTIVE)
			continue;
		if (st & 0x00400000u)
			continue;                       /* stalled or gone: leave it */
		if (!(st & ERRORS & ~0x00080000u)) {
			p->toggle ^= 1;
			p->x->done(p->x, (int)((st + 1) & 0x7FF));
		}
		arm(p);
	}
}

static int open_(struct usbdev *d) { (void)d; return 0; }

static int port_state(struct usbhc *hc, int port)
{
	struct uhci *u = hc->priv;
	int r = R_PORT + 2 * (port - 1);
	UWORD st = r16(u, r);
	if (st & 2)
		w16(u, r, (UWORD)((st & ~0x000Au) | 2));        /* written as 1: cleared */
	return st & 3;
}

static int port_reset(struct usbhc *hc, int port)
{
	struct uhci *u = hc->priv;
	int r = R_PORT + 2 * (port - 1);
	if (!(r16(u, r) & 1))
		return -1;
	w16(u, r, 0x0200);
	usb_wait(50);
	w16(u, r, 0);
	usb_wait(1);
	for (int i = 0; i < 10; i++) {
		w16(u, r, 0x000E);                      /* enable; clear the change bits */
		usb_wait(10);
		if (r16(u, r) & 4)
			break;
	}
	usb_wait(20);
	UWORD st = r16(u, r);
	return (st & 5) == 5 ? (st & 0x100 ? USB_LOW : USB_FULL) : -1;
}

struct usbhc *uhci_probe(const struct pcidev *d)
{
	static struct uhci us[8];
	static struct usbhc hs[8];
	static int n;
	bool io;
	ULONG a = pci_bar(d, 4, &io, NULL);
	if (n == 8 || !a || !io)
		return NULL;
	struct uhci *u = &us[n];
	pci_write16(d, 0xC0, 0x8F00);           /* the BIOS's keyboard emulation off */
	pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
	u->io = (UWORD)a;
	w16(u, R_INTR, 0);
	w16(u, R_CMD, 0x0004);                  /* global reset */
	usb_wait(12);
	w16(u, R_CMD, 0);
	usb_wait(5);
	w16(u, R_CMD, 0x0002);                  /* controller reset */
	for (int i = 0; i < 20 && (r16(u, R_CMD) & 2); i++)
		usb_wait(5);

	u->frames = dma_alloc(4096);
	u->tds = dma_alloc(4096);
	UBYTE *m = dma_alloc(4096);
	if (!u->frames || !u->tds || !m)
		return NULL;
	u->ctl = (struct qh *)(void *)m;
	u->ctl->head = LAST;
	u->ctl->elem = LAST;
	for (int i = 0; i < 8; i++)
		u->pipes[i] = (struct pipe *)(void *)(m + 256 + 128 * i);
	for (int i = 0; i < 1024; i++)
		u->frames[i] = bus(u->ctl) | QH;
	barrier();
	outl((UWORD)(u->io + R_FLBASE), bus(u->frames));
	w16(u, R_FRNUM, 0);
	outb((UWORD)(u->io + R_SOF), 0x40);
	w16(u, R_STS, 0x3F);
	w16(u, R_CMD, 0x00C1);                  /* run, configured, 64-byte packets */

	static char names[8][8];
	memcpy(names[n], "uhci0", 6);
	names[n][4] = (char)('0' + n);
	hs[n] = (struct usbhc){ .name = names[n], .ports = 2, .port_reset = port_reset, .open = open_, .control = control,
	                        .input = input, .bulk_open = bulk_open, .bulk = bulk, .bulk_reset = bulk_reset,
	                        .port_state = port_state, .input_stop = input_stop, .poll = poll, .priv = u };
	return &hs[n++];
}
