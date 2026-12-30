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
 * aes_wind.c - windows: geometry, z-order, rectangle lists, frames,
 *              exposure/redraw generation and the wind_* calls.
 *
 * Window moves of the top window are done with a single blitter copy of
 * the whole window (frame and contents) followed by redraws only of the
 * strip it uncovered, so dragging a window costs one hardware blit
 * instead of an application redraw.
 */
#include "aes.h"

#define GL_UP     0x01
#define GL_DOWN   0x02
#define GL_RIGHT  0x03
#define GL_LEFT   0x04
#define GL_CLOSE  0x05
#define GL_SIZE   0x06
#define GL_FULL   0x07
#define ICON_W(s) (kmax(11 * (s)->cellw, 76))
#define ICON_H(s) ((s)->gh + 46)
#define GL_ICONIFY 0x100            /* drawn with lines, not font glyphs */
#define GL_DEPTH   0x101

typedef struct {
    GRECT title, closer, fuller, name, info, up, down, vtrack, left, right, htrack, sizer, work;
    GRECT iconify, depth;
    WORD  rc, br, tb, ib;
} WGEOM;

WIN *win_get(WORD h)
{
    if (h < 1 || h > MAX_WIN || !G.wins[h].used) return NULL;
    return &G.wins[h];
}

#ifdef XGEM_AES41
static void set_toolbar_rect(WIN *w);
#endif
static void rset(GRECT *r, WORD x, WORD y, WORD w, WORD h) { r->g_x = x; r->g_y = y; r->g_w = w; r->g_h = h; }

static WORD wbx(WORD ws, WORD n) { return surf_narrow(&g_surf[ws]) ? (n + 1) / 2 : n; }

static void geom_for(WORD ws, LONG kind, const GRECT *o, WGEOM *g)
{
    WSP *s = &G.ws[ws];
    WORD gw = s->gw, gh = s->gh, x = o->g_x, y = o->g_y, W = o->g_w - 1, H = o->g_h - 1;
    WORD y0 = y, rcx, bry, start, end;     /* W/H exclude the heavy right/bottom edge */
    WORD look = th_get(ws)->look;
    int grouped = look == LK_AMIGA20 || look == LK_WMAKER;     /* Workbench 2, NeXT: arrows together at the corner */
    /* Windows 95 and Window Maker close at the right; Windows, CDE minimize there */
    int close_r = look == LK_WIN95 || look == LK_WMAKER;
    int icon_r = look == LK_WIN31 || look == LK_WIN95 || look == LK_CDE;

    kmemset(g, 0, sizeof *g);
    g->tb = (kind & (NAME | CLOSER | FULLER | MOVER)) != 0;
    g->ib = (kind & INFO) != 0;
    g->br = (kind & (LFARROW | RTARROW | HSLIDE)) != 0;
    g->rc = (kind & (UPARROW | DNARROW | VSLIDE)) != 0 || ((kind & SIZER) && !g->br);

    if (g->tb) {
        rset(&g->title, x, y0, W, gh);
        g->name = g->title;
        /* title-bar gadget widths: the AES's own, or the real Workbench ones
         * (Amiga hires pixels, halved in low resolution) */
        WORD cw_ = gw, fw_ = gw, dw_ = gw;
        if (look == LK_AMIGA13) { cw_ = wbx(ws, 22); fw_ = wbx(ws, 22); dw_ = 2 * wbx(ws, 22); }
        if (look == LK_AMIGA20) { cw_ = wbx(ws, 19); fw_ = wbx(ws, 22); dw_ = wbx(ws, 24); }
        if ((kind & CLOSER) && !close_r) { rset(&g->closer, x, y0, cw_, gh); g->name.g_x += cw_ - 1; g->name.g_w -= cw_ - 1; }
        if ((kind & SMALLER) && !icon_r) {  /* iconifier: left, next to the closer */
            rset(&g->iconify, g->name.g_x, y0, gw, gh);
            g->name.g_x += gw - 1; g->name.g_w -= gw - 1;
        }
        if (look >= LK_WIN31) {
            /* right end, outermost first: the closer, fuller, iconifier
             * where the theme has them there, then depth */
            WORD rx = x + W;
            if ((kind & CLOSER) && close_r) { rx -= gw; rset(&g->closer, rx, y0, gw, gh); g->name.g_w -= gw - 1; rx++; }
            if (kind & FULLER) { rx -= gw; rset(&g->fuller, rx, y0, gw, gh); g->name.g_w -= gw - 1; rx++; }
            if ((kind & SMALLER) && icon_r) { rx -= gw; rset(&g->iconify, rx, y0, gw, gh); g->name.g_w -= gw - 1; rx++; }
            if (kind & XK_DEPTH) { rx -= gw; rset(&g->depth, rx, y0, gw, gh); g->name.g_w -= gw - 1; }
        } else {
            /* right end, outermost first: fuller then depth (TOS, MagiC);
             * the Amiga has its depth gadget outermost, zoom inside it */
            WORD rx = x + W, k;
            for (k = 0; k < 2; k++) {
                int depth = (k == 0) == (look == LK_AMIGA13 || look == LK_AMIGA20);
                if (depth && (kind & XK_DEPTH)) {
                    rx -= dw_; rset(&g->depth, rx, y0, dw_, gh); g->name.g_w -= dw_ - 1; rx++;
                }
                if (!depth && (kind & FULLER)) {
                    rx -= fw_; rset(&g->fuller, rx, y0, fw_, gh); g->name.g_w -= fw_ - 1; rx++;
                }
            }
        }
        y0 += gh - 1;
    }
    if (g->ib) { rset(&g->info, x, y0, W, gh); y0 += gh - 1; }

    rcx = x + W - gw;
    bry = y + H - gh;
    if (g->rc) {
        int corner = g->br || (kind & SIZER);
        start = y0;
        end = corner ? bry + 1 : y + H;
        if (grouped) {                      /* both arrows at the bottom */
            if (kind & DNARROW) { rset(&g->down, rcx, end - gh, gw, gh); end -= gh - 1; }
            if (kind & UPARROW) { rset(&g->up, rcx, end - gh, gw, gh); end -= gh - 1; }
        } else {
            if (kind & UPARROW) { rset(&g->up, rcx, start, gw, gh); start += gh - 1; }
            if (kind & DNARROW) { rset(&g->down, rcx, end - gh, gw, gh); end -= gh - 1; }
        }
        if (kind & VSLIDE) rset(&g->vtrack, rcx, start, gw, end - start);
    }
    if (g->br) {
        start = x;
        end = (g->rc || (kind & SIZER)) ? rcx + 1 : x + W;
        if (grouped) {                      /* both arrows at the right */
            if (kind & RTARROW) { rset(&g->right, end - gw, bry, gw, gh); end -= gw - 1; }
            if (kind & LFARROW) { rset(&g->left, end - gw, bry, gw, gh); end -= gw - 1; }
        } else {
            if (kind & LFARROW) { rset(&g->left, start, bry, gw, gh); start += gw - 1; }
            if (kind & RTARROW) { rset(&g->right, end - gw, bry, gw, gh); end -= gw - 1; }
        }
        if (kind & HSLIDE) rset(&g->htrack, start, bry, end - start, gh);
    }
    if (kind & SIZER) rset(&g->sizer, rcx, bry, gw, gh);

    g->work.g_x = x + 1;
    g->work.g_y = y0 + 1;
    g->work.g_w = (g->rc ? rcx : x + W - 1) - g->work.g_x;
    g->work.g_h = (g->br ? bry : y + H - 1) - g->work.g_y;
}

/* The kind the AES actually draws: the application's components plus the
 * XGEM extras (iconifier on every titled window with iconify=all, depth
 * gadget with depth=on).  Dialog windows have no frame at all. */
LONG win_ekind(WIN *w)
{
    LONG k = (UWORD)w->kind;
    if (w->is_dlg) return 0;
    if (k & (NAME | MOVER)) {
        if (G.depth_gadget) k |= XK_DEPTH;
        if (G.iconify == ICON_ALL) k |= SMALLER;
    }
    if (G.iconify == ICON_OFF) k &= ~(LONG)SMALLER;
    return k;
}

void win_calc(WORD ws, WORD type, WORD kind, const GRECT *in, GRECT *out)
{
    GRECT o; WGEOM g;
    WORD l, t, r, b;
    rset(&o, 0, 0, 400, 400);
    geom_for(ws, kind, &o, &g);
    l = g.work.g_x; t = g.work.g_y;
    r = 400 - (g.work.g_x + g.work.g_w); b = 400 - (g.work.g_y + g.work.g_h);
    if (type == 0) {       /* WC_BORDER: work -> outer */
        rset(out, in->g_x - l, in->g_y - t, in->g_w + l + r, in->g_h + t + b);
    } else {               /* WC_WORK: outer -> work */
        rset(out, in->g_x + l, in->g_y + t, in->g_w - l - r, in->g_h - t - b);
    }
}

void slider_geom(WIN *w, int vert, GRECT *track, GRECT *knob)
{
    WGEOM g;
    WSP *s = &G.ws[w->ws];
    WORD size, pos, len, kl;
    geom_for(w->ws, win_ekind(w), &w->cur, &g);
    *track = vert ? g.vtrack : g.htrack;
    *knob = *track;
    size = vert ? w->vslsize : w->hslsize;
    pos = vert ? w->vslide : w->hslide;
    len = vert ? track->g_h : track->g_w;
    kl = size < 0 ? (vert ? s->gh : s->gw) : (WORD)((long)len * size / 1000);
    if (kl < (vert ? s->gh / 2 : s->gw / 2)) kl = vert ? s->gh / 2 : s->gw / 2;
    if (kl > len) kl = len;
    if (pos < 0) pos = 0;
    if (pos > 1000) pos = 1000;
    if (vert) { knob->g_h = kl; knob->g_y = track->g_y + (WORD)((long)(len - kl) * pos / 1000); }
    else      { knob->g_w = kl; knob->g_x = track->g_x + (WORD)((long)(len - kl) * pos / 1000); }
}

/* --------------------------------------------------------------- z-order */
static void z_remove(WORD ws, WORD h)
{
    WSP *s = &G.ws[ws];
    WORD i, j;
    for (i = 0; i < s->nz; i++)
        if (s->z[i] == h) {
            for (j = i; j + 1 < s->nz; j++) s->z[j] = s->z[j + 1];
            s->nz--;
            return;
        }
}

static void z_push_top(WORD ws, WORD h)
{
    WSP *s = &G.ws[ws];
    WORD j;
    z_remove(ws, h);
    for (j = s->nz; j > 0; j--) s->z[j] = s->z[j - 1];
    s->z[0] = h;
    s->nz++;
}

static void z_push_bottom(WORD ws, WORD h)
{
    WSP *s = &G.ws[ws];
    z_remove(ws, h);
    s->z[s->nz++] = h;
}

WORD win_top(WORD ws) { return G.ws[ws].nz ? G.ws[ws].z[0] : 0; }

WORD win_find(WORD ws, WORD x, WORD y)
{
    WSP *s = &G.ws[ws];
    WORD i;
    for (i = 0; i < s->nz; i++) {
        WIN *w = win_get(s->z[i]);
        if (w && rc_inside(x, y, &w->cur)) return w->handle;
    }
    return 0;
}

/* --------------------------------------------------------- rect lists */
static WORD rc_sub(const GRECT *a, const GRECT *b, GRECT *out)
{
    GRECT i = *b;
    WORD n = 0;
    if (!rc_intersect(a, &i)) { out[0] = *a; return 1; }
    if (i.g_y > a->g_y) rset(&out[n++], a->g_x, a->g_y, a->g_w, i.g_y - a->g_y);
    if (i.g_y + i.g_h < a->g_y + a->g_h)
        rset(&out[n++], a->g_x, i.g_y + i.g_h, a->g_w, a->g_y + a->g_h - i.g_y - i.g_h);
    if (i.g_x > a->g_x) rset(&out[n++], a->g_x, i.g_y, i.g_x - a->g_x, i.g_h);
    if (i.g_x + i.g_w < a->g_x + a->g_w)
        rset(&out[n++], i.g_x + i.g_w, i.g_y, a->g_x + a->g_w - i.g_x - i.g_w, i.g_h);
    return n;
}

/* visible pieces of 'base' below z position 'depth' (windows 0..depth-1 cover it) */
static WORD visible_list(WORD ws, GRECT base, WORD depth, GRECT *rl)
{
    WSP *s = &G.ws[ws];
    WORD n = 0, i;
    GRECT d = s->desk;
    if (!rc_intersect(&d, &base)) return 0;
    rl[n++] = base;
    for (i = 0; i < depth && n; i++) {
        WIN *a = win_get(s->z[i]);
        GRECT tmp[MAX_RL];
        WORD k, m = 0;
        if (!a) continue;
        for (k = 0; k < n; k++) {
            GRECT piece[4];
            WORD c = rc_sub(&rl[k], &a->cur, piece), q;
            for (q = 0; q < c && m < MAX_RL; q++) tmp[m++] = piece[q];
        }
        kmemcpy(rl, tmp, m * sizeof(GRECT));
        n = m;
    }
    return n;
}

static WORD z_index(WORD ws, WORD h)
{
    WORD i;
    for (i = 0; i < G.ws[ws].nz; i++) if (G.ws[ws].z[i] == h) return i;
    return G.ws[ws].nz;
}

void win_rects(WIN *w, const GRECT *area, int work_only)
{
    GRECT base = work_only ? w->work : w->cur;
    mtx_lock(&G.glock, -1);
    if (area && !rc_intersect(area, &base)) w->rl_n = 0;
    else w->rl_n = w->open ? visible_list(w->ws, base, z_index(w->ws, w->handle), w->rl) : 0;
    w->rl_i = 0;
    mtx_unlock(&G.glock);
}

static GRECT desk_rl[XG_MAXWS][MAX_RL];
static WORD  desk_rl_n[XG_MAXWS], desk_rl_i[XG_MAXWS];

void desk_rects(WORD ws, const GRECT *area)
{
    GRECT base = G.ws[ws].desk;
    mtx_lock(&G.glock, -1);
    if (area && !rc_intersect(area, &base)) desk_rl_n[ws] = 0;
    else desk_rl_n[ws] = visible_list(ws, base, G.ws[ws].nz, desk_rl[ws]);
    desk_rl_i[ws] = 0;
    mtx_unlock(&G.glock);
}

