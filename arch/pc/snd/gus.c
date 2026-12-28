/* An AMD InterWave (Gravis UltraSound PnP, half of an Orpheus II), lent to one DOS program at a time.
 * TOS itself plays through another card; here the chip is only found, given its addresses, told how much
 * memory it has and put in the state of an old UltraSound. The DOS runner (dos/gus.c) then opens its ports to
 * the program, and asks for the DMA transfers and hears of the interrupts through X_VMGUS (tos/vm86.h). */
#include <tos/types.h>
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/vm86.h>
#include "../io.h"
#include "snd.h"

#define PORT 0x240                      /* and 340-34F; Sound Blasters are at 220 */
#define DMA  7                          /* on the second controller, which TOS doesn't use; a 16's is 5 */
#define PAGE 0x8A

void pc_irq_unmask(int irq);
extern void (*pc_irq_handler[16])(void);
int x86_curpid(void);
int gus_ports(int pid);
bool gus_came(int pid);
void gus_ended(int pid);
LONG gus_xbios(ULONG op, ULONG a, ULONG b, ULONG c);

static int irq, kb, owner = -1;         /* irq 0: there is none */
static struct vm86 *user;
static volatile bool came;              /* an interrupt the runner hasn't heard of */

static void sel(int r) { outb(PORT + 0x103, (UBYTE)r); }
static void w8(int r, int v) { sel(r); outb(PORT + 0x105, (UBYTE)v); }
static void w16(int r, int v) { sel(r); outw(PORT + 0x104, (UWORD)v); }
static int r8(int r) { sel(r); return inb(PORT + 0x105); }
static int r16(int r) { sel(r); return inw(PORT + 0x104); }
static void at(ULONG a) { w16(0x43, (int)(a & 0xFFFF)); w8(0x44, (int)(a >> 16)); }
static void poke(ULONG a, int v) { at(a); outb(PORT + 0x107, (UBYTE)v); }
static int peek(ULONG a) { at(a); return inb(PORT + 0x107); }

static void reset(void)
{
	w8(0x4C, 0);
	snd_udelay(200);
	w8(0x4C, 1);
	snd_udelay(200);
}

/* Each of four banks can hold up to 4 MB; how far does each go? In units of 256 KB. */
static ULONG banks(void)
{
	ULONG all = 0;
	for (ULONG b = 0; b < 4; b++) {
		int n = 0;
		for (; n < 16; n++) {
			ULONG a = (b << 22) + ((ULONG)n << 18);
			poke(a, 0x55 + n);
			poke(a + 1, 0xAA - n);
			if (peek(a) != 0x55 + n || peek(a + 1) != 0xAA - n || peek(b << 22) != 0x55)
				break;
		}
		all |= (ULONG)n << (8 * b);
	}
	return all;
}

static void memory(void)
{
	static const ULONG kinds[13] = {        /* what can be plugged in, as the chip numbers it */
		0x00000001, 0x00000101, 0x01010101, 0x00000401, 0x04040401, 0x00040101, 0x04040101,
		0x00000004, 0x00000404, 0x04040404, 0x00000010, 0x00001010, 0x10101010 };
	w8(0x19, r8(0x99) | 1);                 /* its new ways, for more than 1 MB */
	w8(0x53, 1);
	w16(0x52, (r16(0x52) & 0xFF10) | 0x4C);         /* one bank of 16 MB: all of them show */
	ULONG m = banks();
	int k = 0;
	while (k < 13 && kinds[k] != m)
		k++;
	w16(0x52, (r16(0x52) & 0xFFF0) | (k < 13 ? k : 2));
	m = banks();
	kb = (int)((m & 0xFF) + (m >> 8 & 0xFF) + (m >> 16 & 0xFF) + (m >> 24)) * 256;
	w8(0x53, 0);
}

static void quiet(void)                 /* as after power on, for a program that knows only the old card */
{
	outb(0xD4, 4 | (DMA & 3));
	reset();
	for (int v = 0; v < 32; v++) {          /* a real card's voices survive a reset, with their interrupts */
		outb(PORT + 0x102, (UBYTE)v);
		for (int twice = 0; twice < 2; twice++, snd_udelay(50)) {
			w8(0, 3);
			w8(0x0D, 3);
		}
		w16(9, 0);
		for (int r = 1; r < 0x0C; r++)
			if (r != 9)
				w16(r, r == 1 ? 0x400 : 0);
		w8(0x0C, 7);
	}
	outb(PORT + 0x102, 0);
	w8(0x41, 0);
	w8(0x49, 0);
	w8(0x45, 0);
	(void)r8(0x41);
	(void)r8(0x49);
	for (int v = 0; v < 32; v++)
		(void)r8(0x8F);
	w8(0x59, 0x1F);
	w8(0x5A, 0x49);
	w8(0x5B, 0x11);
	w8(0x5C, 0);
	w8(0x5D, 0x30);
	w8(0x60, 0);
	outb(PORT, 0x0B);                       /* the old card's own way to say which DMA channel, one for all */
	outb(PORT + 0x0B, 0x40 | 5);            /* 7 */
	outb(PORT, 0x4B);                       /* and which interrupt */
	outb(PORT + 0x0B, 0x40 | (irq == 5 ? 2 : 3));
	outb(PORT, 0x0B);                       /* its output off, interrupts let through */
}

static void gus_irq(void)               /* the line stays up until the program has looked, and may fire on */
{
	outb(0x21, inb(0x21) | (UBYTE)(1u << irq));     /* until the program has dealt with it: op 6 */
	came = user != NULL;
}

