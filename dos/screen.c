/*
 * The DOS screen on TOS's. As long as a program only prints, its output goes
 * to the TOS console (pcbios.c, tty). When it does more, the whole screen
 * becomes the PC's 80 by 25 characters, drawn from the program's B8000 memory
 * whenever that changes.
 */
#include <string.h>
#include <osbind.h>
#include "rundos.h"

extern const u16 dat_8x16[];           /* kernel/font8x16.c, if there is no VGA BIOS's */

u8 fonts[9728];                         /* 8x8, 8x14, 8x16 */
long ram16x32[64];
int hw;
static int can;                         /* the kernel lends the card */
static int managed;                     /* XGEM has the screen: a program gets all of it, from the start */
static u8 low[1536];                    /* the PC's vectors and BIOS data */
static int scr[5];                      /* address, width, height, bytes a line, bits a pixel */
static int have, open_, lines;
static u16 shown[80 * 60];
static u32 cursor;                      /* where it is drawn: 1 + offset, 0 nowhere */
static u32 frames;
static long pal[256], oldpal[256];
static u32 colour[16];

static const u32 cga[16] = { 0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
                             0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF };

void screen_init(void)
{
	can = (int)__x86_trap14((long)X_VMVGA, 0L, (long)low);
	have = (int)__x86_trap14((long)X_VMSCREEN, (long)scr) && scr[1] >= 640 && scr[2] >= 400;
	if (!__x86_trap14((long)X_VMFONT, (long)fonts))
		for (int c = 0; c < 256; c++)           /* the font is one bitmap, 256 characters wide */
			for (int y = 0; y < 16; y++) {
				u16 w = dat_8x16[y * 128 + c / 2];
				u8 b = (u8)(c & 1 ? w : w >> 8);
				fonts[5632 + 16 * c + y] = b;
				if (y & 1)
					fonts[8 * c + y / 2] = b;
				if (y > 0 && y < 15)
					fonts[2048 + 14 * c + y - 1] = b;
			}
}

int hw_can(void) { return can; }

/* The video BIOS's own vector, there from the start: DOS/32A complains of one that changes. */
void screen_vector(void) { memcpy(mem + 4 * 0x6D, low + 4 * 0x6D, 4); }

/* Under XGEM: the screen at once, for what the program prints too; and when it
 * ends in text mode, a key before that goes. */
void screen_managed(void)
{
	managed = (int)__x86_trap14((long)X_SCRLEND, 0L, 0L) & 1;
	if (managed) {
		console = 0;
		screen_open();
	}
}

void screen_wait(void)
{
	int m = M8(0x449);
	u32 t0;
	if (shell_quiet || !managed || !open_ || !(m <= 3 || m == 7))
		return;
	for (const char *s = "\r\n[Press a key]"; *s; s++)
		tty((u8)*s);
	while (__x86_trap14((long)X_VMINPUT, 2L, 0L) != -1)
		;
	for (t0 = hz200(); hz200() - t0 < 600 * 200u;) {
		long k = __x86_trap14((long)X_VMINPUT, 2L, 0L);
		if (k > 0 && k < 0x80 && k != 0x1D && k != 0x38 && k != 0x2A && k != 0x36)     /* (not Ctrl, Alt or Shift alone) */
			break;
		screen_draw();
		nap();
	}
}

static void clear_all(void)
{
	for (int y = 0; y < scr[2]; y++)
		memset((u8 *)scr[0] + y * scr[3], 0, (size_t)(scr[1] * scr[4] / 8));
}

