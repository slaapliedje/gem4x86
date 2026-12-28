/* The controls of USER32, and COMCTL32's progress bar: window procedures like any other */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "user.h"

#define PROC(n) static W u32 n(u32 h, u32 msg, u32 wp, u32 lp)
#define SELF struct wnd *w = wnd_get(h); if (!w) return 0
static int off(const struct wnd *w) { return (w->style & WS_DISABLED) != 0; }

static void owner_draw(struct wnd *w, HANDLE dc, u32 type, u32 item, const struct rect *r, u32 action, u32 state, u32 data)
{
	u32 d[12] = { type, w->id & 0xFFFF, item, action, state, w->h, dc, (u32)r->l, (u32)r->t, (u32)r->r, (u32)r->b, data };
	send(w->parent, 0x2B, w->id & 0xFFFF, (u32)d);
}

/* ---- buttons ---------------------------------------------------------------------------------------- */

struct button { int check, down, focus; HANDLE image; };
#define BT(w) ((struct button *)(w)->ctl)

static void face(struct wnd *w, HANDLE h)
{
	struct dc *d = dc_get(h);
	struct button *b = BT(w);
	struct rect r = client(w);
	int type = w->style & 15;
	d->font = w->font ? w->font : stock(17);
	const struct font *f = font_of(d->font);
	if (type == 11) {                       /* the program draws it */
		owner_draw(w, h, 4, 0, &r, 1, (b->down ? 1u : 0) | (off(w) ? 4u : 0) | (b->focus ? 16u : 0), 0);
		return;
	}
	u32 br = ctl_brush(w, h, type == 7 ? 0x138 : 0x135);
	if (type == 7) {                        /* a frame around others */
		struct rect q = { r.l, r.t + f->h / 2, r.r, r.b };
		frame3d(d, &q, 0x808080, 0xFFFFFF);
		frame3d(d, &q, 0xFFFFFF, 0x808080);
		int n = (int)strlen(w->text);
		if (n) {
			struct rect t = { 8, 0, 12 + text_width(f, w->text, n), f->h };
			brush_fill(d, &t, br);
			d->opaque = 0;
			t.l += 2;
			draw_text(d, w->text, -1, &t, 0x20);
		}
		return;
	}
	d->opaque = 0;
	if (type >= 2) {                        /* a box or circle, and text beside it */
		struct rect t = { 17, 0, r.r, r.b };
		int y = (r.b - 13) / 2, radio = type == 4 || type == 9;
		brush_fill(d, &r, br);
		if (radio) {
			static const u8 e[13] = { 4, 2, 1, 1, 0, 0, 0, 0, 0, 1, 1, 2, 4 };
			for (int i = 0; i < 13; i++) {
				fill(d, e[i], y + i, 13 - e[i], y + i + 1, 0x808080);
				if (i > 0 && i < 12) {
					int k = e[i] > 1 ? e[i] - 0 : 1;
					fill(d, k, y + i, 13 - k, y + i + 1, 0xFFFFFF);
				}
			}
			if (b->check)
				for (int i = 0; i < 5; i++)
					fill(d, 4 + (i == 0 || i == 4), y + 4 + i, 9 - (i == 0 || i == 4), y + 5 + i, 0);
		} else {
			struct rect q = { 0, y, 13, y + 13 };
			fill(d, 0, y, 13, y + 13, b->down || off(w) ? 0xC0C0C0 : 0xFFFFFF);
			frame3d(d, &q, 0x808080, 0xFFFFFF);
			frame3d(d, &q, 0, 0xDFDFDF);
			for (int i = 0; b->check && i < 7; i++) {
				int k = i < 3 ? i : 4 - i;
				fill(d, 3 + i, y + 5 + k, 4 + i, y + 8 + k, off(w) ? 0x808080 : 0);
			}
		}
		if (off(w)) d->text = 0x808080;
		draw_text(d, w->text, -1, &t, (w->style & 0x2000 ? 0x10 : 0x20) | 4);
		if (b->focus) {
			int n = text_width(f, w->text, (int)strlen(w->text));
			for (int x = 16; x < 19 + n; x += 2) fill(d, x, (r.b + f->h) / 2, x + 1, (r.b + f->h) / 2 + 1, 0);
		}
		return;
	}
	if (type == 1 || b->focus) frame3d(d, &r, 0, 0);
	fill(d, r.l, r.t, r.r, r.b, 0xC0C0C0);
	if (b->down) {
		frame3d(d, &r, 0x808080, 0x808080);
		r.l++, r.t++, r.r++, r.b++;
	} else {
		frame3d(d, &r, 0xFFFFFF, 0);
		frame3d(d, &r, 0xDFDFDF, 0x808080);
	}
	if (b->image) {
		if (w->style & 0x40) icon_draw(d, (r.l + r.r - 32) / 2, (r.t + r.b - 32) / 2, b->image, 0, 0);
		else bitmap_draw(d, r.l + 2, r.t + 2, b->image, 0, 0);
	}
	if (off(w)) {
		struct rect q = { r.l + 1, r.t + 1, r.r + 1, r.b + 1 };
		d->text = 0xFFFFFF;
		draw_text(d, w->text, -1, &q, 0x25);
		d->text = 0x808080;
	}
	draw_text(d, w->text, -1, &r, 0x25);
	if (b->focus)
		for (int x = r.l + 3; x < r.r - 3; x += 2) fill(d, x, r.t + 2, x + 1, r.t + 3, 0), fill(d, x, r.b - 3, x + 1, r.b - 2, 0);
}

