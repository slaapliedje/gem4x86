/*
 * The 68k runner's interrupts: what a program hangs into the vectors that
 * the ST's hardware would call.
 *
 * Nothing here runs at interrupt time. pump() looks at the clock and the
 * mouse and calls what is due, on the runner's own time: between two slices
 * of the program's instructions, and, every 20 ms, while the program waits
 * in one of the calls that wait() and key_wait() take over. So a hook never
 * runs in another program's time, and dies with its own.
 *
 * Served: etv_timer (50 Hz), the VBL vector and queue (50 Hz), vex_timv,
 * vex_butv, vex_motv, Kbdvbase's mousevec, Timer C's vector (200 Hz) and
 * Timers A, B and D in delay mode, however they were set up (Xbtimer or the
 * MFP's registers). A timer that is behind gets a few calls at once, not all.
 */
#include <stdbool.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include <mint/ssystem.h>
#include <mt_gem.h>
#include "../include/tos/vm86.h"
#include "run68k.h"

u32 vex[4];                             /* vex_timv, butv, motv, curv; 0: ours */
u8 iop[0x8000] = { [0x7A09] = 0x40, [0x7A15] = 0x40, [0x7A17] = 0x48 };                         /* the I/O page's registers that are there */

#define VEC(v)     rl(4 * (u32)(v))
#define HOOKED(v)  (VEC(v) != DEFVEC((u32)(v)))
#define OURS(a)    ((a) == 0 || (a) == SYSADDR(rts))
#define MOUSE_OURS(a) (OURS(a) || (a) == SYSADDR(mousedef))
#define V_VBL      28
#define V_TIMERC   69
#define V_ACIA     70                   /* the keyboard has sent something */

static u32 hz200(void)
{
	return (u32)Ssystem(S_GETLVAL, 0x4BA, 0);
}

/* ---- the I/O page ---------------------------------------------------------------- */

/* The chips every ST has, as memory that does nothing by itself, and the STE's
 * sound if there is a card to play it. Others (the blitter, SCC, IDE) are bus
 * errors: programs look for them so. */
int io_there(u32 a)
{
	a &= 0x7FFF;
	/* 000: the memory configuration; 604: the floppy controller, idle (games turn the drive off there) */
	return (a >= 0x200 && a < 0x280) || a < 0x10 || (a >= 0x604 && a < 0x610) || (a >= 0x800 && a < 0x900) || (snd_there && a >= 0x900 && a < 0x926) ||
	       (a >= 0x7A00 && a < 0x7A40) || (a >= 0x7C00 && a < 0x7C08);
}

static u8 port[2] = { 0x27, 0 };        /* the sound chip's ports; A: no drive selected, as TOS leaves it */

/* Giaccess, Ongibit, Offgibit: the sound itself is the kernel's */
int psg_shared;
u32 gi_access(u32 data, u32 reg)
{
	/* Players write all registers all the time, most as they are; only what changes needs the kernel. (13, the
	 * envelope's shape, starts it again.) Not while the kernel plays a list of its own: Dosound. */
	static u8 is[14];
	static u16 known;
	u32 r = reg & 15;
	if (r < 14) {
		if (!psg_shared && known >> r & 1 && (!(reg & 0x80) || (is[r] == (u8)data && r != 13)))
			return is[r];
		if (reg & 0x80) {
			is[r] = (u8)data;
			known |= (u16)(1 << r);
		}
		return (u32)__x86_trap14(28L, (long)(data & 0xFF), (long)(reg & 0x8F));
	}
	if (reg & 0x80)
		port[reg & 1] = (u8)data;
	return port[reg & 1];
}

/* ---- the STE's sample playback: its registers, and what tells of a buffer's end ---- */

int snd_there;                          /* a card: bridge_init */
static int ste_snd;                     /* played through the registers */
static int snd_intr[2];                 /* Setinterrupt: Timer A, MFP 7 */
static u32 snd_seen;                    /* of the kernel's count of buffer ends */

static u32 snd_passes(void)
{
	long p[4];
	(void)__x86_trap14(141L, (long)p);
	return (u32)p[2];
}

static u32 snd_addr(u32 r)              /* three bytes; the rest as the program's own */
{
	return (cur_bp & 0xFF000000) | (u32)iop[r] << 16 | (u32)iop[r + 2] << 8 | iop[r + 4];
}