void screen_open(void)
{
	if (open_ || (!have && !can))
		return;
	open_ = 1;
	(void)__x86_trap14((long)X_SCRLEND, 1L, 0L);
	(void)Cconws("\033f");                  /* TOS's own cursor would blink through */
	if (scr[4] == 8) {
		(void)__x86_trap14(94L, 0L, 256L, (long)oldpal);
		if (!can) {
			memcpy(pal, oldpal, sizeof pal);
			for (int i = 0; i < 16; i++)
				pal[i] = (long)cga[i];
			(void)__x86_trap14(93L, 0L, 16L, (long)pal);
		}
	}
	if (can && __x86_trap14((long)X_VMVGA, 1L, 0L)) {
		/* the real thing: the card's BIOS sets text mode, and shows what we have printed so far */
		static u8 text[4000];
		u32 pos = M16(0x450);
		memcpy(text, mem + 0xB8000, sizeof text);
		memcpy(mem + 0x449, low + 0x449, 0x466 - 0x449 + 1);
		memcpy(mem + 0x484, low + 0x484, 7);
		memcpy(mem + 0x4A8, low + 0x4A8, 4);
		memcpy(mem + 4 * 0x1F, low + 4 * 0x1F, 4);
		memcpy(mem + 4 * 0x43, low + 4 * 0x43, 4);
		(void)__x86_trap14((long)X_VMVGA, 3L, (long)(mem + 0xC0000));
		bios10 = ((const u32p *)(low + 0x40))->v;
		hw = 1;
		cpu.vga = 1;
		call_bios(3, 0, 0, 0);
		memcpy((void *)0xB8000, text, sizeof text);
		call_bios(0x0200, 0, 0, pos);
		return;
	}
	for (int i = 0; i < 16; i++) {
		u32 c = cga[i];
		colour[i] = scr[4] == 8 ? (u32)i : scr[4] == 32 ? c : (c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x1F);
	}
	clear_all();
	memset(shown, 0xFF, sizeof shown);
	cursor = 0;
	lines = 0;
}

void screen_close(void)
{
	if (!open_)
		return;
	open_ = 0;
	int was = M8(0x449), text = (!hw && !vga_on()) || was <= 3 || was == 7;
	vga_off();
	if (hw) {
		if (text)
			memcpy(mem + 0xB8000, (void *)0xB8000, 0x8000);
		else {
			/* ended in the middle of its picture (Ctrl-Alt-Del): text mode first, as a program does that ends by
			 * itself. A Voodoo 3 that is taken from a game's own mode shows garbage. */
			in_bios = 0;
			bios_hurry = 1;
			cpu.pm = cpu.step = 0;
			cpu.speed = 0;
			call_bios(3, 0, 0, 0);
		}
		hw = 0;
		cpu.vga = 0;
		(void)__x86_trap14((long)X_VMVGA, 2L, 0L);
	}
	if (managed) {                          /* what it has left is gone with its screen: see screen_wait */
		(void)__x86_trap14((long)X_SCRLEND, 2L, 0L);
		console = 1;
		return;
	}
	if (have)
		clear_all();
	if (scr[4] == 8)
		(void)__x86_trap14(93L, 0L, 256L, (long)oldpal);
	(void)Cconws("\033E\033e");                  /* the TOS console starts afresh */
	console = 1;

	/* and shows what the program has left on its screen, as on a PC */
	u32 rows = M8(0x450 + 2u * M8(0x462) + 1), b = 0xB8000 + (M16(0x44E) & 0x3FFF), w = M16(0x44A) == 40 ? 80 : 160;
	if (!text)
		return;
	for (u32 y = 0; y <= rows && y < 25; y++) {
		int n = (int)w / 2;
		while (n && (M8(b + w * y + 2 * (u32)n - 2) == ' ' || !M8(b + w * y + 2 * (u32)n - 2)))
			n--;
		if (y == rows && !n)
			break;
		for (int x = 0; x < n; x++) {
			u8 c = M8(b + w * y + 2 * (u32)x);
			(void)Bconout(5, c);            /* the character itself, whatever it is */
		}
		(void)Cconws("\r\n");
	}
}

void screen_trouble(const char *s)      /* under XGEM there is no other place to say it */
{
	if (!managed || !open_)
		return;
	if (M8(0x449) > 3 && M8(0x449) != 7 && hw)
		call_bios(3, 0, 0, 0);
	for (const char *t = "\r\nDOS program: "; *t; t++)
		tty((u8)*t);
	for (; *s; s++)
		tty((u8)*s);
	screen_wait();
}

