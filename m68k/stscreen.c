/*
 * The 68k runner's ST screen (B7 stage 4): for programs that write the
 * screen's memory themselves and expect an ST's bit planes there.
 *
 * Such a program gets 32000 bytes of planar memory as its screen, in low
 * (320x200, 16 colours), medium (640x200, 4) or high (640x400, mono)
 * resolution. 50 times a second, from pump() (hooks.c), what changed is drawn
 * on the real screen, as 640x400 in its middle.
 *
 * Colours are per scan line. The palette registers are followed through a
 * frame: the VBL's hooks first, then Timer B, which programs let count
 * lines to change colours further down.
 *
 * A program comes here by asking for a resolution (Setscreen) or by its name
 * in ST68K.INF, next to it or in C:\, one a line: NEO1_0.PRG low
 * (256 there: it wants a graphics card with 256 colours; under XGEM it gets the
 * screen in 640x480 like that)
 *
 * An AES dialog is drawn on the real screen, over the picture, which waits.
 *
 * In high resolution the picture has the real screen's pixels and is at its
 * top left, so the AES and the native VDI draw where the program expects it.
 * What they changed goes into the bit planes after each call (st_take), as
 * on an ST, where there is only one screen: menus, windows, dialogs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mint/ssystem.h>
#include <mt_gem.h>
#include "../include/tos/vm86.h"
#include "run68k.h"

int st_rez = -1;                        /* 0 low, 1 medium, 2 high; -1: no ST screen */
int st_w, st_h, st_planes;
u32 st_phys;                            /* what is shown */

static u32 mem;                         /* our screen: 32 KB, as an ST sets aside, 32000 bytes shown */
static int ras_line;                    /* where the beam is, for palette writes */
static int in_frame;
int st_timerb_set;                      /* Timer B's data register was written */
static u16 pal[400][16];                /* the colours of each line */
static u16 oldpal[400][16];
static u8 old[32000];
static int stale = 1;                   /* draw all of it */
static int paused;

static u8 *fb;                          /* the real screen */
static int fbw, fbh, fbpitch, ox, oy;
static int lent;                        /* XGEM's screen, lent to us: the AES draws elsewhere */

static u16 reg(int i)
{
	return (u16)(iop[0x240 + 2 * i] << 8 | iop[0x241 + 2 * i]);
}

/* ---- Spectrum 512 --------------------------------------------------------------- */

/* Its pictures have 48 colours a line. The program waits for the beam by the
 * video counter and then, in step with it, writes the whole palette three
 * times a line, 199 lines from the second on. Which of the three a pixel
 * gets follows from that timing and is part of the file format. So nothing
 * here counts cycles: after a read of the counter the writes are taken in
 * their order. The first line's first palette is there already: it is the
 * last thing the program writes in the frame before. */
#define SPEC_MIN 20                     /* fewer lines than this are something else */
static u16 spec_now[200][48], spec[200][48], oldspec[200][48];
static int spec_n[16];                  /* how often each register was written */
static int spec_lines, spec_age = 100;

static void spec_end(void)              /* the last run of writes is over: was it a picture? */
{
	int lines = spec_n[15] / 3;
	if (lines >= SPEC_MIN) {
		memcpy(spec, spec_now, sizeof spec);
		spec_lines = lines;
		spec_age = 0;
	}
	memset(spec_n, 0, sizeof spec_n);
}

/* $FF8205, 7 and 9: at the top of the frame they stand still for a few
 * reads, as in the border above the picture, then move on with each. a 0: the
 * frame begins. */
u32 st_counter(u32 a)
{
	static u32 beam, waited;
	if (!a) {
		beam = waited = 0;
		return 0;
	}
	if (a == 0x209) {
		if (st_rez == 0 && spec_n[0])
			spec_end();
		/* the first value is an offset into a row of NOPs, to get in step */
		if (++waited > 3)
			beam += beam ? 14 : 6;
	}
	u32 v = (u32)iop[0x201] << 16 | (u32)iop[0x203] << 8;
	v += beam;
	return (a == 0x205 ? v >> 16 : a == 0x207 ? v >> 8 : v) & 0xFF;
}

