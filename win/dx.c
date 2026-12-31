/* DirectX, as far as games of about 1997 want it: DirectDraw on the kernel's screen of 640 by 480 in 256 colours,
 * DirectSound as a mixer for the sound output, DirectInput on the raw keyboard and mouse. Interfaces of COM: an object
 * begins with the address of a table of its functions. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "user.h"
#define F(n) { #n, n }
#define E_NOTIMPL_ 0x80004001u
#define E_NOIFACE 0x80004002u
#define E_BADARG 0x80070057u
#define E_NOMEM 0x8007000Eu
#define T(f) (const void *)(f)

struct com { const void *const *v; u32 refs; };
W static u32 com_addref(struct com *o) { return ++o->refs; }
W static u32 ni2(void *o, u32 a) { (void)o, (void)a; return E_NOTIMPL_; }
W static u32 ni3(void *o, u32 a, u32 b) { (void)o, (void)a, (void)b; return E_NOTIMPL_; }
W static u32 ni4(void *o, u32 a, u32 b, u32 c) { (void)o, (void)a, (void)b, (void)c; return E_NOTIMPL_; }
W static u32 ni5(void *o, u32 a, u32 b, u32 c, u32 d) { (void)o, (void)a, (void)b, (void)c, (void)d; return E_NOTIMPL_; }
W static u32 ni6(void *o, u32 a, u32 b, u32 c, u32 d, u32 e) { (void)o, (void)a, (void)b, (void)c, (void)d, (void)e; return E_NOTIMPL_; }
W static u32 ok_1(void *o) { (void)o; return 0; }
W static u32 ok_2(void *o, u32 a) { (void)o, (void)a; return 0; }
W static u32 ok_3(void *o, u32 a, u32 b) { (void)o, (void)a, (void)b; return 0; }
W static u32 ok_4(void *o, u32 a, u32 b, u32 c) { (void)o, (void)a, (void)b, (void)c; return 0; }
static u32 r32(const u8 *p) { return *(const u32 *)(const void *)p; }
static u16 r16(const u8 *p) { return *(const u16 *)(const void *)p; }
static u32 g1(const void *g) { return *(const u32 *)g; }       /* the first part of a GUID is enough to tell them apart */

/* ---- DirectDraw ------------------------------------------------------------------------------- */
#define DDERR(n) (0x88760000u + (n))
struct pal { struct com c; u32 e[256]; };       /* 00RRGGBB */
struct surface {
	struct com c;
	int w, h, bpp, pitch, primary;
	u8 *px;
	struct surface *back;                   /* its chain; the last has none */
	struct pal *pal;
	u32 key, caps;
	int keyed, locked;
};
static struct { int on, w, h, bpp, ox, oy; u8 *fb; int pitch; struct surface *front; } dd;
int dx_screen;                                  /* the screen is DirectDraw's (user32.c: keys and mouse are taken directly) */

static void dd_colours(const struct pal *p, u32 from, u32 n)
{
	for (u32 i = from; dd.on && dd.bpp == 8 && i < from + n && i < 256; i++) (void)trap_14_wll(0x560A, 8L, (long)(i << 24 | p->e[i]));
}
/* The screen in the game's mode; 0: not to be had (or the 3dfx card shows its own picture just now) */
static int dd_take(void)
{
	long s[5];
	static long times;
	long t = trap_14_wllll(0x560C, 3L, 0L, 0L, 0L);
	if (t & 1) return 0;
	if (dd.on && (trap_14_wll(0x560A, 0L, 0L) & 2)) {
		if (t == times) return 1;
		times = t;                              /* the 3dfx card was in use: the mode is back, its colours and the picture are not */
		if (dd.front && dd.front->pal) dd_colours(dd.front->pal, 0, 256);
		return 2;
	}
	times = t;
	if (!trap_14_wll(0x560A, dd.bpp == 8 ? 3L : 1L, 0L)) return 0;
	if (!trap_14_wl(0x5604, (long)s)) { (void)trap_14_wll(0x560A, 2L, 0L); return 0; }
	dd.fb = (u8 *)s[0], dd.pitch = (int)s[3];
	int w = (int)s[1], h = (int)s[2];
	dd.ox = w > dd.w ? (w - dd.w) / 2 : 0, dd.oy = h > dd.h ? (h - dd.h) / 2 : 0;
	memset(dd.fb, 0, (size_t)(dd.pitch * h));
	dd.on = dx_screen = 1;
	if (dd.front && dd.front->pal) dd_colours(dd.front->pal, 0, 256);
	return 2;
}
static void dd_leave(void)
{
	if (dd.on) (void)trap_14_wll(0x560A, 2L, 0L);
	dd.on = dx_screen = 0;
}
/* Windows's arrow, which many games rely on: drawn over the picture on the screen only */
static struct { int x, y, on; } arrow;
static void dd_arrow(void)
{
	static const u16 white[19] = { 0, 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7E00, 0x7F00, 0x7F80, 0x7C00, 0x6C00, 0x4600, 0x0600, 0x0300, 0x0300, 0x0180, 0x0180, 0, 0 };
	static const u16 all[19] = { 0x8000, 0xC000, 0xE000, 0xF000, 0xF800, 0xFC00, 0xFE00, 0xFF00, 0xFF80, 0xFFC0, 0xFE00, 0xEF00, 0xCF00, 0x8780, 0x0780, 0x03C0, 0x03C0, 0x0180, 0 };
	struct surface *s = dd.front;
	if (!arrow.on || !s || !dd.on) return;
	u32 w = 0xFFFF, k = 0;
	if (dd.bpp == 8 && s->pal) {                    /* the lightest and the darkest there are */
		int hi = -1, lo = 999;
		for (u32 i = 0; i < 256; i++) {
			u32 c = s->pal->e[i];
			int l = (int)((c >> 16) + (c >> 8 & 255) + (c & 255));
			if (l > hi) hi = l, w = i;
			if (l < lo) lo = l, k = i;
		}
	}
	for (int j = 0; j < 19; j++)
		for (int i = 0; i < 12; i++) {
			int x = arrow.x + i, y = arrow.y + j;
			if (!(all[j] << i & 0x8000) || x < 0 || y < 0 || x >= dd.w || y >= dd.h) continue;
			u8 *p = dd.fb + (y + dd.oy) * dd.pitch + (x + dd.ox) * dd.bpp / 8;
			u32 c = white[j] << i & 0x8000 ? w : k;
			if (dd.bpp == 8) *p = (u8)c; else *(u16 *)(void *)p = (u16)c;
		}
}
static void dd_show(const struct rect *r)
{
	struct surface *s = dd.front;
	int k = s && dd.w ? dd_take() : 0;
	if (!k) return;
	if (k == 2) r = NULL;                           /* everything */
	struct rect a = { 0, 0, s->w < dd.w ? s->w : dd.w, s->h < dd.h ? s->h : dd.h };
	if (r && !rect_and(&a, r)) return;
	int b = s->bpp / 8;
	for (int y = a.t; y < a.b; y++)
		memcpy(dd.fb + (y + dd.oy) * dd.pitch + (a.l + dd.ox) * b, s->px + y * s->pitch + a.l * b, (size_t)((a.r - a.l) * b));
	if (arrow.on && a.l < arrow.x + 12 && a.r > arrow.x && a.t < arrow.y + 19 && a.b > arrow.y) dd_arrow();
}
void dx_arrow(int x, int y, int on);            /* user32.c: the pointer is here now */
void dx_arrow(int x, int y, int on)
{
	if (!dd.on || (x == arrow.x && y == arrow.y && on == arrow.on)) { arrow.x = x, arrow.y = y, arrow.on = on; return; }
	struct rect was = { arrow.x, arrow.y, arrow.x + 12, arrow.y + 19 };
	int had = arrow.on;
	arrow.on = 0;
	if (had) dd_show(&was);
	arrow.x = x, arrow.y = y, arrow.on = on;
	if (!(trap_14_wllll(0x560C, 3L, 0L, 0L, 0L) & 1)) dd_arrow();
}