static void set_check(struct wnd *w, int v)
{
	if (BT(w)->check == v) return;
	BT(w)->check = v;
	w->style = v ? w->style | WS_TABSTOP * ((w->style & 15) == 9 || (w->style & 15) == 4) : w->style;
	invalidate(w, NULL, 0);
}
static void clicked(struct wnd *w)
{
	int t = w->style & 15;
	u32 h = w->h;
	if (t == 3) set_check(w, !BT(w)->check);
	if (t == 6) set_check(w, (BT(w)->check + 1) % 3);
	if (t == 9) {                           /* the others of its group go off */
		struct wnd *s = w->parent->child;
		for (struct wnd *c = s; c && c != w; c = c->next)
			if (c->style & WS_GROUP) s = c;
		if (w->style & WS_GROUP) s = w;
		for (struct wnd *c = s; c && (c == s || !(c->style & WS_GROUP)); c = c->next)
			if (c != w && !strcasecmp(c->c->name, "BUTTON") && (c->style & 15) == 9 && c->ctl) set_check(c, 0);
		set_check(w, 1);
	}
	if (wnd_get(h)) tell(w, 0);
}

PROC(button)
{
	SELF;
	struct button *b = BT(w);
	if (!b && msg != 0x81) return def_proc(w, msg, wp, lp);
	int type = w->style & 15;
	struct rect r;
	switch (msg) {
	case 0x81: w->ctl = calloc(1, sizeof *b); return 1;
	case 0x82: free(b); w->ctl = NULL; return 0;
	case 0x0F: {
		HANDLE dc = wp ? wp : paint_begin(w, &r);
		face(w, dc);
		if (!wp) paint_end(dc);
		return 0;
	}
	case 0x14: return 1;
	case 0x84: return type == 7 ? INVALID : 1;
	case 0x87: return type == 7 ? 0x100 : type == 1 ? 0x2010 : type == 4 || type == 9 ? 0x2040 : 0x2020;
	case 0x0C: def_proc(w, msg, wp, lp); invalidate(w, NULL, 1); if (type == 7 || type >= 2) invalidate(w->parent, &w->r, 1); return 1;
	case 0x0A: case 0x30: if (msg == 0x30) def_proc(w, msg, wp, 0); invalidate(w, NULL, 0); return 0;
	case 0x07: b->focus = 1; invalidate(w, NULL, 0); if (type == 9 && !b->check && !b->down) { } return 0;
	case 0x08: b->focus = 0; invalidate(w, NULL, 0); return 0;
	case 0x203: if (type == 11 || type == 4) { tell(w, 5); return 0; }      /* fall through */
	case 0x201:
		set_capture(w);
		set_focus(w);
		if (!wnd_get(h)) return 0;
		b->down = 1;
		invalidate(w, NULL, 0);
		update(w);
		return 0;
	case 0x200:
		if (capture == w) {
			int x = (int16_t)lp, y = (int16_t)(lp >> 16), in;
			r = client(w);
			in = x >= 0 && y >= 0 && x < r.r && y < r.b;
			if (in != b->down) b->down = in, invalidate(w, NULL, 0);
		}
		return 0;
	case 0x202: {
		int was = b->down;
		if (capture != w) return 0;
		b->down = 0;
		set_capture(NULL);
		invalidate(w, NULL, 0);
		if (was) clicked(w);
		return 0;
	}
	case 0x100: if (wp == 0x20) b->down = 1, invalidate(w, NULL, 0); return 0;
	case 0x101: if (wp == 0x20 && b->down) b->down = 0, invalidate(w, NULL, 0), clicked(w); return 0;
	case 0xF0: return (u32)b->check;
	case 0xF1: set_check(w, (int)wp); return 0;
	case 0xF2: return (u32)b->check | (b->down ? 4 : 0) | (b->focus ? 8 : 0);
	case 0xF3: b->down = wp != 0; invalidate(w, NULL, 0); return 0;
	case 0xF4: w->style = (w->style & ~0xFFFFu) | (wp & 0xFFFF); if (lp) invalidate(w, NULL, 0); return 0;
	case 0xF5: clicked(w); return 0;
	case 0xF6: return b->image;
	case 0xF7: b->image = lp; invalidate(w, NULL, 0); return 0;
	}
	return def_proc(w, msg, wp, lp);
}

/* ---- text and pictures -------------------------------------------------------------------------------- */

