/* USB keyboards, mice, joysticks and disks, directly on the PC or behind hubs.
 *
 * At start-up the controllers are taken over from the PC's BIOS, whose own
 * driver may have made these devices look like PS/2 ones until then, and the
 * devices that are plugged in are set up. After that the timer interrupt
 * looks for new reports 200 times a second. What is plugged in or unplugged later
 * is noticed by usb_work, four times a second; only disks and network cards have to
 * be there at the start. Boot word "nousb": hands off, the BIOS goes on.
 *
 * Devices are used in their boot protocol: fixed reports, no descriptors to
 * interpret. Every keyboard and mouse a PC's BIOS can use has it. Joysticks
 * and pads have none: gamepad.c reads their report descriptor. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/panic.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "usb.h"

#define NHC  16
#define NDEV 32
#define NIN  16

static struct usbhc *hcs[NHC];
static int nhc;
static struct usbdev devs[NDEV];         /* hc NULL: free */
static struct usbin ins[NIN];            /* dev NULL: free */
static UBYTE *pages[NIN];                /* the bigger buffers of these; they stay with the place */
static bool running;                     /* the start is over: usb_work looks after the ports */
static UBYTE *scratch;                  /* a page for the control transfers' data */

void usb_wait(int ms)
{
	ULONG t0 = sv.hz_200, n = (ULONG)(ms + 4) / 5 + 1;
	while (sv.hz_200 - t0 < n)
#if defined(__i386__) || defined(__x86_64__)
		__asm__ volatile("pause");
#else
		__asm__ volatile("yield");
#endif
}

/* The memory below 640 KB is short, and a pad may be plugged in a hundred times: pages are used again. */
static void *spare;
void *usb_page(void)
{
	void **p = spare;
	if (!p)
		return dma_alloc(4096);
	spare = *p;
	return memset(p, 0, 4096);
}
void usb_page_free(void *p) { *(void **)p = spare; spare = p; }

void usb_add(struct usbhc *hc)
{
	if (nhc < NHC)
		hcs[nhc++] = hc;
}

void usb_poll(void)
{
	for (int i = 0; i < nhc; i++)
		hcs[i]->poll(hcs[i]);
}

/* ---- control transfers ------------------------------------------------------- */
int usb_request(struct usbdev *d, UBYTE type, UBYTE req, UWORD value, UWORD index, void *data, int len)
{
	const UBYTE s[8] = { type, req, (UBYTE)value, (UBYTE)(value >> 8), (UBYTE)index, (UBYTE)(index >> 8),
	                     (UBYTE)len, (UBYTE)(len >> 8) };
	int r = -1;
	if (d->gone)
		return -1;
	for (int i = 0; i < 3 && r < 0; i++) {
		if (len && data && !(type & 0x80))      /* going out */
			memcpy(scratch, data, (size_t)len);
		r = d->hc->control(d, s, len ? scratch : NULL, len);
		if (r < 0)
			usb_wait(10);
	}
	if (r > 0 && data && (type & 0x80))
		memcpy(data, scratch, (size_t)r);
	return r;
}

static int descriptor(struct usbdev *d, int type, void *p, int len)
{
	return usb_request(d, 0x80, 6, (UWORD)(type << 8), 0, p, len);
}

/* ---- keyboards ------------------------------------------------------------------ */
/* HID usage to set 1 code; the top bit marks an extended (E0) key. */
static const UBYTE hid2set1[0x88] = {
	[0x04] = 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,        /* a-m */
	0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,                 /* n-z */
	0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,                                   /* 1-0 */
	0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35,
	0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,                 /* Caps, F1-F12 */
	0x80 | 0x37, 0x46, 0,                                                                         /* Print, Scroll, Pause */
	0x80 | 0x52, 0x80 | 0x47, 0x80 | 0x49, 0x80 | 0x53, 0x80 | 0x4F, 0x80 | 0x51,                 /* Ins Home PgUp Del End PgDn */
	0x80 | 0x4D, 0x80 | 0x4B, 0x80 | 0x50, 0x80 | 0x48,                                           /* right left down up */
	0x45, 0x80 | 0x35, 0x37, 0x4A, 0x4E, 0x80 | 0x1C,                                             /* Num / * - + Enter */
	0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52, 0x53,                             /* 1-9 0 . */
	0x56,                                                                                         /* the ISO key */
	0x80 | 0x5D,
	[0x87] = 0x73,                                                                                /* Brazil */
};
static const UBYTE mod2set1[8] = { 0x1D, 0x2A, 0x38, 0x80 | 0x5B, 0x80 | 0x1D, 0x36, 0x80 | 0x38, 0x80 | 0x5C };

