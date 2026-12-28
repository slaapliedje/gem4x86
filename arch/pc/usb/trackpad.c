/* Apple's trackpads of about 2008 to 2012 (MacBooks with a glass pad whose surface is the button). As a
 * mouse they know one finger; switched to their own mode they report every finger. Request and layout
 * as in Linux's bcm5974 driver. One finger moves the pointer, two scroll; the pad pressed with two is the right button. */
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/panic.h>
#include "usb.h"

void bios_wheel(int right, int down);   /* kernel/kbd.c */

#define HEAD 30                         /* bytes before the fingers; the button is the 16th */
#define FINGER 28
#define MOST (HEAD + 16 * FINGER)

static const UWORD known[] = {          /* those with this layout, ANSI, ISO and JIS */
	0x0223, 0x0224, 0x0225, 0x0230, 0x0231, 0x0232, 0x0236, 0x0237, 0x0238, 0x023F, 0x0240, 0x0241, 0x0242, 0x0243, 0x0244,
	0x0245, 0x0246, 0x0247, 0x0249, 0x024A, 0x024B, 0x024C, 0x024D, 0x024E, 0x0252, 0x0253, 0x0254, 0x0259, 0x025A, 0x025B,
	0x0262, 0x0263, 0x0264 };

static UBYTE rep[MOST + 64];
static int have, was_n, buttons, rest_x, rest_y, roll_x, roll_y;
static int lx[2], ly[2];

static int s16(const UBYTE *p) { return (short)(p[0] | p[1] << 8); }

/* slowly: 1 dot for 8 units (a hand's width is 9600); quickly: up to three times as far */
static int speed(int d, int fast, int *rest)
{
	int k = 32 + (fast > 160 ? 80 : fast / 2), v = d * k + *rest, out = v / 256;
	*rest = v - out * 256;
	return out;
}

static void report(int len)
{
	int x[2] = { 0, 0 }, y[2] = { 0, 0 }, n = 0, dx = 0, dy = 0;
	if (len < HEAD)
		return;
	for (int at = HEAD; at + FINGER <= len; at += FINGER) {
		const UBYTE *f = rep + at;
		if (!s16(f + 16))               /* not touching (any more) */
			continue;
		if (n < 2) {
			x[n] = s16(f + 2);
			y[n] = -s16(f + 4);     /* theirs grows upwards */
		}
		n++;
	}
	bool down = rep[15] != 0;
	if (!down)
		buttons = 0;
	else if (!buttons)                      /* what it is when it goes down counts */
		buttons = n == 2 ? 1 : 2;       /* (the IKBD's order: 2 left, 1 right) */
	if (n && n == was_n && n <= 2) {
		if (n == 1) {
			dx = x[0] - lx[0];
			dy = y[0] - ly[0];
		} else {
			int d0 = x[0] - lx[0], e0 = y[0] - ly[0], d1 = x[1] - lx[1], e1 = y[1] - ly[1];
			if (buttons) {          /* one holds the button, the other drags */
				bool second = (d1 < 0 ? -d1 : d1) + (e1 < 0 ? -e1 : e1) > (d0 < 0 ? -d0 : d0) + (e0 < 0 ? -e0 : e0);
				dx = second ? d1 : d0;
				dy = second ? e1 : e0;
			} else {
				roll_x += (d0 + d1) / 2;
				roll_y += (e0 + e1) / 2;
				/* the page goes with the fingers */
				for (; roll_y >= 220; roll_y -= 220) bios_wheel(0, -1);
				for (; roll_y <= -220; roll_y += 220) bios_wheel(0, 1);
				for (; roll_x >= 320; roll_x -= 320) bios_wheel(-1, 0);
				for (; roll_x <= -320; roll_x += 320) bios_wheel(1, 0);
			}
		}
		if (dx > 1500 || dx < -1500 || dy > 1500 || dy < -1500)
			dx = dy = 0;            /* another finger than before */
	} else
		roll_x = roll_y = rest_x = rest_y = 0;
	was_n = n;
	for (int i = 0; i < 2; i++) {
		lx[i] = x[i];
		ly[i] = y[i];
	}
	int fast = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
	static int told;
	int mx = speed(dx, fast, &rest_x), my = speed(dy, fast, &rest_y);
	if (mx || my || buttons != told) {
		told = buttons;
		bios_mouse(buttons, mx, my);
	}
}

/* The other channel, a mouse: that is what counts until fingers have been reported. */
static ULONG reports;
void trackpad_mouse(struct usbin *x, int len)
{
	const UBYTE *r = x->buf;
	if (reports || len < 3)
		return;
	if (len >= 4 && r[0] == 2)              /* with its number in front: button, x, y */
		r++;
	bios_mouse((r[0] & 1) << 1 | (r[0] >> 1 & 1), (signed char)r[1], (signed char)r[2]);
}

/* A report ends with a packet that is not full. Drivers that fetch only a packet at a time bring it in pieces. */
void trackpad_in(struct usbin *x, int len)
{
	if (have + len > (int)sizeof rep)
		have = 0;
	memcpy(rep + have, x->buf, (size_t)len);
	have += len;
	if (len % x->mps == 0 && len && have < MOST)
		return;
	len = have;
	have = 0;
	if (len == 2)                           /* its answer to the change of mode */
		return;
	if (len >= HEAD + FINGER)
		reports++;
	report(len);
}

bool trackpad_known(UWORD vendor, UWORD product)
{
	if (vendor == 0x05AC && !cmdline_has("notrackpad"))
		for (unsigned i = 0; i < sizeof known / sizeof *known; i++)
			if (known[i] == product)
				return true;
	return false;
}

/* How many bytes a report has at most: it reports fingers from now on. Negative: it would not. */
int trackpad_start(struct usbdev *d)
{
	UBYTE m[8] = { 0 };
	int r = usb_request(d, 0xA1, 1, 0x300, 0, m, 8);
	if (r != 8)
		return r < 0 ? -100 + r : -200 - r;
	m[0] = 1;
	r = usb_request(d, 0x21, 9, 0x300, 0, m, 8);
	return r < 0 ? -300 + r : MOST;
}