static void spec_write(int r, u16 v)
{
	int n = ++spec_n[r];                    /* 0 is the one that was there */
	if (n < 3 * 199)
		spec_now[1 + n / 3][16 * (n % 3) + r] = v;
	else if (n == 3 * 199)
		spec_now[1][r] = v;
}

/* The colour of pixel x with the value c on a Spectrum line. */
static int spec_index(int x, int c)
{
	int x1 = 10 * c + (c & 1 ? -5 : 1);
	return x < x1 ? c : x < x1 + 160 ? c + 16 : c + 32;
}

/* ---- colours on the real screen ------------------------------------------------ */

static u32 slot[4096];                  /* ST colour to pixel, plus 1 */
static int nslots, nsaved;
static short savecol[256][4];         /* pen, r, g, b */
static u16 slotcol[256];
static int frames, recycled;
static int wanting;                     /* some colours are only near */

static void colour_vdi(int op, int nint, short *in, short *out)
{
	static short c[12], p[4], o[8];
	memset(c, 0, sizeof c);
	c[0] = (short)op;
	c[3] = (short)nint;
	c[6] = 1;
	vdi_native(c, in, p, out ? out : o, p);
}

/* 0-15 of one gun: the STE keeps its lowest bit on top */
static int gun(int v)
{
	return (v & 7) << 1 | (v >> 3 & 1);
}

static u32 pixel(u16 c)
{
	c &= 0xFFF;
	if (slot[c])
		return slot[c] - 1;
	int r = gun(c >> 8), g = gun(c >> 4 & 15), b = gun(c & 15);
	/* plain ST colours have 3 bits: their 7 is full */
	if (!(c & 0x888)) {
		r = r * 15 / 14;
		g = g * 15 / 14;
		b = b * 15 / 14;
	}
	u32 v;
	if (screen_planes == 32)
		v = (u32)(r * 17 << 16 | g * 17 << 8 | b * 17);
	else if (screen_planes == 16)
		v = (u32)((r * 31 / 15) << 11 | (g * 63 / 15) << 5 | b * 31 / 15);
	else if (nslots < 239) {                /* pens 16 to 254 are the pixels 16 to 254 */
		int pen = 16 + nslots;
		short in[4] = { (short)pen, 1 };
		if (nslots == nsaved)                   /* what it was: vq_color */
			colour_vdi(26, 2, in, savecol[nsaved++]);
		in[1] = (short)(r * 1000 / 15);
		in[2] = (short)(g * 1000 / 15);
		in[3] = (short)(b * 1000 / 15);
		colour_vdi(14, 4, in, NULL);                    /* vs_color */
		slotcol[nslots++] = c;
		v = (u32)pen;
	} else {                                /* all taken: the nearest */
		wanting = 1;
		int best = 1 << 30;
		v = 16;
		for (int i = 0; i < nslots; i++) {
			int dr = gun(slotcol[i] >> 8) - r, dg = gun(slotcol[i] >> 4 & 15) - g, db = gun(slotcol[i] & 15) - b;
			int d = dr * dr * 3 + dg * dg * 5 + db * db * 2;
			if (d < best) {
				best = d;
				v = (u32)(16 + i);
			}
		}
	}
	slot[c] = v + 1;
	return v;
}

static void colours_back(void)
{
	for (int i = 0; i < nsaved; i++) {
		savecol[i][0] = (short)(16 + i);
		colour_vdi(14, 4, savecol[i], NULL);
	}
	nslots = nsaved = 0;
	memset(slot, 0, sizeof slot);
}

/* ---- drawing ---------------------------------------------------------------------- */

static void pointer(int show)
{
	short in[1] = { 1 };                    /* one level, back to what it was */
	colour_vdi(show ? 122 : 123, show, in, NULL);
}

void st_pointer(int show) { pointer(show); }

static int spec_on(int y)
{
	return spec_age < 10 && y >= 1 && y <= spec_lines && y < 200;
}

