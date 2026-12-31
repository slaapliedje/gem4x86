/* The game port (201h). Writing to it starts four timers, which stay high for as long as an axis is far; bits 4 to 7
 * are buttons. Microsoft's SideWinders of 1996 and later send their state digitally instead: after the write come 16
 * clocks on bit 4, and at each rising edge bits 5 to 7 have three bits of 48:
 *   0-8 buttons (0: pressed), 9-18 x, 19-28 y, 29-35 throttle, 36-41 twist, 42-45 the hat, odd parity over all.
 * Time is counted in port reads, which take about 1 us on any ISA bus: a 486 has no better clock. */
#include <stdbool.h>
#include <stdint.h>
#include <tos/kstring.h>
#include <tos/types.h>
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/joy.h>
#include <tos/panic.h>
#include "io.h"

#define JOY 0x201
bool joy_get(struct joy *j);
const char *usb_joy_name(int n, ULONG *id);      /* usb/gamepad.c */
bool usb_joy_n(int n, struct joy *j);

static struct joy now;
static LONG middle[4];
static ULONG read_at, looked_at;
static bool looked;

#ifdef __x86_64__
typedef unsigned long long FLAGS;
#else
typedef ULONG FLAGS;
#endif
static FLAGS quiet(void) { FLAGS f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f) : : "memory"); return f; }
static void loud(FLAGS f) { __asm__ volatile("push %0; popf" : : "r"(f) : "memory", "cc"); }

static int packet(UBYTE *three)         /* how many clocks came, at most 64 */
{
	int n = 0, left = 1500;                 /* until the first one; then 100 for each */
	FLAGS f = quiet();
	outb(JOY, 0);
	UBYTE was = inb(JOY), v;
	bool begun = false;
	while (left-- > 0 && n < 64) {
		v = inb(JOY);
		if (was & ~v & 0x10) {
			begun = true;
			left = 100;
		} else if (begun && (v & ~was & 0x10)) {
			three[n++] = v >> 5;
			left = 100;
		}
		was = v;
	}
	loud(f);
	return n;
}

static bool sidewinder(void)
{
	UBYTE t[64], bit[48];
	int n = packet(t), odd = 0;
	if (n != 16 && n != 48)                 /* three at a time, or one */
		return false;
	for (int i = 0; i < 48; i++)
		odd ^= bit[i] = n == 16 ? t[i / 3] >> i % 3 & 1 : t[i] & 1;
	if (!odd)
		return false;
#define BITS(at, k) ({ LONG v_ = 0; for (int i_ = 0; i_ < (k); i_++) v_ |= (LONG)bit[(at) + i_] << i_; v_; })
	LONG hat = BITS(42, 4);
	if (hat > 8)
		return false;
	now.type = 2;
	now.axes = 15;
	now.axis[0] = BITS(9, 10) - 512;
	now.axis[1] = BITS(19, 10) - 512;
	now.axis[2] = BITS(36, 6) * 16 - 512;
	now.axis[3] = BITS(29, 7) * 8 - 512;
	now.buttons = ~BITS(0, 9) & 0x1FF;
	now.hat = hat;
	return true;
}

static bool ordinary(bool first)
{
	LONG n[4] = { 0, 0, 0, 0 };
	FLAGS f = quiet();
	UBYTE v = 0, want = first ? 15 : (UBYTE)now.axes, up;
	outb(JOY, 0);
	up = want;
	for (int k = 1; up && k < 4000; k++) {
		v = inb(JOY);
		for (int i = 0; i < 4; i++)
			if ((up >> i & 1) && !(v >> i & 1)) {
				n[i] = k;
				up &= (UBYTE)~(1 << i);
			}
	}
	loud(f);
	if (first) {
		now.axes = 15 & ~up;
		if ((now.axes & 3) != 3 || n[0] < 4 || n[1] < 4)
			return false;
		memcpy(middle, n, sizeof middle);
	}
	now.type = 1;
	now.hat = 0;
	now.buttons = ~v >> 4 & 15;
	for (int i = 0; i < 4; i++)
		if (now.axes >> i & 1) {
			LONG a = up >> i & 1 ? 511 : (n[i] - middle[i]) * 512 / (middle[i] ? middle[i] : 1);
			now.axis[i] = a < -512 ? -512 : a > 511 ? 511 : a;
		}
	return true;
}

