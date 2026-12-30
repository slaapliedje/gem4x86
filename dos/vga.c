/*
 * A VGA in software, for a PC without a card the runner may use (gem4pi's Pi):
 * the card's 256 KB in four planes, its registers, its BIOS's graphics modes, and
 * a picture of it on TOS's screen.
 *
 * Who runs the program routes its memory: with vga_planar set, A0000-AFFFF go
 * through vga_rd and vga_wr (the planes, the latches, the write modes); without,
 * that is plain memory (chained mode 13h, kept there because most games use it).
 * When chain-4 is turned off or on, the pixels go between the two, as a program
 * doing Mode X tricks expects. The ports come here through port_in and port_out.
 * CGA's modes 4, 5 and 6 are plain memory at B8000 throughout.
 *
 * Only a processor that can do the routing sets soft_vga; without it nothing here
 * runs.
 *
 * Copyright (C) 2026 the gem4x86 authors. GPL-2.0-or-later.
 */
#include <string.h>
#include <osbind.h>
#include "rundos.h"
#include "vga.h"

int soft_vga;
int vga_planar;
u32 (*vga_clock)(void);

static u8 plane[4][65536];
static u8 latch[4];
static u8 seq[5], seq_i, gfx[9], gfx_i, crtc[25], crtc_i, att[21], att_i, att_ff, misc;
static u8 dac[256][3], dac_w, dac_r, dac_n, dac_read, pel = 0xFF;
static int on, mode, dac_changed, fresh;

enum { CH256, PL256, PL16, CGA4, CGA2 };

static int kind(void)
{
	if (mode == 4 || mode == 5)
		return CGA4;
	if (mode == 6)
		return CGA2;
	if (gfx[5] & 0x40)
		return seq[4] & 8 ? CH256 : PL256;
	return PL16;
}

int vga_on(void) { return on; }

/* ---- the memory: the planes, through the graphics controller -------------------------------------------- */

static void chain(int was, int now)     /* chain-4 changes: plain memory and planes swap the pixels */
{
	u8 *a = mem + 0xA0000;
	if (was && !now)
		for (u32 o = 0; o < 65536; o++)
			plane[o & 3][o & 0xFFFC] = a[o];       /* as a card keeps them: at o & ~3 of plane o & 3 */
	else if (!was && now)
		for (u32 o = 0; o < 65536; o++)
			a[o] = plane[o & 3][o & 0xFFFC];
	vga_planar = on && !now && kind() != CGA4 && kind() != CGA2;
}

u32 vga_rd(u32 off)
{
	off &= 0xFFFF;
	for (int p = 0; p < 4; p++)
		latch[p] = plane[p][off];
	if (!(gfx[5] & 8))
		return latch[gfx[4] & 3];
	u32 v = 0xFF;                           /* read mode 1: which pixels have the colour compared */
	for (int p = 0; p < 4; p++)
		if (gfx[7] >> p & 1)
			v &= ~(latch[p] ^ (gfx[2] >> p & 1 ? 0xFFu : 0u));
	return v & 0xFF;
}

static u8 alu(u32 x, int p)
{
	switch (gfx[3] >> 3 & 3) {
	case 1: x &= latch[p]; break;
	case 2: x |= latch[p]; break;
	case 3: x ^= latch[p]; break;
	}
	return (u8)x;
}

void vga_wr(u32 off, u32 v)
{
	u32 r = gfx[3] & 7, bm = gfx[8];
	off &= 0xFFFF;
	v &= 0xFF;
	if (r)
		v = (v >> r | v << (8 - r)) & 0xFF;
	for (int p = 0; p < 4; p++) {
		u32 x, m = bm;
		if (!(seq[2] >> p & 1))
			continue;
		switch (gfx[5] & 3) {
		case 0: x = alu(gfx[1] >> p & 1 ? (gfx[0] >> p & 1 ? 0xFFu : 0u) : v, p); break;
		case 1: plane[p][off] = latch[p]; continue;
		case 2: x = alu(v >> p & 1 ? 0xFFu : 0u, p); break;
		default: m &= v; x = alu(gfx[0] >> p & 1 ? 0xFFu : 0u, p); break;
		}
		plane[p][off] = (u8)((x & m) | (latch[p] & ~m));
	}
}

