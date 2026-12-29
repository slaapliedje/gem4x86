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
 * XDESK.APP - the XGEM desktop.
 *
 * One XDESK runs on every workspace (the AES starts it as each
 * workspace's shell).  It provides drive and trash icons, folder windows
 * in icon or text view, drag-and-drop copy/move/delete, and launching
 * programs - concurrently, any number at once - on this or any other
 * workspace, including a brand new workspace in a resolution of your
 * choice.  It also drives the XGEM extras: workspace creation/switching,
 * per-workspace palettes, and the blitter switch.
 */
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "gembind.h"

#define MAXWIN  8
#define MAXENT  1024              /* hard cap; the list is sized to the folder */
#ifdef XGEM_PC
#define MAXVIS  400               /* (a big display holds more) */
#else
#define MAXVIS  64                /* objects on screen per window */
#endif

#include "../crt/crt.h"
#ifdef XGEM_PC
CRT_STACK(65536)
#include "longname.h"
#define LNSHOW 48                       /* as much of a long name as is shown */
#define LINEW  96
#else
CRT_STACK(12288)
#endif
#define ICW     76
#define ICH     (ich + 2 * ipad)  /* icon cell height: 46, or 30 on squashed screens */
#define IOBH    (ih + 10 + 2 * ipad)   /* icon object height */

#ifdef XGEM_PC
typedef struct { char name[14]; long size; UWORD date, time; UBYTE attr, sel; char lng[LNSHOW], lab[14]; } ENT;
#define SHOWN(e) ((e)->lng)
#else
typedef struct { char name[14]; long size; UWORD date, time; UBYTE attr, sel; } ENT;
#define SHOWN(e) ((e)->name)
#define LINEW 48
#endif

typedef struct {
    WORD    h, used, textmode, top, nob, cols, rows;
    char    path[128], title[140], info[80];
    char    mask[14];             /* Set File Mask: files shown (folders always) */
    ENT    *e;
    WORD    n, cap;
    /* display objects: allocated only while the window is open */
    void   *vis;
    OBJECT  *ob;
    CICONBLK *ib;
    WORD    *map;
    char    (*lines)[LINEW];
} DWIN;

#define VIS_BYTES ((long)(MAXVIS + 1) * sizeof(OBJECT) + (long)MAXVIS * sizeof(CICONBLK) + \
                   (long)(MAXVIS + 1) * sizeof(WORD) + (long)MAXVIS * LINEW + 8)

static DWIN win[MAXWIN];
static WORD apid, myws, vh, phys, cw, ch, bw, bh, planes;
static WORD dx, dy, dw, dh;                 /* desktop area */
static WORD sortmode, textmode_default, quit;
static OBJECT *menu;
static WORD desk_col = 3, desk_pat = 7, win_col = 0;   /* Set Color & Style */
static WORD ih = 32, ich = 46;    /* icon height; 16 on 640x200 (2:1 pixels) */
static WORD ipad;                 /* AmigaOS 2.0: room for the raised box round each icon */

/* ============================================================ icons
 * Icons are painted as 32x32 "art" in VDI pens, then packed three ways:
 *   - a 16-colour CICON resolution (TOS 4 style colour icons),
 *   - a 4-colour CICON resolution (medium-res workspaces),
 *   - the monochrome ICONBLK image, brightness-dithered.
 * The AES picks the best one for each workspace's depth.
 */
#ifdef XGEM_PC                                      /* the CD drive, and with an image in it (cd_icon) */
enum { IC_DRIVE, IC_FLOPPY, IC_FOLDER, IC_FILE, IC_PROG, IC_TRASH, IC_PRINTER, IC_CD, IC_CDIMG, IC_N };
#else
enum { IC_DRIVE, IC_FLOPPY, IC_FOLDER, IC_FILE, IC_PROG, IC_TRASH, IC_PRINTER, IC_N };
#endif
#define T 255                          /* transparent */
enum { K_W = 0, K_K, K_R, K_G, K_B, K_C, K_Y, K_M, K_LG, K_DG, K_LR, K_LGR, K_LB, K_LC, K_LY, K_LM };

static UBYTE  art[32][32];
static UWORD  icd[IC_N][64], icm[IC_N][64];          /* mono data / shared mask */
static UWORD  ic4[IC_N][4 * 64], ic2[IC_N][2 * 64];
static CICON  cic4[IC_N], cic2[IC_N];

/* default-palette brightness of each VDI pen, 0..100 */
static const UBYTE pen_luma[16] = { 100, 0, 35, 55, 20, 60, 85, 45, 73, 40, 70, 80, 60, 85, 95, 75 };

/* Theme of this workspace (XTH_*).  The Amiga themes put the Workbench
 * colours in pens 0..3 and get Workbench-style icons drawn in them. */
static WORD theme;
static UBYTE A_BG, A_WH, A_BK, A_AC;            /* Workbench pen roles */
#define AMI (theme == XTH_AMIGA13 || theme == XTH_AMIGA20)

static void get_theme(void)
{
    WORD t = 0, o2, o3, o4;
    if (!appl_getinfo(XGI_THEME, &t, &o2, &o3, &o4)) t = XTH_TOS4;
    theme = t;
    if (theme == XTH_AMIGA13) { A_BG = 0; A_WH = 1; A_BK = 2; A_AC = 3; }   /* blue white black orange */
    else                      { A_BG = 0; A_WH = 2; A_BK = 1; A_AC = 3; }   /* grey black white blue  */
    if (planes < 2) { A_BG = 0; A_WH = 0; A_BK = 1; A_AC = 3; }
    ipad = (theme == XTH_AMIGA20 && planes > 1) ? (ih < 32 ? 2 : 3) : 0;
}

/* brightness for squashing and the monochrome image */
static UBYTE luma(UBYTE p)
{
    if (AMI) return p == A_BK ? 0 : p == A_AC ? 50 : p == A_BG ? 60 : 100;
    return pen_luma[p];
}

static void apx(WORD x, WORD y, UBYTE c) { if (x >= 0 && x < 32 && y >= 0 && y < 32) art[y][x] = c; }
static void aln(WORD x0, WORD y0, WORD x1, WORD y1, UBYTE c)
{
    WORD ddx = x1 > x0 ? x1 - x0 : x0 - x1, ddy = y1 > y0 ? y1 - y0 : y0 - y1;
    WORD sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = ddx - ddy;
    for (;;) {
        WORD e2;
        apx(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 > -ddy) { err -= ddy; x0 += sx; }
        if (e2 < ddx) { err += ddx; y0 += sy; }
    }
}
static void afill(WORD x0, WORD y0, WORD x1, WORD y1, UBYTE c)
{
    WORD x, y;
    for (y = y0; y <= y1; y++) for (x = x0; x <= x1; x++) apx(x, y, c);
}
static void abox(WORD x0, WORD y0, WORD x1, WORD y1, UBYTE fill, UBYTE edge)
{
    if (fill != T) afill(x0, y0, x1, y1, fill);
    aln(x0, y0, x1, y0, edge); aln(x1, y0, x1, y1, edge);
    aln(x1, y1, x0, y1, edge); aln(x0, y1, x0, y0, edge);
}

#ifdef XGEM_PC
/* a disc round (cx, cy), in half pixels, of radius r; its shine in the colours given; for an image a sheet behind it */
static void paint_disc(WORD cx, WORD cy, WORD r, UBYTE body, UBYTE edge, const UBYTE *shine, UBYTE hub, UBYTE hole)
{
    WORD x, y;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++) {
            WORD u = 2 * x + 1 - cx, v = 2 * y + 1 - cy, d = u * u + v * v, w = u * v < 0 ? -1 : 1, i;
            if (d > r * r) continue;
            if (d > (r - 2) * (r - 2)) { apx(x, y, edge); continue; }
            if (d <= 9) { apx(x, y, hole); continue; }
            if (d <= 81) { apx(x, y, d <= 25 || d > 55 ? edge : hub); continue; }
            apx(x, y, body);
            if (w < 0) {                                    /* upper right and lower left: rays */
                WORD a = u < 0 ? -u : u, b = v < 0 ? -v : v;
                for (i = 0; i < 4; i++)
                    if (4 * a > (i + 1) * b && 4 * a <= (i + 2) * b + b) { apx(x, y, shine[i]); break; }
            }
        }
}
static void paint_cd(WORD type, UBYTE paper, UBYTE edge, UBYTE body, const UBYTE *shine, UBYTE plate, UBYTE hole)
{
    if (type == IC_CDIMG) {
        abox(13, 1, 30, 24, paper, edge);
        aln(25, 1, 30, 6, edge); aln(25, 1, 25, 6, edge); aln(25, 6, 30, 6, edge);
        apx(30, 1, T); aln(27, 1, 30, 4, T); aln(28, 1, 30, 3, T); aln(29, 1, 30, 2, T);
        aln(26, 1, 30, 5, edge);
    }
    if (type == IC_CDIMG) paint_disc(29, 33, 24, body, edge, shine, plate, hole);
    else paint_disc(33, 29, 28, body, edge, shine, plate, hole);
    abox(1, 20, 11, 29, plate, edge);                       /* the letter's place */
}
#endif

/* Workbench icons: drawn in the four Workbench pens */
static void paint_amiga(WORD type)
{
#ifdef XGEM_PC
    if (type == IC_CD || type == IC_CDIMG) {
        const UBYTE sh[4] = { A_AC, A_BG, A_AC, A_BG };
        paint_cd(type, A_WH, A_BK, A_WH, sh, A_WH, T);
        return;
    }
#endif
    WORD y, i;
    UBYTE W = A_WH, K = A_BK, A = A_AC, B = A_BG;
    switch (type) {
    case IC_DRIVE:                                  /* hard disk unit with an activity light */
        abox(3, 9, 28, 24, W, K);
        aln(4, 10, 27, 10, B);
        abox(6, 14, 20, 20, B, K);                  /* drive bay (the letter goes here) */
        afill(23, 15, 25, 17, A);
        aln(3, 25, 28, 25, K); aln(29, 10, 29, 25, K);
        break;
    case IC_FLOPPY:                                 /* the Workbench disk */
        abox(4, 2, 27, 29, K, K);
        apx(27, 2, T); apx(26, 2, T); apx(27, 3, T);
        afill(10, 2, 21, 10, B); abox(10, 2, 21, 10, T, K);   /* shutter */
        afill(17, 4, 19, 8, K);
        abox(7, 15, 24, 28, W, K);                  /* label */
        for (y = 18; y <= 26; y += 3) aln(9, y, 22, y, A);
        break;
    case IC_FOLDER:                                 /* a drawer */
        abox(3, 6, 28, 27, W, K);
        aln(4, 7, 27, 7, A); aln(4, 8, 27, 8, A);
        abox(6, 11, 25, 24, B, K);                  /* drawer front */
        afill(12, 16, 19, 18, K);                   /* handle */
        aln(13, 17, 18, 17, W);
        break;
    case IC_FILE:                                   /* project: a page */
        abox(7, 2, 24, 29, W, K);
        for (y = 2; y <= 7; y++) aln(19 + (y - 2), y, 24, y, T);
        aln(19, 2, 24, 7, K); aln(19, 2, 19, 7, K); aln(19, 7, 24, 7, K);
        for (y = 11; y <= 26; y += 3) aln(10, y, (y % 2) ? 21 : 17, y, K);
        aln(10, 9, 15, 9, A);
        break;
    case IC_PROG:                                   /* tool: a little window */
        abox(3, 4, 28, 27, B, K);
        afill(4, 5, 27, 8, W); abox(5, 5, 7, 7, K, K);
        abox(24, 5, 26, 7, T, K);
        abox(6, 11, 25, 24, W, K);
        afill(9, 14, 15, 21, A); aln(17, 15, 22, 15, K); aln(17, 18, 22, 18, K); aln(17, 21, 21, 21, K);
        break;
    case IC_TRASH:                                  /* the trashcan */
        abox(12, 2, 19, 5, W, K);
        abox(5, 5, 26, 9, W, K);
        abox(7, 9, 24, 29, W, K);
        for (i = 10; i <= 22; i += 4) aln(i, 11, i, 27, K);
        aln(8, 10, 8, 28, A);
        break;
    case IC_PRINTER:
        abox(8, 3, 23, 12, W, K);                   /* paper */
        for (y = 6; y <= 10; y += 2) aln(10, y, 21, y, K);
        abox(3, 12, 28, 25, W, K);
        aln(4, 13, 27, 13, A);
        afill(6, 19, 25, 20, K);                    /* paper slot */
        afill(23, 15, 25, 16, A);
        aln(3, 26, 28, 26, K);
        break;
    }
}

static void paint(WORD type)
{
    WORD y, i;
    memset(art, T, sizeof art);
    if (AMI) { paint_amiga(type); return; }
    switch (type) {
    case IC_PRINTER:                                /* grey printer, sheet of paper */
        abox(8, 2, 23, 12, K_W, K_K);
        for (y = 5; y <= 10; y += 2) aln(10, y, 21, y, K_LB);
        abox(3, 12, 28, 25, K_LG, K_K);
        aln(4, 13, 27, 13, K_W); aln(4, 13, 4, 24, K_W);
        afill(6, 19, 25, 20, K_DG);
        afill(23, 15, 25, 16, K_G);
        aln(4, 26, 29, 26, K_DG); aln(29, 13, 29, 26, K_DG);
        break;
#ifdef XGEM_PC
    case IC_CD: case IC_CDIMG: {
        static const UBYTE sh[4] = { K_LR, K_LY, K_LGR, K_LC };
        paint_cd(type, K_W, K_K, K_LG, sh, K_W, T);
        break;
    }
#endif
    case IC_DRIVE:                                  /* hard disk: TOS 4 cyan box */
        for (y = 9; y <= 13; y++) aln(6 + (13 - y), y, 25 + (13 - y), y, K_LC);
        aln(10, 9, 29, 9, K_K); aln(6, 13, 10, 9, K_K); aln(25, 13, 29, 9, K_K);
        aln(13, 11, 15, 11, K_DG); aln(21, 11, 23, 11, K_DG);
        abox(4, 13, 29, 25, K_C, K_K);
        aln(29, 9, 29, 13, K_K);
        abox(7, 16, 21, 22, K_LG, K_K);             /* label panel (drive letter) */
        afill(24, 18, 26, 20, K_G); abox(23, 17, 27, 21, T, K_K);
        aln(5, 25, 29, 25, K_K); aln(5, 26, 29, 26, K_DG);
        break;
    case IC_FLOPPY:                                 /* 3.5" disk */
        abox(4, 3, 27, 28, K_B, K_K);
        apx(4, 3, T); apx(5, 3, T); apx(4, 4, T); aln(5, 4, 6, 3, K_K);
        abox(10, 3, 21, 11, K_LG, K_K);             /* shutter */
        afill(17, 5, 19, 9, K_DG);
        abox(7, 15, 24, 27, K_W, K_K);              /* label */
        aln(9, 25, 22, 25, K_LB);
        break;
    case IC_FOLDER:                                 /* blue folder, coloured tabs */
        afill(6, 5, 10, 8, K_Y); afill(13, 4, 18, 8, K_G); afill(21, 5, 25, 8, K_R);
        abox(6, 5, 10, 8, T, K_K); abox(13, 4, 18, 8, T, K_K); abox(21, 5, 25, 8, T, K_K);
        abox(3, 8, 28, 26, K_LG, K_B);
        aln(4, 9, 27, 9, K_W); aln(4, 9, 4, 25, K_W);
        for (y = 11; y <= 24; y++) for (i = 6 + (y & 1); i <= 26; i += 2) apx(i, y, K_W);
        aln(3, 27, 28, 27, K_DG); aln(29, 9, 29, 27, K_DG);
        break;
    case IC_FILE:                                   /* page with folded corner */
        abox(7, 2, 24, 29, K_W, K_K);
        for (y = 2; y <= 7; y++) aln(19 + (y - 2), y, 24, y, T);
        aln(19, 2, 24, 7, K_K);
        abox(19, 2, 24, 7, T, T);
        for (y = 2; y <= 7; y++) aln(19, y, 19 + (y - 2), y, K_LG);
        aln(19, 2, 19, 7, K_K); aln(19, 7, 24, 7, K_K);
        for (y = 11; y <= 25; y += 3) aln(10, y, (y % 2) ? 21 : 18, y, K_LB);
        aln(25, 3 + 6, 25, 30, K_DG); aln(8, 30, 25, 30, K_DG);
        break;
    case IC_PROG:                                   /* application window */
        abox(3, 4, 27, 27, K_W, K_K);
        afill(4, 5, 26, 8, K_B); abox(5, 5, 7, 7, K_W, K_K);
        aln(3, 9, 27, 9, K_K);
        afill(7, 12, 13, 18, K_R); afill(15, 12, 23, 15, K_G); afill(15, 17, 23, 24, K_Y);
        afill(7, 20, 13, 24, K_LB);
        aln(28, 5, 28, 28, K_DG); aln(4, 28, 28, 28, K_DG);
        break;
    case IC_TRASH:                                  /* bin with lid */
        abox(13, 3, 18, 6, K_LG, K_K);
        abox(6, 6, 25, 9, K_DG, K_K);
        for (y = 10; y <= 28; y++) aln(8 + (y - 10) / 8, y, 23 - (y - 10) / 8, y, K_LG);
        aln(8, 10, 10, 28, K_K); aln(23, 10, 21, 28, K_K); aln(10, 28, 21, 28, K_K);
        for (i = 12; i <= 19; i += 3) aln(i, 12, i, 25, K_DG);
        aln(9, 11, 9, 26, K_W);
        break;
    }
}

/* ordered dither of a pen's brightness: white, 25%, 50% or black */
static int shade_dark(UBYTE p, WORD x, WORD y)
{
    UBYTE l = luma(p);
    if (l >= 82) return 0;
    if (l >= 58) return (x & 1) && (y & 1);
    if (l >= 45) return (x + y) & 1;
    return 1;
}

static WORD map4(UBYTE p, WORD x, WORD y)       /* 16 pens -> white/black/red/green */
{
    if (AMI) return p & 3;                      /* Workbench art uses pens 0..3 already */
    if (p == K_R || p == K_LR || p == K_M) return K_R;
    if (p == K_G || p == K_LGR) return K_G;
    if (pen_luma[p] >= 70) return K_W;          /* light fills stay clean in 4 colours */
    return shade_dark(p, x, y) ? K_K : K_W;
}

/* On 640x200 screens pixels are twice as tall as wide: halve the icon
 * height, keeping the darker of each pair of rows so outlines survive. */
static void squash(void)
{
    WORD x, y;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 32; x++) {
            UBYTE a = art[2 * y][x], b = art[2 * y + 1][x];
            art[y][x] = a == T ? b : b == T ? a : (luma(a) <= luma(b) ? a : b);
        }
    for (y = 16; y < 32; y++) for (x = 0; x < 32; x++) art[y][x] = T;
}

static void pack(WORD type)
{
    WORD x, y, k;
    UWORD *d1 = icd[type], *m = icm[type], *d4 = ic4[type], *d2 = ic2[type];
    memset(d1, 0, 128); memset(m, 0, 128); memset(d4, 0, 4 * 128); memset(d2, 0, 2 * 128);
    for (y = 0; y < ih; y++)
        for (x = 0; x < 32; x++) {
            UBYTE p = art[y][x];
            WORD wi = y * 2 + (x >> 4), q;
            UWORD bit = (UWORD)(0x8000 >> (x & 15));
            int dark;
            if (p == T) continue;
            m[wi] |= bit;
            for (k = 0; k < 4; k++) if ((p >> k) & 1) d4[k * ih * 2 + wi] |= bit;
            q = map4(p, x, y);
            for (k = 0; k < 2; k++) if ((q >> k) & 1) d2[k * ih * 2 + wi] |= bit;
            dark = shade_dark(p, x, y);
            if (dark) d1[wi] |= bit;
        }
    cic4[type].num_planes = 4; cic4[type].col_data = (WORD *)d4; cic4[type].col_mask = (WORD *)m;
    cic4[type].next_res = &cic2[type];
    cic2[type].num_planes = 2; cic2[type].col_data = (WORD *)d2; cic2[type].col_mask = (WORD *)m;
    cic2[type].next_res = NULL;
}

static void build_icons(void)
{
    WORD i;
    for (i = 0; i < IC_N; i++) { paint(i); if (ih < 32) squash(); pack(i); }
}

static void set_icon(CICONBLK *cb, WORD type, char *text, char letter)
{
    ICONBLK *ib = &cb->monoblk;
    ib->ib_pmask = (WORD *)icm[type]; ib->ib_pdata = (WORD *)icd[type]; ib->ib_ptext = text;
    ib->ib_char = (WORD)(0x1000 | (UBYTE)letter);
    ib->ib_xchar = type == IC_FLOPPY ? 13 : 11;
    ib->ib_ychar = (type == IC_FLOPPY ? 18 : 17) * ih / 32 - (ih < 32 ? 2 : 0);
#ifdef XGEM_PC
    if (type == IC_CD || type == IC_CDIMG) { ib->ib_xchar = 3; ib->ib_ychar = 22 * ih / 32 - (ih < 32 ? 2 : 0); }
#endif
    ib->ib_xicon = (ICW - 32) / 2; ib->ib_yicon = ipad; ib->ib_wicon = 32; ib->ib_hicon = ih;
    ib->ib_xtext = 0; ib->ib_ytext = ih + 1 + 2 * ipad; ib->ib_wtext = ICW; ib->ib_htext = 8;
    cb->mainlist = &cic4[type];
}

