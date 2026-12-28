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
 * vdi_main.c - VDI dispatcher, workstations, attributes and inquiries.
 *
 * Handles 1..XG_MAXWS are the physical workstations, one per workspace.
 * Virtual workstations (v_opnvwk) inherit the workspace of the physical
 * handle they are opened on, so an application drawing on workspace 3
 * writes into workspace 3's framebuffer whether or not it is displayed.
 */
#include "vdi.h"

VWK *g_vwk;
WORD g_nvwk;
static volatile char vwk_lock;
WORD (*vdi_caller_ws)(void);

#if defined(__mc68000__) || defined(XGEM_PC)
#define PTR(a, b) GET_PTR(a, b)
#else
/* host previews (64-bit pointers): the AES side registers what it passes */
void *g_hostp[4];
static void *host_ptr(WORD hi, WORD lo)
{
    unsigned long v = ((unsigned long)(UWORD)hi << 16) | (UWORD)lo;
    int i;
    for (i = 0; i < 4; i++) if (((unsigned long)g_hostp[i] & 0xFFFFFFFFUL) == v) return g_hostp[i];
    return (void *)v;
}
#define PTR(hi, lo) host_ptr(hi, lo)
#endif

VWK *vwk_get(WORD handle)
{
    VWK *v;
    if (handle < 1 || handle > g_nvwk) return NULL;
    v = &g_vwk[handle - 1];
    if (!v->used || !v->s || !v->s->exists) return NULL;
    return v;
}

static WORD default_top(const SURFACE *s) { return surf_hires(s) ? 13 : 6; }

static void vwk_defaults(VWK *v, WORD ws)
{
    WORD h = v->handle;
    WORD o = v->owner;
    kmemset(v, 0, sizeof *v);
    v->handle = h;
    v->owner = o;
    v->ws = ws;
    v->s = &g_surf[ws];
    v->wrmode = MD_REPLACE;
    v->l_color = 1; v->l_type = 1; v->l_width = 1; v->l_udsty = 0xFFFF;
    v->m_color = 1; v->m_type = 3; v->m_height = 8;
    v->f_color = 1; v->f_interior = FIS_HOLLOW; v->f_style = 1; v->f_perim = 1;
    v->f_udplanes = 1;
    kmemset(v->f_udpat, 0xFF, sizeof v->f_udpat);
    v->t_color = 1; v->t_fontid = 1;
    v->t_font = font_for(1, default_top(v->s), 0);
    v->used = 1;
}

WORD vdi_open_phys(WORD ws)
{
    VWK *v = &g_vwk[ws];
    if (ws < 0 || ws >= XG_MAXWS || !g_surf[ws].exists) return 0;
    v->handle = ws + 1;
    vwk_defaults(v, ws);
    return ws + 1;
}

static WORD claim_virtual(WORD ws, WORD owner)
{
    WORD i;
    while (!tas_try(&vwk_lock)) ;
    for (i = XG_MAXWS; i < g_nvwk; i++)
        if (!g_vwk[i].used) {
            g_vwk[i].used = 1;          /* claim before releasing the lock */
            tas_release(&vwk_lock);
            g_vwk[i].handle = i + 1;
            g_vwk[i].owner = owner;
            vwk_defaults(&g_vwk[i], ws);
            return i + 1;
        }
    tas_release(&vwk_lock);
    return 0;
}

/* Called in the context of the process opening the workstation, so the
 * owner is the caller.  When the table is full, handles left open by
 * programs that have since exited (or crashed) are reclaimed first. */
WORD vdi_open_virtual(WORD ws)
{
    WORD h, me;
    if (ws < 0 || ws >= XG_MAXWS || !g_surf[ws].exists) return 0;
    me = (WORD)Pgetpid();
    if (me < 0) me = 0;
    h = claim_virtual(ws, me);
    if (!h && vdi_reap_dead()) h = claim_virtual(ws, me);
    return h;
}

void vdi_close_handle(WORD handle)
{
    if (handle > XG_MAXWS && handle <= g_nvwk) g_vwk[handle - 1].used = 0;
}

