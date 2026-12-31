/* GDI32, and what USER32 draws with */
#include <stdlib.h>
#include <string.h>
#include "gdi.h"

#define NOBJ 1024
#define BASE 0x2000u
static struct obj objs[NOBJ];
static struct dc dcs[64];
#define DCBASE 0x1000u

struct obj *obj_get(HANDLE h, int kind)
{
	h -= BASE;
	return h < NOBJ && objs[h].kind && (!kind || objs[h].kind == kind) ? &objs[h] : NULL;
}
HANDLE obj_new(int kind)
{
	for (u32 i = 1; i < NOBJ; i++)
		if (!objs[i].kind) {
			memset(&objs[i], 0, sizeof objs[i]);
			objs[i].kind = kind;
			return BASE + i;
		}
	return 0;
}

u16 rgb565(u32 c) { return (u16)((c & 0xF8) << 8 | (c >> 5 & 0x7E0) | (c >> 19 & 0x1F)); }

int rect_and(struct rect *r, const struct rect *a)
{
	if (a->l > r->l) r->l = a->l;
	if (a->t > r->t) r->t = a->t;
	if (a->r < r->r) r->r = a->r;
	if (a->b < r->b) r->b = a->b;
	return r->l < r->r && r->t < r->b;
}
void touch(struct surf *s, const struct rect *r)
{
	if (s->dirty.l >= s->dirty.r) {
		s->dirty = *r;
		return;
	}
	if (r->l < s->dirty.l) s->dirty.l = r->l;
	if (r->t < s->dirty.t) s->dirty.t = r->t;
	if (r->r > s->dirty.r) s->dirty.r = r->r;
	if (r->b > s->dirty.b) s->dirty.b = r->b;
}

/* ---- colours, stock objects ------------------------------------------------------------------- */

u32 sys_color(int i)
{
	static const u32 c[25] = { 0xC0C0C0, 0x808000, 0x800000, 0x808080, 0xC0C0C0, 0xFFFFFF, 0, 0, 0, 0xFFFFFF, 0xC0C0C0, 0xC0C0C0, 0x808080,
		0x800000, 0xFFFFFF, 0xC0C0C0, 0x808080, 0x808080, 0, 0xC0C0C0, 0xFFFFFF, 0, 0xDFDFDF, 0, 0xE1FFFF };
	return i >= 0 && i < 25 ? c[i] : 0;
}
HANDLE stock(int i)
{
	static HANDLE h[20];
	static const u32 brush[6] = { 0xFFFFFF, 0xC0C0C0, 0x808080, 0x404040, 0, INVALID };
	if (i < 0 || i > 19)
		return 0;
	if (!h[i]) {
		struct obj *o;
		h[i] = obj_new(i < 6 ? O_BRUSH : i < 9 ? O_PEN : O_FONT);
		o = obj_get(h[i], 0);
		o->stock = 1;
		if (i < 6) o->color = brush[i];
		else if (i < 9) o->color = i == 6 ? 0xFFFFFF : i == 7 ? 0 : INVALID;
		else o->font = &fonts[i == 13 ? 1 : 0];
	}
	return h[i];
}
HANDLE sys_brush(int i)
{
	static HANDLE h[25];
	if (i < 0 || i > 24) return 0;
	if (!h[i]) {
		h[i] = obj_new(O_BRUSH);
		obj_get(h[i], 0)->color = sys_color(i);
		obj_get(h[i], 0)->stock = 1;
	}
	return h[i];
}
/* a brush as window classes and WM_CTLCOLOR have them: a small number is a system colour + 1 */
static struct obj *brush_of(HANDLE h) { return obj_get(h && h < 32 ? sys_brush((int)h - 1) : h, O_BRUSH); }
W static u32 GetBkColor(HANDLE dc) { struct dc *d = dc_get(dc); return d ? d->back : 0; }
W static u32 SetTextAlign(HANDLE dc, u32 a) { struct dc *d = dc_get(dc); u32 was = d ? d->align : INVALID; if (d) d->align = a; return was; }
W static u32 GetTextAlign(HANDLE dc) { struct dc *d = dc_get(dc); return d ? d->align : INVALID; }
W static u32 ExtTextOutA(HANDLE dc, int x, int y, u32 how, const struct rect *r, const char *s, int n, const s32 *dx)
{
	struct dc *d = dc_get(dc);
	(void)dx;
	if (!d) return 0;
	const struct font *f = font_of(d->font);
	struct rect clip = d->clip;
	if (r && how & 2) fill(d, r->l, r->t, r->r, r->b, d->back);
	if (r && how & 4) {
		if (d->clip.l < r->l + d->ox) d->clip.l = r->l + d->ox;
		if (d->clip.t < r->t + d->oy) d->clip.t = r->t + d->oy;
		if (d->clip.r > r->r + d->ox) d->clip.r = r->r + d->ox;
		if (d->clip.b > r->b + d->oy) d->clip.b = r->b + d->oy;
	}
	if (s && n > 0) {
		int w = text_width(f, s, n);
		if ((d->align & 6) == 6) x -= w / 2;
		else if (d->align & 2) x -= w;
		if ((d->align & 24) == 24) y -= f->asc;
		else if (d->align & 8) y -= f->h;
		text_out(d, x, y, s, n, f);
	}
	d->clip = clip;
	return 1;
}
W static u32 GetTextMetricsA(HANDLE dc, s32 *m)
{
	struct dc *d = dc_get(dc);
	const struct font *f = font_of(d ? d->font : 0);
	int most = 0;
	for (int i = 0; i < 224; i++) if (f->w[i] > most) most = f->w[i];
	memset(m, 0, 56);
	m[0] = f->h, m[1] = f->asc, m[2] = f->h - f->asc, m[3] = f->h > f->px ? f->h - f->px : 0;
	m[5] = f->avg, m[6] = most, m[7] = f->bold ? 700 : 400, m[9] = m[10] = 96;
	u8 *b = (u8 *)(m + 11);
	b[0] = 32, b[1] = 255, b[2] = '?', b[3] = ' ', b[7] = 0x27;
	return 1;
}
const struct font *font_of(HANDLE h) { struct obj *o = obj_get(h, O_FONT); return o ? o->font : &fonts[0]; }