static void snd_poke(u32 a)
{
	if (a == 0x901) {
		int v = iop[0x901] & 3;
		if ((v & 1) && !(__x86_trap14(136L, -1L) & 1)) {
			(void)__x86_trap14(132L, (long)(iop[0x921] >> 6 & 3) | 0x100);
			(void)__x86_trap14(133L, 0L, 0L);
			(void)__x86_trap14(130L, 6L, (long)(iop[0x921] & 3));
			(void)__x86_trap14(139L, 0L, 8L, 0L, 0L, 1L);
			(void)__x86_trap14(131L, 0L, (long)snd_addr(0x903), (long)snd_addr(0x90F));
			if (!ste_snd && !snd_intr[0] && !snd_intr[1])
				snd_seen = snd_passes();
			ste_snd = 1;
		}
		(void)__x86_trap14(136L, (long)v);
	} else if (ste_snd && (a & 1) && a >= 0x903 && a <= 0x913 && (a <= 0x907 || a >= 0x90F))
		/* the next pass's buffer, the bytes in any order; half of one is refused or changed in time */
		(void)__x86_trap14(131L, 0L, (long)snd_addr(0x903), (long)snd_addr(0x90F));
	else if (ste_snd && a == 0x921) {
		(void)__x86_trap14(132L, (long)(iop[0x921] >> 6 & 3) | 0x100);
		(void)__x86_trap14(130L, 6L, (long)(iop[0x921] & 3));
	}
}

static u32 snd_peek(u32 a)
{
	long p[4];
	if (a == 0x901)
		return (u32)__x86_trap14(136L, -1L) & 3;
	if (a == 0x909 || a == 0x90B || a == 0x90D) {
		(void)__x86_trap14(141L, (long)p);
		return (u32)p[0] >> (8 * ((0x90D - a) / 2)) & 0xFF;
	}
	return iop[a];
}

void snd_interrupt(int mfp7, int cause)
{
	if (!ste_snd && !snd_intr[0] && !snd_intr[1])
		snd_seen = snd_passes();
	snd_intr[mfp7 != 0] = cause & 1;
}

static int mfp_on(int n)                /* channels 8 to 15: enabled, not masked, hooked */
{
	int bit = 1 << (n & 7);
	return (iop[0x7A07] & bit) && (iop[0x7A13] & bit) && HOOKED(64 + n);
}

static int snd_waits(void)              /* does the program want to know of a buffer's end? */
{
	return ((ste_snd || snd_intr[0]) && (iop[0x7A19] & 15) == 8 && mfp_on(13)) ||
	       ((ste_snd || snd_intr[1]) && mfp_on(15));
}

/* Timer A counts them (event count mode); MFP 7 fires at each. */
static void snd_pump(void)
{
	static int left;
	static u8 data;
	if (!snd_there || !(ste_snd || snd_intr[0] || snd_intr[1]))
		return;
	u32 now = snd_passes(), n = now - snd_seen;
	snd_seen = now;
	for (; n && n < 1000; n--) {
		if ((ste_snd || snd_intr[0]) && (iop[0x7A19] & 15) == 8 && mfp_on(13)) {
			if (data != iop[0x7A1F] || left <= 0) {
				data = iop[0x7A1F];
				left = data ? data : 256;
			}
			if (--left == 0)
				interrupt(77, 6);
		}
		if ((ste_snd || snd_intr[1]) && mfp_on(15))
			interrupt(79, 6);
		if (n > 4)
			n = 4;                  /* far behind */
	}
}

/* ---- the keyboard's processor, for programs that talk to it themselves --------- */

static u8 rx[96], rxlast;               /* its answers, waiting in the ACIA */
static int rxn;
static int abs_xmax, abs_ymax;          /* the mouse in absolute mode, Initmous(2) */

void mouse_absolute(u32 param)
{
	/* the pointer is the program's own now: ours is hidden */
	static int hidden;
	if (st_rez >= 0 && (param != 0) != hidden) {
		short in[1] = { 1 };
		hidden = param != 0;
		handle_phys(hidden ? 123 : 122, !hidden, in);
	}
	abs_xmax = param ? (short)rw(param + 4) : 0;
	abs_ymax = param ? (short)rw(param + 6) : 0;
}