/* ---- the ports ------------------------------------------------------------------------------------------ */

static u32 clock_hz(void)               /* microseconds without a clock of the processor's: each read one */
{
	static u32 last, n;
	u32 t = hz200();
	if (t != last) {
		last = t;
		n = 0;
	}
	return t * 5000u + (n < 4999 ? n++ : n);
}

static u32 lines_shown(void) { return (crtc[0x12] | (crtc[7] & 2u) << 7 | (crtc[7] & 0x40u) << 3) + 1; }

/* 3DAh: retrace for two lines (64 us) of each frame, display-enable off between the lines and below the picture */
static u32 status(void)
{
	u32 t = vga_clock ? vga_clock() : clock_hz();
	int tall = lines_shown() > 400;
	u32 frame = tall ? 16683 : 14268, total = tall ? 525 : 449, shown = tall ? 480 : 400;
	u32 at = t % frame, line = at * total / frame, part = at * total % frame, v = 0;
	if (line >= shown || part * 5 >= frame * 4)
		v |= 1;
	if (line >= shown + 10 && line < shown + 12)
		v |= 8;
	return v;
}

int vga_in(u32 p, u32 *v)
{
	switch (p) {
	case 0x3C0: *v = att_i; return 1;
	case 0x3C1: *v = att_i < 21 ? att[att_i] : 0; return 1;
	case 0x3C2: *v = 0x10; return 1;        /* the monitor is there */
	case 0x3C4: *v = seq_i; return 1;
	case 0x3C5: *v = seq_i < 5 ? seq[seq_i] : 0; return 1;
	case 0x3C6: *v = pel; return 1;
	case 0x3C7: *v = dac_read ? 3 : 0; return 1;
	case 0x3C8: *v = dac_w; return 1;
	case 0x3C9:
		*v = dac[dac_r][dac_n];
		if (++dac_n == 3) {
			dac_n = 0;
			dac_r++;
		}
		return 1;
	case 0x3CA: *v = 0; return 1;
	case 0x3CC: *v = misc; return 1;
	case 0x3CE: *v = gfx_i; return 1;
	case 0x3CF: *v = gfx_i < 9 ? gfx[gfx_i] : 0; return 1;
	case 0x3D4: *v = crtc_i; return 1;
	case 0x3D5: *v = crtc_i < 25 ? crtc[crtc_i] : 0; return 1;
	case 0x3DA: att_ff = 0; *v = status(); return 1;
	}
	return 0;
}

int vga_out(u32 p, u32 v)
{
	v &= 0xFF;
	switch (p) {
	case 0x3C0:
		if (!att_ff)
			att_i = (u8)(v & 0x1F);
		else if (att_i < 21)
			att[att_i] = (u8)v;
		att_ff ^= 1;
		return 1;
	case 0x3C2: misc = (u8)v; return 1;
	case 0x3C4: seq_i = (u8)v; return 1;
	case 0x3C5:
		if (seq_i < 5) {
			int was = seq[4] & 8;
			seq[seq_i] = (u8)v;
			if (seq_i == 4)
				chain(was, seq[4] & 8);
		}
		return 1;
	case 0x3C6: pel = (u8)v; dac_changed = 1; return 1;
	case 0x3C7: dac_r = (u8)v; dac_n = 0; dac_read = 1; return 1;
	case 0x3C8: dac_w = (u8)v; dac_n = 0; dac_read = 0; return 1;
	case 0x3C9:
		dac[dac_w][dac_n] = (u8)(v & 63);
		if (++dac_n == 3) {
			dac_n = 0;
			dac_w++;
		}
		dac_changed = 1;
		return 1;
	case 0x3CE: gfx_i = (u8)v; return 1;
	case 0x3CF:
		if (gfx_i < 9)
			gfx[gfx_i] = (u8)v;
		if (gfx_i == 5)
			chain(seq[4] & 8, seq[4] & 8);
		return 1;
	case 0x3D4: crtc_i = (u8)v; return 1;
	case 0x3D5:
		if (crtc_i < 25 && !(crtc_i < 8 && (crtc[0x11] & 0x80) && crtc_i != 7))
			crtc[crtc_i] = (u8)v;
		return 1;
	case 0x3DA: case 0x3CA: return 1;
	}
	return 0;
}

/* ---- the BIOS's modes ----------------------------------------------------------------------------------- */