/* Called while the plug and play cards listen, with this one awake. */
void gus_pnp(void (*w)(int, int))
{
	static const UBYTE lines[] = { 5, 3 };
	struct pcidev *p;
	for (unsigned i = 0; !irq && i < sizeof lines; i++) {
		irq = lines[i];
		for (int k = 0; (p = pci_dev(k)) != NULL && k < pci_count(); k++)
			if (p->irq == irq)
				irq = 0;
	}
#ifdef __x86_64__
	irq = 0;                                /* no DOS programs there */
#endif
	if (!irq)
		return;
	w(7, 0);
	w(0x30, 0);
	w(0x60, PORT >> 8);
	w(0x61, PORT & 0xFF);
	w(0x62, (PORT + 0x100) >> 8);
	w(0x63, (PORT + 0x100) & 0xFF);
	w(0x64, (PORT + 0x10C) >> 8);
	w(0x65, (PORT + 0x10C) & 0xFF);
	w(0x70, irq);
	w(0x71, 2);
	w(0x72, 0);
	w(0x74, DMA);
	w(0x75, 4);
	w(0x30, 1);
}

bool gus_init(void)                     /* true: it is there */
{
	if (!irq)
		return false;
	reset();
	int v = r8(0x5B);
	w8(0x5B, ~v);
	int n = r8(0x5B);
	w8(0x5B, v);
	if ((v & 0xF0) != (n & 0xF0) || (v & 15) == (n & 15)) {
		kprintf("sound: no answer from the InterWave (%02x, %02x)\n", v, n);
		irq = 0;
		return false;
	}
	memory();
	quiet();
	/* its mixer: the synthesizer to the output, at 0 dB. Bit 1 of 17 is what puts the synthesizer there
	 * and not a line input; an emulated card plays without it, a real one doesn't. */
	static const UBYTE mix[][2] = { { 12, 0x6C }, { 0, 0 }, { 1, 0 }, { 2, 0x08 }, { 3, 0x08 }, { 4, 0x88 }, { 5, 0x88 },
	        { 6, 0x80 }, { 7, 0x80 }, { 16, 0x80 }, { 17, 0xC2 }, { 25, 0 }, { 27, 0 } };
	for (unsigned i = 0; i < sizeof mix / sizeof *mix; i++) {
		outb(PORT + 0x10C, mix[i][0]);
		outb(PORT + 0x10D, mix[i][1]);
	}
	pc_irq_handler[irq] = gus_irq;
	pc_irq_unmask(irq);
	kprintf("sound: UltraSound (InterWave) for DOS programs at %x, IRQ %d, DMA %d, %d KB\n", PORT, irq, DMA, kb);
	return true;
}

int gus_ports(int pid) { return owner == pid ? PORT : 0; }

bool gus_came(int pid)                  /* once for each */
{
	if (!came || owner != pid)
		return false;
	came = false;
	return true;
}

void gus_ended(int pid)
{
	if (owner != pid)
		return;
	user = NULL;
	came = false;
	owner = -1;
	quiet();
	pc_irq_unmask(irq);
}

/* X_VMGUS, from the runner */
LONG gus_xbios(ULONG op, ULONG a, ULONG b, ULONG c)
{
	if (!irq)
		return 0;
	if (op == 0)
		return owner < 0 ? PORT | irq << 12 | DMA << 16 | (kb > 1024 ? 1024 : kb) / 256 << 20 : 0;
	if (op == 1) {
		struct vm86 *u = (struct vm86 *)(uintptr_t)a;
		if (owner >= 0 || (a & 3) || a < sv.membot || a > sv.phystop - sizeof *u)
			return 0;
		quiet();
		outb(PORT, 0x09);                       /* its output on, as ULTRINIT leaves a real one */
		owner = x86_curpid();
		user = u;
		came = false;
		pc_irq_unmask(irq);                     /* it may have fired with nobody there */
		return 1;
	}
	if (owner != x86_curpid())
		return 0;
	switch (op) {
	case 2: gus_ended(owner); return 1;
	case 3: {                               /* a: where, b: bytes less one, c: the controller's mode */
		ULONG n = (b | 1) + 1, m = user->mem;
		outb(0xD4, 4 | (DMA & 3));
		if ((a & 1) || a < m || a + n > m + 0x100000 || a + n > 0x1000000 || n > 0x20000 || (a ^ (a + n - 1)) >> 17)
			return 0;
		ULONG w = a >> 1, k = n / 2 - 1;
		outb(0xD8, 0);
		outb(0xD6, (UBYTE)((c & 0xFC) | (DMA & 3)));
		outb(0xC0 + 4 * (DMA & 3), (UBYTE)w);
		outb(0xC0 + 4 * (DMA & 3), (UBYTE)(w >> 8));
		outb(PAGE, (UBYTE)(a >> 16));
		outb(0xC2 + 4 * (DMA & 3), (UBYTE)k);
		outb(0xC2 + 4 * (DMA & 3), (UBYTE)(k >> 8));
		outb(0xD4, DMA & 3);
		return 1;
	}
	case 4: outb(0xD4, 4 | (DMA & 3)); return 1;
	case 6: pc_irq_unmask(irq); return 1;
	case 5: {                               /* what is left, in words less one, + 0x10000 when it is through */
		int st = inb(0xD0);
		outb(0xD8, 0);
		LONG v = inb(0xC2 + 4 * (DMA & 3));
		v |= inb(0xC2 + 4 * (DMA & 3)) << 8;
		return v | (st >> (DMA & 3) & 1) << 16;
	}
	}
	return 0;
}