W static u32 pal_qi(void *o, const void *g, void **to) { (void)g; com_addref(o); *to = o; return 0; }
W static u32 pal_release(struct pal *p) { u32 n = --p->c.refs; if (!n) free(p); return n; }
W static u32 pal_caps(void *o, u32 *c) { (void)o; *c = 4 | 64; return 0; }
W static u32 pal_get(struct pal *p, u32 f, u32 from, u32 n, u8 *e)
{
	(void)f;
	for (u32 i = 0; i < n && from + i < 256; i++, e += 4) e[0] = (u8)(p->e[from + i] >> 16), e[1] = (u8)(p->e[from + i] >> 8), e[2] = (u8)p->e[from + i], e[3] = 0;
	return 0;
}
W static u32 pal_set(struct pal *p, u32 f, u32 from, u32 n, const u8 *e)
{
	(void)f;
	for (u32 i = 0; i < n && from + i < 256; i++, e += 4) p->e[from + i] = (u32)e[0] << 16 | (u32)e[1] << 8 | e[2];
	if (dd.front && dd.front->pal == p) dd_colours(p, from, n);
	return 0;
}
static const void *const pal_v[] = { T(pal_qi), T(com_addref), T(pal_release), T(pal_caps), T(pal_get), T(ni4), T(pal_set) };

W static u32 clip_release(struct com *c) { u32 n = --c->refs; if (!n) free(c); return n; }
static const void *const clip_v[] = { T(pal_qi), T(com_addref), T(clip_release), T(ni4), T(ni2), T(ok_3), T(ni2), T(ok_3), T(ok_3) };

static const void *const surf_v[];
static struct surface *surface_new(int w, int h, int bpp, u32 caps)
{
	struct surface *s = calloc(1, sizeof *s);
	if (!s) return NULL;
	*s = (struct surface){ .c = { surf_v, 1 }, .w = w, .h = h, .bpp = bpp, .pitch = (w * bpp / 8 + 7) & ~7, .caps = caps };
	if (!(s->px = calloc(1, (size_t)(s->pitch * h) + 16))) { free(s); return NULL; }
	return s;
}
static void put32(u8 *p, u32 at, u32 v) { *(u32 *)(void *)(p + at) = v; }
static void pixfmt(u8 *p, int bpp)
{
	put32(p, 0, 32), put32(p, 4, bpp == 8 ? 0x60 : 0x40), put32(p, 8, 0), put32(p, 12, (u32)bpp);
	put32(p, 16, bpp == 16 ? 0xF800 : 0), put32(p, 20, bpp == 16 ? 0x7E0 : 0), put32(p, 24, bpp == 16 ? 0x1F : 0), put32(p, 28, 0);
}
static void surf_desc(struct surface *s, u8 *d)
{
	u32 size = r32(d);
	memset(d + 4, 0, size > 124 ? 104 : size - 4);
	put32(d, 4, 1 | 2 | 4 | 8 | 0x1000), put32(d, 8, (u32)s->h), put32(d, 12, (u32)s->w), put32(d, 16, (u32)s->pitch);
	pixfmt(d + 72, s->bpp);
	put32(d, 104, s->caps);
}
W static u32 surf_release(struct surface *s)
{
	u32 n = --s->c.refs;
	if (n) return n;
	if (dd.front == s) dd.front = NULL;
	for (struct surface *b = s->primary || s->caps & 0x10 ? s->back : NULL; b;) {
		struct surface *x = b->back;
		if (!--b->c.refs) free(b->px), free(b);
		b = x;
	}
	free(s->px), free(s);
	return 0;
}
static void span(u8 *to, const u8 *from, int n, int b, int keyed, u32 key)
{
	if (!keyed) memmove(to, from, (size_t)(n * b));
	else if (b == 1) { for (int i = 0; i < n; i++) if (from[i] != (u8)key) to[i] = from[i]; }
	else for (int i = 0; i < n; i++) if (((const u16 *)(const void *)from)[i] != (u16)key) ((u16 *)(void *)to)[i] = ((const u16 *)(const void *)from)[i];
}
static u32 blt(struct surface *d, const struct rect *dr, struct surface *s, const struct rect *sr, int keyed, u32 key)
{
	struct rect a = dr ? *dr : (struct rect){ 0, 0, d->w, d->h }, f = sr ? *sr : (struct rect){ 0, 0, s->w, s->h };
	int w = a.r - a.l, h = a.b - a.t, sw = f.r - f.l, sh = f.b - f.t, b = d->bpp / 8;
	if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return DDERR(150);
	if (s->bpp != d->bpp) return E_NOTIMPL_;
	struct rect c = a, all = { 0, 0, d->w, d->h };
	if (!rect_and(&c, &all)) return 0;
	int up = s == d && a.t > f.t;                   /* overlapping: from the bottom */
	for (int k = 0; k < c.b - c.t; k++) {
		int y = up ? c.b - 1 - k : c.t + k, v = f.t + (sh == h ? y - a.t : (y - a.t) * sh / h);
		if (v < 0 || v >= s->h) continue;
		u8 *to = d->px + y * d->pitch;
		const u8 *from = s->px + v * s->pitch;
		if (sw == w) {
			int x = c.l, u = f.l + c.l - a.l, n = c.r - c.l;
			if (u < 0) x -= u, n += u, u = 0;
			if (u + n > s->w) n = s->w - u;
			if (n > 0) span(to + x * b, from + u * b, n, b, keyed, key);
		} else for (int x = c.l; x < c.r; x++) {
			int u = f.l + (x - a.l) * sw / w;
			if (u >= 0 && u < s->w) span(to + x * b, from + u * b, 1, b, keyed, key);
		}
	}
	if (d == dd.front) dd_show(&c);
	return 0;
}
W static u32 surf_blt(struct surface *d, const struct rect *dr, struct surface *s, const struct rect *sr, u32 how, const u8 *fx)
{
	if (how & 0x400) {                              /* one colour */
		struct rect a = { 0, 0, d->w, d->h };
		u32 c = r32(fx + 80);
		if (dr && !rect_and(&a, dr)) return 0;
		for (int y = a.t; y < a.b; y++) {
			u8 *p = d->px + y * d->pitch;
			if (d->bpp == 8) memset(p + a.l, (int)c, (size_t)(a.r - a.l));
			else for (int x = a.l; x < a.r; x++) ((u16 *)(void *)p)[x] = (u16)c;
		}
		if (d == dd.front) dd_show(&a);
		return 0;
	}
	if (!s) return E_NOTIMPL_;
	return blt(d, dr, s, sr, how & 0x18000 && (how & 0x10000 || s->keyed), how & 0x10000 && fx ? r32(fx + 92) : s->key);
}
W static u32 surf_bltfast(struct surface *d, int x, int y, struct surface *s, const struct rect *sr, u32 how)
{
	struct rect f = sr ? *sr : (struct rect){ 0, 0, s->w, s->h }, a = { x, y, x + f.r - f.l, y + f.b - f.t };
	return blt(d, &a, s, &f, how & 1 && s->keyed, s->key);
}
W static u32 surf_flip(struct surface *s, struct surface *to, u32 how)
{
	(void)how;
	struct surface *b = to ? to : s->back;
	if (!b) return DDERR(580);                      /* not flippable */
	u8 *p = s->px;                                  /* the pictures go round, the objects stay */
	if (to) s->px = b->px, b->px = p;
	else { struct surface *q = s; for (; q->back; q = q->back) q->px = q->back->px; q->px = p; }
	if (s == dd.front) dd_show(NULL);
	return 0;
}
W static u32 surf_lock(struct surface *s, const struct rect *r, u8 *d, u32 how, u32 ev)
{
	(void)how, (void)ev;
	surf_desc(s, d);
	put32(d, 4, r32(d + 4) | 0x800);
	put32(d, 36, (u32)(s->px + (r ? r->t * s->pitch + r->l * s->bpp / 8 : 0)));
	s->locked = 1;
	return 0;
}
W static u32 surf_unlock(struct surface *s, void *p) { (void)p; if (s->locked && s == dd.front) dd_show(NULL); s->locked = 0; return 0; }
W static u32 surf_attached(struct surface *s, const u32 *caps, struct surface **to)
{
	(void)caps;
	if (!s->back) return DDERR(255);
	*to = s->back, s->back->c.refs++;
	return 0;
}
W static u32 surf_getdesc(struct surface *s, u8 *d) { surf_desc(s, d); return 0; }
W static u32 surf_getfmt(struct surface *s, u8 *p) { pixfmt(p, s->bpp); return 0; }
W static u32 surf_getcaps(struct surface *s, u32 *c) { *c = s->caps; return 0; }
W static u32 surf_setpal(struct surface *s, struct pal *p)
{
	if (p) p->c.refs++;
	if (s->pal) pal_release(s->pal);
	s->pal = p;
	if (p && s == dd.front) dd_colours(p, 0, 256);
	return 0;
}
W static u32 surf_getpal(struct surface *s, struct pal **p) { if (!s->pal) return DDERR(572); *p = s->pal, s->pal->c.refs++; return 0; }
W static u32 surf_setkey(struct surface *s, u32 how, const u32 *k) { if (how & 8) { s->keyed = k != NULL; if (k) s->key = k[0]; } return 0; }
W static u32 surf_getkey(struct surface *s, u32 how, u32 *k) { (void)how; if (!s->keyed) return DDERR(215); k[0] = k[1] = s->key; return 0; }
W static u32 surf_qi(struct surface *s, const void *g, void **to)
{
	switch (g1(g)) {                                /* IUnknown, IDirectDrawSurface, 2, 3, 4 */
	case 0: case 0x6C14DB81: case 0x57805885: case 0xDA044E00: case 0x0B2B8630: s->c.refs++; *to = s; return 0;
	}
	*to = NULL;
	return E_NOIFACE;
}
static const void *const surf_v[] = {
	T(surf_qi), T(com_addref), T(surf_release), T(ok_2), T(ok_2), T(surf_blt), T(ni4), T(surf_bltfast), T(ok_3), T(ni3), T(ni4), T(surf_flip),
	T(surf_attached), T(ok_2), T(surf_getcaps), T(ni2), T(surf_getkey), T(ni2), T(ok_2), T(ni3), T(surf_getpal), T(surf_getfmt), T(surf_getdesc),
	T(ni3), T(ok_1), T(surf_lock), T(ni2), T(ok_1), T(ok_2), T(surf_setkey), T(ni3), T(surf_setpal), T(surf_unlock), T(ni6), T(ni2), T(ni3),
	T(ni2), T(ok_2), T(ok_2), T(ni3), T(ni5), T(ni4), T(ni2), T(ok_2), T(ok_1)
};

