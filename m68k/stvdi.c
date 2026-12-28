/*
 * The VDI on the runner's ST screen (stscreen.c): the native VDI knows
 * nothing of it, so what draws or copies is done here, with the Line-A
 * calls' code. Attributes are followed as they are set; there is one set of
 * them, not one a workstation. Calls not here go to the native VDI: the
 * mouse, input, inquiries.
 *
 * Lines, polygons, bars, rectangles, text in the system fonts, raster copies.
 * Not here: markers, arcs and ellipses, wide lines, text effects, other fonts.
 * In high resolution the native VDI draws those (gem.c, st_shared).
 */
#include <stdlib.h>
#include <string.h>
#include "run68k.h"

#define LA (SYSADDR(linea[LA_NEG]))
static void set(int off, int v) { ww(LA + (u32)off, (u32)v); }

static struct {
	int lcol, ltype, ludef, fcol, fint, fstyle, tcol, big, valign, halign, mode, clip, c[4];
	int width, effects, rot, font, size;    /* size: not one of the system font's */
} at = { .lcol = 1, .ltype = 1, .ludef = 0xFFFF, .fcol = 1, .fint = 0, .fstyle = 1, .tcol = 1, .mode = 1 };

/* a pen's bits in the planes */
static int planes_of(int pen)
{
	static const u8 low[16] = { 0, 15, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13 };
	if (st_rez == 0)
		return low[pen & 15];
	return st_rez == 1 ? (pen & 3 ? (pen & 3) == 1 ? 3 : (pen & 3) - 1 : 0) : pen != 0;
}

static void colour(int pen)
{
	int v = planes_of(pen);
	for (int i = 0; i < 4; i++)
		set(24 + 2 * i, v >> i & 1);
}

static u16 pat[16];                     /* the fill pattern, big-endian */
static void fill_setup(void)
{
	static const u16 grey[8][4] = {
		{ 0x0000, 0x4444, 0x0000, 0x1111 }, { 0x0000, 0x5555, 0x0000, 0x5555 }, { 0x8888, 0x5555, 0x2222, 0x5555 },
		{ 0xAAAA, 0x5555, 0xAAAA, 0x5555 }, { 0xAAAA, 0xDDDD, 0xAAAA, 0x7777 }, { 0xAAAA, 0xFFFF, 0xAAAA, 0xFFFF },
		{ 0xEEEE, 0xFFFF, 0xBBBB, 0xFFFF }, { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF } };
	for (int i = 0; i < 16; i++) {
		u16 v = 0xFFFF;
		if (at.fint == 0)
			v = 0;
		else if (at.fint == 2)
			v = grey[(at.fstyle - 1) & 7][i & 3];
		else if (at.fint == 3)          /* a hatch */
			v = (u16)((at.fstyle & 1 ? 0x0101 : 0x1111) << (i & 7));
		pat[i] = __builtin_bswap16(v);
	}
	colour(at.fcol);
	set(36, at.mode - 1);
	wl(LA + 46, (u32)pat);
	set(50, 15);
	set(52, 0);
}

static void clip_setup(void)
{
	set(54, 1);
	for (int i = 0; i < 4; i++)
		set(56 + 2 * i, at.clip ? at.c[i] : i < 2 ? 0 : i == 2 ? st_w - 1 : st_h - 1);
}

static void op(int n, int x1, int y1, int x2, int y2)
{
	set(38, x1);
	set(40, y1);
	set(42, x2);
	set(44, y2);
	(void)line_a(n);
}

static void bar(int x1, int y1, int x2, int y2)
{
	int t;
	if (x2 < x1) t = x1, x1 = x2, x2 = t;
	if (y2 < y1) t = y1, y1 = y2, y2 = t;
	op(5, x1, y1, x2, y2);
}

/* The VDI's smul_div: rounded, halves away from zero. */
static int muldiv(int a, int b, int c)
{
	int p = a * b, q = abs(p) / abs(c), r = abs(p) % abs(c);
	if (2 * r >= abs(c))
		q++;
	return (p < 0) != (c < 0) ? -q : q;
}

