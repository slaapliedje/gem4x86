/* The keyboard. A back end reports keys by the Atari's scan codes: a code when a key goes down, the code | 0x80 when it
 * comes up; repeats are made here. Out come Bconin's longs: Kbshift's bits if conterm wants them, the scan code, 0, the
 * character.
 *
 * The character is from one of the PC layouts (layouts.c), chosen with X_KEYB or the boot word kbd=ID. Right Alt is
 * AltGr if the layout has something for it. A dead key waits for the next one. Programs that put their own tables in with
 * Keytbl get those. What Ctrl and Alt make of a key is the Compendium's, under Bconin and Keytbl. */
#include <tos/arch.h>
#include <tos/bios.h>
#include <tos/gemdos.h>
#include <tos/console.h>
#include <tos/keytbl.h>
#include <tos/kstring.h>
#include <tos/panic.h>
#include <tos/sound.h>

#define PROGRAMS __attribute__((section(".udata")))     /* they may read it: arch/pc/linker.ld */

volatile WORD dumpflg = -1;

/* ---- layouts ------------------------------------------------------------------------------- */

static int layout;
static bool has_altgr;
static UBYTE own[3][128] PROGRAMS;              /* the layout as Keytbl's tables: plain, Shift, Caps Lock */
static UBYTE nothing[4] PROGRAMS;
static struct keytbl tables PROGRAMS;
static UBYTE index[128];                        /* a key's place in the layout + 1 */
static UBYTE waiting;                           /* the dead key that was pressed */

/* Keys that are the same everywhere: scan code, plain, Shift. */
static const UBYTE fixed[][3] = {
	{ 0x01, 27, 27 }, { 0x0E, 8, 8 }, { 0x0F, 9, 9 }, { 0x1C, 13, 13 }, { 0x39, ' ', ' ' }, { 0x53, 127, 127 },
	{ 0x47, 0, '7' }, { 0x48, 0, '8' }, { 0x4B, 0, '4' }, { 0x4D, 0, '6' }, { 0x50, 0, '2' }, { 0x52, 0, '0' },
	{ 0x4A, '-', '-' }, { 0x4E, '+', '+' }, { 0x63, '(', '(' }, { 0x64, ')', ')' }, { 0x65, '/', '/' }, { 0x66, '*', '*' },
	{ 0x67, '7', '7' }, { 0x68, '8', '8' }, { 0x69, '9', '9' }, { 0x6A, '4', '4' }, { 0x6B, '5', '5' }, { 0x6C, '6', '6' },
	{ 0x6D, '1', '1' }, { 0x6E, '2', '2' }, { 0x6F, '3', '3' }, { 0x70, '0', '0' }, { 0x71, '.', '.' }, { 0x72, 13, 13 },
};

static UBYTE spoken(UBYTE c) { return c < 8 ? kbd_alone[c] : c; }

static void use(int n)
{
	const struct layout *l = &kbd_layouts[n];
	layout = n;
	has_altgr = false;
	waiting = 0;
	memset(own, 0, sizeof own);
	for (unsigned i = 0; i < sizeof fixed / sizeof *fixed; i++) {
		own[0][fixed[i][0]] = own[2][fixed[i][0]] = fixed[i][1];
		own[1][fixed[i][0]] = fixed[i][2];
	}
	for (int i = 0; i < NKEYS; i++) {
		UBYTE k = kbd_keys[i];
		index[k] = (UBYTE)(i + 1);
		own[0][k] = spoken(l->key[i][0]);
		own[1][k] = spoken(l->key[i][1]);
		own[2][k] = l->caps[i >> 3] >> (i & 7) & 1 ? own[1][k] : own[0][k];
		has_altgr |= k != 0x60 && (l->key[i][2] || l->key[i][3]);
	}
	kbd_bioskeys();
}

void kbd_bioskeys(void)                         /* Bioskeys: a program's tables go */
{
	tables = (struct keytbl){ own[0], own[1], own[2], nothing, nothing, nothing };
}

static int by_name(const char *id)
{
	for (int i = 0; i < kbd_nlayouts; i++)
		if (!strcmp(kbd_layouts[i].id, id))
			return i;
	return -1;
}

void kbd_init(const char *id)
{
	char word[10];
	int n = by_name(id ? id : cmdline_value("kbd", word, sizeof word) ? word : "us");
	use(n < 0 ? 0 : n);
}

LONG kbd_xbios(LONG op, LONG n, void *p)
{
	int r;
	if (op == 0)
		return kbd_nlayouts;
	if (op == 2)
		return layout;
	if (op == 4)
		return (r = by_name(p)) < 0 ? -33 : r;
	if ((op != 1 && op != 3) || n < 0 || n >= kbd_nlayouts)
		return -64;
	if (op == 1)
		memcpy(p, kbd_layouts[n].id, 32);
	else {
		ULONG f = arch_irq_save();
		use((int)n);
		arch_irq_restore(f);
	}
	return 0;
}