W static u32 dd_release(struct com *o) { u32 n = o->refs ? --o->refs : 0; if (!n) dd_leave(); return n; }
W static u32 dd_clipper(void *o, u32 f, struct com **to, void *x)
{
	(void)o, (void)f, (void)x;
	struct com *c = calloc(1, sizeof *c);
	if (!c) return E_NOMEM;
	*c = (struct com){ clip_v, 1 };
	*to = c;
	return 0;
}
W static u32 dd_palette(void *o, u32 f, const u8 *e, struct pal **to, void *x)
{
	(void)o, (void)f, (void)x;
	struct pal *p = calloc(1, sizeof *p);
	if (!p) return E_NOMEM;
	p->c = (struct com){ pal_v, 1 };
	if (e) (void)pal_set(p, 0, 0, 256, e);
	*to = p;
	return 0;
}
W static u32 dd_surface(void *o, const u8 *d, struct surface **to, void *x)
{
	(void)o, (void)x;
	u32 has = r32(d + 4), caps = has & 1 ? r32(d + 104) : 0;
	int bpp = dd.bpp ? dd.bpp : 8;
	if (caps & 0x200) {                             /* the primary one, with its back buffers */
		struct surface *s = surface_new(dd.w ? dd.w : 640, dd.h ? dd.h : 480, bpp, caps | 0x4000), *l = s;
		if (!s) return E_NOMEM;
		s->primary = 1;
		for (u32 i = has & 0x20 ? r32(d + 20) : 0; i; i--) {
			if (!(l->back = surface_new(s->w, s->h, bpp, 0x4 | 0x10 | 0x4000))) return E_NOMEM;
			l = l->back;
		}
		dd.front = *to = s;
		return 0;
	}
	if (caps & 0x20000) return DDERR(20) + 0;       /* no z buffers here: 3D is Glide's */
	if (has & 0x1000 && r32(d + 72 + 4) & 0x40) bpp = (int)r32(d + 72 + 12);
	else if (has & 0x1000 && r32(d + 72 + 4) & 0x20) bpp = 8;
	if (bpp != 8 && bpp != 16) return DDERR(145);
	struct surface *s = surface_new((int)r32(d + 12), (int)r32(d + 8), bpp, caps);
	if (!s) return E_NOMEM;
	if (has & 0x10000) s->keyed = 1, s->key = r32(d + 64);
	*to = s;
	return 0;
}
static struct com dd_4;
W static u32 dd_modes(void *o, u32 f, const void *like, u32 ref, u32 fn)
{
	(void)f, (void)like;
	for (int bpp = 8; bpp <= 16; bpp += 8) {
		u8 d[124] = { o == &dd_4 ? 124 : 108 };         /* (the later description is the same, and longer) */
		put32(d, 4, 2 | 4 | 8 | 0x1000), put32(d, 8, 480), put32(d, 12, 640), put32(d, 16, 640u * (u32)bpp / 8);
		pixfmt(d + 72, bpp);
		if (!callw(fn, 2, (u32)d, ref)) break;
	}
	return 0;
}
static void caps_fill(u32 *c)
{
	u32 n = c[0] / 4;
	if (n < 17) return;
	memset(c + 1, 0, 4 * (n - 1));
	c[1] = 0x40 | 0x400000 | 0x4000000 | 0x200;     /* copies, stretched, with a colour left out; fills */
	c[3] = 0x200, c[6] = 4 | 64, c[7] = 0x40 | 0x200 | 0x800 | 0x10 | 8 | 4;
	c[15] = c[16] = 4u << 20;
}
W static u32 dd_caps(void *o, u32 *a, u32 *b) { (void)o; if (a) caps_fill(a); if (b) caps_fill(b); return 0; }
W static u32 dd_getmode(void *o, u8 *d)
{
	(void)o;
	int bpp = dd.bpp ? dd.bpp : 16;
	memset(d + 4, 0, 104);
	put32(d, 4, 2 | 4 | 8 | 0x1000), put32(d, 8, (u32)(dd.h ? dd.h : 480)), put32(d, 12, (u32)(dd.w ? dd.w : 640)), put32(d, 16, (u32)((dd.w ? dd.w : 640) * bpp / 8));
	pixfmt(d + 72, bpp);
	return 0;
}
void dx_window(u32 h, int w, int hh);           /* user32.c */
static u32 dd_owner;                            /* the window that has the screen, by SetCooperativeLevel */
W static u32 dd_setmode(void *o, u32 w, u32 h, u32 bpp)
{
	(void)o;
	note("win: DirectDraw %u x %u, %u bits", (unsigned)w, (unsigned)h, (unsigned)bpp);
	if (bpp == 32 || bpp == 24) bpp = 16;           /* and that is what its surfaces say */
	if (w > 640 || h > 480 || (bpp != 8 && bpp != 16)) return DDERR(120);
	if (dd.on && dd.bpp != (int)bpp) dd_leave();
	dd.w = (int)w, dd.h = (int)h, dd.bpp = (int)bpp;
	if (!dd_take()) { dd.w = 0; return DDERR(120); }
	if (dd_owner) dx_window(dd_owner, dd.w, dd.h);
	return 0;
}
W static u32 dd_setmode2(void *o, u32 w, u32 h, u32 bpp, u32 hz, u32 f) { (void)hz, (void)f; return dd_setmode(o, w, h, bpp); }
W static u32 dd_restore(void *o) { (void)o; dd_leave(); dd.w = dd.h = dd.bpp = 0; dx_window(0, 0, 0); return 0; }
W static u32 dd_hz(void *o, u32 *f) { (void)o; *f = 60; return 0; }
W static u32 dd_line(void *o, u32 *l) { (void)o; *l = ticks() * 30 % 500; return 0; }
W static u32 dd_blank(void *o, u32 *yes) { (void)o; *yes = ticks() % 16 < 2; return 0; }
W static u32 dd_wait(void *o, u32 f, u32 ev) { (void)o, (void)f, (void)ev; relax(1); return 0; }
W static u32 dd_mem(void *o, void *caps, u32 *all, u32 *fr) { (void)o, (void)caps; if (all) *all = 4u << 20; if (fr) *fr = 4u << 20; return 0; }
W static u32 dd_level(void *o, u32 w, u32 how)
{
	(void)o;
	dd_owner = how & 0x11 ? w : 0;                  /* full screen, exclusive */
	dx_window(dd.w ? dd_owner : 0, dd.w, dd.h);
	return 0;
}
W static u32 dd_who(void *o, u8 *id, u32 f)     /* DDDEVICEIDENTIFIER */
{
	(void)o, (void)f;
	memset(id, 0, 1064);
	strcpy((char *)id, "gem4x86"), strcpy((char *)id + 512, "gem4x86 DirectDraw");
	return 0;
}
W static u32 dd_qi(struct com *o, const void *g, void **to);
#define DD_V(setmode) { T(dd_qi), T(com_addref), T(dd_release), T(ok_1), T(dd_clipper), T(dd_palette), T(dd_surface), T(ni3), T(dd_modes), T(ni5), T(ok_1), \
	T(dd_caps), T(dd_getmode), T(ni3), T(ni2), T(dd_hz), T(dd_line), T(dd_blank), T(ok_2), T(dd_restore), T(dd_level), T(setmode), T(dd_wait), T(dd_mem), \
	T(ni3), T(ok_1), T(ok_1), T(dd_who) }
