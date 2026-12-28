/*
 * XGEM - Copyright (C) 2026 Francis C Bullen
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.  It is distributed WITHOUT ANY WARRANTY; see
 * the file COPYING for details.
 */
/*
 * vdi.h - internal interfaces of the XGEM VDI.
 *
 * Re-entrancy model
 * -----------------
 * The VDI is entered through trap #2 (d0 = $73) and runs in supervisor
 * mode on the calling process's kernel stack.  It keeps NO per-call
 * global state: every attribute lives in the workstation (VWK) named by
 * the handle, and every drawing routine works on locals plus the target
 * SURFACE.  The only shared resources are:
 *   - the blitter        : claimed with TAS; if busy (e.g. a nested call
 *                          from an interrupt or vex_ vector) the exact
 *                          software emulation runs instead, so a call is
 *                          never blocked or corrupted;
 *   - the text scratch   : claimed with TAS; if busy, text renders glyph
 *                          by glyph straight to the destination;
 *   - the handle table   : allocation guarded by TAS.
 * Any number of processes - on any workspace - may therefore be inside
 * the VDI at once.
 */
#ifndef VDI_H
#define VDI_H

#include "klib.h"
#include "xgem.h"

/* workstation table: handles 1..XG_MAXWS are the physical ones, the rest
 * virtual.  Sized at boot from XGEM.CNF vdihandles= (220 bytes each). */
#define VWK_DEFAULT  256
#define VWK_MIN      32
#define VWK_MAX      1024
#define MAX_FONTS    48

/* ----------------------------------------------------- machine build
 * One source tree, three builds (Makefile): the ST/STe version (68000),
 * and the TT (XGEM_TT) and Falcon (XGEM_FALCON) versions (68030), each
 * with that machine's video modes and colour hardware.                 */
#if defined(XGEM_TT) && defined(XGEM_FALCON)
#error "XGEM_TT and XGEM_FALCON are separate builds"
#endif
#if defined(XGEM_TT) || defined(XGEM_FALCON)
#define XGEM_030     1
#undef  XGEM_DRAG               /* draggable screens: STe video counter only */
#define XG_NPENS     256        /* 8-plane modes: 256 pens            */
#elif defined(XGEM_PC)
#define XGEM_030     1          /* (colours and calls as the TT and Falcon versions) */
#ifndef XGEM_DRAG
#define XGEM_DRAG    1          /* the display is put together line by line */
#endif
#define XG_NPENS     256
#else
#define XG_NPENS     16
#endif
#if defined(XGEM_FALCON) || defined(XGEM_PC)
#define XGEM_TC      1          /* 16-bit true colour */
#endif
#if defined(XGEM_DRAG) && !defined(XGEM_PC)
#define XGEM_TIMERB  1          /* the STe's hardware splits */
#endif
#ifdef XGEM_TC
typedef ULONG HWCOL;            /* VIDEL palette register: RRGG00BB     */
#else
typedef UWORD HWCOL;            /* ST/STe 0RGB (STe bit order), TT 0RGB */
#endif

/* An address in two words (contrl[7..10]): as this machine has a long in
 * memory.  On the PC, a little-endian one, the low word comes first. */
#ifdef XGEM_PC
#define GET_PTR(w0, w1)   ((void *)(((ULONG)(UWORD)(w1) << 16) | (UWORD)(w0)))
#define PUT_PTR(p_, w_)   ((w_)[0] = (WORD)(ULONG)(p_), (w_)[1] = (WORD)((ULONG)(p_) >> 16))
#else
#define GET_PTR(w0, w1)   ((void *)(((ULONG)(UWORD)(w0) << 16) | (UWORD)(w1)))
#define PUT_PTR(p_, w_)   ((w_)[0] = (WORD)((ULONG)(p_) >> 16), (w_)[1] = (WORD)(ULONG)(p_))
#endif

#define MACH_ST      0
#define MACH_STE     1
#define MACH_TT      2
#define MACH_FALCON  3
#define MACH_PC      8

