/* The screen mode, from the graphics card's own BIOS (VESA VBE 2.0 on, a
 * linear framebuffer). Runs once, before the kernel does anything else, in
 * 32-bit code at 0x10000: see real.S. "fb=WxHxD" chooses the mode; without
 * one that fits, 640x480 in the depths the VDI knows. The boot words "vga"
 * and "novesa" keep it off, and so does a screen the loader has set up
 * already (which is all there is on UEFI machines: they have no INT 10h). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

struct rm { u16 ax, bx, cx, dx, di, es, bp; };
void real_int10(struct rm *r);

struct out {
	u32 base, pitch, width, height, bpp;    /* pitch 1 coming in: again, after a DOS program; 2: another
	                                         * mode while the kernel runs, keeping the card's memory */
	u8 font[9728];
	u32 memory, nmodes;                     /* the card's, in bytes; */
	struct { u16 w, h; } modes[40];         /* what it has in 16 bits a pixel (565, linear) */
};

static u8 info[512], mode[256];
static int vbe2;                        /* the BIOS can set linear framebuffers */
#define BASE 0x10000u
static u16 off(const void *p) { return (u16)((u32)p - BASE); }
static u16 w16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 w32(const u8 *p) { return w16(p) | (u32)w16(p + 2) << 16; }

static int word(const char *cmd, const char *w)
{
	for (const char *c = cmd; *c; c++) {
		int i = 0;
		if (c != cmd && c[-1] != ' ')
			continue;
		while (w[i] && c[i] == w[i])
			i++;
		if (!w[i] && (!c[i] || c[i] == ' '))
			return 1;
	}
	return 0;
}

static u32 number(const char **s)
{
	u32 v = 0;
	while (**s >= '0' && **s <= '9')
		v = v * 10 + (u32)(*(*s)++ - '0');
	return v;
}

static int call(u16 ax, u16 bx, u16 cx, const void *buf)
{
	struct rm r = { ax, bx, cx, 0, off(buf), (u16)(BASE >> 4), 0 };
	real_int10(&r);
	return r.ax == 0x004F;
}

/* ---- cards whose BIOS is VESA 1.2: no linear framebuffer from it ----------
 * The common chips have one all the same. Set the BIOS's mode, then switch it
 * on in the chip's own registers; its address is the card's PCI one. */