/* ========================================================= utilities */
static WORD alertf(WORD def, const char *a, const char *b, const char *c)
{
    char buf[256];
    strcpy(buf, a); strcat(buf, b ? b : ""); strcat(buf, c ? c : "");
    return form_alert(def, buf);
}

static int has_ext(const char *n, const char *list)
{
    const char *d = strrchr(n, '.');
    char e[5];
    WORD i;
    if (!d) return 0;
    for (i = 0; i < 3 && d[1 + i]; i++) e[i] = (char)((d[1 + i] >= 'a' && d[1 + i] <= 'z') ? d[1 + i] - 32 : d[1 + i]);
    e[i] = 0;
    return strstr(list, e) != NULL && i == 3;
}

/* Install Icon on a file: an icon for every file with that extension */
#define MAXEXTICON 16
static struct { char ext[4]; WORD icon; } exticon[MAXEXTICON];
static WORD nexticon;

static const char *ext_of(const char *n)
{
    const char *d = strrchr(n, '.');
    return d ? d + 1 : "";
}

static int ext_eq(const char *a, const char *b)
{
    WORD i;
    for (i = 0; i < 3; i++) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
    return 1;
}

/* wildcard match, * and ?, case-insensitive (8.3 names) */
static int wmatch(const char *p, const char *n)
{
    for (;;) {
        char a = *p, b = *n;
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a == '*') {
            if (!p[1]) return 1;
            if (p[1] == '.' && !strchr(n, '.') && !strcmp(p + 1, ".*")) return 1;
            for (; *n; n++) if (wmatch(p + 1, n)) return 1;
            return wmatch(p + 1, n);
        }
        if (!a) return !b;
        if (!b) return (a == '.' && p[1] == '*' && !p[2]);
        if (a != '?' && a != b) return 0;
        p++; n++;
    }
}

#ifdef XGEM_PC                          /* (DOS programs too: gem4x86 runs them) */
#define DOS_EXT " EXE COM"
#else
#define DOS_EXT ""
#endif
static WORD icon_for(const ENT *e)
{
    WORD i;
    if (e->attr & 0x10) return IC_FOLDER;
    for (i = 0; i < nexticon; i++) if (ext_eq(exticon[i].ext, ext_of(e->name))) return exticon[i].icon;
    if (has_ext(e->name, "PRG APP GTP TOS TTP ACC" DOS_EXT)) return IC_PROG;
    return IC_FILE;
}

static void busy(int on) { graf_mouse(on ? BUSYBEE : ARROW, NULL); }

/* ========================================================= directory */
static int ent_cmp(const ENT *a, const ENT *b)
{
    int d = (b->attr & 0x10) - (a->attr & 0x10);
    const char *ea, *eb;
    if (d) return d;
    switch (sortmode) {
    case 1: if (a->date != b->date) return b->date - a->date; return b->time - a->time;
    case 2: if (a->size != b->size) return a->size < b->size ? 1 : -1; break;
    case 3:
        ea = strrchr(SHOWN(a), '.'); eb = strrchr(SHOWN(b), '.');
        d = strcmp(ea ? ea : "", eb ? eb : "");
        if (d) return d;
        break;
    }
#ifdef XGEM_PC
    return stricmp(a->lng, b->lng);
#else
    return strcmp(a->name, b->name);
#endif
}

