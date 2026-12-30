/* PC framebuffer: the mode GRUB set (Multiboot framebuffer info), or else one
 * the card's VESA BIOS set for us at the start (arch/pc/vesa), or else a
 * mode we set on a Bochs/QEMU VBE card without a BIOS ("-device
 * bochs-display"), found on the PCI bus. Without either the VGA text console stays. */
#include <tos/fb.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/arch.h>
#include <tos/panic.h>
#include "io.h"

#define VBE_INDEX 0x01CE
#define VBE_DATA  0x01CF
enum { VBE_ID, VBE_XRES, VBE_YRES, VBE_BPP, VBE_ENABLE, VBE_BANK, VBE_VIRT_W, VBE_VIRT_H };
#define VBE_ENABLED 0x01
#define VBE_LFB     0x40

static void vbe_w(UWORD i, UWORD v) { outw(VBE_INDEX, i); outw(VBE_DATA, v); }
static UWORD vbe_r(UWORD i) { outw(VBE_INDEX, i); return inw(VBE_DATA); }

static ULONG pci_r(int bus, int dev, int fn, int reg)
{
	outl(0xCF8, 0x80000000u | (ULONG)bus << 16 | (ULONG)dev << 11 | (ULONG)fn << 8 | (ULONG)(reg & 0xFC));
	return inl(0xCFC);
}

#ifndef __x86_64__
static bool by_vbe;                     /* vbe_set made the mode, not the BIOS */
#endif

/* BAR0 of the first display controller with QEMU's VGA ids (1234:1111). */
static ULONG find_lfb(void)
{
	for (int bus = 0; bus < 256; bus++)
		for (int dev = 0; dev < 32; dev++) {
			ULONG id = pci_r(bus, dev, 0, 0);
			if (id == 0xFFFFFFFFu)
				continue;
			if (id == 0x11111234u)
				return pci_r(bus, dev, 0, 0x10) & ~0xFu;
		}
	return 0;
}

static bool vbe_set(int w, int h, int bpp)
{
	UWORD id = vbe_r(VBE_ID);
	if (id < 0xB0C0 || id > 0xB0CF)
		return false;
	ULONG lfb = find_lfb();
	if (!lfb)
		return false;
	vbe_w(VBE_ENABLE, 0);
	vbe_w(VBE_XRES, (UWORD)w);
	vbe_w(VBE_YRES, (UWORD)h);
	vbe_w(VBE_BPP, (UWORD)bpp);
	vbe_w(VBE_VIRT_W, (UWORD)w);
	vbe_w(VBE_ENABLE, VBE_ENABLED | VBE_LFB);
	if (vbe_r(VBE_XRES) != w || vbe_r(VBE_YRES) != h || vbe_r(VBE_BPP) != bpp)
		return false;
	fb = (struct fb){ (UBYTE *)(uintptr_t)lfb, w, h, w * bpp / 8, bpp };
	return true;
}

/* Multiboot info from offset 88: the framebuffer GRUB set (flags bit 12). */
struct mb_fb {
	uint64_t addr;
	ULONG pitch, width, height;
	UBYTE bpp, type;                    /* type 0 indexed, 1 RGB */
} __attribute__((packed));

struct vesa {                           /* struct out in vesa/vesa.c */
	ULONG base, pitch, width, height, bpp;
	UBYTE font[9728];
	ULONG memory, nmodes;
	struct { UWORD w, h; } modes[40];
};
extern const struct vesa vesa_fb, vesa_dummy;   /* vesablob.S: from the start, and of vesa_rerun */

bool pc_fb_init(ULONG mb_flags, const void *mb_fbinfo);
void fb_memory(void);
LONG fb_mode(LONG n, LONG *w, LONG *h);
LONG fb_set(LONG w, LONG h);
bool pc_fb_init(ULONG mb_flags, const void *mb_fbinfo)
{
	int w, h, bpp;
	bool asked = fb_parse_mode(&w, &h, &bpp);
	if (mb_fbinfo && (mb_flags & (1u << 12)) && !vesa_fb.base) {      /* (else ours came after it) */
		const struct mb_fb *m = mb_fbinfo;
		if (m->addr < 0x100000000ull && m->type <= 1 &&
		    (m->bpp == 32 || m->bpp == 16 || (m->bpp == 8 && m->type == 0))) {
			fb = (struct fb){ (UBYTE *)(uintptr_t)m->addr, (int)m->width, (int)m->height,
					  (int)m->pitch, m->bpp };
			return true;
		}
	}
	if (cmdline_has("mbp52")) {             /* a MacBook Pro 5,2 started by EFI without a word about its screen: where Linux knows it to be */
		fb = (struct fb){ (UBYTE *)(uintptr_t)0xC0010000u, 1920, 1200, 2048 * 4, 32 };
		return true;
	}
	if (cmdline_has("efi"))                 /* no BIOS to ask */
		return false;
	if (!asked)
		kprintf("fb: bad fb= word, using 640x480x8\n");
	/* what the card's BIOS set at the very start (arch/pc/vesa), if it is what was
	 * asked for or nothing else does it (QEMU's card does any size) */
	bool exact = vesa_fb.base && vesa_fb.width == (ULONG)w && vesa_fb.height == (ULONG)h && vesa_fb.bpp == (ULONG)bpp;
	if (!exact && vbe_set(w, h, bpp)) {
#ifndef __x86_64__
		by_vbe = true;
#endif
		return true;
	}
	if (vesa_fb.base) {
		fb = (struct fb){ (UBYTE *)(uintptr_t)vesa_fb.base, (int)vesa_fb.width, (int)vesa_fb.height,
				  (int)vesa_fb.pitch, (int)vesa_fb.bpp };
		return true;
	}
#ifndef __x86_64__
	by_vbe = true;
#endif
	return vbe_set(640, 480, 8);
}

