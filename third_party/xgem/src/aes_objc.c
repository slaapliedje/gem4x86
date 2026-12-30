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
 * aes_objc.c - object trees: drawing, hit testing, editing, objc_*.
 *
 * All drawing goes through the calling context's own VDI handle, so two
 * applications drawing dialogs at the same moment cannot disturb each
 * other's attributes.
 */
#include "aes.h"
#ifdef XGEM_PC
static OBJECT *chg_tree;        /* the object objc_change is drawing, and the state it had */
static WORD chg_obj, chg_old;
#endif

#define CHK_GLYPH 0x08

static LONG spec_of(OBJECT *o)
{
    return (o->ob_flags & OF_INDIRECT) ? *(LONG *)o->ob_spec : o->ob_spec;
}

char *ob_string(OBJECT *o)
{
    WORD t = o->ob_type & 0xFF;
    LONG sp = spec_of(o);
    switch (t) {
    case G_STRING: case G_BUTTON: case G_TITLE: return (char *)sp;
    case G_TEXT: case G_BOXTEXT: case G_FTEXT: case G_FBOXTEXT: return ((TEDINFO *)sp)->te_ptext;
    case G_ICON: case G_CICON: return ((ICONBLK *)sp)->ib_ptext;
    }
    return NULL;
}

WORD ob_parent(OBJECT *tree, WORD obj)
{
    WORD n;
    if (obj <= 0) return NIL;
    for (;;) {
        n = tree[obj].ob_next;
        if (n == NIL) return NIL;
        if (tree[n].ob_tail == obj) return n;
        obj = n;
    }
}

void ob_offset(OBJECT *tree, WORD obj, WORD *x, WORD *y)
{
    WORD ax = 0, ay = 0;
    while (obj != NIL) {
        ax += tree[obj].ob_x;
        ay += tree[obj].ob_y;
        obj = ob_parent(tree, obj);
    }
    *x = ax; *y = ay;
}

/* ------------------------------------------------------------- drawing */
typedef struct { WORD border, text, replace, pattern, fill; } COLW;

static void colw(UWORD c, COLW *cw)
{
    cw->border = (c >> 12) & 15; cw->text = (c >> 8) & 15;
    cw->replace = (c >> 7) & 1;  cw->pattern = (c >> 4) & 7; cw->fill = c & 15;
}

static void fill_colw(WORD vh, const GRECT *r, const COLW *c)
{
    if (c->pattern == 0)      xv_fill(vh, r, 0, 1, 1, MD_REPLACE);
    else if (c->pattern == 7) xv_fill(vh, r, c->fill, 1, 1, MD_REPLACE);
    else                      xv_fill(vh, r, c->fill, 2, c->pattern, MD_REPLACE);
}

static void cell_size(WORD vh, WORD *cw, WORD *ch)
{
    VWK *v = vwk_get(vh);
    *cw = v && v->t_font ? v->t_font->max_cell_width : 8;
    *ch = v && v->t_font ? v->t_font->form_height : 8;
}

static void format_ted(TEDINFO *t, char *out, WORD max)
{
    const char *tx = t->te_ptext, *tm = t->te_ptmplt;
    WORD n = 0;
    if (tx && tx[0] == '@') tx = "";
    if (!tm) { kstrncpy0(out, tx ? tx : "", max); return; }
    while (*tm && n < max - 1) {
        if (*tm == '_') out[n++] = (tx && *tx) ? *tx++ : '_';
        else out[n++] = *tm;
        tm++;
    }
    out[n] = 0;
}

static void draw_text_in(WORD vh, const GRECT *r, const char *s, WORD just, WORD col,
                         WORD mode, WORD small, WORD effects)
{
    WORD cw, ch, len = (WORD)kstrlen(s), tw, x;
    xv_font(vh, small);
    cell_size(vh, &cw, &ch);
    tw = len * cw;
    x = just == 1 ? r->g_x + r->g_w - tw : just == 2 ? r->g_x + (r->g_w - tw) / 2 : r->g_x;
    xv_textn(vh, x, r->g_y + (r->g_h - ch) / 2, s, len, col, mode, effects);
    if (small) xv_font(vh, 0);
}

/* Colour icon: convert the chosen resolution (standard format, VDI pen
 * pixels) to device format, punch the mask to pen 0, then OR the image in.
 * Returns 0 if the icon has no resolution usable on this screen. */
static int draw_cicon_image(WORD vh, CICONBLK *cb, WORD x, WORD y, WORD sel)
{
    VWK *v = vwk_get(vh);
    CICON *c, *best = NULL;
    WORD P, w, h, wd, np, yy, xw, k;
    UWORD *buf;
    WORD *data, *mask;
    MFDB src, dev, scr;
    WORD pxy[8];
    if (!v) return 0;
    P = v->s->planes;
    for (c = cb->mainlist; c; c = c->next_res)
        if (c->num_planes <= P && c->num_planes > 1 && (!best || c->num_planes > best->num_planes)) best = c;
    if (!best) return 0;
    w = cb->monoblk.ib_wicon; h = cb->monoblk.ib_hicon; wd = (w + 15) / 16; np = best->num_planes;
    data = (sel && best->sel_data) ? best->sel_data : best->col_data;
    mask = (sel && best->sel_mask) ? best->sel_mask : best->col_mask;
    buf = kcalloc((long)wd * 2 * P * h);
    if (!buf) return 0;
    if (v->s->chunky) {
        /* true colour (P = 16): one word per pixel; outside the mask stays
         * 0, which is black, so the mask is first punched to black */
        for (yy = 0; yy < h; yy++)
            for (xw = 0; xw < wd * 16; xw++) {
                UWORD m = (UWORD)(0x8000 >> (xw & 15));
                WORD pen = 0;
                if (!((UWORD)mask[(long)yy * wd + (xw >> 4)] & m)) continue;
                for (k = 0; k < np; k++) if ((UWORD)data[(long)k * wd * h + (long)yy * wd + (xw >> 4)] & m) pen |= 1 << k;
                buf[(long)yy * wd * 16 + xw] = (UWORD)pen_to_pixel(v->s, pen);
            }
        kmemset(&scr, 0, sizeof scr);
        src.fd_addr = mask; src.fd_w = w; src.fd_h = h; src.fd_wdwidth = wd; src.fd_stand = 0; src.fd_nplanes = 1;
        dev.fd_addr = buf; dev.fd_w = w; dev.fd_h = h; dev.fd_wdwidth = wd; dev.fd_stand = 0; dev.fd_nplanes = 16;
        pxy[0] = 0; pxy[1] = 0; pxy[2] = w - 1; pxy[3] = h - 1;
        pxy[4] = x + cb->monoblk.ib_xicon; pxy[5] = y + cb->monoblk.ib_yicon;
        pxy[6] = pxy[4] + w - 1; pxy[7] = pxy[5] + h - 1;
        xv_rtcpyfm(vh, MD_TRANS, pxy, &src, &scr, pixel_to_pen(v->s, 0), 0);  /* a black pen under the mask */
        xv_cpyfm(vh, 7, pxy, &dev, &scr);                       /* S OR D */
        if (sel && !best->sel_data) xv_rtcpyfm(vh, MD_XOR, pxy, &src, &scr, 1, 0);
        kfree(buf);
        return 1;
    }
    for (yy = 0; yy < h; yy++)
        for (xw = 0; xw < wd; xw++) {
            UWORD pw[8], out[8], m;
            WORD bit;
            for (k = 0; k < np; k++) pw[k] = (UWORD)data[(long)k * wd * h + (long)yy * wd + xw];
            for (k = 0; k < P; k++) out[k] = 0;
            for (bit = 15, m = 0x8000; bit >= 0; bit--, m >>= 1) {
                WORD pen = 0, pix;
                for (k = 0; k < np; k++) if (pw[k] & m) pen |= 1 << k;
                pix = pen_to_pixel(v->s, pen);
                for (k = 0; k < P; k++) if ((pix >> k) & 1) out[k] |= m;
            }
            for (k = 0; k < P; k++) buf[((long)yy * wd + xw) * P + k] = out[k];
        }
    kmemset(&scr, 0, sizeof scr);
    src.fd_addr = mask; src.fd_w = w; src.fd_h = h; src.fd_wdwidth = wd; src.fd_stand = 0; src.fd_nplanes = 1;
    dev.fd_addr = buf; dev.fd_w = w; dev.fd_h = h; dev.fd_wdwidth = wd; dev.fd_stand = 0; dev.fd_nplanes = P;
    pxy[0] = 0; pxy[1] = 0; pxy[2] = w - 1; pxy[3] = h - 1;
    pxy[4] = x + cb->monoblk.ib_xicon; pxy[5] = y + cb->monoblk.ib_yicon;
    pxy[6] = pxy[4] + w - 1; pxy[7] = pxy[5] + h - 1;
    xv_rtcpyfm(vh, MD_TRANS, pxy, &src, &scr, 0, 0);        /* clear under the mask */
    xv_cpyfm(vh, 7, pxy, &dev, &scr);                       /* S OR D */
    if (sel && !best->sel_data) xv_rtcpyfm(vh, MD_XOR, pxy, &src, &scr, 1, 0);
    kfree(buf);
    return 1;
}