/* High resolution: the system's own white and black, for what is drawn with XOR. */
static u32 mono(int bit)
{
	int black = bit == (reg(0) & 1);
	return screen_planes == 8 ? (black ? 255 : 0) : black ? 0 : screen_planes == 16 ? 0xFFFF : 0xFFFFFF;
}

/* A line is made in memory: reading one back from the card, to double it, takes a PCI card forever. */
static u8 *small;                       /* the card enlarges: here is what it takes (X_SCALE) */

static void draw_line(int y)
{
	static u32 line[640], spread[256];      /* spread: a byte's bits, one in each four */
	int sw = st_rez == 0 ? 2 : 1, sh = st_rez == 2 ? 1 : 2, bpp = screen_planes / 8;
	int bpl = st_rez == 2 ? 80 : 160;
	const u8 *s = (const u8 *)host(st_phys) + y * bpl;
	u8 *d = (u8 *)line, *row = fb + (oy + y * sh) * fbpitch + ox * bpp;
	u32 px[48];
	int sp = spec_on(y);

	for (int i = 0; i < 48 && sp; i++)
		px[i] = pixel(spec[y][i]);
	for (int i = 0; i < 1 << st_planes && !sp; i++)
		px[i] = st_rez == 2 ? mono(i) : pixel(pal[y][i]);
	if (st_rez == 0 && bpp == 2 && !sp) {   /* low resolution, 16 bits: what games need fast */
		u32 *q = line;
		u16 *h = (u16 *)(small + y * 640);      /* or here */
		if (!spread[1])
			for (int i = 0; i < 256; i++)
				for (int b = 0; b < 8; b++)
					spread[i] |= (u32)(i >> b & 1) << 4 * b;
		for (int i = 0; i < 16; i++)
			px[i] = (px[i] & 0xFFFF) * 0x10001;
		for (int x = 0; x < 320; x += 16, s += 8)
			for (int k = 0; k < 2; k++) {
				u32 v = spread[s[k]] | spread[s[k + 2]] << 1 | spread[s[k + 4]] << 2 | spread[s[k + 6]] << 3;
				if (small)
					for (int b = 28; b >= 0; b -= 4)
						*h++ = (u16)px[v >> b & 15];
				else
					for (int b = 28; b >= 0; b -= 4)
						*q++ = px[v >> b & 15];
			}
		if (small)
			return;
	} else for (int x = 0; x < st_w; x += 16, s += 2 * st_planes)
		for (int b = 7, k = 0; k < 16; k++, b--) {
			const u8 *t = s + (k >> 3);
			int v = 0;
			if (b < 0)
				b = 7;
			for (int p = 0; p < st_planes; p++)
				v |= (t[2 * p] >> b & 1) << p;
			if (sp)
				v = spec_index(x + k, v);
			for (int i = 0; i < sw; i++, d += bpp) {
				if (bpp == 1)
					*d = (u8)px[v];
				else if (bpp == 2)
					*(u16 *)d = (u16)px[v];
				else
					*(u32 *)d = px[v];
			}
		}
	memcpy(row, line, (size_t)(640 * bpp));
	if (sh == 2)
		memcpy(row + fbpitch, line, (size_t)(640 * bpp));
}

static int scale_no;

