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
 * vdi_scr.c - workspaces (screens), palettes, video switching, mouse cursor.
 *
 * Each workspace owns a framebuffer in ST RAM with its own resolution,
 * bit depth and palette.  Exactly one is shown at a time; the VBL handler
 * performs the switch (video base, shifter mode, palette) at the start of
 * a frame, so changing workspace is instant and glitch free.  Programs on
 * hidden workspaces keep drawing into their own framebuffer, so nothing
 * needs redrawing when it comes back to the front.
 *
 * On an STE a workspace may be larger than the display (e.g. 640x400 in
 * medium resolution); the VBL pans the hardware viewport (line offset +
 * fine scroll registers) to follow the mouse.
 */
#include "vdi.h"

SURFACE g_surf[XG_MAXWS];
HWINFO  g_hw;
volatile WORD  g_front = 0, g_front_req = -1;
volatile WORD  g_split = 0, g_ptr_ws = 0, g_drag = 0;
#ifdef XGEM_PC
volatile WORD  g_alt_ctrl;
volatile WORD  g_alt_drag;              /* a screen is dragged with Ctrl+Alt and the left button */
#endif
volatile WORD  g_top[XG_MAXWS];       /* display line each screen starts on */
volatile WORD  g_front_raise = 1;      /* g_front_req also raises it to the front */
volatile WORD  g_lower_req = -1;       /* send this screen to the back */
static WORD single_ws = -1;            /* screen the hardware shows, when one */
WORD  g_depth[XG_MAXWS], g_ndepth;     /* screens front to back */
#ifdef XGEM_PC
#define DISP_LINES pc_h
#else
#define DISP_LINES 200
#endif
#define MAXBANDS (XG_MAXWS + 1)
WORD  g_nbands = 1;                    /* bands of the current frame: */
WORD  g_band_line[MAXBANDS + 1];       /*   first display line        */
WORD  g_band_ws[MAXBANDS];             /*   workspace (-1 = blank)    */
static WORD cur_ws = -1;
#ifdef XGEM_TIMERB
/* The band list the hardware VBL hook and the Timer B handler (traps.S)
 * walk.  Layout fixed: the assembler uses the offsets. */
typedef struct {
    ULONG target;       /*  0 counter value where the band above ends    */
    ULONG cnt;          /*  4 address: lo << 16 | hi << 8 | mid          */
    UBYTE mode;         /*  8 shifter mode                               */
    UBYTE lw;           /*  9 line offset (words)                        */
    UBYTE hs;           /* 10 horizontal scroll                          */
    UBYTE count;        /* 11 Timer B lines to arm for this band         */
    UWORD pal[16];      /* 12                                             */
} TBAND;                /* 44 bytes */
#define TB_LEAD 12      /* lines early: must match traps.S */
static TBAND bd_buf[2][MAXBANDS];
TBAND * volatile g_bd_next;            /* published by scr_vbl          */
volatile UWORD g_bd_nnext;
TBAND *g_bd_ptr;                       /* walked by the interrupts      */
UWORD g_bd_left;
volatile UBYTE g_tb_armed;             /* the hardware VBL starts Timer B */
static void *old_tb_vec;
static WORD tb_on, bands_shown;
extern void xgem_timerb(void), xgem_vblhw(void);
extern void *old_vblvec;
#endif
volatile ULONG g_hz200;
volatile WORD  g_mb, g_mouse_moved;
volatile BTNEV g_btnq[BTNQ];
volatile UWORD g_btnq_head;
void (* volatile g_vex_timv)(void);
void (* volatile g_vex_butv)(void);
void (* volatile g_vex_motv)(void);
void (* volatile g_vex_curv)(void);

const UBYTE vdi2hw16[16] = { 0,15,1,2,4,6,3,5,7,8,9,10,12,14,11,13 };
const UBYTE vdi2hw4[4]   = { 0,3,1,2 };

static const UWORD defpal16[16] = {
    0x777,0x700,0x070,0x770,0x007,0x707,0x077,0x555,
    0x333,0x733,0x373,0x773,0x337,0x737,0x377,0x000
};
static const UWORD defpal4[4] = { 0x777, 0x700, 0x070, 0x000 };

static const MFORM arrow_form = {
    0, 0, 1, 0, 1,
    { 0xC000,0xE000,0xF000,0xF800,0xFC00,0xFE00,0xFF00,0xFF80,
      0xFFC0,0xFE00,0xEF00,0xCF00,0x0780,0x0780,0x03C0,0x0000 },
    { 0x0000,0x4000,0x6000,0x7000,0x7800,0x7C00,0x7E00,0x7F00,
      0x7C00,0x6C00,0x4600,0x0600,0x0300,0x0300,0x0000,0x0000 }
};

/* VDI pens <-> pixel values.  256 colours as Atari's VDI: pens 0-15 as
 * with 16 colours except that black (pen 1) is pixel 255, and pen 255 is
 * pixel 15.  True colour: the pen's colour is the pixel. */
WORD pen_to_pixel(const SURFACE *s, WORD pen)
{
    if (s->chunky) return (WORD)s->hwpal[pen & (XG_NPENS - 1)];
    switch (s->planes) {
    case 8: {
        WORD p = pen & 255;
        if (p < 16) { WORD r = vdi2hw16[p]; return r == 15 ? 255 : r; }
        return p == 255 ? 15 : p;
    }
    case 4: return vdi2hw16[pen & 15];
    case 2: return vdi2hw4[pen & 3];
    default: return pen ? 1 : 0;
    }
}

WORD pixel_to_pen(const SURFACE *s, WORD pix)
{
    WORD i;
    if (s->chunky) {
        for (i = 0; i < XG_NPENS; i++) if ((WORD)s->hwpal[i] == pix) return i;
        return 0;
    }
    if (s->planes == 8) {
        pix &= 255;
        if (pix == 255) return 1;
        if (pix == 15) return 255;
        if (pix < 16) { for (i = 0; i < 16; i++) if (vdi2hw16[i] == pix) return i; }
        return pix;
    }
    if (s->planes == 4) { for (i = 0; i < 16; i++) if (vdi2hw16[i] == pix) return i; }
    else if (s->planes == 2) { for (i = 0; i < 4; i++) if (vdi2hw4[i] == pix) return i; }
    return pix;
}

/* ------------------------------------------------------------ palette */
static WORD clamp1000(WORD v) { return v < 0 ? 0 : v > 1000 ? 1000 : v; }
static WORD q1000(WORD v, WORD max) { return (WORD)((clamp1000(v) * (long)max + 500) / 1000); }

/* an ST/STe palette word (0RGB, STe: bit 3 of each gun is the low bit) */
static void st_to_rgb(UWORD hw, int ste, WORD *rgb)
{
    WORD i;
    for (i = 0; i < 3; i++) {
        UWORD nib = (hw >> (8 - 4 * i)) & 15;
        rgb[i] = ste ? (WORD)(((((nib & 7) << 1) | (nib >> 3)) * 1000L) / 15)
                     : (WORD)(((nib & 7) * 1000L) / 7);
    }
}
static UWORD rgb_to_st(const WORD *rgb, int ste)
{
    WORD i; UWORD w = 0;
    for (i = 0; i < 3; i++) {
        UWORD nib;
        if (ste) { WORD v = q1000(rgb[i], 15); nib = (UWORD)((v >> 1) | ((v & 1) << 3)); }
        else nib = (UWORD)q1000(rgb[i], 7);
        w = (UWORD)((w << 4) | nib);
    }
    return w;
}

#ifdef XGEM_030
/* the machine's own colour formats */
static HWCOL rgb_to_hwcol(const WORD *c)
{
#ifdef XGEM_TC
    return ((ULONG)q1000(c[0], 63) << 26) | ((ULONG)q1000(c[1], 63) << 18) | ((ULONG)q1000(c[2], 63) << 2);
#else
    return (UWORD)((q1000(c[0], 15) << 8) | (q1000(c[1], 15) << 4) | q1000(c[2], 15));
#endif
}
static void hwcol_to_rgb(HWCOL h, WORD *c)
{
#ifdef XGEM_TC
    c[0] = (WORD)(((h >> 26) & 63) * 1000L / 63);
    c[1] = (WORD)(((h >> 18) & 63) * 1000L / 63);
    c[2] = (WORD)(((h >> 2) & 63) * 1000L / 63);
#else
    c[0] = (WORD)(((h >> 8) & 15) * 1000L / 15);
    c[1] = (WORD)(((h >> 4) & 15) * 1000L / 15);
    c[2] = (WORD)((h & 15) * 1000L / 15);
#endif
}
#ifdef XGEM_TC
static UWORD rgb_to_tc(const WORD *c)        /* Falcon true colour: RRRRRGGGGGGBBBBB */
{
    return (UWORD)((q1000(c[0], 31) << 11) | (q1000(c[1], 63) << 5) | q1000(c[2], 31));
}
#endif