static const THEME *tv(WORD vh);

/* AmigaOS 2.0 icons sit in a raised box (pressed in when selected), with
 * their label on the background.  Only icons laid out with room above the
 * image (ib_yicon >= 2, as XDesk does in that theme) get the box. */
static int amiga_icon_box(WORD vh, ICONBLK *ib, WORD x, WORD y, WORD sel)
{
    const THEME *t = tv(vh);
    WORD gap = ib->ib_ytext - (ib->ib_yicon + ib->ib_hicon);
    GRECT r;
    WORD x1, y1, x2, y2, lt, rb;
    if (t->look != LK_AMIGA20 || ib->ib_yicon < 2 || gap < 2) return 0;
    r.g_x = x + ib->ib_xicon - 4; r.g_y = y + ib->ib_yicon - 2;
    r.g_w = ib->ib_wicon + 8;     r.g_h = ib->ib_hicon + 4;
    xv_fill(vh, &r, t->face, 1, 1, MD_REPLACE);
    x1 = r.g_x; y1 = r.g_y; x2 = r.g_x + r.g_w - 1; y2 = r.g_y + r.g_h - 1;
    lt = sel ? t->shadow : t->light; rb = sel ? t->light : t->shadow;
    xv_line(vh, x1, y1, x2 - 1, y1, lt, MD_REPLACE);
    xv_line(vh, x1, y1, x1, y2 - 1, lt, MD_REPLACE);
    xv_line(vh, x1 + 1, y2, x2, y2, rb, MD_REPLACE);
    xv_line(vh, x2, y1 + 1, x2, y2, rb, MD_REPLACE);
    return 1;
}

static void draw_icon(WORD vh, ICONBLK *ib, WORD x, WORD y, WORD sel, const GRECT *clip, int colour)
{
    int abox = amiga_icon_box(vh, ib, x, y, sel);
    MFDB src, scr;
    WORD pxy[8], fg = (ib->ib_char >> 12) & 15, bg = (ib->ib_char >> 8) & 15;
    GRECT tr;
    (void)clip;
    if (sel) { WORD t = fg; fg = bg; bg = t; }
    kmemset(&scr, 0, sizeof scr);
    src.fd_w = ib->ib_wicon; src.fd_h = ib->ib_hicon;
    src.fd_wdwidth = (ib->ib_wicon + 15) / 16; src.fd_stand = 0; src.fd_nplanes = 1;
    pxy[0] = 0; pxy[1] = 0; pxy[2] = ib->ib_wicon - 1; pxy[3] = ib->ib_hicon - 1;
    pxy[4] = x + ib->ib_xicon; pxy[5] = y + ib->ib_yicon;
    pxy[6] = pxy[4] + ib->ib_wicon - 1; pxy[7] = pxy[5] + ib->ib_hicon - 1;
    if (!colour || !draw_cicon_image(vh, (CICONBLK *)ib, x, y, sel)) {
        src.fd_addr = ib->ib_pmask;
        xv_rtcpyfm(vh, MD_TRANS, pxy, &src, &scr, bg, fg);
        src.fd_addr = ib->ib_pdata;
        xv_rtcpyfm(vh, MD_TRANS, pxy, &src, &scr, fg, bg);
    }
    if (ib->ib_char & 0xFF) {
        char s[2]; s[0] = (char)(ib->ib_char & 0xFF); s[1] = 0;
        xv_font(vh, 1);
        xv_text(vh, x + ib->ib_xicon + ib->ib_xchar, y + ib->ib_yicon + ib->ib_ychar, s, fg, MD_TRANS, 0);
        xv_font(vh, 0);
    }
    if (ib->ib_wtext > 0 && ib->ib_htext > 0) {
        tr.g_x = x + ib->ib_xtext; tr.g_y = y + ib->ib_ytext; tr.g_w = ib->ib_wtext; tr.g_h = ib->ib_htext;
        if (abox) {                       /* Workbench: the label on the backdrop */
            xv_fill(vh, &tr, tv(vh)->face, 1, 1, MD_REPLACE);
            if (ib->ib_ptext) draw_text_in(vh, &tr, ib->ib_ptext, 2, sel ? tv(vh)->light : 1, MD_TRANS, 1, 0);
        } else {
            xv_fill(vh, &tr, sel ? 1 : 0, 1, 1, MD_REPLACE);
            if (ib->ib_ptext) draw_text_in(vh, &tr, ib->ib_ptext, 2, sel ? 0 : 1, MD_TRANS, 1, 0);
        }
    }
}

