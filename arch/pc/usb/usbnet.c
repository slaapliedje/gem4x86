/* USB network cards, for arch/pc/net: CDC Ethernet (ECM), the class every such card may have (QEMU's usb-net, phones,
 * some adapters). Frames go as they are over two bulk pipes; a short packet ends one. The controller reads the pipe in
 * as it reads a keyboard's (struct usbin, bulk), and sends without waiting (usbhc.output): the network is polled in
 * the timer interrupt. One card: the first one found.
 * The communication interface (class 2, 6) has the MAC address as a string; its data interface (class 0Ah) has
 * the pipes in its second setting. */
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "usb.h"
#include "../net/net.h"

#define RING 8                          /* frames that came and wait for recv */
static struct usbdev *dev;
static struct usbin in;
static struct usbbulk out;
static UBYTE frames[RING][NF];
static UWORD lens[RING];
static ULONG head, tail, lost;
static struct netcard card;
static bool gone;                       /* unplugged: the card stays (net.c has it), quiet, its link down */

static void came(struct usbin *x, int len)
{
	if (len < 14 || len > NF)
		return;
	if (head - tail >= RING) {
		lost++;
		return;
	}
	memcpy(frames[head % RING], x->buf, (size_t)len);
	lens[head % RING] = (UWORD)len;
	head++;
}

static int recv(void *frame, int max)
{
	if (gone || head == tail)
		return 0;
	int n = lens[tail % RING];
	if (n > max)
		n = max;
	memcpy(frame, frames[tail % RING], (size_t)n);
	tail++;
	return n;
}

static bool send(const void *frame, int len)
{
	UBYTE f[64];
	if (gone)
		return false;
	if (len < 60) {                         /* the shortest Ethernet frame, without its checksum */
		memset(f, 0, sizeof f);
		memcpy(f, frame, (size_t)len);
		frame = f;
		len = 60;
	}
	return dev->hc->output(&out, frame, len) > 0;
}

static bool link(void) { return !gone; }

static void tell(void) { kprintf("usbnet: %lu frames came, %lu lost (no room)\n", head, lost); }

static int hex(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

/* The MAC address from string descriptor i: twelve hex digits, in UTF-16 */
static bool mac_of(int i)
{
	UBYTE s[64];
	int n = usb_request(dev, 0x80, 6, (UWORD)(0x300 | i), 0x0409, s, sizeof s);
	if (n < 2 + 24)
		return false;
	for (int k = 0; k < 6; k++) {
		int a = hex(s[2 + 4 * k]), b = hex(s[4 + 4 * k]);
		if (a < 0 || b < 0)
			return false;
		card.mac[k] = (UBYTE)(a << 4 | b);
	}
	return true;
}

struct ecm { int comm, data, alt, mac; const UBYTE *bin, *bout; };

static bool find(const UBYTE *c, int len, struct ecm *e, bool *cdc)
{
	int intf = -1, cls = 0, sub = 0, alt = 0;
	*e = (struct ecm){ .comm = -1, .data = -1 };
	for (int i = 0; i + 1 < len && c[i] >= 2 && i + c[i] <= len; i += c[i]) {
		const UBYTE *p = c + i;
		if (p[1] == 4 && p[0] >= 9) {           /* an interface */
			intf = p[2];
			alt = p[3];
			cls = p[5];
			sub = p[6];
			*cdc |= cls == 2;
			if (cls == 2 && sub == 6 && e->comm < 0)
				e->comm = intf;
		} else if (p[1] == 0x24 && p[0] >= 13 && p[2] == 0x0F && cls == 2 && sub == 6)
			e->mac = p[3];                  /* the Ethernet functional descriptor: iMACAddress */
		else if (p[1] == 5 && p[0] >= 7 && cls == 0x0A && e->comm >= 0 && (p[3] & 3) == 2 && (e->data < 0 || e->data == intf)) {
			e->data = intf;
			e->alt = alt;
			if (p[2] & 0x80)
				e->bin = p;
			else
				e->bout = p;
			if (e->bin && e->bout)
				break;
		}
	}
	return e->comm >= 0 && e->bin && e->bout && e->mac;
}

bool usbnet_start(struct usbdev *d, const UBYTE *c, int len, ULONG id)
{
	static UBYTE other[256];
	struct ecm e;
	bool cdc = false;
	if (dev || !d->hc->output)
		return false;
	if (!find(c, len, &e, &cdc)) {
		/* CDC, but not Ethernet in this configuration (RNDIS, as QEMU's first): perhaps in another one */
		bool found = false;
		for (int k = 1; cdc && k < 4 && !found; k++) {
			int n = usb_request(d, 0x80, 6, (UWORD)(0x200 | k), 0, other, 9), total;
			if (n < 9)
				break;
			total = other[2] | other[3] << 8;
			if (total > (int)sizeof other)
				total = sizeof other;
			n = usb_request(d, 0x80, 6, (UWORD)(0x200 | k), 0, other, total);
			found = n >= 9 && find(other, n, &e, &cdc) && usb_request(d, 0, 9, other[5], 0, NULL, 0) >= 0;
		}
		if (!found)
			return false;
		usb_wait(5);
	}
	const UBYTE *bin = e.bin, *bout = e.bout;
	int comm = e.comm, data = e.data, alt = e.alt, mac = e.mac;
	dev = d;
	if (!mac_of(mac)) {
		kprintf("usbnet: %04lx:%04lx has no MAC address\n", id >> 16, id & 0xFFFF);
		dev = NULL;
		return false;
	}
	(void)usb_request(d, 0x01, 11, (UWORD)alt, (UWORD)data, NULL, 0);          /* SET_INTERFACE: the pipes */
	(void)usb_request(d, 0x21, 0x43, 0x000E, (UWORD)comm, NULL, 0);          /* SET_ETHERNET_PACKET_FILTER */
	static UBYTE *buf;
	if (!buf && !(buf = dma_alloc(2048))) {
		dev = NULL;
		return false;
	}
	in = (struct usbin){ .dev = d, .ep = bin[2] & 15, .mps = (UWORD)((bin[4] | bin[5] << 8) & 0x7FF), .interval = 0,
	                     .buf = buf, .done = came, .bulk = 1 };
	in.size = (UWORD)((NF + in.mps - 1) / in.mps * in.mps);
	out = (struct usbbulk){ .dev = d, .ep = bout[2], .mps = (UWORD)((bout[4] | bout[5] << 8) & 0x7FF) };
	if (d->hc->bulk_open)
		(void)d->hc->bulk_open(&out);
	if (d->hc->input(&in) < 0) {
		dev = NULL;
		return false;
	}
	card = (struct netcard){ .name = "USB (CDC Ethernet)", .mac = { card.mac[0], card.mac[1], card.mac[2], card.mac[3],
	                         card.mac[4], card.mac[5] }, .send = send, .recv = recv, .link = link, .room = 1, .tell = tell };
	kprintf("usbnet: %04lx:%04lx, CDC Ethernet, %02x:%02x:%02x:%02x:%02x:%02x, packets of %d and %d\n", id >> 16,
	        id & 0xFFFF, card.mac[0], card.mac[1], card.mac[2], card.mac[3], card.mac[4], card.mac[5], in.mps, out.mps);
	return true;
}

struct netcard *usbnet_card(void) { return dev ? &card : NULL; }

void usbnet_gone(struct usbdev *d)       /* from usb.c's drop: not from an interrupt */
{
	if (d != dev || gone)
		return;
	gone = true;
	if (d->hc->input_stop)
		d->hc->input_stop(&in);
	kprintf("usbnet: unplugged; the network is down until the system starts again\n");
}
