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
 * aes_form.c - form_* (dialogs, alerts) and graf_* (rubber bands, drag
 *              boxes, mouse shapes, state).
 *
 * Dialog and alert backgrounds are saved and restored with the blitter
 * (vro_cpyfm to and from an off-screen MFDB), so closing an alert does
 * not make every application underneath redraw.
 */
#include "aes.h"

/* ---------------------------------------------------------- mouse forms */
#define MF(xh, yh) xh, yh, 1, 0, 1
#ifdef XGEM_PC
const
#else
static const
#endif
MFORM forms[8] = {
    { MF(0, 0),    /* ARROW */
      { 0xC000,0xE000,0xF000,0xF800,0xFC00,0xFE00,0xFF00,0xFF80,0xFFC0,0xFE00,0xEF00,0xCF00,0x0780,0x0780,0x03C0,0x0000 },
      { 0x0000,0x4000,0x6000,0x7000,0x7800,0x7C00,0x7E00,0x7F00,0x7C00,0x6C00,0x4600,0x0600,0x0300,0x0300,0x0000,0x0000 } },
    { MF(4, 7),    /* TEXT_CRSR */
      { 0xFF80,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0x1C00,0xFF80,0x0000,0x0000 },
      { 0x7700,0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x7700,0x0000,0x0000 } },
    { MF(7, 7),    /* BUSYBEE (hourglass) */
      { 0xFFFF,0x7FFE,0x3FFC,0x1FF8,0x0FF0,0x07E0,0x03C0,0x03C0,0x03C0,0x03C0,0x07E0,0x0FF0,0x1FF8,0x3FFC,0x7FFE,0xFFFF },
      { 0x7FFE,0x4002,0x2004,0x1008,0x0810,0x0420,0x0240,0x0180,0x0180,0x0240,0x0420,0x0810,0x1008,0x2004,0x4002,0x7FFE } },
    { MF(4, 0),    /* POINT_HAND */
      { 0x0C00,0x1E00,0x1E00,0x1E00,0x1FB0,0x1FFC,0x7FF8,0xFFF8,0xFFF8,0xFFF8,0x7FF8,0x7FF0,0x3FF0,0x1FE0,0x0FC0,0x0000 },
      { 0x0C00,0x1200,0x1200,0x1200,0x13B0,0x124C,0x7248,0x9248,0x8008,0x8008,0x4008,0x4010,0x2010,0x1020,0x0FC0,0x0000 } },
    { MF(7, 7),    /* FLAT_HAND */
      { 0x0C00,0x1E00,0x1E00,0x1E00,0x1FB0,0x1FFC,0x7FF8,0xFFF8,0xFFF8,0xFFF8,0x7FF8,0x7FF0,0x3FF0,0x1FE0,0x0FC0,0x0000 },
      { 0x0C00,0x1200,0x1200,0x1200,0x13B0,0x124C,0x7248,0x9248,0x8008,0x8008,0x4008,0x4010,0x2010,0x1020,0x0FC0,0x0000 } },
    { MF(7, 7),    /* THIN_CROSS */
      { 0x0380,0x0380,0x0380,0x0380,0x0380,0x0380,0xFFFE,0xFFFE,0xFFFE,0x0380,0x0380,0x0380,0x0380,0x0380,0x0380,0x0000 },
      { 0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0xFFFE,0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0x0000 } },
    { MF(7, 7),    /* THICK_CROSS */
      { 0x07C0,0x07C0,0x07C0,0x07C0,0x07C0,0xFFFE,0xFFFE,0xFFFE,0xFFFE,0xFFFE,0x07C0,0x07C0,0x07C0,0x07C0,0x07C0,0x0000 },
      { 0x0000,0x0380,0x0380,0x0380,0x0380,0x0380,0x7FFC,0x7FFC,0x7FFC,0x0380,0x0380,0x0380,0x0380,0x0380,0x0000,0x0000 } },
    { MF(7, 7),    /* OUTLN_CROSS */
      { 0x07C0,0x07C0,0x07C0,0x07C0,0x07C0,0x07C0,0xFFFE,0xFFFE,0xFFFE,0x07C0,0x07C0,0x07C0,0x07C0,0x07C0,0x07C0,0x0000 },
      { 0x0280,0x0280,0x0280,0x0280,0x0280,0x0280,0xFC7E,0x8002,0xFC7E,0x0280,0x0280,0x0280,0x0280,0x0280,0x0280,0x0000 } }
};