/* TOS cuts a line's ends to the clip rectangle first, then draws what is
 * left of it (the same steps as EmuTOS's clip_line). */
static int outside(int x, int y, const int *r)
{
	return (x < r[0] ? 1 : x > r[2] ? 2 : 0) | (y < r[1] ? 4 : y > r[3] ? 8 : 0);
}
static void segment(int x1, int y1, int x2, int y2)
{
	int all[4] = { 0, 0, st_w - 1, st_h - 1 };
	const int *r = at.clip ? at.c : all;
	int a, b;
	while (((a = outside(x1, y1, r)) | (b = outside(x2, y2, r))) != 0) {
		if (a & b)
			return;
		int f = a ? a : b, *x = a ? &x1 : &x2, *y = a ? &y1 : &y2, dx = x2 - x1, dy = y2 - y1;
		int nx, ny;
		if (f & 3) {
			nx = f & 1 ? r[0] : r[2];
			ny = y1 + muldiv(dy, nx - x1, dx);
		} else {
			ny = f & 4 ? r[1] : r[3];
			nx = x1 + muldiv(dx, ny - y1, dy);
		}
		*x = nx;
		*y = ny;
	}
	op(3, x1, y1, x2, y2);
}

static void polyline(const short *p, int n, int close)
{
	static const u16 types[7] = { 0xFFFF, 0xFFF0, 0xE0E0, 0xFF18, 0xFF00, 0xF191, 0xFFFF };
	set(32, 0);
	set(36, at.mode - 1);
	set(34, close ? 0xFFFF : at.ltype == 7 ? at.ludef : types[(at.ltype - 1) % 7]);
	for (int i = 0; i + 1 < n + close; i++)
		segment(p[2 * i], p[2 * i + 1], p[2 * ((i + 1) % n)], p[2 * ((i + 1) % n) + 1]);
}

static void polygon(const short *p, int n)
{
	int lo = 32767, hi = -32768;
	if (n > 127)
		n = 127;
	if (n < 2)
		return;
	u32 g = SYSADDR(laarr[2]);
	for (int i = 0; i <= n; i++) {
		int k = i % n;
		ww(g + 4 * (u32)i, p[2 * k]);
		ww(g + 4 * (u32)i + 2, p[2 * k + 1]);
		if (p[2 * k + 1] < lo) lo = p[2 * k + 1];
		if (p[2 * k + 1] > hi) hi = p[2 * k + 1];
	}
	wl(LA + 12, g);
	wl(LA + 4, SYSADDR(laarr[0]));
	ww(SYSADDR(laarr[0]) + 2, n);
	if (lo < 0) lo = 0;
	if (hi >= st_h) hi = st_h - 1;
	for (int y = lo; y <= hi; y++)
		op(6, 0, y, 0, 0);
	if (at.mode != 3) {                     /* the rows and columns it ends with */
		colour(at.fint ? at.fcol : 0);
		polyline(p, n, 1);
	}
}

static void text(int x, int y, const short *s, int n)
{
	u32 f = SYSADDR(font[at.big ? 2 : 1]);
	int top = (short)rw(f + 40), h = (short)rw(f + 82);
	if (at.halign)
		x -= at.halign == 1 ? n * 4 : n * 8;
	/* 0 baseline, 1 half, 2 ascent, 3 bottom, 4 descent, 5 top */
	y -= at.valign == 5 || at.valign == 2 ? 0 : at.valign == 1 ? top / 2 : at.valign == 0 ? top : h - 1;
	set(36, at.mode - 1);
	set(70, 1);
	set(74, 0);
	set(76, x);
	set(78, y);
	set(82, h);
	wl(LA + 84, rl(f + 76));
	set(88, (int)rw(f + 80));
	set(90, 0);
	set(102, 0);
	set(104, 0);
	set(106, planes_of(at.tcol));
	for (int i = 0; i < n; i++) {
		int c = s[i] & 0xFF;
		set(72, c * 8);
		set(80, 8);
		(void)line_a(8);
	}
}

/* ---- rasters ----------------------------------------------------------------------- */