/* ---- device contexts --------------------------------------------------------------------------- */

struct dc *dc_get(HANDLE h) { h -= DCBASE; return h < 64 && dcs[h].s ? &dcs[h] : NULL; }
HANDLE dc_new(struct surf *s, int ox, int oy, const struct rect *clip)
{
	struct rect all = { 0, 0, s->w, s->h };
	for (u32 i = 1; i < 64; i++)
		if (!dcs[i].s) {
			dcs[i] = (struct dc){ s, ox, oy, all, 0, 0xFFFFFF, 1, 0, 0, stock(13), stock(0), stock(7), 0, 0, 0, { 0, 0, 0, 0 } };
			if (clip)
				rect_and(&dcs[i].clip, clip);
			return DCBASE + i;
		}
	return 0;
}
void dc_free(HANDLE h) { struct dc *d = dc_get(h); if (d) d->s = NULL; }

/* ---- drawing ------------------------------------------------------------------------------------ */

static int area(struct dc *d, struct rect *r)   /* from the context's coordinates to what is to be drawn on the surface */
{
	r->l += d->ox, r->r += d->ox, r->t += d->oy, r->b += d->oy;
	if (!rect_and(r, &d->clip))
		return 0;
	touch(d->s, r);
	return 1;
}

void fill(struct dc *d, int l, int t, int r, int b, u32 color)
{
	struct rect a = { l, t, r, b };
	if (!area(d, &a))
		return;
	u16 c = rgb565(color);
	for (int y = a.t; y < a.b; y++) {
		u16 *p = d->s->px + y * d->s->w + a.l;
		for (int n = a.r - a.l; n--;)
			*p++ = c;
	}
}

void brush_fill(struct dc *d, const struct rect *q, HANDLE h)
{
	struct obj *o = brush_of(h);
	if (!o || o->color == INVALID)
		return;
	if (!o->patterned) {
		fill(d, q->l, q->t, q->r, q->b, o->color);
		return;
	}
	struct rect a = *q;
	if (!area(d, &a))
		return;
	for (int y = a.t; y < a.b; y++)
		for (int x = a.l; x < a.r; x++)
			d->s->px[y * d->s->w + x] = rgb565(o->pat[(y - d->oy) & 7] >> (7 - ((x - d->ox) & 7)) & 1 ? d->back : d->text);
}

void frame3d(struct dc *d, struct rect *r, u32 tl, u32 br)
{
	fill(d, r->l, r->t, r->r - 1, r->t + 1, tl);
	fill(d, r->l, r->t, r->l + 1, r->b - 1, tl);
	fill(d, r->l, r->b - 1, r->r, r->b, br);
	fill(d, r->r - 1, r->t, r->r, r->b, br);
	r->l++, r->t++, r->r--, r->b--;
}

int text_width(const struct font *f, const char *s, int n)
{
	int w = 0;
	for (; n-- > 0; s++)
		if ((u8)*s >= 32)
			w += f->w[(u8)*s - 32];
	return w;
}

void text_out(struct dc *d, int x, int y, const char *s, int n, const struct font *f)
{
	struct rect a = { x, y, x + text_width(f, s, n), y + f->h };
	if (d->opaque)
		fill(d, a.l, a.t, a.r, a.b, d->back);
	a.r += 2;
	if (!area(d, &a))
		return;
	u16 c = rgb565(d->text);
	x += d->ox, y += d->oy;
	for (; n-- > 0; s++) {
		int k = (u8)*s - 32, w;
		if (k < 0)
			continue;
		w = f->w[k];
		if (x + w + 1 > a.l && x < a.r)
			for (int j = 0; j < f->h; j++) {
				u32 v = f->bits[k * f->h + j];
				if (y + j < a.t || y + j >= a.b)
					continue;
				for (int i = x; v; v <<= 1, i++)
					if (v >> 31 && i >= a.l && i < a.r)
						d->s->px[(y + j) * d->s->w + i] = c;
			}
		x += w;
	}
}

/* DrawText: LEFT 0 CENTER 1 RIGHT 2 VCENTER 4 BOTTOM 8 WORDBREAK 10 SINGLELINE 20 NOCLIP 100 CALCRECT 400 NOPREFIX 800 */
int draw_text(struct dc *d, const char *s, int n, struct rect *r, u32 how)
{
	const struct font *f = font_of(d->font);
	struct rect keep = d->clip, c = { r->l + d->ox, r->t + d->oy, r->r + d->ox, r->b + d->oy };
	int y = r->t, wide = r->r - r->l, widest = 0, lines = 0, op = d->opaque;
	char line[512];
	if (n < 0) n = (int)strlen(s);
	if (!(how & 0x500))
		rect_and(&d->clip, &c);
	if (how & 0x20 && how & 0xC)
		y = how & 4 ? (r->t + r->b - f->h) / 2 : r->b - f->h;
	for (int i = 0; i < n || !lines;) {
		int l = 0, brk = -1, at = i, under = -1, w = 0;
		while (i < n && l < 510) {
			char ch = s[i];
			if (!(how & 0x20) && (ch == '\n' || ch == '\r'))
				break;
			if (ch == '&' && !(how & 0x800) && i + 1 < n) {
				i++;
				if (s[i] != '&') under = l;
				ch = s[i];
			}
			if (ch == ' ') brk = l, at = i + 1;
			if ((u8)ch < 32) ch = ' ';
			w += f->w[(u8)ch - 32];
			if (how & 0x10 && !(how & 0x20) && w > wide && brk >= 0 && ch != ' ') {
				l = brk;
				i = at;
				goto full;
			}
			line[l++] = ch;
			i++;
		}
		if (i < n && s[i] == '\r') i++;
		if (i < n && s[i] == '\n') i++;
full:
		w = text_width(f, line, l);
		if (w > widest) widest = w;
		if (!(how & 0x400)) {
			int x = how & 1 ? r->l + (wide - w) / 2 : how & 2 ? r->r - w : r->l;
			text_out(d, x, y, line, l, f);
			if (under >= 0 && under < l) {
				int u = x + text_width(f, line, under);
				fill(d, u, y + f->asc + 1, u + f->w[(u8)line[under] - 32] - 1, y + f->asc + 2, d->text);
			}
		}
		y += f->h;
		lines++;
		if (how & 0x20) break;
	}
	d->clip = keep;
	d->opaque = op;
	if (how & 0x400) {
		r->r = r->l + widest;
		r->b = r->t + lines * f->h;
	}
	return lines * f->h;
}

