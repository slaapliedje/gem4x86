/*
 * USER32: windows, messages, dialogs. A top window is a GEM window; what is in it is drawn in memory (gdi32.c), its
 * controls too, and goes from there to the screen whenever the program looks for messages, and when GEM asks for it.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gem.h>
#include <osbind.h>
#include <mintbind.h>
#include "user.h"
#include <ctype.h>

int screen_w = 640, screen_h = 480;
static int vh = -1;                             /* the VDI's handle; -1: GEM is not started yet */
static GRECT desk;
static struct wnd *tops;                        /* all without a parent, the front one first */
struct wnd *focus, *capture;
static struct wnd *active;
static u32 hw(struct wnd *w);
#define NW 1024
static struct wnd *table[NW];

struct msg { u32 h, msg, wp, lp, time; s32 x, y; };
static struct { struct msg m; u32 tid; } queue[256];   /* each for one thread */
static int queued;
static int quit_code;
static u32 quitting;                            /* the thread that is to quit */
static struct { u32 h, id, ms, next, proc, tid; } timers[32];
static int mx, my, mb;                          /* the mouse, as it was told last */

/* ---- windows ------------------------------------------------------------------------------------ */

struct wnd *wnd_get(HANDLE h) { return h >= 0x100 && !(h & 3) && (h - 0x100) / 4 < NW ? table[(h - 0x100) / 4] : NULL; }
struct wnd *root_of(struct wnd *w) { while (w->parent) w = w->parent; return w; }
struct rect client(const struct wnd *w)
{
	return (struct rect){ 0, 0, w->r.r - w->r.l - w->in.l - w->in.r, w->r.b - w->r.t - w->in.t - w->in.b };
}
/* where its client area's corner is: in the top window's, or on the screen */
static void origin(const struct wnd *w, int *x, int *y, int screen)
{
	*x = *y = 0;
	for (; w; w = w->parent) {
		if (!w->parent && !screen)
			return;
		*x += w->r.l + w->in.l;
		*y += w->r.t + w->in.t;
	}
}
/* A game that takes the screen by DirectDraw gets its window put over all of it, wherever it was; 0: back again */
static u32 over_all;
void dx_window(u32 h, int w, int hh);
void dx_window(u32 h, int w, int hh)
{
	static struct rect was, in;
	struct wnd *n = h ? wnd_get(h) : NULL, *o = over_all ? wnd_get(over_all) : NULL;
	if (o) o->r = was, o->in = in;
	over_all = 0;
	if (!n || n->parent) return;
	was = n->r, in = n->in;
	memset(&n->in, 0, sizeof n->in);
	n->r = (struct rect){ 0, 0, w, hh };
	over_all = h;
}
static int visible(const struct wnd *w)
{
	for (; w; w = w->parent)
		if (!(w->style & WS_VISIBLE))
			return 0;
	return 1;
}

u32 send(struct wnd *w, u32 msg, u32 wp, u32 lp) { return w ? (u32)callw(w->proc, 4, w->h, msg, wp, lp) : 0; }
static u32 tid_of(u32 h) { struct wnd *w = wnd_get(h); return w ? w->tid : teb->tid; }
static void post_to(u32 tid, u32 h, u32 msg, u32 wp, u32 lp, int front)
{
	if (queued == 256) return;
	if (front) memmove(queue + 1, queue, (size_t)queued * sizeof *queue);
	int i = front ? 0 : queued;
	queue[i].m = (struct msg){ h, msg, wp, lp, ticks(), mx, my };
	queue[i].tid = tid;
	queued++;
}
void post_thread(u32 tid, u32 msg, u32 wp, u32 lp) { post_to(tid, 0, msg, wp, lp, 0); }
void post(u32 h, u32 msg, u32 wp, u32 lp) { post_to(tid_of(h), h, msg, wp, lp, 0); }
u32 tell(struct wnd *w, u32 code) { return send(w->parent, 0x111, (w->id & 0xFFFF) | code << 16, w->h); }

static struct cls *classes;
static struct cls *find_class(const char *n)
{
	for (struct cls *c = classes; c; c = c->next)
		if ((u32)n < 65536 ? 0 : !strcasecmp(c->name, n))
			return c;
	return NULL;
}
void add_class(const char *name, u32 proc, u32 style, u32 extra, u32 brush)
{
	struct cls *c = calloc(1, sizeof *c);
	strncpy(c->name, name, 63);
	c->proc = proc, c->style = style, c->extra = extra, c->brush = brush;
	c->next = classes;
	classes = c;
}

/* ---- on the screen -------------------------------------------------------------------------------- */

static void gem_start(void)
{
	short in[11] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2 }, out[57], d, h;
	if (vh >= 0)
		return;
	if (appl_init() < 0)
		trouble("it needs the desktop: start it from there");
	h = graf_handle(&d, &d, &d, &d);
	v_opnvwk(in, &h, out);
	vh = h;
	screen_w = out[0] + 1, screen_h = out[1] + 1;
	wind_get_grect(0, WF_WORKXYWH, &desk);
	short b, k, x, y;
	graf_mkstate(&x, &y, &b, &k);
	mx = x, my = y;
	graf_mouse(ARROW, NULL);
	vq_extnd((short)vh, 1, out);
	if (out[4] != 16)
		trouble("Windows programs need a screen with 16 bits a pixel");
}
/* What went wrong, in an alert; 0: there is no desktop to show it on */
int gem_trouble(const char *t);
int gem_trouble(const char *t)
{
	static int busy;
	char s[260], *o = s + sprintf(s, "[3][Windows program:|");
	int col = 0;
	if (busy++ || (vh < 0 && appl_init() < 0))
		return 0;
	for (; *t && o < s + 190; t++) {
		if (col > 28 && *t == ' ') { *o++ = '|', col = 0; continue; }
		*o++ = *t == '[' || *t == ']' || *t == '|' ? '/' : *t, col++;
	}
	strcpy(o, "][ End ]");
	graf_mouse(ARROW, NULL);
	form_alert(1, s);
	return 1;
}
void gem_end(void);
void gem_end(void)
{
	if (vh < 0)
		return;
	for (struct wnd *w = tops; w; w = w->next)
		if (w->gem) {
			wind_close((short)w->gem);
			wind_delete((short)w->gem);
			w->gem = 0;
		}
	v_clsvwk((short)vh);
	appl_exit();
	vh = -1;
}

static short kind_of(const struct wnd *w)
{
	short k = 0;
	if ((w->style & WS_CAPTION) == WS_CAPTION) {
		k = NAME | MOVER;
		if (w->style & 0x80000) k |= CLOSER;
	}
	return k;
}

/* Part of a window's picture to the screen, wherever the window can be seen */
static void blit(struct wnd *w, const struct rect *q)
{
	GRECT work, r;
	MFDB s, d;
	short p[8];
	if (!w->gem || !w->s)
		return;
	wind_get_grect((short)w->gem, WF_WORKXYWH, &work);
	memset(&d, 0, sizeof d);
	s = (MFDB){ .fd_addr = w->s->px, .fd_w = (short)((w->s->w + 15) & ~15), .fd_h = (short)w->s->h, .fd_wdwidth = (short)(w->s->w / 16), .fd_stand = 0, .fd_nplanes = 16 };
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, NULL);
	for (wind_get_grect((short)w->gem, WF_FIRSTXYWH, &r); r.g_w && r.g_h; wind_get_grect((short)w->gem, WF_NEXTXYWH, &r)) {
		struct rect a = { r.g_x - work.g_x, r.g_y - work.g_y, r.g_x - work.g_x + r.g_w, r.g_y - work.g_y + r.g_h };
		struct rect all = { 0, 0, w->s->w, w->s->h };
		if (!rect_and(&a, q) || !rect_and(&a, &all))
			continue;
		p[0] = (short)a.l, p[1] = (short)a.t, p[2] = (short)(a.r - 1), p[3] = (short)(a.b - 1);
		p[4] = (short)(a.l + work.g_x), p[5] = (short)(a.t + work.g_y), p[6] = (short)(p[4] + p[2] - p[0]), p[7] = (short)(p[5] + p[3] - p[1]);
		vs_clip((short)vh, 0, p);
		vro_cpyfm((short)vh, S_ONLY, p, &s, &d);
	}
	graf_mouse(M_ON, NULL);
	wind_update(END_UPDATE);
}
static void flush(void)
{
	for (struct wnd *w = tops; w; w = w->next)
		if (w->s && w->s->dirty.l < w->s->dirty.r) {
			struct rect r = w->s->dirty;
			w->s->dirty = (struct rect){ 0, 0, 0, 0 };
			blit(w, &r);
		}
}

static void new_surface(struct wnd *w)
{
	struct rect c = client(w);
	int cx = c.r < 1 ? 1 : c.r, cy = c.b < 1 ? 1 : c.b, row;
	/* Some games make a window of 8192 x 8192 to catch the mouse with: that would be 128 MB */
	gem_start();
	if (cx > 2 * screen_w) cx = 2 * screen_w;
	if (cy > 2 * screen_h) cy = 2 * screen_h;
	row = (cx + 15) & ~15;                  /* the VDI wants whole words of 16 */
	if (!w->s)
		w->s = calloc(1, sizeof *w->s);
	if (w->s->w == row && w->s->h == cy)
		return;
	free(w->s->px);
	w->s->px = calloc((size_t)(row * cy), 2);
	if (!w->s->px)
		trouble("no memory for a window");
	w->s->w = row, w->s->h = cy;
	invalidate(w, NULL, 1);
}

static void gem_place(struct wnd *w, int open)
{
	struct rect c = client(w);
	GRECT work = { (short)(w->r.l + w->in.l), (short)(w->r.t + w->in.t), (short)c.r, (short)c.b }, o;
	short k = kind_of(w);
	gem_start();
	wind_calc_grect(WC_BORDER, k, &work, &o);
	if (o.g_x + o.g_w > desk.g_x + desk.g_w) o.g_x = (short)(desk.g_x + desk.g_w - o.g_w);
	if (o.g_y + o.g_h > desk.g_y + desk.g_h) o.g_y = (short)(desk.g_y + desk.g_h - o.g_h);
	if (o.g_x < desk.g_x) o.g_x = desk.g_x;
	if (o.g_y < desk.g_y) o.g_y = desk.g_y;
	if (open && !w->gem) {
		w->gem = wind_create_grect(k, &desk);
		if (w->gem <= 0)
			trouble("there are too many windows");
		if (k & NAME)
			wind_set_str((short)w->gem, WF_NAME, w->text ? w->text : "");
		wind_open_grect((short)w->gem, &o);
	} else if (w->gem)
		wind_set_grect((short)w->gem, WF_CURRXYWH, &o);
	wind_calc_grect(WC_WORK, k, &o, &work);
	int dx = work.g_x - w->in.l - w->r.l, dy = work.g_y - w->in.t - w->r.t;
	w->r.l += dx, w->r.r += dx, w->r.t += dy, w->r.b += dy;
}

/* ---- painting ---------------------------------------------------------------------------------------- */

void invalidate(struct wnd *w, const struct rect *r, int erase)
{
	struct rect a = client(w);
	if (r && !rect_and(&a, r))
		return;
	if (w->upd.l < w->upd.r) {
		if (a.l > w->upd.l) a.l = w->upd.l;
		if (a.t > w->upd.t) a.t = w->upd.t;
		if (a.r < w->upd.r) a.r = w->upd.r;
		if (a.b < w->upd.b) a.b = w->upd.b;
	}
	w->upd = a;
	w->erase |= erase;
	if (!r && erase)
		w->nc = 1;
}

static HANDLE dc_of(struct wnd *w, const struct rect *only)
{
	struct wnd *t = root_of(w);
	int x, y;
	if (!t->s)
		new_surface(t);
	origin(w, &x, &y, 0);
	struct rect clip = client(w);
	clip.l += x, clip.r += x, clip.t += y, clip.b += y;
	if (only) {
		struct rect o = { only->l + x, only->t + y, only->r + x, only->b + y };
		rect_and(&clip, &o);
	}
	for (struct wnd *p = w->parent; p; p = p->parent) {
		int px, py;
		origin(p, &px, &py, 0);
		struct rect c = client(p);
		c.l += px, c.r += px, c.t += py, c.b += py;
		rect_and(&clip, &c);
	}
	if (clip.r < clip.l) clip.r = clip.l;
	return dc_new(t->s, x, y, &clip);
}
HANDLE client_dc(struct wnd *w) { return dc_of(w, NULL); }

static void draw_border(struct wnd *w)          /* a child's; a top window's is GEM's */
{
	struct rect r = { 0, 0, w->r.r - w->r.l, w->r.b - w->r.t };
	HANDLE h = client_dc(w->parent);
	struct dc *d = dc_get(h);
	if (!d) return;
	r.l += w->r.l, r.r += w->r.l, r.t += w->r.t, r.b += w->r.t;
	if (w->ex & EX_CLIENTEDGE) {
		frame3d(d, &r, 0x808080, 0xFFFFFF);
		frame3d(d, &r, 0, 0xC0C0C0);
	} else if (w->style & WS_BORDER)
		frame3d(d, &r, 0, 0);
	if (w->style & WS_VSCROLL) {
		int l = r.r - SBW, span = r.b - r.t - 2 * SBW, k = span, at = 0;
		struct rect b[2] = { { l, r.t, r.r, r.t + SBW }, { l, r.b - SBW, r.r, r.b } };
		fill(d, l, r.t, r.r, r.b, 0xE0E0E0);
		for (int i = 0; i < 2; i++) {
			struct rect q = b[i];
			fill(d, q.l, q.t, q.r, q.b, 0xC0C0C0);
			frame3d(d, &q, 0xFFFFFF, 0);
			for (int j = 0; j < 4; j++)
				fill(d, l + 7 - j, i ? q.b - 5 - j : q.t + 4 + j, l + 8 + j, i ? q.b - 4 - j : q.t + 5 + j, w->sbmax > w->sbpage ? 0 : 0x808080);
		}
		if (w->sbmax > w->sbpage && span > 16) {
			k = span * w->sbpage / w->sbmax;
			if (k < 10) k = 10;
			at = (span - k) * w->sbpos / (w->sbmax - w->sbpage);
			struct rect q = { l, r.t + SBW + at, r.r, r.t + SBW + at + k };
			fill(d, q.l, q.t, q.r, q.b, 0xC0C0C0);
			frame3d(d, &q, 0xFFFFFF, 0);
		}
	}
	dc_free(h);
}
void set_scroll(struct wnd *w, int pos, int max, int page)
{
	if (pos > max - page) pos = max - page;
	if (pos < 0) pos = 0;
	w->sbpos = pos, w->sbmax = max, w->sbpage = page;
	if ((w->style & WS_VSCROLL) && w->parent && visible(w))
		draw_border(w);
}

