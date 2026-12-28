/*
 * The 68k runner's Line-A: the ST's drawing primitives, $A000 to $A00F.
 *
 * On the ST these write bit planes. Here the screen has packed pixels, and
 * is reached through a VDI workstation of the runner's own: a block of it is
 * fetched as colour numbers, one byte a pixel, changed and put back. Colour
 * numbers are the ST's hardware values, what its planes hold: on a screen
 * with 256 colours the pixel's value, except that 15 (all of an ST's four
 * planes) and 255 (all eight) trade places, so that black is where an ST
 * program looks for it. In true colour there are the first 16 only.
 *
 * Forms in the program's memory are the ST's: interleaved planes, by the
 * strides the program gives.
 */
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mint/ssystem.h>
#include <mt_gem.h>
#include "run68k.h"

#define LA         SYSADDR(linea[LA_NEG])
#define VAR(off)   ((short)rw(LA + (off)))
#define UVAR(off)  ((u32)rw(LA + (off)))
enum {  /* the variables, by offset */
	VPLANES = 0, VWRAP = 2, CONTRL = 4, INTIN = 8, PTSIN = 12, INTOUT = 16, PTSOUT = 20,
	COLBIT = 24, LSTLIN = 32, LNMASK = 34, WMODE = 36, X1 = 38, Y1 = 40, X2 = 42, Y2 = 44,
	PATPTR = 46, PATMSK = 50, MFILL = 52, CLIP = 54, XMINCL = 56, YMINCL = 58, XMAXCL = 60, YMAXCL = 62,
	DDAINC = 66, SCALDIR = 68, MONO = 70, SOURCEX = 72, SOURCEY = 74, DESTX = 76, DESTY = 78,
	DELX = 80, DELY = 82, FBASE = 84, FWIDTH = 88, STYLE = 90, LITEMASK = 92, SKEWMASK = 94, WEIGHT = 96,
	SCALE = 102, CHUP = 104, TEXTFG = 106, COPYTRAN = 116,
};

int linea_on;                           /* the program has asked for the variables */
static short handle;                    /* our workstation; 0 none yet, -1 none to be had */
static int scrw, scrh;
static u32 deep[16];                    /* true colour: the pixel of each colour number */

/* VDI pen to colour number, of 16 (the ST's MAP_COL) */
static const u8 map_col[16] = { 0, 15, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13 };

static short c[12], ii[128], pi[256], io[128], po[256];

static void vdicall(int op, int npts, int nint)
{
	c[0] = (short)op;
	c[1] = (short)npts;
	c[3] = (short)nint;
	c[6] = handle;
	vdi_native(c, ii, pi, io, po);
}

/* ---- blocks of the screen ---------------------------------------------------- */

static void *devbuf;                    /* pixels as the screen has them */
static u32 devlen;

static int dev_form(MFDB *m, int w, int h)
{
	memset(m, 0, sizeof *m);
	m->fd_w = (short)((w + 15) & ~15);
	m->fd_h = (short)h;
	m->fd_wdwidth = (short)(m->fd_w / 16);
	m->fd_nplanes = (short)screen_planes;
	u32 need = (u32)m->fd_w * (u32)h * (u32)((screen_planes + 7) / 8);
	if (need > devlen) {
		void *p = malloc(need);
		if (!p)
			return 0;
		free(devbuf);
		devbuf = p;
		devlen = need;
	}
	m->fd_addr = devbuf;
	return 1;
}

/* vro_cpyfm, mode 3, between the screen and our buffer */
static void copy(MFDB *from, int sx, int sy, MFDB *to, int dx, int dy, int w, int h)
{
	ii[0] = 3;
	pi[0] = (short)sx; pi[1] = (short)sy; pi[2] = (short)(sx + w - 1); pi[3] = (short)(sy + h - 1);
	pi[4] = (short)dx; pi[5] = (short)dy; pi[6] = (short)(dx + w - 1); pi[7] = (short)(dy + h - 1);
	memcpy(&c[7], &from, 4);
	memcpy(&c[9], &to, 4);
	vdicall(109, 4, 1);
}

static MFDB screen;

static u8 swap15(u8 v)
{
	return v == 15 ? 255 : v == 255 ? 15 : v;
}

static u32 st_row(int y)                /* an ST screen (stscreen.c) is the program's memory */
{
	return rl(0x44E) + (u32)(y * (st_rez == 2 ? 80 : 160));
}

