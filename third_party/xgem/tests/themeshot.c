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
/* themeshot.c - host preview of the AES themes.
 *
 * Links the real VDI and the real AES drawing code (frames, gadgets, menus,
 * objects, desktop) natively, draws a workspace with two windows, a menu
 * with a drop-down open and a dialog in every theme and resolution, and
 * writes the framebuffers as PPM images.  "make themeshots" turns them
 * into PNGs.  Nothing here is part of the Atari build.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aes.h"
#include "hostfont.h"

/* ----------------------------------------------------- OS stand-ins */
void *Mxalloc(long n, short m) { (void)m; return n < 0 ? (void *)0 : calloc(1, n); }
void *Malloc(long n) { return n < 0 ? (void *)0 : calloc(1, n); }
long Mfree(void *p) { free(p); return 0; }
long Pgetpid(void) { return 1; }
long Pgetppid(void) { return 0; }
long Psemaphore(short m, long id, long t) { (void)m; (void)id; (void)t; return 0; }
long Syield(void) { return 0; }
long Pkill(short p, short s) { (void)p; (void)s; return 0; }

/* ------------------------------------------- XClock, drawn in place */
static WORD clk_th, clk_wa[4];
unsigned short Tgettime(void) { return (unsigned short)((10 << 11) | (9 << 5) | 15); }   /* 10:09:30 */
unsigned short Tgetdate(void) { return (unsigned short)(((2026 - 1980) << 9) | (11 << 5) | 3); }
long Supexec(long (*f)(void)) { (void)f; return 0; }
static WORD clk_wind_get(WORD h, WORD f, WORD *a, WORD *b, WORD *c, WORD *d)
{
    (void)h;
    if (f == WF_NEXTXYWH) { *a = *b = *c = *d = 0; return 1; }
    *a = clk_wa[0]; *b = clk_wa[1]; *c = clk_wa[2]; *d = clk_wa[3];
    return 1;
}
static WORD clk_wind_update(WORD m) { (void)m; return 1; }
static WORD clk_graf_mouse(WORD m, const MFORM *f) { (void)m; (void)f; return 1; }
static WORD clk_getinfo(WORD t, WORD *a, WORD *b, WORD *c, WORD *d) { (void)t; (void)b; (void)c; (void)d; *a = clk_th; return 1; }
#define main xclock_main
#define wind_get clk_wind_get
#define appl_getinfo clk_getinfo
#define wind_update clk_wind_update
#define graf_mouse clk_graf_mouse
#define menu_bar xclk_menu_bar
#include "../desk/xclock.c"
#undef main
#undef wind_get
#undef appl_getinfo
#undef wind_update
#undef graf_mouse

static void draw_clock(WORD vhh, WORD th, WORD x, WORD y, WORD w, WORD h, WORD pl, WORD tallpx)
{
    vh = vhh; planes = pl; clk_th = th; win = 1;
    ax = tallpx ? 2 : 1; ay = 1;
    get_theme();
    cw = 8; ch = 8;
    clk_wa[0] = x; clk_wa[1] = y; clk_wa[2] = w; clk_wa[3] = h;
    redraw(x, y, w, h);
}

static WORD w_kind = NAME | CLOSER | FULLER | MOVER | INFO | SIZER | UPARROW | DNARROW | VSLIDE |
                     LFARROW | RTARROW | HSLIDE;

/* ----------------------------------------------------------- scene */
static OBJECT mtree[40];
static const char *mt[] = { " Desk ", " File ", " View ", " Options " };
static const char *mfile[] = { "  Open          ^O ", "  Show Info...  ^I ", "-------------------",
                               "  New Folder... ^N ", "  Search...     ^F ", "  Close Window  ^W " };