static void cell(int x, int y, u16 v, int h, int from, int to)  /* from..to: the cursor's lines */
{
	const u8 *f = fonts + (h == 8 ? 0 : h == 14 ? 2048 : 5632) + (v & 0xFF) * (u32)h;
	u32 fg = colour[v >> 8 & 15], bg = colour[v >> 12 & 15];
	int left = (scr[1] - 640) / 2, top = (scr[2] - 400) / 2;
	for (int i = 0; i < h; i++) {
		u32 bits = i >= from && i <= to ? 0xFFu : f[i];
		u8 *p = (u8 *)scr[0] + (top + y * h + i) * scr[3] + (left + 8 * x) * scr[4] / 8;
		for (int k = 0; k < 8; k++, bits <<= 1) {
			u32 c = bits & 0x80 ? fg : bg;
			if (scr[4] == 8) p[k] = (u8)c;
			else if (scr[4] == 16) ((u16 *)p)[k] = (u16)c;
			else ((u32 *)p)[k] = c;
		}
	}
}

/* 25 times a second: what has changed, and the cursor. */
void screen_draw(void)
{
	int rows = M8(0x484) + 1, h = M8(0x485), page = M16(0x44E);
	u32 at = 0;
	if (!open_ || hw)
		return;
	if (soft_vga && vga_on()) {
		vga_draw(scr);
		lines = 0;                      /* and the text afresh, after */
		return;
	}
	if (rows > 50) rows = 50;
	if (h != 8 && h != 14) h = 16;
	if (rows * h > 400) h = 8;
	if (lines != rows * 256 + h) {
		lines = rows * 256 + h;
		clear_all();
		memset(shown, 0xFF, sizeof shown);
	}
	frames++;
	u32 pos = M16(0x450 + 2u * M8(0x462)), shape = M16(0x460);
	if (!(shape >> 8 & 0x20) && (frames >> 3 & 1) && (pos >> 8) < (u32)rows && (pos & 0xFF) < 80)
		at = 1 + (pos >> 8) * 80 + (pos & 0xFF);
	const u16 *b = (const u16 *)(mem + 0xB8000 + (page & 0x7FFF));
	if (cursor && cursor != at)
		shown[cursor - 1] = (u16)~b[cursor - 1];
	for (int i = 0; i < rows * 80; i++)
		if (b[i] != shown[i] || ((u32)i + 1 == at && cursor != at)) {
			int from = 99, to = -1;
			if ((u32)i + 1 == at) {
				from = (int)(shape >> 8 & 31);
				to = (int)(shape & 31);
				if (to < 8 && h > 8) {          /* given for a CGA's 8 lines */
					from = from * h / 8;
					to = to * h / 8 + 1;
				}
			}
			cell(i % 80, i / 80, b[i], h, from, to);
			shown[i] = b[i];
		}
	cursor = at;

	static int mcell = -1;
	int m = mouse_cell();
	if (m >= rows * 80)
		m = -1;
	if (mcell >= 0 && mcell != m)
		cell(mcell % 80, mcell / 80, b[mcell], h, 99, -1);
	if (m >= 0)                                     /* swapped colours */
		cell(m % 80, m / 80, (u16)((b[m] & 0xFF) | (b[m] >> 4 & 0x0F00) | (b[m] << 4 & 0xF000)), h, 99, -1);
	mcell = m;
}

/* ---- the mouse pointer on the real card ---------------------------------------------- */

static u32 pin(u32 p) { return (u32)__x86_trap14((long)X_VMPORT, (long)(p | 1u << 16), 0L); }
static void pout(u32 p, u32 v) { (void)__x86_trap14((long)X_VMPORT, (long)(p | 0x01010000u), (long)v); }
static u32 idx(u32 p, u32 i) { pout(p, i); return pin(p + 1); }
static void setidx(u32 p, u32 i, u32 v) { pout(p, i); pout(p + 1, v); }

