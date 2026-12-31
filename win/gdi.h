/* Drawing: surfaces of 16-bit pixels (RGB 565) in memory, and device contexts on them */
#ifndef GDI_H
#define GDI_H
#include "win.h"

struct font { int px, bold, h, asc, avg; const u8 *w; const u32 *bits; };       /* fonts.c; characters 32 to 255 */
extern const struct font fonts[];
extern const int nfonts;

struct rect { s32 l, t, r, b; };
struct surf { int w, h; u16 *px; struct rect dirty; };

/* GDI objects; a handle is GDI_BASE + number */
enum { O_FREE, O_PEN, O_BRUSH, O_FONT, O_BITMAP, O_DC, O_REGION };
struct obj {
	int kind, stock;
	u32 color;                              /* a pen's, a brush's: 0x00BBGGRR; no brush: INVALID */
	const struct font *font;
	struct surf *s;                         /* a bitmap */
	int mono;
	struct rect rgn;                        /* a region: a rectangle, or the one around it */
	u16 pat[8];                             /* a brush with a pattern of 8 by 8 */
	int patterned;
	u8 *dib;                                /* a bitmap whose pixels the program has: its header, then bits */
	const u8 *bits;
};
struct dc {
	struct surf *s;
	int ox, oy;                             /* its 0,0 on the surface */
	struct rect clip;                       /* on the surface */
	u32 text, back;                         /* colours */
	int opaque, x, y;
	HANDLE font, brush, pen, bitmap;
	u32 align;
	u32 wnd;                                /* whose it is, from GetDC */
	struct rect whole;                      /* clip, before the program narrowed it; empty: it did not */
};
struct obj *obj_get(HANDLE h, int kind);
W HANDLE CreateDIBitmap(HANDLE dc, const u8 *hdr, u32 init, const u8 *bits, const u8 *info, u32 use);
HANDLE obj_new(int kind);
struct dc *dc_get(HANDLE h);
HANDLE dc_new(struct surf *s, int ox, int oy, const struct rect *clip);
void dc_free(HANDLE h);

u16 rgb565(u32 color);
void touch(struct surf *s, const struct rect *r);       /* that changed */
void fill(struct dc *d, int l, int t, int r, int b, u32 color);         /* 0x00BBGGRR */
void frame3d(struct dc *d, struct rect *r, u32 tl, u32 br);             /* one pixel, and r is smaller afterwards */
void brush_fill(struct dc *d, const struct rect *r, HANDLE brush);
int text_width(const struct font *f, const char *s, int n);
void text_out(struct dc *d, int x, int y, const char *s, int n, const struct font *f);
const struct font *font_of(HANDLE h);
int draw_text(struct dc *d, const char *s, int n, struct rect *r, u32 how);     /* DrawText */
u32 sys_color(int i);
HANDLE sys_brush(int i);
HANDLE stock(int i);
HANDLE icon_load(const u8 *bits, u32 size, int w, int h);
int icon_blank(HANDLE icon);
void icon_draw(struct dc *d, int x, int y, HANDLE icon, int w, int h);
int rect_and(struct rect *r, const struct rect *a);     /* anything left? */
#endif
