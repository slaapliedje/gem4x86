/* A card's own FM chip at 388h (an OPL3, or one like it), which the card's driver has switched on:
 * DOS programs have it as it is (v86.c lets them reach its four ports), and nothing has to be worked
 * out for them. Without one, dos/opl.c is their chip. */
#include <tos/types.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/vm86.h>
#include "../io.h"
#include "snd.h"

#define PORT 0x388

int fm_port(void);
void fm_quiet(void);
LONG fm_xbios(LONG what, LONG at, LONG v);

static int port;

int fm_port(void) { return port; }

static void put(int r, int v)           /* r: 100h on, the other nine voices */
{
	int p = PORT + (r >> 8) * 2;
	outb((UWORD)p, (UBYTE)r);
	snd_udelay(4);
	outb((UWORD)(p + 1), (UBYTE)v);
	snd_udelay(24);
}

/* does one answer? Its first timer runs out in 80 microseconds */
bool fm_init(void)
{
	int a, b;
	put(4, 0x60);
	put(4, 0x80);
	a = inb(PORT);
	put(2, 0xFF);
	put(4, 0x21);
	snd_udelay(200);
	b = inb(PORT);
	put(4, 0x60);
	put(4, 0x80);
	if ((a & 0xE0) || (b & 0xE0) != 0xC0)
		return false;
	port = PORT;
	fm_quiet();
	kprintf("sound: an FM chip at %x\n", PORT);
	return true;
}

void fm_quiet(void)                     /* a program that may have used it has ended */
{
	if (!port)
		return;
	put(0x105, 1);
	for (int bank = 0x100; bank >= 0; bank -= 0x100) {
		for (int i = 0; i < 0x16; i++) {
			put(bank | (0x40 + i), 0x3F);
			put(bank | (0x80 + i), 0xFF);
		}
		for (int i = 0; i < 9; i++) {
			put(bank | (0xB0 + i), 0);
			put(bank | (0xC0 + i), 0);
		}
	}
	put(0xBD, 0);
	put(8, 0);
	put(1, 0);
	put(4, 0x60);
	put(4, 0x80);
	put(0x104, 0);
	put(0x105, 0);
}

/* for the runner: its port (0: none); port at + 0..3 written; its status */
LONG fm_xbios(LONG what, LONG at, LONG v)
{
	if (what == 101 || !port)
		return port;
	if (what == 102) {
		outb((UWORD)(port + (at & 3)), (UBYTE)v);
		return 0;
	}
	return inb((UWORD)port);
}
