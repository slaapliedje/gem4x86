/* BIOS character devices: Bconstat/Bconin/Bconout/Bcostat for PRN, AUX, CON,
 * MIDI, IKBD and RAWCON by their numbers. */
#include <tos/console.h>
#include <tos/arch.h>

bool con_tee;               /* boot word "tee": console output also goes to the log */

static LONG none_instat(void) { return 0; }
static LONG none_in(void) { return 0; }
static LONG ready(void) { return -1; }
static void discard(int c) { (void)c; }

static LONG con_instat(void) { return kbd_avail() ? -1 : 0; }
static void con_out(int c) { vt52_putc(c); if (con_tee) arch_logc(c); }
static void raw_out(int c) { vt52_rawc(c); if (con_tee) arch_logc(c); }

struct chardev bdev[DEV_NDEV] = {
	[DEV_PRN]  = { none_instat, none_in, ready, discard },
	[DEV_AUX]  = { none_instat, none_in, ready, discard },
	[DEV_CON]  = { con_instat, kbd_get, ready, con_out },
	[DEV_MIDI] = { none_instat, none_in, ready, discard },
	[DEV_IKBD] = { none_instat, none_in, ready, discard },
	[DEV_RAW]  = { con_instat, kbd_get, ready, raw_out },
};
