/* xHCI: USB 3, and on PCs since about 2013 all of USB. The controller knows
 * the devices: each has a slot, with a context that says where it is and
 * what its pipes are. Work goes in through rings, news comes out of one. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "usb.h"

/* capabilities */
#define C_HCS1 0x04
#define C_HCS2 0x08
#define C_HCC1 0x10
#define C_DB   0x14
#define C_RT   0x18
/* operational */
#define O_CMD  0x00
#define O_STS  0x04
#define O_CRCR 0x18
#define O_DCBAAP 0x30
#define O_CONFIG 0x38
#define O_PORT 0x400

#define NTRB  64                        /* a ring: 1 KB, the last one links back */
#define CYCLE 1u
enum { T_NORMAL = 1, T_SETUP, T_DATA, T_STATUS, T_LINK = 6, T_ENABLE = 9, T_DISABLE, T_ADDRESS, T_CONFIGURE, T_EVALUATE,
       T_TRANSFER = 32, T_COMMAND = 33 };

struct trb { volatile ULONG lo, hi, status, ctl; };
struct ring { struct trb *t; int at; ULONG cycle; };

struct slot {
	int id;
	ULONG *in, *out;                    /* the input and the device's context */
	struct ring ep0;
	struct { struct ring r; struct usbin *x; int dci, cur; } pipe[4];      /* cur: the buffer that comes next (usb.h, depth) */
	int npipes, entries;
	struct bulk { struct ring r; int dci; UWORD mps; ULONG from, to, code, left; volatile bool done; } bulk[2];
	int nbulk;
	volatile ULONG code, left;          /* the control pipe's last event */
	volatile bool done;
};

struct xhci {
	volatile UBYTE *cap, *op, *rt, *db;
	int ctx;                            /* words in a context: 8 or 16 */
	ULONG *dcbaa;
	struct ring cmd;
	struct trb *ev;
	int ev_at;
	ULONG ev_cycle;
	struct slot *slots[33];
	volatile ULONG cmd_code, cmd_slot;
	volatile bool cmd_done;
	UBYTE *setup;
	UBYTE *spare;                       /* three pages each, of devices that are gone */
};

static void ring_new(struct ring *r, void *m)
{
	r->t = m;
	r->at = 0;
	r->cycle = CYCLE;
	r->t[NTRB - 1].lo = bus(m);
	r->t[NTRB - 1].ctl = (ULONG)T_LINK << 10 | 2;           /* toggles the cycle */
}

static struct trb *put(struct ring *r, ULONG lo, ULONG hi, ULONG status, ULONG ctl)
{
	struct trb *t = &r->t[r->at];
	t->lo = lo;
	t->hi = hi;
	t->status = status;
	barrier();
	t->ctl = ctl | r->cycle;
	if (++r->at == NTRB - 1) {
		struct trb *l = &r->t[NTRB - 1];
		barrier();
		l->ctl = (l->ctl & ~CYCLE) | (ctl & 0x10) | r->cycle;   /* in the middle of a chain it is part of it */
		r->at = 0;
		r->cycle ^= CYCLE;
	}
	return t;
}

/* ---- events -------------------------------------------------------------------- */
static void arm(struct xhci *x, struct slot *s, int i, int k)         /* k: into which buffer, if there are several */
{
	struct usbin *u = s->pipe[i].x;
	(void)put(&s->pipe[i].r, bus(u->depth > 1 ? deep_buf(u, k) : u->buf), 0, u->size, (ULONG)T_NORMAL << 10 | 1u << 5 | 1u << 2);
	barrier();
	mmio_w(x->db, 4 * (ULONG)s->id, (ULONG)s->pipe[i].dci);
}

static ULONG next_trb(const struct bulk *b, ULONG a)    /* the ring's last one is a link */
{
	a += 16;
	return a == bus(&b->r.t[NTRB - 1]) ? bus(b->r.t) : a;
}

static bool in_td(const struct bulk *b, ULONG a)
{
	for (ULONG t = b->from;; t = next_trb(b, t)) {
		if (t == a)
			return true;
		if (t == b->to)
			return false;
	}
}