/* -------------------------------------------------------------- drawing */
/* ------------------------------------------------------------------
 * Frames in the workspace's theme (aes_theme.c).  TOS 4: bevelled grey
 * with 16 colours, the monochrome TOS look (dithered active title) with
 * fewer.  TOS 2: always flat.  MagiC: TOS 4 bevels, a striped active title
 * and the scroll arrows grouped at the end of each bar.  AmigaOS 1.3: flat
 * white/blue title bars with line-drawn Workbench gadgets.  AmigaOS 2.0:
 * grey bevels, blue active border, left-aligned titles.  The window
 * rectangle and work area are identical in every theme.
 */
#define P_WHITE 0
#define P_BLACK 1
#define P_FACE  8
#define P_DARK  9

static int amiga(const THEME *t) { return t->look == LK_AMIGA13 || t->look == LK_AMIGA20; }

static void hline(WORD vh, WORD x1, WORD x2, WORD y, WORD c) { xv_line(vh, x1, y, x2, y, c, MD_REPLACE); }
static void vline(WORD vh, WORD x, WORD y1, WORD y2, WORD c) { xv_line(vh, x, y1, x, y2, c, MD_REPLACE); }

/* raised (in = 0) or sunken panel: face fill, light top/left, shadow
 * bottom/right; TOS/MagiC add a black outline, Amiga 2.0 does not */
static void tbevel(WORD vh, const THEME *t, const GRECT *r, WORD face, int in)
{
    WORD x1 = r->g_x, y1 = r->g_y, x2 = r->g_x + r->g_w - 1, y2 = r->g_y + r->g_h - 1;
    WORD lt = in ? t->shadow : t->light, rb = in ? t->light : t->shadow, o = 1;
    if (r->g_w <= 2 || r->g_h <= 2) return;
    xv_fill(vh, r, face, 1, 1, MD_REPLACE);
    if (t->look == LK_AMIGA20) o = 0;
    else xv_frame(vh, r, t->outline, 1);
    hline(vh, x1 + o, x2 - o, y1 + o, lt);
    vline(vh, x1 + o, y1 + o, y2 - o, lt);
    hline(vh, x1 + o, x2 - o, y2 - o, rb);
    vline(vh, x2 - o, y1 + o, y2 - o, rb);
}

static void glyph_at(WORD vh, const GRECT *r, WORD glyph, WORD col)
{
    char s[2];
    VWK *v = vwk_get(vh);
    WORD ch = v && v->t_font ? v->t_font->form_height : 8;
    s[0] = (char)glyph; s[1] = 0;
    xv_text(vh, r->g_x + (r->g_w - 8) / 2, r->g_y + (r->g_h - ch) / 2, s, col, MD_TRANS, 0);
}

/* horizontal pixels per vertical pixel of the same physical length:
 * medium resolution pixels are half as wide as they are tall */
static WORD xaspect(WORD ws)
{
    return surf_tallpx(&g_surf[ws]) ? 2 : 1;
}

/* a box of physical size 'u' (in scan lines) wide and high, centred */
static void sq(WORD ws, const GRECT *r, WORD u, WORD dx, WORD dy, GRECT *b)
{
    WORD w = u * xaspect(ws);
    if (w > r->g_w - 4) w = r->g_w - 4;
    if (u > r->g_h - 4) u = r->g_h - 4;
    rset(b, r->g_x + (r->g_w - w) / 2 + dx * xaspect(ws), r->g_y + (r->g_h - u) / 2 + dy, w, u);
}

/* filled arrow head pointing up/down/left/right, line by line */
static void arrow(WORD ws, WORD vh, const GRECT *r, WORD dir, WORD col)
{
    WORD ax = xaspect(ws), n = (r->g_h - 4) / 2, i, cx = r->g_x + r->g_w / 2, cy = r->g_y + r->g_h / 2;
    if (n > 4) n = 4;
    if (n < 2) n = 2;
    for (i = 0; i < n; i++) {
        WORD half = i * ax;
        switch (dir) {
        case GL_UP:    hline(vh, cx - half, cx + half, cy - n / 2 + i, col); break;
        case GL_DOWN:  hline(vh, cx - half, cx + half, cy + n / 2 - i, col); break;
        case GL_LEFT:  { WORD x = cx - (n / 2 - i) * ax; xv_fill(vh, &(GRECT){ x, cy - i, ax, 2 * i + 1 }, col, 1, 1, MD_REPLACE); break; }
        default:       { WORD x = cx + (n / 2 - i) * ax; xv_fill(vh, &(GRECT){ x, cy - i, ax, 2 * i + 1 }, col, 1, 1, MD_REPLACE); break; }
        }
    }
}

/* filled right triangle in the corner 'c' (0 top-left, 1 bottom-right) */
static void tri(WORD ws, WORD vh, const GRECT *b, int c, WORD col)
{
    WORD i, h = b->g_h, ax = xaspect(ws);
    for (i = 0; i < h; i++) {
        WORD len = (WORD)((long)b->g_w * (c ? i + 1 : h - i) / h);
        if (len < ax) len = ax;
        if (c) hline(vh, b->g_x + b->g_w - len, b->g_x + b->g_w - 1, b->g_y + i, col);
        else   hline(vh, b->g_x, b->g_x + len - 1, b->g_y + i, col);
    }
}

/* ------------------------------------------------------------------
 * Workbench artwork, measured from real Workbench 1.3 and 2.x screens.
 * Coordinates are in Amiga hires pixels and non-interlaced lines, which
 * are exactly ST medium resolution pixels; low resolution halves the
 * widths, the 640x400 mono screen doubles the heights.
 */
typedef struct { WORD ws, vh, ox, oy; } ART;

static WORD hx(WORD ws, WORD n) { return surf_narrow(&g_surf[ws]) ? (n + 1) / 2 : n; }
static WORD vy(WORD ws, WORD n) { return surf_hires(&g_surf[ws]) ? 2 * n : n; }

/* centre a w x h (Amiga units) picture in r */
static void art_at(ART *a, WORD ws, WORD vh, const GRECT *r, WORD w, WORD h)
{
    a->ws = ws; a->vh = vh;
    a->ox = r->g_x + (r->g_w - hx(ws, w)) / 2;
    a->oy = r->g_y + (r->g_h - vy(ws, h)) / 2;
}

static void ar(const ART *a, WORD x, WORD y, WORD w, WORD h, WORD col)
{
    GRECT r;
    WORD x1 = hx(a->ws, x), x2 = hx(a->ws, x + w);
    if (x2 <= x1) x2 = x1 + 1;
    rset(&r, a->ox + x1, a->oy + vy(a->ws, y), x2 - x1, vy(a->ws, h));
    xv_fill(a->vh, &r, col, 1, 1, MD_REPLACE);
}

/* box outline: vertical sides 'sw' pixels wide, horizontal 1 line */
static void abox(const ART *a, WORD x, WORD y, WORD w, WORD h, WORD sw, WORD col)
{
    ar(a, x, y, w, 1, col);
    ar(a, x, y + h - 1, w, 1, col);
    ar(a, x, y, sw, h, col);
    ar(a, x + w - sw, y, sw, h, col);
}

/* -------- Workbench 1.3: blue line art on white, black fills -------- */
static void wb13_glyph(WORD ws, WORD vh, const GRECT *r, WORD glyph, WORD B, WORD Wt, WORD K)
{
    ART a;
    WORD i;
    switch (glyph) {
    case GL_CLOSE:                                   /* square with a dot */
        art_at(&a, ws, vh, r, 16, 8);
        abox(&a, 0, 0, 16, 8, 2, B);
        ar(&a, 6, 3, 4, 2, K);
        break;
    case GL_DEPTH + 0x10:                            /* to back: outline behind... in front of */
        art_at(&a, ws, vh, r, 18, 8);
        abox(&a, 0, 0, 14, 6, 2, B);
        ar(&a, 4, 2, 14, 6, K);
        break;
    case GL_DEPTH + 0x20:                            /* to front: white box over a black one */
        art_at(&a, ws, vh, r, 18, 8);
        ar(&a, 0, 0, 14, 5, K);
        ar(&a, 4, 1, 14, 7, Wt);
        abox(&a, 4, 1, 14, 7, 2, B);
        break;
    case GL_UP: case GL_DOWN: {                      /* cap, two pairs of arms, shaft */
        WORD f = glyph == GL_DOWN;
        art_at(&a, ws, vh, r, 14, 6);
        for (i = 0; i < 6; i++) {
            WORD y = f ? 5 - i : i;
            ar(&a, 6, y, 2, 1, B);
            if (i == 0) ar(&a, 4, y, 6, 1, B);
            if (i == 1) { ar(&a, 2, y, 2, 1, B); ar(&a, 10, y, 2, 1, B); }
            if (i == 2) { ar(&a, 0, y, 2, 1, B); ar(&a, 12, y, 2, 1, B); }
        }
        break;
    }
    case GL_LEFT: case GL_RIGHT: {                   /* head of 3-pixel strokes and a shaft */
        static const WORD sx[7] = { 4, 2, 0, 0, 0, 2, 4 };
        WORD f = glyph == GL_RIGHT;
        art_at(&a, ws, vh, r, 11, 7);
        for (i = 0; i < 7; i++) ar(&a, f ? 11 - sx[i] - 3 : sx[i], i, 3, 1, B);
        ar(&a, 0, 3, 11, 1, B);
        break;
    }
    case GL_SIZE:                                    /* small box over a bigger one */
        art_at(&a, ws, vh, r, 12, 7);
        abox(&a, 0, 0, 6, 3, 2, B);
        abox(&a, 4, 2, 8, 5, 2, B);
        break;
    case GL_FULL:                                    /* (1.3 has none: the 2.x zoom shape) */
        art_at(&a, ws, vh, r, 12, 7);
        abox(&a, 0, 0, 12, 7, 2, B);
        abox(&a, 0, 0, 6, 4, 2, B);
        break;
    case GL_ICONIFY:
        art_at(&a, ws, vh, r, 12, 7);
        abox(&a, 0, 0, 12, 7, 2, B);
        ar(&a, 2, 4, 4, 2, K);
        break;
    }
}

/* -------- Workbench 2.x: black line art, white (active) highlights -------- */
static void wb2_glyph(WORD ws, WORD vh, const GRECT *r, WORD glyph, WORD K, WORD hi, WORD grey)
{
    ART a;
    WORD i;
    switch (glyph) {
    case GL_CLOSE:                                   /* small box */
        art_at(&a, ws, vh, r, 5, 5);
        ar(&a, 0, 0, 5, 5, hi);
        abox(&a, 0, 0, 5, 5, 1, K);
        break;
    case GL_FULL:                                    /* zoom: box with a box in its corner */
        art_at(&a, ws, vh, r, 13, 7);
        abox(&a, 0, 0, 13, 7, 1, K);
        ar(&a, 0, 0, 7, 4, hi);
        abox(&a, 0, 0, 7, 4, 2, K);
        break;
    case GL_DEPTH:                                   /* grey box behind a highlighted one */
        art_at(&a, ws, vh, r, 14, 7);
        ar(&a, 0, 0, 10, 5, grey);
        abox(&a, 0, 0, 10, 5, 1, K);
        ar(&a, 4, 2, 10, 5, hi);
        abox(&a, 4, 2, 10, 5, 1, K);
        break;
    case GL_UP: case GL_DOWN:                        /* chevron, 2-pixel strokes */
        art_at(&a, ws, vh, r, 10, 3);
        for (i = 0; i < 3; i++) {
            WORD y = glyph == GL_UP ? i : 2 - i;
            ar(&a, 4 - 2 * i, y, 2, 1, K);
            ar(&a, 4 + 2 * i, y, 2, 1, K);
        }
        break;
    case GL_LEFT: case GL_RIGHT: {
        static const WORD sx[5] = { 4, 2, 0, 2, 4 };
        art_at(&a, ws, vh, r, 6, 5);
        for (i = 0; i < 5; i++) ar(&a, glyph == GL_LEFT ? sx[i] : 4 - sx[i], i, 2, 1, K);
        break;
    }
    case GL_SIZE:                                    /* white wedge under a black diagonal */
        art_at(&a, ws, vh, r, 11, 6);
        for (i = 0; i < 5; i++) {
            ar(&a, 8 - 2 * i, i, 2, 1, K);
            if (i) ar(&a, 10 - 2 * i, i, 2 * i, 1, hi);
            ar(&a, 10, i, 1, 1, K);
        }
        ar(&a, 0, 5, 11, 1, K);
        break;
    case GL_ICONIFY:
        art_at(&a, ws, vh, r, 13, 7);
        abox(&a, 0, 0, 13, 7, 1, K);
        ar(&a, 1, 4, 4, 2, K);
        break;
    }
}

/* raised (or, pressed, sunken) Workbench 2 panel without an outline */
static void wb2_panel(WORD vh, const THEME *t, const GRECT *r, WORD face, int in)
{
    WORD x1 = r->g_x, y1 = r->g_y, x2 = r->g_x + r->g_w - 1, y2 = r->g_y + r->g_h - 1;
    xv_fill(vh, r, face, 1, 1, MD_REPLACE);
    hline(vh, x1, x2, y1, in ? t->shadow : t->light);
    vline(vh, x1, y1, y2, in ? t->shadow : t->light);
    hline(vh, x1, x2, y2, in ? t->light : t->shadow);
    vline(vh, x2, y1, y2, in ? t->light : t->shadow);
}

/* ------------------------------------------------------------------
 * The other desktops: Windows 3.1 and 95, CDE (Motif), Window Maker
 * (NeXTSTEP) and Sunset.  Gadgets are bevelled buttons with line-drawn
 * glyphs; Windows 95 and Window Maker put smaller buttons on the title
 * bar's own colour.
 */
static int other(const THEME *t) { return t->look >= LK_WIN31; }

/* Windows 95's two-step bevel: white and black outside, the face's own
 * light and grey inside */