void vdi_close_ws_handles(WORD ws)
{
    WORD i;
    for (i = XG_MAXWS; i < g_nvwk; i++)
        if (g_vwk[i].used && g_vwk[i].ws == ws) g_vwk[i].used = 0;
}

WORD vdi_reap_owner(WORD pid)
{
    WORD i, n = 0;
    if (pid <= 0) return 0;
    for (i = XG_MAXWS; i < g_nvwk; i++)
        if (g_vwk[i].used && g_vwk[i].owner == pid) { g_vwk[i].used = 0; n++; }
    return n;
}

#ifdef XGEM_PC
/* A program moves to another workspace (XG_RAWSCREEN): its workstations with it. */
void vdi_move_owner(WORD pid, WORD ws)
{
    WORD i;
    SURFACE *s = &g_surf[ws];
    for (i = XG_MAXWS; i < g_nvwk; i++) {
        VWK *v = &g_vwk[i];
        if (!v->used || v->owner != pid) continue;
        v->ws = ws;
        v->s = s;
        if (v->cx1 >= s->w || v->cy1 >= s->h) v->clip_on = 0;
        if (v->cx2 >= s->w) v->cx2 = s->w - 1;
        if (v->cy2 >= s->h) v->cy2 = s->h - 1;
    }
}
#endif

WORD vdi_reap_dead(void)
{
    WORD i, n = 0, last = 0, alive = 1;
    for (i = XG_MAXWS; i < g_nvwk; i++) {
        WORD o = g_vwk[i].owner;
        if (!g_vwk[i].used || o <= 0) continue;
        if (o != last) { last = o; alive = Pkill(o, 0) >= 0; }
        if (!alive) { g_vwk[i].used = 0; n++; }
    }
    return n;
}

WORD vdi_handles_used(void)
{
    WORD i, n = 0;
    for (i = XG_MAXWS; i < g_nvwk; i++) if (g_vwk[i].used) n++;
    return n;
}

/* --------------------------------------------------------- inquiries */
/* colours the hardware can show (0: more than 32767) */
static WORD hw_colours(const SURFACE *s)
{
    if (s->planes == 1) return 2;
    if (s->chunky) return 0;
#if defined(XGEM_FALCON)
    return 0;                                    /* 262144 */
#elif defined(XGEM_TT)
    return 4096;
#else
    return g_hw.is_ste ? 4096 : 512;
#endif
}
static void fill_workout(VWK *v, WORD *io, WORD *po)
{
    SURFACE *s = v->s;
    WORD i;
    static const WORD gdp_attr[10] = { 3, 0, 3, 3, 3, 0, 3, 0, 3, 2 };
    io[0] = s->w - 1; io[1] = s->h - 1; io[2] = 0;
    if (s->rez == XREZ_STLOW || s->rez == XREZ_STMED || s->rez == XREZ_STDUO || s->rez == XREZ_STHIGH) {
        io[3] = (s->rez == XREZ_STMED || s->rez == XREZ_STDUO) ? 169 : s->rez == XREZ_STLOW ? 338 : 372;
        io[4] = 372;
    } else {                                     /* a 4:3 picture ~178 x 133 mm */
        io[3] = (WORD)(178000L / s->dw);
        io[4] = (WORD)(133500L / s->dh);
    }
    io[5] = 0; io[6] = 7; io[7] = 0; io[8] = 6; io[9] = 8;
    io[10] = g_nfonts ? 1 + (v->gdos_loaded ? g_nfonts - g_nsysfonts : 0) : 1;
    io[11] = 24; io[12] = 12; io[13] = surf_npens(s); io[14] = 10;
    for (i = 0; i < 10; i++) { io[15 + i] = i + 1; io[25 + i] = gdp_attr[i]; }
    io[35] = s->planes > 1; io[36] = 0; io[37] = 1; io[38] = 0;
    io[39] = hw_colours(s);
    io[40] = 2; io[41] = 1; io[42] = 1; io[43] = 1; io[44] = 2;
    if (po) {
        FONTHDR *small = font_for(1, 0, 0), *big = font_for(1, 32, 0);
        po[0] = small ? small->max_char_width : 6;  po[1] = small ? small->top : 4;
        po[2] = big ? big->max_char_width : 8;      po[3] = big ? big->top : 13;
        po[4] = 1; po[5] = 0; po[6] = 40; po[7] = 0;
        po[8] = 15; po[9] = 11; po[10] = 120; po[11] = 88;
    }
}