/* The block must be on the screen; b gets w bytes a row. */
static int get(int x, int y, int w, int h, u8 *b)
{
	if (st_rez >= 0) {
		for (int j = 0; j < h; j++)
			planes_get(st_row(y + j), x, w, 2 * st_planes, 2, st_planes, b + j * w);
		return 1;
	}
	MFDB m;
	if (!dev_form(&m, w, h)) {
		memset(b, 0, (size_t)(w * h));
		return 0;
	}
	copy(&screen, x, y, &m, 0, 0, w, h);
	for (int j = 0; j < h; j++) {
		int at = j * m.fd_w;
		for (int i = 0; i < w; i++, at++, b++) {
			if (screen_planes == 8) {
				*b = swap15(((u8 *)devbuf)[at]);
				continue;
			}
			u32 p = screen_planes == 16 ? ((u16 *)devbuf)[at] : ((u32 *)devbuf)[at] & 0xFFFFFF;
			int k = 0;
			while (k < 15 && deep[k] != p)
				k++;
			*b = (u8)k;
		}
	}
	return 1;
}

static void put(int x, int y, int w, int h, const u8 *b)
{
	if (st_rez >= 0) {
		for (int j = 0; j < h; j++)
			planes_put(st_row(y + j), x, w, 2 * st_planes, 2, st_planes, b + j * w);
		return;
	}
	MFDB m;
	if (!dev_form(&m, w, h))
		return;
	for (int j = 0; j < h; j++) {
		int at = j * m.fd_w;
		for (int i = 0; i < w; i++, at++, b++) {
			if (screen_planes == 8)
				((u8 *)devbuf)[at] = swap15(*b);
			else if (screen_planes == 16)
				((u16 *)devbuf)[at] = (u16)deep[*b & 15];
			else
				((u32 *)devbuf)[at] = deep[*b & 15];
		}
	}
	copy(&m, 0, 0, &screen, x, y, w, h);
}

static u8 invert(u8 v)
{
	if (st_rez >= 0)
		return (u8)(v ^ ((1 << st_planes) - 1));
	return screen_planes == 8 ? swap15((u8)~swap15(v)) : (u8)(v ^ 15);
}

/* ---- drawing with a mask ------------------------------------------------------- */

struct box { int x1, y1, x2, y2; };

static struct box limits(int clip)
{
	struct box b = { 0, 0, scrw - 1, scrh - 1 };
	if (clip && VAR(CLIP)) {
		if (VAR(XMINCL) > b.x1) b.x1 = VAR(XMINCL);
		if (VAR(YMINCL) > b.y1) b.y1 = VAR(YMINCL);
		if (VAR(XMAXCL) < b.x2) b.x2 = VAR(XMAXCL);
		if (VAR(YMAXCL) < b.y2) b.y2 = VAR(YMAXCL);
	}
	return b;
}

/* Where src (w bytes a row, 0: no) is set, colour fg, by the writing mode. */
static void paint(int x, int y, int w, int h, const u8 *src, const u8 *colours, int fg, int bg, int mode, int clip)
{
	struct box l = limits(clip);
	int x1 = x > l.x1 ? x : l.x1, y1 = y > l.y1 ? y : l.y1;
	int x2 = x + w - 1 < l.x2 ? x + w - 1 : l.x2, y2 = y + h - 1 < l.y2 ? y + h - 1 : l.y2;
	int n = x2 - x1 + 1, m = y2 - y1 + 1;
	if (n <= 0 || m <= 0)
		return;
	u8 *b = malloc((size_t)(n * m)), *p = b;
	if (!b)
		return;
	if (mode)
		(void)get(x1, y1, n, m, b);
	for (int j = 0; j < m; j++) {
		int at = (y1 - y + j) * w + x1 - x;
		for (int i = 0; i < n; i++, p++, at++) {
			int on = src[at], col = colours ? colours[at] : fg;
			switch (mode) {
			default: *p = (u8)(on ? col : bg); break;
			case 1:  if (on) *p = (u8)col; break;
			case 2:  if (on) *p = invert(*p); break;
			case 3:  if (!on) *p = (u8)col; break;
			}
		}
	}
	put(x1, y1, n, m, b);
	free(b);
}

static int colbits(void)
{
	return (VAR(COLBIT) & 1) | (VAR(COLBIT + 2) & 1) << 1 | (VAR(COLBIT + 4) & 1) << 2 | (VAR(COLBIT + 6) & 1) << 3;
}

/* A solid area in the fill pattern, 16 rows at a time. on: which pixels of
 * it, NULL for all. */