PROC(fixed)
{
	SELF;
	int type = w->style & 31;
	struct rect r;
	switch (msg) {
	case 0x0F: {
		HANDLE dc = paint_begin(w, &r);
		struct dc *d = dc_get(dc);
		r = client(w);
		d->font = w->font ? w->font : stock(17);
		if (type == 13) owner_draw(w, dc, 5, 0, &r, 1, 0, 0);
		else if (type == 0x10 || type == 0x11) {
			r.b = type == 0x10 ? r.t + 2 : r.b, r.r = type == 0x11 ? r.l + 2 : r.r;
			frame3d(d, &r, 0x808080, 0xFFFFFF);
		} else if (type == 0x12) frame3d(d, &r, 0x808080, 0xFFFFFF);
		else if (type >= 4 && type <= 6) fill(d, 0, 0, r.r, r.b, type == 4 ? 0 : type == 5 ? 0x808080 : 0xFFFFFF);
		else if (type >= 7 && type <= 9) { u32 c = type == 7 ? 0 : type == 8 ? 0x808080 : 0xFFFFFF; frame3d(d, &r, c, c); }
		else {
			u32 b = ctl_brush(w, dc, 0x138);
			brush_fill(d, &r, b);
			if (type == 3) icon_draw(d, 0, 0, (u32)w->ctl, 0, 0);
			else if (type == 14) bitmap_draw(d, w->style & 0x200 ? 0 : 0, 0, (u32)w->ctl, 0, 0);
			else {
				if (off(w)) d->text = 0x808080;
				d->opaque = 0;
				draw_text(d, w->text, -1, &r, (type == 1 ? 1u : type == 2 ? 2u : 0) | (type == 11 || type == 12 || (w->style & 0x200) ? 0x20u : 0x10u) |
				          (w->style & 0x200 ? 4u : 0) | (w->style & 0x80 ? 0x800u : 0));
			}
		}
		paint_end(dc);
		return 0;
	}
	case 0x14: return 1;
	case 0x84: return w->style & 0x100 ? 1 : INVALID;
	case 0x87: return 0x100;
	case 0x0C:
		if (type == 3 && lp && *(const char *)lp == '#') {      /* an icon by its number */
			extern u32 load_icon(u32 inst, u32 n);
			w->ctl = (void *)load_icon(w->inst, (u32)atoi((const char *)lp + 1));
			return 1;
		}
		def_proc(w, msg, wp, lp);
		invalidate(w, NULL, 1);
		return 1;
	case 0x01:
		if (type == 3 && ((u32 *)lp)[9] >= 65536) return send(w, 0x0C, 0, ((u32 *)lp)[9]), 0;
		return 0;
	case 0x30: def_proc(w, msg, wp, 0); invalidate(w, NULL, 1); return 0;
	case 0x0A: invalidate(w, NULL, 1); return 0;
	case 0x201: tell(w, 0); return 0;
	case 0x170: case 0x172: { u32 was = (u32)w->ctl; w->ctl = (void *)(msg == 0x170 ? wp : lp);
		struct obj *b = msg == 0x172 && !wp && !(w->style & 0x240) ? obj_get((HANDLE)lp, O_BITMAP) : NULL;
		if (b && b->s) move_wnd(w, w->r.l, w->r.t, b->s->w + w->in.l + w->in.r, b->s->h + w->in.t + w->in.b);  /* it grows to its picture */
		invalidate(w, NULL, 1);
		return was;
	}
	case 0x171: case 0x173: return (u32)w->ctl;
	}
	return def_proc(w, msg, wp, lp);
}

/* ---- lists ------------------------------------------------------------------------------------------------ */

struct item { char *s; u32 data; int sel; };
struct list { struct item *i; int n, cap, cur, top, h, focus, combo; struct wnd *owner; };
#define LS(w) ((struct list *)(w)->ctl)

static int is_text(const struct wnd *w) { return !(w->style & 0x30) || (w->style & 0x40); }
static int rows(struct wnd *w) { int n = client(w).b / LS(w)->h; return n < 1 ? 1 : n; }
static void list_bar(struct wnd *w) { set_scroll(w, LS(w)->top, LS(w)->n, rows(w)); LS(w)->top = w->sbpos; }
static void reveal(struct wnd *w)
{
	struct list *l = LS(w);
	int k = rows(w);
	if (l->cur >= 0 && l->cur < l->top) l->top = l->cur;
	if (l->cur >= l->top + k) l->top = l->cur - k + 1;
	list_bar(w);
	invalidate(w, NULL, 0);
}
static void list_draw(struct wnd *w, HANDLE dc)
{
	struct list *l = LS(w);
	struct dc *d = dc_get(dc);
	struct rect r = client(w);
	u32 br = ctl_brush(w, dc, 0x134), back = d->back, text = d->text;
	d->font = w->font ? w->font : stock(17);
	for (int i = l->top, y = 0; y < r.b; i++, y += l->h) {
		struct rect q = { 0, y, r.r, y + l->h };
		int sel = i < l->n && (w->style & 8 ? l->i[i].sel : i == l->cur);
		if (i >= l->n) {
			q.b = r.b;
			brush_fill(d, &q, br);
			break;
		}
		if (w->style & 0x30) {
			d->back = back, d->text = text;
			owner_draw(w, dc, 2, (u32)i, &q, 1, (sel ? 1u : 0) | (l->focus && i == l->cur ? 16u : 0) | (off(w) ? 4u : 0), l->i[i].data);
			d = dc_get(dc);
			continue;
		}
		if (sel) fill(d, q.l, q.t, q.r, q.b, 0x800000);
		else brush_fill(d, &q, br);
		d->opaque = 0;
		d->text = sel ? 0xFFFFFF : off(w) ? 0x808080 : text;
		text_out(d, 3, y + (l->h - font_of(d->font)->h) / 2, l->i[i].s, (int)strlen(l->i[i].s), font_of(d->font));
	}
}
static int list_add(struct wnd *w, int at, u32 v)
{
	struct list *l = LS(w);
	if (l->n == l->cap) {
		struct item *k = realloc(l->i, (size_t)(l->cap + 64) * sizeof *k);
		if (!k) return -2;
		l->i = k, l->cap += 64;
	}
	if (at == -2) {                         /* where it belongs */
		at = l->n;
		if ((w->style & 2) && is_text(w))
			for (at = 0; at < l->n && strcasecmp(l->i[at].s, (const char *)v) <= 0; at++) ;
	}
	if (at < 0 || at > l->n) at = l->n;
	memmove(l->i + at + 1, l->i + at, (size_t)(l->n - at) * sizeof *l->i);
	l->i[at] = (struct item){ strdup(is_text(w) ? (const char *)v : ""), is_text(w) ? 0 : v, 0 };
	l->n++;
	if (l->cur >= at) l->cur++;
	list_bar(w);
	invalidate(w, NULL, 0);
	return at;
}
static int list_find(struct wnd *w, int from, const char *s, int whole)
{
	struct list *l = LS(w);
	if (!is_text(w)) {                      /* by what the program gave for it */
		for (int k = 0; k < l->n; k++)
			if (l->i[(from + 1 + k) % l->n].data == (u32)s) return (from + 1 + k) % l->n;
		return -1;
	}
	size_t n = strlen(s);
	for (int k = 0; k < l->n; k++) {
		int i = (from + 1 + k) % l->n;
		if (whole ? !strcasecmp(l->i[i].s, s) : !strncasecmp(l->i[i].s, s, n)) return i;
	}
	return -1;
}
static void pick(struct wnd *w, int i, int by_user)
{
	struct list *l = LS(w);
	u32 h = w->h;
	if (i < 0 || i >= l->n) return;
	int was = l->cur;
	l->cur = i;
	if (w->style & 8) l->i[i].sel ^= by_user;
	reveal(w);
	if (by_user && (was != i || w->style & 8 || 1) && (w->style & 1) && wnd_get(h)) tell(w, 1);
}
static void list_free(struct list *l) { for (int i = 0; i < l->n; i++) free(l->i[i].s); l->n = 0, l->cur = -1, l->top = 0; }

