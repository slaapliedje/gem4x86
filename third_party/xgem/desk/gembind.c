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
 * gembind.c - AES/VDI trap bindings for XDESK (single-threaded caller).
 */
#include "gembind.h"

WORD ap_global[15];
static WORD control[5], intin[20], intout[10];
static void *addrin[4], *addrout[2];
static AESPB pb = { control, ap_global, intin, intout, addrin, addrout };

static WORD aes(WORD op, WORD nin, WORD nout, WORD nain, WORD naout)
{
    control[0] = op; control[1] = nin; control[2] = nout; control[3] = nain; control[4] = naout;
#ifdef __mc68000__
    __asm__ volatile ("move.l %0,%%d1\n\tmove.w #0xC8,%%d0\n\ttrap #2"
                      : : "g"(&pb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
#else
    extern long trap2(long d0, void *d1);       /* MiNTLib for gem4x86 */
    trap2(0xC8, &pb);
#endif
    return intout[0];
}

WORD appl_init(void) { return aes(10, 0, 1, 0, 0); }
WORD appl_exit(void) { return aes(19, 0, 1, 0, 0); }
#ifdef XGEM_PC
WORD appl_write(WORD id, WORD len, const WORD *m) { intin[0] = id; intin[1] = len; addrin[0] = (void *)m; return aes(12, 2, 1, 1, 0); }
#endif
WORD appl_find(const char *n) { addrin[0] = (void *)n; return aes(13, 0, 1, 1, 0); }
WORD appl_getinfo(WORD t, WORD *a, WORD *b, WORD *c, WORD *d)
{
    WORD r;
    intin[0] = t;
    r = aes(130, 1, 5, 0, 0);
    if (a) *a = intout[1];
    if (b) *b = intout[2];
    if (c) *c = intout[3];
    if (d) *d = intout[4];
    return r;
}

WORD evnt_multi(WORD flags, WORD bclk, WORD bmsk, WORD bst,
                WORD m1f, WORD m1x, WORD m1y, WORD m1w, WORD m1h,
                WORD m2f, WORD m2x, WORD m2y, WORD m2w, WORD m2h,
                WORD *msg, long ms, WORD *mx, WORD *my, WORD *mb,
                WORD *ks, WORD *kr, WORD *br)
{
    WORD r;
    intin[0] = flags; intin[1] = bclk; intin[2] = bmsk; intin[3] = bst;
    intin[4] = m1f; intin[5] = m1x; intin[6] = m1y; intin[7] = m1w; intin[8] = m1h;
    intin[9] = m2f; intin[10] = m2x; intin[11] = m2y; intin[12] = m2w; intin[13] = m2h;
    intin[14] = (WORD)ms; intin[15] = (WORD)(ms >> 16);
    addrin[0] = msg;
    r = aes(25, 16, 7, 1, 0);
    *mx = intout[1]; *my = intout[2]; *mb = intout[3]; *ks = intout[4]; *kr = intout[5]; *br = intout[6];
    return r;
}

WORD menu_bar(OBJECT *t, WORD s) { addrin[0] = t; intin[0] = s; return aes(30, 1, 1, 1, 0); }
WORD menu_icheck(OBJECT *t, WORD i, WORD on) { addrin[0] = t; intin[0] = i; intin[1] = on; return aes(31, 2, 1, 1, 0); }
WORD menu_ienable(OBJECT *t, WORD i, WORD on) { addrin[0] = t; intin[0] = i; intin[1] = on; return aes(32, 2, 1, 1, 0); }
WORD menu_tnormal(OBJECT *t, WORD i, WORD n) { addrin[0] = t; intin[0] = i; intin[1] = n; return aes(33, 2, 1, 1, 0); }
WORD menu_register(WORD ap, const char *n) { intin[0] = ap; addrin[0] = (void *)n; return aes(35, 1, 1, 1, 0); }

WORD objc_draw(OBJECT *t, WORD s, WORD d, WORD x, WORD y, WORD w, WORD h)
{
    addrin[0] = t; intin[0] = s; intin[1] = d; intin[2] = x; intin[3] = y; intin[4] = w; intin[5] = h;
    return aes(42, 6, 1, 1, 0);
}
WORD objc_find(OBJECT *t, WORD s, WORD d, WORD x, WORD y)
{
    addrin[0] = t; intin[0] = s; intin[1] = d; intin[2] = x; intin[3] = y;
    return aes(43, 4, 1, 1, 0);
}
WORD objc_offset(OBJECT *t, WORD o, WORD *x, WORD *y)
{
    WORD r;
    addrin[0] = t; intin[0] = o;
    r = aes(44, 1, 3, 1, 0);
    *x = intout[1]; *y = intout[2];
    return r;
}
WORD objc_change(OBJECT *t, WORD o, WORD x, WORD y, WORD w, WORD h, WORD st, WORD rd)
{
    addrin[0] = t; intin[0] = o; intin[1] = 0; intin[2] = x; intin[3] = y; intin[4] = w; intin[5] = h;
    intin[6] = st; intin[7] = rd;
    return aes(47, 8, 1, 1, 0);
}
WORD form_do(OBJECT *t, WORD s) { addrin[0] = t; intin[0] = s; return aes(50, 1, 1, 1, 0); }
WORD form_dial(WORD m, WORD a, WORD b, WORD c, WORD d, WORD e, WORD f, WORD g, WORD h)
{
    intin[0] = m; intin[1] = a; intin[2] = b; intin[3] = c; intin[4] = d;
    intin[5] = e; intin[6] = f; intin[7] = g; intin[8] = h;
    return aes(51, 9, 1, 0, 0);
}
WORD form_alert(WORD d, const char *s) { intin[0] = d; addrin[0] = (void *)s; return aes(52, 1, 1, 1, 0); }
WORD form_center(OBJECT *t, WORD *x, WORD *y, WORD *w, WORD *h)
{
    WORD r;
    addrin[0] = t;
    r = aes(54, 0, 5, 1, 0);
    *x = intout[1]; *y = intout[2]; *w = intout[3]; *h = intout[4];
    return r;
}
WORD graf_handle(WORD *cw, WORD *ch, WORD *bw, WORD *bh)
{
    WORD r = aes(77, 0, 5, 0, 0);
    *cw = intout[1]; *ch = intout[2]; *bw = intout[3]; *bh = intout[4];
    return r;
}
WORD graf_mouse(WORD n, const MFORM *f) { intin[0] = n; addrin[0] = (void *)f; return aes(78, 1, 1, 1, 0); }
WORD graf_mkstate(WORD *x, WORD *y, WORD *b, WORD *k)
{
    WORD r = aes(79, 0, 5, 0, 0);
    *x = intout[1]; *y = intout[2]; *b = intout[3]; *k = intout[4];
    return r;
}
WORD graf_rubberbox(WORD x, WORD y, WORD mw, WORD mh, WORD *w, WORD *h)
{
    WORD r;
    intin[0] = x; intin[1] = y; intin[2] = mw; intin[3] = mh;
    r = aes(70, 4, 3, 0, 0);
    *w = intout[1]; *h = intout[2];
    return r;
}
WORD graf_dragbox(WORD w, WORD h, WORD sx, WORD sy, WORD bx, WORD by, WORD bw, WORD bh, WORD *x, WORD *y)
{
    WORD r;
    intin[0] = w; intin[1] = h; intin[2] = sx; intin[3] = sy;
    intin[4] = bx; intin[5] = by; intin[6] = bw; intin[7] = bh;
    r = aes(71, 8, 3, 0, 0);
    *x = intout[1]; *y = intout[2];
    return r;
}

WORD wind_create(WORD k, WORD x, WORD y, WORD w, WORD h)
{ intin[0] = k; intin[1] = x; intin[2] = y; intin[3] = w; intin[4] = h; return aes(100, 5, 1, 0, 0); }
WORD wind_open(WORD hd, WORD x, WORD y, WORD w, WORD h)
{ intin[0] = hd; intin[1] = x; intin[2] = y; intin[3] = w; intin[4] = h; return aes(101, 5, 1, 0, 0); }
WORD wind_close(WORD h) { intin[0] = h; return aes(102, 1, 1, 0, 0); }
WORD wind_delete(WORD h) { intin[0] = h; return aes(103, 1, 1, 0, 0); }
WORD wind_get(WORD h, WORD f, WORD *a, WORD *b, WORD *c, WORD *d)
{
    WORD r;
    intin[0] = h; intin[1] = f;
    r = aes(104, 2, 5, 0, 0);
    if (a) *a = intout[1];
    if (b) *b = intout[2];
    if (c) *c = intout[3];
    if (d) *d = intout[4];
    return r;
}
WORD wind_set(WORD h, WORD f, WORD a, WORD b, WORD c, WORD d)
{ intin[0] = h; intin[1] = f; intin[2] = a; intin[3] = b; intin[4] = c; intin[5] = d; return aes(105, 6, 1, 0, 0); }
WORD wind_find(WORD x, WORD y) { intin[0] = x; intin[1] = y; return aes(106, 2, 1, 0, 0); }
WORD wind_update(WORD m) { intin[0] = m; return aes(107, 1, 1, 0, 0); }
WORD wind_calc(WORD t, WORD k, WORD x, WORD y, WORD w, WORD h, WORD *ox, WORD *oy, WORD *ow, WORD *oh)
{
    WORD r;
    intin[0] = t; intin[1] = k; intin[2] = x; intin[3] = y; intin[4] = w; intin[5] = h;
    r = aes(108, 6, 5, 0, 0);
    *ox = intout[1]; *oy = intout[2]; *ow = intout[3]; *oh = intout[4];
    return r;
}
WORD shel_write(WORD d, WORD g, WORD c, const char *cmd, const char *tail)
{
    intin[0] = d; intin[1] = g; intin[2] = c; addrin[0] = (void *)cmd; addrin[1] = (void *)tail;
    return aes(121, 3, 1, 2, 0);
}
WORD fsel_exinput(char *p, char *f, WORD *b, const char *t)
{
    WORD r;
    addrin[0] = p; addrin[1] = f; addrin[2] = (void *)t;
    r = aes(91, 0, 2, 3, 0);
    *b = intout[1];
    return r;
}

/* ------------------------------------------------------------- XGEM */
WORD xg_wsinfo(WORD ws, XG_WSDATA *d) { intin[0] = ws; addrin[0] = d; return aes(XG_WSINFO, 1, 1, 1, 0); }
WORD xg_wscreate(WORD rez, WORD w, WORD h, WORD sh)
{ intin[0] = rez; intin[1] = w; intin[2] = h; intin[3] = sh; return aes(XG_WSCREATE, 4, 1, 0, 0); }
WORD xg_modes(WORD i, WORD *w, WORD *h, WORD *planes, char *name)
{
    WORD r;
    intin[0] = i; addrin[0] = name;
    r = aes(XG_MODES, 1, 4, 1, 0);
    if (w) *w = intout[1];
    if (h) *h = intout[2];
    if (planes) *planes = intout[3];
    return r;
}
WORD xg_wsdelete(WORD ws) { intin[0] = ws; return aes(XG_WSDELETE, 1, 1, 0, 0); }
WORD xg_wsswitch(WORD ws) { intin[0] = ws; return aes(XG_WSSWITCH, 1, 1, 0, 0); }
WORD xg_blitter(WORD m, WORD *present)
{
    WORD r;
    intin[0] = m;
    r = aes(XG_BLITTER, 1, 2, 0, 0);
    if (present) *present = intout[1];
    return r;
}
WORD xg_launch(WORD ws, WORD isgem, const char *path, const char *tail)
{
    intin[0] = ws; intin[1] = isgem; addrin[0] = (void *)path; addrin[1] = (void *)tail;
    return aes(XG_LAUNCH, 2, 1, 2, 0);
}
WORD xg_wallpaper(WORD ws, const char *path)
{ intin[0] = ws; addrin[0] = (void *)path; return aes(XG_WALLPAPER, 1, 1, 1, 0); }
WORD xg_wsofapp(WORD apid) { intin[0] = apid; return aes(XG_WSOFAPP, 1, 1, 0, 0); }
WORD xg_wslist(WORD *mask) { WORD r = aes(XG_WSLIST, 0, 2, 0, 0); *mask = intout[1]; return r; }
WORD xg_prefs(WORD key, WORD value) { intin[0] = key; intin[1] = value; return aes(XG_PREFS, 2, 1, 0, 0); }
#ifdef XGEM_PC
WORD xg_status(const char *text) { addrin[0] = (void *)text; return aes(XG_STATUS, 0, 1, 1, 0); }
#endif
WORD xg_cnfpath(char *buf128) { addrin[0] = buf128; return aes(XG_CNFPATH, 0, 1, 1, 0); }
WORD xg_setpal(WORD ws, WORD pen, WORD r, WORD g, WORD b)
{ intin[0] = ws; intin[1] = pen; intin[2] = r; intin[3] = g; intin[4] = b; return aes(XG_SETPAL, 5, 1, 0, 0); }

/* ---------------------------------------------------------------- VDI */
static WORD contrl[12], vin[140], vpts[256], vout[50], vpout[16];
static VDIPB vpb = { contrl, vin, vpts, vout, vpout };

static void vdi(WORD op, WORD npts, WORD nin, WORD h)
{
    contrl[0] = op; contrl[1] = npts; contrl[3] = nin; contrl[6] = h;
#ifdef __mc68000__
    __asm__ volatile ("move.l %0,%%d1\n\tmove.w #0x73,%%d0\n\ttrap #2"
                      : : "g"(&vpb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
#else
    extern long trap2(long d0, void *d1);
    trap2(0x73, &vpb);
#endif
}

WORD v_opnvwk(WORD phys)
{
    WORD i;
    for (i = 0; i < 10; i++) vin[i] = 1;
    vin[10] = 2;
    vdi(100, 0, 11, phys);
    return contrl[6];
}
void v_clsvwk(WORD h) { vdi(101, 0, 0, h); }
void vs_clip(WORD h, WORD on, const WORD *p)
{
    vin[0] = on;
    if (p) { vpts[0] = p[0]; vpts[1] = p[1]; vpts[2] = p[2]; vpts[3] = p[3]; }
    vdi(129, 2, 1, h);
}
void vswr_mode(WORD h, WORD m) { vin[0] = m; vdi(32, 0, 1, h); }
void vsf_color(WORD h, WORD c) { vin[0] = c; vdi(25, 0, 1, h); }
void vsf_interior(WORD h, WORD i) { vin[0] = i; vdi(23, 0, 1, h); }
void vsf_style(WORD h, WORD s) { vin[0] = s; vdi(24, 0, 1, h); }
void vr_recfl(WORD h, const WORD *p) { vpts[0] = p[0]; vpts[1] = p[1]; vpts[2] = p[2]; vpts[3] = p[3]; vdi(114, 2, 0, h); }
void vsl_color(WORD h, WORD c) { vin[0] = c; vdi(17, 0, 1, h); }
void v_pline(WORD h, WORD n, const WORD *p)
{
    WORD i;
    if (n > 128) n = 128;
    for (i = 0; i < 2 * n; i++) vpts[i] = p[i];
    vdi(6, n, 0, h);
}
void v_fillarea(WORD h, WORD n, const WORD *p)
{
    WORD i;
    if (n > 128) n = 128;
    for (i = 0; i < 2 * n; i++) vpts[i] = p[i];
    vdi(9, n, 0, h);
}
void vsl_width(WORD h, WORD w) { vpts[0] = w; vpts[1] = 0; vdi(16, 1, 0, h); }
void vsf_perimeter(WORD h, WORD on) { vin[0] = on; vdi(104, 0, 1, h); }
void vst_color(WORD h, WORD c) { vin[0] = c; vdi(22, 0, 1, h); }
void vst_height(WORD h, WORD ht) { vpts[0] = 0; vpts[1] = ht; vdi(12, 1, 0, h); }
void vst_alignment(WORD h, WORD a, WORD b) { vin[0] = a; vin[1] = b; vdi(39, 0, 2, h); }
void v_gtext(WORD h, WORD x, WORD y, const char *s)
{
    WORD n = 0;
    while (s[n] && n < 128) { vin[n] = (UBYTE)s[n]; n++; }
    vpts[0] = x; vpts[1] = y;
    vdi(8, 1, n, h);
}
void vq_color(WORD h, WORD pen, WORD *rgb)
{
    vin[0] = pen; vin[1] = 0;
    vdi(26, 0, 2, h);
    rgb[0] = vout[1]; rgb[1] = vout[2]; rgb[2] = vout[3];
}
WORD vq_planes(WORD h)
{
    vin[0] = 1;
    vdi(102, 0, 1, h);
    return vout[4];
}