static void fill(int x1, int y1, int x2, int y2, const u8 *on, int clip)
{
	struct box l = limits(clip);
	int ox = x1, oy = y1, ow = x2 - x1 + 1;
	if (x1 < l.x1) x1 = l.x1;
	if (y1 < l.y1) y1 = l.y1;
	if (x2 > l.x2) x2 = l.x2;
	if (y2 > l.y2) y2 = l.y2;
	int w = x2 - x1 + 1, multi = VAR(MFILL) != 0, mode = VAR(WMODE) & 3;
	u32 pat = rl(LA + PATPTR), mask = UVAR(PATMSK), len = mask + 1;
	if (w <= 0 || y2 < y1)
		return;
	u8 *b = malloc((size_t)(w * 16)), *col = multi ? malloc((size_t)(w * 16)) : NULL;
	if (!b)
		return;
	for (int y = y1; y <= y2; y += 16) {
		int h = y2 - y + 1 < 16 ? y2 - y + 1 : 16;
		for (int j = 0; j < h; j++) {
			u32 row = (u32)(y + j) & mask, bits = pat ? rw(pat + 2 * row) : 0xFFFF;
			for (int i = 0; i < w; i++) {
				int bit = 15 - ((x1 + i) & 15);
				b[j * w + i] = (bits >> bit) & 1;
				if (col) {
					int v = 0;
					for (u32 k = 0; k < 4; k++)
						v |= (int)((rw(pat + 2 * (row + k * len)) >> bit) & 1) << k;
					col[j * w + i] = (u8)v;
					b[j * w + i] = 1;
				}
			}
		}
		if (!on)
			paint(x1, y, w, h, b, col, colbits(), 0, mode, 0);
		else                            /* runs of chosen pixels */
			for (int j = 0; j < h; j++)
				for (int i = 0; i < w; ) {
					const u8 *o = on + (y + j - oy) * ow + x1 - ox;
					int k = i;
					while (k < w && o[k])
						k++;
					if (k > i)
						paint(x1 + i, y + j, k - i, 1, b + j * w + i, col ? col + j * w + i : NULL,
						      colbits(), 0, mode, 0);
					i = k > i ? k : i + 1;
				}
	}
	free(b);
	free(col);
}

/* ---- the calls ------------------------------------------------------------------ */

static void line(void)
{
	int x1 = VAR(X1), y1 = VAR(Y1), x2 = VAR(X2), y2 = VAR(Y2);
	if (x2 < x1) {                          /* always drawn left to right */
		int t = x1; x1 = x2; x2 = t;
		t = y1; y1 = y2; y2 = t;
	}
	int dx = x2 - x1, dy = abs(y2 - y1), sy = y2 < y1 ? -1 : 1, top = y2 < y1 ? y2 : y1;
	if (dx > 8191 || dy > 8191)
		return;
	int w = dx + 1, h = dy + 1, x = 0, y = y1 - top, err = 0, n = dx > dy ? dx : dy;
	u32 mask = UVAR(LNMASK);
	int mode = VAR(WMODE) & 3;
	u8 *b = calloc((size_t)(w * h), 2), *on = b + w * h;
	if (!b)
		return;
	if (mode == 2 && !VAR(LSTLIN) && n > 0)
		n--;                            /* its last point is the next line's first */
	for (int i = 0; i <= n; i++) {
		b[y * w + x] = 1;
		on[y * w + x] = (u8)(mask >> 15 & 1);
		mask = (mask << 1 | mask >> 15) & 0xFFFF;
		if (dx >= dy) {
			x++;
			if ((err += 2 * dy) >= dx) {
				err -= 2 * dx;
				y += sy;
			}
		} else {
			y += sy;
			if ((err += 2 * dx) >= dy) {
				err -= 2 * dy;
				x++;
			}
		}
	}
	/* Only the line's own pixels count: in replace and reverse mode its gaps
	 * are drawn too. */
	int fg = colbits();
	u8 *col = malloc((size_t)(w * h));
	if (col) {
		for (int i = 0; i < w * h; i++) {
			int draw = mode == 3 ? b[i] && !on[i] : mode == 0 ? b[i] : on[i];
			col[i] = (u8)(mode == 0 && !on[i] ? 0 : fg);
			b[i] = (u8)draw;
		}
		paint(x1, top, w, h, b, col, fg, 0, mode == 2 ? 2 : 1, 0);
	}
	free(col);
	free(b);
	ww(LA + LNMASK, mask);
}

/* One scan line, Y1, of a polygon with CONTRL[1] points. */
static void polygon_row(void)
{
	u32 pts = rl(LA + PTSIN);
	int n = (short)rw(rl(LA + CONTRL) + 2), y = VAR(Y1), xs[256], k = 0;
	for (int i = 0; i < n && k < 256; i++) {
		int xa = (short)rw(pts + 4 * (u32)i), ya = (short)rw(pts + 4 * (u32)i + 2);
		int xb = (short)rw(pts + 4 * (u32)i + 4), yb = (short)rw(pts + 4 * (u32)i + 6);
		if (ya == yb)
			continue;
		if (ya > yb) {
			int t = xa; xa = xb; xb = t;
			t = ya; ya = yb; yb = t;
		}
		if (y < ya || y >= yb)
			continue;
		int num = 2 * (y - ya) * (xb - xa) / (yb - ya);
		xs[k++] = xa + (num >= 0 ? (num + 1) / 2 : -((1 - num) / 2));
	}
	for (int i = 1; i < k; i++)
		for (int j = i; j > 0 && xs[j] < xs[j - 1]; j--) {
			int t = xs[j]; xs[j] = xs[j - 1]; xs[j - 1] = t;
		}
	for (int i = 0; i + 1 < k; i += 2)
		fill(xs[i], y, xs[i + 1], y, NULL, 1);
}