HANDLE paint_begin(struct wnd *w, struct rect *r)
{
	HANDLE dc;
	*r = w->upd;
	dc = dc_of(w, r);
	int e = w->erase;
	w->upd = (struct rect){ 0, 0, 0, 0 };
	w->erase = 0;
	if (w->nc && w->parent)
		draw_border(w);
	w->nc = 0;
	if (e)
		send(w, 0x14, dc, 0);
	for (struct wnd *c = w->child; c; c = c->next) {        /* they are drawn over it, afterwards */
		struct rect a = { r->l - c->r.l - c->in.l, r->t - c->r.t - c->in.t, r->r - c->r.l - c->in.l, r->b - c->r.t - c->in.t };
		if (c->style & WS_VISIBLE) {
			invalidate(c, &a, 1);
			c->nc = 1;
		}
	}
	return dc;
}
void paint_end(HANDLE dc) { dc_free(dc); }

static struct wnd *due(struct wnd *w)           /* the first to be painted: parents before children, the ones behind first */
{
	struct wnd *f = NULL;
	if (!(w->style & WS_VISIBLE))
		return NULL;
	if (w->upd.l < w->upd.r && w->upd.t < w->upd.b)
		return w;
	for (struct wnd *c = w->child; c; c = c->next) {
		struct wnd *x = due(c);
		if (x) f = x;
	}
	return f;
}
static void paint_one(struct wnd *w)
{
	struct rect was = w->upd;
	send(w, 0x0F, 0, 0);
	if (w->upd.l < w->upd.r && !memcmp(&was, &w->upd, sizeof was))  /* it doesn't want to */
		w->upd = (struct rect){ 0, 0, 0, 0 };
}
void update(struct wnd *w)
{
	struct wnd *d;
	for (int n = 0; visible(w) && (d = due(w)) && n < 500; n++)
		paint_one(d);
}

/* ---- making, moving, showing -------------------------------------------------------------------------- */

static struct rect insets(const struct wnd *w)
{
	struct rect i = { 0, 0, 0, 0 };
	if (!(w->style & WS_CHILD)) {
		if ((w->style & WS_CAPTION) == WS_CAPTION)
			i = (struct rect){ 3, 22, 3, 3 };
		return i;
	}
	int b = w->ex & EX_CLIENTEDGE ? 2 : w->style & WS_BORDER ? 1 : 0;
	return (struct rect){ b, b, b + (w->style & WS_VSCROLL ? SBW : 0), b };
}

void move_wnd(struct wnd *w, int x, int y, int cx, int cy)
{
	struct rect was = w->r;
	if (cx < 0) cx = 0;
	if (cy < 0) cy = 0;
	w->r = (struct rect){ x, y, x + cx, y + cy };
	if (w->parent) {
		if (visible(w) && memcmp(&was, &w->r, sizeof was)) {
			invalidate(w->parent, &was, 1);
			invalidate(w, NULL, 1);
		}
	} else {
		if (w->s) new_surface(w);
		if (w->gem) gem_place(w, 0);
	}
	struct rect c = client(w);
	send(w, 0x03, 0, (u32)(x & 0xFFFF) | (u32)y << 16);
	if (was.r - was.l != cx || was.b - was.t != cy)
		send(w, 0x05, 0, (u32)c.r | (u32)c.b << 16);
}

void show(struct wnd *w, int yes)
{
	int was = (w->style & WS_VISIBLE) != 0;
	if (was == yes && (w->parent || !yes || w->gem))
		return;
	send(w, 0x18, (u32)yes, 0);
	if (yes) {
		w->style |= WS_VISIBLE;
		if (!w->parent) {
			new_surface(w);
			gem_place(w, 1);
			struct wnd **e = &tops;         /* to the front */
			while (*e && *e != w) e = &(*e)->next;
			if (*e) *e = w->next;
			w->next = tops;
			tops = w;
			active = w;
			send(w, 0x86, 1, 0);
			send(w, 0x06, 1, 0);
			if (!focus || root_of(focus) != w)
				set_focus(w);
		}
		invalidate(w, NULL, 1);
	} else {
		w->style &= ~WS_VISIBLE;
		if (w->parent)
			invalidate(w->parent, &w->r, 1);
		else if (w->gem) {
			wind_close((short)w->gem);
			wind_delete((short)w->gem);
			w->gem = 0;
			if (active == w) {
				active = NULL;
				for (struct wnd *t = tops; t; t = t->next)
					if (t->gem) { active = t; break; }
			}
		}
		if (focus && (focus == w || !visible(focus)))
			set_focus(active);
	}
}

void set_text(struct wnd *w, const char *s)
{
	char *t = strdup(s ? s : "");
	free(w->text);
	w->text = t;
	if (w->gem && (kind_of(w) & NAME))
		wind_set_str((short)w->gem, WF_NAME, t);
}
void set_focus(struct wnd *w)
{
	struct wnd *was = focus;
	if (was == w)
		return;
	focus = w;
	if (was) send(was, 0x08, w ? w->h : 0, 0);
	if (w && focus == w) send(w, 0x07, was ? was->h : 0, 0);
}
void set_capture(struct wnd *w)
{
	struct wnd *was = capture;
	capture = w;
	if (was && was != w) send(was, 0x215, 0, w ? w->h : 0);
}

HANDLE make_wnd(u32 ex, const char *cn, const char *text, u32 style, int x, int y, int cx, int cy, struct wnd *parent, u32 id, u32 inst, u32 param)
{
	struct cls *c = find_class(cn);
	struct wnd *w = calloc(1, sizeof *w);
	if (w) w->tid = teb->tid;
	int i = 0;
	if (!c) {
		note("win: there is no window class %s", (u32)cn < 65536 ? "#" : cn);
		return fail(1407);
	}
	while (i < NW && table[i]) i++;
	if (i == NW || !w)
		return fail(8);
	table[i] = w;
	w->h = 0x100 + 4 * (u32)i;
	w->c = c;
	w->proc = c->proc;
	if (!strcasecmp(c->name, "COMBOBOX")) style &= ~WS_VSCROLL;     /* that is for its list */
	w->style = style & ~WS_VISIBLE;
	w->ex = ex;
	w->inst = inst;
	w->text = strdup("");
	w->extra = calloc(1, c->extra + 4);
	if (style & WS_CHILD) {
		w->parent = parent;
		w->id = id;
		struct wnd **e = &parent->child;
		while (*e) e = &(*e)->next;     /* the first one is in front */
		*e = w;
	} else {
		w->owner = parent ? root_of(parent) : NULL;
		w->next = tops;
		tops = w;
		if (x == (int)0x80000000) x = 40, y = 40;
		if (cx == (int)0x80000000) cx = 400, cy = 300;
	}
	w->r = (struct rect){ x, y, x + cx, y + cy };
	w->in = insets(w);
	u32 cs[12] = { param, inst, id, parent ? parent->h : 0, (u32)cy, (u32)cx, (u32)y, (u32)x, style, (u32)text, (u32)cn, ex };
	u32 h = w->h;
	if (!send(w, 0x81, 0, (u32)cs) || !wnd_get(h)) {
		if (wnd_get(h)) destroy(w);
		return 0;
	}
	if (text && (u32)text >= 65536 && !w->text[0])
		set_text(w, text);
	struct rect cr = client(w);
	send(w, 0x83, 0, (u32)&cs[0] * 0 + (u32)&w->r);         /* WM_NCCALCSIZE: whatever it says, the size is as above */
	if ((s32)send(w, 0x01, 0, (u32)cs) == -1) {
		destroy(w);
		return 0;
	}
	send(w, 0x05, 0, (u32)cr.r | (u32)cr.b << 16);
	send(w, 0x03, 0, (u32)(x & 0xFFFF) | (u32)y << 16);
	if (style & WS_VISIBLE)
		show(w, 1);
	return w->h;
}

void destroy(struct wnd *w)
{
	show(w, 0);
	send(w, 0x02, 0, 0);
	while (w->child)
		destroy(w->child);
	send(w, 0x82, 0, 0);
	for (struct wnd **e = w->parent ? &w->parent->child : &tops; *e; e = &(*e)->next)
		if (*e == w) {
			*e = w->next;
			break;
		}
	if (focus == w) focus = NULL;
	if (capture == w) capture = NULL;
	if (active == w) active = NULL;
	for (int i = 0; i < 32; i++)
		if (timers[i].h == w->h) timers[i].ms = 0;
	for (struct wnd *t = tops, *n; t; t = n) {      /* those it owns go with it */
		n = t->next;
		if (t->owner == w) {
			t->owner = NULL;
			destroy(t);
			n = tops;
		}
	}
	table[(w->h - 0x100) / 4] = NULL;
	if (w->s) free(w->s->px), free(w->s);
	free(w->text), free(w->extra), free(w);
}

/* ---- messages from GEM ---------------------------------------------------------------------------------- */

static struct wnd *under(struct wnd *w, int x, int y)   /* x, y on the screen */
{
	for (struct wnd *c = w->child; c; c = c->next) {
		int ox, oy;
		origin(w, &ox, &oy, 1);
		if (!(c->style & WS_VISIBLE) || (c->style & WS_DISABLED) || x < ox + c->r.l || y < oy + c->r.t || x >= ox + c->r.r || y >= oy + c->r.b)
			continue;
		struct wnd *u = under(c, x, y);
		if (u != c || (s32)send(c, 0x84, 0, (u32)(x & 0xFFFF) | (u32)y << 16) != -1)
			return u;
	}
	return w;
}
static struct wnd *of_gem(int g)
{
	for (struct wnd *w = tops; w; w = w->next)
		if (w->gem && w->gem == g) return w;
	return NULL;
}

static int scroll_click(struct wnd *w, int x, int y)    /* on a child's scroll bar? */
{
	int ox, oy, page = w->sbpage > 1 ? w->sbpage - 1 : 1;
	if (!(w->style & WS_VSCROLL) || !w->parent) return 0;
	origin(w, &ox, &oy, 1);
	struct rect c = client(w);
	if (x < ox + c.r) return 0;
	int code = y < oy + SBW ? 0 : y >= oy + c.b - SBW ? 1 : (y - oy - SBW) * w->sbmax < (w->sbpos + w->sbpage / 2) * (c.b - 2 * SBW) ? 2 : 3;
	(void)page;
	send(w, 0x115, (u32)code, 0);
	send(w, 0x115, 8, 0);
	return 1;
}

static void mouse(int x, int y, int b)
{
	static u32 last;
	static int lx, ly;
	static struct wnd *lw;
	struct wnd *w = capture;
	int ox, oy;
	if (!w) {
		w = dx_screen && over_all && wnd_get(over_all) ? wnd_get(over_all) : of_gem(wind_find((short)x, (short)y));
		if (!w || (w->style & WS_DISABLED)) {
			mx = x, my = y;
			if (!b) mb = b;
			return;
		}
		int cx, cy;
		origin(w, &cx, &cy, 1);
		struct rect c = client(w);
		if (x < cx || y < cy || x >= cx + c.r || y >= cy + c.b) {
			mx = x, my = y, mb = b;
			return;
		}
		w = under(w, x, y);
	}
	origin(w, &ox, &oy, 1);
	u32 lp = (u32)((x - ox) & 0xFFFF) | (u32)(y - oy) << 16, keys = (u32)(b & 3);
	int moved = x != mx || y != my, was = mb;
	mx = x, my = y, mb = b;
	if (moved || b != was) {
		if (!capture)
			send(w, 0x20, w->h, 1 | 0x2000000);
		if (moved) post(w->h, 0x200, keys, lp);
	}
	if ((b ^ was) & 1) {
		if (b & 1) {
			if (!capture && scroll_click(w, x, y)) return;
			int dbl = (w->c->style & 8) && lw == w && ticks() - last < 400 && abs(x - lx) < 4 && abs(y - ly) < 4;
			post(w->h, dbl ? 0x203 : 0x201, keys, lp);
			last = dbl ? 0 : ticks();
			lx = x, ly = y, lw = w;
		} else
			post(w->h, 0x202, keys, lp);
	}
	if ((b ^ was) & 2)
		post(w->h, b & 2 ? 0x204 : 0x205, keys, lp);
}

static int vkey(int key)
{
	int c = key & 0xFF, s = key >> 8 & 0xFF;
	switch (s) {
	case 0x48: return 0x26; case 0x50: return 0x28; case 0x4B: return 0x25; case 0x4D: return 0x27;
	case 0x47: return 0x24; case 0x4F: return 0x23; case 0x49: return 0x21; case 0x51: return 0x22;
	case 0x52: return 0x2D; case 0x53: return 0x2E; case 0x0E: return 8; case 0x0F: return 9;
	case 0x1C: case 0x72: return 13; case 0x01: return 27;
	}
	if (s >= 0x3B && s <= 0x44) return 0x70 + s - 0x3B;
	if (c >= 'a' && c <= 'z') return c - 32;
	return c;
}

/* A game that has the whole screen (its GLIDE2X.DLL took it) gets keyboard and mouse as they come: when a key is let go, and
 * how far the mouse was moved, wherever the pointer is. */