/* ------------------------------------------------------------------
 * AES 4 three-dimensional objects (TOS 4 look), on 16-colour workspaces.
 * d3: 0 = flat, 1 = honour FL3D flags, 2 = also imply them for plain
 * dialogs (outlined/shadowed white root box): buttons become activators,
 * radio buttons indicators, white boxes take the grey background.
 */
/* 3D pens come from the workspace's theme: TOS 4 / MagiC grey ramp with
 * 16 colours, the Workbench grey/white/black with AmigaOS 2.0 (also in
 * 4 colours).  TOS 2 and AmigaOS 1.3 dialogs are always flat. */
static const THEME *tv(WORD vh)
{
    VWK *v = vwk_get(vh);
    return th_get(v ? v->ws : 0);
}
#define P_WHITE (tv(vh)->light)
#define P_BLACK (tv(vh)->outline)
#define P_FACE  (tv(vh)->face)
#define P_DARK  (tv(vh)->shadow)

static WORD d3_mode(OBJECT *tree, WORD vh)
{
    VWK *v = vwk_get(vh);
    OBJECT *r = &tree[ROOT];
    if (!v || !th_get(v->ws)->is3d || G.dialogs3d == D3_OFF) return 0;
    /* a tree that carries 3D flags itself was designed for them: no guessing */
    if (G.dialogs3d == D3_ALL && !(r->ob_flags & OF_FL3DMASK)) {
        if ((r->ob_type & 0xFF) == G_BOX && (r->ob_state & (OS_OUTLINED | OS_SHADOWED))) return 2;
        WORD h;
        for (h = 1; h <= MAX_WIN; h++)          /* shown in any dialog window? */
            if (G.wins[h].used && G.wins[h].is_dlg && G.wins[h].dtree == tree) return 2;
    }
    return 1;
}

static int white_fill(const COLW *c) { return c->pattern == 0 || (c->pattern == 7 && c->fill == 0); }

static WORD eff3d(OBJECT *tree, WORD idx, WORD d3)
{
    OBJECT *o = &tree[idx];
    WORD f = o->ob_flags & OF_FL3DMASK, type = o->ob_type & 0xFF;
    if (!d3) return 0;
    if (f || d3 < 2) return f;
    if (type == G_BUTTON) return (o->ob_flags & OF_RBUTTON) ? OF_FL3DIND : OF_FL3DACT;
    if (idx == ROOT || type == G_BOX || type == G_BOXTEXT || type == G_FBOXTEXT || type == G_BOXCHAR) return OF_FL3DBAK;
    return 0;
}

static void bevel3d(WORD vh, const GRECT *r, int pressed)
{
    WORD x1 = r->g_x, y1 = r->g_y, x2 = r->g_x + r->g_w - 1, y2 = r->g_y + r->g_h - 1;
    WORD lt = pressed ? P_DARK : P_WHITE, rb = pressed ? P_WHITE : P_DARK;
    if (r->g_w < 3 || r->g_h < 3) return;
    xv_line(vh, x1, y1, x2 - 1, y1, lt, MD_REPLACE);
    xv_line(vh, x1, y1, x1, y2 - 1, lt, MD_REPLACE);
    xv_line(vh, x1 + 1, y2, x2, y2, rb, MD_REPLACE);
    xv_line(vh, x2, y1 + 1, x2, y2, rb, MD_REPLACE);
}

/* Activator / indicator: face, bevel, centred label.  Returns 1 if drawn. */
static int draw_3dbutton(OBJECT *o, const GRECT *r, WORD f, LONG spec, WORD vh)
{
    WORD type = o->ob_type & 0xFF, state = o->ob_state, face, tcol = P_BLACK, off = 0;
    int sel = (state & OS_SELECTED) != 0, radio = (o->ob_flags & OF_RBUTTON) != 0, pressed = 0;
    const char *txt = NULL;
    char one[2];
    WORD thick = 0;
    COLW c;
    /* indicators are white in TOS 4; Workbench gadgets are all grey */
    face = (f == OF_FL3DACT || tv(vh)->look == LK_AMIGA20) ? P_FACE : P_WHITE;
    switch (type) {
    case G_BUTTON:
        txt = (const char *)spec;
        thick = -1;
        if (o->ob_flags & OF_DEFAULT) thick--;
        if (o->ob_flags & OF_EXIT) thick--;
        /* Workbench buttons are bevels only; the default one is outlined */
        if (tv(vh)->look == LK_AMIGA20) thick = (o->ob_flags & OF_DEFAULT) ? -1 : 0;
        break;
    case G_BOXCHAR:
        one[0] = (char)(spec >> 24); one[1] = 0; txt = one;
        thick = (signed char)(spec >> 16);
        colw((UWORD)spec, &c);
        if (!white_fill(&c) && f == OF_FL3DIND) face = c.fill;
        break;
    case G_BOX:
        thick = (signed char)(spec >> 16);
        colw((UWORD)spec, &c);
        if (!white_fill(&c) && f == OF_FL3DIND) face = c.fill;
        break;
    case G_BOXTEXT: {
        TEDINFO *t = (TEDINFO *)spec;
        txt = t->te_ptext;
        thick = t->te_thickness;
        break;
    }
    default:
        return 0;
    }
    if (sel) {
        if (radio || f == OF_FL3DIND) { face = P_DARK; tcol = P_WHITE; }
        else { pressed = 1; off = 1; }
    }
    if (state & OS_DISABLED) tcol = tv(vh)->dim;
    xv_fill(vh, r, face, 1, 1, MD_REPLACE);
    if (thick) xv_frame(vh, r, tv(vh)->look == LK_AMIGA20 ? 1 : P_BLACK, thick);
    {
        GRECT in = *r;
        if (thick > 0) { in.g_x += thick; in.g_y += thick; in.g_w -= 2 * thick; in.g_h -= 2 * thick; }
        bevel3d(vh, &in, pressed);
    }
    if (txt && txt[0]) {
        GRECT tr = *r;
        tr.g_x += off; tr.g_y += off;
        draw_text_in(vh, &tr, txt, 2, tcol, MD_TRANS, type == G_BOXTEXT && ((TEDINFO *)spec)->te_font == 5, 0);
    }
    return 1;
}

#ifdef XGEM_PC
/* ------------------------------------------------------------------
 * The TOS 4 and 5 look, to the pixel (with 16 colours or more). How it looks is as seen on the screen of a Falcon's AES:
 *   IND, ACT  2 pixels larger on every side; light and shadow within the border. Pressed, an indicator is dark and its text
 *             light; an activator's light and shadow change places, and its text moves by one
 *   BAK       white is grey; the outline is a slope of 3 pixels
 *   DISABLED  every other pixel is white, or the grey of BAK
 */
static void grow(GRECT *r, WORD n) { r->g_x -= n; r->g_y -= n; r->g_w += 2 * n; r->g_h += 2 * n; }