static int is_screen(u32 a)
{
	if (st_rez >= 0)                        /* planes in memory like any other form */
		return 0;
	return a == (u32)Logbase() || a == (u32)Physbase();
}

/* A row of colour numbers from planes in memory. */
void planes_get(u32 at, int x, int w, int nxwd, int nxpl, int n, u8 *b)
{
	memset(b, 0, (size_t)w);
	for (int p = 0; p < n && p < 8; p++)
		for (int i = 0; i < w; i++) {
			u32 word = rw(at + (u32)(p * nxpl + ((x + i) >> 4) * nxwd));
			b[i] |= (u8)((word >> (15 - ((x + i) & 15)) & 1) << p);
		}
}
void planes_put(u32 at, int x, int w, int nxwd, int nxpl, int n, const u8 *b)
{
	for (int p = 0; p < n && p < 8; p++)
		for (int i = 0; i < w; i++) {
			u32 a = at + (u32)(p * nxpl + ((x + i) >> 4) * nxwd), bit = 0x8000u >> ((x + i) & 15), v = rw(a);
			ww(a, b[i] >> p & 1 ? v | bit : v & ~bit);
		}
}

/* $A007: the general blit, by the 76-byte block at a6. */
static void bitblt(u32 p)
{
	int w = (short)rw(p), h = (short)rw(p + 2), n = (short)rw(p + 4);
	u32 fgc = rw(p + 6), bgc = rw(p + 8), sform = rl(p + 18), dform = rl(p + 32), pat = rl(p + 42);
	int sx = (short)rw(p + 14), sy = (short)rw(p + 16), dx = (short)rw(p + 28), dy = (short)rw(p + 30);
	int snw = (short)rw(p + 22), snl = (short)rw(p + 24), snp = (short)rw(p + 26);
	int dnw = (short)rw(p + 36), dnl = (short)rw(p + 38), dnp = (short)rw(p + 40);
	int pnl = (short)rw(p + 46), pnp = (short)rw(p + 48);
	u32 pmask = rw(p + 50);
	int from = is_screen(sform), to = is_screen(dform);

	if (w <= 0 || h <= 0 || n <= 0 || w > 8192)
		return;
	if (to) {                               /* it has no clipping, the screen has edges */
		if (dx < 0) { sx -= dx; w += dx; dx = 0; }
		if (dy < 0) { sy -= dy; h += dy; dy = 0; }
		if (dx + w > scrw) w = scrw - dx;
		if (dy + h > scrh) h = scrh - dy;
	}
	if (from) {
		if (sx < 0) { dx -= sx; w += sx; sx = 0; }
		if (sy < 0) { dy -= sy; h += sy; sy = 0; }
		if (sx + w > scrw) w = scrw - sx;
		if (sy + h > scrh) h = scrh - sy;
	}
	if (w <= 0 || h <= 0)
		return;

	/* the whole source first: the areas may overlap */
	u8 *s = malloc((size_t)(w * h)), *d = malloc((size_t)(w * h));
	if (s && d) {
		if (from)
			(void)get(sx, sy, w, h, s);
		else
			for (int j = 0; j < h; j++)
				planes_get(sform + (u32)((sy + j) * snl), sx, w, snw, snp, snp ? n : 1, s + j * w);
		if (to)
			(void)get(dx, dy, w, h, d);
		else
			for (int j = 0; j < h; j++)
				planes_get(dform + (u32)((dy + j) * dnl), dx, w, dnw, dnp, n, d + j * w);
		for (int j = 0; j < h; j++)
			for (int i = 0; i < w; i++) {
				int k = j * w + i, v = 0, src = s[k], was = d[k];
				if (!from && !snp)              /* one plane is the source for all */
					src = src & 1 ? 0xFF : 0;
				for (int q = 0; q < 8; q++) {
					int sb = src >> q & 1, db = was >> q & 1, fb = (int)(fgc >> q & 1), bb = (int)(bgc >> q & 1);
					if (q >= n) {           /* a plane it leaves alone */
						v |= db << q;
						continue;
					}
					if (pat) {
						u32 o = ((u32)((dy + j) * pnl) & pmask) + (u32)(q * pnp);
						sb &= (int)(rw(pat + o) >> (15 - ((dx + i) & 15)) & 1);
					}
					int r;
					switch (rb(p + 10 + (u32)(fb << 1 | bb)) & 15) {
					case 0: r = 0; break;
					case 1: r = sb & db; break;
					case 2: r = sb & (db ^ 1); break;
					case 3: r = sb; break;
					case 4: r = (sb ^ 1) & db; break;
					case 5: r = db; break;
					case 6: r = sb ^ db; break;
					case 7: r = sb | db; break;
					case 8: r = !(sb | db); break;
					case 9: r = !(sb ^ db); break;
					case 10: r = !db; break;
					case 11: r = sb | (db ^ 1); break;
					case 12: r = !sb; break;
					case 13: r = (sb ^ 1) | db; break;
					case 14: r = !(sb & db); break;
					default: r = 1;
					}
					v |= r << q;
				}
				d[k] = (u8)v;
			}
		if (to)
			put(dx, dy, w, h, d);
		else
			for (int j = 0; j < h; j++)
				planes_put(dform + (u32)((dy + j) * dnl), dx, w, dnw, dnp, n, d + j * w);
	}
	free(s);
	free(d);
}

