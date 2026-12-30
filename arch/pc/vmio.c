/* What the DOS runner needs of the PC besides its processor (tos/vm86.h):
 * the keyboard and mouse as they come, the screen's address, the VGA BIOS's
 * fonts. One program at a time has the keyboard. */
#include <tos/types.h>
#include <tos/arch.h>
#include <tos/bios.h>
#include <tos/fb.h>
#include <tos/kstring.h>
#include <tos/panic.h>
#include <tos/vm86.h>
#include <tos/console.h>
#include <stddef.h>
#include "io.h"

int x86_curpid(void);
void kbd_down(int me, ULONG *to);        /* kernel/kbd.c */
void pc_keys_up(void);                  /* pc.c: forget what is held down */

extern const struct { ULONG fb[5]; UBYTE font[9728]; } vesa_fb;         /* vesablob.S */

static int owner = -1;
#ifndef __x86_64__
static bool keep_gus;
#endif
#ifndef __x86_64__
static int vga_owner = -1;              /* has the graphics card */
#endif
static UBYTE keys[128];
static volatile int head, tail;
static LONG dx, dy, buttons;

bool raw_key(UBYTE code, bool e0, bool released);
static bool guard;                      /* its owner wants us to watch for Ctrl, Alt and Del (X_VMINPUT 4) */
bool scr_end(void);
bool raw_key(UBYTE code, bool e0, bool released)        /* true: taken */
{
	static UBYTE mods;                      /* 1 Ctrl, 2 Alt */
	UBYTE m = code == 0x1D ? 1 : code == 0x38 ? 2 : 0;
	mods = (UBYTE)(released ? mods & ~m : mods | m);
	if (owner < 0)
		return false;
	if (guard && mods == 3 && code == 0x53 && !released && scr_end())
		return true;
	if (((head - tail) & 127) < 124) {
		if (e0) {
			keys[head] = 0xE0;
			head = (head + 1) & 127;
		}
		keys[head] = (UBYTE)(code | (released ? 0x80 : 0));
		head = (head + 1) & 127;
	}
	return true;
}

static int pressed;
bool raw_mouse(int b, int x, int y);
bool raw_mouse(int b, int x, int y)                     /* b as the IKBD's: 2 left, 1 right */
{
	if (owner < 0)
		return false;
	dx += x;
	dy += y;
	buttons = (b >> 1 & 1) | (b & 1) << 1;
	pressed |= buttons;
	return true;
}

#ifndef __x86_64__
extern UBYTE vesa_low[1536];
bool fb_can_again(void);                /* fb.c */
LONG v86_ldt(ULONG n, ULONG lo, ULONG hi);      /* v86.c */
void x86_fsbase(ULONG base);                    /* gemdos/proc.c */
long x86_vmap(ULONG v, ULONG p, ULONG n);
long x86_vmems(ULONG v, const ULONG *p);
void v86_frame(ULONG v, const ULONG *p);
long x86_winproc(ULONG op, ULONG pid, ULONG its, ULONG here, ULONG n);
long x86_share(ULONG op, const char *name, ULONG a, ULONG n);
void fb_again(void);
LONG gus_xbios(ULONG op, ULONG a, ULONG b, ULONG c);    /* snd/gus.c */
void gus_ended(int pid);
int mpu_port(void);                                     /* snd/mpu.c */
LONG fm_xbios(LONG what, LONG at, LONG v);              /* snd/fm.c */
#endif
bool scr_managed(void);
static void lend_back(void);
static volatile LONG lent;
void kbd_owner(int pid);                /* kernel/kbd.c */
int kbd_front(void);
void kbd_client(int pid, bool add);
LONG kbd_hot(void);
static bool managed;                    /* XGEM knows about it */
#ifndef __x86_64__
#include <tos/glide.h>
LONG glide_xbios(LONG op, ULONG a, ULONG b);            /* glide.c */
void glide_ended(int pid);
bool scr_lent_to(int pid);
bool scr_lent_to(int pid) { return lent == pid + 1; }
#endif
void raw_ended(int pid);
void raw_ended(int pid)
{
#ifndef __x86_64__
	glide_ended(pid);
	if (!keep_gus)
		gus_ended(pid);
	if (vga_owner == pid) {                 /* it didn't give the card back */
		vga_owner = -1;
		fb_again();
		arch_prot(0xA0000, 0x20000, 0);
		arch_tlbflush();
	}
#endif
	if (lent == pid + 1)
		lend_back();
	kbd_client(pid, false);
	if (owner == pid) {
		owner = -1;
		pc_keys_up();
	}
}