static void w95_bevel(WORD vh, const THEME *t, const GRECT *r, WORD face, int in)
{
    WORD x1 = r->g_x, y1 = r->g_y, x2 = r->g_x + r->g_w - 1, y2 = r->g_y + r->g_h - 1;
    if (r->g_w <= 3 || r->g_h <= 3) return;
    xv_fill(vh, r, face, 1, 1, MD_REPLACE);
    hline(vh, x1, x2, y1, in ? t->outline : t->light);
    vline(vh, x1, y1, y2, in ? t->outline : t->light);
    hline(vh, x1, x2, y2, in ? t->light : t->outline);
    vline(vh, x2, y1, y2, in ? t->light : t->outline);
    hline(vh, x1 + 1, x2 - 1, in ? y1 + 1 : y2 - 1, t->shadow);
    vline(vh, in ? x1 + 1 : x2 - 1, y1 + 1, y2 - 1, t->shadow);
}

static void o_bevel(WORD vh, const THEME *t, const GRECT *r, WORD face, int in)
{
    if (t->look == LK_WIN95) w95_bevel(vh, t, r, face, in);
    else if (t->look == LK_CDE) {       /* Motif: no outline, the light and dark edges only */
        GRECT o = *r;
        wb2_panel(vh, t, r, face, in);
        o.g_x++; o.g_y++; o.g_w -= 2; o.g_h -= 2;
        if (o.g_w > 2 && o.g_h > 2) {
            hline(vh, o.g_x, o.g_x + o.g_w - 1, o.g_y, in ? t->shadow : t->light);
            vline(vh, o.g_x, o.g_y, o.g_y + o.g_h - 1, in ? t->shadow : t->light);
            hline(vh, o.g_x, o.g_x + o.g_w - 1, o.g_y + o.g_h - 1, in ? t->light : t->shadow);
            vline(vh, o.g_x + o.g_w - 1, o.g_y, o.g_y + o.g_h - 1, in ? t->light : t->shadow);
        }
    } else tbevel(vh, t, r, face, in);
}

/* a 2-pixel cross in b */
static void cross(WORD ws, WORD vh, const GRECT *b, WORD col)
{
    WORD i, n = b->g_h, ax = xaspect(ws);
    for (i = 0; i < n; i++) {
        WORD dx = (WORD)((long)(b->g_w - 2 * ax) * i / (n > 1 ? n - 1 : 1));
        xv_fill(vh, &(GRECT){ b->g_x + dx, b->g_y + i, 2 * ax, 1 }, col, 1, 1, MD_REPLACE);
        xv_fill(vh, &(GRECT){ b->g_x + b->g_w - 2 * ax - dx, b->g_y + i, 2 * ax, 1 }, col, 1, 1, MD_REPLACE);
    }
}

static void o_glyph(WORD ws, WORD vh, const THEME *t, const GRECT *r, WORD glyph, WORD col)
{
    GRECT b;
    WORD u = r->g_h - 8;
    if (u < 3) u = 3;
    switch (glyph) {
    case GL_UP: case GL_DOWN: case GL_LEFT: case GL_RIGHT:
        arrow(ws, vh, r, glyph, col);
        return;
    case GL_CLOSE:
        if (t->look == LK_WIN31) {          /* the system menu: a white bar with a shadow */
            sq(ws, r, 3, 0, 0, &b);
            b.g_w = r->g_w * 3 / 5; b.g_x = r->g_x + (r->g_w - b.g_w) / 2 - 1;
            xv_fill(vh, &(GRECT){ b.g_x + 2, b.g_y + 2, b.g_w, b.g_h }, t->shadow, 1, 1, MD_REPLACE);
            xv_fill(vh, &b, t->light, 1, 1, MD_REPLACE);
            xv_frame(vh, &b, t->outline, 1);
        } else if (t->look == LK_CDE) {     /* the window menu: a raised bar */
            sq(ws, r, 4, 0, 0, &b);
            b.g_w = r->g_w * 3 / 5; b.g_x = r->g_x + (r->g_w - b.g_w) / 2;
            o_bevel(vh, t, &b, t->face, 0);
        } else {
            sq(ws, r, u, 0, 0, &b);
            cross(ws, vh, &b, col);
        }
        return;
    case GL_FULL:
        if (t->look == LK_WIN31) { arrow(ws, vh, r, GL_UP, col); return; }
        if (t->look == LK_CDE) {            /* maximize: a large raised square */
            sq(ws, r, r->g_h - 8, 0, 0, &b);
            o_bevel(vh, t, &b, t->face, 0);
            return;
        }
        sq(ws, r, u, 0, 0, &b);
        xv_frame(vh, &b, col, 1);
        hline(vh, b.g_x, b.g_x + b.g_w - 1, b.g_y + 1, col);   /* a window's title */
        return;
    case GL_ICONIFY:
        if (t->look == LK_WIN31) { arrow(ws, vh, r, GL_DOWN, col); return; }
        if (t->look == LK_CDE) {            /* minimize: a small raised square */
            sq(ws, r, 4, 0, 0, &b);
            o_bevel(vh, t, &b, t->face, 0);
            return;
        }
        sq(ws, r, u, 0, 0, &b);
        if (t->look == LK_WIN95)            /* an underscore */
            xv_fill(vh, &(GRECT){ b.g_x, b.g_y + b.g_h - 2, b.g_w * 2 / 3, 2 }, col, 1, 1, MD_REPLACE);
        else {                              /* a miniature window */
            GRECT m = { b.g_x, b.g_y + b.g_h / 2, b.g_w / 2, b.g_h - b.g_h / 2 };
            xv_frame(vh, &m, col, 1);
        }
        return;
    case GL_DEPTH: {
        WORD bw, bh;
        sq(ws, r, u, 0, 0, &b);
        bw = b.g_w * 2 / 3; bh = b.g_h * 2 / 3;
        xv_frame(vh, &(GRECT){ b.g_x, b.g_y, bw, bh }, col, 1);
        xv_fill(vh, &(GRECT){ b.g_x + b.g_w - bw, b.g_y + b.g_h - bh, bw, bh }, t->face, 1, 1, MD_REPLACE);
        xv_frame(vh, &(GRECT){ b.g_x + b.g_w - bw, b.g_y + b.g_h - bh, bw, bh }, col, 1);
        return;
    }
    case GL_SIZE: {
        WORD i, x2 = r->g_x + r->g_w - 3, y2 = r->g_y + r->g_h - 3, n = r->g_h - 5;
        if (t->look == LK_WIN95) {          /* the grip: diagonal ridges */
            for (i = 1; i < n; i += 4) {
                xv_line(vh, x2 - i * xaspect(ws), y2, x2, y2 - i, t->light, MD_REPLACE);
                xv_line(vh, x2 - (i + 1) * xaspect(ws), y2, x2, y2 - i - 1, t->shadow, MD_REPLACE);
                xv_line(vh, x2 - (i + 2) * xaspect(ws), y2, x2, y2 - i - 2, t->shadow, MD_REPLACE);
            }
        } else if (t->look != LK_WIN31) {   /* a corner */
            hline(vh, r->g_x + 3, x2, y2, col);
            vline(vh, x2, r->g_y + 3, y2, col);
        }
        return;
    }
    }
}

/* in_bar: a title-bar gadget (not the menu bar's) */
static void o_gadget(WORD ws, WORD vh, const THEME *t, const GRECT *r, WORD glyph, int sel, int top, int in_bar)
{
    GRECT b = *r;
    WORD col = t->text;
    if (in_bar && (t->look == LK_WIN95 || t->look == LK_WMAKER)) {
        /* a smaller button on the bar's colour */
        xv_fill(vh, r, top ? t->act : t->inact, 1, 1, MD_REPLACE);
        b.g_x += 1; b.g_y += 2; b.g_w -= 3; b.g_h -= 4;
    }
    o_bevel(vh, t, &b, in_bar && t->look == LK_CDE ? (top ? t->act : t->inact) : t->face, sel);
    if (sel) { b.g_x++; b.g_y++; }
    o_glyph(ws, vh, t, &b, glyph, col);
}

/* Sunset's active title: orange to magenta in bands, each blended into the next */
static void sunset_bar(WORD vh, const THEME *t, const GRECT *n)
{
    static const WORD band[] = { 16 + 36 * 5 + 6 * 3, 16 + 36 * 5 + 6 * 2, 16 + 36 * 5 + 6 * 1 + 1,
                                 16 + 36 * 5 + 6 * 1 + 2, 16 + 36 * 4 + 3, 16 + 36 * 3 + 3 };
    WORD k, nb = (WORD)(sizeof band / sizeof band[0]);
    if (t->act < 16) { xv_fill(vh, n, t->act, 1, 1, MD_REPLACE); return; }
    for (k = 0; k < nb; k++) {
        WORD x1 = n->g_x + (WORD)((long)n->g_w * k / nb), x2 = n->g_x + (WORD)((long)n->g_w * (k + 1) / nb);
        GRECT a = { x1, n->g_y, (x2 - x1 + 1) / 2, n->g_h }, h = { a.g_x + a.g_w, n->g_y, x2 - x1 - a.g_w, n->g_h };
        xv_fill(vh, &a, band[k], 1, 1, MD_REPLACE);
        xv_fill(vh, &h, band[k], 1, 1, MD_REPLACE);
        if (k + 1 < nb) xv_fill(vh, &h, band[k + 1], 2, 4, MD_TRANS);
    }
}

static void gadget_t(WORD ws, WORD vh, const GRECT *r, WORD glyph, int sel, int top)
{
    const THEME *t = th_get(ws);
    if (r->g_w <= 0) return;
    if (other(t)) {
        o_gadget(ws, vh, t, r, glyph, sel, top,
                 glyph == GL_CLOSE || glyph == GL_FULL || glyph == GL_ICONIFY || glyph == GL_DEPTH);
        return;
    }
    switch (t->look) {
    case LK_AMIGA13: {
        /* white gadgets, 2-pixel blue separators, blue line art */
        WORD bg = t->act, fg = t->act_text, sep = hx(ws, 2);
        if (sel) { bg = t->act_text; fg = t->act; }
        xv_fill(vh, r, bg, 1, 1, MD_REPLACE);
        xv_fill(vh, &(GRECT){ r->g_x, r->g_y, sep, r->g_h }, t->act_text, 1, 1, MD_REPLACE);
        if (glyph == GL_DEPTH) {                     /* one slot, two gadgets: back | front */
            GRECT a = *r, b2 = *r;
            a.g_x += sep; a.g_w = r->g_w / 2 - sep;
            b2.g_x = r->g_x + r->g_w / 2; b2.g_w = r->g_w - r->g_w / 2;
            wb13_glyph(ws, vh, &a, GL_DEPTH + 0x10, fg, bg, t->shadow);
            xv_fill(vh, &(GRECT){ b2.g_x, r->g_y, sep, r->g_h }, t->act_text, 1, 1, MD_REPLACE);
            b2.g_x += sep; b2.g_w -= sep;
            wb13_glyph(ws, vh, &b2, GL_DEPTH + 0x20, fg, bg, t->shadow);
        } else {
            GRECT a = *r;
            a.g_x += sep; a.g_w -= sep;
            wb13_glyph(ws, vh, &a, glyph, fg, bg, t->shadow);
        }
        return;
    }
    case LK_AMIGA20:
        if (t->is3d) {
            WORD face = top ? t->act : t->inact;
            wb2_panel(vh, t, r, face, sel);
            wb2_glyph(ws, vh, r, glyph, t->shadow, top ? t->light : t->face, t->face);
        } else {
            xv_fill(vh, r, sel ? 1 : 0, 1, 1, MD_REPLACE);
            xv_frame(vh, r, 1, 1);
            wb2_glyph(ws, vh, r, glyph, sel ? 0 : 1, sel ? 1 : 0, sel ? 1 : 0);
        }
        return;
    }
    if (t->is3d) tbevel(vh, t, r, t->face, sel);
    else {
        xv_fill(vh, r, sel ? P_BLACK : P_WHITE, 1, 1, MD_REPLACE);
        xv_frame(vh, r, P_BLACK, 1);
    }
    if (t->look == LK_MAGIC && glyph == GL_SIZE) {      /* MagiC: a black corner wedge */
        GRECT b;
        WORD o = sel && t->is3d ? 1 : 0;
        rset(&b, r->g_x + 3 + o, r->g_y + 3 + o, r->g_w - 6, r->g_h - 6);
        tri(ws, vh, &b, 0, sel && !t->is3d ? P_WHITE : P_BLACK);
        return;
    }
    if (glyph == GL_ICONIFY || glyph == GL_DEPTH) {
        WORD col = sel && !t->is3d ? P_WHITE : P_BLACK, o = sel && t->is3d ? 1 : 0;
        WORD x = r->g_x + o, y = r->g_y + o, w = r->g_w, h = r->g_h;
        GRECT b;
        if (glyph == GL_ICONIFY) {                /* a small bar at the bottom */
            rset(&b, x + w / 2 - 3, y + h - 6, 6, 3);
            xv_fill(vh, &b, col, 1, 1, MD_REPLACE);
        } else {                                   /* depth: two overlapping boxes */
            WORD bw = w / 2, bh = h / 2;
            rset(&b, x + 3, y + 2, bw, bh);
            xv_frame(vh, &b, col, 1);
            rset(&b, x + w - 3 - bw, y + h - 3 - bh, bw, bh);
            xv_fill(vh, &b, sel && !t->is3d ? P_BLACK : P_WHITE, 1, 1, MD_REPLACE);
            xv_frame(vh, &b, col, 1);
        }
    } else if (glyph) glyph_at(vh, r, glyph, sel && !t->is3d ? P_WHITE : P_BLACK);
}
static void gadget(WORD ws, WORD vh, const GRECT *r, WORD glyph, int sel) { gadget_t(ws, vh, r, glyph, sel, 1); }

/* the menu bar's workspace gadget: on an Amiga, the screen's depth
 * gadget(s): 1.3 back and front on the white bar, 2.x a grey panel */
