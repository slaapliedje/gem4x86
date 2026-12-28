/* A mouse on COM1 or COM2, of Microsoft's kind (three bytes, 1200 baud, seven bits): that is also what
 * Logitech's MouseMan and TrackMan and most others speak. Switched on by the port's DTR and RTS lines it
 * says "M"; that is how it is found. Read 200 times a second: a byte takes it 7.5 ms. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/panic.h>
#include "io.h"

static UWORD port;                      /* 0: none */

static void setup(UWORD p, int divisor, int format)
{
	outb((UWORD)(p + 1), 0);        /* no interrupts */
	outb((UWORD)(p + 3), 0x80);
	outb(p, (UBYTE)divisor);
	outb((UWORD)(p + 1), 0);
	outb((UWORD)(p + 3), (UBYTE)format);
	outb((UWORD)(p + 2), 0xC7);     /* its buffer on, and empty */
}

static bool there(UWORD p)
{
	outb((UWORD)(p + 3), 0x1B);
	bool a = inb((UWORD)(p + 3)) == 0x1B;
	outb((UWORD)(p + 3), 0x03);
	return a && inb((UWORD)(p + 3)) == 0x03;
}

static void rest(ULONG ticks)
{
	for (ULONG t = sv.hz_200; sv.hz_200 - t <= ticks;)
		arch_idle();
}

/* The port the mouse is on, or 0. not: a port that is in use. have2: is there a COM2? */
UWORD sermouse_init(UWORD not, bool *have2);
UWORD sermouse_init(UWORD not, bool *have2)
{
	static const UWORD ports[2] = { 0x3F8, 0x2F8 };
	bool is[2];
	for (int i = 0; i < 2; i++)
		is[i] = ports[i] != not && there(ports[i]);
	*have2 = is[1];
	if (!is[0] && !is[1])
		return 0;
	for (int i = 0; i < 2; i++)
		if (is[i]) {
			setup(ports[i], 96, 0x02);
			outb((UWORD)(ports[i] + 4), 0);         /* no power for the mouse */
		}
	rest(40);
	for (int i = 0; i < 2; i++)
		if (is[i]) {
			while (inb((UWORD)(ports[i] + 5)) & 1)
				(void)inb(ports[i]);
			outb((UWORD)(ports[i] + 4), 3);
		}
	for (ULONG t = sv.hz_200; !port && sv.hz_200 - t < 80;)
		for (int i = 0; i < 2 && !port; i++)
			if (is[i] && (inb((UWORD)(ports[i] + 5)) & 1) && (inb(ports[i]) & 0x7F) == 'M')
				port = ports[i];
	for (int i = 0; i < 2; i++)
		if (is[i] && ports[i] != port) {
			setup(ports[i], 12, 0x03);              /* 9600 baud, the Atari default */
			outb((UWORD)(ports[i] + 4), 3);
		}
	if (port)
		kprintf("mouse: a serial one on COM%d\n", port == ports[0] ? 1 : 2);
	return port;
}

void sermouse_poll(void);
void sermouse_poll(void)
{
	static UBYTE b[3];
	static int n;
	for (int k = 0; port && k < 16 && (inb((UWORD)(port + 5)) & 1); k++) {
		UBYTE c = inb(port) & 0x7F;
		if (c & 0x40)
			n = 0;                          /* the first byte of three */
		else if (!n)
			continue;                       /* a third button's or a wheel's, or half a packet */
		b[n++] = c;
		if (n == 3) {
			n = 0;
			bios_mouse((b[0] >> 4 & 2) | (b[0] >> 4 & 1), (signed char)(b[0] << 6 | b[1]),
			           (signed char)((b[0] & 0x0C) << 4 | b[2]));
		}
	}
}