#ifdef XGEM_PC
static void read_dir(DWIN *w)
{
    static LDIR d;
    long total = 0;
    WORD i, j;
    w->n = 0;
    ld_open(&d, w->path);
    while (w->n < MAXENT && ld_next(&d)) {
        ENT *e;
        WORD l;
        if (!(d.attr & 0x10) && w->mask[0] && !wmatch(w->mask, d.s) && !wmatch(w->mask, d.l)) continue;
        if (!w->e || w->n >= w->cap) {              /* grown as needed */
            WORD cap = w->e ? w->cap * 2 : 64;
            ENT *n = Malloc((long)cap * sizeof(ENT));
            if ((long)n <= 0) break;
            if (w->e) { memcpy(n, w->e, (long)w->n * sizeof(ENT)); Mfree(w->e); }
            w->e = n; w->cap = cap;
        }
        e = &w->e[w->n++];
        strcpy(e->name, d.s);
        strncpy(e->lng, d.l, LNSHOW - 1); e->lng[LNSHOW - 1] = 0;
        l = (WORD)strlen(e->lng);
        strncpy(e->lab, e->lng, 12); e->lab[12] = 0;            /* under its icon */
        if (l > 12) { e->lab[10] = e->lab[11] = '.'; }
        e->size = d.size; e->date = d.date; e->time = d.time;
        e->attr = d.attr; e->sel = 0;
        total += e->size;
    }
    ld_close(&d);
#else
static void read_dir(DWIN *w)
{
    XDTA dta, *old = XFgetdta();
    char pat[140];
    long r, total = 0;
    WORD i, j;
    WORD count = 0;
    strcpy(pat, w->path); strcat(pat, "*.*");
    XFsetdta(&dta);
    for (r = Fsfirst(pat, 0x11); r == 0 && count < MAXENT; r = Fsnext())
        if (dta.name[0] != '.') count++;
    if (!w->e || count > w->cap || (w->cap > 64 && count < w->cap / 4)) {
        /* sized to the folder (in steps of 32) instead of a fixed 12K */
        WORD cap = (WORD)((count + 32) & ~31);
        if (w->e) Mfree(w->e);
        w->e = Malloc((long)cap * sizeof(ENT));
        w->cap = cap;
        if ((long)w->e <= 0) { w->e = NULL; w->cap = 0; w->n = 0; XFsetdta(old); return; }
    }
    w->n = 0;
    for (r = Fsfirst(pat, 0x11); r == 0 && w->n < w->cap; r = Fsnext()) {
        ENT *e = &w->e[w->n];
        if (dta.name[0] == '.') continue;
        if (!(dta.attrib & 0x10) && w->mask[0] && !wmatch(w->mask, dta.name)) continue;
        strncpy(e->name, dta.name, 13); e->name[13] = 0;
        e->size = dta.length; e->date = dta.date; e->time = dta.time;
        e->attr = dta.attrib; e->sel = 0;
        total += e->size;
        w->n++;
    }
    XFsetdta(old);
#endif
    for (i = 1; i < w->n && sortmode < 4; i++) {      /* sortmode 4: directory order */
        ENT t = w->e[i];
        for (j = i - 1; j >= 0 && ent_cmp(&w->e[j], &t) > 0; j--) w->e[j + 1] = w->e[j];
        w->e[j + 1] = t;
    }
#ifdef XGEM_PC
    {
        char t[sizeof w->title - 2];
        ln_path(w->path, t, sizeof t);
        strcpy(w->title, " "); strcat(w->title, t); strcat(w->title, " ");
    }
#else
    strcpy(w->title, " "); strcat(w->title, w->path); strcat(w->title, " ");
#endif
    {
        char num[16];
        {
            long v = total; WORD k = 0; char tmp[16];
            do { tmp[k++] = (char)('0' + v % 10); v /= 10; } while (v);
            for (i = 0; i < k; i++) num[i] = tmp[k - 1 - i];
            num[k] = 0;
        }
        strcpy(w->info, " "); strcat(w->info, num); strcat(w->info, " bytes in ");
        {
            WORD v = w->n, k = 0; char tmp[8];
            do { tmp[k++] = (char)('0' + v % 10); v /= 10; } while (v);
            for (i = 0; i < k; i++) num[i] = tmp[k - 1 - i];
            num[k] = 0;
        }
        strcat(w->info, num); strcat(w->info, " items");
    }
}

/* ============================================================ windows */
static void work_of(DWIN *w, WORD *x, WORD *y, WORD *ww, WORD *hh)
{
    wind_get(w->h, WF_WORKXYWH, x, y, ww, hh);
}

static void layout(DWIN *w)
{
    WORD x, y, ww, hh, i, k, rowh = ch + 2;
    OBJECT *o = w->ob;
    work_of(w, &x, &y, &ww, &hh);
    w->cols = w->textmode ? 1 : (ww / ICW > 0 ? ww / ICW : 1);
    w->rows = w->textmode ? hh / rowh : hh / ICH;
    if (w->rows < 1) w->rows = 1;
    memset(o, 0, (MAXVIS + 1) * sizeof(OBJECT));
    o[0].ob_next = NIL; o[0].ob_type = G_IBOX; o[0].ob_x = x; o[0].ob_y = y; o[0].ob_width = ww; o[0].ob_height = hh;
    o[0].ob_head = o[0].ob_tail = NIL;
    k = 1;
    for (i = w->top * w->cols; i < w->n && k <= MAXVIS && (i - w->top * w->cols) < (w->rows + 1) * w->cols; i++, k++) {
        ENT *e = &w->e[i];
        WORD r = (i - w->top * w->cols) / w->cols, c = (i - w->top * w->cols) % w->cols;
        if (w->textmode) {
            char *l = w->lines[k - 1];
            WORD dd = e->date & 31, mm = (e->date >> 5) & 15, yy = (WORD)(((e->date >> 9) & 127) + 80) % 100;
            WORD hr = e->time >> 11, mi = (e->time >> 5) & 63;
#ifdef XGEM_PC
            WORD nw = (ww - 4) / cw - 28, nl = (WORD)strlen(e->lng);
            if (nw < 13) nw = 13;
            if (nw > LNSHOW - 1) nw = LNSHOW - 1;
            memset(l, ' ', LINEW - 1); l[LINEW - 1] = 0;
            l[0] = (e->attr & 0x10) ? 0x07 : ' ';
            memcpy(l + 2, e->lng, nl < nw ? nl : nw);
            if (nl > nw) l[nw] = l[nw + 1] = '.';
            l += nw - 13;
#define LINECH (nw + 27)
#else
#define LINECH 40
            memset(l, ' ', 46); l[46] = 0;
            l[0] = (e->attr & 0x10) ? 0x07 : ' ';
            memcpy(l + 2, e->name, strlen(e->name));
#endif
            if (!(e->attr & 0x10)) {
                long v = e->size; WORD p = 23;
                do { l[p--] = (char)('0' + v % 10); v /= 10; } while (v && p > 15);
            }
            l[26] = (char)('0' + dd / 10); l[27] = (char)('0' + dd % 10); l[28] = '-';
            l[29] = (char)('0' + mm / 10); l[30] = (char)('0' + mm % 10); l[31] = '-';
            l[32] = (char)('0' + yy / 10); l[33] = (char)('0' + yy % 10);
            l[35] = (char)('0' + hr / 10); l[36] = (char)('0' + hr % 10); l[37] = ':';
            l[38] = (char)('0' + mi / 10); l[39] = (char)('0' + mi % 10); l[40] = 0;
#ifdef XGEM_PC
            l = w->lines[k - 1];
#endif
            o[k].ob_type = G_STRING; o[k].ob_spec = (LONG)l;
            o[k].ob_x = 4; o[k].ob_y = r * rowh + 1; o[k].ob_width = LINECH * cw; o[k].ob_height = rowh;
        } else {
#ifdef XGEM_PC
            set_icon(&w->ib[k - 1], icon_for(e), e->lab, 0);
#else
            set_icon(&w->ib[k - 1], icon_for(e), e->name, 0);
#endif
            o[k].ob_type = G_CICON; o[k].ob_spec = (LONG)&w->ib[k - 1];
            o[k].ob_x = c * ICW; o[k].ob_y = r * ICH + 2; o[k].ob_width = ICW; o[k].ob_height = IOBH;
        }
        o[k].ob_flags = OF_SELECTABLE;
        o[k].ob_state = e->sel ? OS_SELECTED : 0;
        o[k].ob_head = o[k].ob_tail = NIL;
        w->map[k] = i;
    }
    w->nob = k - 1;
    if (w->nob) {
        o[0].ob_head = 1; o[0].ob_tail = w->nob;
        for (i = 1; i <= w->nob; i++) o[i].ob_next = i < w->nob ? i + 1 : 0;
    }
    o[w->nob].ob_flags |= OF_LASTOB;
    {
        WORD total = (w->n + w->cols - 1) / w->cols;
        WORD size = total > w->rows ? (WORD)((long)w->rows * 1000 / total) : 1000;
        WORD pos = total > w->rows ? (WORD)((long)w->top * 1000 / (total - w->rows)) : 0;
        wind_set(w->h, WF_VSLSIZE, size, 0, 0, 0);
        wind_set(w->h, WF_VSLIDE, pos, 0, 0, 0);
    }
}

static void redraw(DWIN *w, WORD rx, WORD ry, WORD rw, WORD rh)
{
    WORD x, y, ww, hh;
    wind_update(BEG_UPDATE);
    wind_get(w->h, WF_FIRSTXYWH, &x, &y, &ww, &hh);
    while (ww && hh) {
        WORD x1 = x > rx ? x : rx, y1 = y > ry ? y : ry;
        WORD x2 = (x + ww < rx + rw ? x + ww : rx + rw), y2 = (y + hh < ry + rh ? y + hh : ry + rh);
        if (x2 > x1 && y2 > y1) {
            WORD p[4];
            p[0] = x1; p[1] = y1; p[2] = x2 - 1; p[3] = y2 - 1;
            graf_mouse(M_OFF, NULL);
            vs_clip(vh, 1, p);
            vswr_mode(vh, MD_REPLACE); vsf_interior(vh, FIS_SOLID); vsf_color(vh, win_col);
            vr_recfl(vh, p);
            graf_mouse(M_ON, NULL);
            objc_draw(w->ob, 0, 1, x1, y1, x2 - x1, y2 - y1);
        }
        wind_get(w->h, WF_NEXTXYWH, &x, &y, &ww, &hh);
    }
    wind_update(END_UPDATE);
}

static void redraw_all(DWIN *w)
{
    WORD x, y, ww, hh;
    work_of(w, &x, &y, &ww, &hh);
    redraw(w, x, y, ww, hh);
}

static DWIN *win_of(WORD h)
{
    WORD i;
    for (i = 0; i < MAXWIN; i++) if (win[i].used && win[i].h == h) return &win[i];
    return NULL;
}

static void refresh(DWIN *w)
{
    read_dir(w);
    if (w->top * w->cols >= w->n) w->top = 0;
    wind_set(w->h, WF_NAME, (WORD)((LONG)w->title >> 16), (WORD)(LONG)w->title, 0, 0);
    wind_set(w->h, WF_INFO, (WORD)((LONG)w->info >> 16), (WORD)(LONG)w->info, 0, 0);
    layout(w);
    redraw_all(w);
}

static void refresh_path(const char *path)
{
    WORD i;
    for (i = 0; i < MAXWIN; i++)
        if (win[i].used && (!path || !strncmp(win[i].path, path, strlen(win[i].path)) ||
                            !strncmp(path, win[i].path, strlen(path)))) refresh(&win[i]);
}

static char def_mask[14] = "*.*";

static void open_window(const char *path)
{
    DWIN *w = NULL;
    WORD i, kind = NAME | CLOSER | FULLER | MOVER | INFO | SIZER | UPARROW | DNARROW | VSLIDE;
    WORD off;
    for (i = 0; i < MAXWIN; i++) if (!win[i].used) { w = &win[i]; break; }
    if (!w) { form_alert(1, "[1][No more folder windows|can be opened.][ OK ]"); return; }
    w->vis = Malloc(VIS_BYTES);
    if ((long)w->vis <= 0) { w->vis = NULL; form_alert(1, "[1][Not enough memory to|open another window.][ OK ]"); return; }
    {
        char *p = (char *)w->vis;
        w->ob = (OBJECT *)p;       p += (MAXVIS + 1) * sizeof(OBJECT);
        w->ib = (CICONBLK *)p;     p += MAXVIS * sizeof(CICONBLK);
        w->map = (WORD *)p;        p += (MAXVIS + 1) * sizeof(WORD);
        p = (char *)(((long)p + 1) & ~1L);
        w->lines = (char (*)[LINEW])p;
    }
    w->h = wind_create(kind, dx, dy, dw, dh);
    if (w->h < 0) {
        Mfree(w->vis); w->vis = NULL;
        form_alert(1, "[1][The AES has no more|windows available.][ OK ]");
        return;
    }
    w->used = 1; w->top = 0; w->textmode = textmode_default;
    strncpy(w->path, path, 127); w->path[127] = 0;
    strcpy(w->mask, def_mask);
    busy(1);
    read_dir(w);
    busy(0);
    wind_set(w->h, WF_NAME, (WORD)((LONG)w->title >> 16), (WORD)(LONG)w->title, 0, 0);
    wind_set(w->h, WF_INFO, (WORD)((LONG)w->info >> 16), (WORD)(LONG)w->info, 0, 0);
    off = (WORD)(i * 2 * bh);
    wind_open(w->h, dx + 2 * cw + off, dy + bh + off, dw * 2 / 3, dh * 2 / 3);
    layout(w);
}

static void close_window(DWIN *w)
{
    wind_close(w->h);
    wind_delete(w->h);
    if (w->e) { Mfree(w->e); w->e = NULL; }
    w->cap = 0;
    if (w->vis) { Mfree(w->vis); w->vis = NULL; }
    w->used = 0;
}

/* ============================================================= desktop
 * Desktop icons, as on TOS 4: drives, the trash can, the printer, and
 * files, folders and programs dragged out of a window.  Each can be moved,
 * relabelled (Show Info), given another icon (Install Icon) or removed
 * (Remove Desktop Icon / Install Devices brings drives back).  Positions
 * are kept relative to the desktop and saved by Save Desktop.
 */
#define MAXDESK 40
enum { DK_DRIVE, DK_TRASH, DK_PRINTER, DK_FILE };
typedef struct {
    WORD kind, icon, x, y;
    char letter, label[13];
    char path[128];                 /* DK_FILE: full path (folders end in '\') */
} DICON;
static DICON  di[MAXDESK];
static WORD   ndi;
static OBJECT desk[MAXDESK + 1];
static CICONBLK desk_ib[MAXDESK];
static long   drv_removed;          /* drives taken off the desktop (bits 0-25 = A..Z) */
#define DR_TRASH   (1L << 28)       /* ... and the trash and printer */
#define DR_PRINTER (1L << 29)
static WORD   trash_obj, printer_obj;

static WORD dfind(WORD kind, char letter)
{
    WORD i;
    for (i = 0; i < ndi; i++) if (di[i].kind == kind && (kind != DK_DRIVE || di[i].letter == letter)) return i;
    return -1;
}

/* first free grid cell, scanning down then right from the top left */
static void free_cell(WORD *x, WORD *y)
{
    WORD perrow = (dh - 16) / (ICH + 4), col, row, i;
    if (perrow < 1) perrow = 1;
    for (col = 0; col < 40; col++)
        for (row = 0; row < perrow; row++) {
            WORD cx = 8 + col * (ICW + 4), cy = 8 + row * (ICH + 4), used = 0;
            for (i = 0; i < ndi && !used; i++)
                if (di[i].x < cx + ICW && di[i].x + ICW > cx && di[i].y < cy + IOBH && di[i].y + IOBH > cy) used = 1;
            if (!used) { *x = cx; *y = cy; return; }
        }
    *x = 8; *y = 8;
}

static WORD dadd(WORD kind, WORD icon, char letter, const char *label, const char *path)
{
    DICON *d;
    if (ndi >= MAXDESK) return -1;
    d = &di[ndi];
    memset(d, 0, sizeof *d);
    d->kind = kind; d->icon = icon; d->letter = letter;
    strncpy(d->label, label, 12);
    if (path) strncpy(d->path, path, 127);
    if (kind == DK_TRASH)        { d->x = dw - ICW - 8; d->y = dh - IOBH - 8; }
    else if (kind == DK_PRINTER) { d->x = dw - ICW - 8; d->y = dh - 2 * (IOBH + 8) - 4; }
    else free_cell(&d->x, &d->y);
    return ndi++;
}

static void ddel(WORD i)
{
    if (i < 0 || i >= ndi) return;
    memmove(&di[i], &di[i + 1], (ndi - i - 1) * sizeof(DICON));
    ndi--;
}

/* drives that exist and are not removed get an icon; trash and printer too */
static void desk_scan(void)
{
    long map = Drvmap();            /* MiNT: all of A..Z, U: included */
    WORD i;
    for (i = 0; i < 26; i++) {
        char lab[13];
        if (!(map & (1L << i)) || (drv_removed & (1L << i)) || dfind(DK_DRIVE, (char)('A' + i)) >= 0) continue;
        strcpy(lab, i < 2 ? "FLOPPY " : "DRIVE ");
        lab[strlen(lab) + 1] = 0; lab[strlen(lab)] = (char)('A' + i);
        dadd(DK_DRIVE, i < 2 ? IC_FLOPPY : IC_DRIVE, (char)('A' + i), lab, NULL);
    }
}

#ifdef XGEM_PC
/* The CD drive, by gem4x86's X_CDIMAGE: its letter, + 256 with an image in it. Its icon follows, and its label as long
 * as it is one of these. 1: something has changed. */
extern long __x86_trap14(long op, ...);
static WORD cd_icon(void)
{
    static const char *const names[3] = { "DRIVE ", "CD ", "CD IMAGE " };
    long cd = __x86_trap14(0x560DL, 0L, 0L);
    WORD i, k, icon = cd & 256 ? IC_CDIMG : IC_CD;
    char c = (char)('A' + (cd & 255));
    if ((cd & 255) < 2 || (cd & 255) > 25 || (i = dfind(DK_DRIVE, c)) < 0) return 0;
    if (di[i].icon == icon || (di[i].icon != IC_DRIVE && di[i].icon != IC_CD && di[i].icon != IC_CDIMG)) return 0;
    di[i].icon = icon;
    for (k = 0; k < 3; k++) {
        size_t n = strlen(names[k]);
        if (!strncmp(di[i].label, names[k], n) && di[i].label[n] == c && !di[i].label[n + 1]) {
            strcpy(di[i].label, names[icon == IC_CDIMG ? 2 : 1]);
            n = strlen(di[i].label); di[i].label[n] = c; di[i].label[n + 1] = 0;
            break;
        }
    }
    return 1;
}
#endif

static void build_desktop(void)
{
    WORD i, n;
    memset(desk, 0, sizeof desk);
    desk[0].ob_next = NIL; desk[0].ob_type = G_BOX;
    desk[0].ob_spec = planes > 1 ? (0x00001100L | ((LONG)desk_pat << 4) | (desk_col & 15)) : 0x00001141L;
    desk[0].ob_x = dx; desk[0].ob_y = dy; desk[0].ob_width = dw; desk[0].ob_height = dh;
    trash_obj = printer_obj = -1;
    for (i = 0; i < ndi; i++) {
        DICON *d = &di[i];
        n = i + 1;
        if (d->x > dw - ICW) d->x = dw - ICW;                 /* keep on a smaller screen */
        if (d->y > dh - IOBH) d->y = dh - IOBH;
        set_icon(&desk_ib[i], d->icon, d->label, d->kind == DK_DRIVE ? d->letter : 0);
        desk[n].ob_type = G_CICON; desk[n].ob_flags = OF_SELECTABLE;
        desk[n].ob_spec = (LONG)&desk_ib[i];
        desk[n].ob_x = d->x; desk[n].ob_y = d->y; desk[n].ob_width = ICW; desk[n].ob_height = IOBH;
        desk[n].ob_head = desk[n].ob_tail = NIL;
        desk[n].ob_next = i + 1 < ndi ? n + 1 : 0;
        if (d->kind == DK_TRASH) trash_obj = n;
        if (d->kind == DK_PRINTER) printer_obj = n;
    }
    if (ndi) { desk[0].ob_head = 1; desk[0].ob_tail = ndi; desk[ndi].ob_flags |= OF_LASTOB; }
    else { desk[0].ob_head = desk[0].ob_tail = NIL; desk[0].ob_flags |= OF_LASTOB; }
    wind_set(0, WF_NEWDESK, (WORD)((LONG)desk >> 16), (WORD)(LONG)desk, 0, 0);
}

static void draw_desk_obj(WORD obj)
{
    WORD x, y;
    objc_offset(desk, obj, &x, &y);
    form_dial(3, 0, 0, 0, 0, x, y, desk[obj].ob_width, desk[obj].ob_height);
}

static void redraw_desktop(void)
{
    form_dial(3, 0, 0, 0, 0, dx, dy, dw, dh);
}

/* =============================================================== menu
 * The TOS 4 desktop's menus.  Workspaces are managed from the popup on the
 * workspace name at the right of the menu bar (provided by the AES on
 * every workspace), so XDesk has no Workspace menu of its own.
 */
enum { T_DESK = 3, T_FILE, T_VIEW, T_OPT };
static const char *titles[] = { " Desk ", " File ", " View ", " Options ", NULL };
static const char *items_desk[] = { "  About XDesk...      ", NULL };
#ifdef XGEM_PC
#define XDESK_41                        /* what the AES 4.1 desktop had besides */
#endif
enum { F_OPEN, F_INFO, F_S1, F_NEWF, F_SEARCH, F_S2, F_CLOSE, F_CLOSEW,
#ifdef XDESK_41
       F_BOTTOP,
#endif
       F_S3,
       F_SELALL, F_DELETE, F_FORMAT, F_S4, F_RUNWS, F_START, F_S5, F_QUIT };
static const char *items_file[] = {
    "  Open              ^O ", "  Show Info...      ^I ", "-----------------------",
    "  New Folder...     ^N ", "  Search...         ^F ", "-----------------------",
    "  Close             ^U ", "  Close Window      ^W ",
#ifdef XDESK_41
    "  Bottom to Top     ^B ",
#endif
    "-----------------------",
    "  Select All        ^A ", "  Delete...        Del ", "  Format...             ",
    "-----------------------",
    "  Run on Workspace...  ", "  Start Program...      ", "-----------------------",
    "  Quit XDesk        ^Q ", NULL };
enum { V_ICONS, V_TEXT, V_S1, V_NAME, V_DATE, V_SIZE, V_TYPE, V_NOSORT, V_S2, V_FIT, V_MASK };
static const char *items_view[] = {
    "  Show as Icons     ", "  Show as Text      ", "--------------------",
    "  Sort by Name      ", "  Sort by Date      ", "  Sort by Size      ", "  Sort by Type      ",
    "  No Sort           ", "--------------------",
    "  Size to Fit       ", "  Set File Mask...  ", NULL };
enum { O_INSICON, O_INSAPP, O_INSDEV, O_REMICON, O_S2,
       O_CONFIG, O_PREFS, O_COLOR, O_VIDEO,
#ifdef XDESK_41
       O_KEYS,
#endif
       O_S3, O_SAVE, O_READ, O_PRINT, O_S4,
       O_BLIT, O_PAL, O_WALL, O_NOWALL, O_REFR };
static const char *items_opt[] = {
    "  Install Icon...       ", "  Install Application...", "  Install Devices       ",
    "  Remove Desktop Icon   ", "------------------------",
    "  Desktop Configuration...", "  Set Preferences...    ", "  Set Color & Style...  ",
    "  Set Video...          ",
#ifdef XDESK_41
    "  Menu Shortcuts...     ",
#endif
    "------------------------",
    "  Save Desktop          ", "  Read .INF File...     ", "  Print Screen          ",
    "------------------------",
    "  BLiTTER               ", "  Palette...            ", "  Wallpaper...          ",
    "  No Wallpaper          ", "  Refresh All           ", NULL };
static WORD mono_mon, ste_hw, desk_all;

static const char **menus[] = { items_desk, items_file, items_view, items_opt };

#ifdef XDESK_41
/* ------------------------------------------------------ menu shortcuts
 * Every item of File, View and Options can have a Control key of the user's
 * choice.  The menus' texts are made here: the item's own, then its key. */
#define MAXMI 26
#define MK_LEN 34
static char mk_key[4][MAXMI], mk_text[4][MAXMI][MK_LEN];        /* [menu][item]; a letter or 0 */
static const char *mk_ptr[4][MAXMI + 1];
static const char **mk_orig[4];
static WORD mk_set;

/* the key in an item's text as written above, and how long its name is */
static char mk_default(const char *t, WORD *len)
{
    WORD n = (WORD)strlen(t);
    char k = 0;
    while (n && t[n - 1] == ' ') n--;
    if (n > 2 && t[n - 2] == '^') {
        k = t[n - 1];
        n -= 2;
        while (n && t[n - 1] == ' ') n--;
    } else if (n > 4 && !strncmp(t + n - 4, " Del", 4)) {     /* (always its own key) */
        n -= 3;
        while (n && t[n - 1] == ' ') n--;
    }
    if (len) *len = n;
    return k;
}

static void mk_defaults(void)
{
    WORD m, i;
    if (!mk_set) { for (m = 0; m < 4; m++) mk_orig[m] = menus[m]; mk_set = 1; }
    for (m = 1; m < 4; m++)
        for (i = 0; mk_orig[m][i]; i++) mk_key[m][i] = mk_default(mk_orig[m][i], NULL);
}

static void mk_texts(void)
{
    WORD m, i, n, w;
    for (m = 1; m < 4; m++) {
        for (w = 0, i = 0; mk_orig[m][i]; i++) {
            mk_default(mk_orig[m][i], &n);
            if (mk_orig[m][i][0] != '-' && n + 5 > w) w = n + 5;
        }
        if (w > MK_LEN - 1) w = MK_LEN - 1;
        for (i = 0; mk_orig[m][i]; i++) {
            const char *o = mk_orig[m][i];
            char *t = mk_text[m][i];
            mk_default(o, &n);
            memset(t, o[0] == '-' ? '-' : ' ', w);
            t[w] = 0;
            if (o[0] != '-') memcpy(t, o, n < w ? n : w);
            if (mk_key[m][i]) { t[w - 3] = '^'; t[w - 2] = mk_key[m][i]; t[w - 1] = ' '; }
            else if (strlen(o) > 5 && !strcmp(o + strlen(o) - 5, " Del ")) memcpy(t + w - 4, "Del", 3);
            mk_ptr[m][i] = t;
        }
        mk_ptr[m][i] = NULL;
        menus[m] = mk_ptr[m];
    }
}

/* key k for an item, and for no other one */
static void mk_assign(WORD m, WORD i, char k)
{
    WORD a, b;
    if (k >= 'a' && k <= 'z') k -= 32;
    if (k < 'A' || k > 'Z') k = 0;
    for (a = 1; a < 4 && k; a++)
        for (b = 0; mk_orig[a][b]; b++) if (mk_key[a][b] == k) mk_key[a][b] = 0;
    mk_key[m][i] = k;
}
#endif

static WORD mi_file, mi_view, mi_opt, mi_about;   /* first item index of each menu */
static OBJECT menu_tree[120];

/* _MCH cookie: 1 = STe/Mega STe (supervisor) */
static long mch_cookie(void)
{
    long *jar = *(long **)0x5A0L;
    if (!jar) return 0;
    for (; jar[0]; jar += 2) if (jar[0] == 0x5F4D4348L) return (jar[1] >> 16) & 0xFFFF;
    return 0;
}

static long mch_full(void)
{
    long *jar = *(long **)0x5A0L;
    if (!jar) return 0;
    for (; jar[0]; jar += 2) if (jar[0] == 0x5F4D4348L) return jar[1];
    return 0;
}

static OBJECT *build_menu(void)
{
#ifdef XDESK_41
    mk_texts();
#endif
    OBJECT *o = menu_tree;
    WORD nt = 0, i, k, x = 0, n, mbh = ch + 3, scr, sw = dx + dw;
    while (titles[nt]) nt++;
    memset(menu_tree, 0, sizeof menu_tree);
    /* 0 root, 1 bar, 2 active, 3.. titles, then screen box and drop-downs */
    o[0].ob_type = G_IBOX; o[0].ob_width = sw; o[0].ob_height = dy + dh; o[0].ob_head = 1;
    o[1].ob_type = G_BOX; o[1].ob_spec = 0x00001100L; o[1].ob_width = sw; o[1].ob_height = mbh;
    o[1].ob_head = o[1].ob_tail = 2;
    o[2].ob_type = G_IBOX; o[2].ob_x = 2 * cw; o[2].ob_height = mbh + 1; o[2].ob_next = 1;
    o[2].ob_head = 3; o[2].ob_tail = 3 + nt - 1;
    for (i = 0; i < nt; i++) {
        WORD t = 3 + i, len = (WORD)strlen(titles[i]);
        o[t].ob_type = G_TITLE; o[t].ob_spec = (LONG)titles[i];
        o[t].ob_x = x; o[t].ob_width = len * cw; o[t].ob_height = mbh - 1;
        o[t].ob_next = (i + 1 < nt) ? t + 1 : 2; o[t].ob_head = o[t].ob_tail = NIL;
        x += len * cw;
    }
    o[2].ob_width = x;
    scr = 3 + nt;
    o[1].ob_next = scr;
    o[scr].ob_type = G_IBOX; o[scr].ob_y = mbh; o[scr].ob_width = sw; o[scr].ob_height = dy + dh - mbh;
    o[scr].ob_next = 0; o[0].ob_tail = scr;
    n = scr + 1;
    o[scr].ob_head = n;
    for (i = 0; i < nt; i++) {
        WORD bx = n, cnt = 0, wmax = 0;
        const char **it = menus[i];
        while (it[cnt]) { if ((WORD)strlen(it[cnt]) > wmax) wmax = (WORD)strlen(it[cnt]); cnt++; }
        o[bx].ob_type = G_BOX; o[bx].ob_spec = 0x00FF1100L;
        o[bx].ob_x = 2 * cw + o[3 + i].ob_x; o[bx].ob_width = wmax * cw; o[bx].ob_height = cnt * ch;
        o[bx].ob_head = bx + 1; o[bx].ob_tail = bx + cnt;
        for (k = 0; k < cnt; k++) {
            OBJECT *p = &o[bx + 1 + k];
            p->ob_type = G_STRING; p->ob_spec = (LONG)it[k];
            p->ob_y = k * ch; p->ob_width = wmax * cw; p->ob_height = ch;
            p->ob_next = (k + 1 < cnt) ? bx + 2 + k : bx;
            p->ob_head = p->ob_tail = NIL;
            if (it[k][0] == '-') p->ob_state = OS_DISABLED;
        }
        if (i == 0) mi_about = bx + 1;
        if (i == 1) mi_file = bx + 1;
        if (i == 2) mi_view = bx + 1;
        if (i == 3) mi_opt = bx + 1;
        o[bx].ob_next = (i + 1 < nt) ? bx + cnt + 1 : scr;
        n = bx + cnt + 1;
    }
    {   /* the last drop-down box is the tail of the screen box */
        WORD b = o[scr].ob_head, last = b;
        while (o[b].ob_next != scr) { last = o[b].ob_next; b = last; }
        o[scr].ob_tail = last;
    }
    o[n - 1].ob_flags |= OF_LASTOB;
    return o;
}

static WORD sortmode_max(void) { return 4; }        /* 0..3 sorted, 4 = no sort */

static void update_menu(void)
{
    WORD i, present;
    menu_icheck(menu, mi_opt + O_BLIT, xg_blitter(-1, &present));
    menu_ienable(menu, mi_opt + O_BLIT, present);
    menu_icheck(menu, mi_view + V_ICONS, !textmode_default);
    menu_icheck(menu, mi_view + V_TEXT, textmode_default);
    for (i = 0; i <= sortmode_max(); i++)
        menu_icheck(menu, (i < 4 ? mi_view + V_NAME + i : mi_view + V_NOSORT), i == sortmode);
}

/* ============================================================ dialogs */
static void mk(OBJECT *o, WORD i, WORD type, WORD flags, LONG spec, WORD x, WORD y, WORD w, WORD h)
{
    o[i].ob_type = type; o[i].ob_flags = flags; o[i].ob_state = 0; o[i].ob_spec = spec;
    o[i].ob_x = x; o[i].ob_y = y; o[i].ob_width = w; o[i].ob_height = h;
    o[i].ob_head = o[i].ob_tail = NIL;
}
static void link_flat(OBJECT *o, WORD n)
{
    WORD i;
    o[0].ob_next = NIL; o[0].ob_head = 1; o[0].ob_tail = n - 1;
    for (i = 1; i < n; i++) o[i].ob_next = i + 1 < n ? i + 1 : 0;
    o[n - 1].ob_flags |= OF_LASTOB;
}
static WORD run_dialog(OBJECT *o, WORD start)
{
    WORD k;
    /* TOS 4 look on 16-colour workspaces (the AES ignores it elsewhere) */
    o[0].ob_flags |= OF_FL3DBAK;
    for (k = 1; ; k++) {
        WORD t = o[k].ob_type & 0xFF;
        if (t == G_BUTTON || (t == G_BOXCHAR && (o[k].ob_flags & OF_TOUCHEXIT))) o[k].ob_flags |= OF_FL3DACT;
        if (o[k].ob_flags & OF_LASTOB) break;
    }
    WORD x, y, w, h, r;
    form_center(o, &x, &y, &w, &h);
    form_dial(0, 0, 0, 0, 0, x, y, w, h);
    objc_draw(o, 0, MAX_DEPTH, x, y, w, h);
    r = form_do(o, start) & 0x7FFF;
    form_dial(3, 0, 0, 0, 0, x, y, w, h);
    o[r].ob_state &= ~OS_SELECTED;
    return r;
}

static int ask_string(const char *prompt, char *buf, WORD len, char valid)
{
    OBJECT o[5];
    TEDINFO t;
    char tmpl[40], val[2];
    WORD i, r;
    memset(o, 0, sizeof o); memset(&t, 0, sizeof t);
    if (len > 36) len = 36;
    for (i = 0; i < len; i++) tmpl[i] = '_';
    tmpl[len] = 0; val[0] = valid; val[1] = 0;
    t.te_ptext = buf; t.te_ptmplt = tmpl; t.te_pvalid = val; t.te_font = 3;
    t.te_color = 0x1180; t.te_txtlen = len + 1; t.te_tmplen = len + 1;
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, (len + 4) * cw, 7 * ch);
    o[0].ob_state = OS_OUTLINED;
    mk(o, 1, G_STRING, 0, (LONG)prompt, 2 * cw, ch, (WORD)strlen(prompt) * cw, ch);
    mk(o, 2, G_FTEXT, OF_EDITABLE, (LONG)&t, 2 * cw, 3 * ch, len * cw, ch);
    mk(o, 3, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", 2 * cw, 5 * ch, 8 * cw, ch + 2);
    mk(o, 4, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", (len - 6) * cw, 5 * ch, 8 * cw, ch + 2);
    link_flat(o, 5);
    r = run_dialog(o, 2);
    return r == 3 && buf[0];
}

/* choose a workspace for launching: existing ones or a new one, in any
 * mode XGEM says this machine and monitor can show (XG_MODES) */
#ifdef XGEM_PC
static WORD for_video;                  /* asked by Set Video, not to start a program */
#else
#define for_video 0
#endif
static WORD choose_workspace(void)
{
    OBJECT o[20];
    char lbl[8][24], mname[40];
    static WORD mode_i;
    WORD mask, i, n = 2, y = 3, r, ids[20], nmodes = 0, newb, prev, next, launch;
    memset(o, 0, sizeof o);
    while (nmodes < 64 && xg_modes(nmodes, NULL, NULL, NULL, NULL) >= 0) nmodes++;
    if (mode_i >= nmodes) mode_i = 0;
    xg_wslist(&mask);
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, 38 * cw, 4 * ch);
    o[0].ob_state = OS_OUTLINED;
    mk(o, 1, G_STRING, 0, (LONG)(for_video ? "New screen, or go to:" : "Launch on workspace:"), 2 * cw, ch, 20 * cw, ch);
    for (i = 0; i < 8; i++) {
        XG_WSDATA d;
        if (!((mask >> i) & 1)) continue;
        xg_wsinfo(i, &d);
        strcpy(lbl[i], " 1: ");
        lbl[i][1] = (char)('1' + i);
        strncat(lbl[i], d.name, 15);
        mk(o, n, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)lbl[i], 2 * cw, y * ch, 34 * cw, ch);
        if (i == myws) o[n].ob_state = OS_SELECTED;
        ids[n] = i; n++; y++;
    }
    /* a new workspace: the mode is stepped through with < and > */
    newb = n;
    mk(o, n, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"New workspace", 2 * cw, y * ch, 34 * cw, ch);
    ids[n] = 100; n++; y++;
    prev = n;
    mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"<", 1 * cw, y * ch, 3 * cw, ch);
    ids[n] = 0; n++;
    mk(o, n, G_STRING, 0, (LONG)mname, 5 * cw, y * ch, 28 * cw, ch);
    ids[n] = 0; n++;
    next = n;
    mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)">", 34 * cw, y * ch, 3 * cw, ch);
    ids[n] = 0; n++;
    if (ste_hw) {                                   /* a larger, panning screen */
        y++;
        mk(o, n, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"New 640x400 STe (4 col.)", 2 * cw, y * ch, 34 * cw, ch);
        ids[n] = 101; n++;
    }
    y += 2;
    launch = n;
    mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)(for_video ? "OK" : "Launch"), 2 * cw, y * ch, 10 * cw, ch + 2);
    mk(o, n + 1, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", 26 * cw, y * ch, 10 * cw, ch + 2);
    o[0].ob_height = (y + 2) * ch + 4;
    link_flat(o, n + 2);
    if (!nmodes) { o[newb].ob_state = OS_DISABLED; o[prev].ob_state = o[next].ob_state = OS_DISABLED; }
#ifdef XGEM_PC
    if (for_video && nmodes) {          /* a new one, in the mode there is now, is what is offered */
        WORD mw, mh;
        for (i = 0; i < nmodes; i++)
            if (xg_modes(i, &mw, &mh, NULL, NULL) >= 0 && mw == dw && mh == dy + dh) mode_i = i;
        for (i = 2; i < n; i++) o[i].ob_state &= ~OS_SELECTED;
        o[newb].ob_state |= OS_SELECTED;
    }
#endif
    for (;;) {
        mname[0] = 0;
        if (nmodes) xg_modes(mode_i, NULL, NULL, NULL, mname);
        mname[28] = 0;
        r = run_dialog(o, 0);
        if (r == prev || r == next) {
            if (nmodes) mode_i = (WORD)((mode_i + (r == next ? 1 : nmodes - 1)) % nmodes);
            for (i = 2; i < n; i++) o[i].ob_state &= ~OS_SELECTED;
            o[newb].ob_state |= OS_SELECTED;      /* stepping the mode picks "new" */
            continue;
        }
        break;
    }
    if (r != launch) return -1;
    for (i = 2; i < n; i++)
        if ((o[i].ob_state & OS_SELECTED) && (o[i].ob_flags & OF_RBUTTON)) {
            if (ids[i] < 100) return ids[i];
            if (ids[i] == 101) r = xg_wscreate(XREZ_STMED, 640, 400, desk_all);
            else r = xg_wscreate(xg_modes(mode_i, NULL, NULL, NULL, NULL), 0, 0, desk_all);
            if (r < 0) { form_alert(1, "[3][There is not enough memory|for another workspace.][ OK ]"); return -1; }
            return r;
        }
    return myws;
}