/* set hardware colour register idx (= pixel value) from 0..1000 components */
static void set_idx_rgb(SURFACE *s, WORD idx, const WORD *c)
{
    WORD pen, i;
    if (s->chunky) {                      /* no registers: idx is the pen */
        if (idx < 0 || idx >= XG_NPENS) return;
#ifdef XGEM_TC
        s->hwpal[idx] = rgb_to_tc(c);
#endif
        for (i = 0; i < 3; i++) s->rgb[idx][i] = clamp1000(c[i]);
        if (idx == 0) s->pal_dirty = 1;   /* the border follows pen 0 */
        return;
    }
    if (idx < 0 || idx >= surf_npens(s)) return;
    s->hwpal[idx] = rgb_to_hwcol(c);
    pen = pixel_to_pen(s, idx);
    if (pen >= 0 && pen < XG_NPENS) for (i = 0; i < 3; i++) s->rgb[pen][i] = clamp1000(c[i]);
    s->pal_dirty = 1;
}

/* from an ST palette word, as Setcolor/Setpalette give it (STe format) */
void surf_set_hwcolor(SURFACE *s, WORD idx, UWORD hw)
{
    WORD c[3];
    st_to_rgb(hw, 1, c);
    set_idx_rgb(s, idx, c);
}

UWORD surf_get_stcolor(const SURFACE *s, WORD idx)
{
    WORD pen = s->chunky ? idx : pixel_to_pen(s, idx);
    if (pen < 0 || pen >= XG_NPENS) return 0;
    return rgb_to_st(s->rgb[pen], 1);
}

void surf_set_rgb8(SURFACE *s, WORD idx, WORD r, WORD g, WORD b)
{
    WORD c[3];
    c[0] = (WORD)(r * 1000L / 255); c[1] = (WORD)(g * 1000L / 255); c[2] = (WORD)(b * 1000L / 255);
    set_idx_rgb(s, idx, c);
}

void surf_get_rgb8(const SURFACE *s, WORD idx, UBYTE *rgb)
{
    WORD pen = s->chunky ? idx : pixel_to_pen(s, idx), i;
    if (pen < 0 || pen >= XG_NPENS) { rgb[0] = rgb[1] = rgb[2] = 0; return; }
    for (i = 0; i < 3; i++) rgb[i] = (UBYTE)((s->rgb[pen][i] * 255L + 500) / 1000);
}

/* the default colours of pen p: the 16 TOS colours, then for 256 a 6x6x6
 * cube and a grey ramp */
static void default_pen_rgb(const SURFACE *s, WORD pen, WORD *c)
{
    WORD i;
    if (s->planes == 1) { c[0] = c[1] = c[2] = pen ? 0 : 1000; return; }
    if (s->planes == 2 && pen < 4) { st_to_rgb(defpal4[vdi2hw4[pen]], 0, c); return; }
#ifdef XGEM_PC
    if (pen >= 9 && pen < 16) {                 /* as TOS 4 and 5 have them: a middle grey, and the colours, darker */
        static const UBYTE dark[7] = { 7, 1, 2, 4, 6, 3, 5 };          /* bits: red, green, blue */
        for (i = 0; i < 3; i++) c[i] = pen == 9 ? 516 : (dark[pen - 9] >> i) & 1 ? 667 : 0;
        return;
    }
#endif
    if (pen < 16) { st_to_rgb(defpal16[vdi2hw16[pen]], 0, c); return; }
    if (pen < 232) {
        WORD k = pen - 16;
        c[0] = (WORD)((k / 36) * 200); c[1] = (WORD)(((k / 6) % 6) * 200); c[2] = (WORD)((k % 6) * 200);
        return;
    }
    i = (WORD)((pen - 232) * 1000L / 23);
    c[0] = c[1] = c[2] = i;
}

void surf_reset_pens(SURFACE *s, WORD first, WORD n)
{
    WORD pen, c[3];
    for (pen = first; pen < first + n && pen < surf_npens(s); pen++) {
        default_pen_rgb(s, pen, c);
        set_idx_rgb(s, s->chunky ? pen : pen_to_pixel(s, pen), c);
    }
}

void surf_set_pen(SURFACE *s, WORD pen, WORD r, WORD g, WORD b)
{
    WORD c[3];
    if (pen < 0 || pen >= surf_npens(s)) return;
    c[0] = r; c[1] = g; c[2] = b;
    set_idx_rgb(s, s->chunky ? pen : pen_to_pixel(s, pen), c);
}

#else  /* ST / STe */

static UWORD rgb_to_hw(WORD r, WORD g, WORD b)
{
    WORD c[3];
    c[0] = r; c[1] = g; c[2] = b;
    return rgb_to_st(c, g_hw.is_ste);
}

void surf_set_hwcolor(SURFACE *s, WORD idx, UWORD hw)
{
    WORD pen, c[3];
    if (idx < 0 || idx >= 16) return;
    s->hwpal[idx] = hw & 0x0FFF;
    pen = pixel_to_pen(s, idx);
    if (pen < 16) {
        st_to_rgb(hw, g_hw.is_ste, c);
        s->rgb[pen][0] = c[0]; s->rgb[pen][1] = c[1]; s->rgb[pen][2] = c[2];
    }
    s->pal_dirty = 1;
}

UWORD surf_get_stcolor(const SURFACE *s, WORD idx) { return (idx >= 0 && idx < 16) ? s->hwpal[idx] : 0; }

void surf_set_rgb8(SURFACE *s, WORD idx, WORD r, WORD g, WORD b)
{
    WORD c[3];
    c[0] = (WORD)(r * 1000L / 255); c[1] = (WORD)(g * 1000L / 255); c[2] = (WORD)(b * 1000L / 255);
    surf_set_hwcolor(s, idx, rgb_to_st(c, g_hw.is_ste));
}

void surf_get_rgb8(const SURFACE *s, WORD idx, UBYTE *rgb)
{
    WORD pen = pixel_to_pen(s, idx), i;
    if (pen < 0 || pen >= 16) { rgb[0] = rgb[1] = rgb[2] = 0; return; }
    for (i = 0; i < 3; i++) rgb[i] = (UBYTE)((s->rgb[pen][i] * 255L + 500) / 1000);
}

/* put VDI pens first..first+n-1 back to the TOS default colours */
void surf_reset_pens(SURFACE *s, WORD first, WORD n)
{
    WORD pen;
    for (pen = first; pen < first + n && pen < (1 << s->planes) && pen < 16; pen++) {
        WORD idx = pen_to_pixel(s, pen);
        UWORD hw = s->planes == 4 ? defpal16[idx] : s->planes == 2 ? defpal4[idx] : (idx ? 0x000 : 0x777);
        surf_set_hwcolor(s, idx, hw);
    }
}

void surf_set_pen(SURFACE *s, WORD pen, WORD r, WORD g, WORD b)
{
    WORD idx;
    if (pen < 0 || pen >= (1 << s->planes)) return;
    idx = pen_to_pixel(s, pen);
    s->hwpal[idx] = rgb_to_hw(r, g, b);
    s->rgb[pen][0] = r; s->rgb[pen][1] = g; s->rgb[pen][2] = b;
    s->pal_dirty = 1;
}
#endif

/* ------------------------------------------------------- video modes
 * Each build knows its machine's modes.  A mode is identified by its
 * XREZ_ code; the table gives its size, depth and hardware setting.   */
typedef struct { WORD rez, w, h, planes, hwplanes, hwmode; const char *name; } MODE;

#ifdef XGEM_TT
static const MODE tt_modes[] = {
    { XREZ_STLOW,  320, 200, 4, 4, 0, "ST Low 320x200, 16 colours" },
    { XREZ_STMED,  640, 200, 2, 2, 1, "ST Medium 640x200, 4 colours" },
    { XREZ_STDUO,  640, 200, 1, 2, 1, "ST Medium Mono 640x200, 2 colours" },
    { XREZ_STHIGH, 640, 400, 1, 1, 2, "ST High 640x400, 2 colours" },
    { XREZ_TTMED,  640, 480, 4, 4, 4, "TT Medium 640x480, 16 colours" },
    { XREZ_TTLOW,  320, 480, 8, 8, 7, "TT Low 320x480, 256 colours" },
    { XREZ_TTHIGH, 1280, 960, 1, 1, 6, "TT High 1280x960, 2 colours" },
};
#define NMODES ((WORD)(sizeof tt_modes / sizeof tt_modes[0]))
/* a TT mono monitor (TTM 194) shows only TT High; a colour one the rest */
static int mode_ok(const MODE *m) { return g_hw.mono ? m->rez == XREZ_TTHIGH : m->rez != XREZ_TTHIGH; }
static const MODE *mode_at(WORD i) { return (i >= 0 && i < NMODES) ? &tt_modes[i] : NULL; }
static const MODE *mode_of(WORD rez, MODE *tmp)
{
    WORD i;
    (void)tmp;
    for (i = 0; i < NMODES; i++) if (tt_modes[i].rez == rez) return &tt_modes[i];
    return NULL;
}
#elif defined(XGEM_FALCON)
/* VsetMode() bits */
#define FM_BPP     7
#define FM_COL80   0x08
#define FM_VGA     0x10
#define FM_PAL     0x20
#define FM_OVER    0x40
#define FM_STMODE  0x80
#define FM_VERT    0x100