static void fill_extnd(VWK *v, WORD *io, WORD *po)
{
    SURFACE *s = v->s;
    kmemset(io, 0, 45 * 2);
    io[0] = 4; io[1] = hw_colours(s);
    io[2] = TXT_THICKENED | TXT_LIGHT | TXT_SKEWED | TXT_UNDERLINED | 0x10;
    io[3] = 0; io[4] = s->planes; io[5] = !s->chunky;
    io[6] = g_blit_on ? 4000 : 1000;
    io[7] = 0; io[8] = 0; io[9] = 4; io[10] = 2; io[11] = 1;
    io[14] = -1; io[15] = -1; io[16] = 2;
    io[19] = v->clip_on;
    if (po) {
        kmemset(po, 0, 12 * 2);
        po[0] = v->cx1; po[1] = v->cy1; po[2] = v->cx2; po[3] = v->cy2;
    }
}

static void text_sizes(VWK *v, WORD *po)
{
    FONTHDR *f = v->t_font;
    po[0] = f ? f->max_char_width : 8; po[1] = f ? f->top : 6;
    po[2] = f ? f->max_cell_width : 8; po[3] = f ? f->form_height : 8;
}

static WORD unique_font_ids(WORD *ids, WORD max)
{
    WORD i, j, n = 0;
    for (i = 0; i < g_nfonts && n < max; i++) {
        for (j = 0; j < n; j++) if (ids[j] == g_fonts[i]->font_id) break;
        if (j == n) ids[n++] = g_fonts[i]->font_id;
    }
    return n;
}

/* ------------------------------------------------------- raster calls */
static void do_cpyfm(VWK *v, WORD *contrl, WORD *intin, WORD *ptsin, int expand)
{
    MFDB *sm = PTR(contrl[7], contrl[8]), *dm = PTR(contrl[9], contrl[10]);
    BITMAP sb, db;
    WORD sx1 = ptsin[0], sy1 = ptsin[1], sx2 = ptsin[2], sy2 = ptsin[3];
    WORD dx1 = ptsin[4], dy1 = ptsin[5], w, h, t;

    if (!bm_from_mfdb(&sb, sm, v->s) || !bm_from_mfdb(&db, dm, v->s)) return;
    if (sx1 > sx2) { t = sx1; sx1 = sx2; sx2 = t; }
    if (sy1 > sy2) { t = sy1; sy1 = sy2; sy2 = t; }
    w = sx2 - sx1 + 1; h = sy2 - sy1 + 1;

    /* clip against source bounds */
    if (sx1 < 0) { dx1 -= sx1; w += sx1; sx1 = 0; }
    if (sy1 < 0) { dy1 -= sy1; h += sy1; sy1 = 0; }
    if (sx1 + w > sb.w) w = sb.w - sx1;
    if (sy1 + h > sb.h) h = sb.h - sy1;
    /* clip against destination bounds, and the clip rect when it is the screen */
    {
        WORD cx1 = 0, cy1 = 0, cx2 = db.w - 1, cy2 = db.h - 1;
        if ((!dm || !dm->fd_addr) && v->clip_on) {
            cx1 = kmax(cx1, v->cx1); cy1 = kmax(cy1, v->cy1);
            cx2 = kmin(cx2, v->cx2); cy2 = kmin(cy2, v->cy2);
        }
        if (dx1 < cx1) { sx1 += cx1 - dx1; w -= cx1 - dx1; dx1 = cx1; }
        if (dy1 < cy1) { sy1 += cy1 - dy1; h -= cy1 - dy1; dy1 = cy1; }
        if (dx1 + w - 1 > cx2) w = cx2 - dx1 + 1;
        if (dy1 + h - 1 > cy2) h = cy2 - dy1 + 1;
    }
    if (w <= 0 || h <= 0) return;

#ifdef XGEM_PC
    if (expand && (intin[0] & 7) == MD_ERASE)           /* reverse transparent: the clear dots, in the background's colour */
        rast_expand(&sb, &db, sx1, sy1, dx1, dy1, w, h, intin[0], pen_to_pixel(v->s, intin[2]), pen_to_pixel(v->s, intin[2]));
    else
#endif
    if (expand)
        rast_expand(&sb, &db, sx1, sy1, dx1, dy1, w, h, intin[0],
                    pen_to_pixel(v->s, intin[1]), pen_to_pixel(v->s, intin[2]));
    else
        rast_copy(&sb, &db, sx1, sy1, dx1, dy1, w, h, intin[0] & 15);
}