void draw_depth_gadget(WORD ws, WORD vh, const GRECT *r, int sel)
{
    const THEME *t = th_get(ws);
    if (t->look == LK_AMIGA13) {             /* a single Workbench 1.3 depth gadget */
        WORD bg = sel ? t->act_text : t->act, fg = sel ? t->act : t->act_text, sep = hx(ws, 2);
        GRECT a = *r;
        xv_fill(vh, r, bg, 1, 1, MD_REPLACE);
        xv_fill(vh, &(GRECT){ r->g_x, r->g_y, sep, r->g_h }, t->act_text, 1, 1, MD_REPLACE);
        a.g_x += sep; a.g_w -= sep;
        wb13_glyph(ws, vh, &a, GL_DEPTH + 0x20, fg, bg, t->shadow);
        return;
    }
    if (t->look == LK_AMIGA20 && t->is3d) {
        wb2_panel(vh, t, r, t->face, sel);
        wb2_glyph(ws, vh, r, GL_DEPTH, t->shadow, t->light, t->face);
        return;
    }
    if (other(t)) { o_gadget(ws, vh, t, r, GL_DEPTH, sel, 1, 0); return; }
    gadget(ws, vh, r, GL_DEPTH, sel);
}

static void slider_t(WORD ws, WORD vh, const GRECT *tr, const GRECT *k, int top)
{
    const THEME *t = th_get(ws);
    switch (t->look) {
    case LK_AMIGA13: {
        /* white border, blue channel 2 pixels in, white knob 2 pixels in */
        GRECT ch = *tr, kk = *k;
        WORD vert = tr->g_h > tr->g_w, sx = hx(ws, 2), sy = vy(ws, 1);
        xv_fill(vh, tr, t->act, 1, 1, MD_REPLACE);
        if (vert) { ch.g_x += sx; ch.g_w -= 2 * sx; kk.g_x = ch.g_x + sx; kk.g_w = ch.g_w - 2 * sx; kk.g_y += sy; kk.g_h -= 2 * sy; }
        else { ch.g_y += sy; ch.g_h -= 2 * sy; kk.g_y = ch.g_y + sy; kk.g_h = ch.g_h - 2 * sy; kk.g_x += sx; kk.g_w -= 2 * sx; }
        xv_fill(vh, &ch, t->act_text, 1, 1, MD_REPLACE);
        xv_fill(vh, &kk, t->act, 1, 1, MD_REPLACE);
        return;
    }
    case LK_AMIGA20:
        if (t->is3d) {
            /* the border's own colour with a black-outlined knob, white when active */
            GRECT kk = *k;
            WORD vert = tr->g_h > tr->g_w;
            xv_fill(vh, tr, top ? t->act : t->inact, 1, 1, MD_REPLACE);
            if (vert) { kk.g_x = tr->g_x + hx(ws, 4); kk.g_w = tr->g_w - 2 * hx(ws, 4); kk.g_y += vy(ws, 1); kk.g_h -= 2 * vy(ws, 1); }
            else { kk.g_y = tr->g_y + vy(ws, 2); kk.g_h = tr->g_h - 2 * vy(ws, 2); kk.g_x += hx(ws, 2); kk.g_w -= 2 * hx(ws, 2); }
            xv_fill(vh, &kk, top ? t->light : t->face, 1, 1, MD_REPLACE);
            xv_frame(vh, &kk, t->shadow, 1);
            return;
        }
        break;
    case LK_WIN31: case LK_WIN95:
        /* a light grey checker; 3.1 frames it */
        xv_fill(vh, tr, t->light, 1, 1, MD_REPLACE);
        xv_fill(vh, tr, t->face, 2, 4, MD_TRANS);
        if (t->look == LK_WIN31) xv_frame(vh, tr, t->outline, 1);
        o_bevel(vh, t, k, t->face, 0);
        return;
    case LK_CDE: case LK_WMAKER: case LK_SUNSET: {
        /* a sunken trough; the knob has a groove (CDE) or a dimple (NeXT) */
        WORD vert = tr->g_h > tr->g_w, cx = k->g_x + k->g_w / 2, cy = k->g_y + k->g_h / 2;
        xv_fill(vh, tr, t->track, 1, 1, MD_REPLACE);
        if (t->look == LK_CDE) wb2_panel(vh, t, tr, t->track, 1);
        o_bevel(vh, t, k, t->face, 0);
        if (t->look == LK_CDE && (vert ? k->g_h : k->g_w) > 8) {
            if (vert) { hline(vh, k->g_x + 2, k->g_x + k->g_w - 3, cy, t->shadow); hline(vh, k->g_x + 2, k->g_x + k->g_w - 3, cy + 1, t->light); }
            else { vline(vh, cx, k->g_y + 2, k->g_y + k->g_h - 3, t->shadow); vline(vh, cx + 1, k->g_y + 2, k->g_y + k->g_h - 3, t->light); }
        } else if (t->look == LK_WMAKER && k->g_w > 8 && k->g_h > 8) {
            GRECT d = { cx - 2 * xaspect(ws), cy - 2, 4 * xaspect(ws), 4 };
            wb2_panel(vh, t, &d, t->face, 1);
        }
        return;
    }
    }
    if (t->is3d) {
        xv_fill(vh, tr, t->face, 1, 1, MD_REPLACE);
        xv_fill(vh, tr, t->shadow, 2, 4, MD_TRANS);          /* mid grey track */
        xv_frame(vh, tr, t->outline, 1);
        tbevel(vh, t, k, t->face, 0);
    } else {
        xv_fill(vh, tr, P_WHITE, 1, 1, MD_REPLACE);
        xv_fill(vh, tr, P_BLACK, 2, 2, MD_TRANS);        /* dotted track */
        xv_frame(vh, tr, P_BLACK, 1);
        xv_fill(vh, k, P_WHITE, 1, 1, MD_REPLACE);
        xv_frame(vh, k, P_BLACK, 1);
    }
}

/* draws the label and returns where it ends (for the title decorations) */
static WORD bar_text(WORD ws, WORD vh, const GRECT *r, const char *txt, int centre, int top)
{
    WSP *s = &G.ws[ws];
    const THEME *t = th_get(ws);
    WORD len = (WORD)kstrlen(txt), tw, tx, col, centre_in = centre;
    if (amiga(t) || t->look == LK_WIN95 || t->look == LK_SUNSET) centre = 0;     /* titles on the left */
    if (len * s->cellw > r->g_w - 8) len = (r->g_w - 8) / s->cellw;
    if (len <= 0) return r->g_x;
    tw = len * s->cellw;
    tx = centre ? r->g_x + (r->g_w - tw) / 2 : r->g_x + (amiga(t) ? hx(ws, 6) : 4);
    if (centre && top && t->look == LK_FLAT) {
        GRECT lab;                                     /* label over the dither */
        rset(&lab, tx - 4, r->g_y + 2, tw + 8, r->g_h - 4);
        xv_fill(vh, &lab, P_WHITE, 1, 1, MD_REPLACE);
    }
    switch (t->look) {
    case LK_AMIGA13: case LK_AMIGA20:
        /* title bars change colour when active; the info line is panel text */
        col = !centre_in ? t->text : top ? t->act_text : t->inact_text; break;
    default:
        col = other(t) ? (!centre_in ? t->text : top ? t->act_text : t->inact_text)
            : (t->is3d && !top) ? t->dim : t->text;
    }
    if (t->look == LK_SUNSET && centre_in && top)      /* a shadow keeps it readable on the gradient */
        xv_textn(vh, tx + 1, r->g_y + (r->g_h - s->cellh) / 2 + 1, txt, len, t->outline, MD_TRANS, 0);
    xv_textn(vh, tx, r->g_y + (r->g_h - s->cellh) / 2, txt, len, col, MD_TRANS,
             t->look == LK_WIN95 && centre_in ? 1 : 0);    /* Windows 95: bold */
    if (centre && top && t->look == LK_MAGIC) {        /* a rule either side of the name */
        WORD y = r->g_y + r->g_h / 2 - 1, gap = s->cellw, lc = t->is3d ? t->text : P_BLACK;
        xv_fill(vh, &(GRECT){ r->g_x + 4, y, tx - gap - r->g_x - 4, 2 }, lc, 1, 1, MD_REPLACE);
        xv_fill(vh, &(GRECT){ tx + tw + gap, y, r->g_x + r->g_w - 4 - (tx + tw + gap), 2 }, lc, 1, 1, MD_REPLACE);
    }
    return tx + tw;
}

static void title_bar(WORD ws, WORD vh, const GRECT *n, int top)
{
    const THEME *t = th_get(ws);
    switch (t->look) {
    case LK_AMIGA13:                    /* white in both states; the rules come later */
        xv_fill(vh, n, t->act, 1, 1, MD_REPLACE);
        xv_fill(vh, &(GRECT){ n->g_x, n->g_y, hx(ws, 2), n->g_h }, t->act_text, 1, 1, MD_REPLACE);
        return;
    case LK_AMIGA20:
        if (t->is3d) { wb2_panel(vh, t, n, top ? t->act : t->inact, 0); return; }
        xv_fill(vh, n, top ? 1 : 0, 1, 1, MD_REPLACE);
        xv_frame(vh, n, 1, 1);
        return;
    case LK_MAGIC:
        if (t->is3d) tbevel(vh, t, n, t->face, 0);
        else { xv_fill(vh, n, P_WHITE, 1, 1, MD_REPLACE); xv_frame(vh, n, P_BLACK, 1); }
        return;
    case LK_WIN95: {                    /* inside the frame's grey */
        GRECT b = *n;
        xv_fill(vh, n, t->face, 1, 1, MD_REPLACE);
        b.g_x += 2; b.g_y += 2; b.g_w -= 4; b.g_h -= 2;
        xv_fill(vh, &b, top ? t->act : t->inact, 1, 1, MD_REPLACE);
        return;
    }
    case LK_CDE:                        /* a raised panel in the frame's colour */
        o_bevel(vh, t, n, top ? t->act : t->inact, 0);
        return;
    case LK_SUNSET:
        if (top) sunset_bar(vh, t, n);
        else xv_fill(vh, n, t->inact, 1, 1, MD_REPLACE);
        xv_frame(vh, n, t->outline, 1);
        return;
    case LK_WIN31: case LK_WMAKER:
        xv_fill(vh, n, top ? t->act : t->inact, 1, 1, MD_REPLACE);
        xv_frame(vh, n, t->outline, 1);
        return;
    }
    if (t->is3d) tbevel(vh, t, n, t->face, 0);
    else {
        xv_fill(vh, n, P_WHITE, 1, 1, MD_REPLACE);
        if (top) {
            GRECT d = *n;
            d.g_x += 2; d.g_y += 2; d.g_w -= 4; d.g_h -= 4;
            xv_fill(vh, &d, P_BLACK, 2, 3, MD_TRANS);
        }
        xv_frame(vh, n, P_BLACK, 1);
    }
}

/* Workbench 1.3 drag bar: two double-line blue rules after the title,
 * solid on the active window, broken (3 on, 1 off, shifting by 2 on the
 * second line) on the others */
static void amiga13_rules(WORD ws, WORD vh, const GRECT *n, WORD from, int top)
{
    const THEME *t = th_get(ws);
    WORD x1 = (from + hx(ws, 4) + 3) & ~3, x2 = n->g_x + n->g_w - 1 - hx(ws, 3), k, j;
    WORD y0 = n->g_y + vy(ws, 2), y1 = n->g_y + n->g_h - vy(ws, 4);
    if (x2 - x1 < 4) return;
    for (k = 0; k < 2; k++)
        for (j = 0; j < vy(ws, 2); j++) {
            WORD y = (k ? y1 : y0) + j;
            if (top) hline(vh, x1, x2, y, t->act_text);
            else xv_hline_pat(vh, x1, x2, y, t->act_text, (j / vy(ws, 1)) & 1 ? 0xBBBB : 0xEEEE);
        }
}

static void info_bar(WORD ws, WORD vh, const GRECT *r)
{
    const THEME *t = th_get(ws);
    if (t->is3d) tbevel(vh, t, r, t->face, 0);
    else { xv_fill(vh, r, t->face, 1, 1, MD_REPLACE); xv_frame(vh, r, t->outline, 1); }
}

#ifdef XGEM_PC
/* A border without its slider (a sizer alone, arrows alone): the track's
 * pattern, as Atari's AES has it; what is behind the window showed there. */
static void empty_track(WORD ws, WORD vh, const GRECT *r, int top)
{
    const THEME *t = th_get(ws);
    if (r->g_w <= 0 || r->g_h <= 0) return;
    if (t->look == LK_AMIGA13 || t->look == LK_AMIGA20) {
        xv_fill(vh, r, top || t->look == LK_AMIGA13 ? t->act : t->inact, 1, 1, MD_REPLACE);
    } else if (other(t)) {
        xv_fill(vh, r, t->face, 1, 1, MD_REPLACE);
    } else if (t->is3d) {
        xv_fill(vh, r, t->face, 1, 1, MD_REPLACE);
        xv_fill(vh, r, t->shadow, 2, 4, MD_TRANS);
    } else {
        xv_fill(vh, r, P_WHITE, 1, 1, MD_REPLACE);
        xv_fill(vh, r, P_BLACK, 2, 2, MD_TRANS);
    }
    xv_frame(vh, r, t->outline, 1);
}
#endif

#ifdef XGEM_AES41
static int own_bar(WIN *w, WORD k, WORD vh, const GRECT *r, const char *txt, int centre, int top);
#endif