/* ------------------------------------------------------- save/restore */
GRECT *ws_save_area(WORD ws, WORD vh, const GRECT *r, MFDB *save)
{
    SURFACE *s = &g_surf[ws];
    WORD pxy[8];
    MFDB scr;
    long size;
    kmemset(&scr, 0, sizeof scr);
    save->fd_w = r->g_w; save->fd_h = r->g_h;
    save->fd_wdwidth = (r->g_w + 15) / 16 + 1;
    save->fd_stand = 0; save->fd_nplanes = s->planes;
    size = (long)save->fd_wdwidth * 2 * s->planes * r->g_h;
    save->fd_addr = kalloc(size);
    if (!save->fd_addr) return NULL;
    pxy[0] = r->g_x; pxy[1] = r->g_y; pxy[2] = r->g_x + r->g_w - 1; pxy[3] = r->g_y + r->g_h - 1;
    pxy[4] = 0; pxy[5] = 0; pxy[6] = r->g_w - 1; pxy[7] = r->g_h - 1;
    xv_mouse_off(vh);
    xv_cpyfm(vh, 3, pxy, &scr, save);
    xv_mouse_on(vh);
    return (GRECT *)r;
}

void ws_restore_area(WORD vh, const GRECT *r, MFDB *save)
{
    WORD pxy[8];
    MFDB scr;
    if (!save->fd_addr) return;
    kmemset(&scr, 0, sizeof scr);
    pxy[0] = 0; pxy[1] = 0; pxy[2] = r->g_w - 1; pxy[3] = r->g_h - 1;
    pxy[4] = r->g_x; pxy[5] = r->g_y; pxy[6] = r->g_x + r->g_w - 1; pxy[7] = r->g_y + r->g_h - 1;
    xv_mouse_off(vh);
    xv_cpyfm(vh, 3, pxy, save, &scr);
    xv_mouse_on(vh);
    kfree(save->fd_addr);
    save->fd_addr = NULL;
}

/* -------------------------------------------------------- interaction */
void graf_drag(WORD ws, WORD vh, WORD w, WORD h, WORD sx, WORD sy,
               const GRECT *bound, WORD *x, WORD *y)
{
    WORD mx, my, mb, ks, ox, oy;
    GRECT cur;
    get_mouse(ws, &mx, &my, &mb, &ks);
    ox = mx - sx; oy = my - sy;
    cur.g_x = sx; cur.g_y = sy; cur.g_w = w; cur.g_h = h;
    xv_mouse_off(vh); xv_xorbox(vh, &cur); xv_mouse_on(vh);
    for (;;) {
        WORD nx, ny;
        get_mouse(ws, &mx, &my, &mb, &ks);
        if (!(mb & 1)) break;
        nx = mx - ox; ny = my - oy;
        if (bound) {
            if (nx < bound->g_x) nx = bound->g_x;
            if (ny < bound->g_y) ny = bound->g_y;
            if (nx + w > bound->g_x + bound->g_w) nx = bound->g_x + bound->g_w - w;
            if (ny + h > bound->g_y + bound->g_h) ny = bound->g_y + bound->g_h - h;
        }
        if (nx != cur.g_x || ny != cur.g_y) {
            xv_mouse_off(vh);
            xv_xorbox(vh, &cur);
            cur.g_x = nx; cur.g_y = ny;
            xv_xorbox(vh, &cur);
            xv_mouse_on(vh);
        }
        aes_sleep(20);
    }
    xv_mouse_off(vh); xv_xorbox(vh, &cur); xv_mouse_on(vh);
    *x = cur.g_x; *y = cur.g_y;
}

/*
 * Rubber band from (x, y) to the mouse.  graf_rubber_win() is the sizer
 * version: the mouse grabs the sizer somewhere inside it, not at the
 * window's outer corner, so the distance from the mouse to the corner
 * (ox, oy) is kept while dragging, and the corner may go right up to
 * maxr / maxb (the screen's last column and row).  Without that, the
 * window stopped short of the screen edge by the distance between the
 * grab point and the corner - most visible with the Amiga 1.3 theme.
 */
static void rubber(WORD ws, WORD vh, WORD x, WORD y, WORD minw, WORD minh,
                   WORD ox, WORD oy, WORD maxr, WORD maxb, WORD *w, WORD *h)
{
    WORD mx, my, mb, ks;
    GRECT cur;
    get_mouse(ws, &mx, &my, &mb, &ks);
    cur.g_x = x; cur.g_y = y;
    cur.g_w = kmax(minw, kmin(mx + ox, maxr) - x + 1); cur.g_h = kmax(minh, kmin(my + oy, maxb) - y + 1);
    xv_mouse_off(vh); xv_xorbox(vh, &cur); xv_mouse_on(vh);
    for (;;) {
        WORD nw, nh;
        get_mouse(ws, &mx, &my, &mb, &ks);
        if (!(mb & 1)) break;
        nw = kmax(minw, kmin(mx + ox, maxr) - x + 1); nh = kmax(minh, kmin(my + oy, maxb) - y + 1);
        if (nw != cur.g_w || nh != cur.g_h) {
            xv_mouse_off(vh);
            xv_xorbox(vh, &cur);
            cur.g_w = nw; cur.g_h = nh;
            xv_xorbox(vh, &cur);
            xv_mouse_on(vh);
        }
        aes_sleep(20);
    }
    xv_mouse_off(vh); xv_xorbox(vh, &cur); xv_mouse_on(vh);
    *w = cur.g_w; *h = cur.g_h;
}