/* ---- bitmaps and icons ---------------------------------------------------------------------------- */

static u16 r16(const u8 *p) { return *(const u16 *)(const void *)p; }
static u32 r32(const u8 *p) { return *(const u32 *)(const void *)p; }

/* A device independent bitmap's pixel (x, y from the top) */
static u32 dib_pixel(const u8 *h, const u8 *bits, int x, int y, int rows)
{
	int w = (int)r32(h + 4), hh = (int)r32(h + 8), bpp = r16(h + 14), row = ((w * bpp + 31) / 32) * 4;
	const u8 *p = bits + (hh > 0 ? rows - 1 - y : y) * row;
	const u8 *pal = h + r32(h);
	u32 v;
	switch (bpp) {
	case 1: v = p[x >> 3] >> (7 - (x & 7)) & 1; break;
	case 4: v = p[x >> 1] >> (x & 1 ? 0 : 4) & 15; break;
	case 8: v = p[x]; break;
	case 16: v = r16(p + 2 * x); return (v & 31) << 19 | (v >> 5 & 31) << 11 | (v >> 10 & 31) << 3;
	case 24: return (u32)p[3 * x] << 16 | (u32)p[3 * x + 1] << 8 | p[3 * x + 2];
	default: return (u32)p[4 * x] << 16 | (u32)p[4 * x + 1] << 8 | p[4 * x + 2];
	}
	return (u32)pal[4 * v] << 16 | (u32)pal[4 * v + 1] << 8 | pal[4 * v + 2];
}

static struct surf *surf_new(int w, int h)
{
	struct surf *s = calloc(1, sizeof *s);
	if (s && !(s->px = calloc((size_t)(w * h) + 1, 2))) {
		free(s);
		return NULL;
	}
	if (s) s->w = w, s->h = h;
	return s;
}