static void show(void)
{
	static int was;
	int is = st_rez == 0 && spec_age < 10, redrawn = 0, all = stale;

	/* 256 colours: when they have run out and the picture has changed since,
	 * those of the picture before make room */
	if (wanting == 2 && frames - recycled > 25) {
		recycled = frames;
		wanting = nslots = 0;
		memset(slot, 0, sizeof slot);
		stale = 1;
	}
	if (is != was)
		stale = 1;
	was = is;
	int bpl = st_rez == 2 ? 80 : 160, hidden = 0;

	if (paused)
		return;
	u32 at = untag(st_phys);                /* half of a new address, for a moment: that is no memory */
	if (ar_lo && !(at >= ar_lo && at + 32768 <= ar_hi) && at + 32768 > low_size && at - mem > 32768)
		return;
	if (stale)                              /* the border */
		for (int y = 0; y < fbh; y++) {
			if (!hidden++)
				pointer(0);
			for (int i = 0; i < fbw; i++) {
				if (y >= oy && y < oy + 400 && i == ox)
					i += 640;       /* the picture itself */
				if (i < fbw) {
					u32 v = st_rez == 2 ? (screen_planes == 8 ? 255 : 0) : pixel(0);
					u8 *d = fb + y * fbpitch + i * (screen_planes / 8);
					memcpy(d, &v, (size_t)(screen_planes / 8));
				}
			}
		}
	int lo = 200, hi = -1;
	small = st_rez == 0 && !is && screen_planes == 16 && !scale_no ? (u8 *)__x86_trap14((long)X_SCALE, 0L) : NULL;
	for (int y = 0; y < st_h; y++) {
		const u8 *s = (const u8 *)host(st_phys) + y * bpl;
		if (!stale && !memcmp(s, old + y * bpl, (size_t)bpl) &&
		    (is && spec_on(y) ? !memcmp(spec[y], oldspec[y], sizeof spec[y])
		                      : !memcmp(pal[y], oldpal[y], sizeof pal[y])))
			continue;
		if (!hidden++)
			pointer(0);
		draw_line(y);
		if (y < lo)
			lo = y;
		hi = y;
		redrawn++;
		memcpy(old + y * bpl, s, (size_t)bpl);
		memcpy(oldpal[y], pal[y], sizeof pal[y]);
		if (is && y < 200)
			memcpy(oldspec[y], spec[y], sizeof spec[y]);
	}
	if (small && hi >= 0 && !__x86_trap14((long)X_SCALE, 1L, (long)(fb + oy * fbpitch + ox * 2), (long)fbpitch, (long)lo,
	                                      (long)(hi - lo + 1))) {
		scale_no = 1;                   /* it doesn't: ourselves, from now on */
		small = NULL;
		for (int y = lo; y <= hi; y++)
			draw_line(y);
	}
	if (hidden)
		pointer(1);
	if (wanting && !all && redrawn > 40)
		wanting = 2;
	stale = 0;
}

/* ---- one screen for the AES and the program (high resolution) --------------------- */

static u8 light[256];                   /* 8 bpp: how light each pixel value is */

static void learn_light(void)
{
	static const u8 low[16] = { 0, 255, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13 };
	for (int i = 0; i < 256; i++) {
		short in[2] = { (short)i, 1 }, out[8] = { 0 };
		colour_vdi(26, 2, in, out);
		light[i < 16 ? low[i] : i == 255 ? 15 : i] =
			(u8)((out[1] * 30L + out[2] * 59L + out[3] * 11L) * 255 / 100000);
	}
}

static u32 fb_get(const u8 *d)
{
	return screen_planes == 8 ? *d : screen_planes == 16 ? *(const u16 *)d : *(const u32 *)d & 0xFFFFFF;
}

/* a pixel of the real screen as a mono screen has it: the middle ones are a grey pattern */
static int dark(u32 v, int x, int y)
{
	int l;
	if (screen_planes == 8)
		l = light[v];
	else if (screen_planes == 16)
		l = (int)((v >> 11) * 8 * 30 + (v >> 5 & 63) * 4 * 59 + (v & 31) * 8 * 11) / 100;
	else
		l = (int)((v >> 16) * 30 + (v >> 8 & 255) * 59 + (v & 255) * 11) / 100;
	return l < 90 ? 1 : l < 150 ? (x ^ y) & 1 : 0;
}

int st_shared(void)
{
	return st_rez == 2 && !ox && !oy && lent != 1;
}

/* Before the AES or the VDI draws: what the program has drawn is to be
 * there. On an ST they draw on the logical screen, which need not be the one
 * shown (Calamus builds its toolbox out of sight): with page that one is on
 * the real screen for the length of the call. */
static u32 shown;                       /* the page to go back to, or 0 */

void st_give(int page)
{
	u32 log = rl(0x44E);
	if (!st_shared() || paused)
		return;
	if (page && log != st_phys) {
		shown = st_phys;
		st_phys = log;
	}
	show();
}