/* graf_rubberbox for programs: the corner follows the mouse */
void graf_rubber(WORD ws, WORD vh, WORD x, WORD y, WORD minw, WORD minh, WORD *w, WORD *h)
{
    rubber(ws, vh, x, y, minw, minh, 0, 0, 32767, 32767, w, h);
}

/* the AES's own window sizer: keep the grab offset, allow the screen edge */
void graf_rubber_win(WORD ws, WORD vh, const GRECT *win, WORD minw, WORD minh,
                     WORD maxr, WORD maxb, WORD *w, WORD *h)
{
    WORD mx, my, mb, ks, ox, oy;
    get_mouse(ws, &mx, &my, &mb, &ks);
    ox = win->g_x + win->g_w - 1 - mx;
    oy = win->g_y + win->g_h - 1 - my;
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    rubber(ws, vh, win->g_x, win->g_y, minw, minh, ox, oy, maxr, maxb, w, h);
}

static WORD watchbox(WORD ws, WORD vh, OBJECT *tree, WORD obj, WORD instate, WORD outstate)
{
    WORD mx, my, mb, ks, in = -1;
    GRECT r;
    ob_offset(tree, obj, &r.g_x, &r.g_y);
    r.g_w = tree[obj].ob_width; r.g_h = tree[obj].ob_height;
    for (;;) {
        WORD now;
        get_mouse(ws, &mx, &my, &mb, &ks);
        now = rc_inside(mx, my, &r);
        if (now != in) {
            in = now;
            ob_change(tree, obj, NULL, in ? instate : outstate, 1, vh);
        }
        if (!(mb & 1)) break;
        aes_sleep(20);
    }
    return in;
}

static WORD slidebox(WORD ws, WORD vh, OBJECT *tree, WORD parent, WORD obj, WORD vert)
{
    WORD px, py, ox, oy, x, y;
    GRECT bound;
    ob_offset(tree, parent, &px, &py);
    ob_offset(tree, obj, &ox, &oy);
    bound.g_x = px; bound.g_y = py;
    bound.g_w = tree[parent].ob_width; bound.g_h = tree[parent].ob_height;
    if (vert) { bound.g_x = ox; bound.g_w = tree[obj].ob_width; }
    else      { bound.g_y = oy; bound.g_h = tree[obj].ob_height; }
    graf_drag(ws, vh, tree[obj].ob_width, tree[obj].ob_height, ox, oy, &bound, &x, &y);
    if (vert) {
        WORD range = tree[parent].ob_height - tree[obj].ob_height;
        return range > 0 ? (WORD)((long)(y - py) * 1000 / range) : 0;
    } else {
        WORD range = tree[parent].ob_width - tree[obj].ob_width;
        return range > 0 ? (WORD)((long)(x - px) * 1000 / range) : 0;
    }
}

/* ------------------------------------------------------------ form_do */
static WORD next_edit(OBJECT *tree, WORD from, WORD dir)
{
    WORD i, last = 0, first = -1, prev = -1;
    for (i = 0; ; i++) {
        if (tree[i].ob_flags & OF_EDITABLE) {
            if (first < 0) first = i;
            if (dir > 0 && i > from) return i;
            if (dir < 0 && i < from) prev = i;
            last = i;
        }
        if (tree[i].ob_flags & OF_LASTOB) break;
    }
    if (dir > 0) return first >= 0 ? first : 0;
    return prev >= 0 ? prev : last;
}

static WORD find_default(OBJECT *tree)
{
    WORD i;
    for (i = 0; ; i++) {
        if (tree[i].ob_flags & OF_DEFAULT) return i;
        if (tree[i].ob_flags & OF_LASTOB) break;
    }
    return NIL;
}