static void build_menu_tree(WORD ws)
{
    WSP *s = &G.ws[ws];
    SURFACE *sf = &g_surf[ws];
    OBJECT *o = mtree;
    WORD i, x = 0, n, cw = s->cellw, ch = s->cellh;
    memset(mtree, 0, sizeof mtree);
    o[0].ob_type = G_IBOX; o[0].ob_width = sf->w; o[0].ob_height = sf->h; o[0].ob_head = 1; o[0].ob_next = NIL;
    o[1].ob_type = G_BOX; o[1].ob_spec = 0x00001100L; o[1].ob_width = sf->w; o[1].ob_height = s->mbh;
    o[1].ob_head = o[1].ob_tail = 2; o[1].ob_next = 7;
    o[2].ob_type = G_IBOX; o[2].ob_x = 2 * cw; o[2].ob_height = s->mbh + 1; o[2].ob_next = 1;
    o[2].ob_head = 3; o[2].ob_tail = 6;
    for (i = 0; i < 4; i++) {
        WORD len = (WORD)strlen(mt[i]);
        o[3 + i].ob_type = G_TITLE; o[3 + i].ob_spec = (LONG)mt[i];
        o[3 + i].ob_x = x; o[3 + i].ob_width = len * cw; o[3 + i].ob_height = s->mbh - 1;
        o[3 + i].ob_next = i < 3 ? 4 + i : 2; o[3 + i].ob_head = o[3 + i].ob_tail = NIL;
        x += len * cw;
    }
    o[2].ob_width = x;
    o[7].ob_type = G_IBOX; o[7].ob_y = s->mbh; o[7].ob_width = sf->w; o[7].ob_height = sf->h - s->mbh;
    o[7].ob_next = 0; o[0].ob_tail = 7; o[7].ob_head = o[7].ob_tail = 8;
    /* only the File drop-down is needed for the picture */
    o[8].ob_type = G_BOX; o[8].ob_spec = 0x00FF1100L; o[8].ob_x = 2 * cw + o[4].ob_x;
    o[8].ob_width = 19 * cw; o[8].ob_height = 6 * ch; o[8].ob_next = 7; o[8].ob_head = 9; o[8].ob_tail = 14;
    for (n = 0; n < 6; n++) {
        OBJECT *p = &o[9 + n];
        p->ob_type = G_STRING; p->ob_spec = (LONG)mfile[n];
        p->ob_y = n * ch; p->ob_width = 19 * cw; p->ob_height = ch;
        p->ob_next = n < 5 ? 10 + n : 8; p->ob_head = p->ob_tail = NIL;
        if (n == 2) p->ob_state = OS_DISABLED;
        if (n == 1) p->ob_state = OS_SELECTED;
    }
    o[14].ob_flags = OF_LASTOB;
}

static OBJECT dlg[12];
static void build_dialog(WORD ws, WORD x, WORD y)
{
    WSP *s = &G.ws[ws];
    WORD cw = s->cellw, ch = s->cellh, i;
    static const char *l1 = "Copy 3 item(s) to the", *l2 = "destination folder?";
    memset(dlg, 0, sizeof dlg);
#define MK(i, t, f, sp, X, Y, W, H) dlg[i].ob_type = t; dlg[i].ob_flags = f; dlg[i].ob_spec = (LONG)(sp); \
        dlg[i].ob_x = X; dlg[i].ob_y = Y; dlg[i].ob_width = W; dlg[i].ob_height = H; dlg[i].ob_head = dlg[i].ob_tail = NIL
    MK(0, G_BOX, OF_FL3DBAK, 0x00021100L, x, y, 30 * cw, 8 * ch);
    dlg[0].ob_state = OS_OUTLINED;
    MK(1, G_STRING, 0, l1, 2 * cw, ch, 22 * cw, ch);
    MK(2, G_STRING, 0, l2, 2 * cw, 2 * ch, 22 * cw, ch);
    MK(3, G_BUTTON, OF_SELECTABLE | OF_RBUTTON | OF_FL3DIND, "Copy", 2 * cw, 4 * ch, 8 * cw, ch + 2);
    MK(4, G_BUTTON, OF_SELECTABLE | OF_RBUTTON | OF_FL3DIND, "Move", 11 * cw, 4 * ch, 8 * cw, ch + 2);
    dlg[3].ob_state = OS_SELECTED;
    MK(5, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT | OF_FL3DACT, "OK", 8 * cw, 6 * ch, 9 * cw, ch + 2);
    MK(6, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, "Cancel", 19 * cw, 6 * ch, 9 * cw, ch + 2);
    dlg[0].ob_next = NIL; dlg[0].ob_head = 1; dlg[0].ob_tail = 6;
    for (i = 1; i <= 6; i++) dlg[i].ob_next = i < 6 ? i + 1 : 0;
    dlg[6].ob_flags |= OF_LASTOB;
}

static void open_win(WORD h, WORD ws, WORD x, WORD y, WORD w, WORD hh, const char *name, const char *info)
{
    WIN *wn = &G.wins[h];
    GRECT c;
    memset(wn, 0, sizeof *wn);
    wn->used = 1; wn->open = 1; wn->handle = h; wn->ws = ws; wn->owner = 1;
    wn->kind = w_kind; wn->name = (char *)name; wn->info = (char *)info;
    c.g_x = x; c.g_y = y; c.g_w = w; c.g_h = hh;
    wn->cur = c;
    win_calc(ws, 1, w_kind, &c, &wn->work);
    wn->vslide = 0; wn->vslsize = 400; wn->hslide = 300; wn->hslsize = 600;
}