/* $0D, where is the mouse: $F7, what the buttons did since, x, y */
static void ikbd_where(void)
{
	static int was;
	int x, y, b, xm = abs_xmax ? abs_xmax : 638, ym = abs_ymax ? abs_ymax : 398, d;
	mouse_now(&x, &y, &b);
	if (st_rez >= 0) {
		x = x * xm / (st_w - 1);
		y = y * ym / (st_h - 1);
	}
	d = (b & ~was & 2) >> 1 | (~b & was & 2) | (b & ~was & 1) << 2 | (~b & was & 1) << 3;
	was = b;
	if (rxn > (int)sizeof rx - 6)
		return;
	rx[rxn++] = 0xF7;
	rx[rxn++] = (u8)d;
	rx[rxn++] = (u8)(x >> 8);
	rx[rxn++] = (u8)x;
	rx[rxn++] = (u8)(y >> 8);
	rx[rxn++] = (u8)y;
}

/* Does the program read the chip itself: in the interrupt's place, or in that of TOS's routine for it (Kbdvbase)? */
#define IKBDSYS    KBDV(8)
static bool own_acia(void) { return HOOKED(V_ACIA) || !OURS(IKBDSYS); }

/* The joystick is on the arrow keys, Ctrl fires. It is in port 1, as games have it; the mouse is in port 0. */
static u8 joy;                          /* up 1, down 2, left 4, right 8, fire 128 */
static bool joy_events = true, joy_asked, mouse_on = true, joy_answer, acia_used;

static void send(int n, u8 a, u8 b, u8 c)
{
	if (rxn > (int)sizeof rx - 8)
		return;
	rx[rxn++] = a;
	if (n > 1)
		rx[rxn++] = b;
	if (n > 2)
		rx[rxn++] = c;
}

void ikbd_byte(u8 v)
{
	static u8 cmd;
	static int params;                      /* of the last command, to come */
	if (params) {
		if (cmd == 0x09) {              /* the absolute mouse's largest x and y */
			int *m = params > 2 ? &abs_xmax : &abs_ymax;
			*m = (*m << 8 | v) & 0xFFFF;
		}
		if (!--params && cmd == 0x80 && v == 1) {               /* reset */
			joy_events = mouse_on = true;
			joy_asked = false;
			send(1, 0xF1, 0, 0);
		}
		return;
	}
	cmd = v;
	switch (v) {
	case 0x08: mouse_on = true; break;
	case 0x12: mouse_on = false; break;
	case 0x14: joy_events = joy_asked = true; break;
	case 0x15: joy_events = false; joy_asked = true; break;
	case 0x1A: joy_events = joy_asked = false; break;
	case 0x07: case 0x17: case 0x80: params = 1; break;
	case 0x0A: case 0x0B: case 0x0C: case 0x21: case 0x22: params = 2; break;
	case 0x09: params = 4; mouse_on = false; break;
	case 0x0E: params = 5; break;
	case 0x19: case 0x1B: params = 6; break;
	case 0x0D: ikbd_where(); break;
	case 0x16:                              /* how are the joysticks? */
		joy_asked = true;
		if (own_acia() || OURS(KBDV(6)))
			send(3, 0xFD, 0, joy);
		else
			joy_answer = true;
		break;
	}
}

static void joy_call(u8 head)           /* TOS's way: Kbdvbase's joyvec, with a packet of three */
{
	static u8 packet[4] __attribute__((aligned(4)));
	packet[0] = head;
	packet[1] = 0;
	packet[2] = joy;
	u32 at = (u32)packet + (head == 0xFD);  /* an answer comes without its header */
	struct gcall g = { .fn = KBDV(6), .d0 = joy, .a0 = at, .arg = at, .argsize = 4, .ipl = 6 };
	(void)call_regs(&g);
}

static bool acia_on(void)               /* the program reads the chip itself */
{
	return own_acia() && (iop[0x7A09] & 0x40) && (iop[0x7A15] & 0x40);
}