static void events(struct xhci *x)
{
	bool any = false;
	for (;;) {
		struct trb *t = &x->ev[x->ev_at];
		ULONG ctl = t->ctl;
		if ((ctl & CYCLE) != x->ev_cycle)
			break;
		barrier();
		any = true;
		ULONG code = t->status >> 24, id = ctl >> 24, type = ctl >> 10 & 0x3F;
		if (type == T_COMMAND) {
			x->cmd_code = code;
			x->cmd_slot = id;
			x->cmd_done = true;
		} else if (type == T_TRANSFER && id < 33 && x->slots[id]) {
			struct slot *s = x->slots[id];
			int dci = (int)(ctl >> 16 & 31);
			if (dci == 1) {
				/* a short data stage reports before the status stage does */
				if (code == 13)
					s->left = t->status & 0xFFFFFF;
				else {
					s->code = code;
					s->done = true;
				}
			} else {
				for (int i = 0; i < s->nbulk; i++) {
					struct bulk *b = &s->bulk[i];
					/* only of the transfer that runs now: a short packet can report twice */
					if (b->dci == dci && !b->done && t->lo >= b->from && t->lo < b->from + 1024 && in_td(b, t->lo)) {
						ULONG left = t->status & 0xFFFFFF;
						for (ULONG a = t->lo; a != b->to; ) {
							a = next_trb(b, a);
							left += ((struct trb *)(uintptr_t)a)->status & 0x1FFFF;
						}
						b->left = left;
						b->code = code;
						b->done = true;
					}
				}
				for (int i = 0; i < s->npipes; i++)
					if (s->pipe[i].dci == dci && s->pipe[i].x) {
						struct usbin *u = s->pipe[i].x;
						if (code == 1 || code == 13) {
							int k = s->pipe[i].cur;
							if (u->depth > 1) {             /* they come in the order they were asked for */
								u->buf = deep_buf(u, k);
								s->pipe[i].cur = (k + 1) % USB_DEEP;
							}
							u->done(u, u->size - (int)(t->status & 0xFFFFFF));
							arm(x, s, i, k);
						}
					}
			}
		}
		if (++x->ev_at == 256) {
			x->ev_at = 0;
			x->ev_cycle ^= CYCLE;
		}
	}
	if (any) {
		mmio_w(x->rt, 0x38, bus(&x->ev[x->ev_at]) | 8);
		mmio_w(x->rt, 0x3C, 0);
	}
}

static void poll(struct usbhc *hc) { events(hc->priv); }

static bool wait_for(struct xhci *x, volatile bool *flag, ULONG ticks)
{
	ULONG t0 = sv.hz_200;
	while (!*flag) {
		ULONG f = arch_irq_save();              /* the timer interrupt looks at the events too */
		events(x);
		arch_irq_restore(f);
		if (sv.hz_200 - t0 > ticks)
			return false;
#if defined(__i386__) || defined(__x86_64__)
		__asm__ volatile("pause");
#else
		__asm__ volatile("yield");
#endif
	}
	return true;
}

static int command(struct xhci *x, ULONG lo, ULONG ctl)     /* the slot, or negative */
{
	x->cmd_done = false;
	barrier();
	(void)put(&x->cmd, lo, 0, 0, ctl);
	barrier();
	mmio_w(x->db, 0, 0);
	if (!wait_for(x, &x->cmd_done, 400) || x->cmd_code != 1)
		return -1;
	return (int)x->cmd_slot;
}

/* ---- devices -------------------------------------------------------------------- */
static ULONG *ctx(const struct xhci *x, ULONG *base, int i) { return base + i * x->ctx; }

static void slot_ctx(struct xhci *x, struct slot *s, const struct usbdev *d)
{
	static const ULONG speeds[4] = { 1, 2, 3, 4 };
	ULONG *c = ctx(x, s->in, 1);
	c[0] = d->route | speeds[d->speed] << 20 | (ULONG)s->entries << 27;
	c[1] = (ULONG)d->root_port << 16;
	if (d->tt_addr && (d->speed == USB_LOW || d->speed == USB_FULL)) {
		const struct usbdev *h = d->parent;     /* the high-speed hub that translates */
		while (h && h->speed != USB_HIGH)
			h = h->parent;
		if (h)
			c[2] = (ULONG)((const struct slot *)h->hcd)->id | (ULONG)d->tt_port << 8;
	}
}