/* returns 0 when the form should exit, *next = object */
static WORD form_button_core(WORD ws, WORD vh, OBJECT *tree, WORD obj, WORD clicks, WORD *next)
{
    OBJECT *o = &tree[obj];
    WORD flags = o->ob_flags, state = o->ob_state;
    *next = (flags & OF_EDITABLE) ? obj : 0;
    if (state & OS_DISABLED) return 1;
    if (flags & OF_SELECTABLE) {
        if (flags & OF_RBUTTON) {
            WORD p = ob_parent(tree, obj), c;
            if (p != NIL)
                for (c = tree[p].ob_head; c != p && c != NIL; c = tree[c].ob_next)
                    if (c != obj && (tree[c].ob_flags & OF_RBUTTON) && (tree[c].ob_state & OS_SELECTED))
                        ob_change(tree, c, NULL, tree[c].ob_state & ~OS_SELECTED, 1, vh);
            ob_change(tree, obj, NULL, state | OS_SELECTED, 1, vh);
        } else if (flags & OF_TOUCHEXIT) {
            ob_change(tree, obj, NULL, state | OS_SELECTED, 1, vh);
        } else {
            WORD ns = state ^ OS_SELECTED;
            if (flags & OF_EXIT) {
                if (!watchbox(ws, vh, tree, obj, state | OS_SELECTED, state & ~OS_SELECTED)) return 1;
                ns = state | OS_SELECTED;
            } else {
                watchbox(ws, vh, tree, obj, ns, state);
                ns = tree[obj].ob_state;
            }
            tree[obj].ob_state = ns;
        }
    }
    if (flags & (OF_EXIT | OF_TOUCHEXIT)) {
        *next = obj | (clicks > 1 ? (WORD)0x8000 : 0);
        return 0;
    }
    return 1;
}

#ifdef XGEM_PC
/* an exit button under the mouse: 1 if it was let go inside */
int form_press(WORD ws, WORD vh, OBJECT *tree, WORD obj)
{
    WORD next;
    return !form_button_core(ws, vh, tree, obj, 1, &next);
}
#endif

static WORD form_keybd_core(WORD vh, OBJECT *tree, WORD obj, WORD kc, WORD *next, WORD *kout)
{
    WORD scan = (kc >> 8) & 0xFF;
    *next = obj; *kout = 0;
    if (scan == 0x1C || scan == 0x72) {                 /* return / enter */
        WORD d = find_default(tree);
        if (d != NIL) {
            ob_change(tree, d, NULL, tree[d].ob_state | OS_SELECTED, 1, vh);
            *next = d;
            return 0;
        }
        *kout = kc;
        return 1;
    }
    if (scan == 0x0F || scan == 0x50) { *next = next_edit(tree, obj, 1); return 1; }   /* tab, down */
    if (scan == 0x48) { *next = next_edit(tree, obj, -1); return 1; }                 /* up */
    *kout = kc;
    return 1;
}

/* form_do.  For applications the dialog lives in an AES dialog window:
 * only the calling program waits; everything else keeps running, other
 * programs may cover and uncover the dialog and the AES repaints it.
 * Only the server (which never shows dialogs) uses the old global lock. */
WORD do_form(OBJECT *tree, WORD start)
{
    APP *a = cur_app();
    WORD ws = app_ws(a), vh = ctx_vh(ws);
    WSP *s = &G.ws[ws];
    WORD edit, idx = 0, result = 0;
    WIN *dw = NULL;
    int global = (!a || a->is_server);

    if (global) {
        mtx_lock(&s->mctrl, -1);
        s->mctrl_apid = a ? a->apid : SERVER_APID;
    } else {
        dw = dlg_begin(a, tree, NULL);
        if (dw && win_top(ws) != dw->handle) win_set_top(dw);
    }
    edit = start > 0 ? start : next_edit(tree, 0, 1);
    if (edit > 0 && !(tree[edit].ob_flags & OF_EDITABLE)) edit = 0;
    if (edit > 0) ob_edit(tree, edit, 0, &idx, 1, vh);

    for (;;) {
        WORD o[7], ev, next, cont = 1;
        ev = aes_evnt(a, MU_KEYBD | MU_BUTTON, 2, 1, 1, 0, NULL, o);
        if (ev & MU_KEYBD) {
            WORD kout;
            cont = form_keybd_core(vh, tree, edit, o[5], &next, &kout);
            if (!cont) { result = next; break; }
            if (next != edit && next > 0) {
                if (edit > 0) ob_edit(tree, edit, 0, &idx, 3, vh);
                edit = next;
                ob_edit(tree, edit, 0, &idx, 1, vh);
            } else if (kout && edit > 0) {
                ob_edit(tree, edit, kout, &idx, 2, vh);
            }
        }
        if (ev & MU_BUTTON) {
            WORD obj = ob_find(tree, ROOT, MAX_DEPTH, o[1], o[2]);
            if (obj == NIL) { ste_sound(STE_SND_CLICK); continue; }
            cont = form_button_core(ws, vh, tree, obj, o[6], &next);
            if (!cont) { result = next; break; }
            if ((next & 0x7FFF) > 0 && (next & 0x7FFF) != edit && (tree[next & 0x7FFF].ob_flags & OF_EDITABLE)) {
                if (edit > 0) ob_edit(tree, edit, 0, &idx, 3, vh);
                edit = next & 0x7FFF;
                ob_edit(tree, edit, 0, &idx, 1, vh);
            }
        }
    }
    if (edit > 0) ob_edit(tree, edit, 0, &idx, 3, vh);
    if (global) {
        s->mctrl_apid = -1;
        mtx_unlock(&s->mctrl);
    }
    return result;
}