/* What the chip would have sent since the last time */
static void keys_pump(void)
{
	static unsigned long was[4], now[4];
	static const u8 dir[4] = { 0x48, 0x50, 0x4B, 0x4D };
	bool acia = own_acia(), vec = !OURS(KBDV(6));

	if (!acia && !vec)
		return;
	acia_used |= acia;
	if (__x86_trap14((long)X_VMINPUT, 5L, (long)now) != 1)
		memset(now, 0, sizeof now);
	u8 j = 0;
	for (int i = 0; i < 4; i++)
		if (now[dir[i] >> 5] >> (dir[i] & 31) & 1)
			j |= (u8)(1 << i);
	if (now[0] >> 0x1D & 1)
		j |= 0x80;
	for (int k = 1; acia && k < 0x74; k++)
		if ((now[k >> 5] ^ was[k >> 5]) >> (k & 31) & 1) {
			bool stick = k == 0x1D || k == 0x48 || k == 0x50 || k == 0x4B || k == 0x4D;
			if (!stick || !joy_asked)
				send(1, (u8)(k | (now[k >> 5] >> (k & 31) & 1 ? 0 : 0x80)), 0, 0);
		}
	memcpy(was, now, sizeof was);
	if (j != joy) {
		joy = j;
		if (joy_events && acia)
			send(2, 0xFF, joy, 0);
		else if (joy_events)
			joy_call(0xFF);
	}
	if (joy_answer && !acia) {
		joy_answer = false;
		joy_call(0xFD);
	}
	for (int n = 0; n < 64 && rxn && acia_on(); n++) {
		int before = rxn;
		if (HOOKED(V_ACIA))
			interrupt(V_ACIA, 6);
		else {
			struct gcall g = { .fn = IKBDSYS, .ipl = 6 };
			(void)call_regs(&g);
		}
		if (rxn >= before)
			break;                  /* it didn't read: later again */
	}
}

/* The program ends: what was typed for it is not the desktop's */
void keys_drop(void)
{
	while (acia_used && Bconstat(2))
		(void)Bconin(2);
	acia_used = false;
}

u32 io_read(u32 a)
{
	static u8 beam;
	a &= 0x7FFF;
	switch (a) {
	case 0x205: case 0x207: case 0x209:
		return st_counter(a);
	case 0x7A01:                            /* GPIP: colour monitor, printer busy, no interrupt */
		return rxn && own_acia() ? 0xA1 : 0xB1;
	case 0x7A21:
		if (st_rez >= 0)
			return st_timerb_read();
		/* fall through */
	case 0x7A1F: case 0x7A23: case 0x7A25:
		return --beam;                  /* timers count down */
	case 0x7C00:                            /* ACIAs: ready to send; has something come? */
		return rxn ? 0x83 : 2;
	case 0x7C02:
		if (rxn > 0) {
			rxlast = rx[0];
			memmove(rx, rx + 1, (size_t)--rxn);
		}
		return rxlast;
	case 0x7C04:
		return 2;
	case 0x7C06:
		return 0;
	}
	if (a >= 0x800 && a < 0x900)
		return a & 2 ? 0xFF : gi_access(0, iop[0x800] & 15);
	if (a >= 0x900 && a < 0x926)
		return snd_peek(a);
	return iop[a];
}

void io_write(u32 a, u32 v)
{
	a &= 0x7FFF;
	if (a >= 0x800 && a < 0x900) {
		if (a & 2)
			(void)gi_access(v, 0x80 | (iop[0x800] & 15));
		else
			iop[0x800] = (u8)v;
		return;
	}
	if (a == 0x7C02) {
		ikbd_byte((u8)v);
		return;
	}
	if (a >= 0x7A0B && a <= 0x7A11)         /* pending, in service: writing 0 clears, 1 doesn't */
		return;
	iop[a] = (u8)v;
	if (a == 0x7A21)
		st_timerb_set = 1;
	if (a < 0x280)
		st_poke(a);
	if (a >= 0x900 && a < 0x926)
		snd_poke(a);
}

/* Mfpint, Jenabint, Jdisint: interrupt n of the MFP's 16 */
void mfp_enable(int n, int on)
{
	u32 r = n & 8 ? 0x7A07 : 0x7A09, bit = 1u << (n & 7);
	for (u32 k = 0; k <= 12; k += 12)       /* IERA/B and IMRA/B */
		iop[r + k] = (u8)(on ? iop[r + k] | bit : iop[r + k] & ~bit);
}

