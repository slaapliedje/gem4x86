/* USB joysticks and game pads, for X_JOY. Not in a boot protocol: the HID report descriptor says where the axes, the
 * hat and the buttons are in a report, and that is read once at start-up (HID 1.11, 6.2.2). Wired Xbox 360 pads and
 * their copies are not HID at all (class FF, 5D, 01), but their report is fixed: that is known here, too. So are the pads
 * for the Xbox One and later (class FF, 47, D0; Microsoft's Game Input Protocol, MS-GIPUSB): those say nothing until
 * they are told to. Tried with a Turtle Beach Stealth Pivot.
 * Up to four; joy.c says which one the games get. Boot word "tabletjoy", for the tests: an absolute pointer (QEMU's usb-tablet)
 * is taken for a stick, since no emulator has one. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/joy.h>
#include <tos/panic.h>
#include "usb.h"

enum { X, Y, Z, RX, RY, RZ, SLIDER, HAT, NUSE };
static const UWORD use_of[NUSE] = { 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x39 };

struct field { UBYTE id, size; UWORD bit; LONG min, max; };
#define NPAD 4
static struct pad {
	const struct usbdev *dev;               /* NULL: free */
	int intf;
	int fixed;                              /* the report is no HID one: PAD_360, PAD_GIP */
	bool ids, got[NUSE];
	struct field use[NUSE], button[32];
	ULONG buttons_got;
	int axis_from[4];
	struct joy now;
	ULONG id;                               /* vendor << 16 | product */
	char name[40];
	UBYTE seq;
} pads[NPAD], *cur = &pads[0];                  /* cur: the one that is read now */

static ULONG item(const UBYTE *p, int n) { return n == 1 ? p[0] : n == 2 ? (ULONG)(p[0] | p[1] << 8) : n == 4 ? p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16 | (ULONG)p[3] << 24 : 0; }
static LONG signed_item(const UBYTE *p, int n) { return n == 1 ? (signed char)p[0] : n == 2 ? (short)(p[0] | p[1] << 8) : (LONG)item(p, n); }