static void do_clear(VWK *v)
{
    BITMAP b;
    bm_from_surface(&b, v->s);
    rast_fill(&b, 0, 0, v->s->w - 1, v->s->h - 1, pen_to_pixel(v->s, 0), NULL, 1, MD_REPLACE);
}

static void set_font_height(VWK *v, WORD h, int by_point, WORD *contrl, WORD *intout, WORD *ptsout)
{
    FONTHDR *f = font_for(v->t_fontid, h, by_point);
    if (f) v->t_font = f;
    if (by_point) { intout[0] = f ? f->point : h; contrl[4] = 1; }
    text_sizes(v, ptsout);
    contrl[2] = 2;
}

/* ------------------------------------------------------------ dispatch */
void vdi_dispatch(VDIPB *pb)
{
    WORD *contrl = pb->contrl, *intin = pb->intin, *ptsin = pb->ptsin;
    WORD *intout = pb->intout, *ptsout = pb->ptsout;
    WORD op = contrl[0], i;
    VWK *v;

    contrl[2] = 0; contrl[4] = 0;

    if (op == 1) {                                    /* v_opnwk */
        WORD ws = vdi_caller_ws ? vdi_caller_ws() : g_front;
        contrl[6] = 0;
        if (intin[0] >= 1 && intin[0] <= 10 && ws >= 0 && g_surf[ws].exists) {
            contrl[6] = ws + 1;
            fill_workout(&g_vwk[ws], intout, ptsout);
            contrl[2] = 6; contrl[4] = 45;
        }
        return;
    }
    if (op == 100) {                                  /* v_opnvwk */
        VWK *p = vwk_get(contrl[6]);
        WORD h = 0;
        if (p) h = vdi_open_virtual(p->ws);
        contrl[6] = h;
        if (h) { fill_workout(&g_vwk[h - 1], intout, ptsout); contrl[2] = 6; contrl[4] = 45; }
        return;
    }

    v = vwk_get(contrl[6]);
    if (!v) return;

    switch (op) {
    case 2:   /* v_clswk: the AES owns physical workstations */
        break;
    case 101: /* v_clsvwk: give the handle back (physical ones stay open).
               * Only its opener may: a stale handle number from a program
               * that already closed it must not close someone else's.     */
        if (v->owner <= 0 || v->owner == (WORD)Pgetpid()) vdi_close_handle(contrl[6]);
        return;
    case 3:   do_clear(v); break;
    case 4:   break;
    case 5:   /* escapes */
        if (contrl[5] == 1) {
            FONTHDR *f = v->t_font;
            intout[0] = f ? v->s->h / f->form_height : 25;
            intout[1] = f ? v->s->w / f->max_cell_width : 80;
            contrl[4] = 2;
        }
        break;
    case 6:   prim_polyline_attr(v, contrl[1], ptsin); break;
    case 7:   prim_markers(v, contrl[1], ptsin); break;
    case 8:   text_draw(v, ptsin[0], ptsin[1], intin, contrl[3], 0, 0, 0); break;
    case 9:   prim_fillpoly(v, contrl[1], ptsin, 0); break;
    case 11:  prim_gdp(v, contrl[5], intin, ptsin, contrl[1], contrl[3]); break;
    case 12:  set_font_height(v, ptsin[1], 0, contrl, intout, ptsout); break;
    case 13:  intout[0] = 0; contrl[4] = 1; break;
    case 14:  surf_set_pen(v->s, intin[0], intin[1], intin[2], intin[3]); break;
    case 15:  v->l_type = (intin[0] >= 1 && intin[0] <= 7) ? intin[0] : 1;
              intout[0] = v->l_type; contrl[4] = 1; break;
    case 16:  v->l_width = ptsin[0] < 1 ? 1 : (ptsin[0] > 40 ? 40 : ptsin[0] | 1);
              ptsout[0] = v->l_width; ptsout[1] = 0; contrl[2] = 1; break;
    case 17:  v->l_color = intin[0]; intout[0] = intin[0]; contrl[4] = 1; break;
    case 18:  v->m_type = (intin[0] >= 1 && intin[0] <= 6) ? intin[0] : 3;
              intout[0] = v->m_type; contrl[4] = 1; break;
    case 19:  v->m_height = ptsin[1] < 1 ? 1 : ptsin[1];
              ptsout[0] = v->m_height; ptsout[1] = v->m_height; contrl[2] = 1; break;
    case 20:  v->m_color = intin[0]; intout[0] = intin[0]; contrl[4] = 1; break;
    case 21: {
        FONTHDR *f = font_for(intin[0], v->t_font ? v->t_font->top : 6, 0);
        if (f && f->font_id == intin[0]) { v->t_fontid = intin[0]; v->t_font = f; }
        intout[0] = v->t_fontid; contrl[4] = 1;
        break;
    }
    case 22:  v->t_color = intin[0]; intout[0] = intin[0]; contrl[4] = 1; break;
    case 23:  v->f_interior = (intin[0] >= 0 && intin[0] <= 4) ? intin[0] : 0;
              intout[0] = v->f_interior; contrl[4] = 1; break;
    case 24:  v->f_style = intin[0]; intout[0] = intin[0]; contrl[4] = 1; break;
    case 25:  v->f_color = intin[0]; intout[0] = intin[0]; contrl[4] = 1; break;
    case 26: {
        WORD pen = intin[0] & (XG_NPENS - 1);
        intout[0] = intin[0];
        intout[1] = v->s->rgb[pen][0]; intout[2] = v->s->rgb[pen][1]; intout[3] = v->s->rgb[pen][2];
        contrl[4] = 4;
        break;
    }
    case 32:  v->wrmode = (intin[0] >= 1 && intin[0] <= 4) ? intin[0] : 1;
              intout[0] = v->wrmode; contrl[4] = 1; break;
    case 33:  intout[0] = intin[1]; contrl[4] = 1; break;
    case 35:  intout[0] = v->l_type; intout[1] = v->l_color; intout[2] = v->wrmode;
              intout[3] = v->l_beg; intout[4] = v->l_end; contrl[4] = 5;
              ptsout[0] = v->l_width; ptsout[1] = 0; contrl[2] = 1; break;
    case 36:  intout[0] = v->m_type; intout[1] = v->m_color; intout[2] = v->wrmode; contrl[4] = 3;
              ptsout[0] = v->m_height; ptsout[1] = v->m_height; contrl[2] = 1; break;
    case 37:  intout[0] = v->f_interior; intout[1] = v->f_color; intout[2] = v->f_style;
              intout[3] = v->wrmode; intout[4] = v->f_perim; contrl[4] = 5; break;
    case 38:  intout[0] = v->t_fontid; intout[1] = v->t_color; intout[2] = 0;
              intout[3] = v->t_halign; intout[4] = v->t_valign; intout[5] = v->wrmode;
              contrl[4] = 6; text_sizes(v, ptsout); contrl[2] = 2; break;
    case 39:  v->t_halign = (intin[0] >= 0 && intin[0] <= 2) ? intin[0] : 0;
              v->t_valign = (intin[1] >= 0 && intin[1] <= 5) ? intin[1] : 0;
              intout[0] = v->t_halign; intout[1] = v->t_valign; contrl[4] = 2; break;
    case 102:
        if (intin[0]) fill_extnd(v, intout, ptsout); else fill_workout(v, intout, ptsout);
        contrl[2] = 6; contrl[4] = 45;
        break;
    case 103: break;                                   /* v_contourfill: not supported */
    case 104: v->f_perim = intin[0] != 0; intout[0] = v->f_perim; contrl[4] = 1; break;
    case 105: {
        BITMAP b;
        bm_from_surface(&b, v->s);
        if (ptsin[0] >= 0 && ptsin[1] >= 0 && ptsin[0] < v->s->w && ptsin[1] < v->s->h) {
            intout[0] = rast_getpixel(&b, ptsin[0], ptsin[1]);
            intout[1] = pixel_to_pen(v->s, intout[0]);
        } else intout[0] = intout[1] = 0;
        contrl[4] = 2;
        break;
    }
    case 106: v->t_effects = intin[0] & 0x1F; intout[0] = v->t_effects; contrl[4] = 1; break;
    case 107: set_font_height(v, intin[0], 1, contrl, intout, ptsout); break;
    case 108: v->l_beg = intin[0]; v->l_end = intin[1]; break;
    case 109: do_cpyfm(v, contrl, intin, ptsin, 0); break;
    case 110: rast_transform(PTR(contrl[7], contrl[8]), PTR(contrl[9], contrl[10])); break;
    case 111: {
        SURFACE *s = v->s;
        cursor_hide(s);
        kmemcpy(&s->mform, intin, sizeof(MFORM));
        if (s->mform.mf_xhot < 0 || s->mform.mf_xhot > 15) s->mform.mf_xhot = 0;
        if (s->mform.mf_yhot < 0 || s->mform.mf_yhot > 15) s->mform.mf_yhot = 0;
#ifdef XGEM_PC
        /* no such pen: pen 1, as Atari's VDI (WordPerfect relies on it) */
        if (s->mform.mf_fg < 0 || s->mform.mf_fg >= XG_NPENS) s->mform.mf_fg = 1;
        if (s->mform.mf_bg < 0 || s->mform.mf_bg >= XG_NPENS) s->mform.mf_bg = 1;
#endif
        cursor_show(s, 0);
        break;
    }
    case 112: {
        WORD n = contrl[3];
        if (n > 64) n = 64;
        kmemcpy(v->f_udpat, intin, n * 2);
        v->f_udplanes = n >= 16 ? n / 16 : 1;
        break;
    }
    case 113: v->l_udsty = (UWORD)intin[0]; break;
    case 114: {
        WORD sv = v->f_perim;
        v->f_perim = 0;
        prim_rect(v, ptsin[0], ptsin[1], ptsin[2], ptsin[3], 0);
        v->f_perim = sv;
        break;
    }
    case 115: intout[0] = 2; contrl[4] = 1; break;
    case 116: {
        WORD w, h;
        text_extent(v, intin, contrl[3], &w, &h);
        ptsout[0] = 0; ptsout[1] = 0; ptsout[2] = w; ptsout[3] = 0;
        ptsout[4] = w; ptsout[5] = h; ptsout[6] = 0; ptsout[7] = h;
        contrl[2] = 4;
        break;
    }
    case 117: {
        FONTHDR *f = v->t_font;
        intout[0] = intin[0]; contrl[4] = 1;
        ptsout[0] = f ? text_width(f, intin[0]) : 8;
        ptsout[1] = ptsout[2] = ptsout[3] = ptsout[4] = ptsout[5] = 0;
        contrl[2] = 3;
        break;
    }
    case 118: {
        void (*old)(void) = g_vex_timv;
        g_vex_timv = (void (*)(void))PTR(contrl[7], contrl[8]);
        PUT_PTR(old, contrl + 9);
        intout[0] = 20; contrl[4] = 1;
        break;
    }
    case 119: v->gdos_loaded = 1; intout[0] = g_nfonts - g_nsysfonts; contrl[4] = 1; break;
    case 120: v->gdos_loaded = 0; break;
    case 121: do_cpyfm(v, contrl, intin, ptsin, 1); break;
    case 122: cursor_show(v->s, intin[0] == 0); break;
    case 123: cursor_hide(v->s); break;
    case 124: intout[0] = g_mb;
#ifdef XGEM_PC
              if (g_alt_drag || v->s != &g_surf[g_ptr_ws]) intout[0] = 0;     /* not pressed for this screen */
#endif
              ptsout[0] = v->s->mx; ptsout[1] = v->s->my;
              contrl[4] = 1; contrl[2] = 1; break;
    case 125: case 126: case 127: {
        void (* volatile *slot)(void) = op == 125 ? &g_vex_butv : op == 126 ? &g_vex_motv : &g_vex_curv;
        void (*old)(void) = *slot;
        *slot = (void (*)(void))PTR(contrl[7], contrl[8]);
        PUT_PTR(old, contrl + 9);
        break;
    }
    case 128: intout[0] = (WORD)(Kbshift(-1) & 15); contrl[4] = 1; break;
    case 129:
        v->clip_on = intin[0] != 0;
        if (v->clip_on) {
            WORD x1 = kmin(ptsin[0], ptsin[2]), x2 = kmax(ptsin[0], ptsin[2]);
            WORD y1 = kmin(ptsin[1], ptsin[3]), y2 = kmax(ptsin[1], ptsin[3]);
            v->cx1 = kmax(x1, 0); v->cy1 = kmax(y1, 0);
            v->cx2 = kmin(x2, v->s->w - 1); v->cy2 = kmin(y2, v->s->h - 1);
        }
        break;
    case 130: {
        WORD ids[MAX_FONTS], n = unique_font_ids(ids, MAX_FONTS), idx = intin[0] - 1, k;
        if (idx < 0 || idx >= n) idx = 0;
        intout[0] = ids[idx];
        for (k = 0; k < g_nfonts; k++) if (g_fonts[k]->font_id == ids[idx]) break;
        for (i = 0; i < 32; i++) intout[1 + i] = k < g_nfonts ? (UBYTE)g_fonts[k]->name[i] : 0;
        contrl[4] = 33;
        break;
    }
    case 131: {
        FONTHDR *f = v->t_font;
        if (!f) break;
        intout[0] = f->first_ade; intout[1] = f->last_ade; contrl[4] = 2;
        ptsout[0] = f->max_cell_width; ptsout[1] = f->bottom;
        ptsout[2] = 0; ptsout[3] = f->descent; ptsout[4] = 0; ptsout[5] = f->half;
        ptsout[6] = 0; ptsout[7] = f->ascent; ptsout[8] = 0; ptsout[9] = f->top;
        contrl[2] = 5;
        break;
    }
    default:
        break;
    }
}