/* Xbtimer(timer, control, data, vector) */
void xbtimer(int t, u32 ctrl, u32 data, u32 vec)
{
	static const u8 num[4] = { 13, 8, 5, 4 };
	if (t < 0 || t > 3)
		return;
	switch (t) {
	case 0: iop[0x7A19] = (u8)ctrl; iop[0x7A1F] = (u8)data; break;
	case 1: iop[0x7A1B] = (u8)ctrl; iop[0x7A21] = (u8)data; break;
	case 2: return;                         /* the system's */
	case 3: iop[0x7A1D] = (u8)((iop[0x7A1D] & 0xF0) | (ctrl & 7)); iop[0x7A25] = (u8)data; break;
	}
	if (vec != 0xFFFFFFFFu)
		wl(4 * (64 + num[t]), vec);
	mfp_enable(num[t], 1);                  /* stopped or not: something else may start it */
}

/* How often Timer A, B or D runs out, in 1/1000 a second; 0 if it doesn't. */
static u32 timer_rate(int t)
{
	static const u8 div[8] = { 0, 4, 10, 16, 50, 64, 100, 200 };
	static const struct { u16 ctrl, data; u8 n; } tm[3] = {
		{ 0x7A19, 0x7A1F, 13 }, { 0x7A1B, 0x7A21, 8 }, { 0x7A1D, 0x7A25, 4 } };
	u32 r = tm[t].n & 8 ? 0x7A07 : 0x7A09, bit = 1u << (tm[t].n & 7), d = div[iop[tm[t].ctrl] & 7];
	if (!d || (t < 2 && iop[tm[t].ctrl] & 8) || !(iop[r] & bit) || !(iop[r + 12] & bit) || !HOOKED(64 + tm[t].n))
		return 0;
	u32 n = iop[tm[t].data] ? iop[tm[t].data] : 256;
	return (u32)(2457600000ull / (d * n));
}

int timerb_live(void)
{
	return (iop[0x7A07] & 1) && (iop[0x7A13] & 1) && HOOKED(72);
}

/* ---- the mouse ---------------------------------------------------------------------- */

void mouse_now(int *x, int *y, int *b)
{
	static short c[12], i[2], p[4], o[2];
	memset(c, 0, sizeof c);
	c[0] = 124;
	c[6] = 1;
	vdi_native(c, i, p, o, p);
	*x = p[0];
	*y = p[1];
	*b = o[0];
	st_mouse(x, y);
}

static void mouse_pump(void)
{
	static int ox = -1, oy, ob;
	static bool no_arrow;
	static u8 packet[4] __attribute__((aligned(4)));
	int x, y, b;
	mouse_now(&x, &y, &b);
	if (ox < 0) {
		ox = x;
		oy = y;
		ob = b;
	}
	linea_mouse(x, y, b);
	u32 mv = KBDV(4);
	bool taken = !MOUSE_OURS(mv);
	u16 hits = sys.mousehits;
	bool moved = x != ox || y != oy;
	bool acia = own_acia() && mouse_on;
	if (taken || acia)
		while (x != ox || y != oy || b != ob) {         /* as the keyboard's chip would say it */
			int dx = x - ox, dy = y - oy;
			dx = dx > 127 ? 127 : dx < -127 ? -127 : dx;
			dy = dy > 127 ? 127 : dy < -127 ? -127 : dy;
			packet[0] = (u8)(0xF8 | (b & 1) << 1 | (b & 2) >> 1);
			packet[1] = (u8)dx;
			packet[2] = (u8)dy;
			if (acia)
				send(3, packet[0], packet[1], packet[2]);
			else {
				struct gcall g = { .fn = mv, .a0 = (u32)packet, .arg = (u32)packet, .argsize = 4, .ipl = 6 };
				(void)call_regs(&g);
			}
			ox += dx;
			oy += dy;
			if (x == ox && y == oy)
				ob = b;
		}
	/* TOS's arrow moves in the mouse's own handler: a program that has put
	 * another there and doesn't call it has none (its own picture covers it) */
	if (st_rez >= 0 && (taken ? moved : no_arrow)) {
		bool none = taken && sys.mousehits == hits;
		if (none != no_arrow) {
			no_arrow = none;
			st_pointer(!none);
		}
	}
	if (b != ob && !OURS(vex[1])) {
		struct gcall g = { .fn = vex[1], .d0 = (u32)b, .ipl = 6 };
		(void)call_regs(&g);
	}
	if (x != ox || y != oy) {
		if (!OURS(vex[2])) {
			struct gcall g = { .fn = vex[2], .d0 = (u32)x, .d1 = (u32)y, .ipl = 6 };
			(void)call_regs(&g);
		}
		if (!OURS(vex[3])) {
			struct gcall g = { .fn = vex[3], .d0 = (u32)x, .d1 = (u32)y, .ipl = 6 };
			(void)call_regs(&g);
		}
	}
	ox = x;
	oy = y;
	ob = b;
}

