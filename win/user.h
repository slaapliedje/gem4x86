/* USER32's insides: windows, and what its controls (controls.c) need of them */
#ifndef USER_H
#define USER_H
#include "gdi.h"

struct cls { struct cls *next; char name[64]; u32 style, proc, extra, inst, icon, cursor, brush, menu, icon2; };
int sound_open(u32 rate, u8 **ring, u32 *size); /* wave.c */
u32 sound_at(void);
void sound_close(void);
void input_now(void);                           /* user32.c: what keyboard and mouse did is taken in */
extern int dx_screen;                           /* dx.c */
void dx_key(int scan, int e0, int up);
void dx_mouse(int x, int y, int z, int was, int is);
void dx_arrow(int x, int y, int on);
struct wnd {
	struct wnd *parent, *child, *next;      /* next: the one behind it */
	struct wnd *owner;
	struct cls *c;
	u32 tid;                                /* its thread, whose messages it gets */
	u32 h, proc, style, ex, id, user, inst;
	char *text;
	struct rect r;                          /* outside: on the screen, or in the parent's client area */
	struct rect in;                         /* how much of that is not the client area, on each side */
	u8 *extra;
	struct rect upd;                        /* to be painted, in the client area */
	int erase, nc;                          /* its background is to be cleared; its border drawn */
	HANDLE font;
	void *ctl;                              /* a control's own */
	struct surf *s;                         /* a top window: its client area as it looks */
	int gem, zoomed;                        /* its GEM window, 0: not open */
	int sbpos, sbmax, sbpage;               /* a vertical scroll bar */
};
#define WS_CHILD    0x40000000u
#define WS_VISIBLE  0x10000000u
#define WS_DISABLED 0x08000000u
#define WS_CAPTION  0x00C00000u
#define WS_BORDER   0x00800000u
#define WS_VSCROLL  0x00200000u
#define WS_GROUP    0x00020000u
#define WS_TABSTOP  0x00010000u
#define EX_CLIENTEDGE 0x200u
#define SBW 16

struct wnd *wnd_get(HANDLE h);
u32 send(struct wnd *w, u32 msg, u32 wp, u32 lp);
void post(u32 h, u32 msg, u32 wp, u32 lp);
u32 tell(struct wnd *w, u32 code);              /* WM_COMMAND to its parent */
struct rect client(const struct wnd *w);
void invalidate(struct wnd *w, const struct rect *r, int erase);
void update(struct wnd *w);                     /* paint now what is due, it and its children */
HANDLE paint_begin(struct wnd *w, struct rect *r);
void paint_end(HANDLE dc);
HANDLE client_dc(struct wnd *w);
void set_text(struct wnd *w, const char *s);
void set_focus(struct wnd *w);
extern struct wnd *focus, *capture;
void set_capture(struct wnd *w);
u32 ctl_brush(struct wnd *w, HANDLE dc, u32 msg);       /* asks its parent for colours (WM_CTLCOLOR...) */
void post(u32 h, u32 msg, u32 wp, u32 lp);
void post_thread(u32 tid, u32 msg, u32 wp, u32 lp);
void move_wnd(struct wnd *w, int x, int y, int cx, int cy);
void show(struct wnd *w, int yes);
struct wnd *root_of(struct wnd *w);
u32 def_proc(struct wnd *w, u32 msg, u32 wp, u32 lp);
HANDLE make_wnd(u32 ex, const char *cls, const char *text, u32 style, int x, int y, int cx, int cy, struct wnd *parent, u32 id, u32 inst, u32 param);
void destroy(struct wnd *w);
void set_scroll(struct wnd *w, int pos, int max, int page);
void bitmap_draw(struct dc *d, int x, int y, HANDLE h, int w, int hh);
void controls_init(void);
void add_class(const char *name, u32 proc, u32 style, u32 extra, u32 brush);
extern int screen_w, screen_h;
#endif
