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
 * aes_theme.c - per-workspace look: TOS 4 (default), TOS 2, MagiC,
 *               AmigaOS 1.3 and AmigaOS 2.0.
 *
 * A theme decides the pens and shapes of everything the AES draws itself:
 * window frames and gadgets, menus, dialogs and alerts, the file
 * selector, the menu bar and the desktop background.  Window geometry
 * (border sizes) is the same in every theme, so programs never see their
 * work areas move when the theme changes.
 *
 * The Amiga themes also load the Workbench palette into pens 0..3: GEM
 * programs paint backgrounds in pen 0 and text in pen 1, so their windows
 * come out white on blue (1.3) or black on grey (2.0) like Amiga programs.
 * Other pens are left alone.
 */
#include "aes.h"

static const char *const th_names[TH_N] = { "TOS 4", "TOS 2", "MagiC", "AmigaOS 1.3", "AmigaOS 2.0" };
static const char *const th_keys[TH_N]  = { "tos4", "tos2", "magic", "amiga13", "amiga20" };

/*                      look      3d face lt sh out txt dim  act atx ina itx desk ds trk */
static const THEME t_flat   = { LK_FLAT,    0, 0, 0, 1, 1, 1, 1,   1,  0,  0,  1,  3, 1, 0 };
static const THEME t_flat1  = { LK_FLAT,    0, 0, 0, 1, 1, 1, 1,   1,  0,  0,  1,  1, 4, 0 };
static const THEME t_tos4   = { LK_TOS4,    1, 8, 0, 9, 1, 1, 9,   8,  1,  8,  9,  3, 1, 8 };
static const THEME t_magic  = { LK_MAGIC,   1, 8, 0, 9, 1, 1, 9,   8,  1,  8,  9,  3, 4, 8 };
static const THEME t_magicf = { LK_MAGIC,   0, 0, 0, 1, 1, 1, 1,   0,  1,  0,  1,  3, 4, 0 };
static const THEME t_magic1 = { LK_MAGIC,   0, 0, 0, 1, 1, 1, 1,   0,  1,  0,  1,  1, 4, 0 };
/* Amiga pens after th_apply: 1.3 0 blue 1 white 2 black 3 orange,
 *                            2.0 0 grey 1 black 2 white 3 blue        */
static const THEME t_am13   = { LK_AMIGA13, 0, 0, 1, 2, 1, 1, 2,   1,  0,  0,  1,  0, 1, 0 };
static const THEME t_am13m  = { LK_AMIGA13, 0, 0, 0, 1, 1, 1, 1,   1,  0,  0,  1,  1, 4, 0 };
static const THEME t_am20   = { LK_AMIGA20, 1, 0, 2, 1, 1, 1, 2,   3,  1,  0,  1,  0, 1, 0 };
static const THEME t_am20m  = { LK_AMIGA20, 0, 0, 0, 1, 1, 1, 1,   1,  0,  0,  1,  1, 4, 0 };

const THEME *th_get(WORD ws)
{
    WORD p = g_surf[ws].planes;
    switch (TH(ws)) {
    case TH_TOS2:    return p > 1 ? &t_flat : &t_flat1;
    case TH_MAGIC:   return p >= 4 ? &t_magic : p > 1 ? &t_magicf : &t_magic1;
    case TH_AMIGA13: return p > 1 ? &t_am13 : &t_am13m;
    case TH_AMIGA20: return p > 1 ? &t_am20 : &t_am20m;
    default:         return p >= 4 ? &t_tos4 : p > 1 ? &t_flat : &t_flat1;
    }
}

WORD th_parse(const char *name)
{
    WORD i;
    for (i = 0; i < TH_N; i++) if (!kstricmp(name, th_keys[i])) return i;
    if (!kstricmp(name, "tos")) return TH_TOS4;
    if (!kstricmp(name, "amiga")) return TH_AMIGA20;
    return -1;
}

const char *th_name(WORD th) { return (th >= 0 && th < TH_N) ? th_names[th] : "?"; }

/* Workbench colours, VDI 0..1000 */
static const WORD am13_rgb[4][3] = { { 0, 333, 667 }, { 1000, 1000, 1000 }, { 0, 0, 133 }, { 1000, 533, 0 } };
static const WORD am20_rgb[4][3] = { { 667, 667, 667 }, { 0, 0, 0 }, { 1000, 1000, 1000 }, { 400, 533, 733 } };

static void th_palette(WORD ws)
{
    SURFACE *sf = &g_surf[ws];
    WSP *s = &G.ws[ws];
    const WORD (*rgb)[3] = NULL;
    WORD i;
    if (sf->planes < 2) return;                  /* mono: shapes only */
    if (TH(ws) == TH_AMIGA13) rgb = am13_rgb;
    else if (TH(ws) == TH_AMIGA20) rgb = am20_rgb;
    if (rgb) {
        for (i = 0; i < 4; i++) surf_set_pen(sf, i, rgb[i][0], rgb[i][1], rgb[i][2]);
        s->theme_pal = 1;
    } else if (s->theme_pal) {
        surf_reset_pens(sf, 0, 4);
        s->theme_pal = 0;
    }
}

void th_apply(WORD ws, WORD th, int redraw)
{
    WSP *s = &G.ws[ws];
    WORD i;
    if (ws < 0 || ws >= XG_MAXWS || !s->exists) return;
#ifdef XGEM_THEMES
    if (th < 0 || th >= TH_N) th = TH_TOS4;
    s->theme = th;
#else
    (void)th;
#endif
    th_palette(ws);
    if (!redraw) return;
    if (mtx_lock(&s->scr, 3000)) {
        GRECT all;
        all.g_x = 0; all.g_y = s->mbh; all.g_w = g_surf[ws].w; all.g_h = g_surf[ws].h - s->mbh;
        expose_area(ws, &all);
        mtx_unlock(&s->scr);
    }
    menu_draw_bar(ws);
    /* programs that draw their own UI (XDesk's icons) can follow */
    for (i = 1; i < MAX_APPS; i++)
        if (G.apps[i].used && !G.apps[i].is_server && G.apps[i].ws == ws)
            send_msg8(i, XM_THEME, ws, TH(ws), 0, 0, 0);
}

/* Menus in the Amiga themes, as on the real Workbench: 1.3 draws blue text
 * on a white strip and highlights in orange on black; 2.x has a black
 * strip with grey titles, black drop-downs with white text, and white
 * highlights with blue text.  Elsewhere menus use the normal pens.     */
#define REST 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
/* [0..15] normal, [16..31] highlighted, [32..47] titles on the idle bar */
static const WORD map13[48] = { 1, 0, 2, 3, REST,  2, 3, 2, 3, REST,  1, 0, 2, 3, REST };
static const WORD map20[48] = { 1, 2, 2, 3, REST,  2, 3, 2, 3, REST,  1, 0, 2, 3, REST };

void th_menu_map(WORD ws, WORD vh, int on)
{
    const WORD *m = NULL;
    if (on && g_surf[ws].planes > 1) {
        if (TH(ws) == TH_AMIGA13) m = map13;
        else if (TH(ws) == TH_AMIGA20) m = map20;
    }
    xv_penmap(vh, m);
}