#ifdef XGEM_FALCON
/* VIDEL registers for one mode, read back after VsetMode() set it up */
typedef struct {
    UWORD hht, hbb, hbe, hdb, hde, hss;        /* FF8282..FF828C */
    UWORD vft, vbb, vbe, vdb, vde, vss;        /* FF82A2..FF82AC */
    UWORD wrap, vco, vctl, sp;                 /* FF8210 FF82C0 FF82C2 FF8266 */
    UBYTE sync, st;                            /* FF820A FF8260 */
    UWORD ok;
} VIDELREGS;
#endif

/* -------------------------------------------------------- surfaces */
typedef struct surface {
    UWORD *base;            /* framebuffer, 256-byte aligned (ST RAM)   */
    void  *alloc;           /* raw allocation to free                   */
    WORD   exists;
    WORD   w, h;            /* virtual size                              */
    WORD   dw, dh;          /* display (visible) size                    */
    WORD   planes, bpl;     /* bit planes (as GEM sees them), bytes per line */
    WORD   hwplanes;        /* planes in memory: = planes, except 640x200x2
                               which is 1 plane inside medium-res memory   */
    WORD   chunky;          /* 1: 16-bit packed pixels (Falcon true colour) */
    WORD   hwmode;          /* ST shifter mode / TT shift mode / VsetMode code */
    WORD   rez;             /* XREZ_*                                    */
    HWCOL  hwpal[XG_NPENS]; /* hardware palette, indexed by pixel value;
                               true colour: the pixel value of each pen   */
    WORD   rgb[XG_NPENS][3];/* VDI pens 0..n-1, components 0..1000       */
#ifdef XGEM_PC
    long   voff;            /* in the graphics card's memory: where, from its start; -1: not */
#endif
    char   name[16];
    volatile WORD pal_dirty;   /* VBL uploads hwpal when set           */
#ifdef XGEM_FALCON
    VIDELREGS vr;
#endif

    /* mouse cursor - touched by the VBL handler */
    volatile WORD hide;     /* v_hide_c depth, >0 = hidden               */
    MFORM  mform;
    volatile WORD mx, my;   /* cursor hot spot in surface coordinates    */
    WORD   vx, vy;          /* viewport origin when panning (STE)        */
    WORD   cur_on;          /* cursor currently painted                  */
    WORD   cur_x, cur_y, cur_wd, cur_h;   /* saved area (word aligned)   */
#ifdef XGEM_030
    UWORD  cur_save[16 * 16];             /* 8 planes x 2 words, or 16 pixels */
#else
    UWORD  cur_save[2 * 4 * 16];
#endif
} SURFACE;

/* number of VDI pens (not the hardware colours behind them) */
static inline WORD surf_npens(const SURFACE *s) { return s->planes >= 8 ? 256 : (WORD)(1 << s->planes); }
/* screen shapes the AES lays out by (instead of testing resolutions):
 *   hires  - 400 lines or more: 8x16 system font, art twice as tall
 *   narrow - 320/384 pixels wide: art half as wide
 *   tallpx - 640 wide, 200/240 lines: pixels twice as tall as wide   */
static inline int surf_hires(const SURFACE *s)  { return s->dh >= 400; }
static inline int surf_narrow(const SURFACE *s) { return s->dw < 512; }
static inline int surf_tallpx(const SURFACE *s) { return !surf_hires(s) && !surf_narrow(s); }

typedef struct {
    WORD has_blitter, is_ste, is_megaste, mono, boot_rez;
    ULONG phystop;
    WORD mach;              /* MACH_*                                   */
    WORD monitor;           /* Falcon mon_type(): 0 mono 1 RGB 2 VGA 3 TV */
    WORD boot_vmode;        /* Falcon: VsetMode(-1) at start-up         */
} HWINFO;

/* workspace modes (vdi_scr.c) */
WORD scr_mode_count(void);
WORD scr_mode_get(WORD i, WORD *w, WORD *h, WORD *planes, char *name);   /* -> rez */
int  scr_rez_geom(WORD rez, WORD *w, WORD *h, WORD *planes);
WORD scr_rez_parse(const char *s);       /* XGEM.CNF: low/med/ttlow/640x480x256/... */
WORD scr_default_rez(void);              /* the boot workspace's mode */
UWORD surf_get_stcolor(const SURFACE *s, WORD idx);   /* as an ST palette word */
void surf_get_rgb8(const SURFACE *s, WORD idx, UBYTE *rgb);
void surf_set_rgb8(SURFACE *s, WORD idx, WORD r, WORD g, WORD b);
#ifdef XGEM_FALCON
int  falcon_capture(SURFACE *s);         /* server, user mode */
#endif