/* ---- X_SCREEN: the drawing engine for XGEM (tos/fb.h). Kernel code is never
 * preempted, so only an interrupt can come upon a job half given. */
static volatile bool engine;

LONG fb_mode(LONG n, LONG *w, LONG *h);         /* fb.c */
LONG fb_set(LONG w, LONG h);

static bool inside(ULONG at, ULONG pitch, LONG x, LONG y, LONG w, LONG h)      /* the card's memory */
{
	return x >= 0 && y >= 0 && w > 0 && h > 0 && y + h <= 4096 && pitch && pitch < 16384 && !(pitch & 7) && !(at & 15) &&
	       (ULONG)(x + w) * (ULONG)fb.bpp / 8 <= pitch && at < fb_mem && (ULONG)(y + h) * pitch <= fb_mem - at;
}

static LONG sc_fill(ULONG at, ULONG pitch, LONG x, LONG y, LONG w, LONG h, ULONG v, LONG xor_it)
{
	if (engine || !fb_accel.fill || !inside(at, pitch, x, y, w, h))
		return 0;
	engine = true;
	fb_accel.aim(at, pitch, 0, 0);
	bool ok = fb_accel.fill((int)x, (int)y, (int)w, (int)h, v, xor_it != 0);
	if (fb_accel.aim)
		fb_accel.aim(0, 0, 0, 0);
	engine = false;
	return ok;
}

static LONG sc_copy(ULONG from, ULONG frompitch, LONG sx, LONG sy, ULONG to, ULONG topitch, LONG tx, LONG ty,
                    LONG w, LONG h, LONG wait)
{
	bool (*f)(int, int, int, int, int, int) = wait ? fb_accel.copy : fb_accel.copy_start;
	if (engine || !f)
		return 0;
	if (w <= 0 || h <= 0)                   /* only asked whether it is free */
		return 1;
	if (!inside(from, frompitch, sx, sy, w, h) || !inside(to, topitch, tx, ty, w, h))
		return 0;
	engine = true;
	fb_accel.aim(to, topitch, from, frompitch);
	bool ok = f((int)sx, (int)sy, (int)tx, (int)ty, (int)w, (int)h);
	if (fb_accel.aim)
		fb_accel.aim(0, 0, 0, 0);
	engine = false;
	return ok;
}

static LONG sc_mono(ULONG at, ULONG pitch, LONG x, LONG y, LONG w, LONG h, const ULONG *bits, LONG words,
                    ULONG fg, ULONG bg, LONG how)
{
	if (engine || !fb_accel.mono || !inside(at, pitch, x, y, w, h))
		return 0;
	engine = true;
	fb_accel.aim(at, pitch, 0, 0);
	bool ok = fb_accel.mono((int)x, (int)y, (int)w, (int)h, bits, (int)words, fg, bg, how != 0, how == 2);
	if (fb_accel.aim)
		fb_accel.aim(0, 0, 0, 0);
	engine = false;
	return ok;
}

#ifndef __x86_64__
static LONG sc_double(ULONG at, ULONG pitch, LONG y, LONG h)    /* X_SCALE */
{
	ULONG to = at - (ULONG)(uintptr_t)fb.base;
	if (engine || !fb_small || !fb_accel.fill || fb.bpp != 16 || y < 0 || y + h > 200 || !inside(to, pitch, 0, 2 * y, 640, 2 * h))
		return 0;
	engine = true;
	bool ok = tdfx_double(fb_small, to, pitch, (int)y, (int)h);
	engine = false;
	return ok;
}
#endif