/* $A008: one character (or any piece of a one-plane form), with effects. */
static void textblt(void)
{
	int w = VAR(DELX), h = VAR(DELY), sx = VAR(SOURCEX), sy = VAR(SOURCEY), style = VAR(STYLE);
	int fw = VAR(FWIDTH), chup = VAR(CHUP) / 900 & 3, extra, ow, oh, mode = VAR(WMODE);
	u32 base = rl(LA + FBASE);
	if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || !base)
		return;
	int thick = style & 1 ? VAR(WEIGHT) : 0, skew = style & 4 ? h / 2 + 1 : 0;
	if (thick < 0 || thick > 32)
		thick = 0;
	extra = thick + skew;
	ow = w + extra;
	u8 *b = calloc((size_t)(ow * h), 1);
	if (!b)
		return;
	u32 lite = UVAR(LITEMASK), sm = UVAR(SKEWMASK);
	int shift = skew;
	for (int j = 0; j < h; j++) {
		u32 row = base + (u32)((sy + j) * fw);
		if (skew) {
			if (sm & 0x8000 && shift > 0)
				shift--;
			sm = (sm << 1 | sm >> 15) & 0xFFFF;
		}
		for (int i = 0; i < w; i++) {
			int x = sx + i;
			if (!(rb(row + (u32)(x >> 3)) >> (7 - (x & 7)) & 1))
				continue;
			for (int t = 0; t <= thick; t++)
				b[j * ow + i + t + shift] = 1;
		}
		if (style & 2) {
			for (int i = 0; i < ow; i++)
				if (!(lite >> (15 - (i & 15)) & 1))
					b[j * ow + i] = 0;
			lite = (lite << 1 | lite >> 15) & 0xFFFF;
		}
	}
	oh = h;
	if (VAR(SCALE)) {                       /* DDAINC: the fraction of 65536 to add, or to keep */
		u32 inc = UVAR(DDAINC);
		int up = VAR(SCALDIR) != 0;
		int nw = up ? ow + (int)((u32)ow * inc >> 16) : (int)((u32)ow * inc >> 16);
		int nh = up ? oh + (int)((u32)oh * inc >> 16) : (int)((u32)oh * inc >> 16);
		u8 *z = nw > 0 && nh > 0 ? malloc((size_t)(nw * nh)) : NULL;
		if (z) {
			for (int j = 0; j < nh; j++)
				for (int i = 0; i < nw; i++)
					z[j * nw + i] = b[(j * oh / nh) * ow + i * ow / nw];
			free(b);
			b = z;
			w = w * nw / ow;
			ow = nw;
			oh = nh;
		}
	}
	int adv = w + (VAR(MONO) ? 0 : thick), x = VAR(DESTX), y = VAR(DESTY);
	if (chup) {                             /* turned by 90, 180 or 270 degrees */
		int nw = chup == 2 ? ow : oh, nh = chup == 2 ? oh : ow;
		u8 *z = malloc((size_t)(nw * nh));
		if (z) {
			for (int j = 0; j < oh; j++)
				for (int i = 0; i < ow; i++) {
					int zx = chup == 1 ? j : chup == 2 ? ow - 1 - i : oh - 1 - j;
					int zy = chup == 1 ? ow - 1 - i : chup == 2 ? oh - 1 - j : i;
					z[zy * nw + zx] = b[j * ow + i];
				}
			free(b);
			b = z;
			ow = nw;
			oh = nh;
		}
	}
	paint(chup == 2 ? x - ow : x, chup == 1 ? y - oh : y, ow, oh, b, NULL, VAR(TEXTFG) & 15, 0, mode >= 0 && mode < 4 ? mode : 0, 1);
	free(b);
	if (chup & 1)
		ww(LA + DESTY, chup == 1 ? y - adv : y + adv);
	else
		ww(LA + DESTX, chup == 2 ? x - adv : x + adv);
}

/* $A00D, $A00C: a 16 by 16 sprite, what it covers kept in the program's save
 * block (10 bytes and 64 a plane), as the screen has it. */