/* ---- the clock ----------------------------------------------------------------------- */

static int vbl_queue(int run)
{
	u32 q = rl(0x456), n = rw(0x454);
	int any = 0;
	for (u32 i = 0; i < n && i < 64 && q; i++) {
		u32 f = rl(q + 4 * i);
		if (!f)
			continue;
		any = 1;
		if (run) {
			struct gcall g = { .fn = f, .ipl = 4 };
			(void)call_regs(&g);
		}
	}
	return any;
}

/* Is there anything to serve while the program waits? */
int hooks_on(void)
{
	return st_rez >= 0 || own_acia() || !OURS(KBDV(6)) || !OURS(vex[0]) || !OURS(vex[1]) || !OURS(vex[2]) || !OURS(vex[3]) || !OURS(rl(0x400)) ||
	       !MOUSE_OURS(KBDV(4)) || HOOKED(V_VBL) || HOOKED(V_TIMERC) || vbl_queue(0) ||
	       timer_rate(0) || timer_rate(1) || timer_rate(2) || snd_waits();
}

void interrupt(int vec, int ipl)
{
	struct gcall g = { .fn = VEC(vec), .vec = vec, .ipl = ipl };
	(void)call_regs(&g);
}

static int busy;
void hooks_reset(void) { busy = 0; }    /* a hook ended the program */

static int running, frame_due;
static int real[4], nreal;              /* vectors for run_guest to take */

unsigned st_count[3];
/* The screen as it is now. On a slow PC that can take longer than a frame lasts (a new background colour is all of it):
 * then frames are left out, so that the program has at least as much time as this. */
static void frame_show(int free)
{
	static u32 rest;
	u32 t = hz200();
	if ((int)(rest - t) > 0 && rest - t < 100)
		return;
	st_frame(free);
	st_count[2]++;
	u32 e = hz200();
	rest = e + (e - t);
}

void pump(void)
{
	static u32 last, frame, acc[3];
	static const u8 vecs[3] = { 77, 72, 68 };

	if (busy)
		return;
	u32 now = hz200(), dt = now - last;
	if (!last)
		dt = 0;
	if (!dt && last)
		return;
	busy = 1;
	last = now;
	low_due = 1;
	int ipl = (int)(REG(SR) >> 8 & 7);
	if (dt > 40)
		dt = 40;                        /* it was stopped or somewhere else for long */
	if (ipl < 6) {
		for (int t = 0; t < 3; t++) {
			u32 rate = timer_rate(t);
			if (!rate)
				continue;
			acc[t] += rate / 200 * dt;
			for (int k = 0; acc[t] >= 1000 && k < 128; k++) {
				acc[t] -= 1000;
				if (t == 2 && running) {        /* once: see pump_running */
					real[nreal++ & 3] = vecs[t];
					acc[t] = 0;
					break;
				}
				interrupt(vecs[t], 6);
				if (!timer_rate(t))
					acc[t] = 0;     /* it stopped itself */
			}
			if (acc[t] >= 1000)
				acc[t] = 0;
		}
		if (HOOKED(V_TIMERC))
			for (u32 k = 0; k < dt; k++)
				interrupt(V_TIMERC, 6);
		snd_pump();
		keys_pump();
	}
	frame += dt;
	int due = frame >= 4;
	if (due)
		(void)st_counter(0);            /* to the top */
	for (int k = 0; frame >= 4; frame -= 4, k++) {
		st_count[0]++;                  /* frames there were, what the program got of them, what was shown */
		if (k > 2)
			continue;
		st_count[1]++;
		if (ipl < 6) {
			if (!OURS(rl(0x400))) {
				struct gcall g = { .fn = rl(0x400), .arg = 20, .argsize = 2, .ipl = 6 };
				(void)call_regs(&g);
			}
			if (!OURS(vex[0])) {
				struct gcall g = { .fn = vex[0], .d0 = 20, .arg = 20, .argsize = 2, .ipl = 6 };
				(void)call_regs(&g);
			}
		}
		if (ipl < 4) {
			if (HOOKED(V_VBL)) {
				if (running)
					real[nreal++ & 3] = V_VBL;
				else
					interrupt(V_VBL, 4);
			}
			if ((short)rw(0x452) > 0)
				(void)vbl_queue(1);
		}
	}
	if (frame_due) {                        /* the interrupt has set this frame's colours */
		frame_due = 0;
		frame_show(ipl < 6);
	} else if (due && running && HOOKED(V_VBL))
		frame_due = 1;
	else if (due)
		frame_show(ipl < 6);
	if (linea_on || hooks_on())
		mouse_pump();
	busy = 0;
}