static LONG screen_info(struct screen_info *s)
{
	ULONG at = (ULONG)(uintptr_t)s;
	if ((at & 3) || at < sv.membot || at > sv.phystop - sizeof *s || !fb.base ||
	    (s->size != (LONG)sizeof *s && s->size != (LONG)offsetof(struct screen_info, lent)))
		return 0;
	LONG size = s->size;
	bool e = fb_accel.fill && fb_mem;
	struct screen_info i = { size, fb.base, fb.width, fb.height, fb.pitch, fb.bpp,
	                           fb_mem ? fb_mem : (ULONG)fb.pitch * (ULONG)fb.height,
	                           e ? sc_fill : NULL, e ? sc_copy : NULL, e ? sc_mono : NULL,
	                           fb_mem ? fb_mode : NULL, fb_mem ? fb_set : NULL, &lent };
	memcpy(s, &i, (size_t)size);
	managed |= size == (LONG)sizeof *s;
	return 1;
}

/* ---- X_SCRLEND: the screen is lent to a program (tos/fb.h) -------------------- */
static volatile LONG lent;              /* its process id + 1 */
#ifndef FREE
extern int vdi_own;                     /* vdi/entry.c: the process whose VDI is the kernel's */
void pc_vdi_boot(void);
#endif
int x86_parent(void);
int proc_alive(int pid);               /* gemdos/proc.c */
#ifndef __x86_64__
static LONG was_w, was_h;               /* the mode to go back to, after 256 colours */
LONG fb_set_bpp(LONG w, LONG h, LONG bpp);
#endif

static void lend_back(void)
{
	if (!lent)
		return;
#if defined FREE && !defined __x86_64__
	if (fb.bpp == 8 && was_w)
		(void)fb_set_bpp(was_w, was_h, 16);
	was_w = 0;
#endif
#ifndef FREE
	if (vdi_own >= 0) {
		vdi_own = -1;
#ifndef __x86_64__
		if (fb.bpp == 8 && was_w)
			(void)fb_set_bpp(was_w, was_h, 16);
#endif
		pc_vdi_boot();
	}
#endif
	vt52_putc(27);                          /* the text cursor off */
	vt52_putc('f');
	lent = 0;
}

bool scr_managed(void) { return managed; }

/* Ctrl-Alt-Del: the borrower is ended, true; not if that was tried and it is
 * still there two seconds later. */
void proc_kill(int pid);
bool scr_end(void);
bool scr_end(void)
{
	static LONG whom;
	static ULONG when;

	LONG who = lent ? lent : kbd_front() ? kbd_front() + 1 : 0;     /* or its own screen in front */

	if (!who || !managed || (whom == who && sv.hz_200 - when > 400 && sv.hz_200 - when < 4000))
		return false;
	if (whom != who) {
		whom = who;
		when = sv.hz_200;
		proc_kill((int)who - 1);
	}
	return true;
}