static void palette_dialog(void)
{
    OBJECT o[32];
    char val[3][4];
    WORD ncol = planes >= 4 ? 16 : 1 << planes, i, n, pen = 1, k, r, rgb[16][3], cur[3];
    static const char *gun[3] = { "R", "G", "B" };
    if (ncol > 16) ncol = 16;
    for (i = 0; i < ncol; i++) vq_color(vh, i, rgb[i]);
    for (;;) {
        memset(o, 0, sizeof o);
        mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, 36 * cw, 12 * ch);
        o[0].ob_state = OS_OUTLINED;
        mk(o, 1, G_STRING, 0, (LONG)"Workspace palette", 2 * cw, ch, 17 * cw, ch);
        n = 2;
        for (i = 0; i < ncol; i++, n++) {
            mk(o, n, G_BOX, OF_SELECTABLE | OF_TOUCHEXIT, 0x00FF1170L | i,
               2 * cw + (i % 16) * 2 * cw, 3 * ch, 2 * cw - 2, 2 * ch);
            if (i == pen) o[n].ob_state = OS_OUTLINED;
        }
        vq_color(vh, pen, cur);
        for (k = 0; k < 3; k++) {
            WORD v = (WORD)((cur[k] * 15L + 500) / 1000), y = (6 + k) * ch + k * 2;
            val[k][0] = (char)('0' + v / 10); val[k][1] = (char)('0' + v % 10); val[k][2] = 0;
            mk(o, n++, G_STRING, 0, (LONG)gun[k], 4 * cw, y, cw, ch);
            mk(o, n++, G_BOXCHAR, OF_TOUCHEXIT, 0x2DFF1100L, 7 * cw, y, 2 * cw, ch + 1);
            mk(o, n++, G_STRING, 0, (LONG)val[k], 10 * cw, y, 2 * cw, ch);
            mk(o, n++, G_BOXCHAR, OF_TOUCHEXIT, 0x2BFF1100L, 13 * cw, y, 2 * cw, ch + 1);
        }
        mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", 20 * cw, 7 * ch, 10 * cw, ch + 2);
        mk(o, n + 1, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", 20 * cw, 9 * ch, 10 * cw, ch + 2);
        link_flat(o, n + 2);
        r = run_dialog(o, 0);
        if (r == n) break;
        if (r == n + 1) {
            for (i = 0; i < ncol; i++) xg_setpal(myws, i, rgb[i][0], rgb[i][1], rgb[i][2]);
            break;
        }
        if (r >= 2 && r < 2 + ncol) { pen = r - 2; continue; }
        k = (r - (2 + ncol)) / 4;
        if (k >= 0 && k < 3) {
            WORD which = (r - (2 + ncol)) % 4, v = (WORD)((cur[k] * 15L + 500) / 1000);
            if (which == 1 && v > 0) v--;
            if (which == 3 && v < 15) v++;
            cur[k] = (WORD)(v * 1000L / 15);
            xg_setpal(myws, pen, cur[0], cur[1], cur[2]);
        }
    }
}

/* ========================================================= file ops */
static char *copybuf;               /* allocated only for the duration of a copy */
#define COPYBUF 16384L

/* Set Preferences */
static WORD pref_confdel = 1, pref_confcopy = 1, pref_overwrite = 1;
static int copy_stop;               /* "Stop" in a name-conflict alert */

static const char *name_of(const char *p)
{
    const char *b = strrchr(p, '\\');
    return b ? b + 1 : p;
}

static int exists(const char *p)
{
    XDTA d, *o = XFgetdta();
    long r;
    XFsetdta(&d);
    r = Fsfirst(p, 0x17);
    XFsetdta(o);
    return r == 0;
}

#ifdef XGEM_PC
#define CUT(s) ln_cut((char[32]){ 0 }, s, 28)
#define Fnew(p) ln_create(p)
#else
#define CUT(s) (s)
#define Fnew(p) Fcreate(p, 0)
#endif
static int copy_file(const char *src, const char *dst)
{
    long in, out, n;
    if (pref_overwrite && exists(dst)) {
        WORD a = alertf(1, "[2][", CUT(name_of(dst)), "|is already in the destination|folder.][Overwrite| Skip | Stop ]");
        if (a == 2) return 1;
        if (a == 3) { copy_stop = 1; return 1; }
    }
    in = Fopen(src, 0);
    if (in < 0) return 0;
    out = Fnew(dst);
    if (out < 0) { Fclose((short)in); return 0; }
    while ((n = Fread((short)in, COPYBUF, copybuf)) > 0)
        if (Fwrite((short)out, n, copybuf) != n) { n = -1; break; }
#ifdef XGEM_PC
    if (n >= 0) {                                       /* a copy is as old as its original */
        UWORD t[2];
        if (Fdatime((void *)t, (short)in, 0) == 0) Fdatime((void *)t, (short)out, 1);
    }
#endif
    Fclose((short)in); Fclose((short)out);
    if (n < 0) { Fdelete(dst); return 0; }
    return 1;
}

static int delete_tree(const char *path, int isdir)
{
    XDTA dta, *old;
    char pat[160], sub[160];
    long r;
    if (!isdir) return Fdelete(path) == 0;
    old = XFgetdta();
    XFsetdta(&dta);
    strcpy(pat, path); strcat(pat, "\\*.*");
    for (r = Fsfirst(pat, 0x11); r == 0; r = Fsnext()) {
        if (dta.name[0] == '.') continue;
        strcpy(sub, path); strcat(sub, "\\"); strcat(sub, dta.name);
        XFsetdta(old);
        delete_tree(sub, dta.attrib & 0x10);
        XFsetdta(&dta);
        Fsfirst(pat, 0x11);                 /* restart: the directory changed */
    }
    XFsetdta(old);
    return Ddelete(path) == 0;
}

#ifdef XGEM_PC
/* src is a path of short names, name what it is called there: the copy gets its long name */
static int copy_as(const char *src, const char *dstdir, const char *name, int isdir, int move)
{
    char dst[PL];
    int ok = 1;
    if (copy_stop) return 1;
    if (strlen(dstdir) + strlen(name) + 2 > 255 || strlen(src) > PL - 20) return 0;
    strcpy(dst, dstdir); strcat(dst, name);
    if (move && (src[0] & 0x5F) == (dst[0] & 0x5F) && !exists(dst) && ln_rename(src, dst) == 0) return 1;
    if (!isdir) {
        if (!copy_file(src, dst)) return 0;
    } else {
        LDIR *d = Malloc(sizeof *d);
        char s2[PL];
        if ((long)d <= 0) return 0;
        if (ln_mkdir(dst) < 0 && !exists(dst)) { Mfree(d); return 0; }
        strcat(dst, "\\");
        for (ld_open(d, src); !copy_stop && ld_next(d); ) {
            strcpy(s2, src); strcat(s2, "\\"); strcat(s2, d->s);
            if (!copy_as(s2, dst, d->l, d->attr & 0x10, 0)) ok = 0;
        }
        ld_close(d);
        Mfree(d);
    }
    if (move && ok && !copy_stop) delete_tree(src, isdir);
    return ok;
}

static int copy_tree(const char *src, const char *dstdir, const char *name, int isdir, int move)
{
    char dir[PL], l[LN_MAX];
    WORD n = (WORD)(name_of(src) - src);
    if (n >= PL) return 0;
    memcpy(dir, src, n); dir[n] = 0;
    ln_of(dir, name, l);
    return copy_as(src, dstdir, l, isdir, move);
}

#else
static int copy_tree(const char *src, const char *dstdir, const char *name, int isdir, int move)
{
    char dst[160];
    if (copy_stop) return 1;
    strcpy(dst, dstdir); strcat(dst, name);
    if (move && src[0] == dst[0] && !exists(dst) && Frename(0, src, dst) == 0) return 1;
    if (!isdir) {
        if (!copy_file(src, dst)) return 0;
    } else {
        XDTA dta, *old = XFgetdta();
        char pat[160], s2[160], d2[160];
        long r;
        Dcreate(dst);
        strcpy(d2, dst); strcat(d2, "\\");
        strcpy(pat, src); strcat(pat, "\\*.*");
        XFsetdta(&dta);
        for (r = Fsfirst(pat, 0x11); r == 0 && !copy_stop; r = Fsnext()) {
            XDTA keep = dta;
            if (dta.name[0] == '.') continue;
            strcpy(s2, src); strcat(s2, "\\"); strcat(s2, dta.name);
            copy_tree(s2, d2, dta.name, dta.attrib & 0x10, 0);
            XFsetdta(&dta);
            dta = keep;
        }
        XFsetdta(old);
    }
    if (move && !copy_stop) delete_tree(src, isdir);
    return 1;
}

#endif

static WORD sel_win = -2;           /* -2 none, -1 desktop, else window index */

static void clear_selection(void)
{
    WORD i, j;
    for (i = 1; i <= ndi; i++)
        if (desk[i].ob_state & OS_SELECTED) { desk[i].ob_state &= ~OS_SELECTED; draw_desk_obj(i); }
    for (i = 0; i < MAXWIN; i++) {
        int any = 0;
        if (!win[i].used) continue;
        for (j = 0; j < win[i].n; j++) if (win[i].e[j].sel) { win[i].e[j].sel = 0; any = 1; }
        if (any) { layout(&win[i]); redraw_all(&win[i]); }
    }
    sel_win = -2;
}

static WORD count_sel(DWIN *w)
{
    WORD i, n = 0;
    for (i = 0; i < w->n; i++) if (w->e[i].sel) n++;
    return n;
}

static int copy_begin(void)
{
    copybuf = Malloc(COPYBUF);
    if ((long)copybuf <= 0) {
        copybuf = NULL;
        form_alert(1, "[1][Not enough memory to copy.][ OK ]");
        return 0;
    }
    copy_stop = 0;
    busy(1);
    return 1;
}

static void copy_end(void)
{
    busy(0);
    Mfree(copybuf);
    copybuf = NULL;
}

static void do_transfer(DWIN *src, const char *dstdir, int move)
{
    WORD i, n = count_sel(src);
    char msg[16];
    if (!n) return;
    if (!strcmp(src->path, dstdir)) return;
    msg[0] = (char)('0' + (n > 9 ? 9 : n)); msg[1] = n > 9 ? '+' : 0; msg[2] = 0;
    if (pref_confcopy &&
        alertf(1, move ? "[2][Move " : "[2][Copy ", msg, " item(s) to|the destination folder?][ OK |Cancel]") != 1) return;
    if (!copy_begin()) return;
    for (i = 0; i < src->n && !copy_stop; i++) {
        char s[160];
        if (!src->e[i].sel) continue;
        strcpy(s, src->path); strcat(s, src->e[i].name);
        if (!copy_tree(s, dstdir, src->e[i].name, src->e[i].attr & 0x10, move))
            alertf(1, "[1][Could not copy|", CUT(SHOWN(&src->e[i])), "][ Skip ]");
    }
    copy_end();
    refresh_path(dstdir);
    if (move) refresh(src);
}

/* one path (a desktop file icon) to a folder */
static void transfer_path(const char *path, const char *dstdir, int move)
{
    char src[160];
    WORD isdir;
    strcpy(src, path);
    isdir = src[strlen(src) - 1] == '\\';
    if (isdir) src[strlen(src) - 1] = 0;
    if (pref_confcopy &&
        alertf(1, move ? "[2][Move " : "[2][Copy ", name_of(src), " to|the destination folder?][ OK |Cancel]") != 1) return;
    if (!copy_begin()) return;
    if (!copy_tree(src, dstdir, name_of(src), isdir, move)) alertf(1, "[1][Could not copy|", name_of(src), "][ OK ]");
    copy_end();
    refresh_path(dstdir);
}

static void do_delete(DWIN *w)
{
    WORD i;
    if (!w || !count_sel(w)) return;
    if (pref_confdel &&
        form_alert(2, "[2][Delete the selected items?|This cannot be undone.][Delete|Cancel]") != 1) return;
    busy(1);
    for (i = 0; i < w->n; i++) {
        char s[160];
        if (!w->e[i].sel) continue;
        strcpy(s, w->path); strcat(s, w->e[i].name);
        delete_tree(s, w->e[i].attr & 0x10);
    }
    busy(0);
    refresh(w);
}

/* ============================================================ printing */
static int print_file(const char *path)
{
    char buf[512];
    long in = Fopen(path, 0), out, n;
    if (in < 0) return 0;
    out = Fopen("PRN:", 1);
    if (out < 0) {
        Fclose((short)in);
        form_alert(1, "[1][The printer is not ready.][ OK ]");
        return 0;
    }
    busy(1);
    while ((n = Fread((short)in, sizeof buf, buf)) > 0)
        if (Fwrite((short)out, n, buf) != n) break;
    busy(0);
    Fclose((short)in); Fclose((short)out);
    return 1;
}

static void print_sel(DWIN *w)
{
    WORD i;
    if (!w || !count_sel(w)) return;
    if (form_alert(1, "[2][Print the selected files?][Print|Cancel]") != 1) return;
    for (i = 0; i < w->n; i++) {
        char s[160];
        if (!w->e[i].sel || (w->e[i].attr & 0x10)) continue;
        strcpy(s, w->path); strcat(s, w->e[i].name);
        if (!print_file(s)) break;
    }
}

/* ============================================================ launch */
/* Install Application: document types, boot status, parameter form and
 * function keys, as in the TOS 4 desktop.  ext[0] == 0: function key or
 * auto-start only. */
#define MAXAPPS 16
typedef struct { char path[128]; char ext[4]; WORD autob, fullpath, fkey; } APPI;
static APPI apps[MAXAPPS];
static WORD napps;

static int is_prog(const char *name) { return has_ext(name, "PRG APP GTP TOS TTP ACC" DOS_EXT); }

static void split_path(const char *full, char *dir, char *name)
{
    const char *b = strrchr(full, '\\');
    if (!b) { strcpy(dir, ""); strcpy(name, full); return; }
    strncpy(dir, full, b - full + 1); dir[b - full + 1] = 0;
    strcpy(name, b + 1);
}

/* doc: document to pass on (or NULL); rundir: folder to start in (NULL =
 * the program's own) */
static void launch_tail(const char *dir, const char *name, WORD ws, const char *doc, const char *rundir)
{
    char full[160], tail[130], prm[40];
    int gem = has_ext(name, "PRG APP GTP ACC"), tos = has_ext(name, "TOS TTP" DOS_EXT);
    if (!gem && !tos) {
        alertf(1, "[1][", name, "|is not a program.][ OK ]");
        return;
    }
    strcpy(full, dir); strcat(full, name);
    tail[0] = 0; tail[1] = 0;
    if (doc) {
        strncpy(tail + 1, doc, 125); tail[126] = 0;
        tail[0] = (char)strlen(tail + 1);
    } else if (has_ext(name, "TTP GTP")) {
        prm[0] = 0;
        if (!ask_string("Parameters:", prm, 36, 'X')) return;
        tail[0] = (char)strlen(prm); strcpy(tail + 1, prm);
    }
    if (!rundir) rundir = dir;
    if (rundir[1] == ':') Dsetdrv((short)(rundir[0] - 'A'));
    {
        char d2[128];
        strcpy(d2, rundir);
        if (strlen(d2) > 3) d2[strlen(d2) - 1] = 0;
        Dsetpath(d2 + 2);
    }
    if (ws < 0 || ws == myws) {
        if (!shel_write(has_ext(name, "ACC") ? 3 : 1, gem, 0, full, tail))
            alertf(1, "[1][Could not start|", name, "][ OK ]");
    } else {
        if (!xg_launch(ws, gem, full, tail)) alertf(1, "[1][Could not start|", name, "][ OK ]");
        else xg_wsswitch(ws);
    }
}

static void launch(const char *dir, const char *name, WORD ws) { launch_tail(dir, name, ws, NULL, NULL); }

/* run program 'prog' (full path) with document 'doc' (full path) */
static void launch_with(const char *prog, const char *doc, WORD fullpath)
{
    char pd[128], pn[14];
    split_path(prog, pd, pn);
    if (!fullpath) {                         /* file name only: start in the document's folder */
        char dd[128], dn[14];
        split_path(doc, dd, dn);
        launch_tail(pd, pn, -1, dn, dd);
        return;
    }
    launch_tail(pd, pn, -1, doc, NULL);
}

static WORD app_for(const char *name)
{
    WORD i;
    const char *e = ext_of(name);
    if (!e[0]) return -1;
    for (i = 0; i < napps; i++) if (apps[i].ext[0] && ext_eq(apps[i].ext, e)) return i;
    return -1;
}

/* double-click on a file that is not a program */
static void open_doc(const char *dir, const char *name)
{
    char full[160];
    WORD a = app_for(name);
    strcpy(full, dir); strcat(full, name);
    if (a >= 0) { launch_with(apps[a].path, full, apps[a].fullpath); return; }
    if (alertf(1, "[1][No application is installed|for ", name,
               ".|Use Install Application to|choose one, or print it.][ Print |Cancel]") == 1)
        print_file(full);
}

static void open_window(const char *path);

static void open_entry(DWIN *w, WORD idx, WORD ks, WORD ws)
{
    ENT *e = &w->e[idx];
    if (e->attr & 0x10) {
        char np[128];
        strcpy(np, w->path); strcat(np, e->name); strcat(np, "\\");
        if (ks & 3) { open_window(np); return; }          /* shift: new window */
        strcpy(w->path, np);
        w->top = 0;
        busy(1); refresh(w); busy(0);
        return;
    }
    if (is_prog(e->name)) launch(w->path, e->name, ws);
    else open_doc(w->path, e->name);
}

/* =================================================== XDESK.INF
 * Everything Save Desktop keeps, one item per line:
 *   ICON=kind,icon,letter,x,y,label,path    desktop icons
 *   GONE=hex                                 removed drives (+trash 16, printer 17)
 *   APP=ext,auto,fullpath,fkey,path          Install Application
 *   EXTICON=ext,icon                         Install Icon on a file type
 *   KEY=menu,item,letter                     Menu Shortcuts (- none; those changed)
 *   PREF=confdel,confcopy,overwrite          Set Preferences
 *   COLOR=deskcolour,deskpattern,wincolour   Set Color & Style
 *   VIEW=sort,text,mask                      View menu
 *   WIN=x,y,w,h,text,mask,path               open windows
 *   LABEL=X,label                            (older XDesk: drive labels)
 */
#define INF_PATH "C:\\XGEM\\XDESK.INF"
#define MAXPWIN 8
static struct { WORD x, y, w, h, text; char mask[14]; char path[128]; } pwin[MAXPWIN];
static WORD npwin;

static long num(const char *s)
{
    long v = 0;
    int neg = 0, hex = 0;
    if (*s == '-') { neg = 1; s++; }
    if (*s == '$') { hex = 1; s++; }
    for (;; s++) {
        char c = *s;
        if (c >= '0' && c <= '9') v = v * (hex ? 16 : 10) + (c - '0');
        else if (hex && c >= 'A' && c <= 'F') v = v * 16 + (c - 'A' + 10);
        else if (hex && c >= 'a' && c <= 'f') v = v * 16 + (c - 'a' + 10);
        else break;
    }
    return neg ? -v : v;
}

/* split off the next comma-separated field (the last field takes the rest) */
static char *field(char **p, int last)
{
    char *s = *p, *e;
    if (last) { *p = s + strlen(s); return s; }
    e = strchr(s, ',');
    if (e) { *e = 0; *p = e + 1; } else *p = s + strlen(s);
    return s;
}

static void num_out(char *l, long v)
{
    char t[12];
    WORD k = 0, i, n = (WORD)strlen(l);
    if (v < 0) { l[n++] = '-'; v = -v; }
    do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (i = 0; i < k; i++) l[n++] = t[k - 1 - i];
    l[n] = 0;
}

