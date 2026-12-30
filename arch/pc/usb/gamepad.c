/* USB joysticks and game pads, for X_JOY. Not in a boot protocol: the HID report descriptor says where the axes, the
 * hat and the buttons are in a report, and that is read once at start-up (HID 1.11, 6.2.2). Wired Xbox 360 pads and
 * their copies are not HID at all (class FF, 5D, 01), but their report is fixed: that is known here, too.
 * One stick is used: the first one found. Boot word "tabletjoy", for the tests: an absolute pointer (QEMU's usb-tablet)
 * is taken for a stick, since no emulator has one. */
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/joy.h>
#include <tos/panic.h>
#include "usb.h"

enum { X, Y, Z, RX, RY, RZ, SLIDER, HAT, NUSE };
static const UWORD use_of[NUSE] = { 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x39 };

struct field { UBYTE id, size; UWORD bit; LONG min, max; };
static struct field use[NUSE], button[32];
static bool got[NUSE], ids, xbox;
static ULONG buttons_got;
static int axis_from[4] = { -1, -1, -1, -1 };
static struct joy now;
static bool there;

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
	memset(got, 0, sizeof got);
	buttons_got = 0;
	ids = false;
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
			case 8: g.id = (UBYTE)u; ids = true; break;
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
					if (us >> 16 == 9 && (us & 0xFFFF) >= 1 && (us & 0xFFFF) <= 32 && !(buttons_got >> ((us & 0xFFFF) - 1) & 1)) {
						button[(us & 0xFFFF) - 1] = f;
						buttons_got |= 1u << ((us & 0xFFFF) - 1);
					}
					for (int j = 0; j < NUSE; j++)
						if (us == (0x10000u | use_of[j]) && !got[j]) {
							use[j] = f;
							got[j] = true;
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
	axis_from[0] = got[X] ? X : -1;
	axis_from[1] = got[Y] ? Y : -1;
	axis_from[2] = axis_from[3] = -1;
	if (got[Z] && got[RZ]) {
		axis_from[2] = Z;
		axis_from[3] = RZ;
	} else {
		for (int j = 0; j < 4 && axis_from[2] < 0; j++)
			if (got[third[j]])
				axis_from[2] = third[j];
		for (int j = 0; j < 4 && axis_from[3] < 0; j++)
			if (got[fourth[j]] && fourth[j] != axis_from[2])
				axis_from[3] = fourth[j];
	}
	return got[X] && got[Y];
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
	if (ids) {
		if (len < 1)
			return;
		id = *r++;
		len--;
	}
	struct joy j = { .type = 1 };
	for (int i = 0; i < 4; i++)
		if (axis_from[i] >= 0 && use[axis_from[i]].id == id) {
			const struct field *f = &use[axis_from[i]];
			j.axes |= 1 << i;
			j.axis[i] = scale(bits_of(r, len, f), f->min, f->max, i < 2 || axis_from[i] == Z || axis_from[i] == RZ);
		} else if (axis_from[i] >= 0) {
			j.axes |= now.axes & 1 << i;    /* in another report */
			j.axis[i] = now.axis[i];
		}
	j.buttons = now.buttons;
	for (int i = 0; i < 32; i++)
		if ((buttons_got >> i & 1) && button[i].id == id)
			j.buttons = bits_of(r, len, &button[i]) ? j.buttons | 1 << i : j.buttons & ~(1 << i);
	j.hat = now.hat;
	if (got[HAT] && use[HAT].id == id) {
		LONG v = bits_of(r, len, &use[HAT]) - use[HAT].min, n = use[HAT].max - use[HAT].min + 1;
		j.hat = v < 0 || v >= n ? 0 : n == 4 ? (int)v * 2 + 1 : n == 8 ? (int)v + 1 : 0;
	}
	if (got[HAT] || __builtin_popcount(buttons_got) > 4)
		j.type = 2;                     /* as a SideWinder: dos/pad.c reads its hat and buttons */
	now = j;
}

/* An Xbox 360 pad's report: 0, 20, the buttons in two bytes, two triggers, then four axes of 16 bits, up positive */
static void xbox_report(const UBYTE *r, int len)
{
	static const UBYTE hats[16] = { 0, 1, 5, 0, 7, 8, 6, 0, 3, 2, 4, 0, 0, 0, 0, 0 };
	if (len < 14 || r[0] != 0 || r[1] < 14)
		return;
	short a[4] = { (short)(r[6] | r[7] << 8), (short)(r[8] | r[9] << 8), (short)(r[10] | r[11] << 8), (short)(r[12] | r[13] << 8) };
	struct joy j = { .type = 2, .axes = 15 };
	for (int i = 0; i < 4; i++)
		j.axis[i] = scale(i & 1 ? -1 - a[i] : a[i], -32768, 32767, true);
	/* A B X Y, the shoulders, Back, Start, the sticks pressed, the guide */
	j.buttons = (r[3] >> 4 & 15) | (r[3] & 3) << 4 | (r[2] >> 5 & 1) << 6 | (r[2] >> 4 & 1) << 7 | (r[2] >> 6 & 3) << 8 | (r[3] >> 2 & 1) << 10;
	j.hat = hats[r[2] & 15];
	now = j;
}

void gamepad_in(struct usbin *x, int len);
void gamepad_in(struct usbin *x, int len)
{
	if (xbox)
		xbox_report(x->buf, len);
	else
		gamepad_report(x->buf, len);
}

/* usb.c: a HID interface that is no keyboard or mouse, with the size of its report descriptor; or an Xbox 360 pad's
 * (size -1). True if it is taken: then usb.c reads its reports into gamepad_in */
bool gamepad_start(struct usbdev *d, int intf, int size);
bool gamepad_start(struct usbdev *d, int intf, int size)
{
	static UBYTE desc[1024];
	if (there)
		return false;
	if (size < 0) {
		xbox = there = true;
		kprintf("usb: an Xbox 360 pad\n");
		return true;
	}
	if (size > (int)sizeof desc)
		size = sizeof desc;
	int n = usb_request(d, 0x81, 6, 0x2200, (UWORD)intf, desc, size);   /* GET_DESCRIPTOR, the report's */
	if (n <= 0 || !gamepad_parse(desc, n, cmdline_has("tabletjoy")))
		return false;
	(void)usb_request(d, 0x21, 10, 0, (UWORD)intf, NULL, 0);            /* SET_IDLE: only changes */
	kprintf("usb: a joystick, axes %d%d%d%d, %d buttons%s\n", axis_from[0] >= 0, axis_from[1] >= 0, axis_from[2] >= 0,
	        axis_from[3] >= 0, __builtin_popcount(buttons_got), got[HAT] ? ", a hat" : "");
	there = true;
	return true;
}

/* X_JOY: true if there is one */
bool usb_joy(struct joy *j);
bool usb_joy(struct joy *j)
{
	if (!there)
		return false;
	LONG size = j->size;
	*j = now;
	j->size = size;
	if (!j->type)                           /* no report yet: at rest */
		j->type = xbox || got[HAT] || __builtin_popcount(buttons_got) > 4 ? 2 : 1;
	if (!j->axes)
		j->axes = (axis_from[0] >= 0) | (axis_from[1] >= 0) << 1 | (axis_from[2] >= 0) << 2 | (axis_from[3] >= 0) << 3;
	return true;
}
