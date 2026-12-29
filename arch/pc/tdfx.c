/* The 2D engine of 3dfx's Banshee, Voodoo 3 and later: rectangle fills and
 * copies within the screen, for the VDI (fb_accel, tos/fb.h). Register facts
 * from Linux's tdfx.h and tdfxfb.c.
 *
 * Everything the engine needs is set for each job: a DOS program or the
 * card's BIOS may have had the card in between. A job is waited for, so the
 * processor may touch the screen as soon as the call returns. If the engine
 * ever stops answering it is given up, and the VDI draws by itself again.
 * Boot word "noaccel" leaves it alone. */
#include <tos/types.h>
#include <tos/arch.h>
#include <tos/fb.h>
#include <tos/kprintf.h>
#include <tos/panic.h>
#include "pci.h"

enum {
	STATUS = 0,
	CLIP0MIN = 0x08, CLIP0MAX = 0x0C, DSTBASE = 0x10, DSTFORMAT = 0x14, SRCBASE = 0x34,
	CMDEXTRA = 0x38, SRCFORMAT = 0x54, SRCSIZE = 0x58, SRCXY = 0x5C, BACK = 0x60, FORE = 0x64, DSTSIZE = 0x68, DSTXY = 0x6C,
	COMMAND = 0x70, LAUNCH = 0x80,          /* these at 1 MB */
	COMMAND_3D = 0x120,                     /* at 2 MB */
};
#define BUSY     0x200                          /* STATUS */
#define FILL     0x05
#define BLIT     0x01                           /* screen to screen */
#define STRETCH  0x02                           /* screen to screen, of another size */
#define EXPAND   0x03                           /* from the processor, a bit a pixel here */
#define CLEAR    (1u << 16)                     /* bits that are 0 leave the screen alone */
#define ROWS_OF_32 (3u << 22)                   /* SRCFORMAT: each row begins a new 32 bits */
#define FROM_RIGHT  (1u << 14)
#define FROM_BOTTOM (1u << 15)
#define ROP(r)   ((ULONG)(r) << 24)

static volatile ULONG *io, *r2d, *r3d;
static ULONG origin, format;                    /* the screen in the card's memory */
static ULONG to_base, to_format, from_base, from_format;       /* where the next job draws, and from where */

static inline void put(int reg, ULONG v) { r2d[reg / 4] = v; }

static bool give_up(void)
{
	fb_accel = (struct fb_accel){ 0 };
	kprintf("3dfx: the drawing engine stopped answering, not used any more\n");
	return false;
}

static bool room(ULONG n)                       /* n free places in the queue (32) */
{
	for (long i = 0; i < 2000000; i++)
		if ((io[STATUS] & 0x1F) >= n)
			return true;
	return give_up();
}

static bool idle(void)
{
	int quiet = 0;
	if (!room(1))
		return false;
	r3d[COMMAND_3D / 4] = 0;                /* a no-op, behind the job */
	for (long i = 0; i < 4000000; i++)
		if (!(io[STATUS] & BUSY) && ++quiet == 3)
			return true;
	return give_up();
}

static bool setup(void)
{
	if (!room(12))
		return false;
	put(CLIP0MIN, 0);
	put(CLIP0MAX, 0x0FFF0FFF);
	put(CMDEXTRA, 0);
	put(DSTBASE, to_base);
	put(DSTFORMAT, to_format);
	return true;
}

static void aim(ULONG to, ULONG topitch, ULONG from, ULONG frompitch)
{
	ULONG depth = (fb.bpp == 8 ? 1u : fb.bpp == 16 ? 3u : 5u) << 16;
	format = (ULONG)fb.pitch | depth;               /* the mode may have changed */
	to_base = origin + to;
	to_format = topitch ? topitch | depth : format;
	from_base = origin + from;
	from_format = frompitch ? frompitch | depth : format;
}

static bool fill(int x, int y, int w, int h, uint32_t v, bool xor_it)
{
	if (!setup())
		return false;
	put(FORE, v);
	put(COMMAND, FILL | ROP(xor_it ? 0x66 : 0xCC));
	put(DSTSIZE, (ULONG)w | (ULONG)h << 16);
	put(LAUNCH, (ULONG)x | (ULONG)y << 16);
	return idle();
}

static bool copy_start(int sx, int sy, int dx, int dy, int w, int h)
{
	ULONG c = BLIT | ROP(0xCC);
	if (!setup())
		return false;
	if (sx <= dx) {                         /* so that an overlap comes out right */
		c |= FROM_RIGHT;
		sx += w - 1;
		dx += w - 1;
	}
	if (sy <= dy) {
		c |= FROM_BOTTOM;
		sy += h - 1;
		dy += h - 1;
	}
	put(SRCBASE, from_base);
	put(SRCFORMAT, from_format);
	put(COMMAND, c);
	put(DSTSIZE, (ULONG)w | (ULONG)h << 16);
	put(DSTXY, (ULONG)dx | (ULONG)dy << 16);
	put(LAUNCH, (ULONG)sx | (ULONG)sy << 16);
	return true;
}