static int open_(struct usbdev *d)
{
	struct xhci *x = d->hc->priv;
	int id = command(x, 0, (ULONG)T_ENABLE << 10);
	if (id < 1 || id > 32)
		return -1;
	UBYTE *m = x->spare;                    /* contexts, the control ring, the slot, the input rings */
	if (m) {
		x->spare = *(UBYTE **)(void *)m;
		memset(m, 0, 4096 * 3);
	} else if (!(m = dma_alloc(4096 * 3)))
		return -1;
	struct slot *s = (struct slot *)(void *)(m + 6144);
	s->id = id;
	s->entries = 1;
	s->out = (ULONG *)(void *)m;
	s->in = (ULONG *)(void *)(m + 2048);
	ring_new(&s->ep0, m + 4096 + 1024);
	for (int i = 0; i < 4; i++)
		s->pipe[i].r.t = (struct trb *)(void *)(m + 8192 + 1024 * i);
	d->hcd = s;
	x->slots[id] = s;
	x->dcbaa[2 * id] = bus(s->out);

	s->in[1] = 3;                           /* the slot and the control pipe */
	slot_ctx(x, s, d);
	ULONG *e = ctx(x, s->in, 2);
	e[1] = 3u << 1 | 4u << 3 | (ULONG)d->mps0 << 16;
	e[2] = bus(s->ep0.t) | CYCLE;
	e[4] = 8;
	if (command(x, bus(s->in), (ULONG)T_ADDRESS << 10 | (ULONG)id << 24) < 0)
		return -1;
	d->addr = (UBYTE)(ctx(x, s->out, 0)[3] & 0xFF);
	usb_wait(5);
	return 0;
}

static void close_(struct usbdev *d)
{
	struct xhci *x = d->hc->priv;
	struct slot *s = d->hcd;
	if (!s)
		return;
	(void)command(x, 0, (ULONG)T_DISABLE << 10 | (ULONG)s->id << 24);
	ULONG f = arch_irq_save();
	x->slots[s->id] = NULL;
	x->dcbaa[2 * s->id] = 0;
	arch_irq_restore(f);
	for (int i = 0; i < s->nbulk; i++)
		usb_page_free(s->bulk[i].r.t);
	d->hcd = NULL;
	UBYTE *m = (UBYTE *)(void *)s->out;
	*(UBYTE **)(void *)m = x->spare;
	x->spare = m;
}

static void input_stop(struct usbin *u)                 /* close_ does the rest */
{
	struct slot *s = u->dev->hcd;
	ULONG f = arch_irq_save();
	for (int i = 0; s && i < s->npipes; i++)
		if (s->pipe[i].x == u)
			s->pipe[i].x = NULL;
	arch_irq_restore(f);
}

static int mps_changed(struct usbdev *d)
{
	struct xhci *x = d->hc->priv;
	struct slot *s = d->hcd;
	s->in[0] = 0;
	s->in[1] = 2;
	ULONG *e = ctx(x, s->in, 2);
	e[1] = 3u << 1 | 4u << 3 | (ULONG)d->mps0 << 16;
	return command(x, bus(s->in), (ULONG)T_EVALUATE << 10 | (ULONG)s->id << 24);
}

static int is_hub(struct usbdev *d, int ports, int think)
{
	struct xhci *x = d->hc->priv;
	struct slot *s = d->hcd;
	s->in[0] = 0;
	s->in[1] = 1;
	slot_ctx(x, s, d);
	ULONG *c = ctx(x, s->in, 1);
	c[0] |= 1u << 26;
	c[1] |= (ULONG)ports << 24;
	if (d->speed == USB_HIGH)
		c[2] |= (ULONG)think << 16;
	return command(x, bus(s->in), (ULONG)T_CONFIGURE << 10 | (ULONG)s->id << 24);
}