PROC(listbox)
{
	SELF;
	struct list *l = LS(w);
	struct rect r;
	if (!l && msg != 0x81) return def_proc(w, msg, wp, lp);
	switch (msg) {
	case 0x81:
		l = w->ctl = calloc(1, sizeof *l);
		l->cur = -1;
		l->h = fonts[0].h;
		return 1;
	case 0x01:
		if (w->style & 0x30) {
			u32 m[6] = { 2, w->id & 0xFFFF, 0, 0, (u32)l->h, 0 };
			send(w->parent, 0x2C, w->id & 0xFFFF, (u32)m);
			if (m[4] > 0 && m[4] < 200) l->h = (int)m[4];
		}
		return 0;
	case 0x82: list_free(l); free(l->i); free(l); w->ctl = NULL; return 0;
	case 0x0F: { HANDLE dc = paint_begin(w, &r); list_draw(w, dc); paint_end(dc); return 0; }
	case 0x14: return 1;
	case 0x30: def_proc(w, msg, wp, 0); if (!(w->style & 0x30)) l->h = font_of(wp)->h; list_bar(w); invalidate(w, NULL, 0); return 0;
	case 0x05: list_bar(w); return 0;
	case 0x0A: invalidate(w, NULL, 0); return 0;
	case 0x07: l->focus = 1; if (l->cur < 0 && l->n) l->cur = -1; invalidate(w, NULL, 0); if (w->style & 1) tell(w, 4); return 0;
	case 0x08: l->focus = 0; invalidate(w, NULL, 0); if (w->style & 1) tell(w, 5); return 0;
	case 0x87: return 0x81;
	case 0x201: case 0x203: {
		int i = l->top + (int16_t)(lp >> 16) / l->h;
		set_focus(w);
		if (i >= l->n) return 0;
		pick(w, i, 1);
		if (wnd_get(h) && msg == 0x203 && (w->style & 1)) tell(w, 2);
		if (wnd_get(h) && l->combo) send(l->owner, 0x8001, (u32)l->cur, 0);
		return 0;
	}
	case 0x100: {
		int i = l->cur, k = rows(w);
		switch (wp) {
		case 0x26: i--; break; case 0x28: i++; break; case 0x21: i -= k - 1; break; case 0x22: i += k - 1; break;
		case 0x24: i = 0; break; case 0x23: i = l->n - 1; break;
		case 0x20: if ((w->style & 8) && i >= 0) { pick(w, i, 1); } return 0;
		default: return 0;
		}
		if (i >= l->n) i = l->n - 1;
		if (i < 0) i = 0;
		if (i != l->cur && l->n) pick(w, i, !(w->style & 8));
		return 0;
	}
	case 0x115: {
		int k = rows(w);
		l->top += wp == 0 ? -1 : wp == 1 ? 1 : wp == 2 ? 1 - k : wp == 3 ? k - 1 : 0;
		if (l->top > l->n - k) l->top = l->n - k;
		if (l->top < 0) l->top = 0;
		list_bar(w);
		invalidate(w, NULL, 0);
		return 0;
	}
	case 0x180: return (u32)list_add(w, -2, lp);
	case 0x181: return (u32)list_add(w, (int)wp, lp);
	case 0x182:
		if (wp >= (u32)l->n) return INVALID;
		free(l->i[wp].s);
		memmove(l->i + wp, l->i + wp + 1, (size_t)(l->n - (int)wp - 1) * sizeof *l->i);
		l->n--;
		if (l->cur == (int)wp) l->cur = -1;
		else if (l->cur > (int)wp) l->cur--;
		list_bar(w);
		invalidate(w, NULL, 0);
		return (u32)l->n;
	case 0x184: list_free(l); list_bar(w); invalidate(w, NULL, 0); return 0;
	case 0x185: if (lp < (u32)l->n) l->i[lp].sel = wp != 0; invalidate(w, NULL, 0); return 0;
	case 0x186: l->cur = (int)wp < l->n ? (int)wp : -1; if (l->cur < -1) l->cur = -1; reveal(w); return (u32)l->cur;
	case 0x187: return wp < (u32)l->n && (w->style & 8 ? l->i[wp].sel : (int)wp == l->cur);
	case 0x188: case 0x19F: return (u32)l->cur;
	case 0x189: if (wp >= (u32)l->n) return INVALID; if (is_text(w)) strcpy((char *)lp, l->i[wp].s); else *(u32 *)lp = l->i[wp].data; return (u32)strlen(l->i[wp].s);
	case 0x18A: return wp < (u32)l->n ? (u32)strlen(l->i[wp].s) : INVALID;
	case 0x18B: return (u32)l->n;
	case 0x18C: { int i = list_find(w, (int)wp, (const char *)lp, 0); if (i >= 0) pick(w, i, 0); return (u32)i; }
	case 0x18E: return (u32)l->top;
	case 0x18F: return (u32)list_find(w, (int)wp, (const char *)lp, 0);
	case 0x1A2: return (u32)list_find(w, (int)wp, (const char *)lp, 1);
	case 0x197: l->top = (int)wp; list_bar(w); invalidate(w, NULL, 0); return 0;
	case 0x198: r = client(w); *(struct rect *)lp = (struct rect){ 0, ((int)wp - l->top) * l->h, r.r, ((int)wp - l->top + 1) * l->h }; return 1;
	case 0x199: return wp < (u32)l->n ? l->i[wp].data : INVALID;
	case 0x19A: if (wp >= (u32)l->n) return INVALID; l->i[wp].data = lp; return 0;
	case 0x1A0: l->h = (int)lp & 0xFFFF; list_bar(w); invalidate(w, NULL, 0); return 0;
	case 0x1A1: return (u32)l->h;
	}
	return def_proc(w, msg, wp, lp);
}

