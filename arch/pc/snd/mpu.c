/* An MPU-401 at 330h, a card's MIDI port: DOS programs have it as it is (v86.c lets
 * them reach the two ports). Here only whether there is one, and quiet when a program
 * that may have used it ends: notes go on until they are told not to. */
#include <tos/types.h>
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/vm86.h>
#include "../io.h"
#include "snd.h"

#define PORT 0x330

int mpu_port(void);
void mpu_init(void);
void mpu_quiet(void);

static int port;

int mpu_port(void) { return port; }

static bool ready(int bit)              /* status bit 6: it can't take a byte yet; 7: it has none for us */
{
	for (int i = 0; i < 400; i++, snd_udelay(5))
		if (!(inb(PORT + 1) & bit))
			return true;
	return false;
}

/* its answer to a command */
static bool command(int c)
{
	for (int i = 0; i < 64 && !(inb(PORT + 1) & 0x80); i++)         /* what it had to say before */
		(void)inb(PORT);
	if (!ready(0x40))
		return false;
	outb(PORT + 1, (UBYTE)c);
	for (int i = 0; i < 8 && ready(0x80); i++)
		if (inb(PORT) == 0xFE)
			return true;
	return false;
}

void mpu_init(void)
{
	if (inb(PORT + 1) == 0xFF)
		return;
	if (!command(0xFF) && !command(0xFF))   /* (from UART mode the first isn't answered) */
		return;
	port = PORT;
	kprintf("sound: MIDI at %x\n", PORT);
}

void mpu_quiet(void)
{
	if (!port || !command(0x3F))
		if (!port || (command(0xFF), !command(0x3F)))
			return;
	for (int ch = 0; ch < 16; ch++) {
		const UBYTE m[] = { (UBYTE)(0xB0 | ch), 123, 0, (UBYTE)(0xB0 | ch), 120, 0 };
		for (unsigned i = 0; i < sizeof m && ready(0x40); i++)
			outb(PORT, m[i]);
	}
	(void)command(0xFF);
}