static void sprite_draw(int x, int y, u32 def, u32 save)
{
	int xor = (short)rw(def + 4) < 0;
	u8 bgc = (u8)(rw(def + 6) & 15), fgc = (u8)(rw(def + 8) & 15), b[256], s[256];
	x -= (short)rw(def);
	y -= (short)rw(def + 2);
	struct box l = limits(0);
	int x1 = x > l.x1 ? x : l.x1, y1 = y > l.y1 ? y : l.y1;
	int w = (x + 15 < l.x2 ? x + 15 : l.x2) - x1 + 1, h = (y + 15 < l.y2 ? y + 15 : l.y2) - y1 + 1;
	ww(save, 0);
	if (w <= 0 || h <= 0 || !get(x1, y1, w, h, b))
		return;
	memcpy(s, b, sizeof s);
	ww(save, 1);
	ww(save + 2, x1);
	ww(save + 4, y1);
	ww(save + 6, w);
	ww(save + 8, h);
	for (int i = 0; i < w * h; i++) {
		if (screen_planes >= 4)
			wb(save + 10 + (u32)i, s[i]);
		int px = x1 - x + i % w, py = y1 - y + i / w;
		int back = (int)(rw(def + 10 + 4 * (u32)py) >> (15 - px) & 1);
		int fore = (int)(rw(def + 12 + 4 * (u32)py) >> (15 - px) & 1);
		if (fore)
			b[i] = xor && !back ? invert(b[i]) : fgc;
		else if (back)
			b[i] = bgc;
	}
	put(x1, y1, w, h, b);
}

static void sprite_undraw(u32 save)
{
	u8 b[256];
	int w = (short)rw(save + 6), h = (short)rw(save + 8);
	if (rw(save) != 1 || w <= 0 || h <= 0 || w > 16 || h > 16)
		return;
	for (int i = 0; i < w * h; i++)
		b[i] = (u8)rb(save + 10 + (u32)i);
	put((short)rw(save + 2), (short)rw(save + 4), w, h, b);
	ww(save, 0);
}

/* $A00E: the VDI's raster copies, by the arrays the variables point at. */
static void copy_raster(void)
{
	u32 g = rl(LA + CONTRL), pb = SYSADDR(lapb);
	int trans = VAR(COPYTRAN) != 0;
	ww(g, trans ? 121 : 109);
	ww(g + 2, 4);
	ww(g + 6, trans ? 3 : 1);
	ww(g + 12, handle);
	wl(pb, g);
	wl(pb + 4, rl(LA + INTIN));
	wl(pb + 8, rl(LA + PTSIN));
	wl(pb + 12, rl(LA + INTOUT));
	wl(pb + 16, rl(LA + PTSOUT));
	(void)do_vdi(pb);
}

/* $A00F: from PTSIN[0-1] up to the colour INTIN[0], or, if that is negative,
 * as far as the colour there goes. */
static void seed_fill(void)
{
	int sx = (short)rw(rl(LA + PTSIN)), sy = (short)rw(rl(LA + PTSIN) + 2), pen = (short)rw(rl(LA + INTIN));
	struct box l = limits(1);
	int w = l.x2 - l.x1 + 1, h = l.y2 - l.y1 + 1;
	if (sx < l.x1 || sx > l.x2 || sy < l.y1 || sy > l.y2)
		return;
	u8 *b = malloc((size_t)(w * h)), *on = calloc((size_t)(w * h), 1);
	int *stack = malloc((size_t)(w * h) * sizeof *stack), n = 0;
	if (b && on && stack && get(l.x1, l.y1, w, h, b)) {
		int at = (sy - l.y1) * w + sx - l.x1;
		int edge = pen < 0 ? b[at] : pen < 16 ? map_col[pen] : pen;
#define INSIDE(k) (!on[k] && (pen < 0 ? b[k] == edge : b[k] != edge))
		if (INSIDE(at)) {
			stack[n++] = at;
			on[at] = 1;
		}
		while (n) {
			int k = stack[--n], x = k % w, y = k / w;
			if (x > 0 && INSIDE(k - 1))      { on[k - 1] = 1; stack[n++] = k - 1; }
			if (x < w - 1 && INSIDE(k + 1))  { on[k + 1] = 1; stack[n++] = k + 1; }
			if (y > 0 && INSIDE(k - w))      { on[k - w] = 1; stack[n++] = k - w; }
			if (y < h - 1 && INSIDE(k + w))  { on[k + w] = 1; stack[n++] = k + w; }
		}
		fill(l.x1, l.y1, l.x2, l.y2, on, 0);
	}
	free(b);
	free(on);
	free(stack);
}

/* ---- $A000 -------------------------------------------------------------------------- */

/* The mouse as the variables have it; also between the program's instructions
 * (hooks.c), as the ST's mouse interrupt does. */
void linea_mouse(int x, int y, int buttons)
{
	if (linea_on) {
		ww(LA - 602, x);
		ww(LA - 600, y);
		ww(LA - 596, buttons);
		wb(LA - 348, (rb(LA - 348) & 0xFC) | (u32)(buttons & 3));
		ww(LA - 344, x);
		ww(LA - 342, y);
	}
}