struct keytbl *kbd_keytbl(LONG unshift, LONG shift, LONG caps)
{
	const UBYTE **t[3] = { &tables.unshift, &tables.shift, &tables.caps };
	LONG want[3] = { unshift, shift, caps };
	for (int i = 0; i < 3; i++)
		if (want[i] != -1)
			*t[i] = (const UBYTE *)(uintptr_t)want[i];
	return &tables;
}

/* ---- the buffer -------------------------------------------------------------------------------- */

static LONG buffer[64];
static struct iorec keys = { buffer, sizeof buffer, 0, 0, sizeof buffer / 4, sizeof buffer / 4 * 3 };
static UBYTE held;                              /* Kbshift */

struct iorec *kbd_iorec(void) { return &keys; }

static WORD after(WORD at) { return (WORD)(at + 4 < keys.size ? at + 4 : 0); }

static void type(unsigned scan, unsigned c)
{
	if (after(keys.tail) == keys.head)
		return;                                 /* full */
	keys.tail = after(keys.tail);
	buffer[keys.tail / 4] = (LONG)((sv.conterm & 8 ? (ULONG)held << 24 : 0) | (ULONG)scan << 16 | c);
}

/* The wheel, or two fingers on a trackpad: keys that no keyboard has, as the Eiffel interface sends them on Ataris. */
void bios_wheel(int right, int down);
void bios_wheel(int right, int down) { type(down < 0 ? 0x59 : down > 0 ? 0x5A : right < 0 ? 0x5C : 0x5D, 0); }

/* ---- keys to characters -------------------------------------------------------------------------- */

enum { HOME = 0x47, UP = 0x48, LEFT = 0x4B, RIGHT = 0x4D, DOWN = 0x50, INSERT = 0x52, DELETE = 0x53, HELP = 0x62, ALTGR = 0x74 };
#define SHIFTS (K_LSHIFT | K_RSHIFT)

static bool altgr;
static int number = -1;                         /* Alt with digits of the keypad: a character by its number */

bool scr_end(void) __attribute__((weak));       /* arch/pc/vmio.c: ends a program that has the whole screen */

/* The mouse by keys: Alt with the cursor keys moves it, with Insert and Home it has its buttons. */
static bool mouse_key(unsigned k, bool down)
{
	int step = held & SHIFTS ? 1 : 8, x = 0, y = 0;
	switch (k) {
	case HOME: case INSERT: {
		UBYTE b = k == HOME ? K_CLRHOME : K_INSERT;
		held = (UBYTE)(down ? held | b : held & ~b);
		break;
	}
	case UP: y = -step; break;
	case DOWN: y = step; break;
	case LEFT: x = -step; break;
	case RIGHT: x = step; break;
	default: return false;
	}
	if (down || !(x | y))
		bios_mouse(held >> 5 & 3, x, y);
	return true;
}

/* A character of the layout; a dead key gives nothing yet, and the one after it perhaps two. */
static void character(unsigned k, UBYTE c)
{
	UBYTE accent = waiting;
	waiting = 0;
	if (!accent && !c)
		return;
	if (!accent && c < 8) {
		waiting = c;
		return;
	}
	if (accent) {
		for (int i = 0; kbd_dead[i][0]; i++)
			if (kbd_dead[i][0] == accent && kbd_dead[i][1] == c) {
				type(k, kbd_dead[i][2]);
				return;
			}
		type(k, kbd_alone[accent]);
		if (c == ' ' || c == accent)
			return;                         /* that was all */
	}
	type(k, spoken(c));
}

static void with_alt(unsigned k, UBYTE c)
{
	const UBYTE *l = held & SHIFTS ? tables.altshift : held & K_CAPS ? tables.altcaps : tables.alt;
	for (; l[0]; l += 2)
		if (l[0] == k) {
			type(k, held & K_CTRL ? l[1] & 31u : l[1]);
			return;
		}
	if (k >= 0x67 && k <= 0x70) {
		number = (number < 0 ? 0 : number) * 10 + tables.unshift[k] - '0';
		return;
	}
	if (k == HELP) {
		dumpflg++;                              /* print the screen */
		return;
	}
	if (mouse_key(k, true))
		return;
	if (held & K_CTRL)
		type(k, c & 31u);
	else if (k >= 0x02 && k <= 0x0D)
		type(k + 0x76, 0);                      /* the digits have scan codes of their own then */
	else
		type(k, (c | 32) >= 'a' && (c | 32) <= 'z' ? 0 : c);
}

static UBYTE with_ctrl(UBYTE c)
{
	return c == 13 ? 10 : c == '2' ? 0 : c == '6' ? 30 : c == '-' ? 31 : c & 31;
}