static void center(WORD ws, OBJECT *tree, GRECT *r)
{
    WSP *s = &G.ws[ws];
    SURFACE *sf = &g_surf[ws];
    WORD w = tree[ROOT].ob_width, h = tree[ROOT].ob_height;
    /* centre on the visible part of a panning workspace */
    tree[ROOT].ob_x = sf->vx + (sf->dw - w) / 2;
    tree[ROOT].ob_y = kmax(s->desk.g_y + 4, sf->vy + (sf->dh - h) / 2);
    r->g_x = tree[ROOT].ob_x - 3; r->g_y = tree[ROOT].ob_y - 3;
    r->g_w = w + 6; r->g_h = h + 6;
}

/* --------------------------------------------------------- form_alert */
#ifdef XGEM_PC
#include "alerticn.h"
/* The icon of an alert as a colour icon, where there are 16 colours and room:
 * kept with the alert's objects. */
typedef struct { CICONBLK cb; CICON c; char none[2]; } ALICON;
static LONG alert_icon(ALICON *a, WORD k)
{
    static const UWORD *const col[3] = { al_note_col, al_wait_col, al_stop_col };
    static const UWORD *const msk[3] = { al_note_mask, al_wait_mask, al_stop_mask };
    a->cb.monoblk.ib_pmask = (void *)msk[k - 1];
    a->cb.monoblk.ib_pdata = (void *)msk[k - 1];
    a->cb.monoblk.ib_ptext = a->none;
    a->cb.monoblk.ib_wicon = a->cb.monoblk.ib_hicon = 32;
    a->cb.monoblk.ib_ytext = 32;
    a->c.num_planes = 4;
    a->c.col_data = (void *)col[k - 1];
    a->c.col_mask = (void *)msk[k - 1];
    a->cb.mainlist = &a->c;
    return (LONG)&a->cb;
}
#endif