/* the ST compatible mode for an ST rez on this monitor */
static WORD falcon_st_code(WORD rez)
{
    WORD vga = g_hw.monitor == 2, c = FM_STMODE;
    if (g_hw.monitor == 0) return FM_STMODE | FM_COL80;          /* SM124: ST high */
    switch (rez) {
    case XREZ_STLOW:  c |= 2; break;
    case XREZ_STHIGH: c |= FM_COL80; break;
    default:          c |= 1 | FM_COL80; break;                  /* med, duo */
    }
    if (vga) { c |= FM_VGA; if (rez != XREZ_STHIGH) c |= FM_VERT; }
    else {
        c |= g_hw.boot_vmode & FM_PAL;
        if (rez == XREZ_STHIGH) c |= FM_VERT;                     /* interlaced */
    }
    return c;
}

static void falcon_geom(WORD code, MODE *m)
{
    WORD vga = (code & FM_VGA) != 0;
    m->planes = (WORD)(1 << (code & FM_BPP));
    if (code & FM_STMODE) {
        WORD b = code & FM_BPP;
        m->w = b == 2 ? 320 : 640; m->h = b == 0 ? 400 : 200;
        m->planes = b == 2 ? 4 : b == 1 ? 2 : 1;
    } else {
        m->w = (code & FM_COL80) ? 640 : 320;
        if (vga) m->h = (code & FM_VERT) ? 240 : 480;
        else     m->h = (code & FM_VERT) ? 400 : 200;
        if ((code & FM_OVER) && !vga) { m->w = m->w * 6 / 5; m->h = m->h * 6 / 5; }
    }
    m->hwplanes = m->planes;
    m->hwmode = code;
}

static int falcon_code_ok(WORD code)
{
    WORD bpp = code & FM_BPP, vga = (code & FM_VGA) != 0;
    if (bpp > 4) return 0;
    if (g_hw.monitor == 0) return (code & (FM_STMODE | FM_BPP | FM_COL80)) == (FM_STMODE | FM_COL80);
    if (vga != (g_hw.monitor == 2)) return 0;
    if (code & FM_STMODE) return bpp <= 2;
    if (bpp == 0 && !(code & FM_COL80)) return 0;               /* 2 colours: 80 columns only */
    if (vga && bpp == 4 && (code & FM_COL80)) return 0;         /* VGA: no 640 wide true colour */
    if (vga && (code & FM_OVER)) return 0;
    return 1;
}

/* the list offered in menus: ST modes, then the Falcon modes for this
 * monitor, then (RGB/TV) the same ones with overscan */
#define FALCON_LMAX 64
static WORD falcon_list[FALCON_LMAX], falcon_n = -1;
static void falcon_build_list(void)
{
    static const WORD st[4] = { XREZ_STLOW, XREZ_STMED, XREZ_STDUO, XREZ_STHIGH };
    WORD i, col, bpp, vert, base, over;
    falcon_n = 0;
    if (g_hw.monitor == 0) { falcon_list[falcon_n++] = XREZ_STHIGH; return; }
    for (i = 0; i < 4; i++) falcon_list[falcon_n++] = st[i];
    base = g_hw.monitor == 2 ? FM_VGA : (g_hw.boot_vmode & FM_PAL);
    for (over = 0; over < 2; over++)
        for (vert = 0; vert < 2; vert++)
            for (col = 1; col >= 0; col--)
                for (bpp = 0; bpp <= 4; bpp++) {
                    WORD code = (WORD)(base | bpp | (col ? FM_COL80 : 0) | (vert ? FM_VERT : 0) | (over ? FM_OVER : 0));
                    if (falcon_code_ok(code) && falcon_n < FALCON_LMAX) falcon_list[falcon_n++] = (WORD)(XREZ_FALCON | code);
                }
}

static const MODE *mode_of(WORD rez, MODE *tmp)
{
    WORD code;
    if (XREZ_IS_FALCON(rez)) code = rez & 0x1FF;
    else if (rez >= XREZ_STLOW && rez <= XREZ_STDUO) code = falcon_st_code(rez);
    else return NULL;
    if (!falcon_code_ok(code)) return NULL;
    falcon_geom(code, tmp);
    tmp->rez = rez;
    if (rez == XREZ_STDUO) { tmp->planes = 1; tmp->hwplanes = 2; }
    tmp->name = NULL;
    return tmp;
}
static int mode_ok(const MODE *m) { (void)m; return 1; }
#elif defined(XGEM_PC)
#define NMODES (pc_mode_count())
static int mode_ok(const MODE *m) { (void)m; return 1; }
/* XREZ_PC + n: the card's n-th mode; XREZ_PC itself: the one at the start */
static const MODE *mode_of(WORD rez, MODE *tmp)
{
    if ((rez & ~0xFF) != XREZ_PC || !pc_mode(rez & 0xFF, &tmp->w, &tmp->h)) return NULL;
    tmp->rez = rez; tmp->planes = tmp->hwplanes = 16; tmp->hwmode = 0; tmp->name = NULL;
    return tmp;
}
static const MODE *mode_at(WORD i)              /* the list that is offered */
{
    static MODE m;
    return mode_of((WORD)(XREZ_PC + 1 + i), &m) ? &m : i == 0 ? mode_of(XREZ_PC, &m) : NULL;
}
#else
static const MODE st_modes[] = {
    { XREZ_STLOW,  320, 200, 4, 4, 0, "Low Res" },
    { XREZ_STMED,  640, 200, 2, 2, 1, "Medium Res" },
    { XREZ_STDUO,  640, 200, 1, 2, 1, "Medium Res Mono" },
    { XREZ_STHIGH, 640, 400, 1, 1, 2, "High Res" },
};
#define NMODES ((WORD)(sizeof st_modes / sizeof st_modes[0]))
static int mode_ok(const MODE *m) { return g_hw.mono ? m->rez == XREZ_STHIGH : m->rez != XREZ_STHIGH; }
static const MODE *mode_at(WORD i) { return (i >= 0 && i < NMODES) ? &st_modes[i] : NULL; }
static const MODE *mode_of(WORD rez, MODE *tmp)
{
    WORD i;
    (void)tmp;
    for (i = 0; i < NMODES; i++) if (st_modes[i].rez == rez) return &st_modes[i];
    return NULL;
}
#endif

static void colours_name(WORD planes, char *p)
{
    const char *t = planes == 16 ? "true colour" : planes == 8 ? "256 colours" : planes == 4 ? "16 colours"
                  : planes == 2 ? "4 colours" : "2 colours";
    kstrcpy(p, t);
}

WORD scr_mode_count(void)
{
#ifdef XGEM_FALCON
    if (falcon_n < 0) falcon_build_list();
    return falcon_n;
#else
    WORD i, n = 0;
    for (i = 0; i < NMODES; i++) if (mode_ok(mode_at(i))) n++;
    return n;
#endif
}