/* The system fonts, 68000 style (fonts.c). */
u16 ram8x16[2], ram16x32[2];            /* the VDI's bigger ones, which the headers link to */

static void font_init(int k, const struct natfont *f, u32 next)
{
	u32 g = SYSADDR(font[k]);
	u32 noff = (u32)(f->w[1] - f->w[0] + 2), nd = (u32)f->form_width * f->form_height / 2;
	u16 *t = malloc((noff + nd) * 2);
	if (!t)
		return;
	for (u32 i = 0; i < noff; i++)
		t[i] = __builtin_bswap16((u16)(i * f->w[8]));
	for (u32 i = 0; i < nd; i++)
		t[noff + i] = __builtin_bswap16(f->dat[i]);
	ww(g, f->id);
	ww(g + 2, f->point);
	memcpy((char *)g + 4, f->name, 32);
	for (u32 i = 0; i < 16; i++)
		ww(g + 36 + 2 * i, f->w[i]);
	wl(g + 68, 0);
	wl(g + 72, (u32)t);
	wl(g + 76, (u32)(t + noff));
	ww(g + 80, f->form_width);
	ww(g + 82, f->form_height);
	wl(g + 84, next);
}

static void screen_info(void)
{
	c[6] = handle;
	ii[0] = 0;
	vdi_native((c[0] = 102, c[1] = 0, c[3] = 1, c), ii, pi, io, po);
	scrw = io[0] + 1;
	scrh = io[1] + 1;
	learn_planes(handle > 0 ? handle : 1);
	if (st_rez >= 0) {
		scrw = st_w;
		scrh = st_h;
	}
}

static int open_ws(void)
{
	if (handle)
		return handle > 0;
	c[6] = 1;
	for (int i = 0; i < 10; i++)
		ii[i] = 1;
	ii[10] = 2;
	handle = 1;
	vdicall(100, 0, 11);
	handle = c[6] > 0 ? c[6] : -1;
	if (handle < 0)
		return 0;
	screen_info();
	if (screen_planes > 8) {                /* what the pens look like: draw them into memory */
		static u16 solid[2] = { 0xFFFF, 0xFFFF };
		MFDB s = { solid, 16, 1, 1, 0, 1, 0, 0, 0 }, d;
		for (int p = 0; p < 16 && dev_form(&d, 16, 1); p++) {
			MFDB *ps = &s, *pd = &d;
			ii[0] = 1;
			ii[1] = (short)p;
			ii[2] = 0;
			memset(pi, 0, 16);
			pi[2] = pi[6] = 15;
			memcpy(&c[7], &ps, 4);
			memcpy(&c[9], &pd, 4);
			vdicall(121, 4, 3);
			deep[map_col[p]] = screen_planes == 16 ? *(u16 *)devbuf : *(u32 *)devbuf & 0xFFFFFF;
		}
	}
	return 1;
}

void linea_exit(void)
{
	if (handle > 0)
		vdicall(101, 0, 0);
	handle = 0;
}