static u8 down[256];                            /* keys held, by Windows's numbers: only known then */
static int raw_input;
static int vk_of(int s, int e0)
{
	static const u8 t[0x59] = { 0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', 0xBD, 0xBB, 8, 9, 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', 0xDB, 0xDD, 13, 0x11,
		'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', 0xBA, 0xDE, 0xC0, 0x10, 0xDC, 'Z', 'X', 'C', 'V', 'B', 'N', 'M', 0xBC, 0xBE, 0xBF, 0x10, 0x6A, 0x12, ' ', 0x14,
		0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x90, 0x91, 0x67, 0x68, 0x69, 0x6D, 0x64, 0x65, 0x66, 0x6B, 0x61, 0x62, 0x63, 0x60, 0x6E, 0, 0, 0xE2, 0x7A, 0x7B };
	if (e0) switch (s) {
	case 0x1C: return 13; case 0x1D: return 0x11; case 0x35: return 0x6F; case 0x38: return 0x12; case 0x47: return 0x24; case 0x48: return 0x26; case 0x49: return 0x21;
	case 0x4B: return 0x25; case 0x4D: return 0x27; case 0x4F: return 0x23; case 0x50: return 0x28; case 0x51: return 0x22; case 0x52: return 0x2D; case 0x53: return 0x2E;
	case 0x5B: return 0x5B; case 0x5C: return 0x5C; case 0x5D: return 0x5D;
	default: return 0;
	}
	return s < 0x59 ? t[s] : 0;
}
static int cursor_n;
static u32 cursor_now = 0x3F00;
static int pointer_seen(void);
static int raw_pump(void)                       /* 1: that was all there is to do */
{
	static u32 last, e0;
	static const _KEYTAB *tab;
	s32 m[3];
	int lent = (trap_14_wll(0x560A, 0L, 0L) & 2) != 0 && (dx_screen || find_module_("GLIDE2X.DLL"));
	if (lent != raw_input) {
		if (lent && trap_14_wll(0x5603, 1L, 0L) != 1) return 0;
		if (lent) (void)trap_14_wll(0x5603, 4L, 0L);    /* Ctrl, Alt and Del end us, whatever we are doing */
		if (!lent) (void)trap_14_wll(0x5603, 0L, 0L);
		raw_input = lent;
		memset(down, 0, sizeof down);
		if (!tab) tab = Keytbl(-1L, -1L, -1L);
	}
	if (!lent) return 0;
	struct wnd *t = focus ? focus : active ? active : tops;
	for (long c; (c = trap_14_wll(0x5603, 2L, 0L)) >= 0;) {
		if (c == 0xE0) { e0 = 1; continue; }
		int up = c >> 7 & 1, s = (int)c & 0x7F, v = vk_of(s, (int)e0), ch = 0;
		u32 lp = (u32)s << 16 | e0 << 24 | 1;
		if (!up && !e0 && tab) ch = (down[0x10] ? tab->shift : down[0x14] & 2 ? tab->caps : tab->unshift)[s];
		if (v == 13) ch = 13;
		dx_key(s, (int)e0, up);
		e0 = 0;
		if (!v || !t) continue;
		int again = down[v] & 1, alt = down[0x12] & 1;
		if (up) down[v] &= ~1;
		else {
			down[v] |= 1;
			if (!again) down[v] ^= 2;       /* a lock's light */
		}
		if (up) post(t->h, alt || v == 0x12 ? 0x105 : 0x101, (u32)v, (lp & 0x1FFFFFF) | 0xC0000000);
		else post(t->h, alt || v == 0x12 ? 0x104 : 0x100, (u32)v, (lp & 0xFFFFFF) | (u32)(down[0x11] & 1 ? 0 : ch) << 24);
	}
	if (trap_14_wll(0x5603, 3L, (long)m) == 1 && (m[0] || m[1] || (m[2] & 3) != mb)) {
		int x = mx + m[0], y = my + m[1];
		dx_mouse(m[0], m[1], 0, mb, m[2] & 3);
		x = x < 0 ? 0 : x >= screen_w ? screen_w - 1 : x, y = y < 0 ? 0 : y >= screen_h ? screen_h - 1 : y;
		mouse(x, y, m[2] & 3);
	}
	if (dx_screen) dx_arrow(mx, my, pointer_seen());
	if (ticks() - last < 500) return 1;
	last = ticks();
	return 0;                                       /* now and then GEM is heard as well */
}

static void pump(u32 wait);
void input_now(void) { pump(0); }
/* What has happened since; or wait for something, at most so many ms */
static void pump(u32 wait)
{
	if (vh >= 0 && raw_pump()) {
		if (wait) relax(wait);
		return;
	}
	short m[8], x, y, b, ks, k, br, ev, bw = 0;
	if (vh < 0) {
		if (wait) (void)Fselect((u16)wait, 0L, 0L, 0L);
		return;
	}
	flush();
	for (int n = 0; n < 32; n++) {
		ev = evnt_multi(MU_MESAG | MU_KEYBD | MU_TIMER | MU_BUTTON, 1, 1, (short)!(mb & 1), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, m, wait, &x, &y, &b, &ks, &k, &br);
		wait = 0;
		(void)bw;
		if (ev & MU_MESAG) {
			struct wnd *w = of_gem(m[3]);
			struct rect r;
			switch (w ? m[0] : 0) {
			case WM_REDRAW:
				{
					GRECT g;
					wind_get_grect((short)w->gem, WF_WORKXYWH, &g);
					r = (struct rect){ m[4] - g.g_x, m[5] - g.g_y, m[4] - g.g_x + m[6], m[5] - g.g_y + m[7] };
					blit(w, &r);
				}
				break;
			case WM_TOPPED:
				wind_set_int((short)w->gem, WF_TOP, w->gem);
				active = w;
				post(w->h, 0x06, 1, 0);
				break;
			case WM_CLOSED:
				if (!(w->style & WS_DISABLED)) post(w->h, 0x112, 0xF060, 0);
				break;
			case WM_MOVED: {
				GRECT o = { m[4], m[5], m[6], m[7] }, g;
				wind_set_grect((short)w->gem, WF_CURRXYWH, &o);
				wind_calc_grect(WC_WORK, kind_of(w), &o, &g);
				int dx = g.g_x - w->in.l - w->r.l, dy = g.g_y - w->in.t - w->r.t;
				w->r.l += dx, w->r.r += dx, w->r.t += dy, w->r.b += dy;
				break;
			}
			}
			if (m[0] == AP_TERM)
				for (struct wnd *t = tops; t; t = t->next)
					if (t->gem) post(t->h, 0x112, 0xF060, 0);
		}
		if (raw_input) {
			if (!(ev & MU_MESAG)) break;
			continue;
		}
		if (ev & MU_KEYBD) {
			struct wnd *t = focus ? focus : active;
			if (t && !(root_of(t)->style & WS_DISABLED)) {
				post(t->h, ks & K_ALT ? 0x104 : 0x100, (u32)vkey(k), (u32)(k >> 8 & 0xFF) << 16 | (u32)(k & 0xFF) << 24 | 1);
				post(t->h, ks & K_ALT ? 0x105 : 0x101, (u32)vkey(k), (u32)(k >> 8 & 0xFF) << 16 | 0xC0000001);
			}
		}
		if (x != mx || y != my || (b & 3) != mb)
			mouse(x, y, b & 3);
		if (!(ev & (MU_MESAG | MU_KEYBD | MU_BUTTON)))
			break;
	}
}

static int next_msg(struct msg *m, u32 h, int take)
{
	(void)h;
	for (int i = 0; i < queued; i++)
		if (queue[i].tid == teb->tid) {
			*m = queue[i].m;
			if (take) queued--, memmove(queue + i, queue + i + 1, (size_t)(queued - i) * sizeof *queue);
			return 1;
		}
	if (quitting == teb->tid) {
		*m = (struct msg){ 0, 0x12, (u32)quit_code, 0, ticks(), mx, my };
		if (take) quitting = 0;
		return 1;
	}
	for (struct wnd *w = tops; w; w = w->next) {
		struct wnd *d = w->tid == teb->tid ? due(w) : NULL;
		if (d) {
			*m = (struct msg){ d->h, 0x0F, 0, 0, ticks(), mx, my };
			return 1;
		}
	}
	u32 now = ticks();
	for (int i = 0; i < 32; i++)
		if (timers[i].ms && timers[i].tid == teb->tid && (s32)(now - timers[i].next) >= 0) {
			timers[i].next = now + timers[i].ms;
			*m = (struct msg){ timers[i].h, 0x113, timers[i].id, timers[i].proc, now, mx, my };
			return 1;
		}
	return 0;
}

W static u32 PeekMessageA(struct msg *m, u32 h, u32 lo, u32 hi, u32 how)
{
	(void)lo, (void)hi;
	static u32 last;
	if (!queued && ticks() != last) {
		last = ticks();
		pump(0);
	}
	if (next_msg(m, h, how & 1))
		return 1;
	flush();
	if (nthreads > 1) strands_turn();
	else (void)Syield();
	return 0;
}
W static u32 GetMessageA(struct msg *m, u32 h, u32 lo, u32 hi)
{
	(void)lo, (void)hi;
	while (!next_msg(m, h, 1)) {
		pump(nthreads > 1 ? 0 : 20);
		if (nthreads > 1) relax(10);
	}
	busy();
	return m->msg != 0x12;
}
W static u32 TranslateMessage(const struct msg *m)
{
	int c = (int)(m->lp >> 24 & 0xFF);
	if ((m->msg != 0x100 && m->msg != 0x104) || !c || m->lp >> 31 & (m->msg == 0x101))
		return 0;
	/* the character goes before anything that came later */
	post_to(teb->tid, m->h, m->msg + 2, (u32)c, m->lp, 1);
	return 1;
}
W static u32 DispatchMessageA(const struct msg *m)
{
	struct wnd *w = wnd_get(m->h);
	if (m->msg == 0x113 && m->lp)
		return (u32)callw(m->lp, 4, m->h, 0x113, m->wp, ticks());
	if (!w) return 0;
	if (m->msg == 0x0F) {
		paint_one(w);
		return 0;
	}
	return send(w, m->msg, m->wp, m->lp);
}
void film_tell(u32 h, u32 msg, u32 lp);
void film_tell(u32 h, u32 msg, u32 lp) { post(h, msg, 0, lp); }
void music_tell(u32 h);
void music_tell(u32 h) { post(h, 0x3B9, 1, 1); }        /* MM_MCINOTIFY: it went well */
W static u32 PostMessageA(u32 h, u32 msg, u32 wp, u32 lp) { post(h, msg, wp, lp); return 1; }
W static void PostQuitMessage(int code) { quitting = teb->tid; quit_code = code; }
W static u32 SendMessageA(u32 h, u32 msg, u32 wp, u32 lp) { return send(wnd_get(h), msg, wp, lp); }
W static u32 CallWindowProcA(u32 proc, u32 h, u32 msg, u32 wp, u32 lp) { return (u32)callw(proc, 4, h, msg, wp, lp); }
W static u32 RegisterWindowMessageA(const char *n)
{
	static char names[32][48];
	for (u32 i = 0; i < 32; i++) {
		if (!names[i][0]) strncpy(names[i], n, 47);
		if (!strncmp(names[i], n, 47)) return 0xC000 + i;
	}
	return 0;
}
W static u32 SetTimer(u32 h, u32 id, u32 ms, u32 proc)
{
	int f = -1;
	for (int i = 0; i < 32; i++) {
		if (timers[i].ms && timers[i].h == h && timers[i].id == id) { f = i; break; }
		if (!timers[i].ms && f < 0) f = i;
	}
	if (f < 0) return 0;
	if (!h) id = 0x7000 + (u32)f;
	timers[f].h = h, timers[f].id = id, timers[f].ms = ms < 10 ? 10 : ms, timers[f].next = ticks() + ms, timers[f].proc = proc, timers[f].tid = h ? tid_of(h) : teb->tid;
	return id ? id : 1;
}
W static u32 KillTimer(u32 h, u32 id)
{
	for (int i = 0; i < 32; i++)
		if (timers[i].ms && timers[i].h == h && timers[i].id == id) return timers[i].ms = 0, 1;
	return 0;
}

/* ---- the default procedures -------------------------------------------------------------------------------- */

u32 def_proc(struct wnd *w, u32 msg, u32 wp, u32 lp)
{
	struct dc *d;
	switch (msg) {
	case 0x81: return 1;                    /* WM_NCCREATE */
	case 0x0C: set_text(w, (const char *)lp); return 1;
	case 0x0E: return (u32)strlen(w->text);
	case 0x0D: {
		u32 n = (u32)strlen(w->text);
		if (!wp) return 0;
		if (n > wp - 1) n = wp - 1;
		memcpy((char *)lp, w->text, n);
		((char *)lp)[n] = 0;
		return n;
	}
	case 0x0F: {
		struct rect r;
		paint_end(paint_begin(w, &r));
		return 0;
	}
	case 0x14: {                            /* WM_ERASEBKGND */
		struct rect c = client(w);
		d = dc_get(wp);
		if (!w->c->brush || !d) return 0;
		brush_fill(d, &c, w->c->brush);
		return 1;
	}
	case 0x30: w->font = wp; if (lp) invalidate(w, NULL, 1); return 0;
	case 0x31: return w->font;
	case 0x10: destroy(w); return 0;
	case 0x112: if ((wp & 0xFFF0) == 0xF060) send(w, 0x10, 0, 0); return 0;
	case 0x84: return 1;
	case 0x20:                              /* WM_SETCURSOR: the parent may want to */
		if (w->parent && send(w->parent, msg, wp, lp)) return 1;
		return 0;
	case 0x132: case 0x133: case 0x134: case 0x135: case 0x136: case 0x137: case 0x138: {   /* WM_CTLCOLOR... */
		int white = msg == 0x133 || msg == 0x134;
		if ((d = dc_get(wp))) {
			d->back = sys_color(white ? 5 : 15);
			d->text = 0;
		}
		return sys_brush(white ? 5 : 15);
	}
	case 0x46: case 0x47: return 0;
	}
	return 0;
}
u32 ctl_brush(struct wnd *w, HANDLE dc, u32 msg)
{
	u32 b = send(w->parent, msg, dc, w->h);
	return b ? b : def_proc(w, msg, dc, w->h);
}
W static u32 DefWindowProcA(u32 h, u32 msg, u32 wp, u32 lp) { struct wnd *w = wnd_get(h); return w ? def_proc(w, msg, wp, lp) : 0; }

/* ---- dialogs -------------------------------------------------------------------------------------------------- */

/* A dialog's own memory: its answer at 0, its procedure at 4, the program's word at 8; then ours */
struct dlg { u32 result, proc, user, ended, end, font, def; };
#define DLG(w) ((struct dlg *)(void *)(w)->extra)

static struct wnd *by_id(struct wnd *w, u32 id)
{
	for (struct wnd *c = w->child; c; c = c->next)
		if ((c->id & 0xFFFF) == (id & 0xFFFF)) return c;
	return NULL;
}
W static u32 DefDlgProcA(u32 h, u32 msg, u32 wp, u32 lp)
{
	struct wnd *w = wnd_get(h);
	if (!w) return 0;
	struct dlg *g = DLG(w);
	u32 r = 0;
	if (g->proc) {
		g->result = 0;
		r = (u32)callw(g->proc, 4, h, msg, wp, lp);
		if (!(w = wnd_get(h))) return r;
		g = DLG(w);
		if (msg >= 0x132 && msg <= 0x138 && r) return r;
		if (r) return g->result;
	}
	switch (msg) {
	case 0x14: {
		struct rect c = client(w);
		u32 b = g->proc ? (u32)callw(g->proc, 4, h, 0x136, wp, h) : 0;
		if (wnd_get(h) != w) return 1;
		brush_fill(dc_get(wp), &c, b ? b : sys_brush(15));
		return 1;
	}
	case 0x10: post(h, 0x111, 2, 0); return 0;
	case 0x07:                              /* the focus: to its first control that takes it */
		for (struct wnd *c = w->child; c; c = c->next)
			if ((c->style & (WS_TABSTOP | WS_VISIBLE | WS_DISABLED)) == (WS_TABSTOP | WS_VISIBLE)) {
				set_focus(c);
				break;
			}
		return 0;
	case 0x400: return g->def ? 0x534B0000 | g->def : 0;    /* DM_GETDEFID */
	case 0x401: g->def = wp; return 1;
	case 0x31: return g->font;
	}
	return def_proc(w, msg, wp, lp);
}