/* ---------------------------------------------------------------- init */
static void *linea_fonts(void)
{
#ifdef __mc68000__
    register void *a1 __asm__("a1");
    __asm__ volatile (".dc.w 0xA000" : "=r"(a1) : : "d0", "d1", "d2", "a0", "a2", "memory", "cc");
    return a1;
#elif defined(XGEM_PC)
    extern FONTHDR *pc_fonts[];
    pc_font_init();
    return pc_fonts;
#else
    return NULL;
#endif
}

static long init_hw_super(void) { scr_init_hw(); return 0; }

#ifdef __mc68000__
extern long probe_blitter(void);
#else
static long probe_blitter(void) { return 0; }
#endif

int vdi_init(WORD nvwk)
{
    WORD bm;
    long sz;
    if (nvwk < VWK_MIN) nvwk = VWK_MIN;
    if (nvwk > VWK_MAX) nvwk = VWK_MAX;
    sz = (long)nvwk * sizeof(VWK);
    /* global: every process's trap #2 reaches it, even with memory protection */
    g_vwk = (VWK *)Mxalloc(sz, MX_PREFTT | MX_GLOBAL);
    if ((long)g_vwk <= 0) g_vwk = (VWK *)Malloc(sz);
    if ((long)g_vwk <= 0) { g_vwk = NULL; return 0; }
    kmemset(g_vwk, 0, sz);
    g_nvwk = nvwk;
#ifdef XGEM_PC
    if (!pc_probe()) return 0;
#endif
    font_init_rom(linea_fonts());
    if (g_nfonts == 0) return 0;
#ifdef XGEM_FALCON
    g_hw.monitor = MontypeX();                  /* XBIOS: before going super */
    g_hw.boot_vmode = VsetModeX(-1);
#endif
    Supexec(init_hw_super);
    bm = Blitmode(-1);
    /* trust the hardware, not just XBIOS: a wrong answer here would make
     * the first drawing operation bus-error */
    g_hw.has_blitter = (bm & 2) != 0 && Supexec(probe_blitter) == 1;
    g_blit_on = g_hw.has_blitter;            /* XGEM.CNF "blitter=off" overrides */
    return 1;
}