static void look(void)                  /* what is there? */
{
	UBYTE t[64];
	char s[65];
	int n;
	memset(&now, 0, sizeof now);
	outb(JOY, 0);
	if (inb(JOY) == 0xFF && inb(JOY) == 0xFF && !ordinary(true)) {
		if (!looked) kprintf("joystick: none\n");
		return;
	}
	for (int k = 0; k < 4; k++) {
		for (int i = 0; i < 6000; i++)  /* it has to come to rest */
			(void)inb(JOY);
		if (sidewinder()) {
			kprintf("joystick: a digital SideWinder\n");
			return;
		}
	}
	memset(&now, 0, sizeof now);
	if (ordinary(true)) {
		kprintf("joystick: an ordinary one, axes %x, middle %d %d\n", (unsigned)now.axes, (int)middle[0], (int)middle[1]);
		return;
	}
	memset(&now, 0, sizeof now);
	if (looked)
		return;
	for (int i = 0; i < 6000; i++)
		(void)inb(JOY);
	n = packet(t);
	for (int i = 0; i < n; i++)
		s[i] = (char)('0' + t[i]);
	s[n] = 0;
	kprintf("joystick: not understood: rests at %02x, %d clocks: %s\n", inb(JOY), n, s);
}

/* The calibrations, each for one kind of stick */
#define NCAL 8
static struct joyset cals[NCAL];
static ULONG chosen;                    /* the id of the one games get; 0: the first */

static struct joycal *cal_of(ULONG id, bool new_)
{
	static int next;
	for (int i = 0; i < NCAL; i++)
		if (cals[i].id == id)
			return &cals[i].cal;
	if (!new_)
		return NULL;
	for (int i = 0; i < NCAL; i++)
		if (!cals[i].id) {
			cals[i].id = id;
			return &cals[i].cal;
		}
	next = (next + 1) % NCAL;               /* all in use: one of the older */
	cals[next].id = id;
	return &cals[next].cal;
}

static void calibrate(struct joy *j, ULONG id)
{
	const struct joycal *c = cal_of(id, false);
	for (int i = 0; c && i < 4; i++) {
		int lo = c->low[i], mid = c->middle[i], hi = c->high[i], v = j->axis[i] - mid;
		if (!(j->axes >> i & 1) || mid - lo < 32 || hi - mid < 32)
			continue;
		v = v < 0 ? v * 512 / (mid - lo) : v * 511 / (hi - mid);
		if (i < 3 && v > -10 && v < 10)         /* at rest it is never quite still */
			v = 0;
		j->axis[i] = v < -512 ? -512 : v > 511 ? 511 : v;
	}
}

static bool port_get(struct joy *j)      /* the one at the game port, as it comes */
{
	static int bad;
	ULONG t = sv.hz_200;
	if (cmdline_has("fakejoy")) {           /* for the tests: far left, twist half right, the trigger */
		now = (struct joy){ .type = 2, .axes = 7, .axis = { -512, 0, 256 }, .buttons = 1, .hat = 0 };
	} else if (cmdline_has("movejoy")) {    /* as a real one: at rest, a bit to the right; from 40 s on it goes round, a second for each */
		static const short x[8] = { -400, 30, 30, 30, 480, 30, 30, 30 }, y[8] = { -20, -20, 380, -20, -20, -20, -450, -20 };
		ULONG k = t < 8000 ? 1 : (t - 8000) / 200 % 8;
		now = (struct joy){ .type = 2, .axes = 15, .axis = { x[k], y[k], x[k] / 2, y[k] }, .buttons = t < 8000 ? 0 : 1 << k & 0x155, .hat = (int)(t < 8000 ? 0 : k + 1) };
	} else if (cmdline_has("movepad")) {    /* a pad: everything goes round, a second for each */
		static const short x[4] = { -500, 200, 480, 0 }, y[4] = { 0, -400, 100, 500 };
		ULONG k = t / 200 % 13;
		now = (struct joy){ .type = 2, .axes = 15, .axis = { x[k & 3], y[k & 3], y[k & 3], x[k & 3] }, .buttons = 1 << k | 1 << (k + 5) % 13, .hat = (int)k % 9, .pad = 2,
		                    .trigger = { (int)(t % 1000), (int)(1000 - t % 1000) } };
	} else if (!now.type) {
		if (!looked || t - looked_at > 600) {
			look();
			looked = true;
			looked_at = read_at = t;
		}
	} else if (t - read_at > 1) {           /* not more than 100 times a second */
		read_at = t;
		if (now.type == 1)
			ordinary(false);
		else if (sidewinder())
			bad = 0;
		else if (++bad > 50) {          /* pulled out? */
			bad = 0;
			now.type = 0;
		}
	}
	LONG size = j->size;
	*j = now;
	j->size = size;
	return now.type != 0;
}