static u16 r16(const u8 *p) { return *(const u16 *)(const void *)p; }
static u32 r32(const u8 *p) { return *(const u32 *)(const void *)p; }

/* A resource of a module */
static const u8 *res(u32 inst, u32 type, const char *name, u32 *size)
{
	struct module *m = module_at(inst);
	if (!m || m->ours) m = program;
	const u8 *b = m->base, *o = b + r32(b + 60) + 24, *t = b + r32(o + 112);
	if (!r32(o + 112)) return NULL;
	u32 at = 0;
	for (int level = 0; level < 3; level++) {
		const u8 *d = t + at;
		int names = r16(d + 12), n = names + r16(d + 14), i;
		for (i = 0; i < n; i++) {
			u32 id = r32(d + 16 + 8 * i);
			if (level == 2) break;
			const char *w = level ? name : (const char *)type;
			if ((u32)w < 65536) {
				if (id == (u32)w) break;
			} else if (id >> 31) {
				const u8 *s = t + (id & 0x7FFFFFFF);
				size_t l = strlen(w), k = 0;
				if (r16(s) == l) {
					while (k < l && (r16(s + 2 + 2 * k) | 32) == ((u8)w[k] | 32)) k++;
					if (k == l) break;
				}
			}
		}
		if (i == n) return NULL;
		at = r32(d + 20 + 8 * i) & 0x7FFFFFFF;
	}
	if (size) *size = r32(t + at + 4);
	return b + r32(t + at);
}

const u8 *resource(u32 inst, u32 type, const char *name, u32 *size) { return res(inst, type, name, size); }
static const u8 *res_text(const u8 *p, char *to, int room)      /* a name in a template: text, or FFFF and a number */
{
	int n = 0;
	if (r16(p) == 0xFFFF) {
		sprintf(to, "#%u", r16(p + 2));
		return p + 4;
	}
	for (; r16(p); p += 2)
		if (n < room - 1) to[n++] = r16(p) < 256 ? (char)r16(p) : '?';
	to[n] = 0;
	return p + 2;
}

static struct wnd *make_dialog(u32 inst, const u8 *p, struct wnd *parent, u32 proc, u32 param)
{
	const u8 *q = p;
	char cn[128], text[1024];
	int ex = r16(p) == 1 && r16(p + 2) == 0xFFFF, n, x, y, cx, cy;
	u32 style, exs;
	if (ex) {
		exs = r32(p + 8), style = r32(p + 12), n = r16(p + 16);
		p += 18;
	} else {
		style = r32(p), exs = r32(p + 4), n = r16(p + 8);
		p += 10;
	}
	x = (int16_t)r16(p), y = (int16_t)r16(p + 2), cx = (int16_t)r16(p + 4), cy = (int16_t)r16(p + 6);
	p = res_text(p + 8, cn, sizeof cn);     /* the menu */
	p = res_text(p, cn, sizeof cn);
	if (cn[0] == '#' || !cn[0]) strcpy(cn, "#32770");
	p = res_text(p, text, sizeof text);
	HANDLE font = stock(17);
	if (style & 0x40) {
		int pt = r16(p);
		p += ex ? 6 : 2;
		char f[64];
		p = res_text(p, f, sizeof f);
		HANDLE CreateFont_(int px, int weight);
		font = CreateFont_(pt * 96 / 72, 400);
	}
	const struct font *f = font_of(font);
	int ux = 6, uy = f->h - 1;              /* the size of its units: 4 and 8 of them are a character */
	if (f->px > 11) ux = f->avg;
#define X(v) ((v) * ux / 4)
#define Y(v) ((v) * uy / 8)
	struct wnd probe = { .style = style & ~(style & WS_CHILD ? 0 : 0u) };
	struct rect in = insets(&probe);
	int wx = X(cx) + in.l + in.r, wy = Y(cy) + in.t + in.b;
	x = X(x), y = Y(y);
	if (!(style & WS_CHILD)) {
		gem_start();
		if (parent && (parent->style & WS_VISIBLE)) {
			struct wnd *t = root_of(parent);
			x += (t->r.l + t->r.r - wx) / 2, y += (t->r.t + t->r.b - wy) / 2;
		} else
			x = (screen_w - wx) / 2, y = (screen_h - wy) / 2;
	}
	u32 h = make_wnd(exs, cn, text, style & ~WS_VISIBLE, x, y, wx, wy, parent, 0, inst, 0);
	struct wnd *w = wnd_get(h);
	if (!w) return NULL;
	DLG(w)->proc = proc;
	DLG(w)->font = font;
	w->font = font;
	for (int i = 0; i < n; i++) {
		u32 st, e, id;
		p += (u32)-(p - q) & 3;
		if (ex) {
			e = r32(p + 4), st = r32(p + 8);
			p += 12;
		} else {
			st = r32(p), e = r32(p + 4);
			p += 8;
		}
		x = (int16_t)r16(p), y = (int16_t)r16(p + 2), cx = (int16_t)r16(p + 4), cy = (int16_t)r16(p + 6);
		id = ex ? r32(p + 8) : r16(p + 8);
		p += ex ? 12 : 10;
		if (r16(p) == 0xFFFF) {
			static const char *const std[6] = { "BUTTON", "EDIT", "STATIC", "LISTBOX", "SCROLLBAR", "COMBOBOX" };
			strcpy(cn, std[(r16(p + 2) - 0x80) % 6]);
			p += 4;
		} else
			p = res_text(p, cn, sizeof cn);
		p = res_text(p, text, sizeof text);
		p += 2 + r16(p);
		if ((st & WS_BORDER) && (!strcasecmp(cn, "EDIT") || !strcasecmp(cn, "LISTBOX"))) {
			e |= EX_CLIENTEDGE;     /* so they look since Windows 95 */
			st &= ~WS_BORDER;
		}
		u32 c = make_wnd(e, cn, text, st | WS_CHILD, X(x), Y(y), X(x + cx) - X(x), Y(y + cy) - Y(y), w, id, inst, 0);
		if (!wnd_get(h)) return NULL;
		if (c) send(wnd_get(c), 0x30, font, 0);
		if (c && !strcasecmp(cn, "BUTTON") && (st & 15) == 1) DLG(w)->def = id;
	}
	struct wnd *first = NULL;
	for (struct wnd *c = w->child; c && !first; c = c->next)
		if ((c->style & (WS_TABSTOP | WS_VISIBLE | WS_DISABLED)) == (WS_TABSTOP | WS_VISIBLE)) first = c;
	if (send(w, 0x110, first ? first->h : 0, param) && wnd_get(h) && first && !(w->style & WS_CHILD))
		set_focus(first);
	if (wnd_get(h) && (style & WS_VISIBLE)) show(w, 1);
	return wnd_get(h);
}

static struct wnd *tab(struct wnd *d, struct wnd *from, int back)
{
	struct wnd *l[256];
	int n = 0, at = -1;
	for (struct wnd *c = d->child; c; c = c->next) {
		struct wnd *in[1] = { c };
		(void)in;
		if ((c->style & WS_VISIBLE) && !(c->style & WS_TABSTOP) && c->child)
			for (struct wnd *k = c->child; k && n < 255; k = k->next)
				if ((k->style & (WS_TABSTOP | WS_VISIBLE | WS_DISABLED)) == (WS_TABSTOP | WS_VISIBLE)) { if (k == from) at = n; l[n++] = k; }
		if ((c->style & (WS_TABSTOP | WS_VISIBLE | WS_DISABLED)) == (WS_TABSTOP | WS_VISIBLE) && n < 255) { if (c == from) at = n; l[n++] = c; }
	}
	return n ? l[(at + (back ? n - 1 : 1) + (at < 0 && back)) % n] : NULL;
}
static int dialog_key(struct wnd *d, const struct msg *m)       /* IsDialogMessage: keys that are the dialog's */
{
	struct wnd *f = focus;
	if (m->msg != 0x100 || !f || root_of(f) != root_of(d)) return 0;
	u32 code = send(f, 0x87, 0, 0);         /* WM_GETDLGCODE */
	switch (m->wp) {
	case 9: {
		struct wnd *t = tab(d, f, Kbshift(-1) & 3);
		if (t) set_focus(t);
		if (t && (send(t, 0x87, 0, 0) & 8)) send(t, 0xB1, 0, INVALID);
		return 1;
	}
	case 13: {
		if (code & 4) return 0;
		struct wnd *b = (code & 0x30) ? f : by_id(d, DLG(d)->def ? DLG(d)->def : 1);
		if (b && !(b->style & WS_DISABLED)) send(d, 0x111, b->id & 0xFFFF, b->h);
		return 1;
	}
	case 27: send(d, 0x111, 2, by_id(d, 2) ? by_id(d, 2)->h : 0); return 1;
	}
	return 0;
}
W static u32 IsDialogMessageA(u32 h, struct msg *m)
{
	struct wnd *d = wnd_get(h), *w = wnd_get(m->h);
	if (!d || !w || root_of(w) != root_of(d)) return 0;
	if (!dialog_key(d, m)) {
		TranslateMessage(m);
		DispatchMessageA(m);
	}
	return 1;
}

static int modal(struct wnd *w)
{
	u32 h = w->h, r;
	struct wnd *o = w->owner;
	int was = o && !(o->style & WS_DISABLED);
	struct msg m;
	if (was) o->style |= WS_DISABLED;
	if (!DLG(w)->ended) show(w, 1);
	while (wnd_get(h) && !DLG(w)->ended) {
		if (!next_msg(&m, 0, 1)) {
			{
				pump(nthreads > 1 ? 0 : 20);
				if (nthreads > 1) relax(10);
			}
			continue;
		}
		if (m.msg == 0x12) {
			PostQuitMessage((int)m.wp);
			break;
		}
		if (!IsDialogMessageA(h, &m)) {
			TranslateMessage(&m);
			DispatchMessageA(&m);
		}
	}
	r = wnd_get(h) ? DLG(w)->end : INVALID;
	if (was) o->style &= ~WS_DISABLED;
	if (wnd_get(h)) destroy(w);
	return (int)r;
}
W static int DialogBoxParamA(u32 inst, const char *n, u32 parent, u32 proc, u32 param)
{
	const u8 *t = res(inst, 5, n, NULL);
	struct wnd *w = t ? make_dialog(inst, t, wnd_get(parent), proc, param) : NULL;
	return w ? modal(w) : -1;
}
W static u32 CreateDialogParamA(u32 inst, const char *n, u32 parent, u32 proc, u32 param)
{
	const u8 *t = res(inst, 5, n, NULL);
	struct wnd *w = t ? make_dialog(inst, t, wnd_get(parent), proc, param) : NULL;
	if (!t) note("win: no dialog %u", (unsigned)(u32)n);
	return w ? w->h : 0;
}
W static u32 EndDialog(u32 h, u32 r)
{
	struct wnd *w = wnd_get(h);
	if (!w) return 0;
	DLG(w)->ended = 1, DLG(w)->end = r;
	show(w, 0);
	return 1;
}

/* MessageBox: a dialog made here */
W static u32 box_proc(u32 h, u32 msg, u32 wp, u32 lp)
{
	(void)lp;
	if (msg == 0x111) {
		if ((wp & 0xFFFF) == 2 && !by_id(wnd_get(h), 2)) wp = 1;        /* only OK: Esc is that too */
		EndDialog(h, wp & 0xFFFF);
		return 1;
	}
	return msg == 0x110;
}
W static u32 MessageBoxA(u32 parent, const char *text, const char *title, u32 how)
{
	static const struct { u8 id[3]; const char *t[3]; } set[6] = { { { 1 }, { "OK" } }, { { 1, 2 }, { "OK", "Cancel" } }, { { 3, 4, 5 }, { "&Abort", "&Retry", "&Ignore" } },
		{ { 6, 7, 2 }, { "&Yes", "&No", "Cancel" } }, { { 6, 7 }, { "&Yes", "&No" } }, { { 4, 2 }, { "&Retry", "Cancel" } } };
	int k = how & 15, n = 0;
	if (k > 5) k = 0;
	if (trap_14_wll(0x560A, 0L, 0L) & 2) {  /* a game has the screen: nobody would see this, and it would wait for ever */
		(void)trap_14_wllll(0x560C, 2L, 0L, 0L, 0L);
		(void)trap_14_wll(0x560A, 2L, 0L);
	}
	gem_start();
	note("win: MessageBox %s: %s", title ? title : "", text ? text : "");
	struct dc d = { 0 };
	struct rect r = { 0, 0, screen_w * 3 / 5, 0 };
	d.font = stock(17);
	draw_text(&d, text ? text : "", -1, &r, 0x400 | 0x10 | 0x800);
	while (n < 3 && set[k].id[n]) n++;
	int w = r.r + 40, bw = 75, h = r.b + 80;
	if (w < n * (bw + 8) + 30) w = n * (bw + 8) + 30;
	struct wnd *p = wnd_get(parent), *b = wnd_get(make_wnd(0, "#32770", title ? title : "Error", 0x80C80000, (screen_w - w - 6) / 2, (screen_h - h - 25) / 2, w + 6, h + 25, p, 0, 0, 0));
	if (!b) return 0;
	DLG(b)->proc = (u32)box_proc;
	DLG(b)->font = stock(17);
	make_wnd(0, "STATIC", text, WS_CHILD | WS_VISIBLE | 0x80, 20, 18, r.r + 2, r.b, b, 0xFFFF, 0, 0);
	for (int i = 0; i < n; i++) {
		u32 c = make_wnd(0, "BUTTON", set[k].t[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i == (int)(how >> 8 & 3)), (w - n * (bw + 8) + 8) / 2 + i * (bw + 8), h - 35, bw, 23, b, set[k].id[i], 0, 0);
		if (i == (int)(how >> 8 & 3)) DLG(b)->def = set[k].id[i], set_focus(wnd_get(c));
	}
	return (u32)modal(b);
}

