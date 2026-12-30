/* The keyboard and mouse as they come, for the DOS runner (X_VMINPUT, tos/vm86.h): keys in set 1 as a PC's port 60h
 * gives them, the mouse's motion and buttons. One program at a time has them. Shared by the PC (arch/pc/vmio.c) and
 * gem4pi; pc_key (kernel/pckeys.c) and the mouse (kernel/bios.c) ask raw_key and raw_mouse first. */
#include <tos/types.h>
#include <tos/arch.h>
#include <tos/bios.h>
#include <tos/vm86.h>

int x86_curpid(void);
void kbd_down(int me, ULONG *to);       /* kernel/kbd.c */
void pc_keys_up(void);                  /* kernel/pckeys.c: forget what is held down */
bool scr_end(void) __attribute__((weak));       /* ends a program that has the whole screen (arch/pc/vmio.c) */

static int owner = -1;
static UBYTE keys[128];
static volatile int head, tail;
static LONG dx, dy, buttons;
static int pressed;
static bool guard;                      /* its owner wants us to watch for Ctrl, Alt and Del (X_VMINPUT 4) */

bool raw_key(UBYTE code, bool e0, bool released);
bool raw_key(UBYTE code, bool e0, bool released)        /* true: taken */
{
	static UBYTE mods;                      /* 1 Ctrl, 2 Alt */
	UBYTE m = code == 0x1D ? 1 : code == 0x38 ? 2 : 0;
	mods = (UBYTE)(released ? mods & ~m : mods | m);
	if (owner < 0)
		return false;
	if (guard && mods == 3 && code == 0x53 && !released && scr_end && scr_end())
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

/* program pid has ended, or given them back */
void raw_input_ended(int pid);
void raw_input_ended(int pid)
{
	if (owner == pid) {
		owner = -1;
		pc_keys_up();
	}
}

/* X_VMINPUT (op, buf) for the program that calls; 0 give them back is the caller's (it ends more with them) */
LONG raw_input(ULONG op, ULONG at);
LONG raw_input(ULONG op, ULONG at)
{
	ULONG s = arch_irq_save();
	int me = x86_curpid();
	LONG r = 0;
	switch (op) {
	case 1:
		if (owner < 0) {
			pc_keys_up();
			owner = me;
			guard = false;
			head = tail = 0;
			dx = dy = buttons = 0;
		}
		r = owner == me;
		break;
	case 4:
		if (owner == me)
			guard = true;
		r = owner == me;
		break;
	case 5:
		if (at >= sv.membot && at <= sv.phystop - 16) {
			kbd_down(me, (ULONG *)(uintptr_t)at);
			r = 1;
		}
		break;
	case 2:
		r = -1;
		if (owner == me && head != tail) {
			r = keys[tail];
			tail = (tail + 1) & 127;
		}
		break;
	case 3:
		if (owner == me && at >= sv.membot && at <= sv.phystop - 12) {
			LONG *m = (LONG *)(uintptr_t)at;
			m[0] = dx;
			m[1] = dy;
			m[2] = buttons | pressed;       /* also one that was over before anybody asked */
			pressed = 0;
			dx = dy = 0;
			r = 1;
		}
		break;
	}
	arch_irq_restore(s);
	return r;
}