static const void *const dd_v[] = DD_V(dd_setmode), *const dd2_v[] = DD_V(dd_setmode2);
static struct com dd_1 = { dd_v, 0 }, dd_2 = { dd2_v, 0 }, dd_4 = { dd2_v, 0 };
W static u32 dd_qi(struct com *o, const void *g, void **to)
{
	struct com *r = g1(g) == 0x9C59509A ? &dd_4 : g1(g) == 0xB3A6F3E0 ? &dd_2 : g1(g) == 0x6C14DB80 ? &dd_1 : g1(g) == 0 ? o : NULL;
	if ((*to = r)) { r->refs++; return 0; }
	note("win: DirectDraw has no interface %08x", (unsigned)g1(g));
	return E_NOIFACE;
}
W static u32 DirectDrawCreate(void *guid, void **to, void *x) { (void)guid, (void)x; dd_1.refs++; *to = &dd_1; return 0; }
W static u32 DirectDrawEnumerateA(u32 fn, u32 ref) { (void)callw(fn, 4, 0u, (u32)"display", (u32)"Primary Display Driver", ref); return 0; }

W static u32 DirectDrawEnumerateExA(u32 fn, u32 ref, u32 how) { (void)how; (void)callw(fn, 5, 0u, (u32)"Primary Display Driver", (u32)"display", ref, 0u); return 0; }

/* ---- DirectSound ------------------------------------------------------------------------------ */
struct dsb {
	struct com c;
	struct dsb *next;
	u8 *data;
	int *shared;                            /* how many have this data (DuplicateSoundBuffer) */
	u32 len, flags, rate, freq;
	int chans, bits, playing, loop, primary;
	u32 at, frac;                           /* the frame to be mixed next, and 65536ths */
	int vol, pan, gl, gr;                   /* hundredths of dB; and as factors, 256 is 1 */
};
u32 film_graph(void **to);
int film_screen(u8 **fb, int *pitch, int *w, int *h);
int film_voice(u8 *ring, u32 bytes, u32 freq);
u32 film_at(void);
static struct { int on; u32 rate, last, played, mixed; u8 *ring; u32 size; struct dsb *all; } ds;

