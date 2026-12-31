/* USB sticks, card readers and disks: SCSI commands over two bulk pipes (the
 * "bulk-only" protocol, which every stick has). A command goes out in a
 * wrapper, then its data moves, then an answer comes back. */
#include <tos/disk.h>
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "usb.h"

#define NDISK 6
#define MOST  128u                      /* sectors in a command: every stick takes 64 KB */

struct msc {
	struct usbdev *dev;
	struct usbbulk in, out;
	UBYTE intf;
	bool gone;                          /* pulled out: not asked again */
};
struct lun { struct msc *m; UBYTE lun; bool nosync; };

static struct msc mscs[NDISK];
static struct lun luns[NDISK];
static struct blkdev units[NDISK];
static char names[NDISK][4];
static int nmsc, nunits;
static UBYTE *page;                     /* 0: the command, 64: the answer, 512: small data */
static ULONG tag;

static void put32(UBYTE *p, ULONG v) { p[0] = (UBYTE)(v >> 24); p[1] = (UBYTE)(v >> 16); p[2] = (UBYTE)(v >> 8); p[3] = (UBYTE)v; }
static ULONG get32(const UBYTE *p) { return (ULONG)p[0] << 24 | (ULONG)p[1] << 16 | (ULONG)p[2] << 8 | p[3]; }

static void unstall(struct msc *m, struct usbbulk *p)
{
	(void)usb_request(m->dev, 2, 1, 0, p->ep, NULL, 0);     /* CLEAR_FEATURE: the endpoint's halt */
	m->dev->hc->bulk_reset(p);
}

static void recover(struct msc *m)      /* both sides forget where they were */
{
	UBYTE st[2];
	if (usb_request(m->dev, 0x80, 0, 0, 0, st, 2) != 2) {
		m->gone = true;
		return;
	}
	(void)usb_request(m->dev, 0x21, 0xFF, 0, m->intf, NULL, 0);
	unstall(m, &m->in);
	unstall(m, &m->out);
}

/* One command. 0: done; 1: refused, ask for the sense data; -1: the talk itself failed */
static int once(struct lun *l, const UBYTE *cdb, int cdblen, bool read, void *data, ULONG len, ULONG ms)
{
	struct msc *m = l->m;
	struct usbhc *hc = m->dev->hc;
	UBYTE *w = page, *a = page + 64;
	int r;
	if (m->dev->gone)                       /* unplugged */
		return -1;

	memset(w, 0, 31);
	memcpy(w, "USBC", 4);
	tag++;
	memcpy(w + 4, &tag, 4);
	memcpy(w + 8, &len, 4);
	w[12] = read ? 0x80 : 0;
	w[13] = l->lun;
	w[14] = (UBYTE)cdblen;
	memcpy(w + 15, cdb, (size_t)cdblen);
	if (hc->bulk(&m->out, w, 31, 2000) != 31)
		return -1;
	if (len) {
		struct usbbulk *p = read ? &m->in : &m->out;
		r = hc->bulk(p, data, (int)len, ms);
		if (r == USB_STALL)
			unstall(m, p);          /* it has less to say; the answer tells */
		else if (r < 0)
			return -1;
	}
	r = hc->bulk(&m->in, a, 13, ms);
	if (r == USB_STALL) {
		unstall(m, &m->in);
		r = hc->bulk(&m->in, a, 13, ms);
	}
	if (r != 13 || memcmp(a, "USBS", 4) || memcmp(a + 4, &tag, 4) || a[12] > 1)
		return -1;
	if (!a[12] && len) {                    /* all of it moved? */
		ULONG left;
		memcpy(&left, a + 8, 4);
		if (left && data != page + 512)
			return 1;
	}
	return a[12];
}

static int command(struct lun *l, const UBYTE *cdb, int cdblen, bool read, void *data, ULONG len, ULONG ms)
{
	if (l->m->gone)
		return -1;
	int r = once(l, cdb, cdblen, read, data, len, ms);
	if (r < 0)
		recover(l->m);
	return r;
}

static int sense(struct lun *l)         /* key << 8 | what, or -1 */
{
	static const UBYTE cdb[6] = { 3, 0, 0, 0, 18, 0 };
	UBYTE *d = page + 512;
	memset(d, 0, 18);
	if (command(l, cdb, 6, true, d, 18, 2000) != 0)
		return -1;
	return (d[2] & 15) << 8 | d[12];
}