static bool port_there(void)            /* without reading it, which takes a millisecond */
{
	struct joy j = { .size = sizeof j };
	return now.type || port_get(&j);
}

/* Number n of all: its id and name, 0: there is none */
static ULONG which(int n, const char **name)
{
	ULONG id = 0;
	if (port_there() && !n--) {
		*name = now.type == 2 ? "A digital SideWinder" : "An ordinary joystick";
		return JOY_PORT;
	}
	*name = usb_joy_name(n, &id);
	return *name ? id : 0;
}

static bool state(int n, struct joy *j)
{
	const char *name;
	ULONG id = which(n, &name);
	if (!id)
		return false;
	if (id == JOY_PORT ? !port_get(j) : !usb_joy_n(n - port_there(), j))
		return false;
	calibrate(j, id);
	return true;
}

static int used(void)                   /* the number of the one for games */
{
	const char *name;
	ULONG id;
	for (int n = 0; chosen && (id = which(n, &name)) != 0; n++)
		if (id == chosen)
			return n;
	return 0;
}

bool joy_get(struct joy *j)
{
	return state(used(), j);
}

/* X_JOYCAL, the calibration of the one for games; and X_JOYS (tos/joy.h). The addresses have been checked. */
LONG joy_cal(bool set, struct joycal *c);
LONG joy_all(ULONG op, int n, void *p);
LONG joy_cal(bool set, struct joycal *c)
{
	static const struct joycal none;
	const char *name;
	ULONG id = which(used(), &name);
	struct joycal *p = cal_of(id ? id : JOY_PORT, set);
	if (set)
		*p = *c;
	else
		*c = p ? *p : none;
	return 1;
}

LONG joy_all(ULONG op, int n, void *p)
{
	const char *name;
	ULONG id;
	switch (op) {
	case 0:
		for (n = 0; which(n, &name); n++)
			;
		return n;
	case 1: {
		struct joyinfo *i = p;
		struct joy j = { .size = sizeof j };
		if (n < 0 || !(id = which(n, &name)))
			return 0;
		i->id = (unsigned)id;
		i->chosen = n == used();
		i->type = state(n, &j) ? j.type : 0;
		int k = 0;
		for (; name[k] && k < (int)sizeof i->name - 1; k++)
			i->name[k] = name[k];
		i->name[k] = 0;
		return 1;
	}
	case 2: {
		struct joy j = { .size = sizeof j }, *to = p;
		if (n < 0 || !state(n, &j))
			return 0;
		LONG size = to->size;
		memcpy(to, &j, (size_t)(size < (LONG)sizeof j ? size : (LONG)sizeof j));       /* an older program has a smaller one */
		to->size = size;
		return 1;
	}
	case 3: chosen = *(unsigned *)p; return 1;
	case 4: *(unsigned *)p = (unsigned)chosen; return 1;
	case 5: {
		struct joyset *s = p;
		const struct joycal *c = cal_of(s->id, false);
		if (!s->id || !c)
			return 0;
		s->cal = *c;
		return 1;
	}
	case 6: {
		const struct joyset *s = p;
		if (!s->id)
			return 0;
		*cal_of(s->id, true) = s->cal;
		return 1;
	}
	}
	return -32;
}