WORD do_alert(WORD def, const char *str)
{
    APP *a = cur_app();
    WORD ws = app_ws(a), vh = ctx_vh(ws);
    WSP *s = &G.ws[ws];
    WORD icon = 0, nl = 0, nb = 0, i, maxl = 0, bw = 0, cw = s->cellw, ch = s->cellh, r;
    char lines[5][41], btns[3][21], icons[4] = { 0, '!', '?', 'X' };
    const char *p = str;
    OBJECT *t;
    GRECT area;
    MFDB save;
    WORD n, y;
#ifdef XGEM_PC
    WORD tx;
    int cicon;
#else
#define tx ((icon ? 5 : 2) * cw)
#endif

    /* parse "[icon][line|line][btn|btn]" */
    if (*p == '[') { p++; icon = *p - '0'; while (*p && *p != ']') p++; if (*p) p++; }
    if (*p == '[') {
        p++;
        while (*p && *p != ']' && nl < 5) {
            WORD k = 0;
            while (*p && *p != '|' && *p != ']' && k < 40) lines[nl][k++] = *p++;
            lines[nl][k] = 0;
            if (k > maxl) maxl = k;
            nl++;
            if (*p == '|') p++;
        }
        while (*p && *p != ']') p++;
        if (*p) p++;
    }
    if (*p == '[') {
        p++;
        while (*p && *p != ']' && nb < 3) {
            WORD k = 0;
            while (*p && *p != '|' && *p != ']' && k < 20) btns[nb][k++] = *p++;
            btns[nb][k] = 0;
            if (k > bw) bw = k;
            nb++;
            if (*p == '|') p++;
        }
    }
    if (nb == 0) { kstrcpy(btns[0], "OK"); nb = 1; bw = 2; }
    if (icon < 0 || icon > 3) icon = 0;

    n = 1 + (icon ? 1 : 0) + nl + nb;
#ifdef XGEM_PC
    {
        VWK *v = vwk_get(vh);
        cicon = icon && v && v->s->planes >= 4 && ch >= 14;
    }
    t = kcalloc(n * sizeof(OBJECT) + 4 * 4 + sizeof(ALICON));
#else
    t = kcalloc(n * sizeof(OBJECT) + 4 * 4);
#endif
    if (!t) return def > 0 ? def : 1;

    bw = (bw + 2) * cw;
    {
        WORD tw = (icon ? 5 * cw : 2 * cw) + maxl * cw + 2 * cw;
        WORD btw = nb * bw + (nb + 1) * cw * 2;
        WORD W = kmax(tw, btw), H = (nl + 4) * ch + (icon ? 0 : 0);
        if (icon && H < 6 * ch) H = 6 * ch;
#ifdef XGEM_PC
        WORD bh = 0, gx = 0, ty = ch;
        tx = (icon ? 5 : 2) * cw;
        if (ch >= 14) {                 /* the text beside its icon (32 by 32), in the middle; the buttons below, too */
            WORD group = (icon ? 32 + 2 * cw : 0) + maxl * cw;
            bh = kmax(nl * ch, icon ? 32 : ch);
            W = kmax(group + 4 * cw, nb * bw + (nb - 1) * 2 * cw + 5 * cw);
            H = 12 + bh + 16 + ch + 2 + 14;
            gx = (W - group) / 2;
            tx = gx + (icon ? 32 + 2 * cw : 0);
            ty = 12 + (bh - nl * ch) / 2;
        }
#endif
        t[0].ob_next = NIL; t[0].ob_head = 1; t[0].ob_tail = n - 1;
        t[0].ob_type = G_BOX; t[0].ob_state = OS_OUTLINED;
        t[0].ob_spec = 0x00021100L; t[0].ob_width = W; t[0].ob_height = H;
#ifdef XGEM_PC
        if (ch >= 14) t[0].ob_spec = 0x00011100L;
#endif
        i = 1;
        if (icon) {
            t[i].ob_type = G_BOXCHAR;
            t[i].ob_spec = ((LONG)(UBYTE)icons[icon] << 24) | 0x00031100L;
            t[i].ob_x = cw; t[i].ob_y = ch; t[i].ob_width = 3 * cw; t[i].ob_height = 3 * ch;
#ifdef XGEM_PC
            if (cicon) {
                t[i].ob_type = G_CICON;
                t[i].ob_spec = alert_icon((ALICON *)(void *)((char *)t + n * sizeof(OBJECT) + 4 * 4), icon);
                t[i].ob_x = gx; t[i].ob_y = 12 + (bh - 32) / 2;
                t[i].ob_width = t[i].ob_height = 32;
            }
#endif
            t[i].ob_next = i + 1; t[i].ob_head = t[i].ob_tail = NIL;
            i++;
        }
        for (y = 0; y < nl; y++, i++) {
            char *cp = kalloc(41);
            if (cp) kstrcpy(cp, lines[y]);
            t[i].ob_type = G_STRING; t[i].ob_spec = (LONG)cp;
            t[i].ob_x = tx; t[i].ob_y = (y + 1) * ch;
#ifdef XGEM_PC
            t[i].ob_y = ty + y * ch;
#endif
            t[i].ob_width = maxl * cw; t[i].ob_height = ch;
            t[i].ob_next = i + 1; t[i].ob_head = t[i].ob_tail = NIL;
        }
        for (y = 0; y < nb; y++, i++) {
            char *cp = kalloc(21);
            WORD gap = (W - nb * bw) / (nb + 1);
            if (cp) kstrcpy(cp, btns[y]);
            t[i].ob_type = G_BUTTON; t[i].ob_spec = (LONG)cp;
            t[i].ob_flags = OF_SELECTABLE | OF_EXIT | (def == y + 1 ? OF_DEFAULT : 0);
            t[i].ob_x = gap + y * (bw + gap); t[i].ob_y = H - 2 * ch;
            t[i].ob_width = bw; t[i].ob_height = ch + ch / 2;
            t[i].ob_y -= ch / 4;
#ifdef XGEM_PC
            if (ch >= 14) {
                t[i].ob_x = (W - nb * bw - (nb - 1) * 2 * cw) / 2 + y * (bw + 2 * cw);
                t[i].ob_y = H - 14 - (ch + 2); t[i].ob_height = ch + 2;
            }
#endif
            t[i].ob_next = i + 1; t[i].ob_head = t[i].ob_tail = NIL;
        }
        t[n - 1].ob_next = 0;
        t[n - 1].ob_flags |= OF_LASTOB;
    }

    /* TOS 4 look on 16-colour workspaces */
    t[0].ob_flags |= OF_FL3DBAK;
    for (i = 1; i < n; i++)
        t[i].ob_flags |= ((t[i].ob_type & 0xFF) == G_BUTTON) ? OF_FL3DACT : OF_FL3DBAK;

    center(ws, t, &area);
    if (a && !a->is_server && dlg_begin(a, t, NULL)) {
        /* only this program waits; the AES repaints the alert if needed */
        ste_sound(STE_SND_ALERT);
        ob_draw(t, ROOT, MAX_DEPTH, NULL, vh);
        r = do_form(t, 0) & 0x7FFF;
        dlg_end(a);
    } else {
        mtx_lock(&s->scr, -1);
        ws_save_area(ws, vh, &area, &save);
        ste_sound(STE_SND_ALERT);
        ob_draw(t, ROOT, MAX_DEPTH, &area, vh);
        r = do_form(t, 0) & 0x7FFF;
        if (save.fd_addr) ws_restore_area(vh, &area, &save);
        else expose_area(ws, &area);
        mtx_unlock(&s->scr);
    }

    for (i = 1; i < n; i++)
        if ((t[i].ob_type & 0xFF) == G_STRING || (t[i].ob_type & 0xFF) == G_BUTTON) kfree((void *)t[i].ob_spec);
    kfree(t);
    return r - (n - nb) + 1;
}