W static HANDLE CreateBitmap(int w, int h, u32 planes, u32 bpp, const u8 *bits)
{
	HANDLE o = obj_new(O_BITMAP);
	struct obj *b = obj_get(o, 0);
	if (!b || !(b->s = surf_new(w, h)))
		return 0;
	b->mono = planes * bpp == 1;
	int row = ((w * (int)bpp + 15) / 16) * 2;
	for (int y = 0; bits && y < h; y++)
		for (int x = 0; x < w; x++)
			b->s->px[y * w + x] = bpp == 1 ? (bits[y * row + x / 8] >> (7 - x % 8) & 1 ? 0xFFFF : 0) : bpp == 16 ? r16(bits + y * row + 2 * x) : 0;
	return o;
}
W HANDLE CreateDIBitmap(HANDLE dc, const u8 *hdr, u32 init, const u8 *bits, const u8 *info, u32 use)
{
	(void)dc, (void)use;
	int w = (int)r32(hdr + 4), h = abs((int)r32(hdr + 8));
	HANDLE o = obj_new(O_BITMAP);
	struct obj *b = obj_get(o, 0);
	if (!b || !(b->s = surf_new(w, h)))
		return 0;
	for (int y = 0; (init & 4) && y < h; y++)
		for (int x = 0; x < w; x++)
			b->s->px[y * w + x] = rgb565(dib_pixel(info, bits, x, y, h));
	return o;
}
W static u32 PatBlt(HANDLE dc, int x, int y, int w, int h, u32 rop);
/* Pixels the program draws itself: they become ours when they are copied somewhere */
W static HANDLE CreateDIBSection(HANDLE dc, const u8 *info, u32 use, void **bits, HANDLE sec, u32 off)
{
	(void)dc, (void)use, (void)sec, (void)off;
	int w = (int)r32(info + 4), h = abs((int)r32(info + 8)), bpp = r16(info + 14);
	u32 head = r32(info) + (bpp <= 8 ? 4u << bpp : r32(info + 16) == 3 ? 12 : 0), size = (u32)((w * bpp + 31) / 32 * 4 * h);
	HANDLE o = obj_new(O_BITMAP);
	struct obj *b = obj_get(o, 0);
	if (bits) *bits = NULL;
	if (!b || !(b->s = surf_new(w, h)) || !(b->dib = calloc(1, head + size + 16))) return 0;
	memcpy(b->dib, info, head);
	b->bits = b->dib + ((head + 15) & ~15u);
	if (bits) *bits = (void *)(u32)b->bits;
	return o;
}
static void dib_in(struct obj *b, int y0, int y1)       /* its rows as they are now */
{
	int w = b->s->w, h = b->s->h, bpp = r16(b->dib + 14), row = (w * bpp + 31) / 32 * 4, up = (int)r32(b->dib + 8) > 0;
	int six = bpp == 16 && r32(b->dib + 16) == 3 && r32(b->dib + r32(b->dib) + 4) == 0x7E0;
	for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++) {
		const u8 *p = b->bits + (up ? h - 1 - y : y) * row;
		u16 *q = b->s->px + y * w;
		if (six) memcpy(q, p, (size_t)w * 2);
		else if (bpp == 16) for (int x = 0; x < w; x++) { u32 v = r16(p + 2 * x); q[x] = (u16)((v & 0x7FE0) << 1 | (v & 31)); }
		else if (bpp == 32) for (int x = 0; x < w; x++) q[x] = (u16)((p[4 * x + 2] >> 3) << 11 | (p[4 * x + 1] >> 2) << 5 | p[4 * x] >> 3);
		else for (int x = 0; x < w; x++) q[x] = rgb565(dib_pixel(b->dib, b->bits, x, y, h));
	}
}
W static u32 BitBlt(HANDLE to, int x, int y, int w, int h, HANDLE from, int sx, int sy, u32 rop)
{
	struct dc *d = dc_get(to), *s = dc_get(from);
	struct rect r = { x, y, x + w, y + h };
	if (!d) return 0;
	if (!s) return PatBlt(to, x, y, w, h, rop);
	struct obj *b = obj_get(s->bitmap, O_BITMAP);
	if (b && b->dib) dib_in(b, sy, sy + h);
	if (!area(d, &r)) return 1;
	for (int j = r.t; j < r.b; j++) {
		int v = j - d->oy - y + sy + s->oy, u = r.l - d->ox - x + sx + s->ox, n = r.r - r.l;
		if (v < 0 || v >= s->s->h || u < 0) continue;
		if (u + n > s->s->w) n = s->s->w - u;
		if (n > 0) memmove(d->s->px + j * d->s->w + r.l, s->s->px + v * s->s->w + u, (size_t)n * 2);
	}
	return 1;
}
W static HANDLE CreatePatternBrush(HANDLE bm)
{
	struct obj *b = obj_get(bm, O_BITMAP), *o;
	HANDLE h = obj_new(O_BRUSH);
	if (!b || !(o = obj_get(h, 0)))
		return 0;
	o->patterned = 1;
	for (int y = 0; y < 8; y++)
		for (int x = 0; x < 8; x++)
			if (b->s->px[y % b->s->h * b->s->w + x % b->s->w])
				o->pat[y] |= (u16)(0x80 >> x);
	return h;
}
W static HANDLE CreateSolidBrush(u32 c) { HANDLE h = obj_new(O_BRUSH); if (h) obj_get(h, 0)->color = c & 0xFFFFFF; return h; }
W static HANDLE CreatePen(int style, int w, u32 c) { (void)w; HANDLE h = obj_new(O_PEN); if (h) obj_get(h, 0)->color = style == 5 ? INVALID : c & 0xFFFFFF; return h; }
W static u32 DeleteObject(HANDLE h)
{
	struct obj *o = obj_get(h, 0);
	if (!o) return 0;
	if (o->stock) return 1;
	free(o->dib);
	o->dib = NULL;
	if (o->kind == O_BITMAP && o->s) {
		free(o->s->px);
		free(o->s);
	}
	o->kind = O_FREE;
	return 1;
}
static HANDLE make_font(int height, int weight)
{
	int want = height < 0 ? -height : height * 4 / 5, best = 0;
	if (!want) want = 11;
	for (int i = 0; i < nfonts; i++)
		if (fonts[i].bold == (weight >= 600) && (fonts[best].bold != fonts[i].bold || abs(fonts[i].px - want) < abs(fonts[best].px - want)))
			best = i;
	HANDLE h = obj_new(O_FONT);
	if (h) obj_get(h, 0)->font = &fonts[best];
	return h;
}
HANDLE CreateFont_(int px, int weight);
HANDLE CreateFont_(int px, int weight) { return make_font(-px, weight); }
W static HANDLE CreateFontA(int h, int w, int e, int o, int wt, u32 i, u32 u, u32 s, u32 cs, u32 op, u32 cp, u32 q, u32 pf, const char *n)
{
	(void)w, (void)e, (void)o, (void)i, (void)u, (void)s, (void)cs, (void)op, (void)cp, (void)q, (void)pf, (void)n;
	return make_font(h, wt);
}
W static HANDLE CreateFontIndirectA(const s32 *lf) { return make_font(lf[0], lf[4]); }
W static HANDLE GetStockObject(int i) { return stock(i); }
W static u32 GetDeviceCaps(HANDLE dc, int i)
{
	(void)dc;
	extern int screen_w, screen_h;
	switch (i) {
	case 2: return 1;
	case 8: return (u32)screen_w;
	case 10: return (u32)screen_h;
	case 12: return 16;
	case 14: return 1;
	case 24: return INVALID;
	case 88: case 90: return 96;
	}
	return 0;
}
W static HANDLE SelectObject(HANDLE dc, HANDLE h)
{
	struct dc *d = dc_get(dc);
	struct obj *o = obj_get(h, 0);
	HANDLE *p, was;
	if (!d || !o) return 0;
	if (o->kind == O_REGION) return 2;      /* (it stays what it was: a rectangle) */
	p = o->kind == O_PEN ? &d->pen : o->kind == O_BRUSH ? &d->brush : o->kind == O_FONT ? &d->font : &d->bitmap;
	was = *p;
	*p = h;
	if (o->kind == O_BITMAP) {
		d->s = o->s;
		d->clip = (struct rect){ 0, 0, o->s->w, o->s->h };
	}
	return was;
}
W static u32 SetBkMode(HANDLE dc, int m) { struct dc *d = dc_get(dc); u32 was = d && d->opaque ? 2 : 1; if (d) d->opaque = m == 2; return was; }
W static u32 SetBkColor(HANDLE dc, u32 c) { struct dc *d = dc_get(dc); u32 was = d ? d->back : 0; if (d) d->back = c & 0xFFFFFF; return was; }
W static u32 SetTextColor(HANDLE dc, u32 c) { struct dc *d = dc_get(dc); u32 was = d ? d->text : 0; if (d) d->text = c & 0xFFFFFF; return was; }
W static u32 GetTextExtentPoint32A(HANDLE dc, const char *s, int n, s32 *size)
{
	struct dc *d = dc_get(dc);
	const struct font *f = font_of(d ? d->font : 0);
	size[0] = text_width(f, s, n);
	size[1] = f->h;
	return 1;
}
W static u32 TextOutA(HANDLE dc, int x, int y, const char *s, int n) { struct dc *d = dc_get(dc); if (d) text_out(d, x, y, s, n, font_of(d->font)); return d != NULL; }
W static u32 PatBlt(HANDLE dc, int x, int y, int w, int h, u32 rop)
{
	struct dc *d = dc_get(dc);
	struct rect r = { x, y, x + w, y + h };
	if (!d) return 0;
	if (rop == 0x00000042) fill(d, x, y, x + w, y + h, 0);
	else if (rop == 0x00FF0062) fill(d, x, y, x + w, y + h, 0xFFFFFF);
	else if (rop == 0x00550009) {           /* invert */
		if (area(d, &r))
			for (int j = r.t; j < r.b; j++)
				for (int i = r.l; i < r.r; i++)
					d->s->px[j * d->s->w + i] ^= 0xFFFF;
	} else brush_fill(d, &r, d->brush);
	return 1;
}
W static HANDLE CreateCompatibleDC(HANDLE dc)
{
	(void)dc;
	static struct surf one;
	static u16 px;
	static HANDLE first;                    /* the bitmap every new one starts with: who selects another gets this back */
	one = (struct surf){ 1, 1, &px, { 0, 0, 0, 0 } };
	if (!first && (first = obj_new(O_BITMAP))) {
		struct obj *o = obj_get(first, 0);
		o->stock = o->mono = 1;
		o->s = &one;
	}
	HANDLE h = dc_new(&one, 0, 0, NULL);
	if (dc_get(h)) dc_get(h)->bitmap = first;
	return h;
}
W static u32 DeleteDC(HANDLE dc) { dc_free(dc); return 1; }