static void press(unsigned k)
{
	const UBYTE *t = held & SHIFTS ? tables.shift : held & K_CAPS ? tables.caps : tables.unshift;
	UBYTE c = t[k];

	if ((held & (K_CTRL | K_ALT)) == (K_CTRL | K_ALT) && k == DELETE) {     /* with the right Shift: a cold start */
		if ((held & SHIFTS) == 0 && scr_end && scr_end())
			return;
		if (!(held & K_LSHIFT))
			arch_reboot(held & K_RSHIFT);
	}
	snd_click();
	if ((held & SHIFTS) && k >= 0x3B && k <= 0x44)
		type(k + 0x19, 0);                      /* F11 to F20 */
	else if (held & K_ALT)
		with_alt(k, c);
	else if (held & K_CTRL) {
		if (k == LEFT || k == RIGHT)
			type(k == LEFT ? 0x73 : 0x74, 0);
		else if (k == HOME)
			type(0x77, c);
		else
			type(k, with_ctrl(c));
	} else {
		/* the layout itself, unless a program has its own table */
		int i = index[k] - 1;
		bool ours = t == own[held & SHIFTS ? 1 : held & K_CAPS ? 2 : 0];
		if (i >= 0 && ours) {
			const struct layout *l = &kbd_layouts[layout];
			bool up = (held & SHIFTS) || ((held & K_CAPS) && l->caps[i >> 3] >> (i & 7) & 1);
			character(k, l->key[i][(up ? 1 : 0) + (altgr ? 2 : 0)]);
		} else if (c && waiting)
			character(k, c);
		else
			type(k, c);
	}
}

/* ---- from the back ends ------------------------------------------------------------------------------ */

static UBYTE again;                             /* the key that repeats */
static UBYTE first = 15, then = 2, left;        /* Kbrate, in 50ths of a second */

static UBYTE modifier(unsigned k)
{
	return k == 0x2A ? K_LSHIFT : k == 0x36 ? K_RSHIFT : k == 0x1D ? K_CTRL : k == 0x38 ? K_ALT : 0;
}

static ULONG down_now[4];                       /* the keys held down, a bit each */

void kbd_scancode(UBYTE code)
{
	unsigned k = code & 0x7F;
	bool down = !(code & 0x80);
	if (k == ALTGR) {
		altgr = down && has_altgr;
		if (!altgr)
			k = 0x38;                       /* another Alt */
		if (down && has_altgr)
			return;
	}
	if (down)
		down_now[k >> 5] |= 1UL << (k & 31);
	else
		down_now[k >> 5] &= ~(1UL << (k & 31));
	UBYTE m = modifier(k);
	if (m) {
		held = (UBYTE)(down ? held | m : held & ~m);
		if (m == K_ALT && !down && number >= 0) {
			type(0, (UBYTE)number);
			number = -1;
		}
		return;
	}
	if (k == 0x3A) {
		if (down) {
			snd_click();
			held ^= K_CAPS;
		}
		return;
	}
	if (down) {
		again = (UBYTE)k;
		left = first;
		press(k);
		return;
	}
	if (again == k)
		again = 0;
	if ((k == HOME || k == INSERT) && (held & (K_CLRHOME | K_INSERT)))
		(void)mouse_key(k, false);
}

void kbd_tick50(void)
{
	if (!again || !(sv.conterm & 2) || (left && --left))
		return;
	left = then;
	press(again);
}

LONG kbd_rate(WORD initial, WORD repeat)
{
	LONG old = (LONG)first << 8 | then;
	if (initial >= 0)
		first = (UBYTE)initial;
	if (initial >= 0 && repeat >= 0)
		then = (UBYTE)(repeat ? repeat : 1);
	return old;
}

LONG kbd_shift(WORD mode)
{
	LONG old = held;
	if (mode >= 0)
		held = (UBYTE)mode;
	return old;
}

/* ---- who reads ------------------------------------------------------------------------------------------- */

/* Programs with a screen of their own under XGEM (X_SCRLEND 5 to 7): only the one whose screen is in front sees the
 * keys, but for those with Ctrl and Alt, which are XGEM's. */
static int front, some[8];
int x86_curpid(void) __attribute__((weak));

void kbd_owner(int pid) { front = pid; }
int kbd_front(void) { return front; }

void kbd_client(int pid, bool add)
{
	for (int i = 0; i < 8; i++)
		if (some[i] == pid)
			some[i] = 0;
	for (int i = 0; i < 8 && add; i++)
		if (!some[i]) {
			some[i] = pid;
			break;
		}
	if (!add && front == pid)
		front = 0;
}

/* Which keys are down, for program me: none if another one's screen is in front (X_VMINPUT 5) */
void kbd_down(int me, ULONG *to);
void kbd_down(int me, ULONG *to)
{
	bool see = true;
	for (int i = 0; me && i < 8; i++)
		if (some[i] == me)
			see = front == me;
	for (int i = 0; i < 4; i++)
		to[i] = see ? down_now[i] : 0;
}

static bool any(void) { return keys.head != keys.tail; }
static bool system_key(void) { return (held & (K_CTRL | K_ALT)) == (K_CTRL | K_ALT); }

bool kbd_avail(void)
{
	int me = any() && x86_curpid ? x86_curpid() : 0;
	for (int i = 0; me && i < 8; i++)
		if (some[i] == me)
			return front == me && !system_key();
	return any();
}

static LONG take(void)
{
	keys.head = after(keys.head);
	return buffer[keys.head / 4];
}

LONG kbd_hot(void) { return any() && system_key() ? take() : 0; }

LONG kbd_get(void)
{
	for (; !kbd_avail(); arch_work())
		proc_wait();                            /* other processes run meanwhile */
	return take();
}
