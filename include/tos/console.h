/* Console: the VT52 emulator, the keyboard, and the BIOS character devices. */
#ifndef TOS_CONSOLE_H
#define TOS_CONSOLE_H

#include <tos/types.h>
#include <tos/keytbl.h>

/* ---- Text surface: what a back end provides for the VT52 emulator ----------
 * The emulator keeps the character cells itself and asks the surface to draw
 * single cells. Colours are Atari palette indices 0-15. */
struct textsurf {
	int cols, rows;
	void (*draw)(int x, int y, UBYTE ch, UBYTE fg, UBYTE bg);
	void (*cursor)(int x, int y, bool visible);
	/* Optional fast scroll of rows top..bot by one line (up if dir > 0);
	 * return false to have the emulator redraw the cells instead. */
	bool (*scroll)(int top, int bot, int dir);
	void (*bell)(void);
};

void vt52_init(const struct textsurf *s);
void vt52_putc(int c);                  /* Bconout(CON): escapes interpreted */
void vt52_rawc(int c);                  /* Bconout(RAWCON): every byte is a glyph */
void vt52_blink(void);                  /* 50 Hz: cursor flash */
UBYTE vt52_peek(int x, int y);
void vt52_where(int *x, int *y, int *cols, int *rows);

/* ---- Keyboard: IKBD-style scancodes in, Atari key longs out ---------------- */
/* Kbshift's bits */
#define K_RSHIFT 0x01
#define K_LSHIFT 0x02
#define K_CTRL   0x04
#define K_ALT    0x08
#define K_CAPS   0x10
#define K_CLRHOME 0x20
#define K_INSERT 0x40

struct iorec {                          /* XBIOS Iorec() layout */
	void *buf;
	WORD size;
	volatile WORD head, tail;
	WORD low, high;
};

void kbd_init(const char *id);           /* a layout by its short name; NULL: the boot word kbd=, or us */
void kbd_scancode(UBYTE code);          /* make code, or make|0x80 for break */
void kbd_tick50(void);                  /* key repeat, from the timer */
bool kbd_avail(void);
LONG kbd_get(void);                     /* blocks */
LONG kbd_shift(WORD mode);              /* Kbshift */
LONG kbd_rate(WORD initial, WORD repeat);
struct iorec *kbd_iorec(void);
struct keytbl *kbd_keytbl(LONG unshift, LONG shift, LONG caps);   /* Keytbl */
void kbd_bioskeys(void);
extern volatile WORD dumpflg;           /* Alt-Help */

/* ---- Character devices for Bconstat/Bconin/Bconout/Bcostat ----------------- */
enum { DEV_PRN = 0, DEV_AUX, DEV_CON, DEV_MIDI, DEV_IKBD, DEV_RAW, DEV_NDEV };

struct chardev {
	LONG (*instat)(void);
	LONG (*in)(void);
	LONG (*outstat)(void);
	void (*out)(int c);
};
/* Back ends fill in PRN/AUX/MIDI/IKBD; CON and RAW are the core's. */
extern struct chardev bdev[DEV_NDEV];

#endif