static bool copy(int sx, int sy, int dx, int dy, int w, int h)
{
	return copy_start(sx, sy, dx, dy, w, h) && idle();
}

/* 320 pixels of h lines from line y on, twice as large (X_SCALE) */
bool tdfx_double(ULONG from, ULONG to, ULONG pitch, int y, int h)
{
	aim(to, pitch, from, 640);
	bool ok = setup();
	if (ok) {
		put(SRCBASE, from_base);
		put(SRCFORMAT, from_format);
		put(SRCSIZE, 320 | (ULONG)h << 16);
		put(COMMAND, STRETCH | ROP(0xCC));
		put(DSTSIZE, 640 | (ULONG)h << 17);
		put(DSTXY, (ULONG)y << 17);
		put(LAUNCH, (ULONG)y << 16);
		ok = idle();
	}
	aim(0, 0, 0, 0);
	return ok;
}

static bool mono(int x, int y, int w, int h, const ULONG *bits, int words,
                 uint32_t fg, uint32_t bg, bool transparent, bool xor_it)
{
	int n = (w + 31) / 32, free = 0;
	if (!setup())                           /* 12 places, 5 used */
		return false;
	put(FORE, fg);
	put(BACK, bg);
	put(SRCXY, 0);
	put(SRCFORMAT, ROWS_OF_32);
	put(DSTSIZE, (ULONG)w | (ULONG)h << 16);
	put(DSTXY, (ULONG)x | (ULONG)y << 16);
	if (!room(1))
		return false;
	put(COMMAND, EXPAND | (transparent ? CLEAR : 0) | ROP(xor_it ? 0x66 : 0xCC));
	for (; h--; bits += words)
		for (int i = 0; i < n; i++) {
			if (!free) {
				if (!room(31))
					return true;    /* some of it may be there: not to be drawn again */
				free = 30;
			}
			free--;
			ULONG v = bits[i];      /* its first byte is the lowest, bit 7 of it on the left */
			put(LAUNCH, v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24);
		}
	idle();
	return true;
}

void tdfx_init(void);
void tdfx_init(void)
{
	if (!fb.base || cmdline_has("noaccel"))
		return;
	for (int i = 0; i < pci_count(); i++) {
		const struct pcidev *d = pci_dev(i);
		if (d->vendor != 0x121A || (d->device != 3 && d->device != 5 && d->device != 9))
			continue;
		bool isio;
		ULONG size, regs = pci_bar(d, 0, &isio, &size), mem = pci_bar(d, 1, &isio, &size);
		ULONG at = (ULONG)(uintptr_t)fb.base;
		if (!regs || !mem || at < mem || at - mem >= 0x1000000)
			continue;                       /* the screen is another card's */
		io = mmu_map_io(regs, 0x1000);
		r2d = mmu_map_io(regs + 0x100000, 0x1000);
		r3d = mmu_map_io(regs + 0x200000, 0x1000);
		if (!io || !r2d || !r3d)
			return;
		origin = at - mem;
		aim(0, 0, 0, 0);
		fb_accel.aim = aim;
		fb_accel.fill = fill;
		fb_accel.copy = copy;
		fb_accel.mono = mono;
		fb_accel.copy_start = copy_start;
		/* its memory, as tdfxfb reads it */
		ULONG d0 = io[0x18 / 4], d1 = io[0x1C / 4];
		ULONG mb = (d0 & 1u << 26 ? 8 : 4) * ((d1 & 1u << 30) && !(d0 & 1u << 27) ? 1 : 2);
		/* is it all there? each 64 KB says its number, the last ones first */
		if (fb_mem) {
			ULONG n = ((mb << 20) - origin) / 65536, ok = 0;
			volatile ULONG *m = (volatile ULONG *)(uintptr_t)at;
			if (n > fb_mem / 65536)
				n = fb_mem / 65536;
			for (ULONG k = n; k-- > 0; )
				m[k * 16384] = 0x3DF00000u + k;
			while (ok < n && m[ok * 16384] == 0x3DF00000u + ok)
				ok++;
			fb_mem = ok * 65536;
			if (fb_mem >= 0x400000) {       /* the last of it for X_SCALE */
				fb_mem -= 0x20000;
				fb_small = fb_mem;
			}
			kprintf("3dfx: %lu MB, %lu KB for screens\n", mb, fb_mem / 1024);
		}
		kprintf("3dfx %04x: its 2D engine draws for the VDI\n", d->device);
		return;
	}
}
