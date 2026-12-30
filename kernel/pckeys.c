/* PC keyboards' keys (set 1) as the IKBD's: the PS/2 keyboard's (arch/pc/pc.c) and USB ones' (arch/pc/usb, here
 * and on gem4pi). */
#include <tos/types.h>
#include <tos/console.h>

/* The main block matches the IKBD. The keypad moves to the Atari keypad codes,
 * the E0 keys take their Atari places, and the keys a PC lacks are placed:
 * Page Up = Help, Page Down = Undo (F12 and F11 too), Num Lock = keypad (,
 * Scroll Lock = keypad ), the ISO key next to left Shift = 0x60. */
static const UBYTE set1_plain[0x74] = {
	[0x01 ... 0x36] = 0xFF,                 /* identity, filled in below */
	[0x37] = 0x66,                          /* keypad * */
	[0x38 ... 0x44] = 0xFF,
	[0x45] = 0x63, [0x46] = 0x64,           /* Num Lock, Scroll Lock */
	[0x47] = 0x67, [0x48] = 0x68, [0x49] = 0x69, [0x4A] = 0x4A,
	[0x4B] = 0x6A, [0x4C] = 0x6B, [0x4D] = 0x6C, [0x4E] = 0x4E,
	[0x4F] = 0x6D, [0x50] = 0x6E, [0x51] = 0x6F, [0x52] = 0x70, [0x53] = 0x71,
	[0x56] = 0x60, [0x57] = 0x61, [0x58] = 0x62,
	[0x73] = 0x73,                          /* Brazil's beside the right Shift */
};

static UBYTE set1_e0(UBYTE c)
{
	switch (c) {
	case 0x1C: return 0x72;                 /* keypad Enter */
	case 0x1D: return 0x1D;                 /* right Ctrl */
	case 0x35: return 0x65;                 /* keypad / */
	case 0x38: return 0x74;                 /* right Alt: AltGr, or an Alt (kernel/kbd.c) */
	case 0x47: return 0x47;                 /* Home = Clr/Home */
	case 0x48: return 0x48;
	case 0x4B: return 0x4B;
	case 0x4D: return 0x4D;
	case 0x50: return 0x50;
	case 0x52: return 0x52;                 /* Insert */
	case 0x53: return 0x53;                 /* Delete */
	case 0x49: return 0x62;                 /* Page Up = Help */
	case 0x51: return 0x61;                 /* Page Down = Undo */
	case 0x4F: return 0x4F;                 /* End: what Ataris with PC keyboards call it */
	default: return 0;                      /* fake shifts, Windows keys */
	}
}

static UBYTE kb_down[16];                   /* IKBD codes held: drops PS/2 typematic */

static void pc_code(UBYTE at, bool brk);
bool raw_key(UBYTE code, bool e0, bool released);       /* arch/pc/vmio.c: a DOS program has the keyboard */
void pc_keys_up(void);
void pc_key(UBYTE code, bool e0, bool released);
void pc_keys_up(void)
{
	for (int c = 0; c < 128; c++)
		if (kb_down[c >> 3] & 1u << (c & 7)) {
			kb_down[c >> 3] &= (UBYTE)~(1u << (c & 7));
			kbd_scancode((UBYTE)c | 0x80);
		}
}

/* A key in set 1 (e0: an extended one) went down or up: the PS/2 keyboard (arch/pc/pc.c), USB ones (arch/pc/usb) */
void pc_key(UBYTE code, bool e0, bool released)
{
	if (raw_key(code, e0, released))
		return;
	UBYTE at = e0 ? set1_e0(code) : code < sizeof set1_plain ? set1_plain[code] : 0;
	pc_code(at == 0xFF ? code : at, released);
}

/* An IKBD code went down or up. Repeats of one that is down are dropped. */
static void pc_code(UBYTE at, bool brk)
{
	if (!at)
		return;
	UBYTE bit = (UBYTE)(1u << (at & 7));
	if (brk) {
		kb_down[at >> 3] &= (UBYTE)~bit;
		kbd_scancode(at | 0x80);
	} else if (!(kb_down[at >> 3] & bit)) {
		kb_down[at >> 3] |= bit;
		kbd_scancode(at);
	}
}