static void draw_frame_once(WIN *w, WORD vh, int top)
{
    WGEOM g;
    WORD ws = w->ws;
    const THEME *t = th_get(ws);
    LONG ek = win_ekind(w);
    GRECT o = w->cur;
    /* Workbench 2, Windows 95 and CDE windows are bevelled all round */
    int bevelled = t->is3d && (t->look == LK_AMIGA20 || t->look == LK_WIN95 || t->look == LK_CDE);
    WORD edge = bevelled && t->look != LK_WIN95 ? t->shadow : t->outline;
    geom_for(ws, win_ekind(w), &w->cur, &g);
    xv_font(vh, 0);

    /* outline plus the heavier right/bottom edge; Workbench 2 windows
     * are bevelled all round (white top/left, black bottom/right) */
    o.g_w--; o.g_h--;
    if (bevelled) {
        hline(vh, o.g_x, o.g_x + o.g_w - 1, o.g_y, t->light);
        vline(vh, o.g_x, o.g_y, o.g_y + o.g_h - 1, t->light);
        hline(vh, o.g_x, o.g_x + o.g_w, o.g_y + o.g_h, t->shadow);
        vline(vh, o.g_x + o.g_w, o.g_y, o.g_y + o.g_h, t->shadow);
    } else xv_frame(vh, &o, t->outline, 1);
    vline(vh, w->cur.g_x + w->cur.g_w - 1, w->cur.g_y + 1, w->cur.g_y + w->cur.g_h - 1, edge);
    hline(vh, w->cur.g_x + 1, w->cur.g_x + w->cur.g_w - 1, w->cur.g_y + w->cur.g_h - 1, edge);

    if (g.tb) {
        WORD end = g.name.g_x + 2;
#ifdef XGEM_AES41
        if (own_bar(w, 0, vh, &g.name, w->name, 1, top)) ;
        else {
#endif
        title_bar(ws, vh, &g.name, top);
        if (w->name && w->name[0]) end = bar_text(ws, vh, &g.name, w->name, 1, top);
        if (t->look == LK_AMIGA13) amiga13_rules(ws, vh, &g.name, end, top);
#ifdef XGEM_AES41
        }
#endif
        if (ek & CLOSER) gadget_t(ws, vh, &g.closer, GL_CLOSE, 0, top);
        if (ek & FULLER) gadget_t(ws, vh, &g.fuller, GL_FULL, 0, top);
        if (ek & SMALLER) gadget_t(ws, vh, &g.iconify, GL_ICONIFY, 0, top);
        if (ek & XK_DEPTH) gadget_t(ws, vh, &g.depth, GL_DEPTH, 0, top);
    }
    if (g.ib) {
        info_bar(ws, vh, &g.info);
        if (t->look == LK_AMIGA13) hline(vh, g.info.g_x, g.info.g_x + g.info.g_w - 1, g.info.g_y, t->outline);
        if (w->info) bar_text(ws, vh, &g.info, w->info, 0, top);
#ifdef XGEM_AES41
        own_bar(w, 1, vh, &g.info, w->info, 0, top);
#endif
    }
#ifdef XGEM_PC
    {   /* first, so that the arrows, sliders and the sizer lie on top */
        WORD x2 = o.g_x + o.g_w, y2 = o.g_y + o.g_h;    /* o is without the heavy edge */
        GRECT r;
        if (g.rc && !(ek & VSLIDE)) {
            rset(&r, g.work.g_x + g.work.g_w, g.work.g_y - 1, x2 - g.work.g_x - g.work.g_w, y2 - g.work.g_y + 1);
            empty_track(ws, vh, &r, top);
        }
        if (g.br && !(ek & HSLIDE)) {
            rset(&r, g.work.g_x - 1, g.work.g_y + g.work.g_h, x2 - g.work.g_x + 1, y2 - g.work.g_y - g.work.g_h);
            empty_track(ws, vh, &r, top);
        }
    }
#endif
    if (ek & UPARROW) gadget_t(ws, vh, &g.up, GL_UP, 0, top);
    if (ek & DNARROW) gadget_t(ws, vh, &g.down, GL_DOWN, 0, top);
    if (ek & LFARROW) gadget_t(ws, vh, &g.left, GL_LEFT, 0, top);
    if (ek & RTARROW) gadget_t(ws, vh, &g.right, GL_RIGHT, 0, top);
    if (w->kind & SIZER)   gadget_t(ws, vh, &g.sizer, GL_SIZE, 0, top);
    if (ek & VSLIDE) { GRECT tr, k; slider_geom(w, 1, &tr, &k); slider_t(ws, vh, &tr, &k, top); }
    if (ek & HSLIDE) { GRECT tr, k; slider_geom(w, 0, &tr, &k); slider_t(ws, vh, &tr, &k, top); }
    if (g.rc) vline(vh, g.work.g_x + g.work.g_w, g.work.g_y, g.work.g_y + g.work.g_h, t->outline);
    if (g.br) hline(vh, g.work.g_x, g.work.g_x + g.work.g_w, g.work.g_y + g.work.g_h, t->outline);
}

/* Draw the frame of w, clipped to clip and to w's visible area.
 * Caller holds the workspace screen lock. */
void win_draw_frame(WIN *w, const GRECT *clip)
{
    WORD vh = ctx_vh(w->ws), i, top = (win_top(w->ws) == w->handle);
    GRECT rl[MAX_RL];
    WORD n;
    GRECT base = w->cur;
    if (!w->open || w->is_dlg) return;
    if (clip && !rc_intersect(clip, &base)) return;
    mtx_lock(&G.glock, -1);
    n = visible_list(w->ws, base, z_index(w->ws, w->handle), rl);
    mtx_unlock(&G.glock);
    if (!n) return;
    xv_mouse_off(vh);
    for (i = 0; i < n; i++) {
        /* only the frame: skip rectangles lying entirely inside the work area */
        GRECT wk = w->work, r = rl[i];
        if (rc_intersect(&r, &wk) && wk.g_x == r.g_x && wk.g_y == r.g_y && wk.g_w == r.g_w && wk.g_h == r.g_h)
            continue;
        xv_clip(vh, &rl[i]);
        draw_frame_once(w, vh, top);
#ifdef XGEM_AES41
        r = rl[i];
        if (w->tb.g_h > 0 && rc_intersect(&w->tb, &r)) {
            WORD y = w->tb.g_y + w->tb.g_h - 1;
            ob_draw(w->toolbar, ROOT, MAX_DEPTH, &r, vh);
            xv_clip(vh, &r);
            hline(vh, w->tb.g_x, w->tb.g_x + w->tb.g_w - 1, y, th_get(w->ws)->outline);
        }
#endif
    }
    xv_clip(vh, NULL);
    xv_mouse_on(vh);
}

void draw_desktop(WORD ws, const GRECT *area)
{
    WSP *s = &G.ws[ws];
    const THEME *th = th_get(ws);
    WORD vh = ctx_vh(ws), i;
    desk_rects(ws, area);
    if (!desk_rl_n[ws]) return;
    xv_mouse_off(vh);
    for (i = 0; i < desk_rl_n[ws]; i++) {
        GRECT r = desk_rl[ws][i];
        xv_clip(vh, &r);
        if (s->wp.fd_addr) {
            /* wallpaper, then only the desktop's icons on top of it */
            draw_wallpaper(ws, vh, &r);
            if (s->desk_tree) {
                OBJECT *t = s->desk_tree;
                UWORD type = t[ROOT].ob_type;
                t[ROOT].ob_type = (type & 0xFF00) | G_IBOX;
                ob_draw(t, ROOT, MAX_DEPTH, &r, vh);
                t[ROOT].ob_type = type;
            }
        } else if (s->desk_tree) {
            /* the desktop program's pattern, except where the theme has a
             * desktop colour of its own (MagiC, Amiga) */
            OBJECT *t = s->desk_tree;
            LONG spec = t[ROOT].ob_spec;
            int own = TH(ws) != TH_TOS4 && TH(ws) != TH_TOS2 && (t[ROOT].ob_type & 0xFF) == G_BOX;
            UWORD type = t[ROOT].ob_type;
            if (own && th->desk > 15) {         /* a true-colour pen: filled here, the box left hollow */
                xv_fill(vh, &r, th->desk, 1, 1, MD_REPLACE);
                t[ROOT].ob_type = (type & 0xFF00) | G_IBOX;
            } else if (own) t[ROOT].ob_spec = (spec & 0xFFFFFF00L)
                         | (th->desk_style == 1 ? 0x70 : (th->desk_style & 7) << 4) | (th->desk & 15);
            ob_draw(t, s->desk_first, MAX_DEPTH, &r, vh);
            t[ROOT].ob_spec = spec;
            t[ROOT].ob_type = type;
        } else if (th->desk_style == 1) {
            xv_fill(vh, &r, th->desk, 1, 1, MD_REPLACE);    /* TOS: green */
        } else {
            xv_fill(vh, &r, th->desk, 2, th->desk_style, MD_REPLACE);   /* mono: 50% grey */
        }
    }
    xv_clip(vh, NULL);
    xv_mouse_on(vh);
}

static void dlg_draw(WIN *w, const GRECT *area);
static void icon_draw(WIN *w, const GRECT *area);
static int  bs_restore(WIN *w, const GRECT *area);

/* Repaint request for w's work area.  The AES paints dialog windows and
 * AES-iconified windows itself, and while an application is blocked in a
 * modal dialog its windows are repainted from backing store; everything
 * else becomes a WM_REDRAW message.  Screen lock held. */
static void send_redraw(WIN *w, const GRECT *area)
{
    GRECT r = w->is_dlg ? w->cur : w->work;
    APP *a;
    if (area && !rc_intersect(area, &r)) return;
    if (r.g_w <= 0 || r.g_h <= 0) return;
    if (w->is_dlg) { dlg_draw(w, &r); return; }
    if (w->iconified == 2) { icon_draw(w, &r); return; }
    a = app_by_apid(w->owner);
    if (a && a->blocked && bs_restore(w, &r)) return;
    send_msg8(w->owner, WM_REDRAW, w->handle, r.g_x, r.g_y, r.g_w, r.g_h);
}

/* Something on ws changed inside 'area': redraw frames and desktop
 * there and ask owners to repaint their work areas.  Screen lock held. */
void expose_area(WORD ws, const GRECT *area)
{
    WSP *s = &G.ws[ws];
    WORD i, hs[MAX_WIN], n;
    mtx_lock(&G.glock, -1);
    n = s->nz;
    kmemcpy(hs, s->z, n * 2);
    mtx_unlock(&G.glock);
    for (i = 0; i < n; i++) {
        WIN *w = win_get(hs[i]);
        GRECT r;
        if (!w) continue;
        r = w->cur;
        if (!rc_intersect(area, &r)) continue;
        win_draw_frame(w, &r);
        send_redraw(w, &r);
    }
    draw_desktop(ws, area);
}

/* ------------------------------------------------------- active app/menu */
WORD ws_active_app(WORD ws)
{
    WIN *w = win_get(win_top(ws));
    if (w) return w->owner;
    return G.ws[ws].menu_apid;
}

void ws_pick_menu(WORD ws)
{
    WSP *s = &G.ws[ws];
    WORD cand = -1, i;
    APP *a;
    for (i = 0; i < s->nz && cand < 0; i++) {
        WIN *w = win_get(s->z[i]);
        if (w && (a = app_by_apid(w->owner)) != NULL && a->menu) cand = a->apid;
    }
    if (cand < 0 && (a = app_by_apid(s->menu_apid)) != NULL && a->menu && a->ws == ws) cand = a->apid;
    if (cand < 0)
        for (i = 1; i < MAX_APPS; i++)
            if (G.apps[i].used && G.apps[i].ws == ws && G.apps[i].menu) { cand = i; break; }
    if (cand != s->menu_apid) {
        s->menu_apid = cand;
        menu_draw_bar(ws);
    }
}

/* ----------------------------------------------------------- operations */
static void clamp_rect(WORD ws, GRECT *r)
{
    WSP *s = &G.ws[ws];
    if (r->g_w < 3 * s->gw) r->g_w = 3 * s->gw;
    if (r->g_h < 3 * s->gh) r->g_h = 3 * s->gh;
    if (r->g_y < s->desk.g_y) r->g_y = s->desk.g_y;
}

#ifdef XGEM_AES41
/* the toolbar takes the top of the work area; its root is put there */
static void set_toolbar_rect(WIN *w)
{
    OBJECT *t = w->toolbar;
    WORD h;
    kmemset(&w->tb, 0, sizeof w->tb);
    if (!t || w->iconified) return;
    h = t[ROOT].ob_height + 1;                   /* and a line below it */
    if (h > w->work.g_h) h = w->work.g_h;
    t[ROOT].ob_x = w->work.g_x; t[ROOT].ob_y = w->work.g_y; t[ROOT].ob_width = w->work.g_w;
    w->tb = w->work;
    w->tb.g_h = h;
    w->work.g_y += h; w->work.g_h -= h;
}

/* a toolbar comes, goes or is another one */
static void set_toolbar(WIN *w, OBJECT *t)
{
    WGEOM g;
    WSP *s = &G.ws[w->ws];
    mtx_lock(&s->scr, -1);
    w->toolbar = t;
    geom_for(w->ws, win_ekind(w), &w->cur, &g);
    w->work = g.work;
    set_toolbar_rect(w);
    if (w->open) { win_draw_frame(w, &g.work); send_redraw(w, NULL); }
    mtx_unlock(&s->scr);
}

/* a colour the program chose for its title or info line (AES colour word) */
static int own_bar(WIN *w, WORD k, WORD vh, const GRECT *r, const char *txt, int centre, int top)
{
    WSP *s = &G.ws[w->ws];
    UWORD c = w->col[k][top ? 1 : 0];
    WORD len = txt ? (WORD)kstrlen(txt) : 0, pat = (c >> 4) & 7;
    if (!(w->colset & (1 << k))) return 0;
    if (len * s->cellw > r->g_w - 8) len = (r->g_w - 8) / s->cellw;
    xv_fill(vh, r, 0, 1, 1, MD_REPLACE);
    if (pat == 7) xv_fill(vh, r, c & 15, 1, 1, MD_REPLACE);
    else if (pat) xv_fill(vh, r, c & 15, 2, pat, MD_TRANS);
    xv_frame(vh, r, (c >> 12) & 15, 1);
    if (len > 0) xv_textn(vh, centre ? r->g_x + (r->g_w - len * s->cellw) / 2 : r->g_x + 4,
                          r->g_y + (r->g_h - s->cellh) / 2, txt, len, (c >> 8) & 15, (c & 0x80) ? MD_REPLACE : MD_TRANS, 0);
    return 1;
}
#endif

static void set_cur(WIN *w, const GRECT *r)
{
    WGEOM g;
    w->prev = w->cur;
    w->cur = *r;
    geom_for(w->ws, win_ekind(w), &w->cur, &g);
    w->work = g.work;
#ifdef XGEM_AES41
    set_toolbar_rect(w);
#endif
}

void win_set_top(WIN *w)
{
    WORD ws = w->ws, old = win_top(ws);
    WSP *s = &G.ws[ws];
    WIN *ow;
    if (!w->open || old == w->handle) return;
    mtx_lock(&s->scr, -1);
    mtx_lock(&G.glock, -1);
    z_push_top(ws, w->handle);
    mtx_unlock(&G.glock);
    win_draw_frame(w, NULL);
    send_redraw(w, NULL);
    if ((ow = win_get(old)) != NULL) {
        WGEOM g;
        geom_for(ws, win_ekind(ow), &ow->cur, &g);
        if (g.tb) win_draw_frame(ow, &g.title);
        if (ow->owner != w->owner) send_msg8(ow->owner, WM_UNTOPPED, ow->handle, 0, 0, 0, 0);
    }
    mtx_unlock(&s->scr);
    send_msg8(w->owner, WM_ONTOP, w->handle, 0, 0, 0, 0);
    ws_pick_menu(ws);
}