static int factor(int db)                       /* 10 to the power of db / 2000, times 256 */
{
	u32 g = 65536;
	if (db <= -9600) return 0;
	for (; db <= -602; db += 602) g >>= 1;
	for (; db <= -50; db += 50) g = g * 61870 >> 16;
	return (int)((g + 128) >> 8);
}
static void gains(struct dsb *b)
{
	b->gl = factor(b->vol + (b->pan > 0 ? -b->pan : 0)), b->gr = factor(b->vol + (b->pan < 0 ? b->pan : 0));
}
static void ds_mix(void)
{
	static int acc[2 * 512];
	u32 now = sound_at();
	if (now < ds.size) ds.played += (now - ds.last) % ds.size, ds.last = now;
	if ((s32)(ds.mixed - ds.played) < 0) ds.mixed = (ds.played + 1024) & ~3u;
	u32 want = ds.rate / 1000 * 70 * 4;             /* 70 ms ahead */
	while (ds.mixed - ds.played < want) {
		u32 n = (want - (ds.mixed - ds.played)) / 4;
		if (n > 512) n = 512;
		if (!n) break;
		memset(acc, 0, n * 8);
		for (struct dsb *b = ds.all; b; b = b->next) {
			if (!b->playing || !b->data) continue;
			u32 size = (u32)(b->chans * b->bits / 8), frames = b->len / size, step = (u32)(((u64)b->freq << 16) / ds.rate);
			for (u32 i = 0; i < n; i++) {
				if (b->at >= frames) {
					if (!b->loop) { b->playing = 0, b->at = 0; break; }
					b->at %= frames;
				}
				const u8 *p = b->data + b->at * size;
				int l, r;
				if (b->bits == 16) l = ((const short *)(const void *)p)[0], r = b->chans == 2 ? ((const short *)(const void *)p)[1] : l;
				else l = (p[0] - 128) << 8, r = b->chans == 2 ? (p[1] - 128) << 8 : l;
				acc[2 * i] += l * b->gl >> 8, acc[2 * i + 1] += r * b->gr >> 8;
				u32 f = b->frac + step;
				b->at += f >> 16, b->frac = f & 0xFFFF;
			}
		}
		for (u32 i = 0; i < n; i++) {
			short *o = (short *)(void *)(ds.ring + (ds.mixed + 4 * i) % ds.size);
			int l = acc[2 * i], r = acc[2 * i + 1];
			o[0] = (short)(l > 32767 ? 32767 : l < -32768 ? -32768 : l), o[1] = (short)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
		}
		ds.mixed += 4 * n;
	}
	for (u32 i = 0; i < 8192; i += 4) *(u32 *)(void *)(ds.ring + (ds.mixed + i) % ds.size) = 0;     /* and silence, should we be late */
}
W static u32 ds_run(u32 n) { while (ds.on == (int)n) { ds_mix(); busy(); u32 t = ticks(); while (ticks() - t < 10) relax(5); } return 0; }
static int ds_start(u32 rate)
{
	static int n;
	if (ds.on && ds.rate == rate) return 1;
	int was = ds.on;
	ds.on = 0;
	if (was) sound_close();
	if (!sound_open(rate, &ds.ring, &ds.size)) return 0;
	ds.rate = rate, ds.last = ds.played = 0, ds.mixed = 4096, ds.on = ++n;
	HANDLE t = CreateThread(NULL, 0, (u32)ds_run, (u32)n, 0, NULL);
	if (t) handle_get(t, 0)->kind = H_FREE;
	note("win: DirectSound at %u Hz", (unsigned)rate);
	return 1;
}

W static u32 dsb_release(struct dsb *b)
{
	u32 n = --b->c.refs;
	if (n) return n;
	for (struct dsb **e = &ds.all; *e; e = &(*e)->next)
		if (*e == b) { *e = b->next; break; }
	if (b->shared && !--*b->shared) free(b->shared), free(b->data);
	free(b);
	return 0;
}
W static u32 dsb_caps(struct dsb *b, u32 *c) { c[1] = b->flags, c[2] = b->len, c[3] = c[4] = 0; return 0; }
static u32 dsb_size(const struct dsb *b) { return (u32)(b->chans * b->bits / 8); }
W static u32 dsb_where(struct dsb *b, u32 *play, u32 *write)
{
	u32 at = b->at * dsb_size(b), behind = 0;
	if (b->primary) { if (play) *play = ds.on ? ds.played % 32768 : 0; if (write) *write = ds.on ? ds.mixed % 32768 : 0; return 0; }
	if (b->playing && ds.rate) {                    /* what is mixed but not heard yet */
		u32 now = sound_at(), heard = ds.played + (now < ds.size ? (now - ds.last) % ds.size : 0);
		behind = (u32)((u64)(ds.mixed - heard) / 4 * b->freq / ds.rate) * dsb_size(b) % b->len;
	}
	if (play) *play = (at + b->len - behind) % b->len;
	if (write) *write = at % b->len;
	return 0;
}
W static u32 dsb_format(struct dsb *b, u8 *f, u32 room, u32 *n)
{
	u8 w[18] = { 1, 0, (u8)b->chans, 0 };
	put32(w, 4, b->rate), put32(w, 8, b->rate * dsb_size(b));
	w[12] = (u8)dsb_size(b), w[14] = (u8)b->bits;
	if (f) memcpy(f, w, room < 18 ? room : 18);
	if (n) *n = 18;
	return 0;
}
W static u32 dsb_getvol(struct dsb *b, int *v) { *v = b->vol; return 0; }
W static u32 dsb_getpan(struct dsb *b, int *v) { *v = b->pan; return 0; }
W static u32 dsb_getfreq(struct dsb *b, u32 *v) { *v = b->freq; return 0; }
W static u32 dsb_status(struct dsb *b, u32 *s) { *s = b->playing ? b->loop ? 5 : 1 : 0; return 0; }
W static u32 dsb_lock(struct dsb *b, u32 at, u32 n, u8 **p1, u32 *n1, u8 **p2, u32 *n2, u32 how)
{
	if (!b->data) return 0x88780032;                /* the primary one can't be written to */
	if (how & 1) (void)dsb_where(b, NULL, &at);
	if (how & 2) n = b->len;
	if (at >= b->len || n > b->len) return E_BADARG;
	u32 a = b->len - at < n ? b->len - at : n;
	*p1 = b->data + at, *n1 = a;
	if (p2) *p2 = n > a ? b->data : NULL;
	if (n2) *n2 = n - a;
	return 0;
}
W static u32 dsb_play(struct dsb *b, u32 x, u32 y, u32 how)
{
	(void)x, (void)y;
	b->playing = 1, b->loop = (how & 1) != 0;
	if (!b->primary && !ds.on) (void)ds_start(22050);
	return 0;
}
W static u32 dsb_stop(struct dsb *b) { b->playing = 0; return 0; }
W static u32 dsb_seek(struct dsb *b, u32 at) { if (at >= b->len) return E_BADARG; b->at = at / dsb_size(b), b->frac = 0; return 0; }
W static u32 dsb_setformat(struct dsb *b, const u8 *f)
{
	if (!b->primary) return 0x88780032;
	b->chans = r16(f + 2), b->rate = b->freq = r32(f + 4), b->bits = r16(f + 14);
	(void)ds_start(b->rate < 11025 ? 11025 : b->rate > 44100 ? 44100 : b->rate);
	return 0;
}
W static u32 dsb_setvol(struct dsb *b, int v) { b->vol = v > 0 ? 0 : v; gains(b); return 0; }
W static u32 dsb_setpan(struct dsb *b, int v) { b->pan = v; gains(b); return 0; }
W static u32 dsb_setfreq(struct dsb *b, u32 v) { b->freq = v ? v : b->rate; return 0; }
W static u32 dsb_qi(struct dsb *b, const void *g, void **to)
{
	if (g1(g) == 0 || g1(g) == 0x279AFA85) { b->c.refs++; *to = b; return 0; }
	*to = NULL;                                     /* (3D sound, notifications) */
	return E_NOIFACE;
}
W static u32 dsb_unlock(void *b, void *p, u32 n, void *q, u32 m) { (void)b, (void)p, (void)n, (void)q, (void)m; return 0; }
static const void *const dsb_v[] = {
	T(dsb_qi), T(com_addref), T(dsb_release), T(dsb_caps), T(dsb_where), T(dsb_format), T(dsb_getvol), T(dsb_getpan), T(dsb_getfreq), T(dsb_status),
	T(ok_3), T(dsb_lock), T(dsb_play), T(dsb_seek), T(dsb_setformat), T(dsb_setvol), T(dsb_setpan), T(dsb_setfreq), T(dsb_stop), T(dsb_unlock), T(ok_1)
};
W static u32 ds_buffer(void *o, const u32 *d, struct dsb **to, void *x)
{
	(void)o, (void)x;
	struct dsb *b = calloc(1, sizeof *b);
	if (!b) return E_NOMEM;
	b->c = (struct com){ dsb_v, 1 };
	b->flags = d[1], b->primary = d[1] & 1;
	const u8 *f = (const u8 *)d[4];
	b->chans = 2, b->bits = 16, b->rate = 22050;
	if (!b->primary) {
		if (!f || r16(f) != 1 || !d[2]) { free(b); return 0x88780064; }        /* bad format */
		b->chans = r16(f + 2), b->rate = r32(f + 4), b->bits = r16(f + 14), b->len = d[2];
		b->data = calloc(1, b->len + 16), b->shared = malloc(sizeof(int));
		if (!b->data || !b->shared || b->chans < 1 || b->chans > 2 || (b->bits != 8 && b->bits != 16)) { free(b->data), free(b->shared), free(b); return 0x88780064; }
		*b->shared = 1;
		if (b->bits == 8) memset(b->data, 128, b->len);
	} else
		b->len = 32768;
	b->freq = b->rate, b->gl = b->gr = 256;
	b->next = ds.all, ds.all = b;
	*to = b;
	return 0;
}
W static u32 ds_twin(void *o, const struct dsb *b, struct dsb **to)
{
	(void)o;
	struct dsb *n = malloc(sizeof *n);
	if (!n) return E_NOMEM;
	*n = *b;
	n->c.refs = 1, n->playing = 0, n->at = n->frac = 0;
	if (n->shared) ++*n->shared;
	n->next = ds.all, ds.all = n;
	*to = n;
	return 0;
}
W static u32 ds_caps(void *o, u32 *c) { (void)o; memset(c + 1, 0, 92); c[1] = 0xF | 0x20 | 0x100 | 0x200 | 0x400 | 0x800 | 0x10, c[2] = 100, c[3] = 100000, c[4] = 1; return 0; }
W static u32 ds_release(struct com *o) { u32 n = o->refs ? --o->refs : 0; if (!n && ds.on) ds.on = 0, sound_close(); return n; }
W static u32 ds_speakers(void *o, u32 *c) { (void)o; *c = 4; return 0; }
static const void *const ds_v[] = { T(pal_qi), T(com_addref), T(ds_release), T(ds_buffer), T(ds_caps), T(ds_twin), T(ok_3), T(ok_1), T(ds_speakers), T(ok_2), T(ok_2) };
static struct com ds_1 = { ds_v, 0 };
W static u32 DirectSoundCreate(void *g, void **to, void *x) { (void)g, (void)x; ds_1.refs++; *to = &ds_1; return 0; }
W static u32 DirectSoundEnumerateA(u32 fn, u32 ref) { (void)callw(fn, 4, 0u, (u32)"Primary Sound Driver", (u32)"", ref); return 0; }