static void inf_line(char *l, int *icons_seen)
{
    char *p = strchr(l, '=');
    if (!p) return;
    *p++ = 0;
    if (!strcmp(l, "ICON") && ndi < MAXDESK) {
        DICON *d;
        if (!*icons_seen) { ndi = 0; *icons_seen = 1; }
        d = &di[ndi];
        memset(d, 0, sizeof *d);
        d->kind = (WORD)num(field(&p, 0));
        d->icon = (WORD)num(field(&p, 0));
        d->letter = *field(&p, 0);
        d->x = (WORD)num(field(&p, 0));
        d->y = (WORD)num(field(&p, 0));
        strncpy(d->label, field(&p, 0), 12);
        strncpy(d->path, field(&p, 1), 127);
        if (d->icon < 0 || d->icon >= IC_N) d->icon = IC_FILE;
        ndi++;
    } else if (!strcmp(l, "GONE")) {
        drv_removed = num(p);
    } else if (!strcmp(l, "APP") && napps < MAXAPPS) {
        APPI *a = &apps[napps++];
        memset(a, 0, sizeof *a);
        strncpy(a->ext, field(&p, 0), 3);
        a->autob = (WORD)num(field(&p, 0));
        a->fullpath = (WORD)num(field(&p, 0));
        a->fkey = (WORD)num(field(&p, 0));
        strncpy(a->path, field(&p, 1), 127);
    } else if (!strcmp(l, "EXTICON") && nexticon < MAXEXTICON) {
        strncpy(exticon[nexticon].ext, field(&p, 0), 3);
        exticon[nexticon].icon = (WORD)num(field(&p, 1));
        nexticon++;
#ifdef XDESK_41
    } else if (!strcmp(l, "KEY")) {
        WORD m = (WORD)num(field(&p, 0)), i = (WORD)num(field(&p, 0)), n;
        for (n = 0; m > 0 && m < 4 && mk_orig[m][n]; n++) ;
        if (m > 0 && m < 4 && i >= 0 && i < n && mk_orig[m][i][0] != '-') mk_assign(m, i, *p);
#endif
    } else if (!strcmp(l, "PREF")) {
        pref_confdel = (WORD)num(field(&p, 0));
        pref_confcopy = (WORD)num(field(&p, 0));
        pref_overwrite = (WORD)num(field(&p, 1));
    } else if (!strcmp(l, "COLOR")) {
        desk_col = (WORD)num(field(&p, 0)) & 15;
        desk_pat = (WORD)num(field(&p, 0)) & 7;
        win_col = (WORD)num(field(&p, 1)) & 15;
    } else if (!strcmp(l, "VIEW")) {
        sortmode = (WORD)num(field(&p, 0));
        if (sortmode < 0 || sortmode > 4) sortmode = 0;
        textmode_default = (WORD)num(field(&p, 0));
        strncpy(def_mask, field(&p, 1), 13);
        if (!def_mask[0]) strcpy(def_mask, "*.*");
    } else if (!strcmp(l, "WIN") && npwin < MAXPWIN) {
        pwin[npwin].x = (WORD)num(field(&p, 0));
        pwin[npwin].y = (WORD)num(field(&p, 0));
        pwin[npwin].w = (WORD)num(field(&p, 0));
        pwin[npwin].h = (WORD)num(field(&p, 0));
        pwin[npwin].text = (WORD)num(field(&p, 0));
        strncpy(pwin[npwin].mask, field(&p, 0), 13);
        strncpy(pwin[npwin].path, field(&p, 1), 127);
        npwin++;
    } else if (!strcmp(l, "LABEL")) {
        char d = p[0];
        WORD i;
        for (i = 0; i < ndi; i++)
            if ((d == '*' && di[i].kind == DK_TRASH) || (di[i].kind == DK_DRIVE && di[i].letter == d)) {
                strncpy(di[i].label, p + 2, 12); di[i].label[12] = 0;
            }
    }
}

static int load_inf(const char *path)
{
    long fd = Fopen(path, 0), n;
    char *buf, *p, *e;
    int icons_seen = 0;
    if (fd < 0) return 0;
    buf = Malloc(8192);
    if ((long)buf <= 0) { Fclose((short)fd); return 0; }
    n = Fread((short)fd, 8191, buf);
    Fclose((short)fd);
    if (n <= 0) { Mfree(buf); return 0; }
    buf[n] = 0;
    napps = 0; nexticon = 0; npwin = 0;
#ifdef XDESK_41
    mk_defaults();
#endif
    for (p = buf; *p; p = e) {
        e = p;
        while (*e && *e != '\r' && *e != '\n') e++;
        if (*e) { *e++ = 0; while (*e == '\r' || *e == '\n') e++; }
        if (*p && *p != '#') inf_line(p, &icons_seen);
    }
    Mfree(buf);
    return 1;
}

static void put(long fd, const char *l) { Fwrite((short)fd, strlen(l), l); Fwrite((short)fd, 2, "\r\n"); }

static WORD save_inf(const char *path)
{
    long fd = Fcreate(path, 0);
    char l[200];
    WORD i;
    if (fd < 0) return 0;
    put(fd, "# XDesk desktop - written by Save Desktop");
    for (i = 0; i < ndi; i++) {
        DICON *d = &di[i];
        strcpy(l, "ICON="); num_out(l, d->kind); strcat(l, ","); num_out(l, d->icon); strcat(l, ",");
        { char c[2]; c[0] = d->letter ? d->letter : '-'; c[1] = 0; strcat(l, c); }
        strcat(l, ","); num_out(l, d->x); strcat(l, ","); num_out(l, d->y); strcat(l, ",");
        strcat(l, d->label); strcat(l, ","); strcat(l, d->path);
        put(fd, l);
    }
    strcpy(l, "GONE=$");
    for (i = 7; i >= 0; i--) { char c[2]; WORD v = (WORD)((drv_removed >> (i * 4)) & 15); c[0] = (char)(v < 10 ? '0' + v : 'A' + v - 10); c[1] = 0; strcat(l, c); }
    put(fd, l);
    for (i = 0; i < napps; i++) {
        strcpy(l, "APP="); strcat(l, apps[i].ext); strcat(l, ",");
        num_out(l, apps[i].autob); strcat(l, ","); num_out(l, apps[i].fullpath); strcat(l, ",");
        num_out(l, apps[i].fkey); strcat(l, ","); strcat(l, apps[i].path);
        put(fd, l);
    }
    for (i = 0; i < nexticon; i++) {
        strcpy(l, "EXTICON="); strcat(l, exticon[i].ext); strcat(l, ","); num_out(l, exticon[i].icon);
        put(fd, l);
    }
#ifdef XDESK_41
    {
        WORD m, pass;                       /* those that lost their key first */
        for (pass = 0; pass < 2; pass++)
            for (m = 1; m < 4; m++)
                for (i = 0; mk_orig[m][i]; i++) {
                    char k[2];
                    if (mk_key[m][i] == mk_default(mk_orig[m][i], NULL) || (mk_key[m][i] != 0) != pass) continue;
                    strcpy(l, "KEY="); num_out(l, m); strcat(l, ","); num_out(l, i); strcat(l, ",");
                    k[0] = mk_key[m][i] ? mk_key[m][i] : '-'; k[1] = 0;
                    strcat(l, k); put(fd, l);
                }
    }
#endif
    strcpy(l, "PREF="); num_out(l, pref_confdel); strcat(l, ","); num_out(l, pref_confcopy);
    strcat(l, ","); num_out(l, pref_overwrite); put(fd, l);
    strcpy(l, "COLOR="); num_out(l, desk_col); strcat(l, ","); num_out(l, desk_pat);
    strcat(l, ","); num_out(l, win_col); put(fd, l);
    strcpy(l, "VIEW="); num_out(l, sortmode); strcat(l, ","); num_out(l, textmode_default);
    strcat(l, ","); strcat(l, def_mask); put(fd, l);
    for (i = 0; i < MAXWIN; i++) {
        WORD x, y, w, h;
        if (!win[i].used) continue;
        wind_get(win[i].h, WF_CURRXYWH, &x, &y, &w, &h);
        strcpy(l, "WIN="); num_out(l, x); strcat(l, ","); num_out(l, y); strcat(l, ",");
        num_out(l, w); strcat(l, ","); num_out(l, h); strcat(l, ","); num_out(l, win[i].textmode);
        strcat(l, ","); strcat(l, win[i].mask); strcat(l, ","); strcat(l, win[i].path);
        put(fd, l);
    }
    Fclose((short)fd);
    return 1;
}

/* trash and printer come back unless removed; drives as they exist */
static void desk_fill(void)
{
    if (!(drv_removed & DR_TRASH) && dfind(DK_TRASH, 0) < 0) dadd(DK_TRASH, IC_TRASH, 0, "TRASH", NULL);
    if (!(drv_removed & DR_PRINTER) && dfind(DK_PRINTER, 0) < 0) dadd(DK_PRINTER, IC_PRINTER, 0, "PRINTER", NULL);
    desk_scan();
#ifdef XGEM_PC
    (void)cd_icon();
#endif
}

/* ========================================================== Show Info */
static void date_str(UWORD date, UWORD time, char *d)
{
    WORD dd = date & 31, mm = (date >> 5) & 15, yy = ((date >> 9) & 127) + 1980;
    WORD hr = time >> 11, mi = (time >> 5) & 63;
    d[0] = (char)('0' + dd / 10); d[1] = (char)('0' + dd % 10); d[2] = '-';
    d[3] = (char)('0' + mm / 10); d[4] = (char)('0' + mm % 10); d[5] = '-';
    d[6] = (char)('0' + yy / 1000); d[7] = (char)('0' + yy / 100 % 10);
    d[8] = (char)('0' + yy / 10 % 10); d[9] = (char)('0' + yy % 10); d[10] = ' ';
    d[11] = (char)('0' + hr / 10); d[12] = (char)('0' + hr % 10); d[13] = ':';
    d[14] = (char)('0' + mi / 10); d[15] = (char)('0' + mi % 10); d[16] = 0;
}

/* name.ext <-> the 11-character "NNNNNNNNEEE" form of an 8.3 template field */
static void to_field(const char *name, char *f)
{
    const char *dot = strchr(name, '.');
    WORD i, n = dot ? (WORD)(dot - name) : (WORD)strlen(name), el = dot ? (WORD)strlen(dot + 1) : 0;
    for (i = 0; i < 8; i++) f[i] = i < n ? name[i] : ' ';
    for (i = 0; i < 3; i++) f[8 + i] = i < el ? dot[1 + i] : ' ';
    f[11] = 0;
    for (i = 10; i >= 0 && f[i] == ' '; i--) f[i] = 0;
}
static void from_field(const char *f, char *name)
{
    WORD i, n = 0;
    for (i = 0; i < 8 && f[i]; i++) if (f[i] != ' ') name[n++] = f[i];
    if ((WORD)strlen(f) > 8) {
        WORD start = n;
        name[n++] = '.';
        for (i = 8; i < 11 && f[i]; i++) if (f[i] != ' ') name[n++] = f[i];
        if (n == start + 1) n = start;
    }
    name[n] = 0;
}

/* returns 0 = cancel (stop), 1 = done */
static WORD info_dialog(const char *title, const char *label, char *fld, WORD fieldlen, char valid,
                        const char *const lines[], WORD nlines, WORD *ro)
{
    OBJECT o[16];
    TEDINFO t;
#ifdef XGEM_PC
    char tmpl[60], val[2];
    WORD i, n, y, r, W = (fieldlen > 20 ? fieldlen + 13 : 34) * cw;
#else
    char tmpl[16], val[2];
    WORD i, n, y, r, W = 34 * cw;
#endif
    memset(o, 0, sizeof o); memset(&t, 0, sizeof t);
    if (fieldlen == 11) strcpy(tmpl, "________.___");
    else { for (i = 0; i < fieldlen; i++) tmpl[i] = '_'; tmpl[fieldlen] = 0; }
    val[0] = valid; val[1] = 0;
    t.te_ptext = fld; t.te_ptmplt = tmpl; t.te_pvalid = val; t.te_font = 3;
    t.te_color = 0x1100; t.te_txtlen = fieldlen + 1; t.te_tmplen = (WORD)strlen(tmpl) + 1;
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, W, 4 * ch);
    o[0].ob_state = OS_OUTLINED;
    mk(o, 1, G_STRING, 0, (LONG)title, (W - (WORD)strlen(title) * cw) / 2, ch / 2, (WORD)strlen(title) * cw, ch);
    mk(o, 2, G_STRING, 0, (LONG)label, 2 * cw, 2 * ch, (WORD)strlen(label) * cw, ch);
    mk(o, 3, G_FTEXT, OF_EDITABLE, (LONG)&t, 10 * cw, 2 * ch, (WORD)strlen(tmpl) * cw, ch);
    n = 4; y = 3 * ch + ch / 2;
    for (i = 0; i < nlines && n < 12; i++, n++, y += ch) mk(o, n, G_STRING, 0, (LONG)lines[i], 2 * cw, y, 30 * cw, ch);
    if (ro) {
        y += ch / 2;
        mk(o, n, G_BUTTON, OF_SELECTABLE, (LONG)"Read only", 2 * cw, y, 11 * cw, ch + 2);
        if (*ro) o[n].ob_state = OS_SELECTED;
        n++; y += ch + 2;
    }
    y += ch;
    mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", W - 22 * cw, y, 9 * cw, ch + 2);
    mk(o, n + 1, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", W - 11 * cw, y, 9 * cw, ch + 2);
    o[0].ob_height = y + 2 * ch + 4;
    link_flat(o, n + 2);
    r = run_dialog(o, 3);
    if (ro) *ro = (o[n - 1].ob_state & OS_SELECTED) != 0;
    return r == n;
}

/* folders: how many items and bytes inside, all levels down */
static void tree_totals(const char *path, long *files, long *folders, long *bytes)
{
    XDTA dta, *old = XFgetdta();
    char pat[160], sub[160];
    long r;
    XFsetdta(&dta);
    strcpy(pat, path); strcat(pat, "\\*.*");
    for (r = Fsfirst(pat, 0x11); r == 0; r = Fsnext()) {
        if (dta.name[0] == '.') continue;
        if (dta.attrib & 0x10) {
            XDTA keep = dta;
            (*folders)++;
            if (strlen(path) < 140) {
                strcpy(sub, path); strcat(sub, "\\"); strcat(sub, dta.name);
                tree_totals(sub, files, folders, bytes);
            }
            XFsetdta(&dta);
            dta = keep;
        } else { (*files)++; *bytes += dta.length; }
    }
    XFsetdta(old);
}