/* i-th usable mode -> rez, size, depth and a name like "640x480, 256 colours" */
WORD scr_mode_get(WORD i, WORD *w, WORD *h, WORD *planes, char *name)
{
    MODE tmp;
    const MODE *m = NULL;
#ifdef XGEM_FALCON
    if (falcon_n < 0) falcon_build_list();
    if (i < 0 || i >= falcon_n) return -1;
    m = mode_of(falcon_list[i], &tmp);
#else
    WORD k;
    (void)tmp;
    for (k = 0; k < NMODES; k++) {
        if (!mode_ok(mode_at(k))) continue;
        if (i-- == 0) { m = mode_at(k); break; }
    }
#endif
    if (!m) return -1;
    if (w) *w = m->w;
    if (h) *h = m->h;
    if (planes) *planes = m->planes;
    if (name) {
#ifdef XGEM_FALCON
        char *p = name;
        if (!XREZ_IS_FALCON(m->rez)) {
            static const char *stn[4] = { "ST Low", "ST Medium", "ST High", "ST Medium Mono" };
            kstrcpy(p, stn[m->rez & 3]); p += kstrlen(p);
            *p++ = ' ';
        }
        kitoa(m->w, p); p += kstrlen(p); *p++ = 'x';
        kitoa(m->h, p); p += kstrlen(p);
        if (XREZ_IS_FALCON(m->rez) && (m->rez & FM_OVER)) {      /* "768x480 overscan, 256 col." */
            static const char *sh[5] = { "2 col.", "4 col.", "16 col.", "256 col.", "true col." };
            kstrcpy(p, " overscan, ");
            kstrcat(p, sh[m->hwmode & FM_BPP]);
        } else {
            *p++ = ','; *p++ = ' ';
            colours_name(m->planes, p);
        }
#elif defined(XGEM_PC)
        char *p = name;
        kitoa(m->w, p); p += kstrlen(p); *p++ = 'x';
        kitoa(m->h, p); p += kstrlen(p); *p++ = ','; *p++ = ' ';
        colours_name(m->planes, p);
#else
        kstrcpy(name, m->name);
#endif
    }
    return m->rez;
}

int scr_rez_geom(WORD rez, WORD *w, WORD *h, WORD *planes)
{
    MODE tmp;
    const MODE *m = mode_of(rez, &tmp);
    if (!m) return 0;
    if (w) *w = m->w;
    if (h) *h = m->h;
    if (planes) *planes = m->planes;
    return 1;
}

WORD scr_hw_rez_ok(WORD rez)
{
    MODE tmp;
    const MODE *m = mode_of(rez, &tmp);
    return m && mode_ok(m);
}

/* "low", "med", "high", "medmono"/"duo", "ttlow", "ttmed", "tthigh",
 * "falcon:0x1B2", or WIDTHxHEIGHTxCOLOURS ("640x480x256", "320x240xtc") */
WORD scr_rez_parse(const char *s)
{
    WORD i, n, w = 0, h = 0, c = 0;
    if (!kstrnicmp(s, "low", 3)) return XREZ_STLOW;
    if (!kstrnicmp(s, "medmono", 7) || !kstrnicmp(s, "duo", 3)) return XREZ_STDUO;
    if (!kstrnicmp(s, "med", 3)) return XREZ_STMED;
    if (!kstrnicmp(s, "high", 4)) return XREZ_STHIGH;
    if (!kstrnicmp(s, "ttlow", 5)) return XREZ_TTLOW;
    if (!kstrnicmp(s, "ttmed", 5)) return XREZ_TTMED;
    if (!kstrnicmp(s, "tthigh", 6)) return XREZ_TTHIGH;
    if (!kstrnicmp(s, "falcon:", 7)) {
        long v = 0;
        const char *p = s + 7;
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            for (p += 2; *p; p++) {
                WORD d = (*p >= '0' && *p <= '9') ? *p - '0' : (*p >= 'a' && *p <= 'f') ? *p - 'a' + 10
                       : (*p >= 'A' && *p <= 'F') ? *p - 'A' + 10 : -1;
                if (d < 0) break;
                v = v * 16 + d;
            }
        } else v = katoi(p);
        return (WORD)(XREZ_FALCON | (v & 0x1FF));
    }
    /* WxHxC */
    w = (WORD)katoi(s);
    while (*s >= '0' && *s <= '9') s++;
    if (*s == 'x' || *s == 'X') { s++; h = (WORD)katoi(s); while (*s >= '0' && *s <= '9') s++; }
    if (*s == 'x' || *s == 'X') {
        s++;
        if (!kstrnicmp(s, "tc", 2) || !kstrnicmp(s, "true", 4) || !kstrnicmp(s, "65536", 5)) c = 16;
        else { long k = katoi(s); c = k >= 256 ? 8 : k >= 16 ? 4 : k >= 4 ? 2 : 1; }
    }
    if (w <= 0 || h <= 0) return -1;
    n = scr_mode_count();
    for (i = 0; i < n; i++) {
        WORD mw, mh, mp, r = scr_mode_get(i, &mw, &mh, &mp, NULL);
        if (mw == w && mh == h && (!c || mp == c)) return r;
    }
    return -1;
}

WORD scr_default_rez(void)
{
#ifdef XGEM_PC
    return XREZ_PC;
#elif defined(XGEM_TT)
    if (g_hw.mono) return XREZ_TTHIGH;
    switch (g_hw.boot_rez) {
    case 0: return XREZ_STLOW;
    case 1: return XREZ_STMED;
    case 2: return XREZ_STHIGH;
    case 7: return XREZ_TTLOW;
    default: return XREZ_TTMED;
    }
#elif defined(XGEM_FALCON)
    {
        WORD code = g_hw.boot_vmode & 0x1FF;
        if (code & FM_STMODE)                       /* booted in an ST mode */
            return (code & FM_BPP) == 2 ? XREZ_STLOW : (code & FM_BPP) == 1 ? XREZ_STMED : XREZ_STHIGH;
        if (falcon_code_ok(code)) return (WORD)(XREZ_FALCON | code);
        return g_hw.monitor == 0 ? XREZ_STHIGH : (WORD)(XREZ_FALCON | (g_hw.monitor == 2 ? FM_VGA : 0) | FM_COL80 | 2);
    }
#else
    return g_hw.mono ? XREZ_STHIGH : (g_hw.boot_rez == 0 ? XREZ_STLOW : XREZ_STMED);
#endif
}

#ifdef XGEM_FALCON
/* VIDEL register settings for a surface's mode: let TOS work them out
 * (VsetMode knows every monitor's timings), read them back, then put the
 * displayed workspace's registers back.  Called in the server (user
 * mode) when a workspace is made; the screen flickers for a frame.     */
static SURFACE *cap_s;
static long videl_read(void)
{
    VIDELREGS *v = &cap_s->vr;
    v->hht = HW16(VDL_HHT);      v->hbb = HW16(VDL_HHT + 2);  v->hbe = HW16(VDL_HHT + 4);
    v->hdb = HW16(VDL_HHT + 6);  v->hde = HW16(VDL_HHT + 8);  v->hss = HW16(VDL_HHT + 10);
    v->vft = HW16(VDL_VFT);      v->vbb = HW16(VDL_VFT + 2);  v->vbe = HW16(VDL_VFT + 4);
    v->vdb = HW16(VDL_VFT + 6);  v->vde = HW16(VDL_VFT + 8);  v->vss = HW16(VDL_VFT + 10);
    v->wrap = HW16(VDL_WRAP);    v->vco = HW16(VDL_VCO);      v->vctl = HW16(VDL_VCTL);
    v->sp = HW16(VDL_SPSHIFT);   v->sync = HW8(VDL_SYNC);     v->st = HW8(VDL_STSHIFT);
    v->ok = 1;
    return 0;
}
static void videl_write(const VIDELREGS *v, WORD code);
static long videl_restore_front(void);
extern volatile char g_xb_bypass;

int falcon_capture(SURFACE *s)
{
#ifndef __mc68000__
    s->vr.ok = 1;                    /* host previews: no VIDEL to ask */
    return 1;
#endif
    cap_s = s;
    g_xb_bypass = 1;                 /* our own VsetMode: past the XBIOS hook */
    (void)VsetModeX(s->hwmode);
    Supexec(videl_read);
    g_xb_bypass = 0;
    Supexec(videl_restore_front);
    return s->vr.ok;
}
#endif

/* Must run in the XGEM server process: the framebuffer has to belong to
 * the server, not to whichever client asked for the workspace.          */