static void key(UBYTE c, bool released)
{
	if (c)
		pc_key(c & 0x7F, c & 0x80, released);
}

static bool has(const UBYTE *r, UBYTE k)
{
	for (int i = 2; i < 8; i++)
		if (r[i] == k)
			return true;
	return false;
}

static void keyboard(struct usbin *x, int len)
{
	const UBYTE *r = x->buf;
	if (len < 8 || r[2] == 1)               /* too many keys at once */
		return;
	for (int i = 0; i < 8; i++)
		if ((r[0] ^ x->last[0]) & 1 << i)
			key(mod2set1[i], !(r[0] & 1 << i));
	for (int i = 2; i < 8; i++)
		if (x->last[i] > 3 && x->last[i] < sizeof hid2set1 && !has(r, x->last[i]))
			key(hid2set1[x->last[i]], true);
	for (int i = 2; i < 8; i++)
		if (r[i] > 3 && r[i] < sizeof hid2set1 && !has(x->last, r[i]))
			key(hid2set1[r[i]], false);
	memcpy(x->last, r, 8);
}

void bios_wheel(int right, int down);           /* kernel/kbd.c */

static void mouse(struct usbin *x, int len)
{
	const UBYTE *r = x->buf;
	if (len >= 3)                           /* bit 0 left, bit 1 right, y down; the IKBD has them swapped */
		bios_mouse((r[0] & 1) << 1 | (r[0] >> 1 & 1), (signed char)r[1], (signed char)r[2]);
	if (len >= 4)                           /* most send the wheel after that; up is positive */
		for (int z = (signed char)r[3], n = 0; z && n < 4; z += z < 0 ? 1 : -1, n++)
			bios_wheel(0, -z);
}

/* ---- devices ---------------------------------------------------------------------- */
static bool attach(struct usbhc *hc, struct usbdev *parent, int port, int speed);
static void drop(struct usbdev *d);

static struct usbdev *at_port(const struct usbhc *hc, const struct usbdev *parent, int port)
{
	for (struct usbdev *d = devs; d < &devs[NDEV]; d++)
		if (d->hc == hc && d->parent == parent && d->port == port && !d->gone)
			return d;
	return NULL;
}

static void root_port(struct usbhc *hc, int port)       /* something is there: start it. Some need a second try */
{
	for (int i = 0; i < 2; i++) {
		int speed = hc->port_reset(hc, port);
		if (speed < 0 || attach(hc, NULL, port, speed))
			return;
	}
}

static void hub_port(struct usbdev *d, int p, bool first)
{
	bool super = d->speed == USB_SUPER;
	UBYTE st[4];
	if (usb_request(d, 0xA3, 0, 0, (UWORD)p, st, 4) < 4)
		return;
	static const UBYTE clear[8] = { 16, 17, 18, 19, 20, 29, 25, 26 };       /* the last three: USB 3 */
	for (int i = 0; i < (super ? 8 : 5); i++)
		if (st[2] & 1 << i)
			(void)usb_request(d, 0x23, 1, clear[i], (UWORD)p, NULL, 0);
	bool there = st[0] & 1, changed = first || (st[2] & 1);
	struct usbdev *old = at_port(d->hc, d, p);
	if (old && (changed || !there))
		drop(old);
	if (!there || !changed)
		return;
	if (!first)
		usb_wait(100);                          /* the plug settles */
	for (int k = 0; k < 2; k++) {
		if (usb_request(d, 0x23, 3, 4, (UWORD)p, NULL, 0) < 0)      /* reset */
			return;
		int i;
		for (i = 0; i < 20; i++) {
			usb_wait(10);
			if (usb_request(d, 0xA3, 0, 0, (UWORD)p, st, 4) == 4 && !(st[0] & 0x10) && (st[0] & 2))
				break;
		}
		(void)usb_request(d, 0x23, 1, 20, (UWORD)p, NULL, 0);       /* clear: reset done */
		if (i == 20)
			return;
		usb_wait(20);
		if (attach(d->hc, d, p, super ? USB_SUPER : st[1] & 2 ? USB_LOW : st[1] & 4 ? USB_HIGH : USB_FULL))
			return;
	}
}

