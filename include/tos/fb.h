/* The linear framebuffer a back end hands the core (B3).
 * 8 bpp is palette-indexed (the pixel is the colour register, as on the Falcon
 * and the TT); 16 bpp is RGB 565; 32 bpp is xRGB 8888. */
#ifndef TOS_FB_H
#define TOS_FB_H

#include <tos/types.h>
#include <tos/console.h>

struct fb {
	UBYTE *base;            /* NULL: no framebuffer, the back end's text console is used */
	int width, height;      /* pixels */
	int pitch;              /* bytes from one line to the next */
	int bpp;                /* 8, 16 or 32 */
};
extern struct fb fb;

/* A card's own drawing engine (arch/pc/tdfx.c), NULL without one. Coordinates
 * are inside the screen. Each returns when the drawing is done, or false
 * having drawn nothing. */
struct fb_accel {
	bool (*fill)(int x, int y, int w, int h, uint32_t v, bool xor_it);
	bool (*copy)(int sx, int sy, int dx, int dy, int w, int h);
	bool (*copy_start)(int sx, int sy, int dx, int dy, int w, int h);       /* not waited for */
	/* where the calls draw, and copies come from: bytes from fb.base, bytes a line; all 0: the display */
	void (*aim)(ULONG to, ULONG topitch, ULONG from, ULONG frompitch);
	/* a one-bit picture, each row in `words' ULONGs, bit 31 of the first on the
	 * left: set pixels in fg, clear ones in bg or left alone (transparent);
	 * xor_it: the screen's pixels under the set ones xor fg (transparent) */
	bool (*mono)(int x, int y, int w, int h, const ULONG *bits, int words,
		     uint32_t fg, uint32_t bg, bool transparent, bool xor_it);
};
extern struct fb_accel fb_accel;

/* X_SCALE (tos/vm86.h): */
extern ULONG fb_small;          /* where it is, from fb.base; 0: there is none */
bool tdfx_double(ULONG from, ULONG to, ULONG pitch, int y, int h);
extern ULONG fb_mem;            /* bytes from fb.base on in the card's memory that programs may use; 0: only the
                                 * display's */

/* X_SCREEN (XBIOS): the screen, its modes and its engine for a program that
 * draws in supervisor mode, as XGEM's VDI does. A place to draw is an offset
 * from base and bytes a line, so it can be anywhere in the card's memory. The
 * drawing calls return 0 having done nothing if there is no engine, or if it is
 * busy (from an interrupt). */
#define X_SCREEN 0x5609
struct screen_info {
	LONG size;                      /* of this, filled in by the caller */
	UBYTE *base;
	LONG width, height, pitch, bpp;
	ULONG memory;                   /* bytes from base on */
	LONG (*fill)(ULONG at, ULONG pitch, LONG x, LONG y, LONG w, LONG h, ULONG colour, LONG xor_it);
	/* wait 0: don't wait until it is drawn */
	LONG (*copy)(ULONG from, ULONG frompitch, LONG sx, LONG sy, ULONG to, ULONG topitch, LONG dx, LONG dy,
	             LONG w, LONG h, LONG wait);
	/* bits: see fb_accel.mono; how: 0 fg and bg, 1 only fg, 2 the screen xor fg */
	LONG (*mono)(ULONG at, ULONG pitch, LONG x, LONG y, LONG w, LONG h, const ULONG *bits, LONG words,
	             ULONG fg, ULONG bg, LONG how);
	/* the n-th mode there is (16 bits a pixel), 0: no more; and to change to one, not from an
	 * interrupt. It keeps the card's memory; ask for this structure again afterwards. */
	LONG (*mode)(LONG n, LONG *w, LONG *h);
	LONG (*set)(LONG w, LONG h);
	/* not 0: a program has borrowed the screen (X_SCRLEND, X_VMVGA). Until it is 0
	 * again the display, its mode and the keyboard are the program's; then all of
	 * the display is to be drawn again. (Callers with the size up to here get none.) */
	const volatile LONG *lent;
};
/* Set by the back end, before the console starts. Boot word "fb=WxHxD" asks
 * for a mode; the default is 640x480x8. */
void arch_fb_setpal(int reg, UBYTE r, UBYTE g, UBYTE b);   /* 8 bpp: 8-bit components */
bool fb_parse_mode(int *w, int *h, int *bpp);               /* from the boot command line */

/* The VT52 console on the framebuffer, with Atari's 8x16 system font. */
const struct textsurf *fbcon_init(void);
ULONG fb_rgb(UBYTE r, UBYTE g, UBYTE b);                    /* a pixel value at 16/32 bpp */
extern const UBYTE st_palette[16][3];                       /* TOS's 16 default colours */

/* VsetRGB/VgetRGB: the 256 palette registers, 00RRGGBB (8 bits a gun). They
 * reach the screen at 8 bpp; at 16/32 bpp the VDI maps pens itself. */
void fb_rgb_regs(bool set, WORD index, WORD count, ULONG *rgb);

#endif