#ifdef XGEM_PC
#define NAMEF 47                        /* what the dialog shows of a name; a longer one stays unless changed */
#define NAMEV 'X'
#else
#define NAMEF 11
#define NAMEV 'F'
#endif
static WORD info_entry(DWIN *w, ENT *e)
{
#ifdef XGEM_PC
    char fld[NAMEF + 1], newname[NAMEF + 1], shown[NAMEF + 1], lsize[40], ldate[40], lwhere[60], lcount[40], from[PL], to[PL], d[20];
#else
    char fld[14], newname[14], lsize[40], ldate[40], lwhere[40], lcount[40], from[160], to[160], d[20];
#endif
    const char *lines[4];
    WORD ro = (e->attr & 0x01) != 0, oldro = ro, isdir = (e->attr & 0x10) != 0, nl = 0;
#ifdef XGEM_PC
    strcpy(shown, e->lng); strcpy(fld, shown);
    strcpy(lwhere, "Folder: ");
    ln_path(w->path, from, sizeof from);
    if (strlen(from) > 48) strcpy(from + 46, "..");
    strcat(lwhere, from);
#else
    to_field(e->name, fld);
    strcpy(lwhere, "Folder: ");
    strncat(lwhere, w->path, 28);
#endif
    lines[nl++] = lwhere;
    if (isdir) {
        long files = 0, folders = 0, bytes = 0;
        strcpy(from, w->path); strcat(from, e->name);
        busy(1); tree_totals(from, &files, &folders, &bytes); busy(0);
        strcpy(lcount, "Items:  "); num_out(lcount, files); strcat(lcount, " files, ");
        num_out(lcount, folders); strcat(lcount, " folders");
        strcpy(lsize, "Size:   "); num_out(lsize, bytes); strcat(lsize, " bytes");
        lines[nl++] = lcount;
        lines[nl++] = lsize;
    } else {
        strcpy(lsize, "Size:   "); num_out(lsize, e->size); strcat(lsize, " bytes");
        lines[nl++] = lsize;
    }
    date_str(e->date, e->time, d);
    strcpy(ldate, "Date:   "); strcat(ldate, d);
    lines[nl++] = ldate;
    if (!info_dialog(isdir ? "FOLDER INFORMATION" : "ITEM INFORMATION", "Name:", fld, NAMEF, NAMEV,
                     lines, nl, isdir ? NULL : &ro))
        return 0;
#ifdef XGEM_PC
    strcpy(newname, fld);
    { WORD l = (WORD)strlen(newname); while (l > 0 && newname[l - 1] == ' ') newname[--l] = 0; }
#else
    from_field(fld, newname);
#endif
    strcpy(from, w->path); strcat(from, e->name);
#ifdef XGEM_PC
    if (newname[0] && strcmp(newname, shown)) {
        strcpy(to, w->path); strcat(to, newname);
        if (strpbrk(newname, "\\/:*?\"<>|") || ln_rename(from, to) < 0) {
#else
    if (newname[0] && strcmp(newname, e->name)) {
        strcpy(to, w->path); strcat(to, newname);
        if (Frename(0, from, to) < 0) {
#endif
            form_alert(1, "[1][Could not rename the item.|The name may already be|in use.][ OK ]");
            return 1;
        }
        strcpy(from, to);
    }
    if (!isdir && ro != oldro)
        Fattrib(from, 1, (short)((e->attr & ~0x01 & 0x27) | (ro ? 0x01 : 0)));
    return 1;
}

static void info_desk(WORD obj)
{
    DICON *dd = &di[obj - 1];
    char fld[14], lfree[40], ltype[40], lpath[40];
    const char *lines[3];
    WORD nl = 0;
    switch (dd->kind) {
    case DK_TRASH:   strcpy(ltype, "Type:   trash can"); lines[nl++] = ltype; break;
    case DK_PRINTER: strcpy(ltype, "Type:   printer"); lines[nl++] = ltype; break;
    case DK_FILE:
        strcpy(ltype, dd->path[strlen(dd->path) - 1] == '\\' ? "Type:   folder" :
                      is_prog(dd->path) ? "Type:   program" : "Type:   file");
        lines[nl++] = ltype;
        strcpy(lpath, "Path:   "); strncat(lpath, dd->path, 30);
        lines[nl++] = lpath;
        break;
    default: {
        _DISKINFO dfi;
        WORD k = dd->letter - 'A';
        strcpy(ltype, k < 2 ? "Type:   floppy drive " : "Type:   drive ");
        { char c[2]; c[0] = dd->letter; c[1] = 0; strcat(ltype, c); }
        lines[nl++] = ltype;
        busy(1);
        if (Dfree(&dfi, k + 1) == 0) {
            strcpy(lfree, "Free:   ");
            num_out(lfree, dfi.b_free * dfi.b_secsiz * dfi.b_clsiz / 1024);
            strcat(lfree, " KB of ");
            num_out(lfree, dfi.b_total * dfi.b_secsiz * dfi.b_clsiz / 1024);
            strcat(lfree, " KB");
            lines[nl++] = lfree;
        }
        busy(0);
    }
    }
    strncpy(fld, dd->label, 12); fld[12] = 0;
    if (!info_dialog(dd->kind == DK_DRIVE ? "DISK INFORMATION" : "ICON INFORMATION", "Label:",
                     fld, 12, 'X', lines, nl, NULL)) return;
    {   WORD i = (WORD)strlen(fld);
        while (i > 0 && fld[i - 1] == ' ') fld[--i] = 0;
    }
    strcpy(dd->label, fld);
    build_desktop();
    draw_desk_obj(obj);
}

static void show_info(DWIN *w)
{
    WORD i;
    if (sel_win == -1) {                       /* desktop icons */
        for (i = 1; i <= ndi; i++)
            if (desk[i].ob_state & OS_SELECTED) info_desk(i);
        return;
    }
    if (!w) return;
    for (i = 0; i < w->n; i++) if (w->e[i].sel && !info_entry(w, &w->e[i])) break;
    refresh(w);
}

/* ============================================================== clicks */
static int wait_drag(WORD mx, WORD my)
{
    WORD x, y, b, k;
    for (;;) {
        graf_mkstate(&x, &y, &b, &k);
        if (!(b & 1)) return 0;
        if (x - mx > 3 || mx - x > 3 || y - my > 3 || my - y > 3) return 1;
        evnt_multi(MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, NULL, 20, &x, &y, &b, &k, &k, &k);
    }
}

static int dk_is_dir(const DICON *d) { return d->kind == DK_FILE && d->path[strlen(d->path) - 1] == '\\'; }
static int dk_is_prog(const DICON *d) { return d->kind == DK_FILE && !dk_is_dir(d) && is_prog(d->path); }

/* window files dropped on an empty spot of the desktop: file icons */
static void make_shortcuts(DWIN *src, WORD x, WORD y)
{
    WORD i, k = 0;
    for (i = 0; i < src->n; i++) {
        ENT *e = &src->e[i];
        char p[160];
        WORD n;
        if (!e->sel) continue;
        strcpy(p, src->path); strcat(p, e->name);
        if (e->attr & 0x10) strcat(p, "\\");
        n = dadd(DK_FILE, icon_for(e), 0, e->name, p);
        if (n < 0) { form_alert(1, "[1][There is no room for more|icons on the desktop.][ OK ]"); break; }
        di[n].x = x - dx - ICW / 2 + k * 8; di[n].y = y - dy - IOBH / 2 + k * 8;
        if (di[n].x < 0) di[n].x = 0;
        if (di[n].y < 0) di[n].y = 0;
        k++;
    }
    build_desktop();
    redraw_desktop();
}

#ifdef XDESK_41
/* The selected files onto window h of another program: the drag and drop
 * protocol, with the names as a command line ("ARGS"). */
static int dd_get(WORD fd, void *b, long n)
{
    long m, got = 0;
    while (got < n) {
        m = 1L << fd;
        if (Fselect(4000, &m, 0L, 0L) <= 0) return 0;
        {
            long r = Fread(fd, n - got, (char *)b + got);
            if (r <= 0) return 0;
            got += r;
        }
    }
    return 1;
}

static void dd_send(DWIN *src, WORD h, WORD x, WORD y, WORD ks)
{
    static char pipe[] = "U:\\PIPE\\DRAGDROP.AA";
    WORD owner, a, b, c, i, m[8];
    long fd = -1, len = 0, old;
    char *args, *p, reply, types[32], head[64];

    wind_get(h, WF_OWNER, &owner, &a, &b, &c);
    if (owner == apid) return;
    args = Malloc((long)src->n * (strlen(src->path) + 20) * 2 + 16);
    if ((long)args <= 0) return;
    p = args;
    for (i = 0; i < src->n; i++)
        if (src->e[i].sel) {
            const char *f = src->path;
            WORD part;
            if (p > args) *p++ = ' ';
            for (part = 0; part < 2; part++, f = src->e[i].name)
                while (*f) *p++ = *f++;                     /* (8.3 names: nothing to quote) */
            if (src->e[i].attr & 0x10) *p++ = '\\';
        }
    *p = 0;
    len = p - args + 1;
    old = Psignal(13, 1L);                                  /* no SIGPIPE */
    for (i = 0; i < 26 * 26 && fd < 0; i++) {
        pipe[17] = 'A' + i / 26; pipe[18] = 'A' + i % 26;
        fd = Fcreate(pipe, 2);
    }
    if (fd >= 0) {
        graf_mouse(BUSYBEE, NULL);
        m[0] = 63; m[1] = apid; m[2] = 0; m[3] = h; m[4] = x; m[5] = y; m[6] = ks;
        m[7] = (WORD)(((UBYTE)pipe[17] << 8) | (UBYTE)pipe[18]);
        appl_write(owner, 16, m);
        if (dd_get(fd, &reply, 1) && reply == 0 && dd_get(fd, types, 32)) {
            WORD n;
            memcpy(head, "ARGS", 4);
            memcpy(head + 4, &len, 4);
            strcpy(head + 8, "Files");
            n = 8 + 6;
            strcpy(head + n, src->path[0] ? "FILES" : "");
            n += (WORD)strlen(head + n) + 1;
            if (Fwrite(fd, 2, &n) == 2 && Fwrite(fd, n, head) == n && dd_get(fd, &reply, 1) && reply == 0)
                Fwrite(fd, len, args);
        }
        Fclose(fd);
        graf_mouse(ARROW, NULL);
    }
    Psignal(13, old);
    Mfree(args);
}

/* something from another program onto one of our windows: thank you, no */
static void dd_refuse(const WORD *m)
{
    static char pipe[] = "U:\\PIPE\\DRAGDROP.AA";
    char no = 1;
    long fd;
    pipe[17] = (char)(m[7] >> 8); pipe[18] = (char)m[7];
    fd = Fopen(pipe, 2);
    if (fd < 0) return;
    Fwrite(fd, 1, &no);
    Fclose(fd);
}
#endif

static void drop(DWIN *src, WORD x, WORD y, WORD ks)
{
    WORD h = wind_find(x, y);
    int move = (ks & 4) != 0;              /* Control = move */
    if (h == 0) {
        WORD o = objc_find(desk, 0, 1, x, y);
        DICON *d = o > 0 ? &di[o - 1] : NULL;
        if (!d) { make_shortcuts(src, x, y); return; }
        if (o == trash_obj) { do_delete(src); return; }
        if (o == printer_obj) { print_sel(src); return; }
        if (d->kind == DK_DRIVE) {
            char p[4];
            p[0] = d->letter; p[1] = ':'; p[2] = '\\'; p[3] = 0;
            do_transfer(src, p, move);
        } else if (dk_is_dir(d)) do_transfer(src, d->path, move);
        else if (dk_is_prog(d)) {                  /* document onto a program */
            WORD i;
            for (i = 0; i < src->n; i++)
                if (src->e[i].sel) {
                    char doc[160];
                    strcpy(doc, src->path); strcat(doc, src->e[i].name);
                    launch_with(d->path, doc, 1);
                    break;
                }
        }
        return;
    }
    {
        DWIN *t = win_of(h);
        WORD o;
        char p[160];
#ifdef XDESK_41
        if (!t) { dd_send(src, h, x, y, ks); return; }     /* another program's */
#endif
        if (!t) return;
        strcpy(p, t->path);
        o = objc_find(t->ob, 0, 1, x, y);
        if (o > 0) {
            ENT *e = &t->e[t->map[o]];
            if ((e->attr & 0x10) && !(t == src && e->sel)) { strcat(p, e->name); strcat(p, "\\"); }
            else if (!(e->attr & 0x10) && is_prog(e->name) && !e->sel) {
                WORD i;
                char prog[160];
                strcpy(prog, t->path); strcat(prog, e->name);
                for (i = 0; i < src->n; i++)
                    if (src->e[i].sel) {
                        char doc[160];
                        strcpy(doc, src->path); strcat(doc, src->e[i].name);
                        launch_with(prog, doc, 1);
                        return;
                    }
            }
        }
        if (t == src && !strcmp(p, src->path)) return;
        do_transfer(src, p, move);
    }
}

static void desk_open(WORD o)
{
    DICON *d = &di[o - 1];
    char dir[128], nm[14];
    switch (d->kind) {
    case DK_DRIVE: {
        char p[4];
        p[0] = d->letter; p[1] = ':'; p[2] = '\\'; p[3] = 0;
        open_window(p);
        break;
    }
    case DK_TRASH:
        form_alert(1, "[1][Drag files onto the trash|can to delete them.][ OK ]");
        break;
    case DK_PRINTER:
        form_alert(1, "[1][Drag files onto the printer|to print them.][ OK ]");
        break;
    default:
        if (dk_is_dir(d)) { open_window(d->path); break; }
        split_path(d->path, dir, nm);
        if (is_prog(nm)) launch(dir, nm, -1);
        else open_doc(dir, nm);
    }
}

/* a desktop icon dragged somewhere */
static void desk_drag(WORD o, WORD ks)
{
    WORD ox, oy, nx, ny, x, y, b, k, h, t;
    DICON *d = &di[o - 1];
    objc_offset(desk, o, &ox, &oy);
    graf_mouse(FLAT_HAND, NULL);
    graf_dragbox(ICW, IOBH, ox, oy, dx, dy, dw, dh, &nx, &ny);
    graf_mkstate(&x, &y, &b, &k);
    graf_mouse(ARROW, NULL);
    h = wind_find(x, y);
    if (h) {                                   /* into a folder window */
        DWIN *w = win_of(h);
        if (w && d->kind == DK_FILE) transfer_path(d->path, w->path, (ks | k) & 4);
        else if (w && d->kind == DK_DRIVE)
            form_alert(1, "[1][Open the drive and copy|its files instead.][ OK ]");
        return;
    }
    t = objc_find(desk, 0, 1, x, y);
    if (t <= 0 || t == o) {                    /* empty spot: move the selected icons */
        WORD i, ddx = nx - ox, ddy = ny - oy;
        for (i = 1; i <= ndi; i++)
            if ((desk[i].ob_state & OS_SELECTED) || i == o) {
                di[i - 1].x += ddx; di[i - 1].y += ddy;
                if (di[i - 1].x < 0) di[i - 1].x = 0;
                if (di[i - 1].y < 0) di[i - 1].y = 0;
            }
        build_desktop();
        redraw_desktop();
        return;
    }
    if (t == trash_obj) {
        if (d->kind != DK_FILE) { form_alert(1, "[1][Use Remove Desktop Icon|to take this icon away.][ OK ]"); return; }
        switch (alertf(3, "[2][", d->label, "|Remove only the icon, or|delete the file itself?][Icon|Delete|Cancel]")) {
        case 2: {
            char p[160];
            WORD isdir = dk_is_dir(d);
            strcpy(p, d->path);
            if (isdir) p[strlen(p) - 1] = 0;
            busy(1); delete_tree(p, isdir); busy(0);
            refresh_path(NULL);
        }   /* fall through: the icon goes too */
        case 1: ddel(o - 1); build_desktop(); redraw_desktop(); break;
        }
        return;
    }
    if (t == printer_obj) {
        if (d->kind == DK_FILE && !dk_is_dir(d) &&
            alertf(1, "[2][Print ", d->label, "?][Print|Cancel]") == 1) print_file(d->path);
        return;
    }
    {
        DICON *dt = &di[t - 1];
        if (d->kind != DK_FILE) return;
        if (dt->kind == DK_DRIVE) {
            char p[4];
            p[0] = dt->letter; p[1] = ':'; p[2] = '\\'; p[3] = 0;
            transfer_path(d->path, p, (ks | k) & 4);
        } else if (dk_is_dir(dt)) transfer_path(d->path, dt->path, (ks | k) & 4);
        else if (dk_is_prog(dt) && !dk_is_dir(d)) launch_with(dt->path, d->path, 1);
    }
}

static void rubber_window(DWIN *w, WORD mx, WORD my)
{
    WORD rw, rh, i;
    graf_rubberbox(mx, my, 1, 1, &rw, &rh);
    for (i = 1; i <= w->nob; i++) {
        WORD ox, oy;
        objc_offset(w->ob, i, &ox, &oy);
        if (ox < mx + rw && ox + w->ob[i].ob_width > mx && oy < my + rh && oy + w->ob[i].ob_height > my)
            w->e[w->map[i]].sel = 1;
    }
    sel_win = (WORD)(w - win);
    layout(w); redraw_all(w);
}

static void rubber_desk(WORD mx, WORD my)
{
    WORD rw, rh, i;
    graf_rubberbox(mx, my, 1, 1, &rw, &rh);
    for (i = 1; i <= ndi; i++) {
        WORD ox, oy;
        objc_offset(desk, i, &ox, &oy);
        if (ox < mx + rw && ox + ICW > mx && oy < my + rh && oy + IOBH > my) {
            desk[i].ob_state |= OS_SELECTED;
            draw_desk_obj(i);
            sel_win = -1;
        }
    }
}

static void click(WORD mx, WORD my, WORD clicks, WORD ks)
{
    WORD h = wind_find(mx, my);
    if (h == 0) {
        WORD o = objc_find(desk, 0, 1, mx, my);
        if (o <= 0) {
            if (!(ks & 3)) clear_selection();
            if (wait_drag(mx, my)) rubber_desk(mx, my);
            return;
        }
        if (!(desk[o].ob_state & OS_SELECTED)) {
            if (!(ks & 3) || sel_win != -1) clear_selection();
            desk[o].ob_state |= OS_SELECTED; draw_desk_obj(o);
        } else if (ks & 3) {
            desk[o].ob_state &= ~OS_SELECTED; draw_desk_obj(o);
        }
        sel_win = -1;
        if (clicks == 2) {
            desk[o].ob_state &= ~OS_SELECTED; draw_desk_obj(o);
            desk_open(o);
            return;
        }
        if (wait_drag(mx, my)) desk_drag(o, ks);
        return;
    }
    {
        DWIN *w = win_of(h);
        WORD o;
        if (!w) return;
        o = objc_find(w->ob, 0, 1, mx, my);
        if (o <= 0) {
            if (!(ks & 3)) clear_selection();
            if (wait_drag(mx, my)) rubber_window(w, mx, my);
            return;
        }
        if (!w->e[w->map[o]].sel) {
            if (!(ks & 3) || sel_win != (WORD)(w - win)) clear_selection();
            w->e[w->map[o]].sel = 1;
        } else if (ks & 3) {
            w->e[w->map[o]].sel = 0;
        }
        sel_win = (WORD)(w - win);
        w->ob[o].ob_state = w->e[w->map[o]].sel ? OS_SELECTED : 0;
        {
            WORD ox, oy;
            objc_offset(w->ob, o, &ox, &oy);
            redraw(w, ox, oy, w->ob[o].ob_width, w->ob[o].ob_height);
        }
        if (clicks == 2) { open_entry(w, w->map[o], ks, -1); return; }
        if (wait_drag(mx, my)) {
            WORD ox, oy, nx, ny, x, y, b, k;
            objc_offset(w->ob, o, &ox, &oy);
            graf_mouse(FLAT_HAND, NULL);
            graf_dragbox(w->ob[o].ob_width, w->ob[o].ob_height, ox, oy, 0, dy, dx + dw, dh, &nx, &ny);
            graf_mkstate(&x, &y, &b, &k);
            graf_mouse(ARROW, NULL);
            drop(w, x, y, k);
        }
    }
}

/* ================================================================ menu */
static DWIN *top_dwin(void)
{
    WORD t;
    wind_get(0, WF_TOP, &t, NULL, NULL, NULL);
    return win_of(t);
}

static DWIN *selected_dwin(void)
{
    if (sel_win >= 0 && win[sel_win].used) return &win[sel_win];
    return top_dwin();
}

static WORD first_desk_sel(void)
{
    WORD i;
    for (i = 1; i <= ndi; i++) if (desk[i].ob_state & OS_SELECTED) return i;
    return 0;
}

/* ------------------------------------------------------------ About */
static void about_dialog(void)
{
    OBJECT o[9];
    static char mline[40];
    const char *l[6];
    long mch = Supexec(mch_full);
    l[0] = "XDesk"; l[1] = "the XGEM desktop";
    l[2] = "Multitasking, multi-workspace GEM";
    /* the machine it is running on (the _MCH cookie) */
    /* the version's machine; the ST version names the model it runs on */
    strcpy(mline, "for the Atari ");
#if defined(XGEM_FALCON)
    (void)mch;
    strcat(mline, "Falcon030");
#elif defined(XGEM_TT)
    (void)mch;
    strcat(mline, "TT030");
#else
    strcat(mline, mch == 0x00010010L ? "Mega STe" : mch == 0x00010000L ? "STe"
                : mch == 0x00010100L ? "STBook" : "ST");
#endif
    strcat(mline, ".");
    l[3] = mline;
    l[4] = "You want to get nuts? Let's get nuts!"; l[5] = "";
    WORD W = 42 * cw, i;
    memset(o, 0, sizeof o);
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, W, 10 * ch);
    o[0].ob_state = OS_OUTLINED;
    for (i = 0; i < 5; i++) {
        WORD len = (WORD)strlen(l[i]);
        mk(o, 1 + i, G_STRING, 0, (LONG)l[i], (W - len * cw) / 2, (i < 2 ? 1 + i : 2 + i) * ch, len * cw, ch);
    }
    mk(o, 6, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", (W - 10 * cw) / 2, 8 * ch, 10 * cw, ch + 2);
    o[0].ob_height = 10 * ch + 4;
    link_flat(o, 7);
    run_dialog(o, 0);
}

/* ----------------------------------------------------- Install Icon */
static const char *icon_names[IC_N] = { "Drive", "Floppy", "Folder", "File", "Program", "Trash", "Printer"
#ifdef XGEM_PC
    , "CD", "CD image"
#endif
    };

static WORD icon_choice(const char *title, WORD cur, char *label)
{
    OBJECT o[16];
    TEDINFO t;
    WORD i, n, W = 32 * cw, r, y;
    char tmpl[14], val[2] = "X";
    memset(o, 0, sizeof o); memset(&t, 0, sizeof t);
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, W, 4 * ch);
    o[0].ob_state = OS_OUTLINED;
    mk(o, 1, G_STRING, 0, (LONG)title, 2 * cw, ch / 2, (WORD)strlen(title) * cw, ch);
    n = 2; y = 2 * ch;
    for (i = 0; i < IC_N; i++, n++) {
        mk(o, n, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)icon_names[i],
           2 * cw + (i % 3) * 10 * cw, y + (i / 3) * (ch + 4), 9 * cw, ch + 2);
        if (i == cur) o[n].ob_state = OS_SELECTED;
    }
    y += ((IC_N + 2) / 3) * (ch + 4) + ch / 2;
    if (label) {
        strcpy(tmpl, "____________");
        t.te_ptext = label; t.te_ptmplt = tmpl; t.te_pvalid = val; t.te_font = 3;
        t.te_color = 0x1100; t.te_txtlen = 13; t.te_tmplen = 13;
        mk(o, n++, G_STRING, 0, (LONG)"Label:", 2 * cw, y, 6 * cw, ch);
        mk(o, n++, G_FTEXT, OF_EDITABLE, (LONG)&t, 9 * cw, y, 12 * cw, ch);
        y += 2 * ch;
    }
    mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"Install", W - 22 * cw, y, 9 * cw, ch + 2);
    mk(o, n + 1, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", W - 11 * cw, y, 9 * cw, ch + 2);
    o[0].ob_height = y + 2 * ch + 4;
    link_flat(o, n + 2);
    r = run_dialog(o, label ? n - 1 : 0);
    if (r != n) return -1;
    for (i = 0; i < IC_N; i++) if (o[2 + i].ob_state & OS_SELECTED) return i;
    return cur;
}

static void install_icon(void)
{
    WORD o = first_desk_sel();
    if (sel_win == -1 && o) {
        DICON *d = &di[o - 1];
        char lab[13];
        WORD ic;
        strcpy(lab, d->label);
        ic = icon_choice("Install desktop icon", d->icon, lab);
        if (ic < 0) return;
        d->icon = ic;
        strcpy(d->label, lab);
        build_desktop();
        draw_desk_obj(o);
        return;
    }
    {
        DWIN *w = selected_dwin();
        WORD i, k, ic;
        for (i = 0; w && i < w->n; i++) if (w->e[i].sel && !(w->e[i].attr & 0x10)) break;
        if (!w || i >= w->n || !ext_of(w->e[i].name)[0]) {
            form_alert(1, "[1][Select a desktop icon, or a|file whose type should get|its own icon.][ OK ]");
            return;
        }
        {
            char title[32];
            strcpy(title, "Icon for *."); strcat(title, ext_of(w->e[i].name)); strcat(title, " files");
            ic = icon_choice(title, icon_for(&w->e[i]), NULL);
        }
        if (ic < 0) return;
        for (k = 0; k < nexticon; k++) if (ext_eq(exticon[k].ext, ext_of(w->e[i].name))) break;
        if (k == nexticon) {
            if (nexticon >= MAXEXTICON) return;
            nexticon++;
        }
        strncpy(exticon[k].ext, ext_of(w->e[i].name), 3); exticon[k].ext[3] = 0;
        exticon[k].icon = ic;
        for (k = 0; k < MAXWIN; k++) if (win[k].used) { layout(&win[k]); redraw_all(&win[k]); }
    }
}