int surf_create(WORD ws, WORD rez, WORD w, WORD h)
{
    SURFACE *s;
    MODE tmp;
    const MODE *m;
    WORD dw, dh, planes, hwp, mode, i;
    long size;
    char *mem;

    if (ws < 0 || ws >= XG_MAXWS || g_surf[ws].exists) return 0;
    if (!scr_hw_rez_ok(rez)) return 0;
    m = mode_of(rez, &tmp);
    if (!m) return 0;
    dw = m->w; dh = m->h; planes = m->planes; hwp = m->hwplanes; mode = m->hwmode;
    if (w < dw) w = dw;
    if (h < dh) h = dh;
    /* only the STe pans a larger virtual screen (line offset + fine scroll) */
    if ((w > dw || h > dh) && (!g_hw.is_ste || planes > 4)) { w = dw; h = dh; }
    w = (w + 15) & ~15;
    if (w > 2048) w = 2048;
#ifndef XGEM_PC
    if (h > 1024) h = 1024;
#endif

    size = (long)w / 16 * hwp * 2 * h;
#ifdef XGEM_PC
    long voff;
    UWORD *vram = pc_vram(size, &voff);         /* in the card, where its engine can draw */
    mem = NULL;
    if (!vram)
#endif
    {
    mem = Mxalloc(size + 256, MX_STRAM | MX_GLOBAL);
    if ((long)mem <= 0) mem = Mxalloc(size + 256, MX_STRAM);
    if ((long)mem <= 0) return 0;
    }

    s = &g_surf[ws];
    kmemset(s, 0, sizeof *s);
    s->alloc = mem;
    /* the ST shifter needs a 256-byte aligned base; the STe takes any word */
    s->base = (UWORD *)(g_hw.is_ste ? (((long)mem + 1) & ~1L) : (((long)mem + 255) & ~255L));
#ifdef XGEM_PC
    s->voff = voff;
    if (vram) s->base = vram;
#endif
    s->w = w; s->h = h; s->dw = dw; s->dh = dh;
    s->planes = planes; s->hwplanes = hwp; s->hwmode = mode; s->bpl = (WORD)(w / 16 * hwp * 2);
    s->chunky = planes == 16;
    s->rez = rez;
    kmemset(s->base, 0, size);
#ifdef XGEM_030
    surf_reset_pens(s, 0, surf_npens(s));
    if (s->chunky) kmemset(s->base, 0xFF, size);        /* pen 0: white */
#else
    for (i = 0; i < 16; i++) s->hwpal[i] = 0;
    if (planes == 4) kmemcpy(s->hwpal, defpal16, sizeof defpal16);
    else if (planes == 2) kmemcpy(s->hwpal, defpal4, sizeof defpal4);
    else {
        /* mono: on 640x200x2 plane 1 stays clear, so only pixels 0 and 1
         * appear; 2/3 mirror them in case a program pokes plane 1 */
        s->hwpal[0] = 0x777; s->hwpal[1] = 0x000;
        s->hwpal[2] = 0x777; s->hwpal[3] = 0x000;
    }
    for (i = 0; i < (1 << planes) && i < 16; i++) surf_set_hwcolor(s, pen_to_pixel(s, i), s->hwpal[pen_to_pixel(s, i)]);
#endif
    (void)i;
    s->mform = arrow_form;
    s->hide = 1;
    s->mx = dw / 2; s->my = dh / 2;
    s->name[0] = 'W'; s->name[1] = 'S'; s->name[2] = (char)('1' + ws); s->name[3] = 0;
    s->pal_dirty = 1;
#ifdef XGEM_FALCON
    if (!falcon_capture(s)) { Mfree(mem); s->alloc = NULL; return 0; }
#endif
    s->exists = 1;
    return 1;
}

void surf_destroy(WORD ws)
{
    SURFACE *s = &g_surf[ws];
    if (!s->exists || ws == g_front) return;
    g_top[ws] = 0;                      /* the band list drops it next frame */
    s->exists = 0;
#ifdef XGEM_PC
    if (s->alloc)
#endif
    Mfree(s->alloc);
}

/* ------------------------------------------------------------- cursor
 * The cursor is NOT drawn with interrupts masked: at 8 MHz a 4-plane
 * draw takes long enough to overrun the keyboard ACIA, which loses an
 * IKBD byte and turns mouse movement into phantom key presses.  Instead
 * a TAS lock arbitrates between the VDI (v_hide_c/v_show_c) and the VBL;
 * the VBL simply skips a frame if the VDI holds it.                     */
static volatile char cur_lock;

static void cursor_undraw(SURFACE *s)
{
    WORD r, planes = s->planes, hwp = s->hwplanes;
    const UWORD *save = s->cur_save;
    UWORD *line;
    if (!s->cur_on) return;
#ifdef XGEM_PC
    if (s->voff >= 0) {
        if (pc_scr.copy(PC_SAVE, PC_SAVEPITCH, (s - g_surf) * 16L, 0, s->voff, s->bpl, s->cur_x, s->cur_y, s->cur_wd, s->cur_h, 1))
            s->cur_on = 0;
        return;
    }
#endif
    if (s->chunky) {                         /* 16-bit pixels: cur_wd pixels a row */
        line = (UWORD *)((char *)s->base + (long)s->cur_y * s->bpl) + s->cur_x;
        for (r = 0; r < s->cur_h; r++) {
            WORD i;
            for (i = 0; i < s->cur_wd; i++) line[i] = *save++;
            line = (UWORD *)((char *)line + s->bpl);
        }
        s->cur_on = 0;
        return;
    }
    line = (UWORD *)((char *)s->base + (long)s->cur_y * s->bpl) + (s->cur_x >> 4) * hwp;
    for (r = 0; r < s->cur_h; r++) {
        UWORD *p = line;
        WORD wi, k;
        for (wi = 0; wi < s->cur_wd; wi++, p += hwp)
            for (k = 0; k < planes; k++) p[k] = *save++;
        line = (UWORD *)((char *)line + s->bpl);
    }
    s->cur_on = 0;
}

static void cursor_draw(SURFACE *s)
{
    WORD left = s->mx - s->mform.mf_xhot, top = s->my - s->mform.mf_yhot;
    WORD r, k, r0 = 0, x0, shift = 0, sh, planes = s->planes, hwp = s->hwplanes, wd, h;
    UWORD *save = s->cur_save, *line;
    UWORD fgm[8], bgm[8];
#ifdef XGEM_PC
    /* as Atari's VDI: the form's first colour is the mask's, the second one the data's */
    WORD fg = pen_to_pixel(s, s->mform.mf_bg), bg = pen_to_pixel(s, s->mform.mf_fg);
#else
    WORD fg = pen_to_pixel(s, s->mform.mf_fg), bg = pen_to_pixel(s, s->mform.mf_bg);
#endif

    if (left < 0) { shift = -left; left = 0; }
    if (top < 0) { r0 = -top; top = 0; }
    h = kmin(16 - r0, s->h - top);
    if (s->chunky) {
        WORD n = kmin(16 - shift, s->w - left);
        s->cur_x = left; s->cur_y = top; s->cur_wd = n; s->cur_h = h;
        if (h <= 0 || n <= 0) return;
#ifdef XGEM_PC
        if (s->voff >= 0) {
            ULONG m[16], d[16];
            for (r = 0; r < h; r++) {
                d[r] = (ULONG)(UWORD)(s->mform.mf_data[r + r0] << shift) << 16;
                m[r] = (ULONG)(UWORD)(s->mform.mf_mask[r + r0] << shift) << 16 & ~d[r];
            }
            if (!pc_scr.copy(s->voff, s->bpl, left, top, PC_SAVE, PC_SAVEPITCH, (s - g_surf) * 16L, 0, n, h, 1)) return;
            s->cur_on = 1;
            pc_scr.mono(s->voff, s->bpl, left, top, n, h, m, 1, (UWORD)bg, 0, 1);
            pc_scr.mono(s->voff, s->bpl, left, top, n, h, d, 1, (UWORD)fg, 0, 1);
            return;
        }
#endif
        line = (UWORD *)((char *)s->base + (long)top * s->bpl) + left;
        for (r = 0; r < h; r++) {
            UWORD m = (UWORD)(s->mform.mf_mask[r + r0] << shift);
            UWORD d = (UWORD)(s->mform.mf_data[r + r0] << shift);
            WORD i;
            for (i = 0; i < n; i++) {
                UWORD bit = (UWORD)(0x8000 >> i);
                *save++ = line[i];
                if (d & bit) line[i] = (UWORD)fg;
                else if (m & bit) line[i] = (UWORD)bg;
            }
            line = (UWORD *)((char *)line + s->bpl);
        }
        s->cur_on = 1;
        return;
    }
    x0 = left & ~15;
    sh = left & 15;
    wd = (x0 + 16 < s->w) ? 2 : 1;
    s->cur_x = x0; s->cur_y = top; s->cur_wd = wd; s->cur_h = h;
    if (h <= 0) return;
    for (k = 0; k < planes && k < 8; k++) {
        fgm[k] = ((fg >> k) & 1) ? 0xFFFF : 0;
        bgm[k] = ((bg >> k) & 1) ? 0xFFFF : 0;
    }
    line = (UWORD *)((char *)s->base + (long)top * s->bpl) + (x0 >> 4) * hwp;
    for (r = 0; r < h; r++) {
        ULONG m = ((ULONG)(UWORD)(s->mform.mf_mask[r + r0] << shift) << 16) >> sh;
        ULONG d = ((ULONG)(UWORD)(s->mform.mf_data[r + r0] << shift) << 16) >> sh;
        UWORD *p = line;
        WORD wi;
        for (wi = 0; wi < wd; wi++) {
            UWORD mw = (UWORD)(wi ? m : m >> 16), dw = (UWORD)(wi ? d : d >> 16);
            for (k = 0; k < planes; k++) {
                UWORD v = p[k];
                *save++ = v;
                v = (v & ~mw) | (bgm[k] & mw);
                v = (v & ~dw) | (fgm[k] & dw);
                p[k] = v;
            }
            p += hwp;
        }
        line = (UWORD *)((char *)line + s->bpl);
    }
    s->cur_on = 1;
}