static void init(void)
{
	u32 la = LA;
	(void)open_ws();
	screen_info();
	if (!linea_on) {
		font_init(0, &font6x6, SYSADDR(font[1]));
		font_init(1, &font8x8, SYSADDR(font[2]));
		font_init(2, &font8x16, 0);
		for (u32 i = 0; i < 3; i++)
			wl(SYSADDR(lafont) + 4 * i, SYSADDR(font[0]) + (u32)sizeof sys.font[0] * i);
		wl(SYSADDR(lafont) + 12, 0);
		for (u32 i = 0; i < 16; i++) {
			sys.lastub[i][0] = __builtin_bswap16((u16)(0xA000 | i));
			sys.lastub[i][1] = __builtin_bswap16(0x4E75);
			wl(SYSADDR(lafunc) + 4 * i, SYSADDR(lastub[0]) + 4 * i);
		}
		wl(la + CONTRL, SYSADDR(laarr[0]));
		wl(la + INTIN, SYSADDR(laarr[1]));
		wl(la + PTSIN, SYSADDR(laarr[2]));
		wl(la + INTOUT, SYSADDR(laarr[3]));
		wl(la + PTSOUT, SYSADDR(laarr[4]));
		ww(rl(la + INTIN), 1);
		ww(la + COLBIT, 1);
		ww(la + LNMASK, 0xFFFF);
		sys.solid = 0xFFFF;
		wl(la + PATPTR, SYSADDR(solid));
		ww(la + XMAXCL, scrw - 1);
		ww(la + YMAXCL, scrh - 1);
		ww(la + MONO, 1);
		ww(la + LITEMASK, 0x5555);
		ww(la + SKEWMASK, 0x5555);
		ww(la + WEIGHT, 1);
		ww(la + TEXTFG, 1);
		u32 f = SYSADDR(font[2]);
		wl(la + FBASE, rl(f + 76));
		ww(la + FWIDTH, rw(f + 80));
		wl(la - 10, rl(f + 72));                /* V_OFF_AD, V_FNT_WR, _ST, _ND, _AD */
		ww(la - 14, rw(f + 80));
		ww(la - 16, rw(f + 36));
		ww(la - 18, rw(f + 38));
		wl(la - 22, rl(f + 76));
		wl(la - 460, f);                        /* DEF_FONT, CUR_FONT, FONT_RING */
		wl(la - 906, f);
		wl(la - 456, SYSADDR(font[0]));
		ww(la - 440, 3);
		for (int e = 0; e < 2; e++) {           /* DEV_TAB, INQ_TAB */
			ii[0] = (short)e;
			vdicall(102, 0, 1);
			for (u32 i = 0; i < 45; i++)
				ww(la - (e ? 782 : 692) + 2 * i, io[i]);
		}
	}
	linea_on = 1;
	int planes = st_rez >= 0 ? st_planes : screen_planes;
	ww(la + VPLANES, planes);
	ww(la + VWRAP, scrw * planes / 8);
	ww(la - 2, scrw * planes / 8);                  /* BYTES_LIN */
	ww(la - 4, scrh);                               /* V_Y_MAX */
	ww(la - 12, scrw);                              /* V_X_MAX */
	ww(la - 46, scrh < 400 ? 8 : 16);               /* V_CEL_HT */
	ww(la - 44, scrw / 8 - 1);                      /* V_CEL_MX */
	ww(la - 42, scrh / (scrh < 400 ? 8 : 16) - 1);
	int x, y, b;
	mouse_now(&x, &y, &b);
	linea_mouse(x, y, b);
	SETREG(D0, la);
	SETREG(A0, la);
	SETREG(A1, SYSADDR(lafont));
	SETREG(A2, SYSADDR(lafunc));
}

void linea_ready(void)
{
	if (!linea_on) {
		u32 d0 = REG(D0), a0 = REG(A0), a1 = REG(A1), a2 = REG(A2);
		init();
		SETREG(D0, d0);
		SETREG(A0, a0);
		SETREG(A1, a1);
		SETREG(A2, a2);
	}
}

/* A Line-A opcode; 0 if there is no such call. */
int line_a(int op)
{
	if (op == 0) {
		init();
		return 1;
	}
	if (op > 15)
		return 0;
	linea_ready();                          /* used without $A000: the variables must be there */
	if (handle < 0)
		return 1;
	/* WordPerfect clears the pointer to INTIN's upper word when it means
	 * INTIN[0]. On an ST these arrays are below 64 KB and it is 0 anyway. */
	for (u32 k = 0; k < 5; k++)
		if (rl(LA + CONTRL + 4 * k) == (SYSADDR(laarr[k]) & 0xFFFF))
			wl(LA + CONTRL + 4 * k, SYSADDR(laarr[k]));
	u32 in = rl(LA + INTIN), pts = rl(LA + PTSIN);
	switch (op) {
	case 1: {
		int x = (short)rw(pts), y = (short)rw(pts + 2);
		u8 v = (u8)rw(in);
		if (x >= 0 && y >= 0 && x < scrw && y < scrh)
			put(x, y, 1, 1, &v);
		break;
	}
	case 2: {
		int x = (short)rw(pts), y = (short)rw(pts + 2);
		u8 v = 0;
		if (x >= 0 && y >= 0 && x < scrw && y < scrh)
			(void)get(x, y, 1, 1, &v);
		SETREG(D0, v);
		break;
	}
	case 3:
		line();
		break;
	case 4:
		fill(VAR(X1) < VAR(X2) ? VAR(X1) : VAR(X2), VAR(Y1), VAR(X1) < VAR(X2) ? VAR(X2) : VAR(X1), VAR(Y1), NULL, 0);
		break;
	case 5:
		fill(VAR(X1), VAR(Y1), VAR(X2), VAR(Y2), NULL, 1);
		break;
	case 6:
		polygon_row();
		break;
	case 7:
		bitblt(REG(A6));
		break;
	case 8:
		textblt();
		break;
	case 9:
		ii[0] = (short)rw(in);
		handle_phys(122, 1, ii);
		break;
	case 10:
		handle_phys(123, 0, ii);
		break;
	case 11:
		for (u32 i = 0; i < 37; i++)
			ii[i] = (short)rw(in + 2 * i);
		handle_phys(111, 37, ii);
		break;
	case 12:
		sprite_undraw(REG(A2));
		break;
	case 13:
		sprite_draw((short)REG(D0), (short)REG(D1), REG(A0), REG(A2));
		break;
	case 14:
		copy_raster();
		break;
	case 15:
		seed_fill();
		break;
	}
	return 1;
}