static void row_get(u32 m, int x, int y, int w, u8 *b)
{
	u32 a = rl(m);
	int n = (short)rw(m + 12), wd = (short)rw(m + 8);
	if (!a) {
		a = rl(0x44E);
		n = st_planes;
		wd = st_w / 16;
	}
	planes_get(a + (u32)(y * wd * 2 * n), x, w, 2 * n, 2, n, b);
}
static void row_put(u32 m, int x, int y, int w, const u8 *b)
{
	u32 a = rl(m);
	int n = (short)rw(m + 12), wd = (short)rw(m + 8);
	if (!a) {
		a = rl(0x44E);
		n = st_planes;
		wd = st_w / 16;
	}
	planes_put(a + (u32)(y * wd * 2 * n), x, w, 2 * n, 2, n, b);
}

static void copy(int trans, u32 sm, u32 dm, const short *p, const short *in)
{
	int sx = p[0] < p[2] ? p[0] : p[2], sy = p[1] < p[3] ? p[1] : p[3];
	int dx = p[4] < p[6] ? p[4] : p[6], dy = p[5] < p[7] ? p[5] : p[7];
	int w = abs(p[2] - p[0]) + 1, h = abs(p[3] - p[1]) + 1;
	int x0 = 0, y0 = 0, xm = st_w - 1, ym = st_h - 1;
	if (rl(dm)) {
		xm = (short)rw(dm + 8) * 16 - 1;
		ym = 32767;                     /* the form's height does not count, as on an ST */
	} else if (at.clip)
		x0 = at.c[0], y0 = at.c[1], xm = at.c[2], ym = at.c[3];
	if (dx < x0) sx += x0 - dx, w -= x0 - dx, dx = x0;
	if (dy < y0) sy += y0 - dy, h -= y0 - dy, dy = y0;
	if (dx + w - 1 > xm) w = xm - dx + 1;
	if (dy + h - 1 > ym) h = ym - dy + 1;
	if (w <= 0 || h <= 0 || sx < 0 || sy < 0)
		return;
	u8 *s = malloc((size_t)(w * h)), *d = malloc((size_t)w);
	int fg = trans ? planes_of(in[1]) : 0, bg = trans ? planes_of(in[2]) : 0, mode = in[0];
	if (s && d) {
		for (int y = 0; y < h; y++)     /* all of it first: they may overlap */
			row_get(sm, sx, sy + y, w, s + y * w);
		for (int y = 0; y < h; y++) {
			row_get(dm, dx, dy + y, w, d);
			for (int x = 0; x < w; x++) {
				int a = s[y * w + x], b = d[x], r;
				if (trans)
					r = mode == 1 ? (a & 1 ? fg : bg) : mode == 2 ? (a & 1 ? fg : b) :
					    mode == 3 ? (a & 1 ? ~b : b) : (a & 1 ? b : bg);
				else
					switch (mode & 15) {
					case 0: r = 0; break;
					case 1: r = a & b; break;
					case 2: r = a & ~b; break;
					case 3: r = a; break;
					case 4: r = ~a & b; break;
					case 5: r = b; break;
					case 6: r = a ^ b; break;
					case 7: r = a | b; break;
					case 8: r = ~(a | b); break;
					case 9: r = ~(a ^ b); break;
					case 10: r = ~b; break;
					case 11: r = a | ~b; break;
					case 12: r = ~a; break;
					case 13: r = ~a | b; break;
					case 14: r = ~(a & b); break;
					default: r = 255;
					}
				d[x] = (u8)r;
			}
			row_put(dm, dx, dy + y, w, d);
		}
	}
	free(s);
	free(d);
}

/* vr_trnfm: planes one after the other, or word by word */
static void transform(u32 sm, u32 dm)
{
	int n = (short)rw(sm + 12), words = (short)rw(sm + 8) * (short)rw(sm + 6), std = rw(sm + 10) != 0;
	u32 s = rl(sm), d = rl(dm);
	if (n <= 0 || words <= 0 || !s || !d)
		return;
	u16 *t = malloc((size_t)(words * n) * 2);
	if (!t)
		return;
	memcpy(t, (void *)s, (size_t)(words * n) * 2);
	for (int p = 0; p < n; p++)
		for (int i = 0; i < words; i++) {
			int one = p * words + i, by = i * n + p;
			((u16 *)d)[std ? by : one] = t[std ? one : by];
		}
	ww(dm + 10, !std);
	free(t);
}