static char *narrow(const u16 *s)
{
	u32 n = 0;
	char *t;
	if (!s) return NULL;
	while (s[n]) n++;
	if ((t = malloc(n + 1)))
		for (u32 i = 0; i <= n; i++) t[i] = s[i] < 256 ? (char)s[i] : '?';
	return t;
}
W static u32 MessageBoxW(u32 parent, const u16 *text, const u16 *title, u32 how)
{
	char *a = narrow(text), *b = narrow(title);
	u32 r = MessageBoxA(parent, a, b, how);
	free(a), free(b);
	return r;
}

/* ---- the rest of the calls ---------------------------------------------------------------------------------------- */

W static u32 RegisterClassExA(const u32 *c)
{
	const char *n = (const char *)c[10];
	if (find_class(n) && find_class(n)->inst == c[5]) return fail(1410);
	add_class(n, c[2], c[1], c[4], c[8]);
	classes->inst = c[5], classes->icon = c[6], classes->cursor = c[7], classes->menu = c[9], classes->icon2 = c[11];
	return 0xC001;
}
W u32 WaitForInputIdle(HANDLE h, u32 ms);       /* kernel32.c */
W static u32 FindWindowExA(u32 parent, u32 after, const char *cn, const char *t)       /* (among this program's) */
{
	struct wnd *p = wnd_get(parent), *w = p ? p->child : tops, *a = wnd_get(after);
	if (a) w = a->next;
	for (; w; w = w->next)
		if ((!cn || (u32)cn < 65536 || !strcasecmp(w->c->name, cn)) && (!t || (w->text && !strcmp(w->text, t)))) return w->h;
	return 0;
}
W static u32 GetKeyState(int k);
/* Things a program ties to a window, by name or atom */
static struct prop { u32 h, v; char n[60]; } props[64];
static struct prop *prop(u32 h, const char *n, int make)
{
	char t[60];
	int f = -1;
	if ((u32)n < 65536) snprintf(t, sizeof t, "#%u", (unsigned)(u32)n);
	else snprintf(t, sizeof t, "%s", n);
	for (int i = 0; i < 64; i++) {
		if (props[i].h == h && h && !strcasecmp(props[i].n, t)) return &props[i];
		if ((!props[i].h || !wnd_get(props[i].h)) && f < 0) f = i;
	}
	if (!make || f < 0) return NULL;
	props[f].h = h, strcpy(props[f].n, t);
	return &props[f];
}
W static u32 SetPropA(u32 h, const char *n, u32 v) { struct prop *p = wnd_get(h) ? prop(h, n, 1) : NULL; if (p) p->v = v; return p != NULL; }
W static u32 GetPropA(u32 h, const char *n) { struct prop *p = prop(h, n, 0); return p ? p->v : 0; }
W static u32 RemovePropA(u32 h, const char *n) { struct prop *p = prop(h, n, 0); if (!p) return 0; p->h = 0; return p->v; }
W static u32 WaitMessage(void) { for (int i = 0; i < 10 && !queued; i++) { pump(0); relax(10); } return 1; }
W static u32 GetWindowThreadProcessId(u32 h, u32 *pid) { struct wnd *w = wnd_get(h); if (pid) *pid = teb->pid; return w ? w->tid : 0; }
W static u32 BringWindowToTop(u32 h) { struct wnd *w = wnd_get(h); if (w && root_of(w)->gem) wind_set_int((short)root_of(w)->gem, WF_TOP, root_of(w)->gem), active = root_of(w); return 1; }
W static u32 IsWindowEnabled(u32 h) { struct wnd *w = wnd_get(h); return w && !(w->style & WS_DISABLED); }
W static u32 GetForegroundWindow(void) { return hw(active); }
W static u32 GetWindow(u32 h, u32 how)
{
	struct wnd *w = wnd_get(h);
	if (!w) return 0;
	struct wnd *f = w->parent ? w->parent->child : tops, *p = NULL;
	switch (how) {
	case 0: return hw(f);
	case 1: while (f && f->next) f = f->next; return hw(f);
	case 2: return hw(w->next);
	case 3: for (; f && f != w; f = f->next) p = f; return hw(p);
	case 4: return hw(w->owner);
	case 5: return hw(w->child);
	}
	return 0;
}
W static u32 GetAsyncKeyState(int k) { short b, x, y, ks; if (raw_input) return k < 3 ? (mb >> (k - 1) & 1 ? 0xFFFF8000 : 0) : down[k & 255] & 1 ? 0xFFFF8000 : 0; if (vh >= 0 && k < 3) { graf_mkstate(&x, &y, &b, &ks); return b >> (k - 1) & 1 ? 0xFFFF8000 : 0; } return GetKeyState(k); }
W static u32 GetClassNameA(u32 h, char *to, u32 n) { struct wnd *w = wnd_get(h); if (!w || !n) return 0; snprintf(to, n, "%s", w->c->name); return (u32)strlen(to); }
W static u32 MessageBeep(u32 t) { (void)t; return 1; }
W static u32 FindWindowA(const char *cn, const char *t) { return FindWindowExA(0, 0, cn, t); }
W static u32 SetParent(u32 h, u32 p) { (void)p; struct wnd *w = wnd_get(h); return w ? hw(w->parent) : 0; }
W static u32 IsWindowVisible(u32 h) { struct wnd *w = wnd_get(h); return w && visible(w); }
W static u32 IsIconic(u32 h) { (void)h; return 0; }
W static u32 ValidateRect(u32 h, const struct rect *r) { (void)r; struct wnd *w = wnd_get(h); if (w) w->upd = (struct rect){ 0, 0, 0, 0 }; return w != NULL; }
W static u32 GetMessageTime(void) { return ticks(); }
W static u32 GetMessagePos(void) { return (u32)(mx & 0xFFFF) | (u32)my << 16; }
W static int MapWindowPoints(u32 from, u32 to, s32 *p, u32 n)
{
	int x = 0, y = 0, u = 0, v = 0;
	if (wnd_get(from)) origin(wnd_get(from), &x, &y, 1);
	if (wnd_get(to)) origin(wnd_get(to), &u, &v, 1);
	for (u32 i = 0; i < n; i++) p[2 * i] += x - u, p[2 * i + 1] += y - v;
	return ((x - u) & 0xFFFF) | (y - v) << 16;
}
W static u32 SetCursorPos(int x, int y) { mx = x, my = y; return 1; }           /* (GEM's pointer stays where the hand has it) */
static int pointer_seen(void)                   /* what SetCursor said, or else the class of the window */
{
	static u32 last;
	static int blank;
	struct wnd *r = active ? root_of(active) : NULL;
	u32 c = cursor_now == 0x3F00 && r && r->c->cursor ? r->c->cursor : cursor_now;
	if (cursor_n < 0 || !c) return 0;
	if (c != last) last = c, blank = icon_blank(c);
	return !blank;
}
W static int ShowCursor(u32 yes)
{
	int n = cursor_n += yes ? 1 : -1;
	if (dx_screen) dx_arrow(mx, my, pointer_seen());
	if (vh >= 0 && ((yes && n == 0) || (!yes && n == -1))) graf_mouse(yes ? M_ON : M_OFF, NULL);
	return n;
}
W static u32 SetActiveWindow(u32 h) { u32 was = hw(active); if (wnd_get(h)) active = root_of(wnd_get(h)); return was; }
W static u32 SystemParametersInfoA(u32 what, u32 a, void *p, u32 how)
{
	(void)a, (void)how;
	if (what == 0x30 && p) {                        /* the desktop's free part */
		gem_start();
		*(struct rect *)p = (struct rect){ desk.g_x, desk.g_y, desk.g_x + desk.g_w, desk.g_y + desk.g_h };
	} else if (p && (what == 0x10 || what == 0x26 || what == 0x4A)) *(u32 *)p = 0;
	return 1;
}
W static u32 PostThreadMessageA(u32 tid, u32 msg, u32 wp, u32 lp) { post_to(tid, 0, msg, wp, lp, 0); return 1; }
W static u32 ok2(u32 a, u32 b) { (void)a, (void)b; return 1; }
W static u32 ok1w(u32 a) { (void)a; return 1; }
W static u32 ok3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return 1; }
W static u32 ok4(u32 a, u32 b, u32 c, u32 d) { (void)a, (void)b, (void)c, (void)d; return 1; }
W static u32 no1(u32 a) { (void)a; return 0; }

/* Until one of the handles, or a message: its number, or the number of handles */
W static u32 MsgWaitForMultipleObjects(u32 n, const HANDLE *h, u32 all, u32 ms, u32 mask)
{
	u32 t0 = ticks();
	struct msg m;
	(void)mask;
	for (;;) {
		u32 good = 0, first = n;
		for (u32 i = 0; i < n; i++)
			if (handle_ready(h[i])) { good++; if (first == n) first = i; }
		if (n && (all ? good == n : good != 0)) return all ? 0 : first;
		if (PeekMessageA(&m, 0, 0, 0, 0)) return n;
		if (ms != INVALID && ticks() - t0 >= ms) return 258;
		relax(ticks() - t0 > 2000 ? 100 : 10);  /* (a loader behind its game waits for long) */
	}
}
W static u32 RegisterClassA(const u32 *c)
{
	u32 x[12] = { 48, c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], 0 };
	return RegisterClassExA(x);
}
static int wsprintfA(char *to, const char *f, ...)
{
	va_list v;
	va_start(v, f);
	int n = vsnprintf(to, 1024, f, v);
	va_end(v);
	return n;
}
W static int wvsprintfA(char *to, const char *f, va_list v) { return vsnprintf(to, 1024, f, v); }
W static u32 GetKeyboardType(u32 what) { return what == 0 ? 4 : what == 2 ? 12 : 0; }
W static u32 GetClassInfoExA(u32 inst, const char *n, u32 *o)
{
	(void)inst;
	struct cls *c = find_class(n);
	if (!c) return fail(1411);
	o[1] = c->style, o[2] = c->proc, o[3] = 0, o[4] = c->extra, o[5] = c->inst, o[6] = c->icon, o[7] = c->cursor, o[8] = c->brush, o[9] = c->menu, o[10] = (u32)c->name, o[11] = c->icon2;
	return 1;
}
W static u32 CreateWindowExA(u32 ex, const char *cn, const char *t, u32 st, int x, int y, int cx, int cy, u32 parent, u32 menu, u32 inst, u32 param)
{
	return make_wnd(ex, cn, t, st, x, y, cx, cy, wnd_get(parent), menu, inst, param);
}
void thread_windows_go(void);
void thread_windows_go(void)                    /* a thread ends, and its windows with it */
{
	for (struct wnd *w = tops; w;)
		if (w->tid == teb->tid) { destroy(w); w = tops; }
		else w = w->next;
	for (int i = 0; i < 32; i++) if (timers[i].tid == teb->tid) timers[i].ms = 0;
	for (int i = 0; i < queued;)
		if (queue[i].tid == teb->tid) queued--, memmove(queue + i, queue + i + 1, (size_t)(queued - i) * sizeof *queue);
		else i++;
	flush();
}
W static u32 DestroyWindow(u32 h) { struct wnd *w = wnd_get(h); if (w) destroy(w); return w != NULL; }
W static u32 ShowWindow(u32 h, int how) { struct wnd *w = wnd_get(h); u32 was = w && w->style & WS_VISIBLE; if (w) show(w, how != 0); return was != 0; }
W static u32 UpdateWindow(u32 h) { struct wnd *w = wnd_get(h); if (w) { update(w); flush(); } return 1; }
W static u32 MoveWindow(u32 h, int x, int y, int cx, int cy, u32 again) { (void)again; struct wnd *w = wnd_get(h); if (w) move_wnd(w, x, y, cx, cy); return w != NULL; }
W static u32 SetWindowPos(u32 h, u32 after, int x, int y, int cx, int cy, u32 f)
{
	(void)after;
	struct wnd *w = wnd_get(h);
	if (!w) return 0;
	if (f & 2) x = w->r.l, y = w->r.t;
	if (f & 1) cx = w->r.r - w->r.l, cy = w->r.b - w->r.t;
	if ((f & 3) != 3) move_wnd(w, x, y, cx, cy);
	if (f & 0xC0) show(w, (f & 0x40) != 0);
	return 1;
}
W static u32 InvalidateRect(u32 h, const struct rect *r, u32 e) { struct wnd *w = wnd_get(h); if (w) invalidate(w, r, (int)e); return 1; }
W static u32 GetUpdateRect(u32 h, struct rect *r, u32 e) { (void)e; struct wnd *w = wnd_get(h); if (w && r) *r = w->upd; return w && w->upd.l < w->upd.r; }
W static u32 GetClientRect(u32 h, struct rect *r)
{
	struct wnd *w = wnd_get(h);
	gem_start();
	*r = w ? client(w) : (struct rect){ 0, 0, screen_w, screen_h };
	return 1;
}
W static u32 GetWindowRect(u32 h, struct rect *r)
{
	struct wnd *w = wnd_get(h);
	int x = 0, y = 0;
	if (!w) return GetClientRect(0, r);
	if (w->parent) origin(w->parent, &x, &y, 1);
	*r = (struct rect){ w->r.l + x, w->r.t + y, w->r.r + x, w->r.b + y };
	return 1;
}
W static u32 AdjustWindowRect(struct rect *r, u32 style, u32 menu)
{
	(void)menu;
	struct wnd p = { .style = style };
	struct rect i = insets(&p);
	r->l -= i.l, r->t -= i.t, r->r += i.r, r->b += i.b;
	return 1;
}
W static u32 GetDoubleClickTime(void) { return 500; }
W static u32 GetKeyState(int k);
W static u32 GetKeyboardState(u8 *to) { for (int k = 0; k < 256; k++) { u32 v = GetKeyState(k); to[k] = (u8)((v & 0x8000 ? 0x80 : 0) | (v & 1)); } return 1; }
W static u32 TranslateMDISysAccel(u32 h, void *m) { (void)h, (void)m; return 0; }
W static u32 GetCursor(void) { return 0; }
W static u32 DefFrameProcA(u32 h, u32 client_, u32 m, u32 w, u32 l) { (void)client_; return DefWindowProcA(h, m, w, l); }
W static u32 AdjustWindowRectEx(struct rect *r, u32 style, u32 menu, u32 ex) { (void)ex; return AdjustWindowRect(r, style, menu); }
W static u32 ClientToScreen(u32 h, s32 *p) { struct wnd *w = wnd_get(h); int x, y; if (w) origin(w, &x, &y, 1), p[0] += x, p[1] += y; return 1; }
W static u32 ScreenToClient(u32 h, s32 *p) { struct wnd *w = wnd_get(h); int x, y; if (w) origin(w, &x, &y, 1), p[0] -= x, p[1] -= y; return 1; }
W static u32 BeginPaint(u32 h, u32 *ps)
{
	struct wnd *w = wnd_get(h);
	memset(ps, 0, 64);
	if (!w) return 0;
	return ps[0] = paint_begin(w, (struct rect *)(void *)(ps + 2));
}
W static u32 EndPaint(u32 h, const u32 *ps) { (void)h; paint_end(ps[0]); return 1; }
static u32 get_dc(u32 h)
{
	static struct surf none;
	static u16 px[16];
	struct wnd *w = wnd_get(h);
	gem_start();
	if (w) return client_dc(w);
	none.w = 16, none.h = 1, none.px = px;
	return dc_new(&none, 0, 0, NULL);
}
W static u32 GetDC(u32 h)
{
	u32 r = get_dc(h);
	struct dc *d = dc_get(r);
	if (d)
		d->wnd = h;
	return r;
}
W static u32 WindowFromDC(u32 h) { struct dc *d = dc_get(h); return d ? d->wnd : 0; }