static int control(struct usbdev *d, const UBYTE q[8], void *data, int len)
{
	struct xhci *x = d->hc->priv;
	struct slot *s = d->hcd;
	bool in = q[0] & 0x80;
	ULONG lo, hi;

	memcpy(&lo, q, 4);
	memcpy(&hi, q + 4, 4);
	s->done = false;
	s->left = 0;
	barrier();
	(void)put(&s->ep0, lo, hi, 8, (ULONG)T_SETUP << 10 | 1u << 6 | (len ? in ? 3u << 16 : 2u << 16 : 0));
	if (len)
		(void)put(&s->ep0, bus(data), 0, (ULONG)len, (ULONG)T_DATA << 10 | (in ? 1u << 16 : 0) | 1u << 2);
	(void)put(&s->ep0, 0, 0, 0, (ULONG)T_STATUS << 10 | (in && len ? 0 : 1u << 16) | 1u << 5);
	barrier();
	mmio_w(x->db, 4 * (ULONG)s->id, 1);
	if (wait_for(x, &s->done, 400) && s->code == 1)
		return len - (int)s->left;

	/* halted: reset the pipe and move it to where the ring goes on */
	(void)command(x, 0, 14u << 10 | 1u << 16 | (ULONG)s->id << 24);
	(void)command(x, bus(&s->ep0.t[s->ep0.at]) | s->ep0.cycle, 16u << 10 | 1u << 16 | (ULONG)s->id << 24);
	return -1;
}

static int input(struct usbin *u)
{
	struct usbdev *d = u->dev;
	struct xhci *x = d->hc->priv;
	struct slot *s = d->hcd;
	if (s->npipes == 4)
		return -1;
	int i = s->npipes, dci = 2 * u->ep + 1, iv = 3;
	if (d->speed == USB_HIGH || d->speed == USB_SUPER)
		iv = u->interval ? u->interval - 1 : 3;         /* 2^n eighths of a millisecond */
	else
		while (iv < 10 && 1 << (iv + 1) <= u->interval * 8)
			iv++;
	ring_new(&s->pipe[i].r, s->pipe[i].r.t);
	s->pipe[i].x = u;
	s->pipe[i].dci = dci;
	if (dci > s->entries)
		s->entries = dci;
	s->in[0] = 0;
	s->in[1] = 1u | 1u << dci;
	slot_ctx(x, s, d);
	ULONG *e = ctx(x, s->in, dci + 1);
	memset(e, 0, (size_t)x->ctx * 4);
	e[0] = (ULONG)iv << 16;
	e[1] = 3u << 1 | 7u << 3 | (ULONG)u->mps << 16;         /* interrupt, in */
	e[2] = bus(s->pipe[i].r.t) | CYCLE;
	e[4] = u->mps | (ULONG)u->mps << 16;
	if (command(x, bus(s->in), (ULONG)T_CONFIGURE << 10 | (ULONG)s->id << 24) < 0)
		return -1;
	s->npipes++;
	s->pipe[i].cur = 0;
	for (int k = 0; k < (u->depth > 1 ? USB_DEEP : 1); k++)
		arm(x, s, i, k);
	return 0;
}

static int bulk_config(struct usbdev *d, struct bulk *b, bool again)
{
	struct xhci *x = d->hc->priv;
	struct slot *s = d->hcd;
	if (b->dci > s->entries)
		s->entries = b->dci;
	s->in[0] = again ? 1u << b->dci : 0;            /* dropped and added: its toggle starts at 0 */
	s->in[1] = 1u | 1u << b->dci;
	slot_ctx(x, s, d);
	ULONG *e = ctx(x, s->in, b->dci + 1);
	memset(e, 0, (size_t)x->ctx * 4);
	e[1] = 3u << 1 | (b->dci & 1 ? 6u : 2u) << 3 | (ULONG)b->mps << 16;
	e[2] = bus(&b->r.t[b->r.at]) | b->r.cycle;
	e[4] = 3072;                                    /* the average transfer, a hint */
	return command(x, bus(s->in), (ULONG)T_CONFIGURE << 10 | (ULONG)s->id << 24);
}

static int bulk_open(struct usbbulk *p)
{
	struct usbdev *d = p->dev;
	struct slot *s = d->hcd;
	bool in = p->ep & 0x80;
	void *m = s->nbulk < 2 ? usb_page() : NULL;
	if (!m)
		return -1;
	struct bulk *b = &s->bulk[s->nbulk];
	ring_new(&b->r, m);
	b->dci = 2 * (p->ep & 15) + (in ? 1 : 0);
	b->done = true;
	b->mps = p->mps;
	if (bulk_config(d, b, false) < 0)
		return -1;
	p->hcd = b;
	s->nbulk++;
	return 0;
}