/* The report descriptor: true if it is a stick or pad with at least two axes */
bool gamepad_parse(const UBYTE *d, int len, bool tablet);
bool gamepad_parse(const UBYTE *d, int len, bool tablet)
{
	struct { UWORD page; LONG min, max; ULONG size, count; UBYTE id; } g = { 0 }, stack[4];
	int depth = 0, sp = 0, nuse = 0;
	ULONG usage[16], umin = 0, umax = 0, app = 0;
	bool ranged = false;
	UWORD bits[256] = { 0 };                /* the bits so far, for each report ID */
	memset(cur->got, 0, sizeof cur->got);
	cur->buttons_got = 0;
	cur->ids = false;
	for (int i = 0; i < len;) {
		UBYTE b = d[i];
		if (b == 0xFE) {                        /* a long item */
			i += 3 + (i + 1 < len ? d[i + 1] : 0);
			continue;
		}
		int n = (b & 3) == 3 ? 4 : b & 3, type = b >> 2 & 3, tag = b >> 4;
		if (i + 1 + n > len)
			break;
		const UBYTE *p = d + i + 1;
		ULONG u = item(p, n);
		i += 1 + n;
		if (type == 1) {                        /* global */
			switch (tag) {
			case 0: g.page = (UWORD)u; break;
			case 1: g.min = signed_item(p, n); break;
			case 2: g.max = signed_item(p, n); if (g.min >= 0 && g.max < g.min) g.max = (LONG)u; break;
			case 7: g.size = u; break;
			case 8: g.id = (UBYTE)u; cur->ids = true; break;
			case 9: g.count = u; break;
			case 10: if (sp < 4) stack[sp++] = g; break;
			case 11: if (sp) g = stack[--sp]; break;
			}
		} else if (type == 2) {                 /* local */
			if (n < 4)
				u |= (ULONG)g.page << 16;
			if (tag == 0 && nuse < 16)
				usage[nuse++] = u;
			else if (tag == 1) { umin = u; ranged = true; }
			else if (tag == 2) umax = u;
		} else if (type == 0) {                 /* main */
			if (tag == 10) {                        /* a collection; an application's usage says what the device is */
				if (!depth++ && (u & 0xFF) == 1)
					app = nuse ? usage[0] : ranged ? umin : 0;
			} else if (tag == 12) {
				if (depth)
					depth--;
			} else if (tag == 8) {                  /* input */
				bool wanted = app == 0x10004 || app == 0x10005 || app == 0x10008 || (tablet && app == 0x10002 && !(u & 4));
				for (ULONG k = 0; k < g.count && k < 1024; k++) {
					ULONG us = ranged ? (umin + k <= umax ? umin + k : umax) : nuse ? usage[k < (ULONG)nuse ? k : (ULONG)nuse - 1] : 0;
					struct field f = { g.id, (UBYTE)g.size, bits[g.id], g.min, g.max };
					bits[g.id] = (UWORD)(bits[g.id] + g.size);
					if (!wanted || (u & 1) || !(u & 2) || g.size < 1 || g.size > 32)
						continue;       /* constant, an array, or not for us */
					if (us >> 16 == 9 && (us & 0xFFFF) >= 1 && (us & 0xFFFF) <= 32 && !(cur->buttons_got >> ((us & 0xFFFF) - 1) & 1)) {
						cur->button[(us & 0xFFFF) - 1] = f;
						cur->buttons_got |= 1u << ((us & 0xFFFF) - 1);
					}
					for (int j = 0; j < NUSE; j++)
						if (us == (0x10000u | use_of[j]) && !cur->got[j]) {
							cur->use[j] = f;
							cur->got[j] = true;
						}
				}
			}
			nuse = 0;
			ranged = false;
			umin = umax = 0;
		}
	}
	/* the third and fourth: a pad's second stick (Z and Rz), or a stick's twist and throttle */
	static const int third[] = { RZ, RX, Z, SLIDER }, fourth[] = { SLIDER, RY, Z, RZ };
	cur->axis_from[0] = cur->got[X] ? X : -1;
	cur->axis_from[1] = cur->got[Y] ? Y : -1;
	cur->axis_from[2] = cur->axis_from[3] = -1;
	if (cur->got[Z] && cur->got[RZ]) {
		cur->axis_from[2] = Z;
		cur->axis_from[3] = RZ;
	} else {
		for (int j = 0; j < 4 && cur->axis_from[2] < 0; j++)
			if (cur->got[third[j]])
				cur->axis_from[2] = third[j];
		for (int j = 0; j < 4 && cur->axis_from[3] < 0; j++)
			if (cur->got[fourth[j]] && fourth[j] != cur->axis_from[2])
				cur->axis_from[3] = fourth[j];
	}
	return cur->got[X] && cur->got[Y];
}

static LONG bits_of(const UBYTE *r, int len, const struct field *f)
{
	ULONG v = 0;
	for (int k = 0; k < f->size; k++) {
		int at = f->bit + k;
		if (at / 8 < len && (r[at / 8] >> at % 8 & 1))
			v |= 1u << k;
	}
	if (f->min < 0 && f->size < 32 && (v >> (f->size - 1) & 1))
		v |= ~0u << f->size;            /* negative */
	return (LONG)v;
}

static int scale(LONG v, LONG min, LONG max, bool still)
{
	if (max <= min)
		return 0;
	ULONG d = v < min ? 0 : (ULONG)v - (ULONG)min, r = (ULONG)max - (ULONG)min;
	if (d > r)
		d = r;
	while (r > 0x1FFFFF) {                  /* in 32 bits: the i386 kernel has no 64-bit division */
		d >>= 1;
		r >>= 1;
	}
	LONG s = (LONG)(d * 1023 / r) - 512;
	if (still && s > -16 && s < 16)         /* a pad's stick never quite rests */
		s = 0;
	return s < -512 ? -512 : s > 511 ? 511 : (int)s;
}