/* After it: what is different on the real screen goes into the planes, and
 * is shown as they have it. quick: the pointer stays, and what is near it
 * is left for the next time. */
void st_take(int quick)
{
	int bpp = screen_planes / 8, white = (reg(0) & 1) == 0, mx = -100, my = -100;
	u32 p[2] = { mono(0), mono(1) };
	static u8 want[640 * 4];

	if (!st_shared() || paused || stale)
		return;
	if (quick) {
		static short c[12], pt[4], out[8];
		c[0] = 124;                     /* vq_mouse */
		c[6] = 1;
		vdi_native(c, pt, pt, out, pt);
		mx = pt[0];
		my = pt[1];
	} else
		pointer(0);
	for (int y = 0; y < 400; y++) {
		u8 *o = old + y * 80, *d = fb + y * fbpitch;
		for (int x = 0; x < 640; x++) {
			u32 v = p[o[x >> 3] >> (7 - (x & 7)) & 1];
			if (bpp == 1)
				want[x] = (u8)v;
			else if (bpp == 2)
				((u16 *)want)[x] = (u16)v;
			else
				((u32 *)want)[x] = v;
		}
		if (!memcmp(want, d, (size_t)(640 * bpp)))
			continue;
		u8 *s = (u8 *)host(st_phys) + y * 80;
		for (int x = 0; x < 640; x++) {
			u32 v = fb_get(d + x * bpp);
			if (v == fb_get(want + x * bpp))
				continue;
			if (quick && abs(x - mx) < 18 && abs(y - my) < 18)
				continue;
			int bit = dark(v, x, y) ? !white : white;
			u8 m = (u8)(0x80 >> (x & 7));
			s[x >> 3] = (u8)(bit ? s[x >> 3] | m : s[x >> 3] & ~m);
			o[x >> 3] = (u8)(bit ? o[x >> 3] | m : o[x >> 3] & ~m);
			if (bpp == 1)
				d[x] = (u8)p[bit];
			else if (bpp == 2)
				((u16 *)d)[x] = (u16)p[bit];
			else
				((u32 *)d)[x] = p[bit];
		}
	}
	if (!quick)
		pointer(1);
	if (shown) {
		st_phys = shown;
		shown = 0;
		show();
	}
}

/* ---- the beam ------------------------------------------------------------------------ */

static void lines_to(int y)             /* these lines have the colours of now */
{
	for (; ras_line < y && ras_line < st_h; ras_line++)
		for (int i = 0; i < 16; i++)
			pal[ras_line][i] = reg(i);
}

/* A program that waits for the next line reads Timer B's counter. */
u32 st_timerb_read(void)
{
	if (in_frame && (iop[0x7A1B] & 15) == 8) {      /* stopped, it stands still */
		lines_to(ras_line + 1);
		if (iop[0x7A21])
			iop[0x7A21]--;
		else
			iop[0x7A21] = 255;
	}
	return iop[0x7A21];
}

/* One frame, after the VBL's hooks: down the screen with Timer B, and show it. */
void st_frame(int irqs)
{
	if (st_rez < 0)
		return;
	frames++;
	spec_age++;
	if (spec_n[15] >= 3 * 199)
		spec_end();
	in_frame = 1;
	ras_line = 0;
	for (int n = 0; irqs && n < 400 && ras_line < st_h; n++) {
		int count = iop[0x7A21] ? iop[0x7A21] : 256;
		if ((iop[0x7A1B] & 15) != 8 || !timerb_live())
			break;
		if (ras_line + count >= st_h)
			break;
		u8 data = iop[0x7A21];
		lines_to(ras_line + count);
		st_timerb_set = 0;
		interrupt(72, 6);
		if (!st_timerb_set)             /* it counts the same again */
			iop[0x7A21] = data;
	}
	lines_to(st_h);
	in_frame = 0;
	show();
}

/* ---- the calls ------------------------------------------------------------------------- */