#ifndef __x86_64__
/* A DOS program had the card (arch/pc/vmio.c): the TOS screen's mode again. */
extern UBYTE vesa_low[1536];
void vesa_rerun(void);
void gdt_again(void);                   /* cpu.c */

bool fb_can_again(void);
bool fb_can_again(void)
{
	UWORD seg = *(const UWORD *)(const void *)(vesa_low + 0x42);
	return seg >= 0xC000 && seg < 0xE000 && *(const volatile UWORD *)0xC0000 == 0xAA55 &&
	       (by_vbe || !fb.base || (ULONG)(uintptr_t)fb.base == vesa_fb.base);
}

static void copy(void *to, const void *from, ULONG n)   /* memcpy, but NULL is an address too */
{
	__asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(n) : : "memory");
}

void pit_whole(void);                   /* cpu.c */
static void rerun(void)                 /* the card's BIOS once more; interrupts stay off meanwhile */
{
	static UBYTE keep[1536];
	ULONG s = arch_irq_save();
	UBYTE m1 = inb(0x21), m2 = inb(0xA1);
	outb(0x21, 0xFF);
	outb(0xA1, 0xFF);
	pit_whole();                            /* the speed limiter's pieces: this takes a tenth of a second on some cards */
	copy(keep, 0, sizeof keep);             /* address 0 is what is meant */
	copy(0, vesa_low, sizeof keep);
	vesa_rerun();
	gdt_again();
	copy(0, keep, sizeof keep);
	outb(0x21, m1);
	outb(0xA1, m2);
	arch_irq_restore(s);
}

void fb_again(void);
LONG fb_set_bpp(LONG w, LONG h, LONG bpp);
extern bool scr_managed(void);          /* vmio.c: XGEM's workspaces are in the card's memory */
void fb_again(void)
{
	if (scr_managed() && !by_vbe && fb_set_bpp(fb.width, fb.height, fb.bpp))
		return;                         /* (this way nothing is cleared) */
	rerun();
	if (by_vbe)
		(void)vbe_set(fb.width, fb.height, fb.bpp);
}

/* ---- other modes while the system runs (X_SCREEN, for XGEM) ------------------ */
bool mmu_map_screen(ULONG a, ULONG len);

/* Open the card's memory to programs, for the largest mode at least. */
void fb_memory(void)
{
	if (!cmdline_has("xgem") || by_vbe || !vesa_fb.base || (ULONG)(uintptr_t)fb.base != vesa_fb.base)
		return;
	ULONG n = vesa_fb.memory > 32u << 20 ? 32u << 20 : vesa_fb.memory;
	if (n >= (ULONG)fb.pitch * (ULONG)fb.height && mmu_map_screen(vesa_fb.base, n))
		fb_mem = n;
}

LONG fb_mode(LONG n, LONG *w, LONG *h)
{
	if (!fb_mem || n < 0)
		return 0;
	for (ULONG i = 0; i < vesa_fb.nmodes; i++)
		if ((ULONG)vesa_fb.modes[i].w * 2 * vesa_fb.modes[i].h <= fb_mem && n-- == 0) {
			*w = vesa_fb.modes[i].w;
			*h = vesa_fb.modes[i].h;
			return 1;
		}
	return 0;
}

static char *dec(char *p, ULONG v)
{
	if (v >= 10)
		p = dec(p, v / 10);
	*p++ = (char)('0' + v % 10);
	return p;
}

extern char vesa_cmd[256 + 96];
extern ULONG vesa_again;
LONG fb_set(LONG w, LONG h) { return fb_set_bpp(w, h, 16); }

LONG fb_set_bpp(LONG w, LONG h, LONG bpp)
{
	LONG mw, mh, i = 0;
	while (fb_mode(i, &mw, &mh) && (mw != w || mh != h))
		i++;
	if ((bpp == 16 && !fb_mode(i, &mw, &mh)) || !fb_can_again())
		return 0;
	char *p = vesa_cmd;
	memcpy(p, "fb=", 3);
	p = dec(p + 3, (ULONG)w);
	*p++ = 'x';
	p = dec(p, (ULONG)h);
	memcpy(p, bpp == 8 ? "x8" : "x16", bpp == 8 ? 3 : 4);
	vesa_again = 2;
	rerun();
	vesa_again = 1;                         /* after a DOS program: this mode */
	if (vesa_dummy.base != vesa_fb.base || vesa_dummy.width != (ULONG)w || vesa_dummy.height != (ULONG)h ||
	    vesa_dummy.bpp != (ULONG)bpp) {
		kprintf("fb: the card's BIOS did not set %ldx%ld\n", w, h);
		return 0;
	}
	fb = (struct fb){ fb.base, (int)w, (int)h, (int)vesa_dummy.pitch, (int)bpp };
	if (fb_accel.aim)
		fb_accel.aim(0, 0, 0, 0);
	kprintf("fb: now %ldx%ldx%ld, %d bytes a line\n", w, h, bpp, fb.pitch);
	return 1;
}
#else
void fb_memory(void) { }
LONG fb_mode(LONG n, LONG *w, LONG *h) { (void)n; (void)w; (void)h; return 0; }
LONG fb_set(LONG w, LONG h) { (void)w; (void)h; return 0; }
#endif

/* 8 bpp: the VGA DAC, 6 bits a component. */
void arch_fb_setpal(int reg, UBYTE r, UBYTE g, UBYTE b)
{
	outb(0x3C8, (UBYTE)reg);
	outb(0x3C9, r >> 2);
	outb(0x3C9, g >> 2);
	outb(0x3C9, b >> 2);
}