static void slope3(WORD vh, const GRECT *r)
{
    WORD x1 = r->g_x, y1 = r->g_y, x2 = r->g_x + r->g_w - 1, y2 = r->g_y + r->g_h - 1, k;
    xv_line(vh, x1 - 3, y1 - 3, x2 + 3, y1 - 3, P_FACE, MD_REPLACE);
    xv_line(vh, x1 - 3, y1 - 3, x1 - 3, y2 + 3, P_FACE, MD_REPLACE);
    for (k = 2; k; k--) {
        xv_line(vh, x1 - k, y1 - k, x2 + k, y1 - k, P_WHITE, MD_REPLACE);
        xv_line(vh, x1 - k, y1 - k, x1 - k, y2 + k, P_WHITE, MD_REPLACE);
    }
    for (k = 1; k <= 3; k++) {
        xv_line(vh, x1 - k + 1, y2 + k, x2 + 3, y2 + k, P_DARK, MD_REPLACE);
        xv_line(vh, x2 + k, y1 - k + 1, x2 + k, y2 + 3, P_DARK, MD_REPLACE);
    }
}

static void draw_tos(OBJECT *tree, WORD idx, WORD x, WORD y, WORD vh, WORD f)
{
    OBJECT *o = &tree[idx];
    WORD type = o->ob_type & 0xFF, state = o->ob_state, thick = 0, bcol = 1, tcol = 1, move = 0, just = 2, small = 0;
    WORD act = f == OF_FL3DACT, ind = f == OF_FL3DIND, sel = (state & OS_SELECTED) != 0, filled = 1, back = 0, ted = 0;
    LONG spec = spec_of(o);
    GRECT r, in;
    COLW c;
    char buf[130];
    const char *txt = NULL;

    r.g_x = x; r.g_y = y; r.g_w = o->ob_width; r.g_h = o->ob_height;
    if (act || ind) grow(&r, 2);
    colw(0x1100, &c);
    switch (type) {
    case G_BOX: case G_IBOX: case G_BOXCHAR:
        thick = (signed char)(spec >> 16);
        colw((UWORD)spec, &c);
        if (type == G_BOXCHAR && (spec >> 24)) { buf[0] = (char)(spec >> 24); buf[1] = 0; txt = buf; }
        filled = type != G_IBOX;
        break;
    case G_BUTTON:
        thick = -1;
        if (o->ob_flags & OF_DEFAULT) thick--;
        if (o->ob_flags & OF_EXIT) thick--;
        txt = (const char *)spec;
        break;
    case G_STRING: case G_TITLE:
        txt = (const char *)spec;
        just = 0;
        filled = type == G_TITLE && !f;
        break;
    default: {
        TEDINFO *t = (TEDINFO *)spec;
        colw((UWORD)t->te_color, &c);
        if (type == G_FTEXT || type == G_FBOXTEXT) format_ted(t, buf, sizeof buf);
        else kstrncpy0(buf, (t->te_ptext && t->te_ptext[0] != '@') ? t->te_ptext : "", sizeof buf);
        ted = 1; txt = buf; just = t->te_just; small = t->te_font == 5;
        if (type == G_BOXTEXT || type == G_FBOXTEXT) thick = t->te_thickness;
        else if (!f) { filled = c.replace && c.pattern; back = c.replace; }
    } }
    bcol = c.border; tcol = c.text;
    if (f && white_fill(&c) && !(type == G_BUTTON && f == OF_FL3DBAK)) { c.pattern = 7; c.fill = ind && sel ? P_DARK : P_FACE; back = 0; }
    else if (ind && sel) c.fill ^= 15;
    if (ind && sel && filled) tcol = tcol == 1 ? 0 : tcol ^ 15;
    if (act && !sel && type != G_STRING) move = -1;

    if (filled) fill_colw(vh, &r, &c);
    in = r;
    if (thick > 0) grow(&in, (WORD)-thick);
    if (thick) xv_frame(vh, &r, bcol, thick);
    if ((act || ind) && in.g_w > 2 && in.g_h > 2) {
        WORD x1 = in.g_x, y1 = in.g_y, x2 = in.g_x + in.g_w - 1, y2 = in.g_y + in.g_h - 1;
        WORD lt = sel ? 1 : P_WHITE, rb = sel ? (act && type != G_STRING ? P_WHITE : P_FACE) : P_DARK;
        xv_line(vh, x1, y1, x2 - 1, y1, lt, MD_REPLACE);
        xv_line(vh, x1, y1, x1, y2 - 1, lt, MD_REPLACE);
        xv_line(vh, x1 + 1, y2, x2, y2, rb, MD_REPLACE);
        xv_line(vh, x2, y1 + 1, x2, y2, rb, MD_REPLACE);
    }
    if (txt && txt[0]) {
        GRECT tr = r;
        if (ted && (act || ind)) grow(&tr, -2);
        tr.g_x += move; tr.g_y += move;
        draw_text_in(vh, &tr, txt, just, tcol, back ? MD_REPLACE : MD_TRANS, small, 0);
    }
    if (sel && !act && !ind && type == G_BUTTON) xv_fill(vh, &in, 1, 1, 1, MD_XOR);
    if (state & OS_CROSSED) {
        xv_line(vh, in.g_x, in.g_y, in.g_x + in.g_w - 1, in.g_y + in.g_h - 1, 0, MD_REPLACE);
        xv_line(vh, in.g_x, in.g_y + in.g_h - 1, in.g_x + in.g_w - 1, in.g_y, 0, MD_REPLACE);
    }
    if (state & OS_CHECKED) {
        WORD cw, ch;
        buf[0] = CHK_GLYPH; buf[1] = 0;
        xv_font(vh, 0);
        cell_size(vh, &cw, &ch);
        xv_text(vh, r.g_x + 2, r.g_y, buf, 1, MD_TRANS, 0);
    }
    if (state & OS_DISABLED) xv_fill(vh, &in, f == OF_FL3DBAK ? P_FACE : 0, 2, 4, MD_TRANS);
    if (sel && !act && !ind && type != G_BUTTON && type != G_IBOX) xv_fill(vh, &in, 1, 1, 1, MD_XOR);
    if (state & OS_OUTLINED) {
        if (f == OF_FL3DBAK) slope3(vh, &r);
        else {
            GRECT o2 = r;
            xv_frame(vh, &o2, 0, -2);
            grow(&o2, 2);
            xv_frame(vh, &o2, 1, -1);
        }
    }
    if (state & OS_SHADOWED) {
        WORD w = thick < 0 ? -thick : thick, d = 2 * w, e = thick < 0 ? w : 0;
        GRECT sh;
        if (d) {
            sh.g_x = r.g_x + r.g_w + e; sh.g_y = r.g_y + d; sh.g_w = d; sh.g_h = r.g_h + e;
            xv_fill(vh, &sh, bcol, 1, 1, MD_REPLACE);
            sh.g_x = r.g_x + d; sh.g_y = r.g_y + r.g_h + e; sh.g_w = r.g_w + e; sh.g_h = d;
            xv_fill(vh, &sh, bcol, 1, 1, MD_REPLACE);
        }
    }
}