static u8 under[4][16][3];              /* what the pointer covers, by plane */
static u8 under13[16][16];
static int drawn, dx, dy, dmode;

static void planar(int back)            /* 16 colours: put it back, or save and draw */
{
	volatile u8 *v = (volatile u8 *)0xA0000 + M16(0x44E);
	int w = M16(0x44A), h = (M8(0x484) + 1) * M16(0x485);
	u32 gi = pin(0x3CE), si = pin(0x3C4), g[9], mask = idx(0x3C4, 2);
	for (u32 i = 0; i < 9; i++)
		g[i] = idx(0x3CE, i);
	setidx(0x3CE, 1, 0);
	setidx(0x3CE, 3, 0);
	setidx(0x3CE, 5, 0);
	setidx(0x3CE, 8, 0xFF);
	for (u32 p = 0; p < 4; p++) {
		setidx(0x3CE, 4, p);
		setidx(0x3C4, 2, 1u << p);
		for (int y = 0; y < 16; y++) {
			if (dy + y < 0 || dy + y >= h)
				continue;
			u32 and = ~((~(u32)mouse_shape[y] & 0xFFFF) << 8 >> (dx & 7));  /* 24 bits: three bytes */
			u32 xor = (u32)mouse_shape[16 + y] << 8 >> (dx & 7);
			for (int k = 0; k < 3; k++) {
				int bx = (dx >> 3) + k;
				if (bx < 0 || bx >= w)
					continue;
				volatile u8 *a = v + (dy + y) * w + bx;
				if (back)
					*a = under[p][y][k];
				else {
					u8 o = *a;
					under[p][y][k] = o;
					*a = (u8)((o & (u8)(and >> (16 - 8 * k))) ^ (u8)(xor >> (16 - 8 * k)));
				}
			}
		}
	}
	for (u32 i = 0; i < 9; i++)
		setidx(0x3CE, i, g[i]);
	setidx(0x3C4, 2, mask);
	pout(0x3CE, gi);
	pout(0x3C4, si);
}

static void chunky(int back)            /* mode 13h */
{
	for (int y = 0; y < 16; y++)
		for (int x = 0; x < 16; x++) {
			if (dy + y < 0 || dy + y >= 200 || dx + x < 0 || dx + x >= 320)
				continue;
			volatile u8 *a = (volatile u8 *)0xA0000 + (dy + y) * 320 + dx + x;
			if (back) {
				*a = under13[y][x];
				continue;
			}
			under13[y][x] = *a;
			int and = mouse_shape[y] >> (15 - x) & 1, xor = mouse_shape[16 + y] >> (15 - x) & 1;
			if (!and || xor)
				*a = and ? (u8)~*a : xor ? 15 : 0;
		}
}

static void one(int back)
{
	if (dmode <= 3 || dmode == 7) {
		volatile u16 *a = (volatile u16 *)0xB8000 + M16(0x44E) / 2 + dy / 8 * M16(0x44A) + dx / 8;
		*a = (u16)(*a ^ 0x7700);
	} else if (dmode == 0x13)
		chunky(back);
	else if (dmode >= 0x0D && dmode <= 0x12)
		planar(back);
}

/* show: 1 at x, y; 0 off; -1 forget it, the screen is new */
void mouse_draw(int show, int x, int y)
{
	int m = M8(0x449);
	if (show < 0) {
		drawn = 0;
		return;
	}
	if (m > 3 && m != 7) {
		x = (m == 0x13 || m == 0x0D || m == 4 || m == 5 ? x / 2 : x) - mouse_hx;
		y -= mouse_hy;
	}
	if (drawn && (!show || m != dmode || x != dx || y != dy)) {
		if (m == dmode)
			one(1);
		drawn = 0;
	}
	if (show && !drawn) {
		dx = x;
		dy = y;
		dmode = m;
		one(0);
		drawn = 1;
	}
}