#ifdef XGEM_PC
/* pc.c, pcfont.c */
extern WORD pc_w, pc_h;
extern volatile WORD pc_dirty;
extern WORD g_nbands, g_band_line[], g_band_ws[];
int  pc_probe(void);
void pc_present(void);
long pc_install(void), pc_uninstall(void);
void pc_font_init(void);
void pc_rsc_swap(char *base);
/* gem4x86's X_SCREEN: the display, its modes and the card's engine.  A place to
 * draw is an offset in the card's memory and bytes a line.  The drawing calls
 * give 0, having drawn nothing, when they can't. */
typedef struct {
    long size;
    UBYTE *base;
    long width, height, pitch, bpp;
    ULONG memory;
    long (*fill)(ULONG at, ULONG pitch, long x, long y, long w, long h, ULONG colour, long xor_it);
    long (*copy)(ULONG from, ULONG frompitch, long sx, long sy, ULONG to, ULONG topitch, long dx, long dy,
                 long w, long h, long wait);
    long (*mono)(ULONG at, ULONG pitch, long x, long y, long w, long h, const ULONG *bits, long words,
                 ULONG fg, ULONG bg, long how);
    long (*mode)(long n, long *w, long *h);
    long (*set)(long w, long h);
    const volatile long *lent;      /* not 0: a program has all of the screen */
} PCSCREEN;
extern volatile WORD pc_repaint;
void vdi_move_owner(WORD pid, WORD ws);   /* a program's workstations go to another workspace */
extern volatile WORD g_alt_drag;       /* a screen + 1 is dragged with them and the left button */
extern volatile WORD g_alt_ctrl;       /* Ctrl and Alt are down */
extern volatile WORD pc_lent;           /* *pc_scr.lent, which only supervisor mode may read */
long pc_lend(WORD op, long arg);
void pc_old_mouse(const char *pkt);
extern PCSCREEN pc_scr;
/* the pixels under workspace w_'s pointer are kept at the end of the card's memory */
#define PC_SAVE      (pc_scr.memory - 4096)
#define PC_SAVEPITCH 256
UWORD *pc_vram(long bytes, long *voff);
WORD pc_mode_count(void);
int  pc_mode(WORD i, WORD *w, WORD *h);         /* 0: the mode at the start; 1..: the card's */
void pc_follow(void);                           /* the server: the mode of the workspace on show */
void scr_vbl(void);
void scr_mouse_packet(const char *pkt);
void vdi_dispatch(VDIPB *pb);
#endif

extern SURFACE g_surf[XG_MAXWS];
extern HWINFO  g_hw;
extern volatile WORD g_front;        /* displayed workspace               */
extern volatile WORD g_front_req;    /* switch requested (-1 = none)      */

/* Draggable screens (STe, XGEM_DRAG), Amiga style: every workspace has a
 * screen starting on display line g_top[ws] (0 = the whole display), in
 * front-to-back order g_depth; g_front is the active one (keyboard,
 * menus), which need not be the frontmost.  Each line shows the
 * frontmost screen starting at or above it.  g_split is the number of
 * splits on the display (0 = one screen); the hardware VBL and Timer B
 * switch the shifter mode, palette and video counter at each one.
 * g_ptr_ws is the workspace under the pointer; while g_drag is ws+1,
 * vertical mouse movement drags that screen.                           */
extern volatile WORD g_split, g_ptr_ws, g_drag;
extern volatile WORD g_top[XG_MAXWS];
extern volatile WORD g_front_raise, g_lower_req;
extern WORD g_depth[XG_MAXWS], g_ndepth;   /* the stack, front to back */
int  scr_ws_visible(WORD ws);
int  scr_drag_possible(void);
void scr_drag_install(void);      /* supervisor */
void scr_drag_remove(void);       /* supervisor */
extern volatile WORD g_blit_on;      /* user switch, only if has_blitter  */
extern volatile ULONG g_hz200;       /* copy of _hz_200 kept by the VBL   */
extern volatile WORD g_mb;           /* mouse buttons (GEM bit order)     */
extern volatile WORD g_mouse_moved;