/* ---- DirectInput ------------------------------------------------------------------------------ */
struct did { struct com c; int mouse, got; int m[4]; };         /* m: what the mouse did since it was asked */
static struct did *mice[4];
static u8 dik[256];                             /* by scan code, + 80 for those behind an E0 */
struct ev { u32 at, v, t, n; };
static struct { struct ev e[64]; u32 in, out; } evs[2];         /* keys; mouse */
static u32 ev_n;
static void ev_add(int k, u32 at, u32 v)
{
	evs[k].e[evs[k].in++ & 63] = (struct ev){ at, v, ticks(), ++ev_n };
	if (evs[k].in - evs[k].out > 64) evs[k].out = evs[k].in - 64;
}
void dx_key(int scan, int e0, int up);          /* user32.c tells us what it takes from the keyboard and the mouse */
void dx_key(int scan, int e0, int up)
{
	int k = (scan & 0x7F) | (e0 ? 0x80 : 0);
	if (e0 && (k == 0xAA || k == 0xB6)) return;     /* a shift that is none */
	u8 v = up ? 0 : 0x80;
	if (dik[k] != v) dik[k] = v, ev_add(0, (u32)k, v);
}
void dx_mouse(int x, int y, int z, int was, int is);
void dx_mouse(int x, int y, int z, int was, int is)
{
	for (int i = 0; i < 4; i++) if (mice[i]) mice[i]->m[0] += x, mice[i]->m[1] += y, mice[i]->m[2] += z, mice[i]->m[3] = is;
	if (x) ev_add(1, 0, (u32)x);
	if (y) ev_add(1, 4, (u32)y);
	if (z) ev_add(1, 8, (u32)z);
	for (int b = 0; b < 3; b++) if ((was ^ is) >> b & 1) ev_add(1, 12u + (u32)b, is >> b & 1 ? 0x80 : 0);
}
W static u32 did_release(struct did *d)
{
	u32 n = --d->c.refs;
	if (n) return n;
	for (int i = 0; i < 4; i++) if (mice[i] == d) mice[i] = NULL;
	free(d);
	return 0;
}
W static u32 did_qi(struct did *d, const void *g, void **to)
{
	switch (g1(g)) {                                /* IUnknown, IDirectInputDeviceA, 2A */
	case 0: case 0x5944E680: case 0x5944E682: d->c.refs++; *to = d; return 0;
	}
	*to = NULL;
	return E_NOIFACE;
}
W static u32 did_caps(struct did *d, u32 *c)
{
	memset(c + 1, 0, c[0] > 64 ? 40 : c[0] - 4);
	c[1] = 1, c[2] = d->mouse ? 0x102 : 0x403, c[3] = d->mouse ? 3 : 0, c[4] = d->mouse ? 3 : 101;
	return 0;
}
W static u32 did_acquire(struct did *d) { u32 r = d->got ? 1 : 0; d->got = 1; memset(d->m, 0, 12); evs[d->mouse].out = evs[d->mouse].in; return r; }
W static u32 did_unacquire(struct did *d) { u32 r = d->got ? 0 : 1; d->got = 0; return r; }
W static u32 did_state(struct did *d, u32 n, u8 *to)
{
	if (!d->got) return 0x8007000C;
	input_now();
	memset(to, 0, n);
	if (!d->mouse) memcpy(to, dik, n < 256 ? n : 256);
	else {
		u8 s[16];
		memcpy(s, d->m, 12);
		for (int b = 0; b < 4; b++) s[12 + b] = d->m[3] >> b & 1 ? 0x80 : 0;
		memcpy(to, s, n < 16 ? n : 16);
		memset(d->m, 0, 12);
	}
	return 0;
}
W static u32 did_data(struct did *d, u32 size, u8 *to, u32 *n, u32 how)
{
	if (!d->got) return 0x8007000C;
	input_now();
	u32 k = 0, out = evs[d->mouse].out;
	for (; out != evs[d->mouse].in && k < *n; out++, k++)
		if (to) memcpy(to + k * size, &evs[d->mouse].e[out & 63], 16);
	if (!(how & 1)) evs[d->mouse].out = out;
	*n = k;
	return 0;
}
/* What a device has: a DIDEVICEOBJECTINSTANCE each; 0: no more */
static int did_object(const struct did *d, u32 i, u32 *o)
{
	static const u32 rest[2][3] = { { 0x11CFC9F3, 0x4544C7BF, 0x00005453 }, { 0x11CFD33C, 0x4544C7BF, 0x00005453 } };
	static const char *const m[6] = { "X-axis", "Y-axis", "Wheel", "Button 0", "Button 1", "Button 2" };
	u32 size = o[0] > 316 ? 316 : o[0];
	if (i >= (d->mouse ? 6u : 256u)) return 0;
	memset(o + 1, 0, size > 4 ? size - 4 : 0);
	o[1] = d->mouse ? i < 3 ? 0xA36D02E0 + i : 0xA36D02F0 : 0x55728220;
	memcpy(o + 2, rest[!d->mouse], 12);
	o[5] = d->mouse ? i < 3 ? 4 * i : 9 + i : i;
	o[6] = (d->mouse && i < 3 ? 1u : 4u) | i << 8;
	if (d->mouse) strcpy((char *)(o + 8), m[i]); else sprintf((char *)(o + 8), "Key %u", (unsigned)i);
	return 1;
}
W static u32 did_enum(struct did *d, u32 fn, u32 ref, u32 which)
{
	u32 o[79];
	for (u32 i = 0; o[0] = 316, did_object(d, i, o); i++) {
		if ((which & 0xFF) && !(o[6] & which & 0xFF)) continue;
		if (!callw(fn, 2, (u32)o, ref)) break;
	}
	return 0;
}
W static u32 did_info(struct did *d, u32 *o, u32 what, u32 how)         /* DIPH_BYOFFSET 1, BYID 2 */
{
	u32 t[79];
	for (u32 i = 0; t[0] = 316, did_object(d, i, t); i++)
		if (how == 1 ? t[5] == what : how == 2 && (t[6] & 0xFFFF00) == (what & 0xFFFF00)) {
			u32 size = o[0];
			memcpy(o, t, size > 316 ? 316 : size);
			o[0] = size;
			return 0;
		}
	return 0x80070002;
}
W static u32 did_who(struct did *d, u32 *i)     /* DIDEVICEINSTANCE */
{
	static const u32 rest[3] = { 0x11CFD5A0, 0x4544C7BF, 0x00005453 };
	memset(i + 1, 0, (i[0] > 580 ? 580 : i[0]) - 4);
	i[1] = i[5] = d->mouse ? 0x6F1D2B60 : 0x6F1D2B61;
	memcpy(i + 2, rest, 12), memcpy(i + 6, rest, 12);
	i[9] = d->mouse ? 0x102 : 0x403;
	strcpy((char *)(i + 10), d->mouse ? "Mouse" : "Keyboard"), strcpy((char *)(i + 75), d->mouse ? "Mouse" : "Keyboard");
	return 0;
}
static const void *const did_v[] = {
	T(did_qi), T(com_addref), T(did_release), T(did_caps), T(did_enum), T(ni3), T(ok_3), T(did_acquire), T(did_unacquire), T(did_state), T(did_data), T(ok_2),
	T(ok_2), T(ok_3), T(did_info), T(did_who), T(ni3), T(ok_4), T(ni5), T(ni4), T(ni3), T(ni2), T(ni2), T(ni4), T(ni2), T(ok_1), T(ni5)
};
W static u32 di_device(void *o, const void *g, struct did **to, void *x)
{
	(void)o, (void)x;
	*to = NULL;
	if (g1(g) != 0x6F1D2B60 && g1(g) != 0x6F1D2B61) return 0x80040154;
	struct did *d = calloc(1, sizeof *d);
	if (!d) return E_NOMEM;
	d->c = (struct com){ did_v, 1 };
	d->mouse = g1(g) == 0x6F1D2B60;
	for (int i = 0; d->mouse && i < 4; i++) if (!mice[i]) { mice[i] = d; break; }
	*to = d;
	return 0;
}
W static u32 di_enum(void *o, u32 type, u32 fn, u32 ref, u32 f)
{
	(void)o, (void)f;
	for (int k = 0; k < 2; k++) {
		u32 i[145] = { 580 };
		static const u32 rest[3] = { 0x11CFD5A0, 0x4544C7BF, 0x00005453 };
		if (type && type != (k ? 2u : 3u)) continue;
		i[1] = i[5] = k ? 0x6F1D2B60 : 0x6F1D2B61;
		memcpy(i + 2, rest, 12), memcpy(i + 6, rest, 12);
		i[9] = k ? 0x102 : 0x403;
		strcpy((char *)(i + 10), k ? "Mouse" : "Keyboard"), strcpy((char *)(i + 75), k ? "Mouse" : "Keyboard");
		if (!callw(fn, 2, (u32)i, ref)) break;
	}
	return 0;
}
W static u32 di_status(void *o, const void *g) { (void)o; return g1(g) == 0x6F1D2B60 || g1(g) == 0x6F1D2B61 ? 0 : 1; }
W static u32 di_release(struct com *o) { return o->refs ? --o->refs : 0; }
static const void *const di_v[] = { T(pal_qi), T(com_addref), T(di_release), T(di_device), T(di_enum), T(di_status), T(ni3), T(ok_3), T(ni4) };
static struct com di_1 = { di_v, 0 };
W static u32 DirectInputCreateA(u32 inst, u32 version, void **to, void *x) { (void)inst, (void)version, (void)x; di_1.refs++; *to = &di_1; return 0; }