static void paint_work(WIN *w, WORD vh, const char *const *lines, WORD n)
{
    WORD i, ch = G.ws[w->ws].cellh;
    xv_clip(vh, &w->work);
    xv_fill(vh, &w->work, 0, 1, 1, MD_REPLACE);
    for (i = 0; i < n; i++) xv_text(vh, w->work.g_x + 6, w->work.g_y + 4 + i * (ch + 2), lines[i], 1, MD_TRANS, 0);
    xv_clip(vh, NULL);
}

static void save_ppm(const char *path, WORD ws)
{
    SURFACE *s = &g_surf[ws];
    FILE *f = fopen(path, "wb");
    WORD x, y, k, yrep = surf_tallpx(s) ? 2 : 1, xrep = (surf_narrow(s) && surf_hires(s)) ? 2 : 1;
    fprintf(f, "P6 %d %d 255\n", s->dw * xrep, s->dh * yrep);
    for (y = 0; y < s->dh; y++) {
        WORD rep, xr;
        for (rep = 0; rep < yrep; rep++)
            for (x = 0; x < s->dw; x++) {
                unsigned char rgb[3];
                if (s->chunky) {
                    UWORD v = ((const UWORD *)((const char *)s->base + (long)y * s->bpl))[x];
                    rgb[0] = (unsigned char)(((v >> 11) & 31) * 255 / 31);
                    rgb[1] = (unsigned char)(((v >> 5) & 63) * 255 / 63);
                    rgb[2] = (unsigned char)((v & 31) * 255 / 31);
                } else {
                    const UWORD *wd = (const UWORD *)((const char *)s->base + (long)y * s->bpl) + (x >> 4) * s->hwplanes;
                    WORD pix = 0;
                    for (k = 0; k < s->hwplanes; k++) if (wd[k] & (0x8000 >> (x & 15))) pix |= 1 << k;
                    if (s->planes == 1) rgb[0] = rgb[1] = rgb[2] = (unsigned char)((pix & 1) ? 0 : 255);
                    else surf_get_rgb8(s, pix, rgb);
                }
                for (xr = 0; xr < xrep; xr++) fwrite(rgb, 1, 3, f);
            }
    }
    fclose(f);
}

static const char *const lines1[] = { "XGEM theme preview", "", "Programs keep their own", "colours: pen 0 paper,", "pen 1 ink." };
static const char *const lines2[] = { "README.TXT", "XGEM.CNF", "XDESK.APP" };