static bool start_input(struct usbdev *d, const UBYTE *ep, void (*done)(struct usbin *, int), int size)
{
	int i;
	for (i = 0; i < NIN && ins[i].dev; i++)
		;
	if (i == NIN)
		return false;
	struct usbin *x = &ins[i];
	struct usbin n = { .dev = d, .ep = ep[2] & 15, .mps = (UWORD)((ep[4] | ep[5] << 8) & 0x7FF),
	                   .interval = ep[6], .buf = scratch + 2048 + 64 * i, .done = done, .depth = 1 };
	if (n.mps > 64)
		n.mps = 64;
	n.size = n.mps;
	bool deep = done == gamepad_in;
	if ((size > n.mps || deep) && !pages[i])
		pages[i] = dma_alloc(4096);
	if (size > n.mps) {
		if (!pages[i] || size > 4096)
			return false;
		n.buf = pages[i];
		n.size = (UWORD)size;
	} else if (deep && pages[i]) {
		n.depth = USB_DEEP;
		n.buf = n.deep = pages[i];
	}
	*x = n;
	if (d->hc->input(x) >= 0)
		return true;
	x->dev = NULL;
	return false;
}

static void hub_change(struct usbin *x, int len)        /* one bit for each port; bit 0 is the hub itself */
{
	x->dev->changed |= (UWORD)((len > 0 ? x->buf[0] : 0) | (len > 1 ? x->buf[1] << 8 : 0));
}

static void hub(struct usbdev *d, const UBYTE *c, int n)
{
	UBYTE h[16];
	bool super = d->speed == USB_SUPER;
	int got = usb_request(d, 0xA0, 6, super ? 0x2A00 : 0x2900, 0, h, super ? 12 : 9);
	if (got < 7 || d->depth >= 5)
		return;
	int ports = h[2] > 15 ? 15 : h[2];
	if (d->hc->is_hub && d->hc->is_hub(d, ports, h[3] >> 5 & 3) < 0)
		return;
	if (super)
		(void)usb_request(d, 0x20, 12, d->depth, 0, NULL, 0);       /* SET_HUB_DEPTH */
	for (int p = 1; p <= ports; p++)
		(void)usb_request(d, 0x23, 3, 8, (UWORD)p, NULL, 0);        /* power on */
	usb_wait(h[5] * 2 + 100);
	for (int p = 1; p <= ports; p++)
		hub_port(d, p, true);
	if (d->hc->input_stop)                          /* from now on it says itself when a port changes */
		for (int i = 0; i + 1 < n && c[i] >= 2 && i + c[i] <= n; i += c[i])
			if (c[i + 1] == 5 && c[i] >= 7 && (c[i + 2] & 0x80) && (c[i + 3] & 3) == 3) {
				(void)start_input(d, c + i, hub_change, 0);
				break;
			}
}

/* Unplugged, and with a hub all that was behind it. */
static void drop(struct usbdev *d)
{
	struct usbhc *hc = d->hc;
	for (struct usbdev *e = devs; e < &devs[NDEV]; e++)
		if (e->hc && e->parent == d && !e->gone)
			drop(e);
	kprintf("usb: %s port %d%s: unplugged\n", hc->name, d->port, d->parent ? " of a hub" : "");
	for (struct usbin *x = ins; x < &ins[NIN]; x++) {
		if (x->dev != d)
			continue;
		hc->input_stop(x);
		static UBYTE none[8];
		ULONG f = arch_irq_save();
		x->buf = none;
		if (x->done == keyboard)                /* what was held down is let go */
			keyboard(x, 8);
		else if (x->done == mouse)
			bios_mouse(0, 0, 0);
		x->dev = NULL;
		arch_irq_restore(f);
	}
	gamepad_gone(d);
	usbnet_gone(d);
	usbaudio_gone(d);
	if (d->stays) {
		d->gone = true;
		return;
	}
	if (hc->close)
		hc->close(d);
	d->hc = NULL;
}

static bool may_wait(void)                      /* the clock must run on: with interrupts off usb_wait never ends */
{
#if defined(__x86_64__)
	unsigned long long f;
	__asm__ volatile("pushf; pop %0" : "=r"(f));
	return f & 0x200;
#elif defined(__i386__)
	ULONG f;
	__asm__ volatile("pushf; pop %0" : "=r"(f));
	return f & 0x200;
#else
	return true;
#endif
}