/* For films (film.c): the screen, and a voice in the mixer, which plays a ring of 16 bits in stereo over and over */
int film_screen(u8 **fb, int *pitch, int *w, int *h)
{
	if (!dd.w) dd.w = 640, dd.h = 480, dd.bpp = 16;
	if (dd.bpp != 16 || !dd_take()) return 0;
	*fb = dd.fb + dd.oy * dd.pitch + dd.ox * 2, *pitch = dd.pitch, *w = dd.w, *h = dd.h;
	return 1;
}
static struct dsb *voice[2];                    /* a film's, and the music's (music.c) */
int dx_voice(int which, u8 *ring, u32 bytes, u32 freq);
int dx_voice(int which, u8 *ring, u32 bytes, u32 freq)  /* NULL: no more */
{
	struct dsb *v = voice[which];
	if (v) {
		struct dsb **q = &ds.all;
		v->playing = 0;
		while (*q && *q != v) q = &(*q)->next;
		if (*q) *q = v->next;
		free(v), voice[which] = NULL;
	}
	if (!ring || (!ds.on && !ds_start(22050)) || !(v = calloc(1, sizeof *v))) return 0;
	v->data = ring, v->len = bytes, v->freq = freq, v->chans = 2, v->bits = 16, v->loop = 1;
	gains(v);
	v->next = ds.all, ds.all = v, v->playing = 1, voice[which] = v;
	return 1;
}
u32 dx_voice_at(int which);
u32 dx_voice_at(int which) { return voice[which] ? voice[which]->at : 0; }      /* the frame that is mixed next, 70 ms before it is heard */
void dx_voice_gain(int which, int l, int r);
void dx_voice_gain(int which, int l, int r) { if (voice[which]) voice[which]->gl = l, voice[which]->gr = r; }
u32 dx_rate(void);
u32 dx_rate(void) { return ds.on ? ds.rate : 22050; }
int film_voice(u8 *ring, u32 bytes, u32 freq) { return dx_voice(0, ring, bytes, freq); }
u32 film_at(void) { return dx_voice_at(0); }