static void scene(WORD th, WORD rez, const char *path)
{
    WSP *s = &G.ws[0];
    SURFACE *sf;
    WORD vh;
    GRECT all;
    static FONTHDR *fonts[3] = { &hf6, &hf8, &hf16 };

    if (g_surf[0].exists) { g_surf[0].exists = 0; free(g_surf[0].alloc); }
    memset(&G, 0, sizeof G);
    if (!surf_create(0, rez, 0, 0)) { fprintf(stderr, "surf_create %d failed\n", rez); exit(1); }
    sf = &g_surf[0];
    font_init_rom(fonts);
    G.dialogs3d = D3_ALL; G.iconify = ICON_ALL; G.depth_gadget = 1;
    G.apps[0].used = 1; G.apps[0].is_server = 1; G.apps[0].pid = 99;
    G.apps[1].used = 1; G.apps[1].apid = 1; G.apps[1].pid = 98; G.apps[1].ws = 0;
    s->exists = 1;
    s->phys = vdi_open_phys(0);
    s->svh = vdi_open_virtual(0);
    s->cellw = 8; s->cellh = surf_hires(sf) ? 16 : 8;
    s->gw = 16; s->gh = s->cellh + 3; s->mbh = s->cellh + 3;
    s->desk.g_x = 0; s->desk.g_y = s->mbh; s->desk.g_w = sf->w; s->desk.g_h = sf->h - s->mbh;
    s->desk_owner = -1; s->mctrl_apid = -1; s->shell_pid = -1;
    kstrcpy(sf->name, "Main");
    th_apply(0, th, 0);
    vh = s->svh;

    build_menu_tree(0);
    G.apps[1].menu = mtree;
    s->menu_apid = 1;

    all = s->desk;
    draw_desktop(0, &all);
    {
        WORD W = sf->w, H = sf->h;
        open_win(2, 0, W / 3, s->mbh + H / 12, W / 2, H / 2, " C:\\XGEM\\ ", " 3 items ");
        open_win(1, 0, W / 40, H * 2 / 5, W * 9 / 16, H / 2, " Preview ", " Theme preview window ");
        s->z[0] = 1; s->z[1] = 2; s->nz = 2;
        win_draw_frame(&G.wins[2], NULL);
        paint_work(&G.wins[2], vh, lines2, 3);
        win_draw_frame(&G.wins[1], NULL);
        paint_work(&G.wins[1], vh, lines1, 5);
    }
    menu_draw_bar(0);
    /* the File menu dropped down, "Show Info" highlighted */
    mtree[4].ob_state |= OS_SELECTED;
    th_menu_map(0, vh, 1);
    ob_draw(mtree, 4, 0, NULL, vh);
    ob_draw(mtree, 8, 1, NULL, vh);
    th_menu_map(0, vh, 0);
    {   /* a desktop icon, laid out the way XDesk does (room for the 2.0 box) */
        static UWORD mask[32 * 2], data[32 * 2];
        static ICONBLK ib;
        static OBJECT io[1];
        WORD k;
        for (k = 0; k < 32; k++) {
            mask[k * 2] = 0x3FFF; mask[k * 2 + 1] = 0xFFFC;
            data[k * 2] = (k == 0 || k == 31) ? 0x3FFF : 0x2000; data[k * 2 + 1] = (k == 0 || k == 31) ? 0xFFFC : (k > 20 && k < 28 ? 0x07E4 : 0x0004);
        }
        ib.ib_pmask = (WORD *)mask; ib.ib_pdata = (WORD *)data; ib.ib_ptext = "DRIVE C";
        ib.ib_char = 0x1000 | 'C'; ib.ib_xchar = 11; ib.ib_ychar = 12;
        ib.ib_xicon = 22; ib.ib_yicon = 3; ib.ib_wicon = 32; ib.ib_hicon = 32;
        ib.ib_xtext = 0; ib.ib_ytext = 39; ib.ib_wtext = 76; ib.ib_htext = 8;
        memset(io, 0, sizeof io);
        io[0].ob_next = NIL; io[0].ob_head = io[0].ob_tail = NIL; io[0].ob_type = G_ICON;
        io[0].ob_spec = (LONG)&ib; io[0].ob_flags = OF_LASTOB;
        io[0].ob_x = sf->w - 90; io[0].ob_y = sf->h - 52; io[0].ob_width = 76; io[0].ob_height = 48;
        ob_draw(io, 0, 0, NULL, vh);
    }
    build_dialog(0, sf->w - 31 * s->cellw, s->mbh + 4 * s->cellh);
    ob_draw(dlg, 0, 8, NULL, vh);
    {
        WORD tp = surf_tallpx(sf), cwid = tp ? 140 : 80;
        draw_clock(vh, th, sf->w - cwid - 100, sf->h - 96, cwid, 92, sf->planes, tp);
    }
    save_ppm(path, 0);
}

int main(int argc, char **argv)
{
    static const char *keys[TH_N] = { "tos4", "tos2", "magic", "amiga13", "amiga20" };
#if defined(XGEM_FALCON)
#define NRZ 4
    static const struct { WORD rez; const char *n; } rz[NRZ] = {
        { XREZ_FALCON | 0x10 | 0x08 | 3, "falcon_640x480x256" }, { XREZ_FALCON | 0x10 | 0x100 | 4, "falcon_320x240xtc" },
        { XREZ_FALCON | 0x10 | 0x08 | 2, "falcon_640x480x16" },  { XREZ_FALCON | 0x10 | 0x08 | 0, "falcon_640x480x2" } };
#elif defined(XGEM_TT)
#define NRZ 2
    static const struct { WORD rez; const char *n; } rz[NRZ] = { { XREZ_TTMED, "tt_ttmed" }, { XREZ_TTLOW, "tt_ttlow" } };
#else
#define NRZ 3
    static const struct { WORD rez; const char *n; } rz[NRZ] = { { XREZ_STLOW, "low" }, { XREZ_STMED, "med" }, { XREZ_STDUO, "duo" } };
#endif
    const char *dir = argc > 1 ? argv[1] : "build";
    WORD t, r;
    char path[256];
    g_hw.is_ste = 1;
#if defined(XGEM_FALCON)
    g_hw.is_ste = 0; g_hw.mach = MACH_FALCON; g_hw.monitor = 2; g_hw.boot_vmode = 0x1A;
#elif defined(XGEM_TT)
    g_hw.is_ste = 0; g_hw.mach = MACH_TT;
#endif
    g_nvwk = 64;
    g_vwk = calloc(g_nvwk, sizeof(VWK));
    for (t = 0; t < TH_N; t++)
        for (r = 0; r < NRZ; r++) {
            sprintf(path, "%s/theme_%s_%s.ppm", dir, keys[t], rz[r].n);
            scene(t, rz[r].rez, path);
        }
    return 0;
}