/* Those it is for: the AES's own, but no icons, images and programs' objects */
static int tos_look(WORD type, WORD d3, WORD vh)
{
    return d3 && tv(vh)->look == LK_TOS4 && ((type >= G_BOX && type <= G_BOXTEXT) || (type >= G_IBOX && type <= G_TITLE))
        && type != G_IMAGE && type != G_USERDEF && type != G_ICON && !xv_penmap_on(vh);
}
#endif

static void draw_one(OBJECT *tree, WORD idx, WORD x, WORD y, WORD vh, const GRECT *clip, WORD d3)
{
    OBJECT *o = &tree[idx];
    WORD type = o->ob_type & 0xFF, state = o->ob_state, thick = 0, bcol = 1;
    LONG spec = spec_of(o);
    GRECT r;
    COLW c;
    int xor_sel = 1;
    WORD f3;

    r.g_x = x; r.g_y = y; r.g_w = o->ob_width; r.g_h = o->ob_height;
    f3 = eff3d(tree, idx, d3);
#ifdef XGEM_PC
    if (tos_look(type, d3, vh)) { draw_tos(tree, idx, x, y, vh, f3); return; }
#endif

    if ((f3 == OF_FL3DACT || f3 == OF_FL3DIND) && draw_3dbutton(o, &r, f3, spec, vh)) {
        xor_sel = 0;
        state &= ~OS_DISABLED;            /* already shown in grey text */
        goto decorations;
    }

    switch (type) {
    case G_BOX: case G_IBOX: case G_BOXCHAR:
        thick = (signed char)(spec >> 16);
        colw((UWORD)spec, &c);
        bcol = c.border;
        if (f3 == OF_FL3DBAK && white_fill(&c)) { c.pattern = 7; c.fill = P_FACE; }
        if (type != G_IBOX) fill_colw(vh, &r, &c);
        if (type == G_BOXCHAR && (spec >> 24)) {
            char s[2]; s[0] = (char)(spec >> 24); s[1] = 0;
            draw_text_in(vh, &r, s, 2, c.text, c.replace ? MD_REPLACE : MD_TRANS, 0, 0);
        }
        break;
    case G_TEXT: case G_BOXTEXT: case G_FTEXT: case G_FBOXTEXT: {
        TEDINFO *t = (TEDINFO *)spec;
        char buf[130];
        colw((UWORD)t->te_color, &c);
        bcol = c.border;
        if (f3 == OF_FL3DBAK && white_fill(&c)) { c.pattern = 7; c.fill = P_FACE; }
        if (type == G_BOXTEXT || type == G_FBOXTEXT) {
            thick = t->te_thickness;
            fill_colw(vh, &r, &c);
        } else if (c.replace && c.pattern) {
            fill_colw(vh, &r, &c);
        }
        if (type == G_FTEXT || type == G_FBOXTEXT) format_ted(t, buf, sizeof buf);
        else kstrncpy0(buf, (t->te_ptext && t->te_ptext[0] != '@') ? t->te_ptext : "", sizeof buf);
        draw_text_in(vh, &r, buf, t->te_just, c.text, c.replace ? MD_REPLACE : MD_TRANS,
                     t->te_font == 5, (state & OS_DISABLED) ? TXT_LIGHT : 0);
        break;
    }
    case G_STRING: case G_TITLE:
        if (xv_penmap_on(vh)) {
            /* themed menus (Amiga): the highlight has colours of its own */
            int sel = (state & OS_SELECTED) && !(state & OS_DISABLED);
            xv_penmap_sel(vh, sel ? 1 : type == G_TITLE ? 2 : 0);
            xv_fill(vh, &r, 0, 1, 1, MD_REPLACE);
            draw_text_in(vh, &r, (char *)spec, 0, 1, MD_TRANS, 0, (state & OS_DISABLED) ? TXT_LIGHT : 0);
            xv_penmap_sel(vh, 0);
            xor_sel = 0;
            break;
        }
        /* MagiC draws menu separators as dotted rules */
        if (type == G_STRING && tv(vh)->look == LK_MAGIC && ((char *)spec)[0] == '-' && ((char *)spec)[1] == '-') {
            GRECT l = r;
            l.g_y += r.g_h / 2; l.g_h = 1;
            xv_fill(vh, &l, 1, 2, 4, MD_TRANS);
            xor_sel = 0;
            break;
        }
        /* menu titles sit on the white bar: clear first so a redraw after
         * deselection doesn't leave the old inverted background behind */
        if (type == G_TITLE) xv_fill(vh, &r, 0, 1, 1, MD_REPLACE);
        draw_text_in(vh, &r, (char *)spec, 0, 1, MD_TRANS, 0, (state & OS_DISABLED) ? TXT_LIGHT : 0);
        break;
    case G_BUTTON:
        thick = -1;
        if (o->ob_flags & OF_DEFAULT) thick--;
        if (o->ob_flags & OF_EXIT) thick--;
        xv_fill(vh, &r, 0, 1, 1, MD_REPLACE);
        draw_text_in(vh, &r, (char *)spec, 2, 1, MD_TRANS, 0, (state & OS_DISABLED) ? TXT_LIGHT : 0);
        break;
    case G_IMAGE: {
        BITBLK *b = (BITBLK *)spec;
        MFDB src, scr;
        WORD pxy[8];
        kmemset(&scr, 0, sizeof scr);
        src.fd_addr = b->bi_pdata; src.fd_w = b->bi_wb * 8; src.fd_h = b->bi_hl;
        src.fd_wdwidth = b->bi_wb / 2; src.fd_stand = 0; src.fd_nplanes = 1;
        pxy[0] = 0; pxy[1] = 0; pxy[2] = b->bi_wb * 8 - 1; pxy[3] = b->bi_hl - 1;
        pxy[4] = x + b->bi_x; pxy[5] = y + b->bi_y; pxy[6] = pxy[4] + pxy[2]; pxy[7] = pxy[5] + pxy[3];
        xv_rtcpyfm(vh, MD_TRANS, pxy, &src, &scr, b->bi_color, 0);
        break;
    }
    case G_ICON: case G_CICON:
        draw_icon(vh, (ICONBLK *)spec, x, y, state & OS_SELECTED, clip, type == G_CICON);
        xor_sel = 0;
        break;
    case G_USERDEF: {
        USERBLK *u = (USERBLK *)spec;
        PARMBLK pb;
        pb.pb_tree = tree; pb.pb_obj = idx;
        pb.pb_prevstate = pb.pb_currstate = state;
#ifdef XGEM_PC
        if (chg_tree == tree && chg_obj == idx) pb.pb_prevstate = chg_old;      /* objc_change: it may draw only the difference */
#endif
        pb.pb_x = x; pb.pb_y = y; pb.pb_w = o->ob_width; pb.pb_h = o->ob_height;
        if (clip) { pb.pb_xc = clip->g_x; pb.pb_yc = clip->g_y; pb.pb_wc = clip->g_w; pb.pb_hc = clip->g_h; }
        else { pb.pb_xc = x; pb.pb_yc = y; pb.pb_wc = o->ob_width; pb.pb_hc = o->ob_height; }
        pb.pb_parm = u->ub_parm;
        state = (WORD)u->ub_code(&pb);
        xv_clip(vh, clip);              /* the user code may have changed it */
        break;
    }
    }

    if (thick) xv_frame(vh, &r, bcol, thick);
    if (f3 == OF_FL3DBAK && idx == ROOT && type == G_BOX) {   /* raised dialog panel */
        GRECT in = r;
        WORD t = thick > 0 ? thick : 0;
        in.g_x += t; in.g_y += t; in.g_w -= 2 * t; in.g_h -= 2 * t;
        bevel3d(vh, &in, 0);
    }

decorations:
    if ((state & OS_SELECTED) && xor_sel && type != G_IBOX)
        xv_fill(vh, &r, 1, 1, 1, MD_XOR);
    if (state & OS_CROSSED) {
        xv_line(vh, r.g_x, r.g_y, r.g_x + r.g_w - 1, r.g_y + r.g_h - 1, 0, MD_REPLACE);
        xv_line(vh, r.g_x, r.g_y + r.g_h - 1, r.g_x + r.g_w - 1, r.g_y, 0, MD_REPLACE);
    }
    if (state & OS_CHECKED) {
        char s[2]; s[0] = CHK_GLYPH; s[1] = 0;
        xv_font(vh, 0);
        {
            WORD cw, ch;
            cell_size(vh, &cw, &ch);
            xv_text(vh, r.g_x + 2, r.g_y + (r.g_h - ch) / 2, s, 1, MD_TRANS, 0);
        }
    }
    if ((state & OS_DISABLED) && type != G_STRING && type != G_TITLE && type != G_TEXT
        && type != G_FTEXT && type != G_BOXTEXT && type != G_FBOXTEXT && type != G_BUTTON)
        xv_fill(vh, &r, 0, 2, 4, MD_TRANS);
    if (state & OS_OUTLINED) {
        GRECT o2 = r;
        o2.g_x -= 1; o2.g_y -= 1; o2.g_w += 2; o2.g_h += 2;
        xv_frame(vh, &o2, 0, 2);
        o2.g_x -= 2; o2.g_y -= 2; o2.g_w += 4; o2.g_h += 4;
        xv_frame(vh, &o2, 1, 1);
    }
    if (state & OS_SHADOWED) {
        WORD s = thick < 0 ? -thick : thick, d = s ? 2 * s : 2;
        GRECT sh;
        sh.g_x = r.g_x + r.g_w; sh.g_y = r.g_y + d; sh.g_w = d; sh.g_h = r.g_h;
        xv_fill(vh, &sh, bcol, 1, 1, MD_REPLACE);
        sh.g_x = r.g_x + d; sh.g_y = r.g_y + r.g_h; sh.g_w = r.g_w; sh.g_h = d;
        xv_fill(vh, &sh, bcol, 1, 1, MD_REPLACE);
    }
}