/* The same by CoCreateInstance: 1, if it is one of these */
u32 dx_class(const void *id, void **to);
u32 dx_class(const void *id, void **to)
{
	switch (g1(id)) {
	case 0x47D4D946: return !DirectSoundCreate(NULL, to, NULL);
	case 0xD7B70EE0: return !DirectDrawCreate(NULL, to, NULL);
	case 0x25E609E0: return !DirectInputCreateA(0, 0x500, to, NULL);
	case 0xE436EBB3: return film_graph(to);
	}
	return 0;
}

W static u32 AMGetErrorTextA(u32 hr, char *to, u32 n) { (void)hr; if (n) *to = 0; return 0; }
struct fn quartz_fns[1] = { F(AMGetErrorTextA) };
struct fn ddraw_fns[3] = { F(DirectDrawEnumerateExA), F(DirectDrawCreate), F(DirectDrawEnumerateA) };
struct fn dsound_fns[4] = { F(DirectSoundCreate), F(DirectSoundEnumerateA), { "#1", DirectSoundCreate }, { "#2", DirectSoundEnumerateA } };
struct fn dinput_fns[1] = { F(DirectInputCreateA) };

/* ---- DirectPlay: there is no network for Windows programs yet, and nobody has started this one from a lobby -------------- */
W static u32 dpl_none(void *o, u32 a, void *b, u32 *n) { (void)o, (void)a, (void)b, (void)n; return 0x8877042E; }      /* DPERR_NOTLOBBIED */
W static u32 dpl_none5(void *o, u32 a, u32 b, u32 c, u32 d) { (void)o, (void)a, (void)b, (void)c, (void)d; return 0x8877042E; }
W static u32 dpl_none6(void *o, u32 a, u32 b, u32 c, u32 d, u32 e) { (void)o, (void)a, (void)b, (void)c, (void)d, (void)e; return 0x8877042E; }
W static u32 dpl_none7(void *o, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { (void)o, (void)a, (void)b, (void)c, (void)d, (void)e, (void)f; return 0x8877042E; }
/* connect, create an address, enumerate one, its types, the programs; settings, a message; start, send, set, event */
static const void *const dpl_v[] = { T(pal_qi), T(com_addref), T(di_release), T(ni4), T(dpl_none7), T(dpl_none5), T(dpl_none5), T(dpl_none), T(dpl_none),
	T(dpl_none6), T(dpl_none5), T(dpl_none5), T(dpl_none), T(ni4) };
static struct com dpl_1 = { dpl_v, 0 };
W static u32 DirectPlayLobbyCreateA(void *g, void **to, void *x, void *d, u32 n) { (void)g, (void)x, (void)d, (void)n; dpl_1.refs++; *to = &dpl_1; return 0; }
W static u32 DirectPlayCreate(void *g, void **to, void *x) { (void)g, (void)x; *to = NULL; return 0x88770118; }         /* DPERR_UNAVAILABLE */
W static u32 DirectPlayEnumerateA(u32 fn, void *x) { (void)fn, (void)x; return 0; }
struct fn dplayx_fns[6] = { { "#1", DirectPlayCreate }, { "#2", DirectPlayEnumerateA }, { "#4", DirectPlayLobbyCreateA }, F(DirectPlayCreate), F(DirectPlayEnumerateA), F(DirectPlayLobbyCreateA) };

/* ---- WSOCK32, by number and name: there is no network for Windows programs yet, and it says so at the start ------------- */
W static u32 ws_start(u32 v, void *d) { (void)v, (void)d; return 10091; }      /* WSASYSNOTREADY */
W static u32 ws_error(void) { return 10093; }                                   /* WSANOTINITIALISED */
W static u32 ws_down(void) { return INVALID; }
W static u32 ws1(u32 a) { (void)a; return INVALID; }
W static u32 ws1z(u32 a) { (void)a; return 0; }
W static u32 ws2(u32 a, u32 b) { (void)a, (void)b; return INVALID; }
W static u32 ws2z(u32 a, u32 b) { (void)a, (void)b; return 0; }
W static u32 ws3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return INVALID; }
W static u32 ws4(u32 a, u32 b, u32 c, u32 d) { (void)a, (void)b, (void)c, (void)d; return INVALID; }
W static u32 ws5(u32 a, u32 b, u32 c, u32 d, u32 e) { (void)a, (void)b, (void)c, (void)d, (void)e; return INVALID; }
W static u32 ws6(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { (void)a, (void)b, (void)c, (void)d, (void)e, (void)f; return INVALID; }
W static u32 swap32(u32 v) { return __builtin_bswap32(v); }
W static u32 swap16(u32 v) { return __builtin_bswap16((u16)v); }
struct fn wsock32_fns[] = {
	{ "#1", ws3 }, { "#2", ws3 }, { "#3", ws1 }, { "#4", ws3 }, { "#5", ws3 }, { "#6", ws3 }, { "#7", ws5 }, { "#8", swap32 }, { "#9", swap16 }, { "#10", ws1 },
	{ "#11", ws1z }, { "#12", ws3 }, { "#13", ws2 }, { "#14", swap32 }, { "#15", swap16 }, { "#16", ws4 }, { "#17", ws6 }, { "#18", ws5 }, { "#19", ws4 }, { "#20", ws6 },
	{ "#21", ws5 }, { "#22", ws2 }, { "#23", ws3 }, { "#51", ws3 }, { "#52", ws1z }, { "#57", ws2 }, { "#101", ws4 }, { "#111", ws_error }, { "#115", ws_start },
	{ "#116", ws_down }, { "#151", ws2z },
	/* and by name */
	{ "accept", ws3 }, { "bind", ws3 }, { "closesocket", ws1 }, { "connect", ws3 }, { "getpeername", ws3 }, { "getsockname", ws3 },
	{ "getsockopt", ws5 }, { "htonl", swap32 }, { "htons", swap16 }, { "inet_addr", ws1 }, { "inet_ntoa", ws1z }, { "ioctlsocket", ws3 },
	{ "listen", ws2 }, { "ntohl", swap32 }, { "ntohs", swap16 }, { "recv", ws4 }, { "recvfrom", ws6 }, { "select", ws5 },
	{ "send", ws4 }, { "sendto", ws6 }, { "setsockopt", ws5 }, { "shutdown", ws2 }, { "socket", ws3 }, { "gethostbyaddr", ws3 },
	{ "gethostbyname", ws1z }, { "gethostname", ws2 }, { "WSAAsyncSelect", ws4 }, { "WSAGetLastError", ws_error }, { "WSAStartup", ws_start }, { "WSACleanup", ws_down },
	{ "__WSAFDIsSet", ws2z },
};
const int wsock32_n = sizeof wsock32_fns / sizeof *wsock32_fns;