/* Move the pipe to where its ring goes on; how: 14 after a halt, 15 to stop it. */
static void bulk_restart(struct usbbulk *p, ULONG how)
{
	struct xhci *x = p->dev->hc->priv;
	struct slot *s = p->dev->hcd;
	struct bulk *b = p->hcd;
	ULONG where = (ULONG)b->dci << 16 | (ULONG)s->id << 24;
	(void)command(x, 0, how << 10 | where);
	(void)command(x, bus(&b->r.t[b->r.at]) | b->r.cycle, 16u << 10 | where);
}

static void bulk_reset(struct usbbulk *p) { (void)bulk_config(p->dev, p->hcd, true); }

static int bulk(struct usbbulk *p, void *data, int len, ULONG ms)
{
	struct xhci *x = p->dev->hc->priv;
	struct slot *s = p->dev->hcd;
	struct bulk *b = p->hcd;
	ULONG a = bus(data), left = (ULONG)len;
	b->from = bus(&b->r.t[b->r.at]);
	b->to = b->from;
	/* a piece may not cross a 64 KB boundary */
	ULONG k = 0x10000 - (a & 0xFFFF);
	if (k < left)
		b->to = next_trb(b, b->from);
	else
		k = left;
	b->done = false;
	barrier();
	while (left) {
		left -= k;
		ULONG packets = (left + p->mps - 1) / p->mps;
		(void)put(&b->r, a, 0, k | (packets > 31 ? 31 : packets) << 17,
		          (ULONG)T_NORMAL << 10 | 1u << 2 | (left ? 1u << 4 : 1u << 5));
		a += k;
		k = left;
	}
	barrier();
	mmio_w(x->db, 4 * (ULONG)s->id, (ULONG)b->dci);
	if (!wait_for(x, &b->done, ms / 5 + 1)) {
		b->done = true;
		bulk_restart(p, 15);
		return -1;
	}
	if (b->code == 1 || b->code == 13)
		return len - (int)b->left;
	bulk_restart(p, 14);
	return b->code == 6 ? USB_STALL : -1;
}

static int port_state(struct usbhc *hc, int port)
{
	struct xhci *x = hc->priv;
	ULONG r = O_PORT + 16 * (ULONG)(port - 1), st = mmio_r(x->op, r);
	if (st & 1u << 17)
		mmio_w(x->op, r, (st & 0x0E00C3E0u) | 1u << 17);
	return (int)(st & 1) | (int)(st >> 16 & 2);
}

static int port_reset(struct usbhc *hc, int port)
{
	struct xhci *x = hc->priv;
	ULONG r = O_PORT + 16 * (ULONG)(port - 1), st = mmio_r(x->op, r);
	if (!(st & 1))
		return -1;
	if (!(st & 2)) {                                /* USB 2: a reset enables it; USB 3 ports do that themselves */
		mmio_w(x->op, r, (st & 0x0E00C3E0u) | 1u << 4);
		for (int i = 0; i < 100 && !(mmio_r(x->op, r) & 1u << 21); i++)
			usb_wait(5);
	}
	st = mmio_r(x->op, r);
	mmio_w(x->op, r, (st & 0x0E00C3E0u) | 0x00FE0000u);     /* the change bits */
	usb_wait(20);
	st = mmio_r(x->op, r);
	if (!(st & 2))
		return -1;
	switch (st >> 10 & 15) {
	case 1: return USB_FULL;
	case 2: return USB_LOW;
	case 3: return USB_HIGH;
	default: return USB_SUPER;
	}
}

#ifndef __arm__
struct usbhc *xhci_probe(const struct pcidev *d)
{
	ULONG size, a = pci_bar(d, 0, NULL, &size);
	volatile UBYTE *c = a ? mmu_map_io(a, size > 0x10000 ? 0x10000 : size) : NULL;
	if (!c)
		return NULL;
	pci_enable(d, PCI_CMD_MEM | PCI_CMD_MASTER);
	return xhci_mmio(c);
}
#endif

/* A controller at c, its registers mapped (a PCI card's, or the Pi 5's in RP1, gem4pi); DMA addresses are bus(). */
struct usbhc *xhci_mmio(volatile UBYTE *c)
{
	static struct xhci xs[4];
	static struct usbhc hs[4];
	static char names[4][8];
	static int n;
	if (n == 4)
		return NULL;
	struct xhci *x = &xs[n];
	ULONG h1 = mmio_r(c, C_HCS1), h2 = mmio_r(c, C_HCS2), cc = mmio_r(c, C_HCC1);
	x->cap = c;
	x->op = c + (mmio_r(c, 0) & 0xFF);
	x->db = c + (mmio_r(c, C_DB) & ~3u);
	x->rt = c + (mmio_r(c, C_RT) & ~31u);
	x->ctx = cc & 4 ? 16 : 8;