void win_move_to(WIN *w, const GRECT *nr)
{
    WORD ws = w->ws;
    WSP *s = &G.ws[ws];
    SURFACE *sf = &g_surf[ws];
    GRECT old = w->cur, r = *nr;

    clamp_rect(ws, &r);
    if (!w->open) { set_cur(w, &r); return; }
    if (r.g_x == old.g_x && r.g_y == old.g_y && r.g_w == old.g_w && r.g_h == old.g_h) return;

    mtx_lock(&s->scr, -1);
    if (win_top(ws) == w->handle && r.g_w == old.g_w && r.g_h == old.g_h
        && old.g_x >= 0 && old.g_y >= s->desk.g_y
        && old.g_x + old.g_w <= sf->w && old.g_y + old.g_h <= sf->h) {
        /* blitter path: copy the whole window, then expose what it uncovered */
        WORD vh = ctx_vh(ws), pxy[8], n, i;
        MFDB scr;
        GRECT pieces[4], clipd = s->desk;
        kmemset(&scr, 0, sizeof scr);
        pxy[0] = old.g_x; pxy[1] = old.g_y; pxy[2] = old.g_x + old.g_w - 1; pxy[3] = old.g_y + old.g_h - 1;
        pxy[4] = r.g_x; pxy[5] = r.g_y; pxy[6] = r.g_x + r.g_w - 1; pxy[7] = r.g_y + r.g_h - 1;
        xv_mouse_off(vh);
        xv_clip(vh, &clipd);
        xv_cpyfm(vh, 3, pxy, &scr, &scr);
        xv_clip(vh, NULL);
        xv_mouse_on(vh);
        mtx_lock(&G.glock, -1);
        set_cur(w, &r);
        mtx_unlock(&G.glock);
        /* parts of the new position that were off screen before */
        if (r.g_x + r.g_w > sf->w || r.g_y + r.g_h > sf->h) send_redraw(w, NULL);
        n = rc_sub(&old, &r, pieces);
        for (i = 0; i < n; i++) expose_area(ws, &pieces[i]);
    } else {
        mtx_lock(&G.glock, -1);
        set_cur(w, &r);
        mtx_unlock(&G.glock);
        expose_area(ws, &old);
        win_draw_frame(w, NULL);
        send_redraw(w, NULL);
    }
    mtx_unlock(&s->scr);
}

/* Automatic grow/shrink on wind_open/wind_close, unless the application
 * has just animated it itself with graf_growbox/graf_shrinkbox. */
static int auto_anim(WIN *w)
{
    APP *a = app_by_apid(w->owner);
    if (!G.animate || w->is_dlg) return 0;
    if (a && a->anim_t && g_hz200 - a->anim_t < 100) return 0;     /* 0.5 s */
    return 1;
}

static void win_open(WIN *w, const GRECT *r)
{
    WORD ws = w->ws, old;
    WSP *s = &G.ws[ws];
    GRECT rr = *r;
    WIN *ow;
    clamp_rect(ws, &rr);
    mtx_lock(&s->scr, -1);
    old = win_top(ws);
    mtx_lock(&G.glock, -1);
    set_cur(w, &rr);
    w->prev = rr;
    w->open = 1;
    z_push_top(ws, w->handle);
    mtx_unlock(&G.glock);
    if ((ow = win_get(old)) != NULL) {
        WGEOM g;
        geom_for(ws, win_ekind(ow), &ow->cur, &g);
        if (g.tb) win_draw_frame(ow, &g.title);
    }
    if (auto_anim(w)) {                    /* grow from the window's centre */
        GRECT c;
        rset(&c, rr.g_x + rr.g_w / 2 - 4, rr.g_y + rr.g_h / 2 - 4, 8, 8);
        anim_zoom(ws, ctx_vh(ws), &c, &rr);
    }
    win_draw_frame(w, NULL);
#ifdef XGEM_PC
    if (!w->is_dlg) {                   /* white inside, as Atari's AES: WordPerfect 5 counts on it */
        WORD vh = ctx_vh(ws);
        xv_mouse_off(vh);
        xv_clip(vh, &w->work);
        xv_fill(vh, &w->work, 0, 1, 1, MD_REPLACE);
        xv_clip(vh, NULL);
        xv_mouse_on(vh);
    }
#endif
    send_redraw(w, NULL);
    mtx_unlock(&s->scr);
    ws_pick_menu(ws);
}

static void win_close(WIN *w)
{
    WORD ws = w->ws;
    WSP *s = &G.ws[ws];
    WIN *nt;
    GRECT old = w->cur;
    if (!w->open) return;
    mtx_lock(&s->scr, -1);
    if (auto_anim(w)) {                    /* shrink to the window's centre */
        GRECT c;
        rset(&c, old.g_x + old.g_w / 2 - 4, old.g_y + old.g_h / 2 - 4, 8, 8);
        anim_zoom(ws, ctx_vh(ws), &old, &c);
    }
    mtx_lock(&G.glock, -1);
    z_remove(ws, w->handle);
    w->open = 0;
    mtx_unlock(&G.glock);
    expose_area(ws, &old);
    if ((nt = win_get(win_top(ws))) != NULL) {
        WGEOM g;
        geom_for(ws, win_ekind(nt), &nt->cur, &g);
        if (g.tb) win_draw_frame(nt, &g.title);
    }
    mtx_unlock(&s->scr);
    ws_pick_menu(ws);
}

void win_close_all_of(WORD apid)
{
    WORD h;
    for (h = 1; h <= MAX_WIN; h++) {
        WIN *w = &G.wins[h];
        if (w->used && w->owner == apid) {
            win_close(w);
            w->used = 0;
        }
    }
}

WORD win_part(WIN *w, WORD x, WORD y)
{
    WGEOM g;
    GRECT t, k;
    LONG ek = win_ekind(w);
    if (!rc_inside(x, y, &w->cur)) return WP_NONE;
    if (w->is_dlg) return WP_WORK;
    geom_for(w->ws, ek, &w->cur, &g);
    if (rc_inside(x, y, &w->work)) return WP_WORK;
#ifdef XGEM_AES41
    if (w->tb.g_h > 0 && rc_inside(x, y, &w->tb)) return WP_TOOLBAR;
#endif
    if ((ek & CLOSER) && rc_inside(x, y, &g.closer)) return WP_CLOSER;
    if ((ek & FULLER) && rc_inside(x, y, &g.fuller)) return WP_FULLER;
    if ((ek & SMALLER) && rc_inside(x, y, &g.iconify)) return WP_ICONIFY;
    if ((ek & XK_DEPTH) && rc_inside(x, y, &g.depth)) return WP_DEPTH;
    if (g.tb && rc_inside(x, y, &g.title)) return WP_TITLE;
    if (g.ib && rc_inside(x, y, &g.info)) return WP_INFO;
    if ((ek & SIZER) && rc_inside(x, y, &g.sizer)) return WP_SIZER;
    if ((ek & UPARROW) && rc_inside(x, y, &g.up)) return WP_UP;
    if ((ek & DNARROW) && rc_inside(x, y, &g.down)) return WP_DOWN;
    if ((ek & LFARROW) && rc_inside(x, y, &g.left)) return WP_LEFT;
    if ((ek & RTARROW) && rc_inside(x, y, &g.right)) return WP_RIGHT;
    if (ek & VSLIDE) {
        slider_geom(w, 1, &t, &k);
        if (rc_inside(x, y, &k)) return WP_VKNOB;
        if (rc_inside(x, y, &t)) return WP_VTRACK;
    }
    if (ek & HSLIDE) {
        slider_geom(w, 0, &t, &k);
        if (rc_inside(x, y, &k)) return WP_HKNOB;
        if (rc_inside(x, y, &t)) return WP_HTRACK;
    }
    return WP_BORDER;
}

static void redraw_part(WIN *w, int which)
{
    WGEOM g;
    GRECT r;
    WSP *s = &G.ws[w->ws];
    if (!w->open) return;
    geom_for(w->ws, win_ekind(w), &w->cur, &g);
    switch (which) {
    case 0: r = g.title; break;
    case 1: r = g.info; break;
    case 2: r = g.vtrack; break;
    default: r = g.htrack; break;
    }
    if (r.g_w <= 0 || r.g_h <= 0) return;
    mtx_lock(&s->scr, -1);
    win_draw_frame(w, &r);
    mtx_unlock(&s->scr);
}

/* =====================================================================
 * Visible rectangles of a window (helper for other modules)
 */
WORD win_visible(WIN *w, const GRECT *area, GRECT *rl)
{
    GRECT base = w->cur;
    WORD n;
    if (!w->open) return 0;
    if (area && !rc_intersect(area, &base)) return 0;
    mtx_lock(&G.glock, -1);
    n = visible_list(w->ws, base, z_index(w->ws, w->handle), rl);
    mtx_unlock(&G.glock);
    return n;
}

/* screen rectangle of a title-bar gadget, 0 if the window has none */
int win_gadget_rect(WIN *w, WORD part, GRECT *r)
{
    WGEOM g;
    LONG ek = win_ekind(w);
    geom_for(w->ws, ek, &w->cur, &g);
    if (part == WP_ICONIFY && (ek & SMALLER)) { *r = g.iconify; return 1; }
    if (part == WP_DEPTH && (ek & XK_DEPTH)) { *r = g.depth; return 1; }
    if (part == WP_CLOSER && (ek & CLOSER)) { *r = g.closer; return 1; }
    if (part == WP_FULLER && (ek & FULLER)) { *r = g.fuller; return 1; }
    return 0;
}

/* =====================================================================
 * Depth: Amiga-style front/back
 */
int win_obscured(WIN *w)
{
    GRECT rl[MAX_RL], d = w->cur, desk = G.ws[w->ws].desk;
    long full, vis = 0;
    WORD n, i;
    if (!rc_intersect(&desk, &d)) return 0;
    n = win_visible(w, NULL, rl);
    full = (long)d.g_w * d.g_h;
    for (i = 0; i < n; i++) vis += (long)rl[i].g_w * rl[i].g_h;
    return vis < full;
}

void win_set_bottom(WIN *w)
{
    WORD ws = w->ws, oldtop = win_top(ws);
    WSP *s = &G.ws[ws];
    WIN *nt;
    GRECT r = w->cur;
    if (!w->open) return;
    mtx_lock(&s->scr, -1);
    mtx_lock(&G.glock, -1);
    z_push_bottom(ws, w->handle);
    mtx_unlock(&G.glock);
    expose_area(ws, &r);
    nt = win_get(win_top(ws));
    if (nt && nt->handle != oldtop) {
        WGEOM g;
        geom_for(ws, win_ekind(nt), &nt->cur, &g);
        if (g.tb) win_draw_frame(nt, &g.title);
        send_msg8(nt->owner, WM_ONTOP, nt->handle, 0, 0, 0, 0);
    }
    mtx_unlock(&s->scr);
    if (oldtop == w->handle) send_msg8(w->owner, WM_UNTOPPED, w->handle, 0, 0, 0, 0);
    ws_pick_menu(ws);
}

/* In front (nothing covers it) -> to the back; otherwise -> to the front. */
void win_depth(WIN *w)
{
    if (win_obscured(w)) win_set_top(w);
    else win_set_bottom(w);
}

/* =====================================================================
 * Iconify
 */

void icon_slot_rect(WORD ws, GRECT *r)
{
    WSP *s = &G.ws[ws];
    WORD iw = ICON_W(s), ih = ICON_H(s), cols = kmax(1, s->desk.g_w / (iw + 2)), slot, used, i;
    for (slot = 0; slot < 64; slot++) {
        GRECT c;
        c.g_x = s->desk.g_x + 2 + (slot % cols) * (iw + 2);
        c.g_y = s->desk.g_y + s->desk.g_h - (slot / cols + 1) * (ih + 2);
        c.g_w = iw; c.g_h = ih;
        used = 0;
        for (i = 1; i <= MAX_WIN; i++) {
            WIN *o = &G.wins[i];
            if (o->used && o->open && o->ws == ws && o->iconified
                && o->cur.g_x == c.g_x && o->cur.g_y == c.g_y) { used = 1; break; }
        }
        if (!used) { *r = c; return; }
    }
    r->g_x = s->desk.g_x + 2; r->g_y = s->desk.g_y + s->desk.g_h - ih - 2; r->g_w = iw; r->g_h = ih;
}

void win_iconify(WIN *w, const GRECT *r, int by_aes)
{
    GRECT slot;
    if (!w->used || w->iconified || w->is_dlg) return;
    if (!r || r->g_w <= 0 || r->g_h <= 0 || r->g_x < 0) { icon_slot_rect(w->ws, &slot); r = &slot; }
    w->icon_save = w->cur;
    w->saved_kind = w->kind;
    w->kind = NAME | MOVER | (by_aes ? 0 : SMALLER);
    w->iconified = by_aes ? 2 : 1;
#ifdef XGEM_PC
    {                                   /* the icon is no "previous size": the fuller would go back to it */
        GRECT was = w->prev;
        win_move_to(w, r);
        w->prev = was;
    }
#else
    win_move_to(w, r);
#endif
}

void win_uniconify(WIN *w, const GRECT *r)
{
    GRECT to;
    if (!w->used || !w->iconified) return;
    to = (r && r->g_w > 0 && r->g_h > 0) ? *r : w->icon_save;
    w->kind = w->saved_kind;
    w->iconified = 0;
#ifdef XGEM_PC
    {
        GRECT was = w->prev;
        win_move_to(w, &to);
        w->prev = was;
    }
#else
    win_move_to(w, &to);
#endif
}

/* AES-drawn content of an AES-iconified window: an icon and the program name */
static const UWORD ic_mask[64] = {
    0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,
    0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,
    0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,
    0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x7FFF,0xFFFE,0x3FFF,0xFFFF,0x3FFF,0xFFFF,0x0000,0x0000 };