static LONG lend(LONG op, LONG arg)
{
	int me = x86_curpid();
	bool mine = lent == me + 1;

	/* taken for us by who starts us, and not passed on yet */
	if ((op == 1 || op == 3) && lent && lent == x86_parent() + 1) {
		lent = me + 1;
		mine = true;
	}

	switch (op) {
	case 0:
		return (managed ? 1 : 0) | (lent ? 2 : 0);
	case 1:
		if (!lent)
			lent = me + 1;
		if (lent != me + 1)
			return 0;
#ifndef FREE
		if (arg && vdi_own < 0) {
			pc_vdi_boot();
			vdi_own = me;
		}
#endif
		return 1;
	case 2:
		if (mine)
			lend_back();
		return mine;
#ifndef __x86_64__
	case 3:
		if (lent && !mine)
			return 0;
#ifdef FREE
		if (mine && fb.bpp == 8)
			return 1;
#else
		if (vdi_own >= 0)
			return fb.bpp == 8;
#endif
		if (fb.bpp != 16 || !fb_mem)
			return 0;
		lent = me + 1;
		was_w = fb.width;
		was_h = fb.height;
		if (!fb_set_bpp(640, 480, 8)) {
			(void)fb_set_bpp(was_w, was_h, 16);
			lent = 0;
			return 0;
		}
#ifndef FREE
		pc_vdi_boot();
		vdi_own = me;
#endif
		return 1;
	case 8: {
		ULONG c = (ULONG)arg;
		if (!mine || fb.bpp != 8)
			return 0;
		arch_fb_setpal((int)(c >> 24), (UBYTE)(c >> 16), (UBYTE)(c >> 8), (UBYTE)c);
		return 1;
	}
#endif
	case 5:
		return kbd_hot();
	case 6:
		kbd_owner((int)arg);
		return 1;
	case 7:
		kbd_client(me, true);
		return 1;
	case 4:
		if (!mine)
			return 0;
		if (proc_alive((int)arg))
			lent = arg + 1;
		else
			lend_back();
		return 1;
	}
	return 0;
}