/* A report, as it came: the stick as it is now */
void gamepad_report(const UBYTE *r, int len);
void gamepad_report(const UBYTE *r, int len)
{
	UBYTE id = 0;
	if (cur->ids) {
		if (len < 1)
			return;
		id = *r++;
		len--;
	}
	struct joy j = { .type = 1 };
	for (int i = 0; i < 4; i++)
		if (cur->axis_from[i] >= 0 && cur->use[cur->axis_from[i]].id == id) {
			const struct field *f = &cur->use[cur->axis_from[i]];
			j.axes |= 1 << i;
			j.axis[i] = scale(bits_of(r, len, f), f->min, f->max, i < 2 || cur->axis_from[i] == Z || cur->axis_from[i] == RZ);
		} else if (cur->axis_from[i] >= 0) {
			j.axes |= cur->now.axes & 1 << i;    /* in another report */
			j.axis[i] = cur->now.axis[i];
		}
	j.buttons = cur->now.buttons;
	for (int i = 0; i < 32; i++)
		if ((cur->buttons_got >> i & 1) && cur->button[i].id == id)
			j.buttons = bits_of(r, len, &cur->button[i]) ? j.buttons | 1 << i : j.buttons & ~(1 << i);
	j.hat = cur->now.hat;
	if (cur->got[HAT] && cur->use[HAT].id == id) {
		LONG v = bits_of(r, len, &cur->use[HAT]) - cur->use[HAT].min, n = cur->use[HAT].max - cur->use[HAT].min + 1;
		j.hat = v < 0 || v >= n ? 0 : n == 4 ? (int)v * 2 + 1 : n == 8 ? (int)v + 1 : 0;
	}
	j.pad = cur->got[Z] && cur->got[RZ];
	if (cur->got[HAT] || __builtin_popcount(cur->buttons_got) > 4)
		j.type = 2;                     /* as a SideWinder: dos/pad.c reads its hat and buttons */
	cur->now = j;
}

/* An Xbox 360 pad's report: 0, 20, the buttons in two bytes, two triggers, then four axes of 16 bits, up positive */
static void xbox_report(const UBYTE *r, int len)
{
	static const UBYTE hats[16] = { 0, 1, 5, 0, 7, 8, 6, 0, 3, 2, 4, 0, 0, 0, 0, 0 };
	if (len < 14 || r[0] != 0 || r[1] < 14)
		return;
	short a[4] = { (short)(r[6] | r[7] << 8), (short)(r[8] | r[9] << 8), (short)(r[10] | r[11] << 8), (short)(r[12] | r[13] << 8) };
	struct joy j = { .type = 2, .axes = 15, .pad = 2, .trigger = { r[4] * 1023 / 255, r[5] * 1023 / 255 } };
	for (int i = 0; i < 4; i++)
		j.axis[i] = scale(i & 1 ? -1 - a[i] : a[i], -32768, 32767, true);
	/* A B X Y, the shoulders, Back, Start, the sticks pressed, the guide */
	j.buttons = (r[3] >> 4 & 15) | (r[3] & 3) << 4 | (r[2] >> 5 & 1) << 6 | (r[2] >> 4 & 1) << 7 | (r[2] >> 6 & 3) << 8 | (r[3] >> 2 & 1) << 10 |
	            (r[4] > 127) << 11 | (r[5] > 127) << 12;
	j.hat = hats[r[2] & 15];
	cur->now = j;
}

/* A pad for the Xbox One: a packet is command, options, a number, the length of the rest. 20 is how it stands: the buttons in two
 * bytes, two triggers of 10 bits, four axes of 16 bits, up positive; 7 is the guide button */