static void draw_rec(OBJECT *tree, WORD idx, WORD x, WORD y, WORD depth, WORD vh, const GRECT *clip, WORD d3)
{
    OBJECT *o = &tree[idx];
    WORD ch;
    if (o->ob_flags & OF_HIDETREE) return;
    x += o->ob_x; y += o->ob_y;
    if (clip) {
        GRECT r;
        WORD m = 4;              /* outlines and shadows reach outside */
        r.g_x = x - m; r.g_y = y - m; r.g_w = o->ob_width + 2 * m; r.g_h = o->ob_height + 2 * m;
        if (!rc_intersect(clip, &r) && (o->ob_head == NIL || depth == 0)) return;
    }
    draw_one(tree, idx, x, y, vh, clip, d3);
    if (depth <= 0 || o->ob_head == NIL) return;
    for (ch = o->ob_head; ch != idx && ch != NIL; ch = tree[ch].ob_next)
        draw_rec(tree, ch, x, y, depth - 1, vh, clip, d3);
}

/* Rectangles to draw a tree into: the visible parts of its dialog window
 * if it is shown in one (other programs' windows may cover it), else the
 * clip itself.  Returns the dialog window so the caller can lock. */
static WORD draw_rects(OBJECT *tree, const GRECT *clip, WORD vh, GRECT *rl, WIN **dwp)
{
    WIN *dw = dlg_of_tree(tree);
    *dwp = dw;
    if (dw) return win_visible(dw, clip, rl);
    if (clip) rl[0] = *clip;
    else {
        VWK *v = vwk_get(vh);
        rl[0].g_x = 0; rl[0].g_y = 0;
        rl[0].g_w = v ? v->s->w : 640; rl[0].g_h = v ? v->s->h : 400;
    }
    return 1;
}

void ob_draw(OBJECT *tree, WORD start, WORD depth, const GRECT *clip, WORD vh)
{
    WORD px = 0, py = 0, parent, n, i, d3;
    GRECT rl[MAX_RL];
    WIN *dw;
    if (!tree) return;
    parent = ob_parent(tree, start);
    if (parent != NIL) ob_offset(tree, parent, &px, &py);
    d3 = d3_mode(tree, vh);
    n = draw_rects(tree, clip, vh, rl, &dw);
    if (dw) mtx_lock(&G.ws[dw->ws].scr, -1);
    xv_mouse_off(vh);
    xv_font(vh, 0);
    for (i = 0; i < n; i++) {
        xv_clip(vh, &rl[i]);
        draw_rec(tree, start, px, py, depth, vh, &rl[i], d3);
    }
    xv_clip(vh, NULL);
    xv_mouse_on(vh);
    if (dw) mtx_unlock(&G.ws[dw->ws].scr);
}

/* ------------------------------------------------------------ find */
static void find_rec(OBJECT *tree, WORD idx, WORD x0, WORD y0, WORD depth, WORD mx, WORD my, WORD *found)
{
    OBJECT *o = &tree[idx];
    GRECT r;
    WORD ch;
    if (o->ob_flags & OF_HIDETREE) return;
    r.g_x = x0 + o->ob_x; r.g_y = y0 + o->ob_y; r.g_w = o->ob_width; r.g_h = o->ob_height;
    if (!rc_inside(mx, my, &r)) return;
    *found = idx;
    if (depth <= 0) return;
    for (ch = o->ob_head; ch != idx && ch != NIL; ch = tree[ch].ob_next)
        find_rec(tree, ch, r.g_x, r.g_y, depth - 1, mx, my, found);
}