struct vmode {
	u8 mode, seq[5], gfx[9], crtc[25];
	u8 cols, rows, ch;                      /* the BIOS's text grid in it */
	u8 colours;                             /* attribute registers: 0 the 16 of 350 and 480 lines, 1 of 200, 2 CGA */
};

static const struct vmode modes[] = {
	{ 0x13, { 3, 1, 0xF, 0, 0xE }, { 0, 0, 0, 0, 0, 0x40, 5, 0xF, 0xFF },
	  { 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0, 0x41, 0, 0, 0, 0, 0, 0,
	    0x9C, 0x8E, 0x8F, 0x28, 0x40, 0x96, 0xB9, 0xA3, 0xFF }, 40, 25, 8, 3 },
	{ 0x12, { 3, 1, 0xF, 0, 6 }, { 0, 0, 0, 0, 0, 0, 5, 0xF, 0xFF },
	  { 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0x0B, 0x3E, 0, 0x40, 0, 0, 0, 0, 0, 0,
	    0xEA, 0x8C, 0xDF, 0x28, 0, 0xE7, 0x04, 0xE3, 0xFF }, 80, 30, 16, 0 },
	{ 0x11, { 3, 1, 0xF, 0, 6 }, { 0, 0, 0, 0, 0, 0, 5, 0xF, 0xFF },
	  { 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0x0B, 0x3E, 0, 0x40, 0, 0, 0, 0, 0, 0,
	    0xEA, 0x8C, 0xDF, 0x28, 0, 0xE7, 0x04, 0xC3, 0xFF }, 80, 30, 16, 4 },
	{ 0x10, { 3, 1, 0xF, 0, 6 }, { 0, 0, 0, 0, 0, 0, 5, 0xF, 0xFF },
	  { 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0, 0x40, 0, 0, 0, 0, 0, 0,
	    0x83, 0x85, 0x5D, 0x28, 0x0F, 0x63, 0xBA, 0xE3, 0xFF }, 80, 25, 14, 0 },
	{ 0x0E, { 3, 1, 0xF, 0, 6 }, { 0, 0, 0, 0, 0, 0, 5, 0xF, 0xFF },
	  { 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0, 0xC0, 0, 0, 0, 0, 0, 0,
	    0x9C, 0x8E, 0x8F, 0x28, 0, 0x96, 0xB9, 0xE3, 0xFF }, 80, 25, 8, 1 },
	{ 0x0D, { 3, 9, 0xF, 0, 6 }, { 0, 0, 0, 0, 0, 0, 5, 0xF, 0xFF },
	  { 0x2D, 0x27, 0x28, 0x90, 0x2B, 0x80, 0xBF, 0x1F, 0, 0xC0, 0, 0, 0, 0, 0, 0,
	    0x9C, 0x8E, 0x8F, 0x14, 0, 0x96, 0xB9, 0xE3, 0xFF }, 40, 25, 8, 1 },
	{ 0x04, { 3, 9, 3, 0, 2 }, { 0, 0, 0, 0, 0, 0x30, 0xF, 0, 0xFF },
	  { 0x2D, 0x27, 0x28, 0x90, 0x2B, 0x80, 0xBF, 0x1F, 0, 0xC1, 0, 0, 0, 0, 0, 0,
	    0x9C, 0x8E, 0x8F, 0x14, 0, 0x96, 0xB9, 0xA2, 0xFF }, 40, 25, 8, 2 },
	{ 0x05, { 3, 9, 3, 0, 2 }, { 0, 0, 0, 0, 0, 0x30, 0xF, 0, 0xFF },
	  { 0x2D, 0x27, 0x28, 0x90, 0x2B, 0x80, 0xBF, 0x1F, 0, 0xC1, 0, 0, 0, 0, 0, 0,
	    0x9C, 0x8E, 0x8F, 0x14, 0, 0x96, 0xB9, 0xA2, 0xFF }, 40, 25, 8, 2 },
	{ 0x06, { 3, 1, 1, 0, 6 }, { 0, 0, 0, 0, 0, 0, 0xD, 0, 0xFF },
	  { 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0, 0xC1, 0, 0, 0, 0, 0, 0,
	    0x9C, 0x8E, 0x8F, 0x28, 0, 0x96, 0xB9, 0xC2, 0xFF }, 80, 25, 8, 2 },
};