static void outb(u16 p, u8 v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static void outl(u16 p, u32 v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static u8 idx(u16 p, u8 i) { outb(p, i); return inb((u16)(p + 1)); }
static void setidx(u16 p, u8 i, u8 v) { outb(p, i); outb((u16)(p + 1), v); }
#define CRTC 0x3D4
#define SEQ  0x3C4

static u32 pci(u32 bus, u32 dev, u32 reg)
{
	outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | reg);
	return inl(0xCFC);
}

/* The linear framebuffer of the VGA card, switched on; 0: not a chip we know. */
static u32 chip_linear(void)
{
	for (u32 bus = 0; bus < 4; bus++)
		for (u32 dev = 0; dev < 32; dev++) {
			u32 id = pci(bus, dev, 0), base;
			if ((id & 0xFFFF) == 0xFFFF || (pci(bus, dev, 8) >> 16) != 0x0300)
				continue;
			base = pci(bus, dev, 0x10);
			if ((base & 1) || !(base &= ~0xFu))
				continue;
			switch (id & 0xFFFF) {
			case 0x5333:                    /* S3: unlock, then linear addressing, 4 MB */
				setidx(CRTC, 0x38, 0x48);
				setidx(CRTC, 0x39, 0xA5);
				setidx(CRTC, 0x58, (u8)(idx(CRTC, 0x58) | 0x13));
				return base;
			case 0x1013:                    /* Cirrus Logic GD543x, GD544x */
				setidx(SEQ, 0x06, 0x12);
				setidx(SEQ, 0x07, (u8)((idx(SEQ, 0x07) & 0x0F) | 0xF0));
				return base;
			}
		}
	return 0;
}

static int keep;                        /* mode bit 15: the memory isn't cleared */

static int try_mode(struct out *o, u32 w, u32 h, u32 bpp)
{
	u32 list = ((u32)w16(info + 16) << 4) + w16(info + 14);
	for (int i = 0; i < 512; i++) {
		u16 m = *(volatile u16 *)(list + 2 * (u32)i);
		if (m == 0xFFFF)
			break;
		for (unsigned k = 0; k < sizeof mode; k++)
			mode[k] = 0;
		if (!call(0x4F01, 0, m, mode))
			continue;
		if ((w16(mode) & 0x11) != 0x11)         /* there, graphics */
			continue;
		int linear = vbe2 && (w16(mode) & 0x80);
		if (w16(mode + 18) != w || w16(mode + 20) != h || mode[25] != bpp)
			continue;
		if (bpp == 8 ? mode[27] != 4 : (mode[27] != 6 && mode[27] != 4))
			continue;                       /* packed pixels or direct colour */
		if (bpp == 16 && mode[27] == 6 && mode[33] != 6)
			continue;                       /* 555 */
		if (!linear && bpp != 8)
			continue;
		if (!call(0x4F02, (u16)((linear ? m | 0x4000 : m) | (keep ? 0x8000 : 0)), 0, mode))
			continue;
		o->base = linear ? w32(mode + 40) : chip_linear();
		o->pitch = w16(info + 4) >= 0x300 && w16(mode + 50) ? w16(mode + 50) : w16(mode + 16);
		o->width = w;
		o->height = h;
		o->bpp = bpp;
		return o->base != 0;
	}
	return 0;
}

static void list_modes(struct out *o)
{
	u32 list = ((u32)w16(info + 16) << 4) + w16(info + 14);
	o->memory = (u32)w16(info + 18) << 16;
	for (int i = 0; i < 512 && o->nmodes < 40; i++) {
		u16 m = *(volatile u16 *)(list + 2 * (u32)i);
		u32 w, h, k;
		if (m == 0xFFFF)
			break;
		for (k = 0; k < sizeof mode; k++)
			mode[k] = 0;
		if (!call(0x4F01, 0, m, mode) || (w16(mode) & 0x91) != 0x91)
			continue;
		w = w16(mode + 18);
		h = w16(mode + 20);
		if (mode[25] != 16 || (mode[27] != 6 && mode[27] != 4) || (mode[27] == 6 && mode[33] != 6) ||
		    w < 640 || w > 2048 || (w & 15) || h < 400 || h > 1536)
			continue;
		for (k = 0; k < o->nmodes; k++)
			if (o->modes[k].w == w && o->modes[k].h == h)
				break;
		if (k < o->nmodes)
			continue;
		for (k = o->nmodes++; k && (o->modes[k - 1].w > w || (o->modes[k - 1].w == w && o->modes[k - 1].h > h)); k--)
			o->modes[k] = o->modes[k - 1];
		o->modes[k].w = (u16)w;
		o->modes[k].h = (u16)h;
	}
}

/* The BIOS's own characters: 128 of 8 lines, or 256. */
static void font(u8 *to, u16 which, u32 h)
{
	struct rm r = { 0x1130, (u16)(which << 8), 0, 0, 0, (u16)(BASE >> 4), 0 };
	real_int10(&r);
	const volatile u8 *p = (const volatile u8 *)(((u32)r.es << 4) + r.bp);
	if (r.es < 0xC000)                      /* not a ROM: no answer */
		return;
	for (u32 i = 0; i < (h == 8 ? 128 : 256) * h; i++)
		to[i] = p[i];
}

/* mbi: a copy of the Multiboot information's first 120 bytes */
void vesa_main(const u8 *mbi, const char *cmd, struct out *o)
{
	static const u8 depths[3] = { 8, 16, 32 };
	u32 w = 640, h = 480, bpp = 8;

	/* GRUB has set a mode (640x480x32, as boot.S's header prefers): kept, unless one is asked for here and
	 * the card's BIOS can set it. Started by EFI there is none: no INT 10h in its place at 0:40. */
	int asked = 0;
	for (const char *c = cmd; *c && !asked; c++)
		asked = (c == cmd || c[-1] == ' ') && c[0] == 'f' && c[1] == 'b' && c[2] == '=';
	const u8 *volatile ivt = (const u8 *)0x40;
	if ((w32(mbi) & 1u << 12) && mbi[88 + 21] <= 1 &&
	    (mbi[88 + 20] == 8 || mbi[88 + 20] == 16 || mbi[88 + 20] == 32) && !(asked && w16(ivt + 2) >= 0xC000))
		return;
	if (word(cmd, "vga") || word(cmd, "novesa")) {
		if (o->pitch == 1)              /* after a DOS program: the text screen again */
			real_int10(&(struct rm){ 3, 0, 0, 0, 0, (u16)(BASE >> 4), 0 });
		return;
	}
	for (const char *c = cmd; *c; c++)
		if ((c == cmd || c[-1] == ' ') && c[0] == 'f' && c[1] == 'b' && c[2] == '=') {
			const char *s = c + 3;
			w = number(&s);
			if (*s == 'x')
				s++;
			h = number(&s);
			if (*s == 'x') {
				s++;
				bpp = number(&s);
			}
			break;
		}
	keep = o->pitch == 2;
	font(o->font, 3, 8);                    /* for DOS programs' screens (dos/) */
	font(o->font + 1024, 4, 8);
	font(o->font + 2048, 2, 14);
	font(o->font + 5632, 6, 16);
	info[0] = 'V'; info[1] = 'B'; info[2] = 'E'; info[3] = '2';
	if (!call(0x4F00, 0, 0, info) || info[0] != 'V' || info[1] != 'E' || w16(info + 4) < 0x102)
		return;
	vbe2 = w16(info + 4) >= 0x200;
	if (!o->pitch && vbe2)
		list_modes(o);
	if (try_mode(o, w, h, bpp))
		return;
	if (keep)                               /* that one or none */
		return;
	for (int i = 0; i < 3; i++)
		if (try_mode(o, w, h, depths[i]))
			return;
	for (int i = 0; i < 3; i++)
		if (try_mode(o, 640, 480, depths[i]))
			return;
	struct rm text = { 3, 0, 0, 0, 0, (u16)(BASE >> 4), 0 };   /* none: back to the text screen */
	real_int10(&text);
}