WORD ob_find(OBJECT *tree, WORD start, WORD depth, WORD x, WORD y)
{
    WORD px = 0, py = 0, found = NIL, parent = ob_parent(tree, start);
    if (parent != NIL) ob_offset(tree, parent, &px, &py);
    find_rec(tree, start, px, py, depth, x, y, &found);
    return found;
}

void ob_change(OBJECT *tree, WORD obj, const GRECT *clip, WORD newstate, int redraw, WORD vh)
{
    WORD old = tree[obj].ob_state, type = tree[obj].ob_type & 0xFF;
    tree[obj].ob_state = newstate;
    if (!redraw) return;
    /* Only SELECTED toggled on an object drawn by inversion: invert in
     * place, as TOS does.  Redrawing a transparent G_STRING would leave
     * the inverted background behind (menu items, radio labels).        */
    if ((old ^ newstate) == OS_SELECTED && type != G_ICON && type != G_CICON
        && type != G_USERDEF && type != G_IBOX && !eff3d(tree, obj, d3_mode(tree, vh))
        && !xv_penmap_on(vh)) {
        GRECT r, rl[MAX_RL];
        WIN *dw;
        WORD n, i;
        ob_offset(tree, obj, &r.g_x, &r.g_y);
        r.g_w = tree[obj].ob_width; r.g_h = tree[obj].ob_height;
        n = draw_rects(tree, clip, vh, rl, &dw);
        if (dw) mtx_lock(&G.ws[dw->ws].scr, -1);
        xv_mouse_off(vh);
        for (i = 0; i < n; i++) {
            xv_clip(vh, &rl[i]);
            xv_fill(vh, &r, 1, 1, 1, MD_XOR);
        }
        xv_clip(vh, NULL);
        xv_mouse_on(vh);
        if (dw) mtx_unlock(&G.ws[dw->ws].scr);
        return;
    }
#ifdef XGEM_PC
    chg_old = old; chg_obj = obj; chg_tree = tree;
    ob_draw(tree, obj, 0, clip, vh);
    chg_tree = NULL;
#else
    ob_draw(tree, obj, 0, clip, vh);
#endif
}