void usb_work(void)
{
	static bool inside;
	static ULONG looked;
	if (!running || inside || sv.hz_200 - looked < 50 || !may_wait())
		return;
	inside = true;
	for (int i = 0; i < nhc; i++) {
		struct usbhc *hc = hcs[i];
		if (!hc->port_state || !hc->input_stop)
			continue;
		for (int port = 1; port <= hc->ports; port++) {
			int st = hc->port_state(hc, port);
			struct usbdev *old = at_port(hc, NULL, port);
			if (old && st != 1)
				drop(old);
			if (st == 3) {
				usb_wait(100);          /* the plug settles */
				root_port(hc, port);
			}
		}
	}
	for (struct usbdev *d = devs; d < &devs[NDEV]; d++)
		if (d->hc && !d->gone && d->changed) {
			ULONG f = arch_irq_save();
			UWORD c = d->changed;
			d->changed = 0;
			arch_irq_restore(f);
			for (int p = 1; p < 16 && d->hc; p++)
				if (c & 1 << p)
					hub_port(d, p, false);
		}
	looked = sv.hz_200;
	inside = false;
}

static bool setup(struct usbdev *d)               /* false: it didn't answer */
{
	UBYTE dd[18];
	static UBYTE c[512];
	int n = descriptor(d, 1, dd, 18);
	if (n < 18) {
		kprintf("usb: no description from %s port %d (%d)\n", d->hc->name, d->port, n);
		return false;
	}
	ULONG id = (ULONG)(dd[8] | dd[9] << 8) << 16 | dd[10] | (ULONG)dd[11] << 8;
	n = descriptor(d, 2, c, 9);
	if (n < 9) {
		kprintf("usb: %04lx:%04lx does not say what it can do (%d)\n", id >> 16, id & 0xFFFF, n);
		return false;
	}
	int total = c[2] | c[3] << 8;
	if (total > (int)sizeof c)
		total = sizeof c;
	n = descriptor(d, 2, c, total);
	if (n < 9 || usb_request(d, 0, 9, c[5], 0, NULL, 0) < 0) {          /* SET_CONFIGURATION */
		kprintf("usb: %04lx:%04lx can't be switched on\n", id >> 16, id & 0xFFFF);
		return false;
	}
	usb_wait(5);
	if (dd[4] == 9) {
		kprintf("usb: hub %04x:%04x\n", dd[8] | dd[9] << 8, dd[10] | dd[11] << 8);
		static UBYTE hc[256];                   /* c is used again for what is behind it */
		int len = n > (int)sizeof hc ? (int)sizeof hc : n;
		memcpy(hc, c, (size_t)len);
		hub(d, hc, len);
		return true;
	}
	if (!running && usbnet_start(d, c, n, id)) {    /* a network card: usbnet.c */
		d->stays = true;
		return true;
	}
	if (usbaudio_start(d, c, n, id))                /* a sound card: usbaudio.c; it may come again */
		return true;
	void (*done)(struct usbin *, int) = NULL;
	int intf = 0;
	bool disk = false, used = false;
	int kind = dd[4], pad = 0;              /* pad: a HID interface that may be a stick (its report descriptor's size), or -1 */
	const UBYTE *in = NULL, *out = NULL;
	for (int i = 0; i + 1 < n && c[i] >= 2; i += c[i]) {
		const UBYTE *p = c + i;
		if (i + p[0] > n)
			break;
		if (p[1] == 4 && p[0] >= 9) {           /* an interface: HID, boot, keyboard or mouse */
			intf = p[2];
			if (!kind)
				kind = p[5];
			done = p[3] || p[5] != 3 || p[6] != 1 ? NULL : p[7] == 1 ? keyboard : p[7] == 2 ? mouse : NULL;
			/* not a boot keyboard or mouse: a joystick, perhaps (gamepad.c); an Xbox 360 pad is not HID */
			pad = !p[3] && !done && p[5] == 3 ? 1 : !p[3] && p[5] == 0xFF && p[6] == 0x5D && p[7] == 1 ? PAD_360 :
			      !p[3] && !p[2] && p[5] == 0xFF && p[6] == 0x47 && p[7] == 0xD0 ? PAD_GIP : 0;
			/* a disk: SCSI commands, bulk-only; the first of its settings has it */
			disk = !p[3] && p[5] == 8 && (p[6] == 6 || p[6] == 5 || p[6] == 2) && p[7] == 0x50;
			in = out = NULL;
		} else if (p[1] == 0x21 && p[0] >= 9 && pad > 0 && p[6] == 0x22) {
			pad = p[7] | p[8] << 8;
		} else if (p[1] == 5 && p[0] >= 7 && pad == PAD_GIP && (p[3] & 3) == 3) {
			if (p[2] & 0x80)
				in = p;
			else
				out = p;
			if (in && out) {
				if (gamepad_start(d, intf, pad, dd) && start_input(d, in, gamepad_in, 0)) {
					gamepad_greet(d, out);
					used = true;
				}
				pad = 0;
			}
		} else if (p[1] == 5 && p[0] >= 7 && pad && (p[2] & 0x80) && (p[3] & 3) == 3) {
			if (pad != 1 && gamepad_start(d, intf, pad, dd) && start_input(d, p, gamepad_in, 0))
				used = true;
			pad = 0;
		} else if (p[1] == 5 && p[0] >= 7 && disk && (p[3] & 3) == 2) {
			if (p[2] & 0x80)
				in = p;
			else
				out = p;
			if (in && out) {
				if (running)
					kprintf("usb: a disk: it can be used after the next start\n");
				else {
					d->stays = true;
					usb_storage(d, intf, in, out);
				}
				disk = false;
				used = true;
			}
		} else if (p[1] == 5 && p[0] >= 7 && done && (p[2] & 0x80) && (p[3] & 3) == 3) {
			int size = 0;
			if (done == mouse && trackpad_known((UWORD)(id >> 16), (UWORD)id)) {
				/* its fingers come on endpoint 81, which need not be the one the mouse is on */
				const UBYTE *f = NULL;
				for (int k = 0; k + 1 < n && c[k] >= 2 && k + c[k] <= n; k += c[k])
					if (c[k + 1] == 5 && c[k + 2] == 0x81)
						f = c + k;
				/* the mouse's channel is read as well, as Linux does: without that the fingers' says nothing */
				if (f && f != p && start_input(d, p, trackpad_mouse, 0))
					size = trackpad_start(d);
				kprintf("usb: trackpad: interface %d, mouse on %02x, fingers on %02x (%d bytes): %d\n", intf, p[2], f ? f[2] : 0,
				        f ? f[4] | f[5] << 8 : 0, size);
				if (f && f != p) {
					if (size > 0)
						(void)start_input(d, f, trackpad_in, size);
					done = NULL;
					used = true;
					continue;
				}
				size = 0;
			}
			if (!size) {
				(void)usb_request(d, 0x21, 11, 0, (UWORD)intf, NULL, 0);    /* SET_PROTOCOL: boot */
				(void)usb_request(d, 0x21, 10, 0, (UWORD)intf, NULL, 0);    /* SET_IDLE: only changes */
			}
			bool ok = start_input(d, p, size ? trackpad_in : done, size);
			kprintf("usb: %s %04x:%04x on %s%s\n", size ? "trackpad" : done == mouse ? "mouse" : "keyboard",
				dd[8] | dd[9] << 8, dd[10] | dd[11] << 8, d->hc->name, ok ? "" : ", not started");
			done = NULL;
			used = true;
		}
	}
	if (!used)
		kprintf("usb: %04lx:%04lx, class %02x, on %s: nothing for it here\n", id >> 16, id & 0xFFFF, kind, d->hc->name);
	return true;
}