/* A selection box: its list is a LISTBOX, a child of the top window while it is open */
struct combo { struct wnd *list; int focus, open; };
#define CB(w) ((struct combo *)(w)->ctl)
static void drop(struct wnd *w, int yes)
{
	struct combo *c = CB(w);
	if (c->open == yes) return;
	c->open = yes;
	if (yes) {
		struct wnd *t = root_of(w), *l = c->list;
		int x = 0, y = 0, n = LS(l)->n, k;
		for (struct wnd *p = w; p != t; p = p->parent) x += p->r.l + (p != w ? p->in.l : 0), y += p->r.t + (p != w ? p->in.t : 0);
		k = (n < 1 ? 1 : n > 8 ? 8 : n) * LS(l)->h + 2;
		if (l->parent != t) {
			for (struct wnd **e = &l->parent->child; *e; e = &(*e)->next) if (*e == l) { *e = l->next; break; }
			l->parent = t;
		} else
			for (struct wnd **e = &t->child; *e; e = &(*e)->next) if (*e == l) { *e = l->next; break; }
		l->next = t->child;             /* in front of all; but drawn last, too */
		t->child = l;
		y += w->r.b - w->r.t;
		if (y + k > client(t).b) y -= k + w->r.b - w->r.t;
		move_wnd(l, x, y, w->r.r - w->r.l, k);
		show(l, 1);
	} else
		show(c->list, 0);
	tell(w, yes ? 7 : 8);
}
PROC(combobox)
{
	SELF;
	struct combo *c = CB(w);
	struct rect r;
	if (!c && msg != 0x81) return def_proc(w, msg, wp, lp);
	switch (msg) {
	case 0x81: w->ctl = calloc(1, sizeof *c); return 1;
	case 0x01: {
		int cy = fonts[0].h + 8;
		c->list = wnd_get(make_wnd(0, "LISTBOX", "", WS_CHILD | WS_BORDER | (w->style & 0x100 ? 2 : 0), 0, 0, 10, 10, w, 0xFFFE, w->inst, 0));
		LS(c->list)->combo = 1;
		LS(c->list)->owner = w;
		w->r.b = w->r.t + cy;           /* (what was given is the height of the open list) */
		return 0;
	}
	case 0x05: if (w->r.b - w->r.t > fonts[0].h + 8) w->r.b = w->r.t + fonts[0].h + 8; return 0;
	case 0x02: if (c->list && c->list->parent != w) destroy(c->list); return 0;
	case 0x82: free(c); w->ctl = NULL; return 0;
	case 0x14: return 1;
	case 0x0F: {
		HANDLE dc = paint_begin(w, &r);
		struct dc *d = dc_get(dc);
		struct list *l = LS(c->list);
		r = client(w);
		d->font = w->font ? w->font : stock(17);
		frame3d(d, &r, 0x808080, 0xFFFFFF);
		frame3d(d, &r, 0, 0xDFDFDF);
		fill(d, r.l, r.t, r.r, r.b, 0xFFFFFF);
		struct rect b = { r.r - 16, r.t, r.r, r.b }, t = { r.l + 2, r.t, r.r - 17, r.b };
		if (c->focus) fill(d, r.l + 1, r.t + 1, r.r - 17, r.b - 1, 0x800000);
		d->text = c->focus ? 0xFFFFFF : off(w) ? 0x808080 : 0;
		d->opaque = 0;
		if (l->cur >= 0) draw_text(d, l->i[l->cur].s, -1, &t, 0x824);
		fill(d, b.l, b.t, b.r, b.b, 0xC0C0C0);
		for (int i = 0; i < 4; i++) fill(d, b.l + 4 + i, (b.t + b.b) / 2 - 1 + i, b.l + 11 - i, (b.t + b.b) / 2 + i, 0);
		frame3d(d, &b, 0xFFFFFF, 0);
		paint_end(dc);
		return 0;
	}
	case 0x30: def_proc(w, msg, wp, 0); if (c->list) send(c->list, 0x30, wp, 0); invalidate(w, NULL, 0); return 0;
	case 0x07: c->focus = 1; invalidate(w, NULL, 0); return 0;
	case 0x08: c->focus = 0; invalidate(w, NULL, 0); if (wp != c->list->h) drop(w, 0); return 0;
	case 0x201: case 0x203: set_focus(w); drop(w, !c->open); return 0;
	case 0x8001: drop(w, 0); set_focus(w); invalidate(w, NULL, 0); tell(w, 9); if (wnd_get(h)) tell(w, 1); return 0;
	case 0x100: {
		struct list *l = LS(c->list);
		int i = l->cur + (wp == 0x28) - (wp == 0x26);
		if (i != l->cur && i >= 0 && i < l->n) { pick(c->list, i, 0); invalidate(w, NULL, 0); tell(w, 1); }
		return 0;
	}
	case 0x87: return 0x81;
	case 0x143: return send(c->list, 0x180, 0, lp);
	case 0x144: return send(c->list, 0x182, wp, 0);
	case 0x146: return send(c->list, 0x18B, 0, 0);
	case 0x147: return send(c->list, 0x188, 0, 0);
	case 0x148: return send(c->list, 0x189, wp, lp);
	case 0x149: return send(c->list, 0x18A, wp, 0);
	case 0x14A: return send(c->list, 0x181, wp, lp);
	case 0x14B: invalidate(w, NULL, 0); return send(c->list, 0x184, 0, 0);
	case 0x14C: return send(c->list, 0x18F, wp, lp);
	case 0x14D: { u32 i = send(c->list, 0x18C, wp, lp); invalidate(w, NULL, 0); return i; }
	case 0x14E: { u32 i = send(c->list, 0x186, wp, 0); invalidate(w, NULL, 0); return i; }
	case 0x14F: drop(w, wp != 0); return 1;
	case 0x150: return send(c->list, 0x199, wp, 0);
	case 0x151: return send(c->list, 0x19A, wp, lp);
	case 0x157: return (u32)c->open;
	case 0x158: return send(c->list, 0x1A2, wp, lp);
	case 0x0D: { struct list *l = LS(c->list); const char *s = l->cur >= 0 ? l->i[l->cur].s : ""; if (!wp) return 0; strncpy((char *)lp, s, wp); ((char *)lp)[wp - 1] = 0; return (u32)strlen((char *)lp); }
	case 0x0E: { struct list *l = LS(c->list); return l->cur >= 0 ? (u32)strlen(l->i[l->cur].s) : 0; }
	}
	return def_proc(w, msg, wp, lp);
}