/* ------------------------------------------------------------- editing */
static int valid_char(char v, WORD *c)
{
    WORD ch = *c;
    switch (v) {
    case '9': return ch >= '0' && ch <= '9';
    case 'A': if (ch >= 'a' && ch <= 'z') *c = ch - 32;
              return (ch >= 'A' && ch <= 'Z') || (*c >= 'A' && *c <= 'Z') || ch == ' ';
    case 'a': return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == ' ';
    case 'N': if (ch >= 'a' && ch <= 'z') *c = ch - 32;
              return (*c >= 'A' && *c <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ';
    case 'n': return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ';
    case 'F': if (ch >= 'a' && ch <= 'z') *c = ch - 32;
              return ch > ' ' && ch != ':' && ch != '\\' && ch != '.' && ch < 127;
    case 'f': return ch > ' ' && ch != ':' && ch != '\\' && ch < 127;
    case 'P': case 'p': if (v == 'P' && ch >= 'a' && ch <= 'z') *c = ch - 32;
              return ch > ' ' && ch < 127;
    default:  return ch >= ' ' && ch < 256;
    }
}

static void cursor_line(OBJECT *tree, WORD obj, WORD idx, WORD vh, GRECT *ln)
{
    TEDINFO *t = (TEDINFO *)spec_of(&tree[obj]);
    WORD x, y, cw, ch, pos = 0, n = 0, total, tw;
    const char *tm = t->te_ptmplt;
    char buf[130];
    ob_offset(tree, obj, &x, &y);
    xv_font(vh, t->te_font == 5);
    cell_size(vh, &cw, &ch);
    format_ted(t, buf, sizeof buf);
    total = (WORD)kstrlen(buf);
    tw = total * cw;
    if (t->te_just == 1) x += tree[obj].ob_width - tw;
    else if (t->te_just == 2) x += (tree[obj].ob_width - tw) / 2;
    if (tm) {
        for (pos = 0; tm[pos]; pos++) {
            if (tm[pos] == '_') { if (n == idx) break; n++; }
        }
    } else pos = idx;
    y += (tree[obj].ob_height - ch) / 2;
    ln->g_x = x + pos * cw; ln->g_y = y; ln->g_w = 1; ln->g_h = ch;
    if (t->te_font == 5) xv_font(vh, 0);
}

static void xor_cursor(OBJECT *tree, WORD obj, WORD idx, WORD vh, WIN *only)
{
    GRECT ln, rl[MAX_RL];
    WIN *dw = only;
    WORD n, i;
    cursor_line(tree, obj, idx, vh, &ln);
    if (dw) n = win_visible(dw, &ln, rl);
    else n = draw_rects(tree, &ln, vh, rl, &dw);
    if (dw) mtx_lock(&G.ws[dw->ws].scr, -1);
    xv_mouse_off(vh);
    for (i = 0; i < n; i++) {
        xv_clip(vh, &rl[i]);
        xv_line(vh, ln.g_x, ln.g_y, ln.g_x, ln.g_y + ln.g_h - 1, 1, MD_XOR);
    }
    xv_clip(vh, NULL);
    xv_mouse_on(vh);
    if (dw) mtx_unlock(&G.ws[dw->ws].scr);
}

/* toggle the text cursor; dialog windows remember it so a repaint by the
 * AES can put it back */
static void edit_cursor(OBJECT *tree, WORD obj, WORD idx, WORD vh)
{
    WIN *dw = dlg_of_tree(tree);
    xor_cursor(tree, obj, idx, vh, NULL);
    if (dw) { dw->dedit = obj; dw->didx = idx; dw->dcur = !dw->dcur; }
}

/* called after the AES repainted a dialog window that had its cursor on */
void ob_draw_cursor(WIN *w, WORD vh)
{
    if (w->dtree && w->dedit > 0) xor_cursor(w->dtree, w->dedit, w->didx, vh, w);
}

WORD ob_edit(OBJECT *tree, WORD obj, WORD kc, WORD *idx, WORD kind, WORD vh)
{
    TEDINFO *t;
    char *s;
    WORD len, max = 0, i;
    const char *tm;
    if ((tree[obj].ob_type & 0xFF) != G_FTEXT && (tree[obj].ob_type & 0xFF) != G_FBOXTEXT) return 0;
    t = (TEDINFO *)spec_of(&tree[obj]);
    s = t->te_ptext;
    tm = t->te_ptmplt;
    if (s[0] == '@') s[0] = 0;
    len = (WORD)kstrlen(s);
    if (tm) for (i = 0; tm[i]; i++) if (tm[i] == '_') max++;
    if (!tm || max > t->te_txtlen - 1) max = t->te_txtlen - 1;

    switch (kind) {
    case 1:                       /* ED_INIT */
        *idx = len;
        edit_cursor(tree, obj, *idx, vh);
        return 1;
    case 3:                       /* ED_END */
        edit_cursor(tree, obj, *idx, vh);
        return 1;
    case 2: {                     /* ED_CHAR */
        WORD scan = (kc >> 8) & 0xFF, ch = kc & 0xFF;
        GRECT r;
        edit_cursor(tree, obj, *idx, vh);
        if (*idx > len) *idx = len;
        if (scan == 0x0E) { if (*idx > 0) { kmemmove(s + *idx - 1, s + *idx, len - *idx + 1); (*idx)--; } }
        else if (scan == 0x53) { if (*idx < len) kmemmove(s + *idx, s + *idx + 1, len - *idx); }
        else if (scan == 0x4B) { if (*idx > 0) (*idx)--; }
        else if (scan == 0x4D) { if (*idx < len) (*idx)++; }
        else if (scan == 0x47) { *idx = 0; }
        else if (scan == 0x01) { s[0] = 0; *idx = 0; }
        else if (ch >= ' ') {
            char v = (t->te_pvalid && *idx < (WORD)kstrlen(t->te_pvalid)) ? t->te_pvalid[*idx]
                     : (t->te_pvalid && t->te_pvalid[0] ? t->te_pvalid[kstrlen(t->te_pvalid) - 1] : 'X');
            if (len < max && valid_char(v, &ch)) {
                kmemmove(s + *idx + 1, s + *idx, len - *idx + 1);
                s[*idx] = (char)ch;
                (*idx)++;
            } else if (len < max && tm) {
                /* typed a template literal (e.g. '.' in a filename): jump past it */
                WORD n = 0, p;
                for (p = 0; tm[p]; p++) {
                    if (tm[p] == '_') n++;
                    else if (n >= *idx && tm[p] == ch) {
                        while (*idx < n && len < max) { kmemmove(s + *idx + 1, s + *idx, len - *idx + 1); s[*idx] = ' '; (*idx)++; len++; }
                        break;
                    }
                }
            }
        }
        ob_offset(tree, obj, &r.g_x, &r.g_y);
        r.g_w = tree[obj].ob_width; r.g_h = tree[obj].ob_height;
        {
            WORD par = ob_parent(tree, obj);
            /* redraw the field on top of its parent's background */
            if (par != NIL && (tree[obj].ob_type & 0xFF) == G_FTEXT) ob_draw(tree, par, 0, &r, vh);
            ob_draw(tree, obj, 0, &r, vh);
        }
        edit_cursor(tree, obj, *idx, vh);
        return 1;
    }
    }
    return 1;
}

/* ------------------------------------------------------------ dispatch */
WORD objc_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout)
{
    OBJECT *tree = ain[0];
    APP *a = cur_app();
    WORD vh = ctx_vh(app_ws(a));
    (void)aout;
    if (!tree && op != 48) return 0;

    switch (op) {
    case 40: {                                       /* objc_add */
        WORD parent = in[0], child = in[1];
        tree[child].ob_next = parent;
        if (tree[parent].ob_head == NIL) tree[parent].ob_head = child;
        else tree[tree[parent].ob_tail].ob_next = child;
        tree[parent].ob_tail = child;
        return 1;
    }
    case 41: {                                       /* objc_delete */
        WORD obj = in[0], parent = ob_parent(tree, obj), prev;
        if (parent == NIL) return 0;
        if (tree[parent].ob_head == obj) {
            tree[parent].ob_head = (tree[obj].ob_next == parent) ? NIL : tree[obj].ob_next;
            if (tree[parent].ob_head == NIL) tree[parent].ob_tail = NIL;
        } else {
            for (prev = tree[parent].ob_head; tree[prev].ob_next != obj; prev = tree[prev].ob_next) ;
            tree[prev].ob_next = tree[obj].ob_next;
            if (tree[parent].ob_tail == obj) tree[parent].ob_tail = prev;
        }
        return 1;
    }
    case 42: {                                       /* objc_draw */
        GRECT c;
        c.g_x = in[2]; c.g_y = in[3]; c.g_w = in[4]; c.g_h = in[5];
        ob_draw(tree, in[0], in[1], &c, vh);
        return 1;
    }
    case 43: return ob_find(tree, in[0], in[1], in[2], in[3]);
    case 44: ob_offset(tree, in[0], &out[1], &out[2]); return 1;
    case 45: {                                       /* objc_order */
        WORD obj = in[0], pos = in[1], parent = ob_parent(tree, obj), cur, i;
        WORD in2[2];
        if (parent == NIL) return 0;
        in2[0] = obj;
        objc_dispatch(41, in2, out, ain, aout);
        if (pos < 0 || tree[parent].ob_head == NIL) {
            in2[0] = parent; in2[1] = obj;
            objc_dispatch(40, in2, out, ain, aout);
        } else if (pos == 0) {
            tree[obj].ob_next = tree[parent].ob_head;
            tree[parent].ob_head = obj;
        } else {
            cur = tree[parent].ob_head;
            for (i = 1; i < pos && tree[cur].ob_next != parent; i++) cur = tree[cur].ob_next;
            tree[obj].ob_next = tree[cur].ob_next;
            tree[cur].ob_next = obj;
            if (tree[parent].ob_tail == cur) tree[parent].ob_tail = obj;
        }
        return 1;
    }
    case 46: {                                       /* objc_edit */
        WORD idx = in[2];
        WORD r = ob_edit(tree, in[0], in[1], &idx, in[3], vh);
        out[1] = idx;
        return r;
    }
    case 47: {                                       /* objc_change */
        GRECT c;
        c.g_x = in[2]; c.g_y = in[3]; c.g_w = in[4]; c.g_h = in[5];
        ob_change(tree, in[0], &c, in[6], in[7], vh);
        return 1;
    }
#ifdef XGEM_AES41
    case 48: {                                       /* objc_sysvar */
        const THEME *t = th_get(app_ws(cur_app()));
        out[1] = out[2] = 0;
        if (in[0]) return 0;                         /* the theme decides */
        switch (in[1]) {
        case 1: out[2] = 1; return 1;                /* LK3DIND: the colour changes  */
        case 2: out[1] = 1; return 1;                /* LK3DACT: the text moves      */
        case 3: case 4: case 5: out[1] = t->is3d ? t->face : 0; return 1;    /* the colours */
#ifdef XGEM_PC
        case 6: if (t->look == LK_TOS4 && t->is3d) out[1] = out[2] = 2; return 1;    /* AD3DVAL */
#else
        case 6: return 1;                            /* AD3DVAL: nothing outside the object */
#endif
        }
        return 0;
    }
#else
    case 48: out[1] = out[2] = 0; return 0;          /* objc_sysvar */
#endif
    }
    return 0;
}