static void video_regs(void)
{
	iop[0x201] = (u8)(st_phys >> 16);
	iop[0x203] = (u8)(st_phys >> 8);
	iop[0x20D] = (u8)st_phys;
	iop[0x260] = (u8)st_rez;
}

static void set_rez(int rez)
{
	st_rez = rez;
	st_w = rez ? 640 : 320;
	st_h = rez == 2 ? 400 : 200;
	st_planes = rez == 0 ? 4 : rez == 1 ? 2 : 1;
	ox = rez == 2 ? 0 : (fbw - 640) / 2;    /* high: see st_take */
	oy = rez == 2 ? 0 : (fbh - 400) / 2;
	stale = 1;
	wb(0x44C, rez);                         /* sshiftmd */
}

/* TOS's own colours */
static const u16 deflt[16] = { 0x777, 0x700, 0x070, 0x770, 0x007, 0x707, 0x077, 0x555,
                               0x333, 0x733, 0x373, 0x773, 0x337, 0x737, 0x377, 0x000 };

/* ---- a screen of its own in XGEM ------------------------------------------------- */

/* XGEM's XG_RAWSCREEN (its include/xgem.h) */
static struct { long size; void *base; long bpl; short w, h, planes, alone, handle, ws; } raw;
char st_name[16] = "ST";               /* the program's name, for the workspace */
int st_own;                             /* the VDI's handle of that screen; 0: we have none */

/* A program that wants an ST's screen gets a workspace, to be switched to and
 * pulled down like any other, and moves there. Not if it has windows or a menu
 * where it is: then it is lent the whole screen, as DOS programs are. */
static int own_screen(void)
{
	short in[4] = { 0 }, out[8];
	short mode = 0x2000;                    /* XREZ_PC: the one XGEM began with */

	if ((__x86_trap14((long)X_SCRLEND, 0L, 0L) & 3) != 1)
		return 0;
	aes_native(10, 0, 1, 0, in, out, 0);
	for (short i = 0; i < 40; i++) {        /* 640 x 400, if the card has it */
		char nm[64];
		in[0] = i;
		aes_xgem(192, 1, 4, in, out, nm, NULL);
		if (out[0] < 0)
			break;
		if (out[1] == 640 && out[2] == 400)
			mode = out[0];
	}
	in[0] = mode;
	in[1] = in[2] = in[3] = 0;
	aes_xgem(181, 4, 1, in, out, NULL, NULL);
	short ws = out[0];
	if (ws <= 0)
		return 0;
	raw.size = sizeof raw;
	in[0] = 2;
	in[1] = ws;
	aes_xgem(195, 2, 1, in, out, &raw, NULL);
	if (out[0]) {
		in[0] = 1;
		aes_xgem(195, 1, 1, in, out, &raw, NULL);
	}
	if (!out[0] || raw.ws != ws || raw.planes != 16 || raw.w < 640 || raw.h < 400) {
		in[0] = ws;                     /* goes when nobody is on it */
		aes_xgem(182, 1, 1, in, out, NULL, NULL);
		return 0;
	}
	(void)__x86_trap14((long)X_SCRLEND, 7L, 0L);
	st_own = raw.handle;
	for (int y = 0; y < raw.h; y++)
		memset((u8 *)raw.base + y * raw.bpl, 0xFF, (size_t)raw.w * 2);
	in[0] = ws;
	aes_xgem(189, 1, 1, in, out, st_name, NULL);
	aes_xgem(183, 1, 1, in, out, NULL, NULL);
	return 1;
}

int vdi_opened;                         /* the program has a workstation of XGEM's VDI */