/* VDI side (supervisor, not an interrupt): the VBL never holds the lock
 * for long, so spinning here is safe. */
void cursor_hide(SURFACE *s)
{
    while (!tas_try(&cur_lock)) ;
    s->hide++;
    cursor_undraw(s);
    tas_release(&cur_lock);
}

void cursor_show(SURFACE *s, int reset)
{
    while (!tas_try(&cur_lock)) ;
    if (reset) s->hide = 0;
    else if (s->hide > 0) s->hide--;
    if (s->hide == 0 && s == &g_surf[g_ptr_ws] && !s->cur_on) cursor_draw(s);
    tas_release(&cur_lock);
}

/* ------------------------------------------------------- video output */
#ifdef XGEM_FALCON
static WORD videl_loaded = -1;       /* VsetMode code now in the VIDEL */

/* write a captured mode back, in the order TOS (EmuTOS) programs it:
 * timings, then line width and video control, then the depth - writing
 * the ST shift register resets the line width and control, so those are
 * written again after it. */
static void videl_write(const VIDELREGS *v, WORD code)
{
    if (!v->ok) return;
    HW8(VDL_SYNC) = v->sync;
    HW16(VDL_HHT) = v->hht;     HW16(VDL_HHT + 2) = v->hbb;  HW16(VDL_HHT + 4) = v->hbe;
    HW16(VDL_HHT + 6) = v->hdb; HW16(VDL_HHT + 8) = v->hde;  HW16(VDL_HHT + 10) = v->hss;
    HW16(VDL_VFT) = v->vft;     HW16(VDL_VFT + 2) = v->vbb;  HW16(VDL_VFT + 4) = v->vbe;
    HW16(VDL_VFT + 6) = v->vdb; HW16(VDL_VFT + 8) = v->vde;  HW16(VDL_VFT + 10) = v->vss;
    HW8(VDL_STSHIFT) = 0;
    HW16(VDL_OFFSET) = 0;
    HW16(VDL_WRAP) = v->wrap;
    HW16(VDL_VCTL) = v->vctl;
    HW16(VDL_VCO) = v->vco;
    HW16(VDL_SPSHIFT) = 0;
    if (v->sp) HW16(VDL_SPSHIFT) = v->sp;
    else if (v->st || (code & 0x80)) {           /* 2 colours mono, 4 colours, ST modes */
        HW8(VDL_STSHIFT) = v->st;
        HW16(VDL_WRAP) = v->wrap;
        HW16(VDL_VCTL) = v->vctl;
    }
    videl_loaded = code;
}

static long videl_restore_front(void)
{
    SURFACE *f = &g_surf[g_front];
    if (f->exists) { videl_write(&f->vr, f->hwmode); }
    return 0;
}
#endif

static void apply_video(SURFACE *s)
{
#ifdef XGEM_PC
    (void)s;
    pc_dirty = 1;
#else
    ULONG base = (ULONG)s->base;
    WORD hs = 0;
#ifdef XGEM_030
    (void)hs;
#ifdef XGEM_FALCON
    if (videl_loaded != s->hwmode) videl_write(&s->vr, s->hwmode);
    HW8(VID_BASEHI)  = (UBYTE)(base >> 16);
    HW8(VID_BASEMID) = (UBYTE)(base >> 8);
    HW8(VID_BASELO)  = (UBYTE)base;
#else
    HW8(VID_BASEHI)  = (UBYTE)(base >> 16);
    HW8(VID_BASEMID) = (UBYTE)(base >> 8);
    HW16(TT_SHIFTMD) = (UWORD)(s->hwmode << 8);         /* bank 0 */
#endif
#else
    if (s->w > s->dw || s->h > s->dh) {
        base += (long)s->vy * s->bpl + (long)(s->vx >> 4) * s->hwplanes * 2;
        hs = s->vx & 15;
    }
    HW8(VID_BASEHI)  = (UBYTE)(base >> 16);
    HW8(VID_BASEMID) = (UBYTE)(base >> 8);
    if (g_hw.is_ste) {
        WORD extra = (s->bpl - s->dw / 16 * s->hwplanes * 2) / 2;
        HW8(VID_BASELO) = (UBYTE)base;
        if (hs) extra -= s->hwplanes;         /* shifter prefetches one more */
        HW8(VID_LINEWID) = (UBYTE)extra;
        HW8(VID_HSCROLL) = (UBYTE)hs;
    }
    if (!g_hw.mono) HW8(VID_SHIFTMD) = (UBYTE)s->hwmode;
#endif
#endif
}

static void upload_palette(SURFACE *s)
{
#ifdef XGEM_PC
    s->pal_dirty = 0;               /* pixels are colours: no registers */
#else
    WORD i;
#ifdef XGEM_FALCON
    if (s->chunky) {
        /* true colour has no palette, but the border is still drawn from
         * colour register 0: give it pen 0's colour, not whatever the
         * workspace shown before left there (an Amiga theme's blue) */
        HWCOL c0 = rgb_to_hwcol(s->rgb[0]);
        HW32(FAL_PALETTE) = c0;
        HW16(VID_PALETTE) = rgb_to_st(s->rgb[0], 1);
    } else {
        WORD n = surf_npens(s);
        for (i = 0; i < n; i++) HW32(FAL_PALETTE + 4 * i) = s->hwpal[i];
        /* the ST modes (and 2/4 colours) read the ST palette registers */
        for (i = 0; i < 16 && i < n; i++) HW16(VID_PALETTE + 2 * i) = surf_get_stcolor(s, i);
    }
#elif defined(XGEM_TT)
    {
        WORD n = surf_npens(s);
        for (i = 0; i < n; i++) HW16(TT_PALETTE + 2 * i) = s->hwpal[i];
        if (s->planes == 1) {                /* the mono modes take their two */
            HW16(TT_PALETTE + 2 * 254) = s->hwpal[0];   /* colours from the */
            HW16(TT_PALETTE + 2 * 255) = s->hwpal[1];   /* end of the table */
        }
    }
#else
    for (i = 0; i < 16; i++) HW16(VID_PALETTE + 2 * i) = s->hwpal[i];
#endif
    s->pal_dirty = 0;
#endif
}

static int pan_follow(SURFACE *s)
{
    WORD nx = s->vx, ny = s->vy;
    if (s->w <= s->dw && s->h <= s->dh) return 0;
    if (s->mx < nx) nx = s->mx;
    if (s->mx >= nx + s->dw) nx = s->mx - s->dw + 1;
    if (s->my < ny) ny = s->my;
    if (s->my >= ny + s->dh) ny = s->my - s->dh + 1;
    if (nx == s->vx && ny == s->vy) return 0;
    s->vx = nx; s->vy = ny;
    return 1;
}

/* ----------------------------------------------- screens and bands
 * Every workspace has its own screen; g_top[ws] is the display line it
 * starts on (0 unless dragged down) and g_depth lists them front to back.
 * Line y shows the frontmost screen that starts at or above y, so the
 * display splits into bands, each one screen's rows from (y - top) on.
 * Lines above every screen are blank. */
static void depth_fix(void)
{
    WORD i, j, n = 0, seen[XG_MAXWS];
    for (i = 0; i < XG_MAXWS; i++) seen[i] = 0;
    for (i = 0; i < g_ndepth; i++) {
        WORD w = g_depth[i];
        if (w >= 0 && w < XG_MAXWS && g_surf[w].exists && !seen[w]) { seen[w] = 1; g_depth[n++] = w; }
    }
    for (i = 0; i < XG_MAXWS; i++) if (g_surf[i].exists && !seen[i]) g_depth[n++] = i;
    g_ndepth = n;
    (void)j;
}

/* Move ws to the front (dir < 0) or the back (dir > 0) of the stack.
 * While no screen is dragged down only one is seen, and the stack is
 * turned round instead (rotated), so it keeps the order the workspaces
 * were made in and the depth gadget steps through them like a ring.  Once
 * screens are dragged it is Amiga style: just that screen moves. */