/* ---------------------------------------------- Install Application */
static void install_app(void)
{
    OBJECT o[20];
    TEDINFO te, tk;
    char prog[160], ext[4], fk[3], title[40];
    WORD i, r, a = -1, n;
    DWIN *w = selected_dwin();
    WORD dobj = first_desk_sel();
    prog[0] = 0;
    if (sel_win == -1 && dobj && dk_is_prog(&di[dobj - 1])) strcpy(prog, di[dobj - 1].path);
    else if (w) for (i = 0; i < w->n; i++)
        if (w->e[i].sel && is_prog(w->e[i].name)) { strcpy(prog, w->path); strcat(prog, w->e[i].name); break; }
    if (!prog[0]) { form_alert(1, "[1][Select a program first.][ OK ]"); return; }
    for (i = 0; i < napps; i++) if (!strcmp(apps[i].path, prog)) { a = i; break; }
    ext[0] = 0; fk[0] = 0;
    if (a >= 0) {
        strcpy(ext, apps[a].ext);
        if (apps[a].fkey) { fk[0] = 0; num_out(fk, apps[a].fkey); }
    }
    strcpy(title, "Install Application: "); strncat(title, name_of(prog), 12);
    memset(o, 0, sizeof o); memset(&te, 0, sizeof te); memset(&tk, 0, sizeof tk);
    te.te_ptext = ext; te.te_ptmplt = "___"; te.te_pvalid = "X"; te.te_font = 3;
    te.te_color = 0x1100; te.te_txtlen = 4; te.te_tmplen = 4;
    tk.te_ptext = fk; tk.te_ptmplt = "F__"; tk.te_pvalid = "9"; tk.te_font = 3;
    tk.te_color = 0x1100; tk.te_txtlen = 3; tk.te_tmplen = 4;
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, 40 * cw, 14 * ch);
    o[0].ob_state = OS_OUTLINED;
    mk(o, 1, G_STRING, 0, (LONG)title, 2 * cw, ch / 2, (WORD)strlen(title) * cw, ch);
    mk(o, 2, G_STRING, 0, (LONG)"Document type:", 2 * cw, 2 * ch, 14 * cw, ch);
    mk(o, 3, G_FTEXT, OF_EDITABLE, (LONG)&te, 18 * cw, 2 * ch, 3 * cw, ch);
    mk(o, 4, G_STRING, 0, (LONG)"Boot status:", 2 * cw, 4 * ch, 12 * cw, ch);
    mk(o, 5, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"Normal", 18 * cw, 4 * ch, 9 * cw, ch + 2);
    mk(o, 6, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"Auto", 28 * cw, 4 * ch, 9 * cw, ch + 2);
    o[a >= 0 && apps[a].autob ? 6 : 5].ob_state = OS_SELECTED;
    mk(o, 7, G_STRING, 0, (LONG)"Parameter:", 2 * cw, 6 * ch, 10 * cw, ch);
    mk(o, 8, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"File name", 18 * cw, 6 * ch, 9 * cw, ch + 2);
    mk(o, 9, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"Full path", 28 * cw, 6 * ch, 9 * cw, ch + 2);
    o[a >= 0 && !apps[a].fullpath ? 8 : 9].ob_state = OS_SELECTED;
    mk(o, 10, G_STRING, 0, (LONG)"Function key:", 2 * cw, 8 * ch, 13 * cw, ch);
    mk(o, 11, G_FTEXT, OF_EDITABLE, (LONG)&tk, 18 * cw, 8 * ch, 3 * cw, ch);
    mk(o, 12, G_STRING, 0, (LONG)"(1-10, empty for none)", 22 * cw, 8 * ch, 18 * cw, ch);
    n = 13;
    mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"Install", 2 * cw, 11 * ch, 9 * cw, ch + 2);
    mk(o, n + 1, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Remove", 15 * cw, 11 * ch, 9 * cw, ch + 2);
    mk(o, n + 2, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", 28 * cw, 11 * ch, 9 * cw, ch + 2);
    link_flat(o, n + 3);
    r = run_dialog(o, 3);
    if (r == n + 2) return;
    if (r == n + 1) {
        if (a >= 0) { memmove(&apps[a], &apps[a + 1], (napps - a - 1) * sizeof(APPI)); napps--; }
        return;
    }
    if (a < 0) {
        if (napps >= MAXAPPS) { form_alert(1, "[1][No more applications can|be installed.][ OK ]"); return; }
        a = napps++;
        memset(&apps[a], 0, sizeof(APPI));
        strcpy(apps[a].path, prog);
    }
    strncpy(apps[a].ext, ext, 3); apps[a].ext[3] = 0;
    apps[a].autob = (o[6].ob_state & OS_SELECTED) != 0;
    apps[a].fullpath = (o[9].ob_state & OS_SELECTED) != 0;
    apps[a].fkey = (WORD)num(fk);
    if (apps[a].fkey < 0 || apps[a].fkey > 10) apps[a].fkey = 0;
    if (apps[a].fkey)                           /* one program per key */
        for (i = 0; i < napps; i++) if (i != a && apps[i].fkey == apps[a].fkey) apps[i].fkey = 0;
}

static void launch_fkey(WORD k)
{
    WORD i;
    for (i = 0; i < napps; i++)
        if (apps[i].fkey == k) {
            char d[128], n[14];
            split_path(apps[i].path, d, n);
            launch(d, n, -1);
            return;
        }
}

/* ------------------------------------- Desktop Configuration: F-keys */
static void desk_config(void)
{
    OBJECT o[16];
    char lbl[10][28];
    WORD i, r;
    for (;;) {
        memset(o, 0, sizeof o);
        mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, 34 * cw, 16 * ch);
        o[0].ob_state = OS_OUTLINED;
        mk(o, 1, G_STRING, 0, (LONG)"Function keys (click to change)", 2 * cw, ch / 2, 31 * cw, ch);
        for (i = 0; i < 10; i++) {
            WORD k;
            strcpy(lbl[i], "F");
            num_out(lbl[i], i + 1);
            strcat(lbl[i], i < 9 ? ":  " : ": ");
            for (k = 0; k < napps; k++) if (apps[k].fkey == i + 1) break;
            strcat(lbl[i], k < napps ? name_of(apps[k].path) : "(none)");
            mk(o, 2 + i, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)lbl[i], 2 * cw, (2 + i) * (ch + 2), 30 * cw, ch + 1);
        }
        mk(o, 12, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", 24 * cw, 14 * (ch + 1) + 4, 8 * cw, ch + 2);
        o[0].ob_height = 14 * (ch + 1) + 4 + 2 * ch + 4;
        link_flat(o, 13);
        r = run_dialog(o, 0);
        if (r == 12 || r < 2) return;
        {
            static char fp[128] = "C:\\*.PRG", ff[14] = "";
            WORD button, key = r - 1, k, a;
            for (k = 0; k < napps; k++) if (apps[k].fkey == key) apps[k].fkey = 0;   /* cancel = clear */
            if (fsel_exinput(fp, ff, &button, "Program for this key") && button && ff[0]) {
                char full[160], *bs;
                strcpy(full, fp); bs = strrchr(full, '\\'); if (bs) bs[1] = 0; strcat(full, ff);
                for (a = 0; a < napps; a++) if (!strcmp(apps[a].path, full)) break;
                if (a == napps) {
                    if (napps >= MAXAPPS) continue;
                    memset(&apps[a], 0, sizeof(APPI));
                    strcpy(apps[a].path, full); apps[a].fullpath = 1;
                    napps++;
                }
                apps[a].fkey = key;
            }
        }
    }
}