/* ---- the calls ------------------------------------------------------------------------- */

/* A VDI call on the ST screen: 1 if it is done, 0 if the native VDI is to
 * have it too. c: contrl, gc: the program's own. */
int st_vdi(const short *c, const short *in, const short *p, u32 gc)
{
	u8 keep[128];
	int v = in[0], done = 1;

	switch (c[0]) {                         /* attributes */
	case 15: at.ltype = v < 1 || v > 7 ? 1 : v; return 0;
	case 17: at.lcol = v; return 0;
	case 113: at.ludef = (u16)v; return 0;
	case 22: at.tcol = v; return 0;
	case 23: at.fint = v < 0 || v > 4 ? 0 : v; return 0;
	case 24: at.fstyle = v < 1 ? 1 : v; return 0;
	case 25: at.fcol = v; return 0;
	case 32: at.mode = v < 1 || v > 4 ? 1 : v; return 0;
	case 12: at.big = p[1] >= 13; at.size = p[1] != 13 && p[1] != 6; return 0;
	case 107: at.big = v >= 10; at.size = v != 10 && v != 9; return 0;
	case 13: at.rot = v; return 0;
	case 16: at.width = p[0]; return 0;
	case 21: at.font = v; return 0;
	case 106: at.effects = v; return 0;
	case 39: at.halign = in[0]; at.valign = in[1]; return 0;
	case 129:
		at.clip = v != 0;
		for (int i = 0; i < 4 && v; i++)
			at.c[i] = p[i];
		if (at.c[0] > at.c[2]) { int t = at.c[0]; at.c[0] = at.c[2]; at.c[2] = t; }
		if (at.c[1] > at.c[3]) { int t = at.c[1]; at.c[1] = at.c[3]; at.c[3] = t; }
		if (at.c[0] < 0) at.c[0] = 0;
		if (at.c[1] < 0) at.c[1] = 0;
		if (at.c[2] >= st_w) at.c[2] = st_w - 1;
		if (at.c[3] >= st_h) at.c[3] = st_h - 1;
		return 0;
	case 100:
		at.lcol = in[2]; at.tcol = in[6]; at.fint = in[7]; at.fstyle = in[8]; at.fcol = in[9];
		at.ltype = in[1]; at.mode = 1; at.clip = 0; at.halign = at.valign = 0; at.big = st_rez == 2;
		at.width = at.effects = at.rot = at.font = at.size = 0;
		return 0;
	case 3: case 6: case 8: case 9: case 11: case 109: case 110: case 114: case 121:
		break;
	default:
		return 0;
	}
	if (st_shared()) {
		if (c[0] == 8 && (at.effects || at.rot || at.font > 1 || at.size))
			return 0;
		if (c[0] == 6 && at.width > 1)
			return 0;
		if (c[0] == 11 && c[5] != 1)
			return 0;
	}

	linea_ready();
	memcpy(keep, (void *)LA, sizeof keep);  /* the program's Line-A variables */
	clip_setup();
	switch (c[0]) {
	case 3:
		memset((void *)rl(0x44E), 0, 32000);
		break;
	case 6:
		colour(at.lcol);
		polyline(p, c[1], 0);
		break;
	case 8:
		text(p[0], p[1], in, c[3]);
		break;
	case 9:
		fill_setup();
		polygon(p, c[1]);
		break;
	case 11:
		if (c[5] == 1) {
			fill_setup();
			bar(p[0], p[1], p[2], p[3]);
		}
		break;
	case 114:
		fill_setup();
		bar(p[0], p[1], p[2], p[3]);
		break;
	case 109: case 121:
		copy(c[0] == 121, rl(gc + 14), rl(gc + 18), p, in);
		break;
	case 110:
		transform(rl(gc + 14), rl(gc + 18));
		break;
	}
	memcpy((void *)LA, keep, sizeof keep);
	return done;
}