static void dac_set(int i, u32 r, u32 g, u32 b) { dac[i][0] = (u8)r; dac[i][1] = (u8)g; dac[i][2] = (u8)b; }

static void cga_dac(int i, int c)       /* the 16 colours of CGA, in 6 bits */
{
	u32 hi = c & 8 ? 0x15 : 0;
	if (c == 6)
		dac_set(i, 0x2A, 0x15, 0);
	else
		dac_set(i, (c & 4 ? 0x2A : 0) + hi, (c & 2 ? 0x2A : 0) + hi, (c & 1 ? 0x2A : 0) + hi);
}

static void default_dac(int sixteen)    /* what the BIOS loads: EGA's 64 colours, or the 256 of mode 13h */
{
	static const u8 grey[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };
	static const u8 lv[9][5] = { { 0, 16, 31, 47, 63 }, { 31, 39, 47, 55, 63 }, { 45, 49, 54, 58, 63 },
	                             { 0, 7, 14, 21, 28 }, { 14, 17, 21, 24, 28 }, { 20, 22, 24, 26, 28 },
	                             { 0, 4, 8, 12, 16 }, { 8, 10, 12, 14, 16 }, { 11, 12, 13, 15, 16 } };
	/* the ring of 24 hues: each colour's level (0 lowest .. 4 highest) */
	static const u8 ring[24][3] = { { 0, 0, 4 }, { 1, 0, 4 }, { 2, 0, 4 }, { 3, 0, 4 }, { 4, 0, 4 }, { 4, 0, 3 },
	                                { 4, 0, 2 }, { 4, 0, 1 }, { 4, 0, 0 }, { 4, 1, 0 }, { 4, 2, 0 }, { 4, 3, 0 },
	                                { 4, 4, 0 }, { 3, 4, 0 }, { 2, 4, 0 }, { 1, 4, 0 }, { 0, 4, 0 }, { 0, 4, 1 },
	                                { 0, 4, 2 }, { 0, 4, 3 }, { 0, 4, 4 }, { 0, 3, 4 }, { 0, 2, 4 }, { 0, 1, 4 } };
	memset(dac, 0, sizeof dac);
	if (sixteen == 1) {                     /* EGA: rgbRGB */
		for (int i = 0; i < 64; i++)
			dac_set(i, (i >> 2 & 1) * 0x2Au + (i >> 5 & 1) * 0x15u, (i >> 1 & 1) * 0x2Au + (i >> 4 & 1) * 0x15u,
			        (i & 1) * 0x2Au + (i >> 3 & 1) * 0x15u);
		return;
	}
	if (sixteen == 2) {                     /* 200 lines: CGA's colours, bit 4 the bright ones */
		for (int i = 0; i < 64; i++)
			cga_dac(i, (i & 7) | (i & 0x10 ? 8 : 0));
		return;
	}
	for (int i = 0; i < 16; i++)
		cga_dac(i, i);
	for (int i = 0; i < 16; i++)
		dac_set(16 + i, grey[i], grey[i], grey[i]);
	for (int g = 0; g < 9; g++)
		for (int h = 0; h < 24; h++)
			dac_set(32 + 24 * g + h, lv[g][ring[h][0]], lv[g][ring[h][1]], lv[g][ring[h][2]]);
}

static void set_regs(const struct vmode *v)
{
	static const u8 ega[16] = { 0, 1, 2, 3, 4, 5, 0x14, 7, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F };
	memcpy(seq, v->seq, sizeof seq);
	memcpy(gfx, v->gfx, sizeof gfx);
	memcpy(crtc, v->crtc, sizeof crtc);
	memset(att, 0, sizeof att);
	for (int i = 0; i < 16; i++)
		att[i] = v->colours == 3 ? (u8)i : v->colours == 0 ? ega[i] : v->colours == 4 ? (i ? 0x3F : 0)
		       : (u8)((i & 7) | (i & 8 ? 0x10 : 0));
	if (v->colours == 2)                    /* the BIOS's mode 4: palette 1, bright; mode 6: white */
		memcpy(att, v->mode == 6 ? (const u8[4]){ 0, 0x17, 0, 0 } : (const u8[4]){ 0, 0x13, 0x15, 0x17 }, 4);
	att[0x10] = v->colours == 3 ? 0x41 : v->colours == 2 ? 0x01 : 0x01;
	att[0x12] = 0x0F;
	misc = v->crtc[0x12] == 0xDF ? 0xE3 : v->crtc[0x12] == 0x5D ? 0xA3 : 0x63;
	default_dac(v->colours == 3 ? 0 : v->colours == 0 || v->colours == 4 ? 1 : 2);
	pel = 0xFF;
	dac_w = dac_r = dac_n = dac_read = 0;
	att_ff = 0;
	mode = v->mode;
	chain(seq[4] & 8, seq[4] & 8);          /* only the routing: the planes are cleared by the caller */
}

