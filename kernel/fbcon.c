/* The VT52 console on a linear framebuffer: cells of Atari's 8x16 system font
 * (pixvdi/sources/font8x16.c, the font the VDI's escape code uses). Colours are
 * the 16 hardware registers; at 8 bpp the pixel is the register, at 16/32 bpp
 * the register's RGB from st_palette. */
#include <tos/fb.h>
#include <tos/panic.h>
#include <tos/kstring.h>
#include <tos/arch.h>

struct fb fb;
struct fb_accel fb_accel;
ULONG fb_mem, fb_small;

/* The ST/TT/Falcon default palette, registers 0-15 (0 white ... 15 black). */
const UBYTE st_palette[16][3] = {
	{ 0xFF, 0xFF, 0xFF }, { 0xFF, 0x00, 0x00 }, { 0x00, 0xFF, 0x00 }, { 0xFF, 0xFF, 0x00 },
	{ 0x00, 0x00, 0xFF }, { 0xFF, 0x00, 0xFF }, { 0x00, 0xFF, 0xFF }, { 0xB6, 0xB6, 0xB6 },
	{ 0x6D, 0x6D, 0x6D }, { 0xFF, 0x6D, 0x6D }, { 0x6D, 0xFF, 0x6D }, { 0xFF, 0xFF, 0x6D },
	{ 0x6D, 0x6D, 0xFF }, { 0xFF, 0x6D, 0xFF }, { 0x6D, 0xFF, 0xFF }, { 0x00, 0x00, 0x00 },
};

extern const UWORD dat_8x16[];          /* 256 glyphs side by side, 256 bytes x 16 lines */
#define FONT_FORM 256
#define CELL_W 8
#define CELL_H 16

/* Byte c of a font line: the form is big-endian words, so byte c is the high
 * half of word c/2 when c is even. */
static UBYTE glyph_row(UBYTE c, int y)
{
	UWORD w = dat_8x16[(y * FONT_FORM + c) / 2];
	return (UBYTE)(c & 1 ? w : w >> 8);
}

ULONG fb_rgb(UBYTE r, UBYTE g, UBYTE b)
{
	if (fb.bpp == 16)
		return (ULONG)(r >> 3) << 11 | (ULONG)(g >> 2) << 5 | (ULONG)(b >> 3);
	return (ULONG)r << 16 | (ULONG)g << 8 | b;
}

static ULONG pixel(UBYTE reg)
{
	reg &= 15;
	if (fb.bpp == 8)
		return reg;
	return fb_rgb(st_palette[reg][0], st_palette[reg][1], st_palette[reg][2]);
}

static void put_px(UBYTE *p, ULONG v)
{
	switch (fb.bpp) {
	case 8:  *p = (UBYTE)v; break;
	case 16: *(UWORD *)(void *)p = (UWORD)v; break;
	default: *(ULONG *)(void *)p = v; break;
	}
}

/* What each cell holds, for the cursor (drawn as the cell in swapped colours). */
#define MAXC 256
#define MAXR 100
static struct { UBYTE ch, fg, bg; } cells[MAXR][MAXC];

static void draw_cell(int x, int y, UBYTE ch, UBYTE fg, UBYTE bg)
{
	ULONG f = pixel(fg), b = pixel(bg);
	int bytes = fb.bpp / 8;
	UBYTE *line = fb.base + (size_t)(y * CELL_H) * (size_t)fb.pitch + (size_t)(x * CELL_W * bytes);
	for (int r = 0; r < CELL_H; r++, line += fb.pitch) {
		UBYTE bits = glyph_row(ch, r);
		UBYTE *p = line;
		for (int i = 0; i < CELL_W; i++, p += bytes, bits = (UBYTE)(bits << 1))
			put_px(p, bits & 0x80 ? f : b);
	}
}

static void fc_draw(int x, int y, UBYTE ch, UBYTE fg, UBYTE bg)
{
	if (x < MAXC && y < MAXR)
		cells[y][x].ch = ch, cells[y][x].fg = fg, cells[y][x].bg = bg;
	draw_cell(x, y, ch, fg, bg);
}

static void fc_cursor(int x, int y, bool visible)
{
	if (x >= MAXC || y >= MAXR)
		return;
	if (visible)
		draw_cell(x, y, cells[y][x].ch, cells[y][x].bg, cells[y][x].fg);
	else
		draw_cell(x, y, cells[y][x].ch, cells[y][x].fg, cells[y][x].bg);
}

static struct textsurf surf;

/* From what the cells hold, not by moving pixels: reading a graphics card's memory is slow (a 1920x1200
 * screen took a second a line on a MacBook, with the interrupts waiting). */
static bool fc_scroll(int top, int bot, int dir)
{
	if (surf.cols > MAXC || surf.rows > MAXR)
		return false;
	int n = bot - top, y = dir > 0 ? top : bot, d = dir > 0 ? 1 : -1;
	for (; n-- > 0; y += d)
		for (int x = 0; x < surf.cols; x++)
			if (memcmp(&cells[y][x], &cells[y + d][x], sizeof cells[0][0])) {
				cells[y][x] = cells[y + d][x];
				draw_cell(x, y, cells[y][x].ch, cells[y][x].fg, cells[y][x].bg);
			}
	return true;    /* the emulator redraws the freed line */
}

static ULONG regs[256];

void fb_rgb_regs(bool set, WORD index, WORD count, ULONG *rgb)
{
	for (; count > 0 && index >= 0 && index < 256; count--, index++, rgb++) {
		if (!set) {
			*rgb = regs[index];
			continue;
		}
		regs[index] = *rgb & 0xFFFFFF;
		if (fb.bpp == 8)
			arch_fb_setpal(index, (UBYTE)(*rgb >> 16), (UBYTE)(*rgb >> 8), (UBYTE)*rgb);
	}
}

const struct textsurf *fbcon_init(void)
{
	for (int i = 0; i < 16; i++) {
		ULONG v = (ULONG)st_palette[i][0] << 16 | (ULONG)st_palette[i][1] << 8 | st_palette[i][2];
		fb_rgb_regs(true, (WORD)i, 1, &v);
	}
	surf.cols = fb.width / CELL_W;
	surf.rows = fb.height / CELL_H;
	surf.draw = fc_draw;
	surf.cursor = fc_cursor;
	surf.scroll = fc_scroll;
	return &surf;
}

/* "fb=WxHxD" on the boot command line. */
static int num(const char **s)
{
	int v = 0;
	while (**s >= '0' && **s <= '9')
		v = v * 10 + (*(*s)++ - '0');
	return v;
}

bool fb_parse_mode(int *w, int *h, int *bpp)
{
	*w = 640, *h = 480, *bpp = 8;
	for (const char *c = arch_cmdline(); *c; c++) {
		if ((c == arch_cmdline() || c[-1] == ' ') && c[0] == 'f' && c[1] == 'b' && c[2] == '=') {
			const char *s = c + 3;
			int W = num(&s);
			if (*s++ != 'x')
				return false;
			int H = num(&s);
			int D = 8;
			if (*s == 'x') {
				s++;
				D = num(&s);
			}
			if (W < 320 || H < 200 || (D != 8 && D != 16 && D != 32))
				return false;
			*w = W, *h = H, *bpp = D;
			return true;
		}
	}
	return true;
}