int st_enter(int rez)
{
	if (rez == 3) {
		if (card_enter())
			learn_planes(1);
		return 0;
	}
	if (rez < 0 || rez > 2)
		return 0;
	if (st_rez < 0) {
		static short work[64], c[12], in[4], p[32];
		if (!st_own)
			(void)own_screen();
		c[0] = 102;                     /* vq_extnd: the real screen's size */
		c[3] = 1;
		c[6] = 1;
		vdi_native(c, in, p, work, p);
		fbw = work[0] + 1;
		fbh = work[1] + 1;
		learn_planes(1);
		if (fbw < 640 || fbh < 400 || screen_planes < 8)
			return 0;
		fb = (u8 *)Physbase();
		fbpitch = fbw * screen_planes / 8;
		if (st_own) {
			fb = raw.base;
			fbw = raw.w;
			fbh = raw.h;
			fbpitch = (int)raw.bpl;
			screen_planes = raw.planes;
		} else if (__x86_trap14((long)X_SCRLEND, 0L, 0L) & 1) {
			/* XGEM has the screen: all of it for us, as the card has it
			 * (a workspace may be of another size) */
			long scr[5];
			if (!__x86_trap14((long)X_SCRLEND, 1L, (long)!vdi_opened))
				return 0;
			if (__x86_trap14((long)X_VMSCREEN, (long)scr)) {
				fb = (u8 *)scr[0];
				fbw = (int)scr[1];
				fbh = (int)scr[2];
				fbpitch = (int)scr[3];
				screen_planes = (int)scr[4];
			}
			lent = vdi_opened ? 1 : 2;      /* 2: the VDI draws on it, as on the old desktop */
			for (int y = 0; y < fbh; y++)
				memset(fb + y * fbpitch, 0xFF, (size_t)(fbw * screen_planes / 8));
			pointer(1);
		}
		low_grow();
		if (!mem) {
			mem = (u32)g_malloc_top(32768L + 256 + 65536);       /* games write past its end, which on an ST is nothing */
			if ((long)mem <= 0) {
				mem = 0;
				return 0;
			}
			mem = (mem + 255) & ~255u;
		}
		memset((void *)mem, 0, 32768);
		st_phys = mem;
		if (ar_lo) {                    /* RAM ends with it */
			wl(0x42E, mem + 32768);
			wl(0x436, mem);
		}
		wl(0x44E, mem);
		for (int i = 0; i < 16; i++) {
			iop[0x240 + 2 * i] = (u8)(deflt[i] >> 8);
			iop[0x241 + 2 * i] = (u8)deflt[i];
		}
		if (rez == 1)                   /* medium's four */
			iop[0x246] = iop[0x247] = 0;
		cookie_set(0x5F4D4348, 0);      /* _MCH: an ST */
		cookie_set(0x5F56444F, 0);      /* _VDO */
	}
	int first = st_rez < 0;
	set_rez(rez);
	video_regs();
	if (rez == 2 && first && lent != 1) {       /* the desktop is on the screen, as on an ST */
		if (screen_planes == 8)
			learn_light();
		memset(old, 0, sizeof old);
		for (int y = 0; y < 400; y++)
			for (int i = 0; i < 16; i++)
				oldpal[y][i] = pal[y][i] = reg(i);
		stale = 0;
		st_take(0);
	}
	return 1;
}

void st_leave(void)
{
	if (st_rez < 0)
		return;
	st_rez = -1;
	keys_drop();
	colours_back();
	if (st_own)                             /* the workspace goes with us */
		return;
	if (lent) {
		lent = 0;
		(void)__x86_trap14((long)X_SCRLEND, 2L, 0L);
		return;
	}
	/* the whole screen is to be redrawn: the program has done its appl_exit */
	short none[1] = { 0 }, out[8], all[9] = { 3, 0, 0, 0, 0, 0, 0, (short)fbw, (short)fbh };
	aes_native(10, 0, 1, 0, none, out, 0);
	aes_native(51, 9, 1, 0, all, out, 0);
	aes_native(19, 0, 1, 0, none, out, 0);
}

/* Setscreen(log, phys, rez) */
void st_setscreen(u32 log, u32 phys, int rez)
{
	if (rez >= 0 && rez <= 2 && (st_rez < 0 || rez != st_rez) && !st_enter(rez))
		return;
	if (st_rez < 0)
		return;
	if (log != 0xFFFFFFFFu)
		wl(0x44E, log);
	if (phys != 0xFFFFFFFFu)
		st_phys = phys;                 /* (show sees what is different there: games flip pages) */
	video_regs();
}