/* The screen's modes, for OpenGL games that go to full screen (GLQuake): the 3dfx card changes the mode itself, when Glide opens. */
static const u16 modes[3][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 } };
W static u32 EnumDisplaySettingsA(const char *dev, u32 n, u8 *m)       /* a DEVMODE */
{
	(void)dev;
	if (n < 0xFFFFFFFEu && n >= 3)
		return 0;
	u32 w = n < 3 ? modes[n][0] : (u32)screen_w, h = n < 3 ? modes[n][1] : (u32)screen_h;
	memcpy(m + 40, &(u32){ 0x40000 | 0x80000 | 0x100000 | 0x400000 }, 4);
	memcpy(m + 104, &(u32){ 16 }, 4), memcpy(m + 108, &w, 4), memcpy(m + 112, &h, 4), memset(m + 116, 0, 4), memcpy(m + 120, &(u32){ 60 }, 4);
	return 1;
}
W static u32 ChangeDisplaySettingsA(const u8 *m, u32 how)      /* 0: done; -2: no such mode */
{
	u32 fields, v[3];
	(void)how;
	if (!m)
		return 0;
	memcpy(&fields, m + 40, 4), memcpy(v, m + 104, 12);
	if ((fields & 0x40000) && v[0] != 16)
		return (u32)-2;
	if (fields & 0x80000)
		for (int i = 0; modes[i][0] != v[1] || modes[i][1] != v[2]; i++)
			if (i == 2)
				return (u32)-2;
	return 0;
}
W static u32 ReleaseDC(u32 h, u32 dc) { (void)h; dc_free(dc); return 1; }
W static u32 GetWindowLongA(u32 h, int i)
{
	struct wnd *w = wnd_get(h);
	if (!w) return 0;
	switch (i) {
	case -4: return w->proc;
	case -6: return w->inst;
	case -8: return w->parent ? w->parent->h : w->owner ? w->owner->h : 0;
	case -12: return w->id;
	case -16: return w->style;
	case -20: return w->ex;
	case -21: return w->user;
	}
	return i >= 0 && (u32)i + 4 <= w->c->extra ? *(u32 *)(void *)(w->extra + i) : 0;
}
W static u32 SetWindowLongA(u32 h, int i, u32 v)
{
	struct wnd *w = wnd_get(h);
	u32 was = GetWindowLongA(h, i);
	if (!w) return 0;
	switch (i) {
	case -4: w->proc = v; break;
	case -12: w->id = v; break;
	case -16: w->style = (v & ~WS_VISIBLE) | (w->style & WS_VISIBLE); w->in = insets(w); break;
	case -20: w->ex = v; w->in = insets(w); break;
	case -21: w->user = v; break;
	default: if (i >= 0 && (u32)i + 4 <= w->c->extra) *(u32 *)(void *)(w->extra + i) = v;
	}
	return was;
}
static u32 *class_word(struct cls *c, int i)
{
	switch (i) {
	case -8: return &c->menu; case -10: return &c->brush; case -12: return &c->cursor; case -14: return &c->icon; case -16: return &c->inst;
	case -18: case -20: return &c->extra; case -24: return &c->proc; case -26: return &c->style; case -34: return &c->icon2;
	}
	return NULL;
}
W static u32 GetClassLongA(u32 h, int i) { struct wnd *w = wnd_get(h); u32 *p = w ? class_word(w->c, i) : NULL; return p ? *p : 0; }
W static u32 SetClassLongA(u32 h, int i, u32 v) { struct wnd *w = wnd_get(h); u32 *p = w ? class_word(w->c, i) : NULL, was = p ? *p : 0; if (p) *p = v; return was; }
W static u32 GetDlgItem(u32 h, u32 id) { struct wnd *w = wnd_get(h), *c = w ? by_id(w, id) : NULL; return c ? c->h : fail(1421); }
W static u32 EnumChildWindows(u32 h, u32 fn, u32 lp)
{
	struct wnd *w = wnd_get(h);
	u32 l[256];
	int n = 0;
	if (w) for (struct wnd *c = w->child; c && n < 256; c = c->next) l[n++] = c->h;
	for (int i = 0; i < n; i++)
		if (wnd_get(l[i]) && (!callw(fn, 2, l[i], lp) || !EnumChildWindows(l[i], fn, lp))) return 0;
	return 1;
}
W static u32 EnableWindow(u32 h, u32 yes)
{
	struct wnd *w = wnd_get(h);
	if (!w) return 0;
	u32 was = (w->style & WS_DISABLED) != 0;
	w->style = yes ? w->style & ~WS_DISABLED : w->style | WS_DISABLED;
	if (was == (yes != 0)) send(w, 0x0A, yes, 0), invalidate(w, NULL, 1);
	return was;
}
static u32 hw(struct wnd *w) { return w ? w->h : 0; }
W static u32 SetFocus(u32 h) { u32 was = hw(focus); set_focus(wnd_get(h)); return was; }
W static u32 GetFocus(void) { return hw(focus); }
W static u32 GetActiveWindow(void) { return hw(active); }
W static u32 SetForegroundWindow(u32 h) { struct wnd *w = wnd_get(h); if (w && w->gem) wind_set_int((short)w->gem, WF_TOP, w->gem), active = w; return 1; }
W static u32 GetDesktopWindow(void) { gem_start(); return 0; }
W static u32 SetCapture(u32 h) { u32 was = hw(capture); set_capture(wnd_get(h)); return was; }
W static u32 ReleaseCapture(void) { set_capture(NULL); return 1; }
W static u32 GetCapture(void) { return hw(capture); }
W static u32 GetParent(u32 h) { return GetWindowLongA(h, -8); }
W static u32 IsWindow(u32 h) { return wnd_get(h) != NULL; }
W static u32 GetCursorPos(s32 *p) { p[0] = mx, p[1] = my; return 1; }
W static u32 GetKeyState(int k)
{
	if (raw_input && k > 2) return (down[k & 255] & 1 ? 0xFFFFFF80 : 0) | (down[k & 255] & 2 ? 1 : 0);
	long s = Kbshift(-1);
	switch (k) {
	case 1: return mb & 1 ? 0xFFFFFF80 : 0; case 2: return mb & 2 ? 0xFFFFFF80 : 0;
	case 0x10: return s & 3 ? 0xFFFFFF80 : 0; case 0x11: return s & 4 ? 0xFFFFFF80 : 0; case 0x12: return s & 8 ? 0xFFFFFF80 : 0; case 0x14: return s & 16 ? 1 : 0;
	}
	return 0;
}
W static u32 GetSystemMetrics(int i)
{
	gem_start();
	switch (i) {
	case 0: return (u32)screen_w; case 1: return (u32)screen_h; case 2: case 3: return SBW; case 4: return 19; case 5: case 6: return 1; case 7: case 8: return 3;
	case 11: case 12: case 13: case 14: return 32; case 19: return 1; case 43: return 2; case 49: case 50: return 16;
	}
	return 0;
}
static u32 image(u32 inst, const char *n, u32 group)    /* an icon or cursor: the best of its group */
{
	const u8 *g = inst ? res(inst, group, n, NULL) : NULL;
	if (!g) return 0;
	int best = -1, k = r16(g + 4), score = -1;
	for (int i = 0; i < k; i++) {
		const u8 *e = g + 6 + 14 * i;
		int s = group == 14 ? (e[0] == 32) * 100 + (r16(e + 6) <= 8 ? r16(e + 6) : 1) : 1;
		if (s > score) score = s, best = r16(e + 12);
	}
	u32 size;
	const u8 *b = best >= 0 ? res(inst, group - 11, (const char *)best, &size) : NULL;
	return b ? icon_load(group == 12 ? b + 4 : b, size, 0, 0) : 0;
}
u32 load_icon(u32 inst, u32 n);
u32 load_icon(u32 inst, u32 n) { return image(inst, (const char *)n, 14); }
W static u32 LoadIconA(u32 inst, const char *n) { u32 r = image(inst, n, 14); return r ? r : 0x3FFF; }
W static u32 LoadCursorA(u32 inst, const char *n) { u32 r = image(inst, n, 12); return r ? r : 0x3F00 | ((u32)n & 0xFF); }
W static u32 SetCursor(u32 c)
{
	static const struct { u8 id; short form; } f[] = { { 0x02, BUSYBEE }, { 0x01, TEXT_CRSR }, { 0x03, THIN_CROSS }, { 0x89, POINT_HAND } };
	u32 was = cursor_now;
	short g = ARROW;
	cursor_now = c;
	for (unsigned i = 0; i < sizeof f / sizeof *f; i++) if (c >> 8 == 0x3F && (c & 0xFF) == f[i].id) g = f[i].form;
	if (vh >= 0 && was != c) graf_mouse(g, NULL);
	return was;
}
W static u32 LoadImageA(u32 inst, const char *n, u32 kind, int w, int h, u32 how);
W static u32 LoadBitmapA(u32 inst, const char *n) { return inst ? LoadImageA(inst, n, 0, 0, 0, 0) : 0; }
W static u32 GetIconInfo(u32 i, u32 *o) { (void)i; memset(o, 0, 20); return 0; }
W static u32 DrawIcon(u32 dc, int x, int y, u32 i) { struct dc *d = dc_get(dc); if (d) icon_draw(d, x, y, i, 32, 32); return 1; }
W static u32 DrawFocusRect(u32 dc, const struct rect *r)        /* dotted, and gone when it is drawn again */
{
	struct dc *d = dc_get(dc);
	if (!d) return 0;
	for (int y = r->t; y < r->b; y++)
		for (int x = r->l; x < r->r; x += y == r->t || y == r->b - 1 || r->r - r->l < 2 ? 1 : r->r - r->l - 1) {
			int X = x + d->ox, Y = y + d->oy;
			if ((x + y) & 1 || X < d->clip.l || X >= d->clip.r || Y < d->clip.t || Y >= d->clip.b) continue;
			d->s->px[Y * d->s->w + X] ^= 0xFFFF;
		}
	struct rect e = { r->l + d->ox, r->t + d->oy, r->r + d->ox, r->b + d->oy };
	if (rect_and(&e, &d->clip)) touch(d->s, &e);
	return 1;
}
W static u32 FillRect(u32 dc, const struct rect *r, u32 b) { struct dc *d = dc_get(dc); if (d) brush_fill(d, r, b); return 1; }
W static int DrawTextA(u32 dc, const char *s, int n, struct rect *r, u32 how) { struct dc *d = dc_get(dc); return d ? draw_text(d, s, n, r, how) : 0; }
W static int DrawTextExA(u32 dc, const char *s, int n, struct rect *r, u32 how, void *p) { (void)p; return DrawTextA(dc, s, n, r, how); }
W static u32 DrawEdge(u32 dc, struct rect *q, u32 edge, u32 f)
{
	struct dc *d = dc_get(dc);
	struct rect r = *q;
	if (!d) return 0;
	if (edge & 1) frame3d(d, &r, 0xDFDFDF, 0);
	if (edge & 2) frame3d(d, &r, 0x808080, 0xFFFFFF);
	if (edge & 4) frame3d(d, &r, 0xFFFFFF, 0x808080);
	if (edge & 8) frame3d(d, &r, 0, 0xDFDFDF);
	if (f & 0x800) fill(d, r.l, r.t, r.r, r.b, sys_color(15));
	if (f & 0x2000) *q = r;
	return 1;
}
W static u32 DrawFrameControl(u32 dc, struct rect *q, u32 type, u32 st)
{
	struct dc *d = dc_get(dc);
	struct rect r = *q;
	if (!d) return 0;
	if (type == 4 && (st & 0x1F) < 0x10) {          /* check and radio boxes */
		fill(d, r.l, r.t, r.r, r.b, st & 0x100 ? 0xC0C0C0 : 0xFFFFFF);
		frame3d(d, &r, 0x808080, 0xFFFFFF);
		frame3d(d, &r, 0, 0xDFDFDF);
		if (st & 0x400) {
			int w = r.r - r.l, y = r.t + (r.b - r.t) / 2;
			for (int i = 0; i < 7 && i < w; i++) {
				int k = i < 3 ? i : 4 - i;
				fill(d, r.l + 1 + i, y + k - 1, r.l + 2 + i, y + k + 2, st & 0x100 ? 0x808080 : 0);
			}
		}
		return 1;
	}
	fill(d, r.l, r.t, r.r, r.b, sys_color(15));
	if (st & 0x200) {
		frame3d(d, &r, 0, 0xFFFFFF);
		frame3d(d, &r, 0x808080, 0xDFDFDF);
	} else {
		frame3d(d, &r, 0xFFFFFF, 0);
		frame3d(d, &r, 0xDFDFDF, 0x808080);
	}
	return 1;
}
W static u32 GetSysColor(int i) { return sys_color(i); }
W static u32 GetSysColorBrush(int i) { return sys_brush(i); }
W static u32 SetWindowTextA(u32 h, const char *s) { return send(wnd_get(h), 0x0C, 0, (u32)s); }
W static u32 GetWindowTextA(u32 h, char *s, int n) { return send(wnd_get(h), 0x0D, (u32)n, (u32)s); }
W static u32 GetWindowTextLengthA(u32 h) { return send(wnd_get(h), 0x0E, 0, 0); }
W static u32 z0(void) { return 0; }
W static u32 z1(u32 a) { (void)a; return 0; }
W static u32 o1(u32 a) { (void)a; return 1; }
W static u32 z2(u32 a, u32 b) { (void)a, (void)b; return 0; }
W static u32 z3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return 0; }
W static u32 z4(u32 a, u32 b, u32 c, u32 d) { (void)a, (void)b, (void)c, (void)d; return 0; }
W static u32 z7(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g) { (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)g; return 0; }
W static u32 IsZoomed(u32 h) { (void)h; return 0; }