static void depth_move(WORD ws, WORD dir)
{
    WORD i, j, k, t, n = g_ndepth, dragged = 0;
    for (i = 0; i < n && g_depth[i] != ws; i++) ;
    if (i == n) return;
    for (k = 0; k < n; k++) if (g_top[g_depth[k]] > 0) dragged = 1;
    if (dir < 0 && !dragged) {
        for (k = 0; k < i; k++) {                   /* rotate left by i */
            t = g_depth[0];
            for (j = 0; j < n - 1; j++) g_depth[j] = g_depth[j + 1];
            g_depth[n - 1] = t;
        }
    } else if (dir < 0) {
        for (j = i; j > 0; j--) g_depth[j] = g_depth[j - 1];
        g_depth[0] = ws;
    } else {
        for (j = i; j < n - 1; j++) g_depth[j] = g_depth[j + 1];
        g_depth[n - 1] = ws;
    }
}

static int band_shows(WORD ws)
{
    WORD i;
    for (i = 0; i < g_nbands; i++) if (g_band_ws[i] == ws) return 1;
    return 0;
}

static WORD screen_at(WORD y)
{
    WORD i;
    for (i = 0; i < g_ndepth; i++) if (g_top[g_depth[i]] <= y) return g_depth[i];
    return -1;
}

static void compute_bands(void)
{
    WORD b[XG_MAXWS + 1], nb = 0, i, j, n = 0;
    b[nb++] = 0;
    for (i = 0; i < g_ndepth; i++) {
        WORD t = g_top[g_depth[i]];
        if (t <= 0 || t >= DISP_LINES) continue;
        for (j = 0; j < nb && b[j] != t; j++) ;
        if (j == nb) b[nb++] = t;
    }
    for (i = 1; i < nb; i++)                       /* insertion sort */
        for (j = i; j > 0 && b[j - 1] > b[j]; j--) { WORD t = b[j]; b[j] = b[j - 1]; b[j - 1] = t; }
    for (i = 0; i < nb; i++) {
        WORD ws = screen_at(b[i]);
        if (n > 0 && g_band_ws[n - 1] == ws) continue;
        g_band_line[n] = b[i];
        g_band_ws[n] = ws;
        n++;
    }
    g_band_line[n] = DISP_LINES;
    g_nbands = n;
}

static WORD band_of(WORD y)
{
    WORD i, n = g_nbands;
    for (i = n - 1; i > 0; i--) if (y >= g_band_line[i]) break;
    return i;
}

/* the workspace shows on at least one line */
int scr_ws_visible(WORD ws)
{
    WORD i;
    if (ws == g_front) return 1;
    for (i = 0; i < g_nbands; i++) if (g_band_ws[i] == ws) return 1;
    return 0;
}

/* display line the pointer is on */
static WORD ptr_line(void)
{
    SURFACE *s = &g_surf[g_ptr_ws];
    return (WORD)(g_top[g_ptr_ws] + s->my - s->vy);
}

/* put the pointer on whatever screen shows display line y */
static void ptr_to_line(WORD y, WORD x_from_ws)
{
    SURFACE *o = &g_surf[x_from_ws];
    WORD ws, bi;
    SURFACE *s;
    if (y < 0) y = 0;
    if (y >= DISP_LINES) y = DISP_LINES - 1;
    bi = band_of(y);
    ws = g_band_ws[bi];
    if (ws < 0) {                                   /* blank: first line below it */
        if (bi + 1 >= g_nbands) return;
        y = g_band_line[bi + 1]; ws = g_band_ws[bi + 1];
    }
    if (ws < 0 || ws >= XG_MAXWS || !g_surf[ws].exists) return;
    s = &g_surf[ws];
    if (ws != x_from_ws)
        s->mx = (WORD)(s->vx + (long)(o->mx - o->vx) * s->dw / o->dw);
    s->my = (WORD)(s->vy + y - g_top[ws]);
    g_ptr_ws = ws;
    g_mouse_moved = 1;
}

#ifdef XGEM_PC
int scr_drag_possible(void) { return 1; }
void scr_drag_install(void) {}
void scr_drag_remove(void) {}
#elif defined(XGEM_DRAG)
int scr_drag_possible(void) { return g_hw.is_ste && !g_hw.mono; }

void scr_drag_install(void)
{
    if (!scr_drag_possible()) return;
    old_tb_vec = *(void **)VEC_TIMERB;
    HW8(MFP_TBCR) = 0;
    *(void **)VEC_TIMERB = (void *)xgem_timerb;
    old_vblvec = *(void **)VEC_VBL;
    *(void **)VEC_VBL = (void *)xgem_vblhw;
}

static void tb_stop(void)
{
    g_tb_armed = 0;
    HW8(MFP_TBCR) = 0;
    HW8(MFP_IPRA) = (UBYTE)~1;            /* drop a pending request */
    if (tb_on) { HW8(MFP_IERA) &= (UBYTE)~1; HW8(MFP_IMRA) &= (UBYTE)~1; tb_on = 0; }
}

void scr_drag_remove(void)
{
    if (!scr_drag_possible()) return;
    tb_stop();
    *(void **)VEC_TIMERB = old_tb_vec;
    /* someone may have chained in after us: only unhook if still first */
    if (*(void **)VEC_VBL == (void *)xgem_vblhw) *(void **)VEC_VBL = old_vblvec;
}

/* Build the band list for the next frame in the buffer the interrupts
 * are not using, then publish it; the hardware VBL picks it up. */
static void bands_publish(void)
{
    TBAND *list = (g_bd_next == bd_buf[0]) ? bd_buf[1] : bd_buf[0];
    ULONG start = 0, pstart = 0;
    WORD i, k, pbpl = 0, plw = 0;
    for (k = 0; k < g_nbands; k++) {
        TBAND *e = &list[k];
        WORD ws = g_band_ws[k], row, hs = 0, lw, n;
        SURFACE *s = &g_surf[ws >= 0 ? ws : g_front];
        row = ws >= 0 ? g_band_line[k] - g_top[ws] : 0;
        start = (ULONG)s->base + (long)(s->vy + row) * s->bpl + (long)(s->vx >> 4) * s->hwplanes * 2;
        if (s->w > s->dw) hs = s->vx & 15;
        lw = (s->bpl - s->dw / 16 * s->hwplanes * 2) / 2 - (hs ? s->hwplanes : 0);
        e->cnt = ((start & 0xFF) << 16) | ((start >> 8) & 0xFFFF);
        e->mode = (UBYTE)s->hwmode;
        e->lw = (UBYTE)lw;
        e->hs = (UBYTE)hs;
        for (i = 0; i < 16; i++) e->pal[i] = ws >= 0 ? s->hwpal[i] : 0;   /* blank: black */
        if (ws >= 0) s->pal_dirty = 0;
        if (k > 0) {
            n = g_band_line[k] - g_band_line[k - 1];
            e->target = pstart + (ULONG)n * (UWORD)pbpl - 2 * (ULONG)plw;
            n -= TB_LEAD;
            e->count = (UBYTE)(n < 1 ? 1 : n > 255 ? 255 : n);
        } else { e->target = 0; e->count = 0; }
        pstart = start; pbpl = s->bpl; plw = lw;
    }
    g_bd_nnext = (UWORD)g_nbands;
    g_bd_next = list;
}
#else
int scr_drag_possible(void) { return 0; }
void scr_drag_install(void) {}
void scr_drag_remove(void) {}
#endif