/* ---- input ------------------------------------------------------------------------------------------------------ */

struct edit { int a, b, top, left, focus, limit, *line, lines, read; };        /* selected from a to b (the caret) */
#define ED(w) ((struct edit *)(w)->ctl)
#define MULTI(w) ((w)->style & 4)
static const struct font *ef(struct wnd *w) { return font_of(w->font ? w->font : stock(17)); }

static void wrap(struct wnd *w)                 /* where the lines begin */
{
	struct edit *e = ED(w);
	const struct font *f = ef(w);
	int wide = client(w).r - 6, n = 0, cap = 16, x = 0, brk = -1;
	const char *s = w->text;
	int *l = malloc((size_t)cap * sizeof *l);
	l[n++] = 0;
	for (int i = 0; MULTI(w) && s[i]; i++) {
		if (n + 1 >= cap) l = realloc(l, (size_t)(cap *= 2) * sizeof *l);
		if (s[i] == '\n') { l[n++] = i + 1, x = 0, brk = -1; continue; }
		if ((u8)s[i] < 32) continue;
		x += f->w[(u8)s[i] - 32];
		if (s[i] == ' ') brk = i + 1;
		else if (x > wide && !(w->style & 0x80) && i > l[n - 1]) {
			int at = brk > l[n - 1] ? brk : i;
			l[n++] = at;
			x = text_width(f, s + at, i + 1 - at), brk = -1;
		}
	}
	free(e->line);
	e->line = l, e->lines = n;
	set_scroll(w, e->top, n, client(w).b / f->h);
	e->top = w->sbpos;
}
static int line_of(const struct edit *e, int at) { int i = 0; while (i + 1 < e->lines && e->line[i + 1] <= at) i++; return i; }
static int line_len(struct wnd *w, int i)
{
	struct edit *e = ED(w);
	int end = i + 1 < e->lines ? e->line[i + 1] : (int)strlen(w->text);
	while (end > e->line[i] && (w->text[end - 1] == '\n' || w->text[end - 1] == '\r')) end--;
	return end - e->line[i];
}
static int at_xy(struct wnd *w, int x, int y)
{
	struct edit *e = ED(w);
	const struct font *f = ef(w);
	int i = MULTI(w) ? e->top + (y < 0 ? 0 : y) / f->h : 0, p, n;
	if (i >= e->lines) i = e->lines - 1;
	p = e->line[i], n = line_len(w, i);
	x += e->left - 3;
	for (int k = 0; k < n; k++) {
		int cw = (u8)w->text[p + k] >= 32 ? f->w[(u8)w->text[p + k] - 32] : 0;
		if (x < cw / 2) return p + k;
		x -= cw;
	}
	return p + n;
}
static void edit_draw(struct wnd *w, HANDLE dc)
{
	struct edit *e = ED(w);
	struct dc *d = dc_get(dc);
	struct rect r = client(w);
	const struct font *f = ef(w);
	int grey = off(w) || (e->read && 0), lo = e->a < e->b ? e->a : e->b, hi = e->a < e->b ? e->b : e->a;
	u32 br = ctl_brush(w, dc, grey ? 0x138 : 0x133), text = grey ? 0x808080 : d->text;
	char stars[256];
	brush_fill(d, &r, br);
	d->opaque = 0;
	for (int i = MULTI(w) ? e->top : 0, y = MULTI(w) ? 1 : (r.b - f->h) / 2; i < e->lines && y < r.b; i++, y += f->h) {
		int p = e->line[i], n = line_len(w, i), x = 3 - e->left;
		const char *s = w->text + p;
		if (w->style & 0x20) {
			if (n > 255) n = 255;
			memset(stars, '*', (size_t)n);
			s = stars;
		}
		if ((w->style & 3) == 1) x = (r.r - text_width(f, s, n)) / 2;
		d->text = text;
		text_out(d, x, y, s, n, f);
		if (e->focus && hi > p && lo < p + n) {
			int k = lo > p ? lo - p : 0, m = (hi < p + n ? hi - p : n) - k, sx = x + text_width(f, s, k);
			fill(d, sx, y, sx + text_width(f, s + k, m), y + f->h, 0x800000);
			d->text = 0xFFFFFF;
			text_out(d, sx, y, s + k, m, f);
		}
		if (e->focus && !e->read && e->b >= p && e->b <= p + n && line_of(e, e->b) == i) {
			int cx = x + text_width(f, s, e->b - p);
			fill(d, cx, y, cx + 1, y + f->h, 0);
		}
	}
}
static void caret(struct wnd *w, int at, int keep)
{
	struct edit *e = ED(w);
	int n = (int)strlen(w->text);
	e->b = at < 0 ? 0 : at > n ? n : at;
	if (!keep) e->a = e->b;
	if (MULTI(w)) {
		int l = line_of(e, e->b), k = client(w).b / ef(w)->h;
		if (l < e->top) e->top = l;
		if (l >= e->top + k) e->top = l - k + 1;
		set_scroll(w, e->top, e->lines, k);
	} else {
		int x = text_width(ef(w), w->text, e->b), c = client(w).r - 8;
		if (x < e->left) e->left = x;
		if (x > e->left + c) e->left = x - c;
	}
	invalidate(w, NULL, 0);
}
static void put_in(struct wnd *w, const char *s, int told)      /* in place of what is selected */
{
	struct edit *e = ED(w);
	int lo = e->a < e->b ? e->a : e->b, hi = e->a < e->b ? e->b : e->a, n = (int)strlen(w->text), k = (int)strlen(s);
	if (e->limit && n - (hi - lo) + k > e->limit) return;
	char *t = malloc((size_t)(n + k + 1));
	if (!t) return;
	memcpy(t, w->text, (size_t)lo);
	memcpy(t + lo, s, (size_t)k);
	strcpy(t + lo + k, w->text + hi);
	free(w->text);
	w->text = t;
	wrap(w);
	caret(w, lo + k, 0);
	if (told) tell(w, 0x400), tell(w, 0x300);
}
PROC(edit)
{
	SELF;
	struct edit *e = ED(w);
	struct rect r;
	if (!e && msg != 0x81) return def_proc(w, msg, wp, lp);
	switch (msg) {
	case 0x81: e = w->ctl = calloc(1, sizeof *e); e->read = (w->style & 0x800) != 0; e->limit = MULTI(w) ? 0 : 32767; wrap(w); return 1;
	case 0x82: free(e->line); free(e); w->ctl = NULL; return 0;
	case 0x14: return 1;
	case 0x0F: { HANDLE dc = paint_begin(w, &r); edit_draw(w, dc); paint_end(dc); return 0; }
	case 0x0C: def_proc(w, msg, wp, lp); e->a = e->b = e->top = e->left = 0; wrap(w); invalidate(w, NULL, 0); if (!MULTI(w)) tell(w, 0x400), tell(w, 0x300); return 1;
	case 0x30: def_proc(w, msg, wp, 0); wrap(w); invalidate(w, NULL, 0); return 0;
	case 0x05: wrap(w); return 0;
	case 0x0A: invalidate(w, NULL, 0); return 0;
	case 0x07: e->focus = 1; invalidate(w, NULL, 0); tell(w, 0x100); return 0;
	case 0x08: e->focus = 0; invalidate(w, NULL, 0); tell(w, 0x200); return 0;
	case 0x87: return 0x89 | (MULTI(w) && (w->style & 0x1000) ? 4 : 0);
	case 0x201: set_focus(w); set_capture(w); caret(w, at_xy(w, (int16_t)lp, (int16_t)(lp >> 16)), 0); return 0;
	case 0x200: if (capture == w) caret(w, at_xy(w, (int16_t)lp, (int16_t)(lp >> 16)), 1); return 0;
	case 0x202: if (capture == w) set_capture(NULL); return 0;
	case 0x203: e->a = 0; caret(w, (int)strlen(w->text), 1); return 0;
	case 0x102:
		if (e->read) return 0;
		if (wp == 8) {
			if (e->a == e->b && e->b) e->a = e->b - 1;
			if (e->a != e->b) put_in(w, "", 1);
		} else if (wp == 13) {
			if (MULTI(w)) put_in(w, "\r\n", 1);
		} else if (wp >= 32) {
			char s[2] = { (char)wp, 0 };
			put_in(w, s, 1);
		}
		return 0;
	case 0x100: {
		int l = line_of(e, e->b), n = (int)strlen(w->text), page = client(w).b / ef(w)->h - 1;
		switch (wp) {
		case 0x25: caret(w, e->b - 1, 0); break;
		case 0x27: caret(w, e->b + 1, 0); break;
		case 0x24: caret(w, e->line[l], 0); break;
		case 0x23: caret(w, e->line[l] + line_len(w, l), 0); break;
		case 0x26: if (l) caret(w, e->line[l - 1], 0); break;
		case 0x28: if (l + 1 < e->lines) caret(w, e->line[l + 1], 0); break;
		case 0x21: caret(w, e->line[l > page ? l - page : 0], 0); break;
		case 0x22: caret(w, e->line[l + page < e->lines ? l + page : e->lines - 1], 0); break;
		case 0x2E: if (!e->read) { if (e->a == e->b && e->b < n) e->b++; if (e->a != e->b) put_in(w, "", 1); } break;
		}
		return 0;
	}
	case 0x115: {
		int k = client(w).b / ef(w)->h;
		e->top += wp == 0 ? -1 : wp == 1 ? 1 : wp == 2 ? 1 - k : wp == 3 ? k - 1 : 0;
		if (e->top > e->lines - k) e->top = e->lines - k;
		if (e->top < 0) e->top = 0;
		set_scroll(w, e->top, e->lines, k);
		invalidate(w, NULL, 0);
		return 0;
	}
	case 0xB0: if (wp) *(u32 *)wp = (u32)(e->a < e->b ? e->a : e->b); if (lp) *(u32 *)lp = (u32)(e->a < e->b ? e->b : e->a); return (u32)e->a | (u32)e->b << 16;
	case 0xB1: e->a = (int)wp < 0 ? 0 : (int)wp; caret(w, lp == INVALID ? (int)strlen(w->text) : (int)lp, 1); if ((int)wp < 0) e->a = e->b; return 0;
	case 0xB6: e->top += (int)lp; if (e->top > e->lines - 1) e->top = e->lines - 1; if (e->top < 0) e->top = 0; wrap(w); invalidate(w, NULL, 0); return 1;
	case 0xB7: caret(w, e->b, 1); return 1;
	case 0xBA: return (u32)e->lines;
	case 0xC2: put_in(w, (const char *)lp, 1); return 0;
	case 0xC5: e->limit = (int)wp; return 0;
	case 0xCF: e->read = wp != 0; invalidate(w, NULL, 0); return 1;
	case 0xCE: return (u32)e->top;
	case 0xC9: return (u32)line_of(e, wp == INVALID ? e->b : (int)wp);
	case 0xBB: return wp == INVALID ? (u32)e->line[line_of(e, e->b)] : wp < (u32)e->lines ? (u32)e->line[wp] : INVALID;
	}
	return def_proc(w, msg, wp, lp);
}