static WORD do_form_error(WORD e)
{
    const char *m;
    switch (e) {
    case 2: case 18: m = "[1][This application can't find|the folder or file that|you just tried to access.][ OK ]"; break;
    case 3:  m = "[1][This application can't find|the folder or path you|specified.][ OK ]"; break;
    case 4:  m = "[1][Too many files are open.|Close something and|try again.][ OK ]"; break;
    case 5:  m = "[1][An item with this name|already exists, or the|item is read-only.][ OK ]"; break;
    case 8: case 10: case 11:
             m = "[1][There isn't enough memory|for this application.][ OK ]"; break;
    case 15: m = "[1][The drive you specified|does not exist.][ OK ]"; break;
    case 16: m = "[1][You can't delete the|folder you are in.][ OK ]"; break;
    default: m = "[1][TOS error.][ OK ]"; break;
    }
    return do_alert(1, m);
}

/* ------------------------------------------------------------ dispatch */
WORD form_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout)
{
    APP *a = cur_app();
    WORD ws = app_ws(a), vh = ctx_vh(ws);
    OBJECT *tree = ain[0];
    (void)aout;
    switch (op) {
    case 50: return tree ? do_form(tree, in[0]) : 0;
    case 51: {
        GRECT r;
        WSP *s = &G.ws[ws];
        r.g_x = in[5]; r.g_y = in[6]; r.g_w = in[7]; r.g_h = in[8];
        switch (in[0]) {
        case 0:                                           /* FMD_START */
            if (a && !a->is_server && r.g_w > 0 && r.g_h > 0) dlg_begin(a, NULL, &r);
            break;
        case 1: case 2: {                                 /* FMD_GROW / FMD_SHRINK */
            GRECT sm;
            sm.g_x = in[1]; sm.g_y = in[2]; sm.g_w = in[3]; sm.g_h = in[4];
            if (sm.g_w > 0 && mtx_lock(&s->scr, -1)) {
                if (in[0] == 1) anim_zoom(ws, vh, &sm, &r); else anim_zoom(ws, vh, &r, &sm);
                mtx_unlock(&s->scr);
            }
            break;
        }
        case 3: {                                         /* FMD_FINISH */
            GRECT d;
            int inside = 0;
            WIN *dw = a ? win_get(a->dlg) : NULL;
            if (dw) {
                d = dw->cur;
                inside = r.g_x >= d.g_x - 8 && r.g_y >= d.g_y - 8 &&
                         r.g_x + r.g_w <= d.g_x + d.g_w + 8 && r.g_y + r.g_h <= d.g_y + d.g_h + 8;
                dlg_end(a);
            }
            if (!inside) {
                r.g_x -= 4; r.g_y -= 4; r.g_w += 8; r.g_h += 8;
                mtx_lock(&s->scr, -1);
                expose_area(ws, &r);
                mtx_unlock(&s->scr);
            }
            break;
        }
        }
        return 1;
    }
    case 52: return do_alert(in[0], ain[0]);
    case 53: return do_form_error(in[0]);
    case 54: {
        GRECT r;
        if (!tree) return 0;
        center(ws, tree, &r);
        out[1] = r.g_x; out[2] = r.g_y; out[3] = r.g_w; out[4] = r.g_h;
        return 1;
    }
    case 55: {                                            /* form_keybd */
        WORD next, kout, c;
        if (!tree) return 0;
#ifdef XGEM_PC
        c = form_keybd_core(vh, tree, in[0], in[1], &next, &kout);       /* the key is second, as Atari's AES has it and
                                                               * the C libraries pass it; the Compendium has it last */
#else
        c = form_keybd_core(vh, tree, in[0], in[2], &next, &kout);
#endif
        out[1] = next; out[2] = kout;
        return c;
    }
    case 56: {                                            /* form_button */
        WORD next, c;
        if (!tree) return 0;
        c = form_button_core(ws, vh, tree, in[0], in[1], &next);
        out[1] = next;
        return c;
    }
    }
    return 0;
}