/* A shifter register was written. */
void st_poke(u32 a)
{
	if (st_rez < 0)
		return;
	if (a >= 0x240 && a < 0x260) {
		if (st_rez == 0 && (a & 1))
			spec_write((int)(a - 0x241) / 2, reg((int)(a - 0x241) / 2));
	} else if (a == 0x201 || a == 0x203 || a == 0x20D) {
		/* 24 bits; the rest as the program's memory has it */
		st_phys = (st_phys & 0xFF000000u) | (u32)iop[0x201] << 16 | (u32)iop[0x203] << 8 | (a == 0x20D ? iop[0x20D] : 0);
	} else if (a == 0x260 && (iop[0x260] & 3) != st_rez && (iop[0x260] & 3) < 3)
		set_rez(iop[0x260] & 3);
}

u32 st_setcolor(int i, int v)
{
	u16 was = reg(i & 15);
	if (v >= 0) {
		iop[0x240 + 2 * (i & 15)] = (u8)(v >> 8 & 15);
		iop[0x241 + 2 * (i & 15)] = (u8)v;
	}
	return was;
}

/* The AES draws on the real screen for a while. */
void st_pause(int on)
{
	if (st_rez < 0)
		return;
	paused += on == 1 ? 1 : -1;
	if (!paused && on != 2)                 /* 2: st_take comes and sees what it has left */
		stale = 1;
}

/* Real coordinates to the ST's */
void st_mouse(int *x, int *y)
{
	if (st_rez < 0)
		return;
	int vx = *x - ox, vy = *y - oy;
	vx = vx < 0 ? 0 : vx > 639 ? 639 : vx;
	vy = vy < 0 ? 0 : vy > 399 ? 399 : vy;
	*x = st_rez == 0 ? vx / 2 : vx;
	*y = st_rez == 2 ? vy : vy / 2;
}

/* The other way, for the AES: v is an x (axis 0) or a y (1), or a width or
 * height with pos 0. */
int st_scale(int v, int axis, int pos)
{
	if (st_rez < 0)
		return v;
	if (axis ? st_rez != 2 : st_rez == 0)
		v *= 2;
	return pos ? v + (axis ? oy : ox) : v;
}
int st_unscale(int v, int axis, int pos)
{
	if (st_rez < 0)
		return v;
	if (pos)
		v -= axis ? oy : ox;
	return (axis ? st_rez != 2 : st_rez == 0) ? v >> 1 : v;
}

/* ---- ST68K.INF ------------------------------------------------------------------------------ */

static int lookup(const char *file, const char *name)
{
	static char b[2048];
	int fh = (int)Fopen(file, 0), rez = -1;
	if (fh < 0)
		return -1;
	long n = Fread(fh, (long)sizeof b - 1, b);
	(void)Fclose(fh);
	b[n > 0 ? n : 0] = 0;
	for (char *l = strtok(b, "\r\n"); l; l = strtok(NULL, "\r\n")) {
		char pn[32], r[16];
		if (sscanf(l, "%31s %15s", pn, r) != 2 || (strcmp(pn, "*") && strcasecmp(pn, name)))          /* "*": all in this folder */
			continue;
		rez = !strcasecmp(r, "low") ? 0 : !strcasecmp(r, "medium") ? 1 : !strcasecmp(r, "high") ? 2 : !strcmp(r, "256") ? 3 : -1;
	}
	return rez;
}

/* The resolution this program is to have, or -1. */
int st_wanted(const char *path)
{
	char dir[160];
	const char *name = strrchr(path, '\\');
	name = name ? name + 1 : strchr(path, ':') ? strchr(path, ':') + 1 : path;
	int rez = -1;
	if ((size_t)(name - path) < sizeof dir - 12) {
		memcpy(dir, path, (size_t)(name - path));
		strcpy(dir + (name - path), "ST68K.INF");
		rez = lookup(dir, name);
	}
	return rez >= 0 ? rez : lookup("C:\\ST68K.INF", name);
}