static const UWORD ic_data[64] = {
    0x7FFF,0xFFFC,0x4000,0x0004,0x5FFF,0xFFF4,0x5FFF,0xFFF4,0x5BFF,0xFFF4,0x5FFF,0xFFF4,0x4000,0x0004,0x4000,0x0004,
    0x47F8,0x3FC4,0x47F8,0x3FC4,0x47F8,0x3FC4,0x47F8,0x0004,0x47F8,0x3FC4,0x4000,0x3FC4,0x4000,0x3FC4,0x4FFF,0xFFE4,
    0x4000,0x0004,0x4FFF,0xF804,0x4000,0x0004,0x4FFF,0xFF04,0x4000,0x0004,0x4FFF,0xC004,0x4000,0x0004,0x4000,0x0004,
    0x4000,0x0004,0x4000,0x0004,0x4000,0x0004,0x4000,0x0004,0x4000,0x0004,0x7FFF,0xFFFE,0x1FFF,0xFFFE,0x0000,0x0000 };

static void icon_draw(WIN *w, const GRECT *area)
{
    WORD vh = ctx_vh(w->ws), n, i, pxy[8];
    GRECT rl[MAX_RL], r = w->work;
    MFDB src, scr;
    APP *a = app_by_apid(w->owner);
    char name[12];
    WORD k;
    if (area && !rc_intersect(area, &r)) return;
    n = win_visible(w, &r, rl);
    kmemset(&scr, 0, sizeof scr);
    src.fd_w = 32; src.fd_h = 32; src.fd_wdwidth = 2; src.fd_stand = 0; src.fd_nplanes = 1;
    pxy[0] = 0; pxy[1] = 0; pxy[2] = 31; pxy[3] = 31;
    pxy[4] = w->work.g_x + (w->work.g_w - 32) / 2; pxy[5] = w->work.g_y + 2;
    pxy[6] = pxy[4] + 31; pxy[7] = pxy[5] + 31;
    for (k = 0; k < 8; k++) name[k] = a ? a->name[k] : ' ';
    name[8] = 0;
    for (k = 7; k >= 0 && name[k] == ' '; k--) name[k] = 0;
    xv_mouse_off(vh);
    for (i = 0; i < n; i++) {
        xv_clip(vh, &rl[i]);
        xv_fill(vh, &w->work, th_get(w->ws)->face, 1, 1, MD_REPLACE);
        src.fd_addr = (void *)ic_mask;
        xv_rtcpyfm(vh, MD_TRANS, pxy, &src, &scr, P_WHITE, P_BLACK);
        src.fd_addr = (void *)ic_data;
        xv_rtcpyfm(vh, MD_TRANS, pxy, &src, &scr, P_BLACK, P_WHITE);
        xv_font(vh, 1);
        xv_text(vh, w->work.g_x + (w->work.g_w - (WORD)kstrlen(name) * 6) / 2, w->work.g_y + 36, name, P_BLACK, MD_TRANS, 0);
        xv_font(vh, 0);
    }
    xv_clip(vh, NULL);
    xv_mouse_on(vh);
}

/* =====================================================================
 * Dialog windows.  form_do, alerts and the file selector put their
 * dialog in a frameless window owned by the calling application, on top
 * of the z-order.  Everyone else keeps running: other programs' rectangle
 * lists exclude the dialog, the AES repaints it when it is uncovered, and
 * only the owning application waits.  While it waits, the AES repaints
 * that application's own windows from a snapshot (backing store).
 */
void dlg_extent(OBJECT *tree, GRECT *r)
{
    WORD m = 0, sh = 0;
    r->g_x = tree[ROOT].ob_x; r->g_y = tree[ROOT].ob_y;
    r->g_w = tree[ROOT].ob_width; r->g_h = tree[ROOT].ob_height;
    if (tree[ROOT].ob_state & OS_OUTLINED) m = 3;
    if (tree[ROOT].ob_state & OS_SHADOWED) sh = 4;
    r->g_x -= m; r->g_y -= m;
    r->g_w += 2 * m + sh; r->g_h += 2 * m + sh;
}

WIN *dlg_of_tree(OBJECT *tree)
{
    APP *a = cur_app();
    WIN *w;
    if (!a || !tree) return NULL;
    for (w = win_get(a->dlg); w; w = win_get(w->dlg_prev))
        if (w->dtree == tree) return w;
    return NULL;
}

static void dlg_draw(WIN *w, const GRECT *area)
{
    WORD vh = ctx_vh(w->ws), n, i;
    GRECT rl[MAX_RL];
    if (!w->dtree) return;              /* not bound yet: the app is drawing it */
    n = win_visible(w, area, rl);
    for (i = 0; i < n; i++) ob_draw(w->dtree, ROOT, MAX_DEPTH, &rl[i], vh);
    if (w->dcur) ob_draw_cursor(w, vh);
}

/* --- backing store */
static void bs_free(WIN *w)
{
    if (w->bs_mem) Mfree(w->bs_mem);
    w->bs_mem = NULL;
    w->bs.fd_addr = NULL;
    w->bs_n = 0;
}

static void bs_take(WIN *w, WORD vh)
{
    SURFACE *sf = &g_surf[w->ws];
    GRECT r = w->work, scr;
    GRECT rl[MAX_RL];
    WORD n, i, x1;
    long size;
    char *mem;
    MFDB screen;
    scr.g_x = 0; scr.g_y = 0; scr.g_w = sf->w; scr.g_h = sf->h;
    w->bs_n = 0;
    w->bs_dirty.g_w = 0;
    if (!w->open || w->iconified == 2 || !rc_intersect(&scr, &r)) return;
    x1 = r.g_x & ~15;
    w->bs.fd_w = ((r.g_x + r.g_w + 15) & ~15) - x1;
    w->bs.fd_h = r.g_h;
    w->bs.fd_wdwidth = w->bs.fd_w / 16;
    w->bs.fd_stand = 0;
    w->bs.fd_nplanes = sf->planes;
    size = (long)w->bs.fd_wdwidth * 2 * sf->planes * r.g_h;
    mem = Mxalloc(size, MX_STRAM | MX_GLOBAL);
    if ((long)mem <= 0) mem = Mxalloc(size, MX_PREFST | MX_GLOBAL);
    if ((long)mem <= 0) return;
    w->bs_mem = mem;
    w->bs.fd_addr = mem;
    w->bs_x0 = x1; w->bs_y0 = r.g_y;
    n = win_visible(w, &r, rl);
    kmemset(&screen, 0, sizeof screen);
    xv_mouse_off(vh);
    for (i = 0; i < n && w->bs_n < BS_RL; i++) {
        WORD pxy[8];
        GRECT c = rl[i];
        if (!rc_intersect(&r, &c)) continue;
        pxy[0] = c.g_x; pxy[1] = c.g_y; pxy[2] = c.g_x + c.g_w - 1; pxy[3] = c.g_y + c.g_h - 1;
        pxy[4] = c.g_x - x1; pxy[5] = c.g_y - r.g_y; pxy[6] = pxy[4] + c.g_w - 1; pxy[7] = pxy[5] + c.g_h - 1;
        xv_cpyfm(vh, 3, pxy, &screen, &w->bs);
        w->bs_valid[w->bs_n++] = c;
    }
    xv_mouse_on(vh);
}

static void union_into(GRECT *acc, const GRECT *r)
{
    WORD x1, y1, x2, y2;
    if (acc->g_w <= 0 || acc->g_h <= 0) { *acc = *r; return; }
    x1 = kmin(acc->g_x, r->g_x); y1 = kmin(acc->g_y, r->g_y);
    x2 = kmax(acc->g_x + acc->g_w, r->g_x + r->g_w); y2 = kmax(acc->g_y + acc->g_h, r->g_y + r->g_h);
    acc->g_x = x1; acc->g_y = y1; acc->g_w = x2 - x1; acc->g_h = y2 - y1;
}

/* Repaint area of w from its snapshot.  Parts never snapshotted are
 * remembered and requested from the application when it is free again. */
static int bs_restore(WIN *w, const GRECT *area)
{
    WORD vh = ctx_vh(w->ws), n, i, j;
    GRECT rl[MAX_RL], wk = w->work;
    MFDB screen;
    if (!w->bs.fd_addr) return 0;
    if (area && !rc_intersect(area, &wk)) return 1;
    n = win_visible(w, &wk, rl);
    kmemset(&screen, 0, sizeof screen);
    xv_mouse_off(vh);
    for (i = 0; i < n; i++) {
        long covered = 0;
        for (j = 0; j < w->bs_n; j++) {
            GRECT c = rl[i];
            WORD pxy[8];
            if (!rc_intersect(&w->bs_valid[j], &c)) continue;
            pxy[0] = c.g_x - w->bs_x0; pxy[1] = c.g_y - w->bs_y0;
            pxy[2] = pxy[0] + c.g_w - 1; pxy[3] = pxy[1] + c.g_h - 1;
            pxy[4] = c.g_x; pxy[5] = c.g_y; pxy[6] = c.g_x + c.g_w - 1; pxy[7] = c.g_y + c.g_h - 1;
            xv_cpyfm(vh, 3, pxy, &w->bs, &screen);
            covered += (long)c.g_w * c.g_h;
        }
        if (covered < (long)rl[i].g_w * rl[i].g_h) union_into(&w->bs_dirty, &rl[i]);
    }
    xv_mouse_on(vh);
    return 1;
}

static WIN *win_alloc(WORD owner, WORD ws, WORD kind)
{
    WORD h;
    WIN *w;
    mtx_lock(&G.glock, -1);
    for (h = 1; h <= MAX_WIN; h++) if (!G.wins[h].used) break;
    if (h > MAX_WIN) { mtx_unlock(&G.glock); return NULL; }
    w = &G.wins[h];
    kmemset(w, 0, sizeof *w);
    w->used = 1; w->handle = h; w->owner = owner; w->ws = ws; w->kind = kind;
    w->hslide = w->vslide = 1;
    w->hslsize = w->vslsize = -1;
    mtx_unlock(&G.glock);
    return w;
}

WIN *dlg_begin(APP *a, OBJECT *tree, const GRECT *rect)
{
    WORD ws = a->ws, old, h;
    WSP *s = &G.ws[ws];
    WIN *w = win_get(a->dlg), *ow;
    GRECT want;

    if (tree) dlg_extent(tree, &want);
    else if (rect) want = *rect;
    else return NULL;

    if (w && w->open) {
        if (w->dtree == tree) return w;
        if (!w->dtree && tree) {                    /* form_dial(START) then form_do */
            GRECT u = w->cur;
            w->dtree = tree;
            if (!(want.g_x >= u.g_x && want.g_y >= u.g_y &&
                  want.g_x + want.g_w <= u.g_x + u.g_w && want.g_y + want.g_h <= u.g_y + u.g_h)) {
                union_into(&u, &want);
                mtx_lock(&s->scr, -1);
                mtx_lock(&G.glock, -1);
                w->cur = u; w->work = u;
                mtx_unlock(&G.glock);
                mtx_unlock(&s->scr);
            }
            return w;
        }
    }
    w = win_alloc(a->apid, ws, 0);
    if (!w) return NULL;
    w->is_dlg = 1;
    w->dtree = tree;
    w->dlg_prev = a->dlg;
    w->cur = w->work = w->prev = w->full = want;

    mtx_lock(&s->scr, -1);
    old = win_top(ws);
    mtx_lock(&G.glock, -1);
    w->open = 1;
    z_push_top(ws, w->handle);
    mtx_unlock(&G.glock);
    if ((ow = win_get(old)) != NULL && !ow->is_dlg) {
        WGEOM g;
        geom_for(ws, win_ekind(ow), &ow->cur, &g);
        if (g.tb) win_draw_frame(ow, &g.title);
    }
    if (!a->blocked) {
        /* snapshot the application's windows; the dialog is already in
         * the z-order, so its area is excluded from the snapshot */
        WORD vh = ctx_vh(ws);
        for (h = 1; h <= MAX_WIN; h++) {
            WIN *o = &G.wins[h];
            if (o->used && o->open && o->owner == a->apid && o->ws == ws && !o->is_dlg) bs_take(o, vh);
        }
    }
    a->dlg = w->handle;
    a->blocked = 1;
    mtx_unlock(&s->scr);
    ws_pick_menu(ws);
    return w;
}

void dlg_end(APP *a)
{
    WIN *w = win_get(a->dlg), *nt;
    WORD ws, h;
    WSP *s;
    GRECT r;
    if (!w) { a->dlg = 0; a->blocked = 0; return; }
    ws = w->ws; s = &G.ws[ws];
    r = w->cur;
    mtx_lock(&s->scr, -1);
    mtx_lock(&G.glock, -1);
    z_remove(ws, w->handle);
    w->open = 0;
    a->dlg = w->dlg_prev;
    w->used = 0;
    mtx_unlock(&G.glock);
    if (!a->dlg) {
        /* free again: snapshot areas that could not be restored are
         * requested from the application the normal way */
        a->blocked = 0;
        for (h = 1; h <= MAX_WIN; h++) {
            WIN *o = &G.wins[h];
            if (!o->used || o->owner != a->apid || !o->bs_mem) continue;
            if (o->bs_dirty.g_w > 0 && o->bs_dirty.g_h > 0)
                send_msg8(o->owner, WM_REDRAW, o->handle, o->bs_dirty.g_x, o->bs_dirty.g_y,
                          o->bs_dirty.g_w, o->bs_dirty.g_h);
            bs_free(o);
        }
    }
    expose_area(ws, &r);
    if ((nt = win_get(win_top(ws))) != NULL && !nt->is_dlg) {
        WGEOM g;
        geom_for(ws, win_ekind(nt), &nt->cur, &g);
        if (g.tb) win_draw_frame(nt, &g.title);
    }
    mtx_unlock(&s->scr);
    ws_pick_menu(ws);
}

void dlg_end_all(APP *a)
{
    while (a->dlg) dlg_end(a);
    a->blocked = 0;
}

/* ------------------------------------------------------------ dispatch */
static WORD screen_buf_ok;
static void *screen_buf;
#define SCREEN_BUF_SIZE 8000L