static int set_mode(u32 m)
{
	int keep = (int)(m & 0x80);
	const struct vmode *v = 0;
	m &= 0x7F;
	for (u32 i = 0; i < sizeof modes / sizeof *modes; i++)
		if (modes[i].mode == m)
			v = &modes[i];
	if (!v) {
		if (on)
			vga_off();
		return 0;                       /* text modes, and those not done here: the runner's */
	}
	go_full();
	mouse_mode((int)m);
	on = 1;
	set_regs(v);
	if (!keep) {
		memset(plane, 0, sizeof plane);
		memset(mem + 0xA0000, 0, 0x10000);
		memset(mem + 0xB8000, 0, 0x8000);
	}
	M8(0x449) = (u8)m;
	M16(0x44A) = v->cols;
	M16(0x44C) = m == 0x13 ? 0xFA00 : m >= 0x0D ? (u16)(v->cols * v->rows * v->ch / 8 * 8) : 0x4000;
	M16(0x44E) = 0;
	memset(mem + 0x450, 0, 16);
	M8(0x462) = 0;
	M8(0x484) = (u8)(v->rows - 1);
	M16(0x485) = v->ch;
	M8(0x466) = m == 4 || m == 5 ? 0x30 : 0x3F;     /* CGA's colour register */
	fresh = dac_changed = 1;
	return 1;
}

void vga_off(void)
{
	if (!on)
		return;
	on = 0;
	vga_planar = 0;
	mode = 3;
	fresh = 1;
}

/* ---- pixels, for the BIOS ------------------------------------------------------------------------------- */

static int width(void) { return (crtc[1] + 1) * (kind() == CH256 || kind() == PL256 ? 4 : 8); }

static int height(void)
{
	int h = (int)lines_shown() / ((crtc[9] & 0x1F) + 1);
	return crtc[9] & 0x80 ? h / 2 : h;
}

static u32 line_step(void) { return crtc[0x13] * 2u; }
static u32 start(void) { return (u32)crtc[0x0C] << 8 | crtc[0x0D]; }
/* the CRTC's address counter to a plane's: shifted in doubleword mode (mode 13h's) and word mode */
static int shift(void) { return crtc[0x14] & 0x40 ? 2 : crtc[0x17] & 0x40 ? 0 : 1; }
static u32 pl256(int x, int y) { return ((start() + (u32)y * line_step() + (u32)x / 4) << shift()) & 0xFFFF; }

static u32 pget(int x, int y)
{
	u32 o;
	switch (kind()) {
	case CH256: return mem[0xA0000 + ((4 * (start() + (u32)y * line_step()) + (u32)x) & 0xFFFF)];
	case PL256: return plane[x & 3][pl256(x, y)];
	case CGA4: return mem[0xB8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + x / 4] >> (6 - 2 * (x & 3)) & 3;
	case CGA2: return mem[0xB8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + x / 8] >> (7 - (x & 7)) & 1;
	}
	o = (start() + (u32)y * line_step() + (u32)x / 8) & 0xFFFF;
	u32 c = 0;
	for (int p = 0; p < 4; p++)
		c |= (u32)(plane[p][o] >> (7 - (x & 7)) & 1) << p;
	return c;
}