void scr_vbl(void)
{
    SURFACE *s;
    WORD req = g_front_req, apply = 0;

    g_hz200 = HW32(SYS_HZ200);
#ifdef XGEM_PC
    pc_lent = pc_scr.lent && *pc_scr.lent;
#endif

    /* the VDI is drawing or moving the cursor: try again next frame */
    if (!tas_try(&cur_lock)) return;
#ifdef XGEM_PC
    if (pc_scr.copy && !pc_scr.copy(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)) {     /* its engine is in the middle of a job */
        tas_release(&cur_lock);
        return;
    }
#endif

    depth_fix();
    /* Stacking changes only on request: a switch (keys, popup, depth
     * gadget) raises the screen to the front where it is; clicking a bar
     * only makes it active (g_front_raise = 0); the depth gadget of the
     * active screen sends it to the back. */
    if (req >= 0 && req < XG_MAXWS && g_surf[req].exists) {
        g_front = req;
        if (g_front_raise) depth_move(req, -1);
        g_front_raise = 1;
        g_mouse_moved = 1;
        apply = 1;                    /* (it may be a new screen in an old slot) */
    }
    if (req >= 0 && g_front_req == req) g_front_req = -1;
    if (g_lower_req >= 0) {
        if (g_lower_req < XG_MAXWS && g_surf[g_lower_req].exists) depth_move(g_lower_req, 1);
        g_lower_req = -1;
    }
#ifdef XGEM_DRAG
    if (!scr_drag_possible()) { WORD i; for (i = 0; i < XG_MAXWS; i++) g_top[i] = 0; }
#else
    { WORD i; for (i = 0; i < XG_MAXWS; i++) g_top[i] = 0; }
#endif
    compute_bands();
    /* the active screen covered up entirely: the frontmost becomes active */
    if (!band_shows(g_front) && g_ndepth > 0) g_front = g_depth[0];
    if (!g_surf[g_ptr_ws].exists) g_ptr_ws = g_front;

#ifdef XGEM_DRAG
    if (g_nbands > 1) {
#ifdef XGEM_TIMERB
        bands_publish();
        if (!bands_shown) {
            if (!tb_on) { HW8(MFP_TBCR) = 0; HW8(MFP_IERA) |= 1; HW8(MFP_IMRA) |= 1; tb_on = 1; }
            g_tb_armed = 1;
            bands_shown = 1;
        }
#endif
        g_split = g_nbands - 1;
        single_ws = -1;
        /* the pointer stays on its display line; the screen there may differ */
        if (g_band_ws[band_of(ptr_line())] != g_ptr_ws || g_drag) ptr_to_line(ptr_line(), g_ptr_ws);
    } else {
#ifdef XGEM_TIMERB
        if (bands_shown) { tb_stop(); bands_shown = 0; single_ws = -1; }
#else
        if (g_split) single_ws = -1;
#endif
        g_split = 0;
    }
#else
    g_split = 0;
#endif
    if (!g_split) {                     /* one screen: the hardware shows it */
        WORD ws = g_band_ws[0] >= 0 ? g_band_ws[0] : g_front;
        if (g_ptr_ws != ws && g_surf[ws].exists) {
            /* a switch: the pointer stays at the same place on the display */
            SURFACE *o = &g_surf[g_ptr_ws], *n = &g_surf[ws];
            if (o->exists && o->dw > 0 && o->dh > 0) {
                n->mx = (WORD)(n->vx + (long)(o->mx - o->vx) * n->dw / o->dw);
                n->my = (WORD)(n->vy + (long)(o->my - o->vy) * n->dh / o->dh);
                if (n->mx >= n->w) n->mx = n->w - 1;
                if (n->my >= n->h) n->my = n->h - 1;
            }
            g_ptr_ws = ws; g_mouse_moved = 1;
        }
        /* (not before the screen exists: at boot the VBL runs before
         * any workspace is set up, and would show address 0) */
        if (ws >= 0 && ws < XG_MAXWS && g_surf[ws].exists) {
            if (ws != single_ws) apply = 1;
            single_ws = ws;
        } else apply = 0;
    }
    if (apply && !g_split && single_ws >= 0) {
        s = &g_surf[single_ws];
        apply_video(s);
        upload_palette(s);
        g_mouse_moved = 1;
    }
    /* the cursor is drawn on the screen the pointer is over */
    if (cur_ws >= 0 && cur_ws != g_ptr_ws && g_surf[cur_ws].exists) cursor_undraw(&g_surf[cur_ws]);
    cur_ws = g_ptr_ws;
    s = &g_surf[g_ptr_ws];
    if (s->exists) {
        if (!g_split && s->pal_dirty) upload_palette(s);
        if (g_mouse_moved) {
            g_mouse_moved = 0;
            if (!g_split && pan_follow(s)) apply_video(s);
            if (s->hide == 0) {
                cursor_undraw(s);
                cursor_draw(s);
#ifdef XGEM_PC
                pc_dirty = 1;
#endif
            }
        }
    }
#ifdef XGEM_PC
    pc_present();
#endif
    tas_release(&cur_lock);
    if (g_vex_timv) asm_call_vector(g_vex_timv, 0, 0);
}

/* Called from the IKBD mouse vector with the 3-byte relative packet. */
void scr_mouse_packet(const char *pkt)
{
    SURFACE *s = &g_surf[g_ptr_ws];
    WORD hdr = (UBYTE)pkt[0], dx = pkt[1], dy = pkt[2];
    WORD b = (WORD)(((hdr >> 1) & 1) | ((hdr & 1) << 1));
    WORD x, y;

#ifdef XGEM_PC
    if (pc_lent) { g_mb = b; pc_old_mouse(pkt); return; }  /* (its releases too: or the next press is none) */
#endif
    if (!s->exists) { g_ptr_ws = g_front; s = &g_surf[g_front]; if (!s->exists) return; }
#ifdef XGEM_PC
    /* Ctrl+Alt and the left button drag a screen from anywhere: a program's own
     * picture may cover its bar.  Nobody hears of these presses. */
    if (!g_alt_drag && !g_drag && g_alt_ctrl && (b & 1) && !(g_mb & 1)) {
        g_alt_drag = g_ptr_ws + 1;
        g_drag = g_alt_drag;
        g_mb = b;
    } else if (g_alt_drag && !(b & 1)) {
        WORD t = g_top[g_alt_drag - 1];
        if (t > 0 && t < 6) g_top[g_alt_drag - 1] = 0;
        g_drag = g_alt_drag = 0;
        g_mb = b;
        g_mouse_moved = 1;
    } else if (g_alt_drag) g_mb = b;
#endif
#ifndef XGEM_PC                             /* a PC's mouse is quick enough */
    if (dx > 4 || dx < -4) dx *= 2;           /* simple acceleration */
    if (dy > 4 || dy < -4) dy *= 2;
#endif
#ifdef XGEM_DRAG
    if (g_drag > 0 && g_drag <= XG_MAXWS) {    /* dragging a screen: it moves, */
        WORD ws = g_drag - 1, t = g_top[ws] + dy;   /* the pointer with it  */
        if (t < 0) t = 0;
        if (t > DISP_LINES - 12) t = DISP_LINES - 12;
        g_top[ws] = t;
        dy = 0;
    }
    if (g_split) {                             /* several bands: move in display lines */
        WORD line = ptr_line() + dy, ows = g_ptr_ws;
        x = s->mx + dx;
        if (x < s->vx) x = s->vx;
        if (x >= s->vx + s->dw) x = s->vx + s->dw - 1;
        if (x != s->mx || dy) {
            s->mx = x;
            ptr_to_line(line, ows);
            s = &g_surf[g_ptr_ws];
            if (g_vex_motv) asm_call_vector(g_vex_motv, s->mx, s->my);
        }
        goto buttons;
    }
#endif
    x = s->mx + dx; y = s->my + dy;
    if (x < 0) x = 0;
    if (x >= s->w) x = s->w - 1;
    if (y < 0) y = 0;
    if (y > s->h - 1) y = s->h - 1;
    if (x != s->mx || y != s->my) {
        s->mx = x; s->my = y;
        g_mouse_moved = 1;
        if (g_vex_motv) asm_call_vector(g_vex_motv, x, y);
    }
#ifdef XGEM_DRAG
buttons:
#endif
    if (b != g_mb) {
        UWORD h = g_btnq_head;
        volatile BTNEV *e = &g_btnq[h % BTNQ];
        e->state = b; e->x = s->mx; e->y = s->my; e->ws = g_ptr_ws; e->t = g_hz200;
        g_btnq_head = h + 1;
        g_mb = b;
        if (g_vex_butv) asm_call_vector(g_vex_butv, b, 0);
    }
}

static long find_cookie(ULONG id)
{
    ULONG *jar = *(ULONG **)SYS_COOKIES;
    if (!jar) return -1;
    for (; jar[0]; jar += 2) if (jar[0] == id) return (long)jar[1];
    return -1;
}

#ifdef XGEM_PC
void scr_init_hw(void)   /* supervisor */
{
    g_hw.phystop = HW32(0x42EUL);
    g_hw.mach = MACH_PC;
    g_hz200 = HW32(SYS_HZ200);
}
#else
void scr_init_hw(void)   /* supervisor */
{
    long mch = find_cookie(0x5F4D4348UL);       /* '_MCH' */
    g_hw.phystop = HW32(0x42EUL);
    g_hw.mono = (HW8(MFP_GPIP) & 0x80) == 0;
    g_hw.boot_rez = HW8(VID_SHIFTMD) & 3;
    g_hw.is_ste = (mch >= 0 && (mch >> 16) == 1);
    g_hw.is_megaste = (mch == 0x00010010L);
    g_hw.mach = mch < 0 ? MACH_ST : (WORD)(mch >> 16);
#ifdef XGEM_TT
    g_hw.boot_rez = (HW16(TT_SHIFTMD) >> 8) & 7;
#elif defined(XGEM_FALCON)
    g_hw.mono = g_hw.monitor == 0;                /* (mon_type, read before) */
    g_hw.boot_rez = 0;
#endif
    g_hz200 = HW32(SYS_HZ200);
}
#endif