	for (ULONG e = (cc >> 16) * 4; e; ) {           /* the extended capabilities: take it from the BIOS */
		ULONG v = mmio_r(c, e);
		if ((v & 0xFF) == 1) {
			mmio_w(c, e, v | 1u << 24);
			for (int i = 0; i < 100 && (mmio_r(c, e) & 1u << 16); i++)
				usb_wait(10);
			mmio_w(c, e + 4, (mmio_r(c, e + 4) & 0x000E1FEEu) | 0xE0000000u);       /* no more SMIs */
		}
		ULONG next = v >> 8 & 0xFF;
		e = next ? e + next * 4 : 0;
	}
	mmio_w(x->op, O_CMD, mmio_r(x->op, O_CMD) & ~1u);
	for (int i = 0; i < 20 && !(mmio_r(x->op, O_STS) & 1); i++)
		usb_wait(2);
	mmio_w(x->op, O_CMD, 2);                        /* reset */
	for (int i = 0; i < 200 && ((mmio_r(x->op, O_CMD) & 2) || (mmio_r(x->op, O_STS) & 0x800)); i++)
		usb_wait(5);
	if (mmio_r(x->op, O_STS) & 0x800)
		return NULL;

	x->dcbaa = dma_alloc(4096);                     /* and the command ring, the event segment table */
	x->ev = dma_alloc(4096);
	if (!x->dcbaa || !x->ev)
		return NULL;
	int slots = (int)(h1 & 0xFF), pages = (int)((h2 >> 21 & 31) << 5 | h2 >> 27);
	if (slots > 32)
		slots = 32;
	if (pages) {                                    /* memory for the controller itself */
		ULONG *list = dma_alloc(4096);
		if (!list || pages > 512)
			return NULL;
		for (int i = 0; i < pages; i++) {
			void *p = dma_alloc(4096);
			if (!p) {
				kprintf("xhci: %d pages wanted, no memory\n", pages);
				return NULL;
			}
			list[2 * i] = bus(p);
		}
		x->dcbaa[0] = bus(list);
	}
	ring_new(&x->cmd, (UBYTE *)x->dcbaa + 1024);
	ULONG *erst = (ULONG *)(void *)((UBYTE *)x->dcbaa + 2048);
	erst[0] = bus(x->ev);
	erst[2] = 256;
	x->ev_cycle = CYCLE;
	barrier();
	mmio_w(x->op, O_CONFIG, (ULONG)slots);
	mmio_w(x->op, O_DCBAAP, bus(x->dcbaa));
	mmio_w(x->op, O_DCBAAP + 4, 0);
	mmio_w(x->op, O_CRCR, bus(x->cmd.t) | CYCLE);
	mmio_w(x->op, O_CRCR + 4, 0);
	mmio_w(x->rt, 0x28, 1);                         /* one segment of events */
	mmio_w(x->rt, 0x38, bus(x->ev) | 8);
	mmio_w(x->rt, 0x3C, 0);
	mmio_w(x->rt, 0x30, bus(erst));
	mmio_w(x->rt, 0x34, 0);
	mmio_w(x->op, O_CMD, 1);                        /* run; interrupts stay off */
	usb_wait(5);

	int ports = (int)(h1 >> 24);
	for (int p = 0; p < ports; p++) {
		ULONG r = O_PORT + 16 * (ULONG)p, st = mmio_r(x->op, r);
		if (!(st & 0x200))
			mmio_w(x->op, r, (st & 0x0E00C1E0u) | 0x200);   /* power */
	}
	memcpy(names[n], "xhci0", 6);
	names[n][4] = (char)('0' + n);
	hs[n] = (struct usbhc){ .name = names[n], .ports = ports, .port_reset = port_reset, .open = open_,
	                        .mps_changed = mps_changed, .is_hub = is_hub, .control = control, .input = input, .bulk_open = bulk_open, .bulk = bulk, .bulk_reset = bulk_reset,
	                        .port_state = port_state, .input_stop = input_stop, .close = close_, .poll = poll, .priv = x };
	return &hs[n++];
}