static void pset(int x, int y, u32 c)
{
	if (x < 0 || y < 0 || x >= width() || y >= height())
		return;
	int xor = c & 0x80 && kind() != CH256 && kind() != PL256;
	switch (kind()) {
	case CH256: mem[0xA0000 + ((4 * (start() + (u32)y * line_step()) + (u32)x) & 0xFFFF)] = (u8)c; return;
	case PL256: plane[x & 3][pl256(x, y)] = (u8)c; return;
	case CGA4: case CGA2: {
		int two = kind() == CGA4, sh = two ? 6 - 2 * (x & 3) : 7 - (x & 7);
		u8 *a = mem + 0xB8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + (two ? x / 4 : x / 8);
		u32 m = (two ? 3u : 1u) << sh, v = (c & (two ? 3u : 1u)) << sh;
		*a = (u8)(xor ? *a ^ v : (*a & ~m) | v);
		return;
	}
	}
	u32 o = (start() + (u32)y * line_step() + (u32)x / 8) & 0xFFFF;
	u8 bit = (u8)(0x80 >> (x & 7));
	for (int p = 0; p < 4; p++) {
		u8 *a = &plane[p][o];
		if (xor)
			*a = (u8)(c >> p & 1 ? *a ^ bit : *a);
		else
			*a = (u8)(c >> p & 1 ? *a | bit : *a & ~bit);
	}
}

static void glyph(int col, int row, u32 ch, u32 colour, u32 back, int opaque)
{
	int h = M16(0x485);
	const u8 *f = fonts + (h == 8 ? 0 : h == 14 ? 2048 : 5632) + (ch & 0xFF) * (u32)h;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < 8; x++)
			if (f[y] >> (7 - x) & 1)
				pset(8 * col + x, h * row + y, colour);
			else if (opaque)
				pset(8 * col + x, h * row + y, back);
}

/* lines of characters a..b, columns x0..x1: up by n (0: cleared), with colour c where they leave */
static void scroll_up(int n, u32 c, int x0, int y0, int x1, int y1)
{
	int h = M16(0x485);
	for (int y = y0 * h; y < (y1 + 1) * h; y++)
		for (int x = x0 * 8; x < (x1 + 1) * 8; x++)
			pset(x, y, n && y + n * h < (y1 + 1) * h ? pget(x, y + n * h) : c);
}

static void tele(u32 c, u32 colour)
{
	u32 pos = 0x450 + 2u * M8(0x462);
	int x = M8(pos), y = M8(pos + 1), cols = M16(0x44A), rows = M8(0x484) + 1;
	switch (c) {
	case 7: (void)Bconout(2, 7); return;
	case 8: if (x) x--; break;
	case 10: y++; break;
	case 13: x = 0; break;
	default:
		glyph(x, y, c, colour, 0, kind() == CH256 || kind() == PL256);
		if (++x >= cols) {
			x = 0;
			y++;
		}
	}
	if (y >= rows) {
		y = rows - 1;
		scroll_up(1, 0, 0, 0, cols - 1, rows - 1);
	}
	M8(pos) = (u8)x;
	M8(pos + 1) = (u8)y;
}

