/* Keyboard layouts: Keytbl's tables, the PC layouts (kernel/layouts.c), and XBIOS X_KEYB for a control panel. */
#ifndef TOS_KEYTBL_H
#define TOS_KEYTBL_H

#include <tos/types.h>

/* What Keytbl returns: three tables of 128 characters by scan code, and as on later Ataris three lists for the keys
 * held with Alt (pairs of scan code and character, 0 ends them). */
struct keytbl {
	const UBYTE *unshift, *shift, *caps;
	const UBYTE *alt, *altshift, *altcaps;
};

#define NKEYS 49                                /* the keys that differ between layouts */
struct layout {
	char id[10], name[22];
	UBYTE caps[7];                          /* a bit for each key: Caps Lock is Shift there */
	UBYTE key[NKEYS][4];                    /* plain, Shift, AltGr, both; 1 to 7: a dead key */
};
extern const struct layout kbd_layouts[];
extern const int kbd_nlayouts;
extern const UBYTE kbd_keys[NKEYS];             /* their scan codes */
extern const UBYTE kbd_alone[8];                /* a dead key's accent by itself */
extern const UBYTE kbd_dead[][3];               /* accent, letter, the letter with it */

#define X_KEYB 0x5611                           /* (op, n, pointer) */
/* xbios(0x5612, s): a line for the log (the remote link shows it, and a serial port with the word serlog) */
#define X_LOG  0x5612
/* op 0: how many layouts there are
 *    1: the first 32 bytes of layout n: a short name (10 bytes), a long one (22)
 *    2: the number of the one in use
 *    3: use layout n
 *    4: the number of the one with the short name at the pointer, or -33 */
LONG kbd_xbios(LONG op, LONG n, void *p);

#endif