void user_init(void);
void user_init(void)
{
	add_class("#32770", (u32)DefDlgProcA, 8, sizeof(struct dlg), 16);
	controls_init();
}

#define F(n) { #n, n }
W static int DialogBoxIndirectParamA(u32 inst, const u8 *t, u32 parent, u32 proc, u32 param)
{
	struct wnd *w = t ? make_dialog(inst, t, wnd_get(parent), proc, param) : NULL;
	return w ? modal(w) : -1;
}
W static u32 SetDlgItemTextA(u32 h, u32 id, const char *s) { return SetWindowTextA(GetDlgItem(h, id), s); }
W static u32 GetDlgItemTextA(u32 h, u32 id, char *to, int room) { return (u32)GetWindowTextA(GetDlgItem(h, id), to, room); }
W static u32 SendDlgItemMessageA(u32 h, u32 id, u32 msg, u32 wp, u32 lp) { return SendMessageA(GetDlgItem(h, id), msg, wp, lp); }
W static u32 GetLastActivePopup(u32 h) { for (struct wnd *w = tops; w; w = w->next) if (w->owner && w->owner->h == h && w->style & WS_VISIBLE) return w->h; return h; }
W static u32 GetTopWindow(u32 h) { struct wnd *w = wnd_get(h); return h ? w ? hw(w->child) : 0 : hw(tops); }
W static u32 GetWindowWord(u32 h, int i) { struct wnd *w = wnd_get(h); return !w ? 0 : i >= 0 && (u32)i + 2 <= w->c->extra ? r16(w->extra + i) : GetWindowLongA(h, i) & 0xFFFF; }
W static u32 SetWindowWord(u32 h, int i, u32 v)
{
	struct wnd *w = wnd_get(h);
	u32 was = GetWindowWord(h, i);
	if (w && i >= 0 && (u32)i + 2 <= w->c->extra) w->extra[i] = (u8)v, w->extra[i + 1] = (u8)(v >> 8);
	return was;
}
W static u32 SetRect(s32 *r, s32 a, s32 b, s32 c, s32 d) { r[0] = a, r[1] = b, r[2] = c, r[3] = d; return 1; }
W static u32 OemToCharA(const char *s, char *to) { memmove(to, s, strlen(s) + 1); return 1; }
W static u32 OemToCharBuffA(const char *s, char *to, u32 n) { memmove(to, s, n); return 1; }
W static u32 GetClassInfoA(u32 inst, const char *n, u32 *o)
{
	u32 x[12];
	if (!GetClassInfoExA(inst, n, x)) return 0;
	o[0] = x[1], o[1] = x[2], o[2] = x[3], o[3] = x[4], o[4] = x[5], o[5] = x[6], o[6] = x[7], o[7] = x[8], o[8] = x[9], o[9] = x[10];
	return 1;
}
/* IMAGE_BITMAP, ICON, CURSOR; from the program, or from a file (0x10) */
W static u32 LoadImageA(u32 inst, const char *n, u32 kind, int w, int h, u32 how)
{
	(void)w, (void)h;
	if (kind == 1) return LoadIconA(inst, n);
	if (kind == 2) return LoadCursorA(inst, n);
	u8 *file = NULL;
	const u8 *b;
	if (how & 0x10) {
		long f = Fopen(n, 0), size = f < 0 ? 0 : Fseek(0, (short)f, 2);
		if (f < 0) return fail(2);
		if (size > 54 && (file = malloc((size_t)size + 4))) (void)Fseek(0, (short)f, 0), (void)Fread((short)f, size, file);
		(void)Fclose((short)f);
		if (!file || r16(file) != 0x4D42) { free(file); return fail(13); }
		b = file + 14;
	} else if (!(b = res(inst, 2, n, NULL))) return fail(1812);
	u32 bpp = r16(b + 14), used = r32(b + 32), pal = bpp > 8 ? r32(b + 16) == 3 ? 12 : 0 : 4 * (used ? used : 1u << bpp);
	u32 r = CreateDIBitmap(0, b, 4, file ? file + r32(file + 10) : b + r32(b) + pal, b, 0);
	free(file);
	return r;
}
W static u32 SetWindowRgn(u32 h, u32 rgn, u32 draw) { (void)rgn, (void)draw; return wnd_get(h) != NULL; }      /* (a window stays a rectangle) */
W static u32 InflateRect(s32 *r, s32 x, s32 y) { r[0] -= x, r[1] -= y, r[2] += x, r[3] += y; return 1; }
W static u32 FrameRect(u32 dc, const struct rect *r, u32 b)
{
	struct dc *d = dc_get(dc);
	if (!d) return 0;
	struct rect e[4] = { { r->l, r->t, r->r, r->t + 1 }, { r->l, r->b - 1, r->r, r->b }, { r->l, r->t, r->l + 1, r->b }, { r->r - 1, r->t, r->r, r->b } };
	for (int i = 0; i < 4; i++) brush_fill(d, &e[i], b);
	return 1;
}
/* DDE: nobody answers (the Program Manager, whom installers ask for their icons, is not there) */
W static u32 dde1(u32 a) { (void)a; return 0; }
W static u32 dde2(u32 a, u32 b) { (void)a, (void)b; return 0; }
W static u32 dde3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return 0; }
W static u32 dde4(u32 a, u32 b, u32 c, u32 d) { (void)a, (void)b, (void)c, (void)d; return 0; }
W static u32 dde5(u32 a, u32 b, u32 c, u32 d, u32 e) { (void)a, (void)b, (void)c, (void)d, (void)e; return 0; }
W static u32 dde8(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h) { (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)g, (void)h; return 0; }
W static u32 DdeInitializeA(u32 *id, u32 fn, u32 how, u32 z) { (void)fn, (void)how, (void)z; if (id) *id = 1; return 0; }
W static u32 DdeGetLastError(u32 id) { (void)id; return 0x400A; }       /* no conversation */
W static u32 IsCharAlphaNumericA(u32 c) { c &= 255; return isalnum((int)c) || c >= 0xC0; }
W static u32 IsCharAlphaA(u32 c) { c &= 255; return isalpha((int)c) || c >= 0xC0; }
W static u32 MapDialogRect(u32 h, struct rect *r)
{
	struct wnd *w = wnd_get(h);
	if (!w) return 0;
	const struct font *f = font_of(DLG(w)->font);
	int ux = 6, uy = f->h - 1;
	r->l = r->l * ux / 4, r->r = r->r * ux / 4, r->t = r->t * uy / 8, r->b = r->b * uy / 8;
	return 1;
}
W static int LoadStringA(u32 inst, u32 id, char *to, int room)
{
	const u8 *p = res(inst, 6, (const char *)((id >> 4 & 0xFFF) + 1), NULL);
	if (room < 1) return 0;
	to[0] = 0;
	if (!p) return 0;
	for (u32 i = 0; i < (id & 15); i++) p += 2 + 2 * r16(p);
	int n = r16(p), k = 0;
	for (; k < n && k + 1 < room; k++) to[k] = r16(p + 2 + 2 * k) < 256 ? (char)r16(p + 2 + 2 * k) : '?';
	to[k] = 0;
	return k;
}
W static u32 MessageBoxExA(u32 parent, const char *text, const char *title, u32 how, u32 lang) { (void)lang; return MessageBoxA(parent, text, title, how); }
W static const char *CharNextA(const char *s) { return *s ? s + 1 : s; }
W static const char *CharPrevA(const char *b, const char *s) { return s > b ? s - 1 : s; }
W static u32 OffsetRect(s32 *r, int x, int y) { r[0] += x, r[2] += x, r[1] += y, r[3] += y; return 1; }
W static u32 IntersectRect(struct rect *to, const struct rect *a, const struct rect *b)
{
	struct rect r = *a;
	int some = rect_and(&r, b);
	*to = some ? r : (struct rect){ 0, 0, 0, 0 };
	return (u32)some;
}
W static u32 PtInRect(const struct rect *r, int x, int y) { return x >= r->l && x < r->r && y >= r->t && y < r->b; }
W static u32 CharUpperA(u32 s)
{
	if (s < 65536) return (u32)toupper((int)(s & 255));
	for (u8 *p = (u8 *)s; *p; p++) *p = (u8)toupper(*p);
	return s;
}
W static u32 CharLowerA(u32 s)
{
	if (s < 65536) return (u32)tolower((int)(s & 255));
	for (u8 *p = (u8 *)s; *p; p++) *p = (u8)tolower(*p);
	return s;
}
/* OPENFILENAME by the file selector of the desktop */
static u32 ask_file(u8 *o, const char *title)
{
	char path[300], name[260] = "";
	char *file = (char *)r32(o + 28), *cut;
	const char *dir = (const char *)r32(o + 44), *t = (const char *)r32(o + 48);
	short ok = 0;
	if (r32(o + 32) < 2 || !file) return 0;
	gem_start();
	if (file[0]) snprintf(name, sizeof name, "%s", strrchr(file, 92) ? strrchr(file, 92) + 1 : file);
	if (dir && *dir) snprintf(path, sizeof path, "%s%s*.*", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\");
	else path[0] = (char)('A' + Dgetdrv()), path[1] = ':', (void)Dgetpath(path + 2, 0), strcat(path, "\\*.*");
	if (!fsel_exinput(path, name, &ok, t && *t ? t : title) || !ok || !name[0]) return 0;
	if ((cut = strrchr(path, '\\'))) cut[1] = 0;
	if (strlen(path) + strlen(name) >= r32(o + 32)) return 0;
	sprintf(file, "%s%s", path, name);
	*(u16 *)(void *)(o + 56) = (u16)strlen(path);
	return 1;
}
/* The windows for files of Windows 3.1, when the program brings its own template and a hook: it does what it likes with
 * them (installers: choose a folder), and counts on the lists being filled: 1121 the folders, 1137 the drives,
 * 1088 where we are. */
static char od_path[270];
static u8 *od;
static void od_fill(u32 h)
{
	char *n, line[270];
	int up = 0;
	(void)Dsetdrv(toupper(od_path[0]) - 'A');     /* the hook asks for the current folder, as it was then */
	(void)Dsetpath(od_path + 2);
	int k = list_folders(od_path, &n);
	u32 l = GetDlgItem(h, 1121), c = GetDlgItem(h, 1137);
	SendMessageA(l, 0x184, 0, 0);
	for (const char *p = od_path; *p; ) {           /* the way here */
		const char *e = strchr(p, '\\');
		int len = e ? (int)(e - p) + (p == od_path) : (int)strlen(p);
		if (!len) break;
		sprintf(line, "%*s%.*s", up, "", len, p);
		SendMessageA(l, 0x181, INVALID, (u32)line);
		up++;
		if (!e) break;
		p = e + 1;
	}
	for (int i = 0; i < k; i++) {
		sprintf(line, "%*s%s", up, "", n + 128 * i);
		SendMessageA(l, 0x181, INVALID, (u32)line);
	}
	free(n);
	SendMessageA(l, 0x186, (u32)(up - 1), 0);
	SendMessageA(c, 0x14B, 0, 0);
	u32 m = (u32)Drvmap(), at = 0, sel = 0;
	for (int i = 0; i < 26; i++) {
		if (!(m >> i & 1)) continue;
		sprintf(line, "%c:", 'a' + i);
		if (i == toupper(od_path[0]) - 'A') sel = at;
		SendMessageA(c, 0x143, 0, (u32)line);
		at++;
	}
	SendMessageA(c, 0x14E, sel, 0);
	strcpy(line, od_path);
	if (strlen(line) > 3) line[strlen(line) - 1] = 0;
	SetWindowTextA(GetDlgItem(h, 1088), line);
}
/* What Windows tells the hook besides: another folder or drive was chosen, so that it can show the path itself; and
 * OK was clicked, where anything but 0 means that the window stays. */
static u32 od_tell(u32 h, const char *what, u32 wp, u32 lp)
{
	return callw(r32(od + 68), 4, h, RegisterWindowMessageA(what), wp, lp);
}
W static u32 od_proc(u32 h, u32 msg, u32 wp, u32 lp)
{
	if (msg == 0x110) od = (u8 *)lp, od_fill(h);
	u32 r = callw(r32(od + 68), 4, h, msg, wp, lp);
	if (r || msg == 0x110) return r;
	u32 id = wp & 0xFFFF, code = wp >> 16;
	char line[270];
	if (msg == 0x2C) { ((u32 *)lp)[4] = 14; return 1; }
	if (msg == 0x2B) {                              /* its lists are drawn by their owner */
		u32 *d = (u32 *)lp;
		struct dc *dc = dc_get(d[6]);
		struct rect a = { (s32)d[7], (s32)d[8], (s32)d[9], (s32)d[10] };
		if (!dc) return 1;
		fill(dc, a.l, a.t, a.r, a.b, sys_color(d[4] & 1 ? 13 : 5));
		if (d[2] == INVALID) return 1;
		line[0] = 0;
		SendMessageA(d[5], d[1] == 1137 ? 0x148 : 0x189, d[2], (u32)line);
		int in = 0;
		while (line[in] == ' ' && d[1] == 1121) in++;
		dc->text = sys_color(d[4] & 1 ? 14 : 8), dc->opaque = 0;
		text_out(dc, a.l + 3 + 8 * in, a.t, line + in, (int)strlen(line + in), font_of(dc->font));
		return 1;
	}
	if (msg != 0x111) return 0;
	if (id == 1121 && code == 2) {                  /* a double click: into that folder */
		int i = (int)SendMessageA(lp, 0x188, 0, 0), up = 0;
		if (i < 0) return 1;
		SendMessageA(lp, 0x189, (u32)i, (u32)line);
		for (const char *p = od_path; *p; p++) up += *p == '\\';
		if (i < up) {
			char *p = od_path;
			for (int k = 0; k <= i; k++) p = strchr(p, '\\') + 1;
			*p = 0;
		} else if (strlen(od_path) + strlen(line) < sizeof od_path - 2) {
			strcat(od_path, line + strspn(line, " "));
			strcat(od_path, "\\");
		}
		od_fill(h);
		(void)od_tell(h, "commdlg_LBSelChangedNotify", 1121, (u32)i);
		return 1;
	}
	if (id == 1137 && code == 1) {
		SendMessageA(lp, 0x148, SendMessageA(lp, 0x147, 0, 0), (u32)line);
		sprintf(od_path, "%c:\\", toupper(line[0]));
		od_fill(h);
		(void)od_tell(h, "commdlg_LBSelChangedNotify", 1137, 0);
		return 1;
	}
	if (id == 2 && code < 2) { EndDialog(h, 0); return 1; }
	if (id == 1 && code < 2) {
		char name[270] = "", *file = (char *)r32(od + 28);
		GetWindowTextA(GetDlgItem(h, 1152), name, sizeof name);
		if (!name[0] || !file || strlen(name) + strlen(od_path) >= r32(od + 32)) return 1;
		sprintf(file, "%s%s", strchr(name, ':') ? "" : od_path, name);
		if (od_tell(h, "commdlg_FileNameOK", 0, (u32)od)) return 1;
		EndDialog(h, 1);
		return 1;
	}
	return 0;
}
static int old_dialog(u8 *o, u32 *r)
{
	const u8 *t = r32(o + 52) & 0x40 && r32(o + 68) && !(r32(o + 52) & 0x80000) ? res(r32(o + 8), 5, (const char *)r32(o + 72), NULL) : NULL;
	const char *dir = (const char *)r32(o + 44);
	if (!t) return 0;
	char full[270];
	od = o;
	if (dir && dir[0] && dir[1] == ':') snprintf(full, sizeof full - 1, "%s", dir);
	else full[0] = (char)('A' + Dgetdrv()), full[1] = ':', (void)Dgetpath(full + 2, 0);
	if (!full[2] || full[strlen(full) - 1] != '\\') strcat(full, "\\");
	strcpy(od_path, full);
	struct wnd *w = make_dialog(r32(o + 8), t, wnd_get(r32(o + 4)), (u32)od_proc, (u32)o);
	char was[270];
	was[0] = (char)('A' + Dgetdrv()), was[1] = ':', (void)Dgetpath(was + 2, 0);
	*r = w ? (u32)modal(w) : 0;
	if (r32(o + 52) & 8 || !*r) (void)Dsetdrv(was[0] - 'A'), (void)Dsetpath(was[2] ? was + 2 : "\\");
	return 1;
}
W u32 GetOpenFileNameA(u8 *o) { u32 r; return old_dialog(o, &r) ? r : ask_file(o, "Open"); }
W u32 GetSaveFileNameA(u8 *o) { u32 r; return old_dialog(o, &r) ? r : ask_file(o, "Save as"); }
/* Hooks: nobody else is there to be listened to */
W static u32 SetWindowsHookExA(int kind, u32 fn, u32 inst, u32 tid) { (void)fn, (void)inst, (void)tid; return 0x5000u + (u32)kind; }
W static u32 UnhookWindowsHookEx(u32 h) { (void)h; return 1; }
W static u32 CallNextHookEx(u32 h, int c, u32 w, u32 l) { (void)h, (void)c, (void)w, (void)l; return 0; }
W static u32 UnregisterClassA(const char *n, u32 inst) { (void)n, (void)inst; return 1; }
W static u32 SetRectEmpty(s32 *r) { memset(r, 0, 16); return 1; }
W static u32 IsRectEmpty(const s32 *r) { return r[0] >= r[2] || r[1] >= r[3]; }
W static u32 CopyRect(s32 *a, const s32 *b) { memcpy(a, b, 16); return 1; }
W static u32 EqualRect(const s32 *a, const s32 *b) { return !memcmp(a, b, 16); }
W static u32 UnionRect(s32 *o, const s32 *a, const s32 *b)
{
	s32 r[4];
	if (IsRectEmpty(a)) memcpy(r, b, 16);
	else if (IsRectEmpty(b)) memcpy(r, a, 16);
	else for (int i = 0; i < 4; i++) r[i] = i < 2 ? a[i] < b[i] ? a[i] : b[i] : a[i] > b[i] ? a[i] : b[i];
	memcpy(o, r, 16);
	return !IsRectEmpty(o);
}
W static u32 SubtractRect(struct rect *o, const struct rect *a, const struct rect *b)
{
	struct rect r = *a, x = *a;
	if (rect_and(&x, b)) {                          /* only where a rectangle is left */
		if (x.t <= r.t && x.b >= r.b) { if (x.l <= r.l) r.l = x.r; else if (x.r >= r.r) r.r = x.l; }
		else if (x.l <= r.l && x.r >= r.r) { if (x.t <= r.t) r.t = x.b; else if (x.b >= r.b) r.b = x.t; }
	}
	if (r.l >= r.r || r.t >= r.b) r = (struct rect){ 0, 0, 0, 0 };
	*o = r;
	return r.r != 0;
}
W static u32 GetWindowPlacement(u32 h, u32 *p)
{
	s32 r[4];
	if (!GetWindowRect(h, (void *)r)) return 0;
	p[1] = 0, p[2] = IsWindowVisible(h) ? 1 : 0, p[3] = p[4] = p[5] = p[6] = INVALID;
	memcpy(p + 7, r, 16);
	return 1;
}
W static u32 SetWindowPlacement(u32 h, const s32 *p) { return SetWindowPos(h, 0, p[7], p[8], p[9] - p[7], p[10] - p[8], 0x14) && (ShowWindow(h, (u32)p[2]), 1); }
W static u32 VkKeyScanA(u32 c)
{
	c &= 255;
	if (c >= 'a' && c <= 'z') return c - 32;
	if (c >= 'A' && c <= 'Z') return c | 0x100;
	if (c == ' ' || (c >= '0' && c <= '9') || c == 13 || c == 9 || c == 27 || c == 8) return c;
	return INVALID;
}
W static u32 CreateDialogIndirectParamA(u32 inst, const u8 *t, u32 parent, u32 proc, u32 param) { struct wnd *w = t ? make_dialog(inst, t, wnd_get(parent), proc, param) : NULL; return w ? w->h : 0; }
W static u32 CharUpperBuffA(char *s, u32 n) { for (u32 i = 0; i < n; i++) s[i] = (char)toupper((u8)s[i]); return n; }
W static u32 CharToOemA(const char *s, char *to) { memmove(to, s, strlen(s) + 1); return 1; }
W static u32 EnumWindows(u32 fn, u32 lp)
{
	u32 l[64];
	int n = 0;
	for (struct wnd *w = tops; w && n < 64; w = w->next) l[n++] = w->h;
	for (int i = 0; i < n; i++) if (wnd_get(l[i]) && !callw(fn, 2, l[i], lp)) return 0;
	return 1;
}
W static u32 GetWindowDC(u32 h) { return GetDC(h); }
W static u32 RedrawWindow(u32 h, const struct rect *r, u32 rgn, u32 how) { (void)rgn; InvalidateRect(h, r, how & 4); if (how & 0x100) UpdateWindow(h); return 1; }
W static u32 ScrollWindow(u32 h, int x, int y, const void *r, const void *c) { (void)x, (void)y, (void)r, (void)c; return InvalidateRect(h, NULL, 1); }
W static u32 IsDlgButtonChecked(u32 h, u32 id) { return SendDlgItemMessageA(h, id, 0xF0, 0, 0); }
W static u32 CheckDlgButton(u32 h, u32 id, u32 on) { (void)SendDlgItemMessageA(h, id, 0xF1, on, 0); return 1; }
W static u32 CheckRadioButton(u32 h, u32 a, u32 z, u32 id) { for (u32 i = a; i <= z; i++) (void)CheckDlgButton(h, i, i == id); return 1; }
W static u32 EnumThreadWindows(u32 tid, u32 fn, u32 lp)
{
	u32 l[64];
	int n = 0;
	for (struct wnd *w = tops; w && n < 64; w = w->next) if (w->tid == tid) l[n++] = w->h;
	for (int i = 0; i < n; i++) if (wnd_get(l[i]) && !callw(fn, 2, l[i], lp)) return 0;
	return 1;
}
W static u32 InvertRect(u32 dc, const struct rect *r)
{
	struct dc *d = dc_get(dc);
	if (!d) return 0;
	struct rect a = { r->l + d->ox, r->t + d->oy, r->r + d->ox, r->b + d->oy };
	if (!rect_and(&a, &d->clip)) return 1;
	for (int y = a.t; y < a.b; y++) for (int x = a.l; x < a.r; x++) d->s->px[y * d->s->w + x] ^= 0xFFFF;
	touch(d->s, &a);
	return 1;
}
W static u32 IsChild(u32 p, u32 c) { struct wnd *w = wnd_get(c); while (w && w->parent) { w = w->parent; if (w->h == p) return 1; } return 0; }
struct fn user32_fns[] = {
	F(EnumThreadWindows), F(InvertRect), F(IsChild),
	F(VkKeyScanA), F(CreateDialogIndirectParamA), F(CharUpperBuffA), F(CharToOemA), F(EnumWindows), F(GetWindowDC), F(RedrawWindow), F(ScrollWindow), F(IsDlgButtonChecked), F(CheckDlgButton), F(CheckRadioButton),
	{ "SetScrollInfo", dde4 }, { "GetScrollInfo", dde3 }, { "ShowScrollBar", dde3 }, { "SetScrollRange", dde5 }, { "SetScrollPos", dde4 }, { "GetScrollPos", dde2 }, { "ModifyMenuA", dde5 }, { "GetMenuStringA", dde5 }, { "LoadAcceleratorsA", dde2 }, { "TranslateAcceleratorA", dde3 },
	F(SetRectEmpty), F(IsRectEmpty), F(CopyRect), F(EqualRect), F(UnionRect), F(SubtractRect), F(GetWindowPlacement), F(SetWindowPlacement),
	F(SetWindowsHookExA), F(UnhookWindowsHookEx), F(CallNextHookEx), F(UnregisterClassA),
	F(DdeInitializeA), F(DdeGetLastError), { "DdeUninitialize", dde1 }, { "DdeFreeDataHandle", dde1 }, { "DdeDisconnect", dde1 }, { "DdeFreeStringHandle", dde2 }, { "DdeCreateStringHandleA", dde3 }, { "DdeConnect", dde4 }, { "DdeGetData", dde4 },
	{ "DdeClientTransaction", dde8 }, F(IsCharAlphaNumericA), F(IsCharAlphaA), F(MapDialogRect), F(LoadStringA), F(MessageBoxExA), F(CharNextA), F(CharPrevA), F(OffsetRect), F(IntersectRect), F(PtInRect), F(CharUpperA), F(CharLowerA),
	{ "LockWindowUpdate", dde1 }, { "GetSystemMenu", dde2 }, { "EnableMenuItem", dde3 }, { "DestroyIcon", dde1 }, { "DestroyCursor", dde1 },
	F(PeekMessageA), F(GetMessageA), F(TranslateMessage), F(DispatchMessageA), F(PostMessageA), F(PostQuitMessage), F(SendMessageA), F(CallWindowProcA), F(RegisterWindowMessageA),
	F(DialogBoxIndirectParamA), F(SetDlgItemTextA), F(GetDlgItemTextA), F(SendDlgItemMessageA), F(GetLastActivePopup), F(GetTopWindow), F(GetWindowWord), F(SetWindowWord),
	F(SetRect), F(OemToCharA), F(OemToCharBuffA), F(SetTimer), F(KillTimer), F(DefWindowProcA), F(DefDlgProcA), F(IsDialogMessageA), F(DialogBoxParamA), F(CreateDialogParamA), F(EndDialog), F(MessageBoxA), F(MessageBoxW), F(RegisterClassA), F(FindWindowExA), F(FindWindowA), F(SetPropA), F(GetPropA), F(RemovePropA), F(WaitMessage), F(GetWindowThreadProcessId), F(BringWindowToTop), F(IsWindowEnabled), F(GetForegroundWindow),
	F(GetWindow), F(GetAsyncKeyState), F(GetClassNameA), F(MessageBeep), F(SetParent), F(IsWindowVisible), F(IsIconic), F(ValidateRect), F(GetMessageTime), F(GetMessagePos),
	F(MapWindowPoints), F(SetCursorPos), F(ShowCursor), F(SetActiveWindow), F(SystemParametersInfoA), { "RegisterHotKey", ok4 }, { "UnregisterHotKey", ok2 }, { "GetMenu", no1 },
	{ "SetMenu", ok2 }, { "DrawMenuBar", ok1w }, { "DeleteMenu", ok3 }, { "AppendMenuA", ok4 }, F(PostThreadMessageA), F(MsgWaitForMultipleObjects), F(wsprintfA), F(wvsprintfA), F(GetKeyboardType), { "WaitForInputIdle", WaitForInputIdle }, F(RegisterClassExA),
	F(GetClassInfoExA), F(CreateWindowExA), F(DestroyWindow), F(ShowWindow), F(UpdateWindow), F(MoveWindow), F(SetWindowPos), F(InvalidateRect), F(GetUpdateRect), F(GetClientRect),
	F(GetWindowRect), F(AdjustWindowRect), F(AdjustWindowRectEx), F(GetDoubleClickTime), F(GetKeyboardState), F(TranslateMDISysAccel), F(GetCursor), F(DefFrameProcA), F(WindowFromDC), F(EnumDisplaySettingsA), F(ChangeDisplaySettingsA), F(ClientToScreen), F(ScreenToClient), F(BeginPaint), F(EndPaint), F(GetDC), F(ReleaseDC), F(GetWindowLongA), F(SetWindowLongA),
	F(GetClassLongA), F(SetClassLongA), F(GetDlgItem), F(EnumChildWindows), F(EnableWindow), F(SetFocus), F(GetFocus), F(GetActiveWindow), F(SetForegroundWindow), F(GetDesktopWindow),
	F(SetCapture), F(ReleaseCapture), F(GetCapture), F(GetParent), F(IsWindow), F(GetCursorPos), F(GetKeyState), F(GetSystemMetrics), F(LoadIconA), F(LoadCursorA), F(LoadBitmapA), F(GetClassInfoA), F(LoadImageA), F(SetWindowRgn), F(InflateRect), F(FrameRect),
	F(SetCursor), F(GetIconInfo), F(DrawIcon), F(DrawFocusRect), F(FillRect), F(DrawTextA), F(DrawTextExA), F(DrawEdge), F(DrawFrameControl), F(GetSysColor), F(GetSysColorBrush), F(SetWindowTextA),
	F(GetWindowTextA), F(GetWindowTextLengthA), F(IsZoomed),
	{ "DefMDIChildProcA", DefWindowProcA }, { "CheckMenuItem", z3 }, { "GetMenuItemCount", z1 }, { "GetMenuItemInfoA", z4 }, { "GetMenuState", z3 }, { "GetSubMenu", z2 },
	{ "SetMenuItemInfoA", z4 }, { "TrackPopupMenu", z7 }, { "LoadMenuA", z2 }, { "ClipCursor", o1 }, { "OpenClipboard", z1 }, { "CloseClipboard", z0 }, { "EmptyClipboard", z0 },
	{ "GetClipboardData", z1 }, { "SetClipboardData", z2 }, { "ExitWindowsEx", z2 },
};
const int user32_n = sizeof user32_fns / sizeof *user32_fns;