/* INT 10h while a mode of ours is set, and when one is asked for: 0, the runner's own does it */
int vga_video(void)
{
	u32 pos = 0x450 + 2u * M8(0x462);
	if (AH == 0)
		return set_mode(AL);
	if (!on)
		return 0;
	switch (AH) {
	case 0x05: break;                       /* one page */
	case 0x06: case 0x07:
		if (AH == 7 && AL)
			break;                  /* down: not done */
		scroll_up((int)AL, BH, (int)CL, (int)CH, (int)DL, (int)DH);
		break;
	case 0x08: SETAX(0); break;
	case 0x09: case 0x0A: {
		int x = M8(pos), y = M8(pos + 1);
		for (u32 i = 0; i < CX && x + (int)i < M16(0x44A); i++)
			glyph(x + (int)i, y, AL, BL, 0, kind() == CH256 || kind() == PL256);
		break;
	}
	case 0x0B:                              /* CGA's palette */
		if (BH == 0) {
			att[0] = (u8)(BL & 15 ? (BL & 7) | (BL & 8 ? 0x10 : 0) : 0);
			M8(0x466) = (u8)((M8(0x466) & 0xE0) | (BL & 0x1F));
		} else if (mode == 4 || mode == 5) {
			u32 b = BL & 1 ? 0x13 : 0x12;   /* cyan, magenta, white; or green, red, brown */
			for (int i = 1; i < 4; i++)
				att[i] = (u8)(b + 2 * (u32)(i - 1));
			M8(0x466) = (u8)((M8(0x466) & 0xDF) | (BL & 1) << 5);
		}
		break;
	case 0x0C: pset((int)CX, (int)DX, AL); break;
	case 0x0D: SETAL(pget((int)CX, (int)DX)); break;
	case 0x0E: tele(AL, BL); break;
	case 0x10:
		switch (AL) {
		case 0x00: if (BL < 16) att[BL] = (u8)BH; break;
		case 0x01: att[0x11] = (u8)BH; break;
		case 0x02: memcpy(att, PTR(cpu.es, DX), 16); att[0x11] = *PTR(cpu.es, DX + 16); break;
		case 0x03: att[0x10] = (u8)((att[0x10] & ~8) | (BL & 1) << 3); break;
		case 0x07: SETH(cpu.ebx, BL < 21 ? att[BL] : 0); break;
		case 0x08: SETH(cpu.ebx, att[0x11]); break;
		case 0x09: memcpy(PTR(cpu.es, DX), att, 16); *PTR(cpu.es, DX + 16) = att[0x11]; break;
		case 0x10: dac_set(BL, DH & 63, CH & 63, CL & 63); dac_changed = 1; break;
		case 0x12:
			for (u32 i = 0; i < CX && BX + i < 256; i++) {
				const u8 *s = PTR(cpu.es, DX + 3 * i);
				dac_set((int)(BX + i), s[0] & 63u, s[1] & 63u, s[2] & 63u);
			}
			dac_changed = 1;
			break;
		case 0x13: break;
		case 0x15: SETH(cpu.edx, dac[BL][0]); SETH(cpu.ecx, dac[BL][1]); SETL(cpu.ecx, dac[BL][2]); break;
		case 0x17:
			for (u32 i = 0; i < CX && BX + i < 256; i++)
				memcpy(PTR(cpu.es, DX + 3 * i), dac[BX + i], 3);
			break;
		case 0x18: pel = (u8)BL; dac_changed = 1; break;
		case 0x19: SETL(cpu.ebx, pel); break;
		case 0x1A: SET16(cpu.ebx, 0); break;
		case 0x1B:
			for (u32 i = 0; i < CX && BX + i < 256; i++) {
				u8 *d = dac[BX + i];
				u32 g = (30u * d[0] + 59u * d[1] + 11u * d[2] + 50) / 100;
				d[0] = d[1] = d[2] = (u8)g;
			}
			dac_changed = 1;
			break;
		}
		break;
	case 0x13: {
		u32 save = M16(pos), attr = BL, a = LIN(cpu.es, BP);
		M16(pos) = (u16)DX;
		for (u32 i = 0; i < CX; i++) {
			u8 c = M8(a++);
			if (AL & 2)
				attr = M8(a++);
			tele(c, attr);
		}
		if (!(AL & 1))
			M16(pos) = (u16)save;
		break;
	}
	default:
		return 0;                       /* the cursor, the mode, fonts, what card it is: as in text */
	}
	return 1;
}

/* ---- the picture ---------------------------------------------------------------------------------------- */

static u32 colour_of(u32 i, int bpp)
{
	const u8 *d = dac[i & pel];
	u32 r = (u32)d[0] << 2 | d[0] >> 4, g = (u32)d[1] << 2 | d[1] >> 4, b = (u32)d[2] << 2 | d[2] >> 4;
	return bpp == 32 ? r << 16 | g << 8 | b : bpp == 16 ? (r >> 3) << 11 | (g >> 2) << 5 | b >> 3 : i & pel;
}

static u32 index_of(u32 c)              /* a pixel's colour number: through the attribute controller */
{
	switch (kind()) {
	case CH256: case PL256: return c;
	case CGA2: case CGA4: break;
	default: c &= att[0x12] & 15;
	}
	u32 a = att[c & 15];
	return att[0x10] & 0x80 ? (a & 0x0F) | (att[0x14] & 0x0Fu) << 4 : (a & 0x3F) | (att[0x14] & 0x0Cu) << 4;
}