#include <tos/sensors.h>
LONG sensors_get(struct sensors *s);    /* sensors.c */
#include <tos/joy.h>
bool joy_get(struct joy *j);            /* joy.c */
extern struct joycal joy_cal;
bool vmio_xbios(const LONG *a, LONG *r);
bool vmio_xbios(const LONG *a, LONG *r)
{
	ULONG at = (ULONG)a[1], at2 = (ULONG)a[2];
	*r = 0;
	switch ((WORD)a[0]) {
	case X_SCREEN:
		*r = screen_info((struct screen_info *)(uintptr_t)at);
		return true;
	case X_SENSORS:
		*r = sensors_get((struct sensors *)(uintptr_t)at);
		return true;
	case X_JOY:
		if (at >= sv.membot && at <= sv.phystop - sizeof(struct joy) && ((struct joy *)(uintptr_t)at)->size >= (LONG)sizeof(struct joy))
			*r = joy_get((struct joy *)(uintptr_t)at);
		return true;
	case X_JOYCAL:
		if (at2 < sv.membot || at2 > sv.phystop - sizeof joy_cal || at > 1)
			return true;
		if (at)
			joy_cal = *(struct joycal *)(uintptr_t)at2;
		else
			*(struct joycal *)(uintptr_t)at2 = joy_cal;
		*r = 1;
		return true;
	case X_SCRLEND:
		*r = lend((WORD)at, (LONG)at2);
		return true;
	case X_VMFONT:
		if (!vesa_fb.font[16 * 'A' + 256 * 22 + 5] || at < sv.membot || at > sv.phystop - sizeof vesa_fb.font)
			return true;
		memcpy((void *)(uintptr_t)at, vesa_fb.font, sizeof vesa_fb.font);
		*r = 1;
		return true;
#ifndef __x86_64__
	case X_GLIDE:
		*r = glide_xbios((LONG)at, at2, (ULONG)a[3]);
		return true;
	case X_VMVGA:
		switch (at) {
		case 0:
			if (vga_owner >= 0 || cmdline_has("nodosvga") || !fb_can_again() || at2 < sv.membot || at2 > sv.phystop - sizeof vesa_low)
				return true;
			memcpy((void *)(uintptr_t)at2, vesa_low, sizeof vesa_low);
			*r = 1;
			break;
		case 3: {                               /* its BIOS */
			ULONG n = *(const UBYTE *)0xC0002 * 512u;
			if (n <= 0x20000 && at2 >= sv.membot && at2 <= sv.phystop - n)
				memcpy((void *)(uintptr_t)at2, (const void *)0xC0000, n);
			break;
		}
		case 1:
			if (vga_owner < 0) {
				vga_owner = x86_curpid();
				if (!lent)
					lent = vga_owner + 1;
				arch_prot(0xA0000, 0x20000, 2);
				arch_tlbflush();
			}
			*r = vga_owner == x86_curpid();
			break;
		case 2: {
			int o = owner;                  /* keeps the keyboard */
			if (vga_owner == x86_curpid()) {
				owner = -1;
				keep_gus = true;
				raw_ended(vga_owner);
				keep_gus = false;
				owner = o;
			}
			break;
		}
		}
		return true;
	case X_VMGUS:
		*r = at == 100 ? mpu_port() : at > 100 && at < 104 ? fm_xbios((LONG)at, (LONG)at2, (LONG)a[3]) : gus_xbios(at, at2, (ULONG)a[3], (ULONG)a[4]);
		return true;
	case X_VMPORT: {
		UWORD p = (UWORD)at;
		if (vga_owner != x86_curpid())
			return true;
		switch (at >> 16) {
		case 1: *r = inb(p); break;
		case 2: *r = inw(p); break;
		case 4: *r = (LONG)inl(p); break;
		case 0x101: outb(p, (UBYTE)at2); break;
		case 0x102: outw(p, (UWORD)at2); break;
		case 0x104: outl(p, at2); break;
		}
		return true;
	}
#endif
#ifndef __x86_64__
	case X_SCALE:
		*r = at ? sc_double(at2, (ULONG)a[3], a[4], a[5]) : fb_small && fb.bpp == 16 ? (LONG)(uintptr_t)(fb.base + fb_small) : 0;
		return true;
	case X_VMEMS: {
		ULONG p[4];
		if (at2 < sv.membot || at2 > sv.phystop - sizeof p)
			return true;
		memcpy(p, (const void *)(uintptr_t)at2, sizeof p);
		if ((*r = x86_vmems(at, p)) == 0)
			v86_frame(at, p);
		return true;
	}
	case X_VMAP:
		*r = x86_vmap(at, at2, (ULONG)a[3]);
		return true;
	case X_WINSHARE:
		*r = x86_share(at, (const char *)(uintptr_t)at2, (ULONG)a[3], (ULONG)a[4]);
		return true;
	case X_WINPROC:
		*r = x86_winproc(at, at2, (ULONG)a[3], (ULONG)a[4], (ULONG)a[5]);
		return true;
	case X_WINFS:
		x86_fsbase(at);
		*r = 0x3B;
		return true;
	case X_VMLDT:
		*r = v86_ldt(at, at2, (ULONG)a[3]);
		return true;
#endif
	case X_VMSCREEN:
		if (at < sv.membot || at > sv.phystop - 20)
			return true;
		LONG *o = (LONG *)(uintptr_t)at;
		o[0] = (LONG)(uintptr_t)fb.base;
		o[1] = fb.width;
		o[2] = fb.height;
		o[3] = fb.pitch;
		o[4] = fb.bpp;
		*r = fb.base != NULL;
		return true;
	case X_VMINPUT: {
		ULONG s = arch_irq_save();
		int me = x86_curpid();
		switch (at) {
		case 0:
			raw_ended(me);
			break;
		case 1:
			if (owner < 0) {
				pc_keys_up();
				owner = me;
				guard = false;
				head = tail = 0;
				dx = dy = buttons = 0;
			}
			*r = owner == me;
			break;
		case 4:
			if (owner == me)
				guard = true;
			*r = owner == me;
			break;
		case 5:
			if (at2 >= sv.membot && at2 <= sv.phystop - 16) {
				kbd_down(me, (ULONG *)(uintptr_t)at2);
				*r = 1;
			}
			break;
		case 2:
			*r = -1;
			if (owner == me && head != tail) {
				*r = keys[tail];
				tail = (tail + 1) & 127;
			}
			break;
		case 3:
			if (owner == me && at2 >= sv.membot && at2 <= sv.phystop - 12) {
				LONG *m = (LONG *)(uintptr_t)at2;
				m[0] = dx;
				m[1] = dy;
				m[2] = buttons | pressed;       /* also one that was over before anybody asked */
				pressed = 0;
				dx = dy = 0;
				*r = 1;
			}
			break;
		}
		arch_irq_restore(s);
		return true;
	}
	}
	return false;
}