static void gip_report(const UBYTE *r, int len)
{
	static const UBYTE hats[16] = { 0, 1, 5, 0, 7, 8, 6, 0, 3, 2, 4, 0, 0, 0, 0, 0 };
	if (len < 5)
		return;
	if (r[0] == 7) {
		cur->now.buttons = (cur->now.buttons & ~(1 << 10)) | (r[4] & 1) << 10;
		return;
	}
	if (r[0] != 0x20 || len < 18)
		return;
	short a[4] = { (short)(r[10] | r[11] << 8), (short)(r[12] | r[13] << 8), (short)(r[14] | r[15] << 8), (short)(r[16] | r[17] << 8) };
	struct joy j = { .type = 2, .axes = 15, .pad = 2, .trigger = { (r[6] | r[7] << 8) & 1023, (r[8] | r[9] << 8) & 1023 } };
	for (int i = 0; i < 4; i++)
		j.axis[i] = scale(i & 1 ? -1 - a[i] : a[i], -32768, 32767, true);
	/* A B X Y, the shoulders, View, Menu, the sticks pressed; the guide; the triggers, half way */
	j.buttons = (r[4] >> 4 & 15) | (r[5] >> 4 & 3) << 4 | (r[4] >> 3 & 1) << 6 | (r[4] >> 2 & 1) << 7 | (r[5] >> 6 & 3) << 8 |
	            (cur->now.buttons & 1 << 10) | ((r[6] | r[7] << 8) > 511) << 11 | ((r[8] | r[9] << 8) > 511) << 12;
	j.hat = hats[r[5] & 15];
	cur->now = j;
}

/* Its greeting: on, its light, and that nobody asks for more. out: the endpoint for it */
void gamepad_greet(struct usbdev *d, const UBYTE *out)
{
	static const UBYTE say[3][8] = { { 5, 5, 0x20, 0, 1, 0 }, { 7, 0x0A, 0x20, 0, 3, 0, 1, 0x14 }, { 6, 6, 0x20, 0, 2, 1, 0 } };     /* length first */
	static UBYTE b[64] __attribute__((aligned(16)));
	struct pad *p;
	for (p = pads; p < &pads[NPAD] && p->dev != d; p++)
		;
	struct usbbulk o = { .dev = d, .ep = out[2] & 15, .mps = (UWORD)((out[4] | out[5] << 8) & 0x7FF) };
	if (p == &pads[NPAD] || !d->hc->bulk_open || d->hc->bulk_open(&o) < 0)
		return;
	int n = 0;
	for (int i = 0; i < 3; i++) {
		memcpy(b, say[i] + 1, say[i][0]);
		b[2] = p->seq++;
		if (d->hc->bulk(&o, b, say[i][0], 300) == say[i][0])
			n++;
		usb_wait(20);
	}
	if (d->hc->bulk_close)
		d->hc->bulk_close(&o);
	if (n < 3)
		kprintf("usb: the pad took %d of 3 greetings\n", n);
}

void gamepad_in(struct usbin *x, int len);
void gamepad_in(struct usbin *x, int len)
{
	for (cur = pads; cur < &pads[NPAD] && cur->dev != x->dev; cur++)
		;
	if (cur == &pads[NPAD])
		cur = pads;
	else if (cur->fixed == PAD_360)
		xbox_report(x->buf, len);
	else if (cur->fixed == PAD_GIP)
		gip_report(x->buf, len);
	else
		gamepad_report(x->buf, len);
}

/* What the device calls itself, in plain letters */
static void name_it(struct usbdev *d, UBYTE index, char *to, int size)
{
	UBYTE b[64];
	int n = index ? usb_request(d, 0x80, 6, (UWORD)(0x300 | index), 0x409, b, sizeof b) : 0, k = 0;
	for (int i = 2; i + 1 < n && i + 1 < b[0] && k < size - 1; i += 2)
		to[k++] = !b[i + 1] && b[i] >= 32 && b[i] < 127 ? (char)b[i] : '?';
	while (k && to[k - 1] == ' ')
		k--;
	to[k] = 0;
	if (!k)
		memcpy(to, "USB joystick", 13);
}