/* button transitions captured at interrupt time, drained by the AES */
typedef struct { WORD state, x, y, ws; ULONG t; } BTNEV;   /* ws: front when it happened */
#define BTNQ 32
extern volatile BTNEV g_btnq[BTNQ];
extern volatile UWORD g_btnq_head;

/* vex_ vectors (shared by all workstations, as on Atari) */
extern void (* volatile g_vex_timv)(void);
extern void (* volatile g_vex_butv)(void);
extern void (* volatile g_vex_motv)(void);
extern void (* volatile g_vex_curv)(void);
void asm_call_vector(void (*fn)(void), WORD d0, WORD d1);

/* VDI pen <-> hardware register index */
extern const UBYTE vdi2hw16[16], vdi2hw4[4];
WORD pen_to_pixel(const SURFACE *s, WORD pen);
WORD pixel_to_pen(const SURFACE *s, WORD pix);

/* --------------------------------------------------------- fonts */
extern FONTHDR *g_fonts[MAX_FONTS];
extern WORD     g_nfonts;            /* 0..2 are the ROM system fonts     */
extern WORD     g_nsysfonts;

/* --------------------------------------------------------- workstations */
typedef struct vwk {
    WORD     used, handle, ws;
    WORD     owner;                         /* pid that opened it, 0 = AES */
    SURFACE *s;
    WORD     clip_on, cx1, cy1, cx2, cy2;   /* inclusive clip rectangle */
    WORD     wrmode;
    WORD     l_color, l_type, l_width, l_beg, l_end;
    UWORD    l_udsty;
    WORD     m_color, m_type, m_height;
    WORD     f_color, f_interior, f_style, f_perim;
    WORD     f_udplanes;
    UWORD    f_udpat[16 * 4];
    WORD     t_color, t_effects, t_halign, t_valign, t_rot;
    WORD     t_fontid, t_cellh;
    FONTHDR *t_font;
    WORD     gdos_loaded;
    void   (*vex_butv)(void), (*vex_motv)(void), (*vex_curv)(void), (*vex_timv)(void);
} VWK;

extern VWK *g_vwk;
extern WORD g_nvwk;
VWK *vwk_get(WORD handle);
WORD vdi_reap_owner(WORD pid);      /* free every handle pid opened      */
WORD vdi_reap_dead(void);           /* free handles of exited processes   */
WORD vdi_handles_used(void);

/* --------------------------------------------------------- blitter jobs */
typedef struct {
    UWORD        ht[16];
    WORD         sxinc, syinc;
    const UWORD *src;
    UWORD        em1, em2, em3;
    WORD         dxinc, dyinc;
    UWORD       *dst;
    UWORD        xcount, ycount;
    UBYTE        hop, op, line, skew;   /* skew: bit7 FXSR, bit6 NFSR */
} BJOB;

#define HOP_ONES  0
#define HOP_HT    1
#define HOP_SRC   2
#define HOP_SRCHT 3
#define SK_FXSR   0x80
#define SK_NFSR   0x40

void blt_run(const BJOB *j);
void blt_sw(const BJOB *j);
void blt_hw(const BJOB *j);
int  blt_hw_ok(const void *a, const void *b);

/* A plane-addressable bitmap: the screen or an MFDB in device format. */
typedef struct {
    UWORD *base;
    WORD   w, h, planes;
    WORD   bpl;           /* bytes per line (all planes)             */
    WORD   interleave;    /* 1 = ST interleaved, 0 = one plane after another */
    WORD   stride;        /* interleaved: words per 16 pixels (>= planes)   */
    long   plane_off;     /* standard format: bytes between planes   */
    WORD   chunky;        /* 16-bit packed pixels (planes = 16)       */
    UWORD  pen0;          /* chunky: pixel value of pen 0 (background) */
#ifdef XGEM_PC
    long   voff;          /* as in SURFACE */
#endif
} BITMAP;