/* scr: TOS's screen, as screen.c has it: address, width, height, bytes a line, bits a pixel */
void vga_draw(const int *scr)
{
	static u32 lut[256];
	static int last_w, last_h;
	int w = width(), h = height(), bpp = scr[4];
	if (!on || w <= 0 || h <= 0)
		return;
	int k = scr[1] / w < scr[2] / h ? scr[1] / w : scr[2] / h, kx, ky;
	if (k < 1)
		k = 1;
	kx = ky = k;
	if (kx == 1 && h <= 240 && scr[2] >= 2 * h)
		ky = 2;                         /* 640 by 200: lines doubled */
	if (w > scr[1]) w = scr[1];
	if (w > 1024) w = 1024;
	if (h * ky > scr[2]) h = scr[2] / ky;
	int left = (scr[1] - w * kx) / 2, top = (scr[2] - h * ky) / 2;
	if (fresh || w != last_w || h != last_h) {
		for (int y = 0; y < scr[2]; y++)
			memset((u8 *)scr[0] + y * scr[3], 0, (size_t)(scr[1] * bpp / 8));
		fresh = 0;
		last_w = w;
		last_h = h;
	}
	if (bpp == 8 && dac_changed) {
		static long pal[256];
		for (int i = 0; i < 256; i++)
			pal[i] = (long)colour_of((u32)i, 32);
		(void)__x86_trap14(93L, 0L, 256L, (long)pal);
	}
	dac_changed = 0;
	for (u32 i = 0; i < 256; i++)
		lut[i] = bpp == 8 ? i : colour_of(i, bpp);
	int knd = kind();
	u32 in16[16];
	for (u32 i = 0; i < 16; i++)
		in16[i] = lut[index_of(i)];

	int mx = -1, my = 0;
	int shown = mouse_shown(&mx, &my);
	if (shown) {
		int half = mode == 0x13 || mode == 0x0D || mode == 4 || mode == 5;
		mx = (half ? mx / 2 : mx) - mouse_hx;
		my -= mouse_hy;
	}
	static u32 row[1024];
	for (int y = 0; y < h; y++) {
		u32 base = start() + (u32)y * line_step();
		switch (knd) {
		case CH256: {
			const u8 *s = mem + 0xA0000;
			for (int x = 0; x < w; x++)
				row[x] = lut[s[(4 * base + (u32)x) & 0xFFFF]];
			break;
		}
		case PL256: {
			int sh = shift();
			for (int x = 0; x < w; x++)
				row[x] = lut[plane[x & 3][((base + (u32)x / 4) << sh) & 0xFFFF]];
			break;
		}
		case PL16:
			for (int x = 0; x < w; x += 8) {
				u32 o = (base + (u32)x / 8) & 0xFFFF;
				u32 p0 = plane[0][o], p1 = plane[1][o], p2 = plane[2][o], p3 = plane[3][o];
				for (int b = 0; b < 8 && x + b < w; b++) {
					int s = 7 - b;
					row[x + b] = in16[(p0 >> s & 1) | (p1 >> s & 1) << 1 | (p2 >> s & 1) << 2 | (p3 >> s & 1) << 3];
				}
			}
			break;
		default:
			for (int x = 0; x < w; x++)
				row[x] = in16[pget(x, y)];
		}
		if (shown && y >= my && y < my + 16)
			for (int i = 0; i < 16; i++) {
				int x = mx + i;
				if (x < 0 || x >= w)
					continue;
				int and = mouse_shape[y - my] >> (15 - i) & 1, xor = mouse_shape[16 + y - my] >> (15 - i) & 1;
				if (!and)
					row[x] = xor ? lut[index_of(15)] : lut[index_of(0)];
				else if (xor)
					row[x] = ~row[x] & (bpp == 32 ? 0xFFFFFFu : bpp == 16 ? 0xFFFFu : 0xFFu);
			}
		for (int r = 0; r < ky; r++) {
			u8 *d = (u8 *)scr[0] + (top + y * ky + r) * scr[3] + left * bpp / 8;
			if (bpp == 32)
				for (int x = 0; x < w; x++)
					for (int i = 0; i < kx; i++)
						*(u32 *)(void *)(d + 4 * (x * kx + i)) = row[x];
			else if (bpp == 16)
				for (int x = 0; x < w; x++)
					for (int i = 0; i < kx; i++)
						*(u16 *)(void *)(d + 2 * (x * kx + i)) = (u16)row[x];
			else
				for (int x = 0; x < w; x++)
					for (int i = 0; i < kx; i++)
						d[x * kx + i] = (u8)row[x];
		}
	}
}
