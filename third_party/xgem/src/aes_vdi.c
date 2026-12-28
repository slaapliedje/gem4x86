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
 * aes_vdi.c - the AES's own VDI bindings.
 *
 * The AES runs in user mode, so it reaches the VDI through trap #2 like
 * any application; the VDI then runs in supervisor mode where it may use
 * the BLiTTER.  Each AES context draws through a VDI handle of its own
 * (app->vh, or ws->svh for the server), so attribute changes made by one
 * process can never leak into another's drawing.
 */
#include "aes.h"

void xv_trap(WORD *contrl, WORD *intin, WORD *ptsin, WORD *intout, WORD *ptsout)
{
    VDIPB pb;
    pb.contrl = contrl; pb.intin = intin; pb.ptsin = ptsin;
    pb.intout = intout; pb.ptsout = ptsout;
#ifdef __mc68000__
    __asm__ volatile (
        "move.l %0,%%d1\n\t"
        "move.w #0x73,%%d0\n\t"
        "trap #2"
        : : "g"(&pb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
#elif defined(XGEM_PC)
    { extern long trap2(long d0, void *d1); trap2(0x73, &pb); }     /* supervisor mode, as above */
#else
    vdi_dispatch(&pb);
#endif
}

static void vcall(WORD h, WORD op, WORD nin, WORD npts, WORD sub,
                  WORD *intin, WORD *ptsin, WORD *intout, WORD *ptsout)
{
    WORD contrl[12];
    WORD dummy[16];
    contrl[0] = op; contrl[1] = npts; contrl[3] = nin; contrl[5] = sub; contrl[6] = h;
    xv_trap(contrl, intin ? intin : dummy, ptsin ? ptsin : dummy,
            intout ? intout : dummy, ptsout ? ptsout : dummy);
}

static void v1(WORD h, WORD op, WORD a)
{
    WORD in[2]; in[0] = a; in[1] = 0;
    vcall(h, op, 1, 0, 0, in, NULL, NULL, NULL);
}

/* Per-handle pen remap (themes: Amiga menus are drawn in other colours
 * than the rest of the screen).  Each process has its own handle, so a
 * map set by one never affects another's drawing.  map[0..15] normal,
 * map[16..31] for selected objects.                                    */
#define NPMAP 6
static struct { WORD vh, sel; const WORD *map; } pmap[NPMAP];

void xv_penmap(WORD vh, const WORD *map)
{
    WORD i, freei = -1;
    for (i = 0; i < NPMAP; i++) {
        if (pmap[i].vh == vh && pmap[i].map) { pmap[i].map = map; pmap[i].sel = 0; if (!map) pmap[i].vh = 0; return; }
        if (!pmap[i].map && freei < 0) freei = i;
    }
    if (map && freei >= 0) { pmap[freei].vh = vh; pmap[freei].map = map; pmap[freei].sel = 0; }
}

int xv_penmap_on(WORD vh)
{
    WORD i;
    for (i = 0; i < NPMAP; i++) if (pmap[i].map && pmap[i].vh == vh) return 1;
    return 0;
}

void xv_penmap_sel(WORD vh, int sel)
{
    WORD i;
    /* 0 normal, 1 selected, 2 menu-bar titles */
    for (i = 0; i < NPMAP; i++) if (pmap[i].map && pmap[i].vh == vh) pmap[i].sel = sel == 2 ? 32 : sel ? 16 : 0;
}

static WORD pcol(WORD vh, WORD c)
{
    WORD i;
    for (i = 0; i < NPMAP; i++)
        if (pmap[i].map && pmap[i].vh == vh) return pmap[i].map[pmap[i].sel + (c & 15)];
    return c;
}

void xv_clip(WORD h, const GRECT *r)
{
    WORD in[1], p[4];
    in[0] = r != NULL;
    if (r) { p[0] = r->g_x; p[1] = r->g_y; p[2] = r->g_x + r->g_w - 1; p[3] = r->g_y + r->g_h - 1; }
    else p[0] = p[1] = p[2] = p[3] = 0;
    vcall(h, 129, 1, 2, 0, in, p, NULL, NULL);
}

void xv_fill(WORD h, const GRECT *r, WORD color, WORD interior, WORD style, WORD mode)
{
    WORD p[4];
    if (r->g_w <= 0 || r->g_h <= 0) return;
    v1(h, 32, mode);
    v1(h, 25, pcol(h, color));
    v1(h, 23, interior);
    if (interior >= 2) v1(h, 24, style);
    p[0] = r->g_x; p[1] = r->g_y; p[2] = r->g_x + r->g_w - 1; p[3] = r->g_y + r->g_h - 1;
    vcall(h, 114, 0, 2, 0, NULL, p, NULL, NULL);
}

void xv_line(WORD h, WORD x1, WORD y1, WORD x2, WORD y2, WORD color, WORD mode)
{
    WORD p[4];
    v1(h, 32, mode);
    v1(h, 17, pcol(h, color));
    v1(h, 15, 1);
    p[0] = x1; p[1] = y1; p[2] = x2; p[3] = y2;
    vcall(h, 6, 0, 2, 0, NULL, p, NULL, NULL);
}

/* rectangle outline; thick > 0 grows inwards, < 0 outwards */
void xv_frame(WORD h, const GRECT *r, WORD color, WORD thick)
{
    WORD i, n = thick < 0 ? -thick : thick;
    for (i = 0; i < n; i++) {
        WORD d = thick > 0 ? i : -(i + 1);
        WORD x1 = r->g_x + d, y1 = r->g_y + d;
        WORD x2 = r->g_x + r->g_w - 1 - d, y2 = r->g_y + r->g_h - 1 - d;
        WORD p[10];
        v1(h, 32, MD_REPLACE);
        v1(h, 17, pcol(h, color));
        v1(h, 15, 1);
        p[0] = x1; p[1] = y1; p[2] = x2; p[3] = y1; p[4] = x2; p[5] = y2;
        p[6] = x1; p[7] = y2; p[8] = x1; p[9] = y1;
        vcall(h, 6, 0, 5, 0, NULL, p, NULL, NULL);
    }
}

/* horizontal line in a 16-bit pattern (Workbench 1.3 ghosted rules) */
void xv_hline_pat(WORD h, WORD x1, WORD x2, WORD y, WORD color, UWORD pat)
{
    WORD p[4], in[1];
    v1(h, 32, MD_TRANS);
    v1(h, 17, pcol(h, color));
    v1(h, 15, 7);
    in[0] = (WORD)pat;
    vcall(h, 113, 1, 0, 0, in, NULL, NULL, NULL);
    p[0] = x1; p[1] = y; p[2] = x2; p[3] = y;
    vcall(h, 6, 0, 2, 0, NULL, p, NULL, NULL);
    v1(h, 15, 1);
}

/* dotted XOR outline for rubber/drag boxes */
void xv_xorbox(WORD h, const GRECT *r)
{
    WORD p[10], in[1];
    v1(h, 32, MD_XOR);
    v1(h, 15, 7);
    in[0] = (WORD)0x5555;
    vcall(h, 113, 1, 0, 0, in, NULL, NULL, NULL);
    p[0] = r->g_x; p[1] = r->g_y; p[2] = r->g_x + r->g_w - 1; p[3] = r->g_y;
    p[4] = p[2]; p[5] = r->g_y + r->g_h - 1; p[6] = r->g_x; p[7] = p[5];
    p[8] = r->g_x; p[9] = r->g_y + 1;
    vcall(h, 6, 0, 5, 0, NULL, p, NULL, NULL);
    v1(h, 15, 1);
}

void xv_font(WORD h, WORD small)
{
    WORD p[2], out[4], po[4];
    VWK *v = vwk_get(h);
    p[0] = 0;
    p[1] = small ? 4 : (v && surf_hires(v->s) ? 13 : 6);
    vcall(h, 12, 0, 1, 0, NULL, p, out, po);
}

void xv_textn(WORD h, WORD x, WORD y, const char *s, WORD n, WORD color, WORD mode, WORD effects)
{
    WORD in[130], p[2], i, al[2];
    if (n > 128) n = 128;
    for (i = 0; i < n && s[i]; i++) in[i] = (UBYTE)s[i];
    if (i == 0) return;
    v1(h, 32, mode);
    v1(h, 22, pcol(h, color));
    v1(h, 106, effects);
    al[0] = 0; al[1] = 5;
    vcall(h, 39, 2, 0, 0, al, NULL, NULL, NULL);
    p[0] = x; p[1] = y;
    vcall(h, 8, i, 1, 0, in, p, NULL, NULL);
}

void xv_text(WORD h, WORD x, WORD y, const char *s, WORD color, WORD mode, WORD effects)
{
    xv_textn(h, x, y, s, (WORD)kstrlen(s), color, mode, effects);
}

static void cpy_common(WORD h, WORD op, WORD nin, WORD *in, WORD *pxy, MFDB *s, MFDB *d)
{
    WORD contrl[12], dummy[8];
    contrl[0] = op; contrl[1] = 4; contrl[3] = nin; contrl[5] = 0; contrl[6] = h;
#if !defined(__mc68000__) && !defined(XGEM_PC)
    { extern void *g_hostp[4]; g_hostp[0] = s; g_hostp[1] = d; }
#endif
    PUT_PTR(s, contrl + 7);
    PUT_PTR(d, contrl + 9);
    xv_trap(contrl, in, pxy, dummy, dummy);
}

void xv_cpyfm(WORD h, WORD mode, WORD *pxy, MFDB *s, MFDB *d)
{
    WORD in[1]; in[0] = mode;
    cpy_common(h, 109, 1, in, pxy, s, d);
}

void xv_rtcpyfm(WORD h, WORD mode, WORD *pxy, MFDB *s, MFDB *d, WORD fg, WORD bg)
{
    WORD in[3]; in[0] = mode; in[1] = fg; in[2] = bg;
    cpy_common(h, 121, 3, in, pxy, s, d);
}

void xv_mouse_on(WORD h)  { WORD in[1]; in[0] = 1; vcall(h, 122, 1, 0, 0, in, NULL, NULL, NULL); }
/* v_show_c(h, 0): show unconditionally, resetting the hide count */
void xv_mouse_reset(WORD h) { WORD in[1]; in[0] = 0; vcall(h, 122, 1, 0, 0, in, NULL, NULL, NULL); }
void xv_mouse_off(WORD h) { vcall(h, 123, 0, 0, 0, NULL, NULL, NULL, NULL); }

void xv_mform(WORD h, const MFORM *m)
{
    vcall(h, 111, 37, 0, 0, (WORD *)m, NULL, NULL, NULL);
}