static bool answers(struct usbhc *hc, struct usbdev *d)
{
	static UBYTE last[NHC];
	int h;
	for (h = 0; h < nhc && hcs[h] != hc; h++)
		;
	if (hc->open(d) < 0)
		return false;
	UBYTE dd[8];
	int got = -1;
	for (int i = 0; i < 3 && got < 8; i++) {        /* some are not ready at once */
		if (i)
			usb_wait(100);
		got = descriptor(d, 1, dd, 8);
	}
	if (got < 8) {
		kprintf("usb: the device on %s port %d (speed %d) does not answer (%d)\n", hc->name, d->port, d->speed, got);
		return false;
	}
	if (d->speed != USB_SUPER && dd[7] != d->mps0 && dd[7] >= 8) {
		d->mps0 = dd[7];
		if (hc->mps_changed && hc->mps_changed(d) < 0)
			return false;
	}
	if (!d->addr) {
		UBYTE a = last[h];
		bool used;
		do {                                            /* the next one that is free, round and round */
			a = a % 127 + 1;
			used = false;
			for (int i = 0; i < NDEV; i++)
				used |= devs[i].hc == hc && devs[i].addr == a;
		} while (used);
		last[h] = a;
		if (usb_request(d, 0, 5, a, 0, NULL, 0) < 0)                /* SET_ADDRESS */
			return false;
		d->addr = a;
		usb_wait(5);
	}
	return setup(d);
}