/* What STATIC shows, and buttons: a bitmap, stretched if need be */
void bitmap_draw(struct dc *d, int x, int y, HANDLE h, int w, int hh);
void bitmap_draw(struct dc *d, int x, int y, HANDLE h, int w, int hh)
{
	struct obj *b = obj_get(h, O_BITMAP);
	if (!b) return;
	if (!w) w = b->s->w;
	if (!hh) hh = b->s->h;
	struct rect a = { x, y, x + w, y + hh };
	if (!area(d, &a)) return;
	for (int j = a.t; j < a.b; j++)
		for (int i = a.l; i < a.r; i++)
			d->s->px[j * d->s->w + i] = b->s->px[(j - y - d->oy) * b->s->h / hh * b->s->w + (i - x - d->ox) * b->s->w / w];
}

/* An icon's or cursor's DIB: its colours above its mask, twice as high as it looks */
struct icon { int w, h; const u8 *dib; };
static struct icon icons[64];
HANDLE icon_load(const u8 *b, u32 size, int w, int h)
{
	(void)size, (void)w, (void)h;
	for (u32 i = 1; i < 64; i++)
		if (!icons[i].dib || icons[i].dib == b) {
			icons[i] = (struct icon){ (int)r32(b + 4), (int)r32(b + 8) / 2, b };
			return 0x3000 + i;
		}
	return 0;
}
int icon_blank(HANDLE h)                        /* nothing of it is to be seen: so a game hides the pointer that isn't its own */
{
	h -= 0x3000;
	if (h >= 64 || !icons[h].dib) return 0;
	const struct icon *c = &icons[h];
	const u8 *q = c->dib;
	int bpp = r16(q + 14), colors = bpp > 8 ? 0 : r32(q + 32) ? (int)r32(q + 32) : 1 << bpp;
	const u8 *bits = q + r32(q) + 4 * colors;
	int nb = (c->w * bpp + 31) / 32 * 4 * c->h, nm = (c->w + 31) / 32 * 4 * c->h;
	for (int i = 0; i < nb; i++) if (bits[i]) return 0;
	for (int i = 0; i < nm; i++) if (bits[nb + i] != 0xFF) return 0;
	return 1;
}
void icon_draw(struct dc *d, int x, int y, HANDLE h, int w, int hh)
{
	h -= 0x3000;
	if (h >= 64 || !icons[h].dib) return;
	const struct icon *c = &icons[h];
	const u8 *q = c->dib;
	int bpp = r16(q + 14), colors = bpp > 8 ? 0 : r32(q + 32) ? (int)r32(q + 32) : 1 << bpp;
	const u8 *bits = q + r32(q) + 4 * colors, *mask = bits + (c->w * bpp + 31) / 32 * 4 * c->h;
	int mrow = (c->w + 31) / 32 * 4;
	if (!w) w = c->w;
	if (!hh) hh = c->h;
	struct rect a = { x, y, x + w, y + hh };
	if (!area(d, &a)) return;
	for (int j = a.t; j < a.b; j++)
		for (int i = a.l; i < a.r; i++) {
			int u = (i - x - d->ox) * c->w / w, v = (j - y - d->oy) * c->h / hh;
			if (!(mask[(c->h - 1 - v) * mrow + u / 8] >> (7 - u % 8) & 1))
				d->s->px[j * d->s->w + i] = rgb565(dib_pixel(q, bits, u, v, c->h));
		}
}