WORD wind_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout)
{
    APP *a = cur_app();
    WORD ws = app_ws(a), apid = a ? a->apid : 0, h;
    WIN *w;
    WSP *s = &G.ws[ws];
    (void)ain; (void)aout;

    switch (op) {
    case 100: {                                           /* wind_create */
        mtx_lock(&G.glock, -1);
        for (h = 1; h <= MAX_WIN; h++) if (!G.wins[h].used) break;
        if (h > MAX_WIN) { mtx_unlock(&G.glock); return -1; }
        w = &G.wins[h];
        kmemset(w, 0, sizeof *w);
        w->used = 1; w->handle = h; w->owner = apid; w->ws = ws; w->kind = in[0];
        rset(&w->full, in[1], in[2], in[3], in[4]);
        if (w->full.g_y < s->desk.g_y) {
            w->full.g_h -= s->desk.g_y - w->full.g_y;
            w->full.g_y = s->desk.g_y;
        }
        w->cur = w->prev = w->full;
        w->hslide = w->vslide = 1;
        w->hslsize = w->vslsize = -1;
        mtx_unlock(&G.glock);
        return h;
    }
    case 101: {                                           /* wind_open */
        GRECT r;
        if (!(w = win_get(in[0])) || w->open) return 0;
        rset(&r, in[1], in[2], in[3], in[4]);
        win_open(w, &r);
        return 1;
    }
    case 102:
        if (!(w = win_get(in[0]))) return 0;
        win_close(w);
        if (w->iconified) { w->kind = w->saved_kind; w->cur = w->icon_save; w->iconified = 0; }
        return 1;
    case 103:
        if (!(w = win_get(in[0]))) return 0;
        win_close(w);
        w->used = 0;
        return 1;
    case 104: {                                           /* wind_get */
        WORD field = in[1];
        h = in[0];
        out[1] = out[2] = out[3] = out[4] = 0;
        if (h == 0) {
            switch (field) {
            case WF_WORKXYWH: case WF_CURRXYWH: case WF_FULLXYWH: case WF_PREVXYWH:
                out[1] = s->desk.g_x; out[2] = s->desk.g_y; out[3] = s->desk.g_w; out[4] = s->desk.g_h;
                return 1;
            case WF_TOP: {
                WIN *t = win_get(win_top(ws));
                out[1] = t ? t->handle : 0; out[2] = t ? t->owner : 0;
                out[3] = s->nz > 1 ? s->z[1] : 0;
                return 1;
            }
            case WF_FIRSTXYWH: case WF_NEXTXYWH: {
                if (field == WF_FIRSTXYWH) desk_rects(ws, NULL);
                if (desk_rl_i[ws] < desk_rl_n[ws]) {
                    GRECT *r = &desk_rl[ws][desk_rl_i[ws]++];
                    out[1] = r->g_x; out[2] = r->g_y; out[3] = r->g_w; out[4] = r->g_h;
                }
                return 1;
            }
            case WF_SCREEN:
                if (!screen_buf_ok) { screen_buf = kalloc(SCREEN_BUF_SIZE); screen_buf_ok = 1; }
                out[1] = (WORD)((ULONG)screen_buf >> 16); out[2] = (WORD)(ULONG)screen_buf;
                out[3] = (WORD)(SCREEN_BUF_SIZE >> 16); out[4] = (WORD)SCREEN_BUF_SIZE;
                return 1;
            case WF_OWNER:
                out[1] = s->desk_owner < 0 ? 0 : s->desk_owner; out[2] = 1;
                return 1;
            case WF_NEWDESK:
                out[1] = (WORD)((ULONG)s->desk_tree >> 16); out[2] = (WORD)(ULONG)s->desk_tree;
                out[3] = s->desk_first;
                return 1;
            case WF_BOTTOM:
                out[1] = s->nz ? s->z[s->nz - 1] : 0;
                return 1;
            }
            return 0;
        }
        if (!(w = win_get(h))) return 0;
        if (w->iconified == 2) {
            /* iconified by the AES: the application still sees its window
             * as it was, but gets no rectangles to draw into */
            WGEOM g;
            geom_for(w->ws, w->saved_kind, &w->icon_save, &g);
            switch (field) {
            case WF_KIND: out[1] = w->saved_kind; return 1;
            case WF_WORKXYWH: out[1] = g.work.g_x; out[2] = g.work.g_y; out[3] = g.work.g_w; out[4] = g.work.g_h; return 1;
            case WF_CURRXYWH: case WF_PREVXYWH:
                out[1] = w->icon_save.g_x; out[2] = w->icon_save.g_y; out[3] = w->icon_save.g_w; out[4] = w->icon_save.g_h; return 1;
            case WF_FIRSTXYWH: case WF_NEXTXYWH: return 1;
            }
        }
        switch (field) {
        case WF_ICONIFY:
            out[1] = w->iconified != 0;
            out[2] = ICON_W(&G.ws[w->ws]); out[3] = ICON_H(&G.ws[w->ws]);
            break;
        case WF_UNICONIFY:
            out[1] = w->icon_save.g_x; out[2] = w->icon_save.g_y; out[3] = w->icon_save.g_w; out[4] = w->icon_save.g_h;
            break;
        case WF_KIND: out[1] = w->kind; break;
        case WF_NAME: out[1] = (WORD)((ULONG)w->name >> 16); out[2] = (WORD)(ULONG)w->name; break;
        case WF_INFO: out[1] = (WORD)((ULONG)w->info >> 16); out[2] = (WORD)(ULONG)w->info; break;
        case WF_WORKXYWH: out[1] = w->work.g_x; out[2] = w->work.g_y; out[3] = w->work.g_w; out[4] = w->work.g_h; break;
        case WF_CURRXYWH: out[1] = w->cur.g_x; out[2] = w->cur.g_y; out[3] = w->cur.g_w; out[4] = w->cur.g_h; break;
        case WF_PREVXYWH: out[1] = w->prev.g_x; out[2] = w->prev.g_y; out[3] = w->prev.g_w; out[4] = w->prev.g_h; break;
        case WF_FULLXYWH: out[1] = w->full.g_x; out[2] = w->full.g_y; out[3] = w->full.g_w; out[4] = w->full.g_h; break;
        case WF_HSLIDE: out[1] = w->hslide; break;
        case WF_VSLIDE: out[1] = w->vslide; break;
        case WF_HSLSIZE: out[1] = w->hslsize; break;
        case WF_VSLSIZE: out[1] = w->vslsize; break;
        case WF_TOP: {
            WIN *t = win_get(win_top(w->ws));
            out[1] = t ? t->handle : 0; out[2] = t ? t->owner : 0;
            break;
        }
        case WF_FIRSTXYWH: case WF_NEXTXYWH:
            if (field == WF_FIRSTXYWH) win_rects(w, NULL, 1);
            if (w->rl_i < w->rl_n) {
                GRECT *r = &w->rl[w->rl_i++];
                out[1] = r->g_x; out[2] = r->g_y; out[3] = r->g_w; out[4] = r->g_h;
            }
            break;
        case WF_OWNER: {
            WORD zi = z_index(w->ws, w->handle);
            out[1] = w->owner; out[2] = w->open;
            out[3] = zi > 0 ? G.ws[w->ws].z[zi - 1] : -1;
            out[4] = zi + 1 < G.ws[w->ws].nz ? G.ws[w->ws].z[zi + 1] : -1;
            break;
        }
        case WF_BEVENT: out[1] = w->bevent; break;
#ifdef XGEM_AES41
        case WF_COLOR: case WF_DCOLOR: {
            WORD k = in[2] == 3 ? 0 : in[2] == 5 ? 1 : -1;        /* W_NAME, W_INFO */
            out[1] = in[2];
            out[2] = out[3] = 0x1178;
            if (k >= 0 && field == WF_COLOR && (w->colset & (1 << k))) { out[2] = w->col[k][0]; out[3] = w->col[k][1]; }
            break;
        }
        case WF_TOOLBAR: out[1] = (WORD)((ULONG)w->toolbar >> 16); out[2] = (WORD)(ULONG)w->toolbar; break;
        case WF_FTOOLBAR: case WF_NTOOLBAR:
            if (w->tb.g_h <= 0) break;
            if (field == WF_FTOOLBAR) {
                mtx_lock(&G.glock, -1);
                w->rl_n = w->open ? visible_list(w->ws, w->tb, z_index(w->ws, w->handle), w->rl) : 0;
                w->rl_i = 0;
                mtx_unlock(&G.glock);
            }
            if (w->rl_i < w->rl_n) {
                GRECT *r = &w->rl[w->rl_i++];
                out[1] = r->g_x; out[2] = r->g_y; out[3] = r->g_w; out[4] = r->g_h;
            }
            break;
#else
        case WF_COLOR: case WF_DCOLOR: out[1] = in[2]; out[2] = 1; out[3] = 0; break;
#endif
        default: return 0;
        }
        return 1;
    }
    case 105: {                                           /* wind_set */
        WORD field = in[1];
        h = in[0];
        if (h == 0) {
            if (field == WF_NEWDESK) {
                s->desk_tree = (OBJECT *)(((ULONG)(UWORD)in[2] << 16) | (UWORD)in[3]);
                s->desk_first = in[4];
                s->desk_owner = s->desk_tree ? apid : -1;
                if (s->desk_tree) {
                    s->desk_tree[ROOT].ob_x = s->desk.g_x; s->desk_tree[ROOT].ob_y = s->desk.g_y;
                    s->desk_tree[ROOT].ob_width = s->desk.g_w; s->desk_tree[ROOT].ob_height = s->desk.g_h;
                }
                mtx_lock(&s->scr, -1);
                draw_desktop(ws, &s->desk);
                mtx_unlock(&s->scr);
                return 1;
            }
            return 0;
        }
        if (!(w = win_get(h))) return 0;
        if (w->iconified == 2 && field == WF_CURRXYWH) {      /* applies on restore */
            rset(&w->icon_save, in[2], in[3], in[4], in[5]);
            return 1;
        }
        switch (field) {
        case WF_ICONIFY: {
            GRECT r;
            rset(&r, in[2], in[3], in[4], in[5]);
            win_iconify(w, &r, 0);
            break;
        }
        case WF_UNICONIFY: {
            GRECT r;
            rset(&r, in[2], in[3], in[4], in[5]);
            win_uniconify(w, &r);
            break;
        }
        case WF_UNICONIFYXYWH:
            rset(&w->icon_save, in[2], in[3], in[4], in[5]);
            break;
        case WF_NAME:
            w->name = (char *)(((ULONG)(UWORD)in[2] << 16) | (UWORD)in[3]);
            redraw_part(w, 0);
            break;
        case WF_INFO:
            w->info = (char *)(((ULONG)(UWORD)in[2] << 16) | (UWORD)in[3]);
            redraw_part(w, 1);
            break;
        case WF_CURRXYWH: {
            GRECT r;
            rset(&r, in[2], in[3], in[4], in[5]);
            win_move_to(w, &r);
            break;
        }
        case WF_TOP: win_set_top(w); break;
        case WF_BOTTOM: win_set_bottom(w); break;
        case WF_HSLIDE:  w->hslide = in[2]; redraw_part(w, 3); break;
        case WF_VSLIDE:  w->vslide = in[2]; redraw_part(w, 2); break;
        case WF_HSLSIZE: w->hslsize = in[2]; redraw_part(w, 3); break;
        case WF_VSLSIZE: w->vslsize = in[2]; redraw_part(w, 2); break;
        case WF_FULLXYWH: rset(&w->full, in[2], in[3], in[4], in[5]); break;
        case WF_BEVENT: w->bevent = in[2]; break;
#ifdef XGEM_AES41
        case WF_COLOR: {                                  /* the title and the info line */
            WORD k = in[2] == 3 ? 0 : in[2] == 5 ? 1 : -1;
            if (k < 0) break;
            if (in[3] == -1 && in[4] == -1) w->colset &= ~(1 << k);
            else {
                if (in[3] != -1 || !(w->colset & (1 << k))) w->col[k][0] = in[3];
                if (in[4] != -1 || !(w->colset & (1 << k))) w->col[k][1] = in[4];
                w->colset |= 1 << k;
            }
            redraw_part(w, k);
            break;
        }
        case WF_DCOLOR: break;                            /* the theme's */
        case WF_TOOLBAR:
            set_toolbar(w, (OBJECT *)(((ULONG)(UWORD)in[2] << 16) | (UWORD)in[3]));
            break;
#else
        case WF_COLOR: case WF_DCOLOR: break;
#endif
        default: return 0;
        }
        return 1;
    }
    case 106: return win_find(ws, in[0], in[1]);
    case 107: {                                           /* wind_update */
        WORD mode = in[0] & 0xFF, nb = (in[0] & NO_BLOCK) != 0;
        switch (mode) {
        case BEG_UPDATE:
            if (!mtx_lock(&s->scr, nb ? 0 : -1)) return 0;
            if (a) a->upd_count++;
            return 1;
        case END_UPDATE:
            if (a && a->upd_count > 0) a->upd_count--;
            mtx_unlock(&s->scr);
            return 1;
        case BEG_MCTRL:
            if (!mtx_lock(&s->mctrl, nb ? 0 : -1)) return 0;
            s->mctrl_apid = apid;
            if (a) a->mctrl_count++;
            return 1;
        case END_MCTRL:
            if (a && a->mctrl_count > 0) a->mctrl_count--;
            if (!a || a->mctrl_count == 0) s->mctrl_apid = -1;
            mtx_unlock(&s->mctrl);
            return 1;
        }
        return 0;
    }
    case 108: {                                           /* wind_calc */
        GRECT i, o;
        rset(&i, in[2], in[3], in[4], in[5]);
        win_calc(ws, in[0], in[1], &i, &o);
        out[1] = o.g_x; out[2] = o.g_y; out[3] = o.g_w; out[4] = o.g_h;
        return 1;
    }
    case 109:                                             /* wind_new */
        win_close_all_of(apid);
        if (a) {
            while (s->scr.owner == a->pid) mtx_unlock(&s->scr);
            while (s->mctrl.owner == a->pid) mtx_unlock(&s->mctrl);
            if (s->mctrl_apid == apid) s->mctrl_apid = -1;
            a->upd_count = a->mctrl_count = 0;
            if (a->vh) xv_mouse_on(a->vh);
        }
        return 1;
    }
    return 0;
}