static bool attach(struct usbhc *hc, struct usbdev *parent, int port, int speed)
{
	static const UWORD first[4] = { 8, 8, 64, 512 };
	struct usbdev *d;
	for (d = devs; d < &devs[NDEV] && d->hc; d++)
		;
	if (d == &devs[NDEV])
		return true;                                    /* no room: another try doesn't help */
	*d = (struct usbdev){ .hc = hc, .parent = parent, .port = (UBYTE)port, .speed = (UBYTE)speed, .mps0 = first[speed],
	                      .root_port = parent ? parent->root_port : (UBYTE)port,
	                      .depth = parent ? (UBYTE)(parent->depth + 1) : 0 };
	if (parent) {
		d->route = parent->route | (ULONG)port << 4 * parent->depth;
		if (speed == USB_FULL || speed == USB_LOW) {
			d->tt_addr = parent->speed == USB_HIGH ? parent->addr : parent->tt_addr;
			d->tt_port = parent->speed == USB_HIGH ? (UBYTE)port : parent->tt_port;
		}
	}
	if (answers(hc, d))
		return true;
	if (hc->close && d->hcd)
		hc->close(d);
	d->hc = NULL;
	return false;
}

/* The first look at the ports is over: usb_work looks for changes from now on, not at what is known already. */
static void watch(void)
{
	for (int i = 0; i < nhc; i++)
		for (int port = 1; hcs[i]->port_state && port <= hcs[i]->ports; port++) {
			int st = hcs[i]->port_state(hcs[i], port);
			if ((st & 1) && !at_port(hcs[i], NULL, port))   /* came meanwhile, or never answered */
				root_port(hcs[i], port);
		}
	running = true;
}

#ifdef __arm__
/* gem4pi: no PCI; usb_platform adds the Pi's controllers (usb_add), then their ports are looked at. */
void usb_init(void)
{
	if (cmdline_has("nousb") || !(scratch = dma_alloc(4096)))
		return;
	usb_platform();
	if (nhc)
		usb_wait(600);                          /* the ports have power; some devices take their time */
	for (int i = 0; i < nhc; i++)
		for (int port = 1; port <= hcs[i]->ports; port++)
			root_port(hcs[i], port);
	watch();
}
#else
void usb_init(void)
{
	static const struct { ULONG class; struct usbhc *(*probe)(const struct pcidev *); } kinds[4] = {
		{ 0x0C0330, xhci_probe },       /* xHCI before EHCI: some chipsets route the ports by that */
		{ 0x0C0320, ehci_probe },       /* EHCI before the others: it hands them its slow devices */
		{ 0x0C0300, uhci_probe },
		{ 0x0C0310, ohci_probe },
	};
	if (cmdline_has("nousb") || !(scratch = dma_alloc(4096)))
		return;
	/* First all of them run, then the ports are looked at: a device that an EHCI gives to its companion
	 * goes back if the companion is reset after that (seen on a NEC uPD720101; emulators don't). */
	int from[5];
	for (int k = 0; k < 4; k++) {
		struct pcidev *p;
		from[k] = nhc;
		for (int i = 0; (p = pci_class(kinds[k].class, 0xFFFFFF, i)) != NULL; i++) {
			struct usbhc *hc = kinds[k].probe(p);
			if (hc)
				usb_add(hc);
		}
	}
	from[4] = nhc;
	if (nhc)
		usb_wait(600);                          /* the ports have power; some devices take their time */
	for (int k = 0; k < 4; k++) {
		if (k > 1 && from[k + 1] > from[k] && from[2] > from[1])
			usb_wait(150);                  /* what the EHCI has given away settles */
		for (int i = from[k]; i < from[k + 1]; i++)
			for (int port = 1; port <= hcs[i]->ports; port++)
				root_port(hcs[i], port);
	}
	watch();
}
#endif