/* A program may do more in an interrupt than return: Spectrum 512 changes
 * the frame on the stack and goes on somewhere else. So while the program
 * runs its own code, the VBL and Timer D, which Spectrum has the VBL start,
 * are real interrupts, for run_guest's loop to take. The vector, or 0. */
int pump_running(void)
{
	if (!nreal) {
		running = 1;
		pump();
		running = 0;
	}
	if (nreal > 4)
		nreal = 4;
	return nreal ? real[--nreal] : 0;
}

/* ---- waiting --------------------------------------------------------------------------- */

void nap(void)
{
	(void)Fselect(20, 0L, 0L, 0L);
	pump();
}

/* Bconin and the like: until there is a key */
void key_wait(void)
{
	if (hooks_on())
		while (!Bconstat(2))
			nap();
}

/* The AES's evnt_ calls (20 to 25), as evnt_multi calls of 20 ms at most.
 * Fills in intout and the message like the call itself. */
void aes_wait(int op, const short *in, short *out, short *msg)
{
	short mi[16], mo[8];
	int want, left = 0, timed = 0;
	u32 start = hz200();

	memset(mi, 0, sizeof mi);
	switch (op) {
	case 20: want = MU_KEYBD; break;
	case 21: want = MU_BUTTON; memcpy(mi + 1, in, 6); break;
	case 22: want = MU_M1; memcpy(mi + 4, in, 10); break;
	case 23: want = MU_MESAG; break;
	case 24: want = MU_TIMER; mi[14] = in[0]; mi[15] = in[1]; break;
	default: memcpy(mi, in, sizeof mi); want = mi[0]; break;
	}
	if (want & MU_TIMER) {
		timed = 1;
		left = (int)((u32)(u16)mi[15] << 16 | (u16)mi[14]);
		if (left < 0)
			left = 0x7FFFFFFF;
	}
	for (;;) {
		int gone = (int)(hz200() - start) * 5, rest = timed ? left - gone : 20;
		mi[0] = (short)(want | MU_TIMER);
		mi[14] = (short)(rest < 0 ? 0 : rest > 20 ? 20 : rest);
		mi[15] = 0;
		aes_native(25, 16, 7, 1, mi, mo, (long)msg);
		if (st_shared()) {
			static u32 taken;
			if (hz200() - taken > 10) {
				st_give(0);
				st_take(1);
				taken = hz200();
			}
		}
		pump();
		int got = mo[0] & want & ~MU_TIMER;
		if (timed && rest <= 20 && (mo[0] & MU_TIMER))
			got |= MU_TIMER;
		if (got) {
			mo[0] = (short)got;
			break;
		}
	}
	switch (op) {
	case 20: out[0] = mo[5]; break;
	case 21: out[0] = mo[6]; memcpy(out + 1, mo + 1, 8); break;
	case 22: out[0] = 1; memcpy(out + 1, mo + 1, 8); break;
	case 23: case 24: out[0] = 1; break;
	default: memcpy(out, mo, 14); break;
	}
}