static LONG xfer(struct lun *l, bool write, ULONG lba, ULONG count, UBYTE *buf)
{
	while (count) {
		ULONG n = count > MOST ? MOST : count;
		UBYTE cdb[10] = { write ? 0x2A : 0x28 };
		put32(cdb + 2, lba);
		cdb[7] = (UBYTE)(n >> 8);
		cdb[8] = (UBYTE)n;
		int r = -1;
		for (int k = 0; k < 4 && r; k++) {
			r = command(l, cdb, 10, !write, buf, n * 512, 20000);
			if (l->m->gone)
				break;
			if (r > 0) {
				int s = sense(l);
				if (s == 0x23A)         /* no medium in it any more */
					return EDRVNR;
				if (s == 0x727)
					return -13;     /* EWRPRO: write protected */
				if (k)
					usb_wait(50);
			}
		}
		if (r)
			return l->m->gone ? EDRVNR : write ? EWRITF : EREADF;
		lba += n;
		count -= n;
		buf += n * 512;
	}
	return E_OK;
}

static LONG msc_read(struct blkdev *d, ULONG lba, UWORD count, void *buf)
{
	return xfer(d->priv, false, lba, count, buf);
}

static LONG msc_write(struct blkdev *d, ULONG lba, UWORD count, const void *buf)
{
	static const UBYTE sync[10] = { 0x35 };
	struct lun *l = d->priv;
	LONG r = xfer(l, true, lba, count, (UBYTE *)(uintptr_t)buf);
	if (r >= 0 && !l->nosync && command(l, sync, 10, true, NULL, 0, 20000)) {
		(void)sense(l);                 /* sticks may not know it: they have no cache */
		l->nosync = true;
	}
	return r;
}

static void add(struct msc *m, int lun)
{
	static const UBYTE inquiry[6] = { 0x12, 0, 0, 0, 36, 0 }, ready[6] = { 0 }, capacity[10] = { 0x25 };
	UBYTE *d = page + 512;
	char what[17];
	int s = 0, i;

	if (nunits == NDISK)
		return;
	struct lun *l = &luns[nunits];
	*l = (struct lun){ .m = m, .lun = (UBYTE)lun };
	memset(d, 0, 36);
	if (command(l, inquiry, 6, true, d, 36, 5000) != 0 && command(l, inquiry, 6, true, d, 36, 5000) != 0)
		return;
	if ((d[0] & 31) != 0 && (d[0] & 31) != 14)
		return;                         /* not a disk: a CD drive */
	for (i = 0; i < 16; i++)
		what[i] = d[16 + i] >= ' ' && d[16 + i] < 127 ? (char)d[16 + i] : ' ';
	for (i = 16; i && what[i - 1] == ' '; i--)
		;
	what[i] = 0;
	for (i = 0; i < 50; i++) {              /* 5 s to get ready */
		if (command(l, ready, 6, true, NULL, 0, 5000) == 0)
			break;
		s = sense(l);
		if (s == 0x23A)
			return;                 /* a card reader's empty slot */
		usb_wait(100);
	}
	if (i == 50) {
		kprintf("usb: disk %s: not ready (%x)\n", what, s);
		return;
	}
	if (command(l, capacity, 10, true, d, 8, 5000) != 0)
		return;
	ULONG n = get32(d), size = get32(d + 4);
	if (size != 512) {
		kprintf("usb: disk %s: %lu-byte sectors, not supported\n", what, size);
		return;
	}
	if (n != 0xFFFFFFFFu)
		n++;
	names[nunits][0] = 'u';
	names[nunits][1] = 's';
	names[nunits][2] = (char)('a' + nunits);
	units[nunits] = (struct blkdev){ names[nunits], n, msc_read, msc_write, l };
	kprintf("%s: %s on %s, %lu MB\n", names[nunits], what, m->dev->hc->name, n / 2048);
	nunits++;
}

/* usb.c found one: ep_in and ep_out are its endpoint descriptors */
void usb_storage(struct usbdev *d, int intf, const UBYTE *ep_in, const UBYTE *ep_out)
{
	if (nmsc == NDISK || !d->hc->bulk || (!page && !(page = dma_alloc(4096))))
		return;
	struct msc *m = &mscs[nmsc];
	*m = (struct msc){ .dev = d, .intf = (UBYTE)intf };
	m->in = (struct usbbulk){ .dev = d, .ep = ep_in[2], .mps = (UWORD)((ep_in[4] | ep_in[5] << 8) & 0x7FF) };
	m->out = (struct usbbulk){ .dev = d, .ep = ep_out[2], .mps = (UWORD)((ep_out[4] | ep_out[5] << 8) & 0x7FF) };
	if (!m->in.mps || !m->out.mps || d->hc->bulk_open(&m->in) < 0 || d->hc->bulk_open(&m->out) < 0) {
		kprintf("usb: disk on %s: not started\n", d->hc->name);
		return;
	}
	nmsc++;
	int last = 0;
	UBYTE b;
	if (usb_request(d, 0xA1, 0xFE, 0, (UWORD)intf, &b, 1) == 1 && b < 16)
		last = b;
	for (int l = 0; l <= last; l++)
		add(m, l);
}

void usb_disks(void)                    /* after the PC's own disks */
{
	for (int i = 0; i < nunits; i++)
		disk_register(&units[i]);
}