#define F(n) { #n, n }
W static HANDLE CreateDCA(const char *drv, const char *dev, const char *port, const void *mode) { (void)drv, (void)dev, (void)port, (void)mode; return CreateCompatibleDC(0); }
W static u32 MoveToEx(HANDLE dc, int x, int y, s32 *was)
{
	struct dc *d = dc_get(dc);
	if (!d) return 0;
	if (was) was[0] = d->x, was[1] = d->y;
	d->x = x, d->y = y;
	return 1;
}
W static u32 LineTo(HANDLE dc, int x, int y)    /* one pixel wide, without its last one */
{
	struct dc *d = dc_get(dc);
	if (!d) return 0;
	struct obj *p = obj_get(d->pen, O_PEN);
	u32 c = p ? p->color : 0;
	int dx = abs(x - d->x), dy = -abs(y - d->y), sx = x > d->x ? 1 : -1, sy = y > d->y ? 1 : -1, e = dx + dy;
	while (d->x != x || d->y != y) {
		if (c != INVALID) fill(d, d->x, d->y, d->x + 1, d->y + 1, c);
		int e2 = 2 * e;
		if (e2 >= dy) e += dy, d->x += sx;
		if (e2 <= dx) e += dx, d->y += sy;
	}
	return 1;
}
W static u32 GetObjectA(HANDLE h, int n, void *to)
{
	struct obj *o = obj_get(h, 0);
	s32 b[15] = { 0 };
	int size = 0;
	if (!o) return 0;
	if (o->kind == O_BITMAP) {                      /* BITMAP */
		int bpp = o->dib ? r16(o->dib + 14) : o->mono ? 1 : 16;
		size = 24, b[1] = o->s->w, b[2] = o->s->h, b[3] = o->dib ? (o->s->w * bpp + 31) / 32 * 4 : (o->s->w * bpp + 15) / 16 * 2, b[4] = 1 | bpp << 16, b[5] = (s32)(u32)o->bits;
	} else if (o->kind == O_FONT) size = 60, b[0] = -o->font->px, b[4] = o->font->bold ? 700 : 400, strcpy((char *)(b + 7), "MS Sans Serif");
	else if (o->kind == O_BRUSH) size = 12, b[0] = o->color == INVALID ? 1 : 0, b[1] = (s32)o->color;
	else if (o->kind == O_PEN) size = 16, b[0] = o->color == INVALID ? 5 : 0, b[1] = 1, b[3] = (s32)o->color;
	if (!to) return (u32)size;
	if (n > size) n = size;
	memcpy(to, b, (size_t)n);
	return (u32)n;
}
W static u32 GetPixel(HANDLE dc, int x, int y)
{
	struct dc *d = dc_get(dc);
	if (!d) return INVALID;
	struct obj *b = obj_get(d->bitmap, O_BITMAP);
	if (b && b->dib) dib_in(b, y, y + 1);
	x += d->ox, y += d->oy;
	if (x < d->clip.l || x >= d->clip.r || y < d->clip.t || y >= d->clip.b) return INVALID;
	u32 v = d->s->px[y * d->s->w + x], r = v >> 11, g = v >> 5 & 63, bl = v & 31;
	return (bl << 3 | bl >> 2) << 16 | (g << 2 | g >> 4) << 8 | (r << 3 | r >> 2);
}
W static HANDLE CreateCompatibleBitmap(HANDLE dc, int w, int h) { (void)dc; return CreateBitmap(w, h, 1, 16, NULL); }
W static u32 StretchBlt(HANDLE to, int x, int y, int w, int h, HANDLE from, int sx, int sy, int sw, int sh, u32 rop)
{
	struct dc *d = dc_get(to), *s = dc_get(from);
	struct rect r = { x, y, x + w, y + h };
	if (w == sw && h == sh) return BitBlt(to, x, y, w, h, from, sx, sy, rop);
	if (!d || !s || w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return 0;       /* (no mirroring) */
	struct obj *b = obj_get(s->bitmap, O_BITMAP);
	if (b && b->dib) dib_in(b, sy, sy + sh);
	if (!area(d, &r)) return 1;
	for (int j = r.t; j < r.b; j++) {
		int v = sy + s->oy + (j - d->oy - y) * sh / h;
		if (v < 0 || v >= s->s->h) continue;
		for (int i = r.l; i < r.r; i++) {
			int u = sx + s->ox + (i - d->ox - x) * sw / w;
			if (u >= 0 && u < s->s->w) d->s->px[j * d->s->w + i] = s->s->px[v * s->s->w + u];
		}
	}
	return 1;
}
W static HANDLE ExtCreateRegion(const void *x, u32 n, const void *data) { (void)x, (void)n, (void)data; return obj_new(O_REGION); }
W static u32 DPtoLP(HANDLE dc, void *p, int n) { (void)dc, (void)p, (void)n; return 1; }       /* a pixel is a pixel */
W static u32 GetTextExtentExPointA(HANDLE dc, const char *s, int n, int most, s32 *fit, s32 *dx, s32 *size)
{
	struct dc *d = dc_get(dc);
	const struct font *f = font_of(d ? d->font : 0);
	int k = 0;
	for (int i = 1; i <= n; i++) {
		int w = text_width(f, s, i);
		if (dx && (!fit || w <= most)) dx[i - 1] = w;
		if (w <= most) k = i;
	}
	if (fit) *fit = k;
	return GetTextExtentPoint32A(dc, s, n, size);
}
W static int StretchDIBits(HANDLE dc, int x, int y, int w, int h, int sx, int sy, int sw, int sh, const u8 *bits, const u8 *info, u32 use, u32 rop)
{
	struct dc *d = dc_get(dc);
	struct rect r = { x, y, x + w, y + h };
	int W_ = (int)r32(info + 4), H = abs((int)r32(info + 8));
	(void)use, (void)rop;
	if (!d || w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return 0;
	if (!area(d, &r)) return sh;
	for (int j = r.t; j < r.b; j++) {
		int v = H - sy - sh + (j - d->oy - y) * sh / h;         /* (its 0 is at the bottom) */
		if (v < 0 || v >= H) continue;
		for (int i = r.l; i < r.r; i++) {
			int u = sx + (i - d->ox - x) * sw / w;
			if (u >= 0 && u < W_) d->s->px[j * d->s->w + i] = rgb565(dib_pixel(info, bits, u, v, H));
		}
	}
	return sh;
}
W static int SetDIBitsToDevice(HANDLE dc, int x, int y, u32 w, u32 h, int sx, int sy, u32 first, u32 lines, const u8 *bits, const u8 *info, u32 use)
{
	(void)first;
	return StretchDIBits(dc, x, y, (int)w, (int)h, sx, sy, (int)w, (int)h, bits, info, use, 0x00CC0020) ? (int)lines : 0;
}
W static HANDLE CreatePalette(const void *p) { (void)p; return obj_new(O_REGION); }     /* (65536 colours need none) */
W static HANDLE SelectPalette(HANDLE dc, HANDLE p, u32 back) { (void)dc, (void)back; return p; }
W static u32 RealizePalette(HANDLE dc) { (void)dc; return 0; }
W static u32 SetStretchBltMode(HANDLE dc, u32 m) { (void)dc, (void)m; return 1; }
W static u32 CreateScalableFontResourceA(u32 a, const char *b, const char *c, const char *d) { (void)a, (void)b, (void)c, (void)d; return 0; }
W static u32 AddFontResourceA(const char *n) { (void)n; return 1; }
W static u32 Rectangle(HANDLE dc, int l, int t, int r, int b)
{
	struct dc *d = dc_get(dc);
	struct rect in = { l + 1, t + 1, r - 1, b - 1 };
	if (!d) return 0;
	brush_fill(d, &in, d->brush);
	struct obj *p = obj_get(d->pen, O_PEN);
	u32 c = p ? p->color : 0;
	if (c != INVALID) fill(d, l, t, r, t + 1, c), fill(d, l, b - 1, r, b, c), fill(d, l, t, l + 1, b, c), fill(d, r - 1, t, r, b, c);
	return 1;
}
/* Contexts put aside, eight deep for all */
static struct { HANDLE dc; struct dc d; } saved[8];
static int nsaved;
W static int SaveDC(HANDLE dc)
{
	struct dc *d = dc_get(dc);
	if (!d || nsaved == 8) return 0;
	saved[nsaved].dc = dc, saved[nsaved].d = *d;
	int level = 0;
	for (int i = 0; i <= nsaved; i++) level += saved[i].dc == dc;
	nsaved++;
	return level;
}
W static u32 RestoreDC(HANDLE dc, int level)
{
	struct dc *d = dc_get(dc);
	int have = 0, k = -1;
	for (int i = 0; i < nsaved; i++) have += saved[i].dc == dc;
	if (level < 0) level = have + 1 + level;
	if (!d || level < 1 || level > have) return 0;
	for (int i = 0, n = 0; i < nsaved; i++) if (saved[i].dc == dc && ++n == level) { k = i; break; }
	*d = saved[k].d;
	int o = 0;
	for (int i = 0; i < nsaved; i++) if (i < k || saved[i].dc != dc) saved[o++] = saved[i];
	nsaved = o;
	return 1;
}
W static HANDLE CreateRectRgn(int l, int t, int r, int b) { HANDLE h = obj_new(O_REGION); if (h) obj_get(h, 0)->rgn = (struct rect){ l, t, r, b }; return h; }
W static HANDLE CreateRectRgnIndirect(const struct rect *r) { return CreateRectRgn(r->l, r->t, r->r, r->b); }
W static u32 SetRectRgn(HANDLE h, int l, int t, int r, int b) { struct obj *o = obj_get(h, O_REGION); if (o) o->rgn = (struct rect){ l, t, r, b }; return o != NULL; }
W static u32 GetRgnBox(HANDLE h, struct rect *r) { struct obj *o = obj_get(h, O_REGION); if (!o) return 0; *r = o->rgn; return 2; }
W static u32 SelectClipRgn(HANDLE dc, HANDLE h)
{
	struct dc *d = dc_get(dc);
	struct obj *o = obj_get(h, O_REGION);
	if (!d) return 0;
	if (!d->whole.r && !d->whole.b) d->whole = d->clip;     /* what it may draw on at all */
	d->clip = d->whole;
	if (o) {
		struct rect r = { o->rgn.l + d->ox, o->rgn.t + d->oy, o->rgn.r + d->ox, o->rgn.b + d->oy };
		if (!rect_and(&d->clip, &r)) { d->clip = (struct rect){ 0, 0, 0, 0 }; return 1; }
	}
	return 2;
}
W static u32 IntersectClipRect(HANDLE dc, int l, int t, int r, int b)
{
	struct dc *d = dc_get(dc);
	if (!d) return 0;
	struct rect a = { l + d->ox, t + d->oy, r + d->ox, b + d->oy };
	if (!d->whole.r && !d->whole.b) d->whole = d->clip;
	if (!rect_and(&d->clip, &a)) { d->clip = (struct rect){ 0, 0, 0, 0 }; return 1; }
	return 2;
}
W static u32 GetClipBox(HANDLE dc, struct rect *r)
{
	struct dc *d = dc_get(dc);
	if (!d) return 0;
	*r = (struct rect){ d->clip.l - d->ox, d->clip.t - d->oy, d->clip.r - d->ox, d->clip.b - d->oy };
	return 2;
}
W static u32 GetSystemPaletteEntries(HANDLE dc, u32 a, u32 n, void *to) { (void)dc, (void)a; if (to) memset(to, 0, 4 * n); return 0; }
W static u32 GetSystemPaletteUse(HANDLE dc) { (void)dc; return 1; }
W static u32 GetNearestPaletteIndex(HANDLE p, u32 c) { (void)p, (void)c; return 0; }
W static u32 GetNearestColor(HANDLE dc, u32 c) { (void)dc; return c & 0xFFFFFF; }
W static u32 UnrealizeObject(HANDLE h) { (void)h; return 1; }
W static u32 SetBrushOrgEx(HANDLE dc, int x, int y, s32 *was) { (void)dc, (void)x, (void)y; if (was) was[0] = was[1] = 0; return 1; }
W static u32 SetPixel(HANDLE dc, int x, int y, u32 c) { struct dc *d = dc_get(dc); if (!d) return INVALID; fill(d, x, y, x + 1, y + 1, c); return c & 0xFFFFFF; }
/* Pictures as a list of drawing calls, and scales other than a pixel a pixel: not yet */
W static u32 meta1(u32 a) { (void)a; return 1; }
W static u32 meta2(u32 a, u32 b) { (void)a, (void)b; return 1; }
W static u32 scale4(HANDLE dc, int x, int y, s32 *was) { (void)dc, (void)x, (void)y; if (was) was[0] = was[1] = 0; return 1; }
W static u32 ExcludeClipRect(HANDLE dc, int l, int t, int r, int b) { (void)dc, (void)l, (void)t, (void)r, (void)b; return 2; }
W static u32 enum_fonts(HANDLE dc, const char *face, u32 fn, u32 lp) { (void)dc, (void)face, (void)fn, (void)lp; return 1; }
W static int GetDIBits(HANDLE dc, HANDLE h, u32 from, u32 lines, u8 *bits, u8 *info, u32 use)
{
	struct obj *o = obj_get(h, O_BITMAP);
	(void)dc, (void)use;
	if (!o || !info) return 0;
	int w = o->s->w, hh = o->s->h, bpp = r16(info + 14);
	if (!bits || !bpp) {                            /* only a question: how large? */
		u32 *i = (u32 *)(void *)info;
		i[1] = (u32)w, i[2] = (u32)hh, i[3] = 1 | 24u << 16, i[4] = 0, i[5] = (u32)((w * 3 + 3) / 4 * 4 * hh);
		return hh;
	}
	if (bpp != 24 && bpp != 32 && bpp != 16) return 0;
	if (o->dib) dib_in(o, 0, hh);
	int row = (w * bpp + 31) / 32 * 4, up = (int)r32(info + 8) > 0, n = 0;
	for (u32 k = 0; k < lines && (int)(from + k) < hh; k++, n++) {
		const u16 *p = o->s->px + (up ? hh - 1 - (int)(from + k) : (int)(from + k)) * w;
		u8 *q = bits + (int)k * row;
		for (int x = 0; x < w; x++) {
			u32 v = p[x];
			if (bpp == 16) { u32 z = (v >> 1 & 0x7FE0) | (v & 31); q[2 * x] = (u8)z, q[2 * x + 1] = (u8)(z >> 8); continue; }
			u8 *t = q + x * bpp / 8;
			t[0] = (u8)((v & 31) << 3), t[1] = (u8)((v >> 5 & 63) << 2), t[2] = (u8)(v >> 11 << 3);
			if (bpp == 32) t[3] = 0;
		}
	}
	return n;
}
/* OpenGL's part of GDI is the driver's own: OPENGL32.DLL, the one the game brings (3dfx's for GLQuake) */
static u32 wgl(const char *name)
{
	for (struct module *m = modules; m; m = m->next) {
		const char *b = strrchr(m->path, '\\');
		if (!strcasecmp(b ? b + 1 : m->path, "OPENGL32.DLL"))
			return proc_addr(m, name);
	}
	return 0;
}
W static u32 SwapBuffers(u32 dc) { u32 f = wgl("wglSwapBuffers"); return f ? ((u32 (W *)(u32))f)(dc) : 0; }
W static u32 ChoosePixelFormat(u32 dc, const void *p) { u32 f = wgl("wglChoosePixelFormat"); return f ? ((u32 (W *)(u32, const void *))f)(dc, p) : 0; }
W static u32 SetPixelFormat(u32 dc, u32 n, const void *p) { u32 f = wgl("wglSetPixelFormat"); return f ? ((u32 (W *)(u32, u32, const void *))f)(dc, n, p) : 0; }
W static u32 GetPixelFormat(u32 dc) { u32 f = wgl("wglGetPixelFormat"); return f ? ((u32 (W *)(u32))f)(dc) : 0; }
W static u32 DescribePixelFormat(u32 dc, u32 n, u32 size, void *p) { u32 f = wgl("wglDescribePixelFormat"); return f ? ((u32 (W *)(u32, u32, u32, void *))f)(dc, n, size, p) : 0; }

W static u32 SetSystemPaletteUse(u32 dc, u32 n) { (void)dc, (void)n; return 1; }
W static u32 SetDIBColorTable(HANDLE dc, u32 first, u32 n, const u32 *c)
{
	struct dc *d = dc_get(dc);
	struct obj *b = d ? obj_get(d->bitmap, O_BITMAP) : NULL;
	if (!b || !b->dib || r16(b->dib + 14) > 8) return 0;
	for (u32 i = 0; i < n && first + i < 1u << r16(b->dib + 14); i++) memcpy(b->dib + r32(b->dib) + 4 * (first + i), c + i, 4);
	return n;
}
W static u32 GetDIBColorTable(u32 dc, u32 a, u32 n, void *to) { (void)dc, (void)a, (void)n, (void)to; return 0; }       /* (16 bits a pixel have none) */

struct fn gdi32_fns[] = {
	F(SetSystemPaletteUse), F(GetDIBColorTable), F(SetDIBColorTable), { "GetPaletteEntries", GetDIBColorTable }, F(SwapBuffers), F(ChoosePixelFormat), F(SetPixelFormat), F(GetPixelFormat), F(DescribePixelFormat),
	F(GetDIBits),
	F(SetPixel), F(ExcludeClipRect), { "DeleteMetaFile", meta1 }, { "PlayMetaFile", meta2 }, { "SetMetaFileBitsEx", meta2 }, { "SetMapMode", meta2 }, { "SetViewportExtEx", scale4 }, { "SetViewportOrgEx", scale4 }, { "SetWindowOrgEx", scale4 }, { "SetWindowExtEx", scale4 }, { "EnumFontsA", enum_fonts }, { "EnumFontFamiliesA", enum_fonts },
	F(SaveDC), F(RestoreDC), F(CreateRectRgn), F(CreateRectRgnIndirect), F(SetRectRgn), F(GetRgnBox), F(SelectClipRgn), F(IntersectClipRect), F(GetClipBox), F(GetSystemPaletteEntries), F(GetSystemPaletteUse), F(GetNearestPaletteIndex), F(GetNearestColor), F(UnrealizeObject), F(SetBrushOrgEx),
	F(StretchDIBits), F(SetDIBitsToDevice), F(CreatePalette), F(SelectPalette), F(RealizePalette), F(SetStretchBltMode), F(CreateScalableFontResourceA), F(AddFontResourceA), F(Rectangle),
	F(GetPixel), F(CreateCompatibleBitmap), F(StretchBlt), F(ExtCreateRegion), F(DPtoLP), F(GetTextExtentExPointA), { "GetTextExtentPointA", GetTextExtentPoint32A }, { "LPtoDP", DPtoLP },
	F(MoveToEx), F(LineTo), F(GetObjectA), F(GetBkColor), F(SetTextAlign), F(GetTextAlign), F(ExtTextOutA), F(GetTextMetricsA), F(CreateDCA),
	F(CreateBitmap), F(CreateDIBitmap), F(CreateDIBSection), F(BitBlt), F(CreatePatternBrush), F(CreateSolidBrush), F(CreatePen), F(DeleteObject), F(CreateFontA), { "CreateFontW", CreateFontA }, F(CreateFontIndirectA), F(GetStockObject),
	F(GetDeviceCaps), F(SelectObject), F(SetBkMode), F(SetBkColor), F(SetTextColor), F(GetTextExtentPoint32A), F(TextOutA), F(PatBlt), F(CreateCompatibleDC), F(DeleteDC),
};
const int gdi32_n = sizeof gdi32_fns / sizeof *gdi32_fns;