/* usb.c: a HID interface that is no keyboard or mouse, with the size of its report descriptor; or PAD_360,
 * PAD_GIP. True if it is taken: then usb.c reads its reports into gamepad_in. dd: its device descriptor */
bool gamepad_start(struct usbdev *d, int intf, int size, const UBYTE *dd)
{
	static UBYTE desc[1024];
	struct pad *was = cur, *p;
	for (p = pads; p < &pads[NPAD] && p->dev; p++)
		if (p->dev == d)                        /* one for each device */
			return false;
	if (p == &pads[NPAD])
		return false;
	memset(p, 0, sizeof *p);
	for (int i = 0; i < 4; i++)
		p->axis_from[i] = -1;
	int n = 0;
	if (size > 0) {
		if (size > (int)sizeof desc)
			size = sizeof desc;
		n = usb_request(d, 0x81, 6, 0x2200, (UWORD)intf, desc, size);       /* GET_DESCRIPTOR, the report's */
	}
	ULONG f = arch_irq_save();                      /* gamepad_in comes with the timer, and uses cur */
	cur = p;
	bool ok = size < 0 ? (cur->fixed = size) != 0 : n > 0 && gamepad_parse(desc, n, cmdline_has("tabletjoy"));
	cur = was;
	arch_irq_restore(f);
	if (!ok)
		return false;
	if (size > 0)
		(void)usb_request(d, 0x21, 10, 0, (UWORD)intf, NULL, 0);            /* SET_IDLE: only changes */
	name_it(d, dd[15], p->name, sizeof p->name);
	p->id = (ULONG)(dd[8] | dd[9] << 8) << 16 | dd[10] | (ULONG)dd[11] << 8;
	p->intf = intf;
	p->dev = d;
	kprintf("usb: joystick %04lx:%04lx, %s: %d axes, %d buttons%s\n", p->id >> 16, p->id & 0xFFFF, p->name,
	        p->fixed ? 4 : (p->axis_from[0] >= 0) + (p->axis_from[1] >= 0) + (p->axis_from[2] >= 0) + (p->axis_from[3] >= 0),
	        p->fixed ? 13 : __builtin_popcount(p->buttons_got), p->fixed || p->got[HAT] ? ", a hat" : "");
	return true;
}

void gamepad_gone(const struct usbdev *d)       /* it was unplugged */
{
	for (struct pad *p = pads; p < &pads[NPAD]; p++)
		if (p->dev == d) {
			ULONG f = arch_irq_save();
			p->dev = NULL;
			arch_irq_restore(f);
		}
}

/* The n-th that is there: its name and what it is (joy.c); NULL: there are not so many */
const char *usb_joy_name(int n, ULONG *id)
{
	for (struct pad *p = pads; p < &pads[NPAD]; p++)
		if (p->dev && !n--) {
			*id = p->id;
			return p->name;
		}
	return NULL;
}

bool usb_joy_n(int n, struct joy *j)            /* and how it stands */
{
	bool ok = false;
	ULONG f = arch_irq_save();
	struct pad *was = cur;
	for (struct pad *p = pads; p < &pads[NPAD]; p++)
		if (p->dev && !n--) {
			cur = p;
			LONG size = j->size;
			*j = cur->now;
			j->size = size;
			if (!j->type)                   /* no report yet: at rest */
				j->type = cur->fixed || cur->got[HAT] || __builtin_popcount(cur->buttons_got) > 4 ? 2 : 1;
			if (cur->fixed)
				j->pad = 2;
			if (!j->axes)
				j->axes = cur->fixed ? 15 : (cur->axis_from[0] >= 0) | (cur->axis_from[1] >= 0) << 1 | (cur->axis_from[2] >= 0) << 2 | (cur->axis_from[3] >= 0) << 3;
			ok = true;
			break;
		}
	cur = was;
	arch_irq_restore(f);
	return ok;
}

bool usb_joy(struct joy *j) { return usb_joy_n(0, j); }         /* (gem4pi's X_JOY) */