/* Grow/shrink/move outline animation (XGEM.CNF animate=on|off).  A short
 * trail of XOR outlines travels from one rectangle to the other. */
#define ZSTEPS 10
#define ZTRAIL 3
void anim_zoom(WORD ws, WORD vh, const GRECT *from, const GRECT *to)
{
    GRECT b[ZSTEPS];
    WORD i;
    (void)ws;
    if (!G.animate) return;
    for (i = 0; i < ZSTEPS; i++) {
        b[i].g_x = from->g_x + (WORD)((long)(to->g_x - from->g_x) * (i + 1) / ZSTEPS);
        b[i].g_y = from->g_y + (WORD)((long)(to->g_y - from->g_y) * (i + 1) / ZSTEPS);
        b[i].g_w = from->g_w + (WORD)((long)(to->g_w - from->g_w) * (i + 1) / ZSTEPS);
        b[i].g_h = from->g_h + (WORD)((long)(to->g_h - from->g_h) * (i + 1) / ZSTEPS);
        if (b[i].g_w < 2) b[i].g_w = 2;
        if (b[i].g_h < 2) b[i].g_h = 2;
    }
    xv_mouse_off(vh);
    for (i = 0; i < ZSTEPS; i++) {
        xv_xorbox(vh, &b[i]);
        if (i >= ZTRAIL) xv_xorbox(vh, &b[i - ZTRAIL]);
        aes_sleep(10);
    }
    for (i = ZSTEPS - ZTRAIL; i < ZSTEPS; i++) xv_xorbox(vh, &b[i]);
    xv_mouse_on(vh);
}

WORD graf_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout)
{
    APP *a = cur_app();
    WORD ws = app_ws(a), vh = ctx_vh(ws);
    WSP *s = &G.ws[ws];
    (void)aout;
    switch (op) {
    case 70: graf_rubber(ws, vh, in[0], in[1], in[2], in[3], &out[1], &out[2]); return 1;
    case 71: {
        GRECT b;
        b.g_x = in[4]; b.g_y = in[5]; b.g_w = in[6]; b.g_h = in[7];
        graf_drag(ws, vh, in[0], in[1], in[2], in[3], &b, &out[1], &out[2]);
        return 1;
    }
    case 72: case 73: case 74: {
        GRECT f, t;
        if (op == 72) {
            f.g_x = in[2]; f.g_y = in[3]; f.g_w = in[0]; f.g_h = in[1];
            t.g_x = in[4]; t.g_y = in[5]; t.g_w = in[0]; t.g_h = in[1];
        } else {
            GRECT sm, bg;
            sm.g_x = in[0]; sm.g_y = in[1]; sm.g_w = in[2]; sm.g_h = in[3];
            bg.g_x = in[4]; bg.g_y = in[5]; bg.g_w = in[6]; bg.g_h = in[7];
            f = op == 73 ? sm : bg; t = op == 73 ? bg : sm;
        }
        if (op != 72 && a) a->anim_t = g_hz200;   /* the app animates itself */
        if (mtx_lock(&s->scr, -1)) { anim_zoom(ws, vh, &f, &t); mtx_unlock(&s->scr); }
        return 1;
    }
    case 75: return ain[0] ? watchbox(ws, vh, ain[0], in[1], in[2], in[3]) : 0;
    case 76: return ain[0] ? slidebox(ws, vh, ain[0], in[0], in[1], in[2]) : 0;
    case 77:
        out[1] = s->cellw; out[2] = s->cellh; out[3] = s->gw; out[4] = s->gh;
        return s->phys;
    case 78: {
        WORD num = in[0];
        const MFORM *m = NULL;
        if (num == M_OFF) { xv_mouse_off(vh); if (a) a->mouse_hidden++; return 1; }
        if (num == M_ON) { xv_mouse_on(vh); if (a && a->mouse_hidden > 0) a->mouse_hidden--; return 1; }
        if (num == M_SAVE) { if (a) a->mf_saved = a->mf_cur; return 1; }
        if (num == M_LAST) { m = a ? &a->mf_last : NULL; }
        else if (num == M_RESTORE) { m = a ? &a->mf_saved : NULL; }
        else if (num == USER_DEF) m = ain[0];
        else if (num >= 0 && num < 8) m = &forms[num];
        if (!m || m->mf_nplanes == 0) m = &forms[0];
        if (a) { a->mf_last = a->mf_cur; a->mf_cur = *m; }
        xv_mform(vh, m);
        return 1;
    }
    case 79: get_mouse(ws, &out[1], &out[2], &out[3], &out[4]); return 1;
    }
    return 0;
}