void bm_from_surface(BITMAP *b, const SURFACE *s);
int  bm_from_mfdb(BITMAP *b, const MFDB *m, const SURFACE *screen);

/* raster primitives (vdi_rast.c) */
void rast_fill(BITMAP *b, WORD x1, WORD y1, WORD x2, WORD y2,
               WORD pixel, const UWORD *pat, WORD patplanes, WORD mode);
void rast_copy(BITMAP *src, BITMAP *dst, WORD sx, WORD sy, WORD dx, WORD dy,
               WORD w, WORD h, WORD op);
void rast_expand(BITMAP *src, BITMAP *dst, WORD sx, WORD sy, WORD dx, WORD dy,
                 WORD w, WORD h, WORD mode, WORD fgpix, WORD bgpix);
void rast_hline(BITMAP *b, WORD x1, WORD x2, WORD y, WORD pixel, UWORD pat, WORD mode);
void rast_pixel(BITMAP *b, WORD x, WORD y, WORD pixel, WORD mode);
WORD rast_getpixel(BITMAP *b, WORD x, WORD y);
void rast_transform(const MFDB *src, MFDB *dst);

/* primitives (vdi_prim.c) */
void prim_polyline(VWK *v, WORD n, const WORD *pts, WORD color, UWORD style, WORD width);
void prim_fillpoly(VWK *v, WORD n, const WORD *pts, int outline);
void prim_rect(VWK *v, WORD x1, WORD y1, WORD x2, WORD y2, int outline);
void prim_gdp(VWK *v, WORD sub, WORD *intin, WORD *ptsin, WORD nptsin, WORD nintin);
void prim_markers(VWK *v, WORD n, const WORD *pts);
void prim_polyline_attr(VWK *v, WORD n, const WORD *pts);
const UWORD *fill_pattern(VWK *v, WORD *planes, WORD *solid);

/* text (vdi_text.c) */
void   font_init_rom(void *lineA_fonts);
WORD   font_register(FONTHDR *f);
FONTHDR *font_for(WORD id, WORD cellh, int by_point);
void   text_draw(VWK *v, WORD x, WORD y, const WORD *chars, WORD n, WORD justify_w, WORD wordsp, WORD charsp);
void   text_extent(VWK *v, const WORD *chars, WORD n, WORD *w, WORD *h);
WORD   text_width(FONTHDR *f, WORD c);

/* screens, palette, cursor (vdi_scr.c) */
int  surf_create(WORD ws, WORD rez, WORD w, WORD h);
void surf_destroy(WORD ws);
void surf_set_pen(SURFACE *s, WORD pen, WORD r, WORD g, WORD b);
void surf_reset_pens(SURFACE *s, WORD first, WORD n);
void surf_set_hwcolor(SURFACE *s, WORD idx, UWORD hw);
/* cursor_hide/cursor_show: VDI (supervisor) context only */
void cursor_hide(SURFACE *s);
void cursor_show(SURFACE *s, int reset);
void scr_vbl(void);           /* called from the VBL queue */
void scr_mouse_packet(const char *pkt);
void scr_init_hw(void);
WORD scr_hw_rez_ok(WORD rez);

/* clipping helper used by every primitive */
static inline void vwk_clip(const VWK *v, WORD *x1, WORD *y1, WORD *x2, WORD *y2)
{
    if (v->clip_on) {
        *x1 = v->cx1; *y1 = v->cy1; *x2 = v->cx2; *y2 = v->cy2;
    } else {
        *x1 = 0; *y1 = 0; *x2 = v->s->w - 1; *y2 = v->s->h - 1;
    }
}

/* entry from trap #2 */
void vdi_dispatch(VDIPB *pb);
int  vdi_init(WORD nvwk);           /* nvwk: workstation table size      */
WORD vdi_open_phys(WORD ws);          /* AES: physical workstation for ws */
WORD vdi_open_virtual(WORD ws);       /* AES: private workstation on ws   */
void vdi_close_handle(WORD handle);
void vdi_close_ws_handles(WORD ws);
extern WORD (*vdi_caller_ws)(void);   /* AES hook: workspace of caller    */

#endif