/* -------------------------------------------------- Set Preferences */
static void prefs_dialog(void)
{
    OBJECT o[8];
    WORD r;
    memset(o, 0, sizeof o);
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, 34 * cw, 11 * ch);
    o[0].ob_state = OS_OUTLINED;
    mk(o, 1, G_STRING, 0, (LONG)"SET PREFERENCES", 9 * cw, ch / 2, 15 * cw, ch);
    mk(o, 2, G_BUTTON, OF_SELECTABLE, (LONG)"Confirm deletes", 2 * cw, 2 * ch, 30 * cw, ch + 2);
    mk(o, 3, G_BUTTON, OF_SELECTABLE, (LONG)"Confirm copies and moves", 2 * cw, 4 * ch, 30 * cw, ch + 2);
    mk(o, 4, G_BUTTON, OF_SELECTABLE, (LONG)"Ask before overwriting", 2 * cw, 6 * ch, 30 * cw, ch + 2);
    if (pref_confdel) o[2].ob_state = OS_SELECTED;
    if (pref_confcopy) o[3].ob_state = OS_SELECTED;
    if (pref_overwrite) o[4].ob_state = OS_SELECTED;
    mk(o, 5, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", 12 * cw, 8 * ch + 4, 9 * cw, ch + 2);
    mk(o, 6, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", 23 * cw, 8 * ch + 4, 9 * cw, ch + 2);
    link_flat(o, 7);
    r = run_dialog(o, 0);
    if (r != 5) return;
    pref_confdel = (o[2].ob_state & OS_SELECTED) != 0;
    pref_confcopy = (o[3].ob_state & OS_SELECTED) != 0;
    pref_overwrite = (o[4].ob_state & OS_SELECTED) != 0;
}

/* ------------------------------------------------ Set Color & Style */
static void color_dialog(void)
{
    OBJECT o[48];
    WORD ncol = planes >= 4 ? 16 : 1 << planes, i, n, r, dc = desk_col, dp = desk_pat, wc = win_col, base_dc, base_dp, base_wc;
    if (ncol > 16) ncol = 16;
    for (;;) {
        memset(o, 0, sizeof o);
        mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, 36 * cw, 15 * ch);
        o[0].ob_state = OS_OUTLINED;
        mk(o, 1, G_STRING, 0, (LONG)"Desktop colour", 2 * cw, ch / 2, 14 * cw, ch);
        n = 2; base_dc = n;
        for (i = 0; i < ncol; i++, n++) {
            mk(o, n, G_BOX, OF_TOUCHEXIT, 0x00FF1170L | i, 2 * cw + i * 2 * cw, 2 * ch, 2 * cw - 2, ch + 2);
            if (i == dc) o[n].ob_state = OS_OUTLINED;
        }
        mk(o, n++, G_STRING, 0, (LONG)"Desktop pattern", 2 * cw, 4 * ch, 15 * cw, ch);
        base_dp = n;
        for (i = 1; i <= 7; i++, n++) {
            mk(o, n, G_BOX, OF_TOUCHEXIT, 0x00FF1100L | (i << 4) | (dc & 15), 2 * cw + (i - 1) * 4 * cw, 5 * ch + 2, 3 * cw, 2 * ch);
            if (i == dp) o[n].ob_state = OS_OUTLINED;
        }
        mk(o, n++, G_STRING, 0, (LONG)"Window background", 2 * cw, 8 * ch, 17 * cw, ch);
        base_wc = n;
        for (i = 0; i < ncol; i++, n++) {
            mk(o, n, G_BOX, OF_TOUCHEXIT, 0x00FF1170L | i, 2 * cw + i * 2 * cw, 9 * ch + 2, 2 * cw - 2, ch + 2);
            if (i == wc) o[n].ob_state = OS_OUTLINED;
        }
        mk(o, n, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", 14 * cw, 12 * ch, 9 * cw, ch + 2);
        mk(o, n + 1, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", 25 * cw, 12 * ch, 9 * cw, ch + 2);
        link_flat(o, n + 2);
        r = run_dialog(o, 0);
        if (r == n + 1) return;
        if (r == n) break;
        if (r >= base_dc && r < base_dc + ncol) dc = r - base_dc;
        else if (r >= base_dp && r < base_dp + 7) dp = r - base_dp + 1;
        else if (r >= base_wc && r < base_wc + ncol) wc = r - base_wc;
    }
    desk_col = dc; desk_pat = dp; win_col = wc;
    build_desktop();
    redraw_desktop();
    for (i = 0; i < MAXWIN; i++) if (win[i].used) redraw_all(&win[i]);
}

/* ---------------------------------------------------------- Set Video
 * XGEM never changes the resolution under running programs: a new
 * workspace opens in the chosen mode instead. */
#ifdef XDESK_41
/* Options > Menu Shortcuts: through the items with the arrows, a letter for
 * each, or none */
static void keys_dialog(void)
{
    static const char *const mname[4] = { "", "File", "View", "Options" };
    static WORD m = 1, i;
    OBJECT o[12];
    TEDINFO t;
    char old[4][MAXMI], key[2], name[44];
    WORD r, n, W = 38 * cw;
    memcpy(old, mk_key, sizeof old);
    for (;;) {
        mk_default(mk_orig[m][i], &n);
        strcpy(name, mname[m]); strcat(name, ":");
        r = (WORD)strlen(name);
        memcpy(name + r, mk_orig[m][i] + 1, n - 1);      /* (one of its two spaces) */
        name[r + n - 1] = 0;
        key[0] = mk_key[m][i]; key[1] = 0;
        memset(o, 0, sizeof o); memset(&t, 0, sizeof t);
        t.te_ptext = key; t.te_ptmplt = "Control + _"; t.te_pvalid = "A"; t.te_font = 3;
        t.te_color = 0x1180; t.te_txtlen = 2; t.te_tmplen = 12;
        mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, W, 10 * ch);
        o[0].ob_state = OS_OUTLINED;
        mk(o, 1, G_STRING, 0, (LONG)"MENU SHORTCUTS", 12 * cw, ch / 2, 14 * cw, ch);
        mk(o, 2, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"\x04", 2 * cw, 2 * ch + ch / 2, 3 * cw, ch + 2);
        mk(o, 3, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"\x03", W - 5 * cw, 2 * ch + ch / 2, 3 * cw, ch + 2);
        mk(o, 4, G_STRING, 0, (LONG)name, 6 * cw, 2 * ch + ch / 2 + 1, 26 * cw, ch);
        mk(o, 5, G_FTEXT, OF_EDITABLE, (LONG)&t, 6 * cw, 4 * ch + ch / 2, 11 * cw, ch);
        mk(o, 6, G_STRING, 0, (LONG)"(empty: none)", 19 * cw, 4 * ch + ch / 2, 13 * cw, ch);
        mk(o, 7, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Defaults", 2 * cw, 7 * ch, 10 * cw, ch + 4);
        mk(o, 8, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", 14 * cw, 7 * ch, 10 * cw, ch + 4);
        mk(o, 9, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"OK", 26 * cw, 7 * ch, 10 * cw, ch + 4);
        o[0].ob_height = 9 * ch;
        link_flat(o, 10);
        r = run_dialog(o, 5);
        if (r == 8) { memcpy(mk_key, old, sizeof old); break; }
        if (r == 7) { mk_defaults(); continue; }
        if (key[0] != mk_key[m][i]) mk_assign(m, i, key[0]);
        if (r == 9) break;
        do {
            i += r == 3 ? 1 : -1;
            if (i < 0) {
                if (--m < 1) m = 3;
                for (i = 0; mk_orig[m][i + 1]; i++) ;
            } else if (!mk_orig[m][i]) { i = 0; if (++m > 3) m = 1; }
        } while (mk_orig[m][i][0] == '-');
    }
    mk_texts();
}
#endif

static void video_dialog(void)
{
    WORD ws;
#ifdef XGEM_PC
    for_video = 1;
#endif
    ws = choose_workspace();
#ifdef XGEM_PC
    for_video = 0;
#endif
    if (ws >= 0 && ws != myws) xg_wsswitch(ws);
}

/* -------------------------------------------------------- File > Search */
static int search_stop;

static void reveal(const char *dir, const char *name)
{
    DWIN *w = top_dwin();
    WORD i;
    if (!w) { open_window(dir); w = top_dwin(); }
    else if (strcmp(w->path, dir)) { strcpy(w->path, dir); w->top = 0; refresh(w); }
    if (!w) return;
    for (i = 0; i < w->n; i++) {
        w->e[i].sel = !strcmp(w->e[i].name, name);
        if (w->e[i].sel) {
            WORD row = i / (w->cols ? w->cols : 1);
            if (row < w->top || row >= w->top + w->rows) w->top = row;
        }
    }
    sel_win = (WORD)(w - win);
    layout(w); redraw_all(w);
}

#ifdef XGEM_PC
static void search_dir(const char *dir, const char *pat, WORD *found)
{
    LDIR *d = Malloc(sizeof *d);
    if ((long)d <= 0) return;
    for (ld_open(d, dir); !search_stop && ld_next(d); ) {
        if (wmatch(pat, d->l) || wmatch(pat, d->s)) {
            (*found)++;
            busy(0);
            reveal(dir, d->s);
            if (alertf(1, "[2][Found ", CUT(d->l), "][ Next | Stop ]") != 1) search_stop = 1;
            busy(1);
        }
        if ((d->attr & 0x10) && strlen(dir) < 110 && !search_stop) {
            char sub[160];
            strcpy(sub, dir); strcat(sub, d->s); strcat(sub, "\\");
            search_dir(sub, pat, found);
        }
    }
    ld_close(d);
    Mfree(d);
}

#else
static void search_dir(const char *dir, const char *pat, WORD *found)
{
    XDTA dta, *old = XFgetdta();
    char p[160];
    long r;
    XFsetdta(&dta);
    strcpy(p, dir); strcat(p, "*.*");
    for (r = Fsfirst(p, 0x11); r == 0 && !search_stop; r = Fsnext()) {
        XDTA keep = dta;
        if (dta.name[0] == '.') continue;
        if (wmatch(pat, dta.name)) {
            (*found)++;
            XFsetdta(old);
            busy(0);
            reveal(dir, dta.name);
            if (alertf(1, "[2][Found ", dta.name, "][ Next | Stop ]") != 1) search_stop = 1;
            busy(1);
            XFsetdta(&dta);
        }
        if ((dta.attrib & 0x10) && strlen(dir) < 110 && !search_stop) {
            char sub[160];
            strcpy(sub, dir); strcat(sub, dta.name); strcat(sub, "\\");
            search_dir(sub, pat, found);
            XFsetdta(&dta);
        }
        dta = keep;
    }
    XFsetdta(old);
}

#endif

#ifdef XGEM_PC
#define SEARCHL 30
#else
#define SEARCHL 12
#endif
static void do_search(void)
{
    static char pat[SEARCHL + 2] = "*.*";
    char root[128];
    WORD found = 0, o = first_desk_sel();
    DWIN *w = top_dwin();
    if (!ask_string("Search for (* and ? allowed):", pat, SEARCHL, 'X')) return;
    if (sel_win == -1 && o && di[o - 1].kind == DK_DRIVE) {
        root[0] = di[o - 1].letter; root[1] = ':'; root[2] = '\\'; root[3] = 0;
    } else if (w) strcpy(root, w->path);
    else strcpy(root, "C:\\");
    search_stop = 0;
    busy(1);
    search_dir(root, pat, &found);
    busy(0);
    if (!found) alertf(1, "[1][No file matching ", pat, " was|found.][ OK ]");
}

/* --------------------------------------------------------- File > Format */
static void do_format(void)
{
    OBJECT o[12];
    TEDINFO t;
    char label[12] = "", tmpl[] = "________.___";
    WORD r, drive, sides, trk, sd, spt = 9, err = 0;
    char *buf;
    memset(o, 0, sizeof o); memset(&t, 0, sizeof t);
    t.te_ptext = label; t.te_ptmplt = tmpl; t.te_pvalid = "F"; t.te_font = 3;
    t.te_color = 0x1100; t.te_txtlen = 12; t.te_tmplen = 13;
    mk(o, 0, G_BOX, 0, 0x00021100L, 0, 0, 34 * cw, 12 * ch);
    o[0].ob_state = OS_OUTLINED;
    mk(o, 1, G_STRING, 0, (LONG)"FORMAT FLOPPY DISK", 8 * cw, ch / 2, 18 * cw, ch);
    mk(o, 2, G_STRING, 0, (LONG)"Drive:", 2 * cw, 2 * ch, 6 * cw, ch);
    mk(o, 3, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"A", 12 * cw, 2 * ch, 5 * cw, ch + 2);
    mk(o, 4, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"B", 18 * cw, 2 * ch, 5 * cw, ch + 2);
    o[3].ob_state = OS_SELECTED;
    mk(o, 5, G_STRING, 0, (LONG)"Sides:", 2 * cw, 4 * ch, 6 * cw, ch);
    mk(o, 6, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"Single", 12 * cw, 4 * ch, 9 * cw, ch + 2);
    mk(o, 7, G_BUTTON, OF_SELECTABLE | OF_RBUTTON, (LONG)"Double", 22 * cw, 4 * ch, 9 * cw, ch + 2);
    o[7].ob_state = OS_SELECTED;
    mk(o, 8, G_STRING, 0, (LONG)"Label:", 2 * cw, 6 * ch, 6 * cw, ch);
    mk(o, 9, G_FTEXT, OF_EDITABLE, (LONG)&t, 12 * cw, 6 * ch, 12 * cw, ch);
    mk(o, 10, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT, (LONG)"Format", 12 * cw, 9 * ch, 9 * cw, ch + 2);
    mk(o, 11, G_BUTTON, OF_SELECTABLE | OF_EXIT, (LONG)"Cancel", 23 * cw, 9 * ch, 9 * cw, ch + 2);
    link_flat(o, 12);
    r = run_dialog(o, 9);
    if (r != 10) return;
    drive = (o[4].ob_state & OS_SELECTED) ? 1 : 0;
    sides = (o[6].ob_state & OS_SELECTED) ? 1 : 2;
    if (alertf(2, "[3][Formatting erases everything|on the disk in drive ", drive ? "B" : "A", ".][Format|Cancel]") != 1) return;
    buf = Malloc(12000L);
    if ((long)buf <= 0) { form_alert(1, "[1][Not enough memory to format.][ OK ]"); return; }
    busy(1);
    for (trk = 0; trk < 80 && !err; trk++)
        for (sd = 0; sd < sides && !err; sd++)
            if (Flopfmt(buf, 0L, drive, spt, trk, sd, 1, 0x87654321L, 0xE5E5) != 0) err = 1;
    if (!err) {
        /* boot sector with a BPB for 80 tracks, then empty FATs and root */
        WORD spf, nfat, ndir, first, s;
        memset(buf, 0, 512);
        Protobt(buf, 0x01000000L, sides == 2 ? 3 : 2, 0);
        if (Flopwr(buf, 0L, drive, 1, 0, 0, 1) != 0) err = 1;
        spf = (UBYTE)buf[0x16] | ((UBYTE)buf[0x17] << 8);
        nfat = (UBYTE)buf[0x10];
        ndir = (WORD)((((UBYTE)buf[0x11] | ((UBYTE)buf[0x12] << 8)) * 32 + 511) / 512);
        first = 2;
        for (s = 0; s < nfat * spf + ndir && !err; s++) {
            WORD abs = first + s - 1, sec = abs % spt + 1, side = (abs / spt) % sides, tr = abs / spt / sides;
            memset(buf + 512, 0, 512);
            if (s % spf == 0 && s < nfat * spf) {          /* first sector of each FAT */
                buf[512] = (char)0xF7; buf[513] = (char)0xFF; buf[514] = (char)0xFF;
            }
            if (Flopwr(buf + 512, 0L, drive, sec, tr, side, 1) != 0) err = 1;
        }
    }
    busy(0);
    Mfree(buf);
    if (err) { form_alert(1, "[1][The disk could not be|formatted.][ OK ]"); return; }
    if (label[0]) {
        char path[20], nm[14];
        long fd;
        from_field(label, nm);
        path[0] = drive ? 'B' : 'A'; path[1] = ':'; path[2] = '\\'; path[3] = 0;
        strcat(path, nm);
        fd = Fcreate(path, 8);                         /* volume label */
        if (fd >= 0) Fclose((short)fd);
    }
    form_alert(1, "[1][The disk has been formatted.][ OK ]");
}

/* --------------------------------------------------------- View extras */
static void size_to_fit(DWIN *w)
{
    WORD x, y, ww, hh, cx, cy, cw2, ch2, need, rows;
    if (!w) return;
    wind_get(w->h, WF_WORKXYWH, &x, &y, &ww, &hh);
    if (w->textmode) { ww = 42 * cw; need = (w->n ? w->n : 1) * (ch + 2) + 2; }
    else {
        WORD cols = ww / ICW;
        if (cols < 1) cols = 1;
        if (cols > w->n && w->n) cols = w->n;
        ww = cols * ICW;
        rows = (w->n + cols - 1) / cols;
        need = (rows ? rows : 1) * ICH + 4;
    }
    hh = need;
    if (y + hh > dy + dh - 4) hh = dy + dh - 4 - y;
    wind_calc(0, NAME | CLOSER | FULLER | MOVER | INFO | SIZER | UPARROW | DNARROW | VSLIDE,
              x, y, ww, hh, &cx, &cy, &cw2, &ch2);
    if (cx + cw2 > dx + dw) cw2 = dx + dw - cx;
    wind_set(w->h, WF_CURRXYWH, cx, cy, cw2, ch2);
    w->top = 0;
    layout(w); redraw_all(w);
}

static void file_mask(void)
{
    DWIN *w = top_dwin();
    char m[14];
    strcpy(m, w ? w->mask : def_mask);
    if (!ask_string("Show files matching:", m, 12, 'X')) return;
    if (!m[0]) strcpy(m, "*.*");
    if (w) { strcpy(w->mask, m); w->top = 0; refresh(w); }
    else strcpy(def_mask, m);
}

/* ------------------------------------------------------------ menu */
#ifdef XGEM_PC
#define WALL_MASK "C:\\XGEM\\*.*"
#define WALL_WHAT "A picture: BMP or Degas"
#define WALL_NOT "[1][That file is neither a BMP of|24 bits a pixel nor a Degas|picture (.PI1 .PI2 .PI3).][ OK ]"
#else
#define WALL_MASK "C:\\*.PI?"
#define WALL_WHAT "Choose a Degas picture"
#define WALL_NOT "[1][That file is not an|uncompressed Degas picture|(.PI1 .PI2 .PI3).][ OK ]"
#endif

static void menu_select(WORD title, WORD item)
{
    DWIN *w = top_dwin();
    WORD i;
    if (item == mi_about) about_dialog();
    else if (item == mi_file + F_OPEN) {
        DWIN *s = selected_dwin();
        WORD o = first_desk_sel();
        if (sel_win == -1 && o) desk_open(o);
        else for (i = 0; s && i < s->n; i++) if (s->e[i].sel) { open_entry(s, i, 0, -1); break; }
    } else if (item == mi_file + F_INFO) show_info(selected_dwin());
    else if (item == mi_file + F_NEWF && w) {
#ifdef XGEM_PC
        char name[40], p[200];
        name[0] = 0;
        if (ask_string("New folder name:", name, 36, 'X')) {
            strcpy(p, w->path); strcat(p, name);
            if (strpbrk(name, "\\/:*?\"<>|") || ln_mkdir(p) < 0)
#else
        char name[14], p[160];
        name[0] = 0;
        if (ask_string("New folder name:", name, 12, 'F')) {
            strcpy(p, w->path); strcat(p, name);
            if (Dcreate(p) < 0)
#endif
                form_alert(1, "[1][Could not create|the folder.][ OK ]");
            refresh(w);
        }
    } else if (item == mi_file + F_SEARCH) do_search();
    else if (item == mi_file + F_RUNWS) {
        DWIN *s = selected_dwin();
        for (i = 0; s && i < s->n; i++)
            if (s->e[i].sel && !(s->e[i].attr & 0x10)) {
                WORD ws = choose_workspace();
                if (ws >= 0) launch(s->path, s->e[i].name, ws);
                break;
            }
        if (!s || i >= s->n) form_alert(1, "[1][Select a program first.][ OK ]");
    } else if (item == mi_file + F_START) {
        static char sp_path[128] = "C:\\*.*", sp_file[14] = "";
        WORD button;
        if (fsel_exinput(sp_path, sp_file, &button, "Start program") && button && sp_file[0]) {
            char dir[128], *bs;
            WORD ws;
            strcpy(dir, sp_path);
            bs = strrchr(dir, '\\');
            if (bs) bs[1] = 0;
            ws = choose_workspace();
            if (ws >= 0) launch(dir, sp_file, ws);
            /* the next time: the same folder, and no name in the way */
            if (strlen(dir) < sizeof sp_path - 4) strcat(strcpy(sp_path, dir), "*.*");
            sp_file[0] = 0;
        }
    } else if (item == mi_file + F_CLOSE && w) {
        if (strlen(w->path) > 3) {
            char *p = w->path + strlen(w->path) - 2;
            while (p > w->path && *p != '\\') p--;
            p[1] = 0;
            refresh(w);
        } else close_window(w);
    } else if (item == mi_file + F_CLOSEW && w) close_window(w);
#ifdef XDESK_41
    else if (item == mi_file + F_BOTTOP) {          /* the lowest of the desktop's own */
        WORD h, own, open, above, below;
        wind_get(0, WF_BOTTOM, &h, NULL, NULL, NULL);
        while (h > 0 && !win_of(h)) {
            wind_get(h, WF_OWNER, &own, &open, &above, &below);
            h = above;
        }
        if (h > 0) wind_set(h, WF_TOP, 0, 0, 0, 0);
    }
#endif
    else if (item == mi_file + F_SELALL) {
        DWIN *s = selected_dwin();
        if (s) { for (i = 0; i < s->n; i++) s->e[i].sel = 1; sel_win = (WORD)(s - win); layout(s); redraw_all(s); }
    } else if (item == mi_file + F_DELETE) do_delete(selected_dwin());
    else if (item == mi_file + F_FORMAT) do_format();
    else if (item == mi_file + F_QUIT) {
        if (form_alert(2, "[2][Quit XDesk? Programs on|this workspace keep running.][Quit|Cancel]") == 1) quit = 1;
    } else if (item == mi_view + V_ICONS || item == mi_view + V_TEXT) {
        textmode_default = (item == mi_view + V_TEXT);
        if (w) { w->textmode = textmode_default; w->top = 0; layout(w); redraw_all(w); }
    } else if (item >= mi_view + V_NAME && item <= mi_view + V_NOSORT) {
        sortmode = item - (mi_view + V_NAME);
        for (i = 0; i < MAXWIN; i++) if (win[i].used) refresh(&win[i]);
    } else if (item == mi_view + V_FIT) size_to_fit(w);
    else if (item == mi_view + V_MASK) file_mask();
    else if (item == mi_opt + O_INSICON) install_icon();
    else if (item == mi_opt + O_INSAPP) install_app();
    else if (item == mi_opt + O_INSDEV) {
        drv_removed = 0;
        desk_fill();
        build_desktop();
        redraw_desktop();
    } else if (item == mi_opt + O_REMICON) {
        WORD any = 0;
        for (i = ndi; i >= 1; i--) {
            DICON *d = &di[i - 1];
            if (!(desk[i].ob_state & OS_SELECTED)) continue;
            if (d->kind == DK_DRIVE) drv_removed |= 1L << (d->letter - 'A');
            if (d->kind == DK_TRASH) drv_removed |= DR_TRASH;
            if (d->kind == DK_PRINTER) drv_removed |= DR_PRINTER;
            ddel(i - 1);
            any = 1;
        }
        if (!any) form_alert(1, "[1][Select the desktop icons|to remove first.][ OK ]");
        sel_win = -2;
        build_desktop();
        redraw_desktop();
    } else if (item == mi_opt + O_CONFIG) desk_config();
    else if (item == mi_opt + O_PREFS) prefs_dialog();
    else if (item == mi_opt + O_COLOR) color_dialog();
    else if (item == mi_opt + O_VIDEO) video_dialog();
#ifdef XDESK_41
    else if (item == mi_opt + O_KEYS) keys_dialog();
#endif
    else if (item == mi_opt + O_SAVE) {
        busy(1);
        i = save_inf(INF_PATH);
        busy(0);
        if (!i) form_alert(1, "[1][The desktop could not be|saved to C:\\XGEM\\XDESK.INF.][ OK ]");
    } else if (item == mi_opt + O_READ) {
        static char ip[128] = "C:\\XGEM\\*.INF", inf[14] = "XDESK.INF";
        WORD button;
        if (fsel_exinput(ip, inf, &button, "Read desktop file") && button && inf[0]) {
            char full[160], *bs;
            strcpy(full, ip); bs = strrchr(full, '\\'); if (bs) bs[1] = 0; strcat(full, inf);
            if (!load_inf(full)) form_alert(1, "[1][That file could not be read.][ OK ]");
            else {
#ifdef XDESK_41
                mk_texts();
#endif
                desk_fill();
                build_desktop();
                redraw_desktop();
                for (i = 0; i < MAXWIN; i++) if (win[i].used) refresh(&win[i]);
            }
        }
    } else if (item == mi_opt + O_PRINT) {
        if (form_alert(1, "[2][Print the screen?][Print|Cancel]") == 1) Scrdmp();
    } else if (item == mi_opt + O_BLIT) {
        WORD p;
        xg_blitter(!xg_blitter(-1, &p), &p);
    } else if (item == mi_opt + O_PAL) palette_dialog();
    else if (item == mi_opt + O_WALL) {
        static char wp_path[128] = WALL_MASK, wp_file[14] = "";
        WORD button;
        if (fsel_exinput(wp_path, wp_file, &button, WALL_WHAT) && button && wp_file[0]) {
            char full[160], *bs;
            strcpy(full, wp_path);
            bs = strrchr(full, '\\');
            if (bs) bs[1] = 0;
            strcat(full, wp_file);
            busy(1);
            if (!xg_wallpaper(myws, full))
                form_alert(1, WALL_NOT);
            busy(0);
        }
    }
    else if (item == mi_opt + O_NOWALL) xg_wallpaper(myws, NULL);
    else if (item == mi_opt + O_REFR) for (i = 0; i < MAXWIN; i++) if (win[i].used) refresh(&win[i]);
    menu_tnormal(menu, title, 1);
    update_menu();
}

/* ============================================================ messages */
static void message(WORD *m)
{
    DWIN *w = win_of(m[3]);
    switch (m[0]) {
    case MN_SELECTED: menu_select(m[3], m[4]); break;
    case WM_REDRAW: if (w) redraw(w, m[4], m[5], m[6], m[7]); break;
    case WM_TOPPED: if (w) wind_set(w->h, WF_TOP, 0, 0, 0, 0); break;
    case WM_CLOSED:
        if (w) {
            if (strlen(w->path) > 3) {
                char *p = w->path + strlen(w->path) - 2;
                while (p > w->path && *p != '\\') p--;
                p[1] = 0;
                refresh(w);
            } else close_window(w);
        }
        break;
    case WM_FULLED:
        if (w) {
            WORD x, y, ww, hh, fx, fy, fw, fh;
            wind_get(w->h, WF_CURRXYWH, &x, &y, &ww, &hh);
            wind_get(w->h, WF_FULLXYWH, &fx, &fy, &fw, &fh);
            if (x == fx && y == fy && ww == fw && hh == fh) wind_get(w->h, WF_PREVXYWH, &fx, &fy, &fw, &fh);
            wind_set(w->h, WF_CURRXYWH, fx, fy, fw, fh);
            layout(w); redraw_all(w);
        }
        break;
    case WM_SIZED: case WM_MOVED:
        if (w) {
            WORD ow, oh, x, y;
            wind_get(w->h, WF_WORKXYWH, &x, &y, &ow, &oh);
            wind_set(w->h, WF_CURRXYWH, m[4], m[5], m[6], m[7]);
            layout(w);
            if (m[0] == WM_SIZED) redraw_all(w);
        }
        break;
    case WM_ARROWED: case WM_VSLID:
        if (w) {
            WORD total = (w->n + w->cols - 1) / w->cols, maxtop = total > w->rows ? total - w->rows : 0;
            WORD old = w->top;
            if (m[0] == WM_VSLID) w->top = (WORD)((long)m[4] * maxtop / 1000);
            else switch (m[4]) {
                case WA_UPPAGE: w->top -= w->rows; break;
                case WA_DNPAGE: w->top += w->rows; break;
                case WA_UPLINE: w->top--; break;
                case WA_DNLINE: w->top++; break;
            }
            if (w->top > maxtop) w->top = maxtop;
            if (w->top < 0) w->top = 0;
            if (w->top != old) { layout(w); redraw_all(w); }
        }
        break;
    case AP_TERM: quit = 1; break;
#ifdef XDESK_41
    case 72: {                              /* SH_WDRAW: files on drive m[3] (-1: any) changed */
        WORD i;
#ifdef XGEM_PC
        WORD had = ndi;                     /* a disc image went in or out: an icon changes, or a drive is new */
        desk_scan();
        if (cd_icon() || ndi != had) { build_desktop(); redraw_desktop(); }
#endif
        for (i = 0; i < MAXWIN; i++)
            if (win[i].used && (m[3] < 0 || (win[i].path[0] & ~0x20) == 'A' + m[3])) refresh(&win[i]);
        break;
    }
    case 63: dd_refuse(m); break;           /* AP_DRAGDROP */
#endif
    case CH_EXIT: {
        WORD i;
        for (i = 0; i < MAXWIN; i++) if (win[i].used) refresh(&win[i]);
        break;
    }
    case XM_THEME: {                         /* the workspace's theme changed */
        WORD i;
        get_theme();
        build_icons();
        build_desktop();
        redraw_desktop();
        for (i = 0; i < MAXWIN; i++) if (win[i].used) { layout(&win[i]); redraw_all(&win[i]); }
        break;
    }
    }
}

/* Alt+letter opens a drive window (scan codes of the letter keys A..Z) */
static const UBYTE drive_scan[26] = { 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23,
                                      0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19,
                                      0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C };

static void key(WORD kr, WORD ks)
{
    WORD asc = kr & 0xFF, scan = (kr >> 8) & 0xFF, i;
    DWIN *w = top_dwin();
#ifdef XDESK_41
    if ((ks & 4) && asc >= 1 && asc <= 26) {
        const WORD first[4] = { 0, mi_file, mi_view, mi_opt };
        WORD m;
        for (m = 1; m < 4; m++)
            for (i = 0; mk_orig[m][i]; i++)
                if (mk_key[m][i] == 'A' + asc - 1) {
                    if (!(menu[first[m] + i].ob_state & OS_DISABLED)) menu_select(T_DESK + m, first[m] + i);
                    return;
                }
    }
#else
    if (ks & 4) {
        switch (asc) {
        case 1:  menu_select(T_FILE, mi_file + F_SELALL); return;   /* ^A */
        case 6:  menu_select(T_FILE, mi_file + F_SEARCH); return;   /* ^F */
        case 9:  menu_select(T_FILE, mi_file + F_INFO); return;     /* ^I */
        case 14: menu_select(T_FILE, mi_file + F_NEWF); return;     /* ^N */
        case 15: menu_select(T_FILE, mi_file + F_OPEN); return;     /* ^O */
        case 17: menu_select(T_FILE, mi_file + F_QUIT); return;     /* ^Q */
        case 21: menu_select(T_FILE, mi_file + F_CLOSE); return;    /* ^U */
        case 23: if (w) close_window(w); return;                    /* ^W */
        }
    }
#endif
    if ((ks & 8) && !(ks & 4)) {
        long map = Drvmap();
        for (i = 0; i < 26; i++)
            if (drive_scan[i] == scan && (map & (1L << i))) {
                char p[4];
                p[0] = (char)('A' + i); p[1] = ':'; p[2] = '\\'; p[3] = 0;
                open_window(p);
                return;
            }
    }
    if (scan >= 0x3B && scan <= 0x44 && !(ks & 0x0C)) { launch_fkey(scan - 0x3A); return; }
    if (scan == 0x53) do_delete(selected_dwin());
    else if (scan == 0x01 && w) refresh(w);
}

/* ================================================================ main */
int main(void)
{
    WORD mx, my, mb, ks, kr, br, msg[8], ev, i, have_inf;
    apid = appl_init();
    if (apid < 0) return 1;
    if (appl_find("XGEM    ") < 0) {
        form_alert(1, "[3][XDesk needs the XGEM AES.][ Quit ]");
        appl_exit();
        return 1;
    }
    myws = xg_wsofapp(-1);
    phys = graf_handle(&cw, &ch, &bw, &bh);
    vh = v_opnvwk(phys);
    planes = vq_planes(vh);
    vst_height(vh, ch >= 16 ? 13 : 6);
    wind_get(0, WF_WORKXYWH, &dx, &dy, &dw, &dh);
    menu_register(apid, "  Desktop");
    if (planes <= 2 && dw + dx >= 640 && ch <= 8) { ih = 16; ich = 30; }   /* 640x200 */
    {
        XG_WSDATA d;
        xg_wsinfo(myws, &d);
        mono_mon = d.planes == 1 && d.disp_h >= 400;
        {
            WORD o1 = 0, o2, o3, o4;
            appl_getinfo(XGI_DESK, &o1, &o2, &o3, &o4);
            desk_all = o1;
        }
        ste_hw = Supexec(mch_cookie) == 1;
    }
    get_theme();
    build_icons();
    desk_fill();                             /* old-style LABEL= lines need the icons */
#ifdef XDESK_41
    mk_defaults();
#endif
    have_inf = load_inf(INF_PATH);
    desk_fill();                             /* drives added since the desktop was saved */
    build_desktop();
    menu = build_menu();
    menu_bar(menu, 1);
    update_menu();
    graf_mouse(ARROW, NULL);
    Psignal(20, (long)1);                    /* SIGCHLD ignored: no zombies */

    if (have_inf) {
        /* windows from Save Desktop */
        char keep_mask[14];
        WORD keep_text = textmode_default;
        strcpy(keep_mask, def_mask);
        for (i = 0; i < npwin; i++) {
            WORD before = 0, k;
            for (k = 0; k < MAXWIN; k++) if (win[k].used) before++;
            strcpy(def_mask, pwin[i].mask[0] ? pwin[i].mask : "*.*");
            textmode_default = pwin[i].text;
            open_window(pwin[i].path);
            for (k = 0; k < MAXWIN; k++) if (win[k].used) before--;
            if (before < 0) {                 /* it opened: put it where it was */
                DWIN *w = top_dwin();
                if (w) { wind_set(w->h, WF_CURRXYWH, pwin[i].x, pwin[i].y, pwin[i].w, pwin[i].h); layout(w); redraw_all(w); }
            }
        }
        strcpy(def_mask, keep_mask);
        textmode_default = keep_text;
        /* boot status Auto: only when XDesk is the first program here */
        {
            XG_WSDATA d;
            if (xg_wsinfo(myws, &d) && d.napps <= 1)
                for (i = 0; i < napps; i++)
                    if (apps[i].autob) { char dd[128], nn[14]; split_path(apps[i].path, dd, nn); launch(dd, nn, -1); }
        }
    }

    while (!quit) {
        ev = evnt_multi(MU_MESAG | MU_BUTTON | MU_KEYBD | MU_TIMER, 2, 1, 1,
                        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, 2000L,
                        &mx, &my, &mb, &ks, &kr, &br);
        if (ev & MU_MESAG) message(msg);
        if (ev & MU_BUTTON) click(mx, my, br, ks);
        if (ev & MU_KEYBD) key(kr, ks);
        if (ev & MU_TIMER) {
            long st;
            while (Pwaitpid(-1, 1, &st) > 0) ;
            update_menu();
        }
    }
    for (i = 0; i < MAXWIN; i++) if (win[i].used) close_window(&win[i]);
    wind_set(0, WF_NEWDESK, 0, 0, 0, 0);
    menu_bar(menu, 0);
    v_clsvwk(vh);
    appl_exit();
    return 0;
}