/* ---- progress --------------------------------------------------------------------------------------------------------- */

struct progress { int lo, hi, pos, step; };
PROC(progress)
{
	SELF;
	struct progress *p = w->ctl;
	struct rect r;
	int was;
	if (!p && msg != 0x81) return def_proc(w, msg, wp, lp);
	switch (msg) {
	case 0x81: p = w->ctl = calloc(1, sizeof *p); p->hi = 100, p->step = 10; return 1;
	case 0x82: free(p); w->ctl = NULL; return 0;
	case 0x14: return 1;
	case 0x0F: {
		HANDLE dc = paint_begin(w, &r);
		struct dc *d = dc_get(dc);
		r = client(w);
		frame3d(d, &r, 0x808080, 0xFFFFFF);
		fill(d, r.l, r.t, r.r, r.b, 0xC0C0C0);
		int full = p->hi > p->lo ? (int)((int64_t)(r.r - r.l) * (p->pos - p->lo) / (p->hi - p->lo)) : 0, bw = (r.b - r.t) * 2 / 3 + 2;
		for (int x = r.l + 1; x < r.l + full; x += bw) fill(d, x, r.t + 1, x + bw - 2 < r.r - 1 ? x + bw - 2 : r.r - 1, r.b - 1, 0x800000);
		paint_end(dc);
		return 0;
	}
	case 0x401: was = p->lo | p->hi << 16; p->lo = (int)(lp & 0xFFFF), p->hi = (int)(lp >> 16); invalidate(w, NULL, 0); return (u32)was;
	case 0x406: p->lo = (int)wp, p->hi = (int)lp; invalidate(w, NULL, 0); return 0;
	case 0x402: case 0x403: case 0x405:
		was = p->pos;
		p->pos = msg == 0x402 ? (int)wp : p->pos + (msg == 0x403 ? (int)wp : p->step);
		if (p->pos > p->hi) p->pos = p->hi;
		if (p->pos < p->lo) p->pos = p->lo;
		if (p->pos != was) invalidate(w, NULL, 0);
		return (u32)was;
	case 0x404: was = p->step; p->step = (int)wp; return (u32)was;
	}
	return def_proc(w, msg, wp, lp);
}

void controls_init(void)
{
	add_class("BUTTON", (u32)button, 8, 0, 0);
	add_class("STATIC", (u32)fixed, 8, 0, 0);
	add_class("LISTBOX", (u32)listbox, 8, 0, 0);
	add_class("COMBOBOX", (u32)combobox, 8, 0, 0);
	add_class("EDIT", (u32)edit, 8, 0, 0);
	add_class("SCROLLBAR", (u32)fixed, 0, 0, 0);
	add_class("msctls_progress32", (u32)progress, 0, 0, 0);
	/* these are only there: an empty field where one is used */
	static const char *const more[] = { "msctls_trackbar32", "msctls_updown32", "msctls_statusbar32", "msctls_hotkey32", "SysTabControl32", "SysTreeView32", "SysListView32",
		"SysHeader32", "SysAnimate32", "ToolbarWindow32", "tooltips_class32", "RICHEDIT", "MDICLIENT" };
	for (unsigned i = 0; i < sizeof more / sizeof *more; i++)
		add_class(more[i], (u32)fixed, 0, 0, 16);
}
