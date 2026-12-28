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
 * vdi_prim.c - lines, polygons, GDPs and markers.
 *
 * Long horizontal spans (polygon/ellipse interiors, horizontal lines,
 * bars) all end up in rast_fill/rast_hline and therefore on the blitter.
 */
#include "vdi.h"

/* -------------------------------------------------- fill patterns (8x8) */
static const UBYTE pat8[24][8] = {
    {0x80,0x00,0x08,0x00,0x80,0x00,0x08,0x00}, {0x88,0x00,0x22,0x00,0x88,0x00,0x22,0x00},
    {0x88,0x22,0x88,0x22,0x88,0x22,0x88,0x22}, {0xAA,0x55,0xAA,0x55,0xAA,0x55,0xAA,0x55},
    {0xBB,0xEE,0xBB,0xEE,0xBB,0xEE,0xBB,0xEE}, {0xFF,0xDD,0xFF,0x77,0xFF,0xDD,0xFF,0x77},
    {0xFF,0xFF,0xFF,0xF7,0xFF,0xFF,0xFF,0x7F}, {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0x80,0x80,0x80,0xFF,0x08,0x08,0x08}, {0x81,0x42,0x24,0x18,0x0C,0x06,0x03,0x81},
    {0x18,0x24,0x42,0x81,0x81,0x42,0x24,0x18}, {0x00,0x3C,0x42,0x42,0x42,0x42,0x3C,0x00},
    {0x10,0x10,0x10,0xFF,0x10,0x10,0x10,0x10}, {0xF0,0xF0,0xF0,0xF0,0x0F,0x0F,0x0F,0x0F},
    {0xCC,0xCC,0x33,0x33,0xCC,0xCC,0x33,0x33}, {0x11,0x22,0x44,0x88,0x11,0x22,0x44,0x88},
    {0x88,0x44,0x22,0x11,0x88,0x44,0x22,0x11}, {0x00,0x66,0x66,0x00,0x00,0x66,0x66,0x00},
    {0xFE,0x82,0x82,0x82,0x82,0x82,0xFE,0x00}, {0x08,0x1C,0x3E,0x7F,0x3E,0x1C,0x08,0x00},
    {0x01,0x03,0x07,0x0F,0x1F,0x3F,0x7F,0xFF}, {0x00,0x00,0x00,0xFF,0x00,0x00,0x00,0xFF},
    {0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22}, {0x80,0x40,0x20,0x00,0x02,0x04,0x08,0x00}
};
static const UBYTE hatch8[12][8] = {
    {0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80}, {0x80,0x40,0x20,0x10,0x08,0x04,0x02,0x01},
    {0xFF,0x00,0x00,0x00,0xFF,0x00,0x00,0x00}, {0x88,0x88,0x88,0x88,0x88,0x88,0x88,0x88},
    {0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81}, {0xFF,0x88,0x88,0x88,0xFF,0x88,0x88,0x88},
    {0x11,0x22,0x44,0x88,0x11,0x22,0x44,0x88}, {0x88,0x44,0x22,0x11,0x88,0x44,0x22,0x11},
    {0xFF,0x00,0xFF,0x00,0xFF,0x00,0xFF,0x00}, {0xAA,0xAA,0xAA,0xAA,0xAA,0xAA,0xAA,0xAA},
    {0x83,0x07,0x0E,0x1C,0x38,0x70,0xE0,0xC1}, {0xC1,0xE0,0x70,0x38,0x1C,0x0E,0x07,0x83}
};
static const UWORD solidpat[16] = {
    0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,
    0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF
};

/* Expanded 16x16 patterns are built once at init (read-only afterwards). */
static UWORD pat16[24][16], hatch16[12][16];
static int pats_ready;

static void build_pats(void)
{
    int i, l;
    for (i = 0; i < 24; i++)
        for (l = 0; l < 16; l++) pat16[i][l] = (UWORD)(pat8[i][l & 7] * 0x0101);
    for (i = 0; i < 12; i++)
        for (l = 0; l < 16; l++) hatch16[i][l] = (UWORD)(hatch8[i][l & 7] * 0x0101);
    pats_ready = 1;
}

const UWORD *fill_pattern(VWK *v, WORD *planes, WORD *solid)
{
    if (!pats_ready) build_pats();
    *planes = 1; *solid = 0;
    switch (v->f_interior) {
    case FIS_HOLLOW: *solid = 1; return NULL;          /* caller uses colour 0 */
    case FIS_PATTERN:
        if (v->f_style >= 1 && v->f_style <= 24) return pat16[v->f_style - 1];
        break;
    case FIS_HATCH:
        if (v->f_style >= 1 && v->f_style <= 12) return hatch16[v->f_style - 1];
        break;
    case FIS_USER:
        *planes = v->f_udplanes;
        return v->f_udpat;
    }
    *solid = 1;
    return solidpat;
}

/* ------------------------------------------------------------ lines */
static const UWORD line_styles[7] = { 0xFFFF, 0xFFF0, 0xC0C0, 0xFF18, 0xFF00, 0xF191, 0xFFFF };

static int outcode(WORD x, WORD y, WORD x1, WORD y1, WORD x2, WORD y2)
{
    int c = 0;
    if (x < x1) c |= 1; else if (x > x2) c |= 2;
    if (y < y1) c |= 4; else if (y > y2) c |= 8;
    return c;
}

static int clip_line(WORD *ax, WORD *ay, WORD *bx, WORD *by,
                     WORD x1, WORD y1, WORD x2, WORD y2)
{
    long X0 = *ax, Y0 = *ay, X1 = *bx, Y1 = *by;
    int c0 = outcode(*ax, *ay, x1, y1, x2, y2), c1 = outcode(*bx, *by, x1, y1, x2, y2);
    int guard = 8;
    while (guard--) {
        int c; long x = 0, y = 0;
        if (!(c0 | c1)) { *ax = X0; *ay = Y0; *bx = X1; *by = Y1; return 1; }
        if (c0 & c1) return 0;
        c = c0 ? c0 : c1;
        if (c & 8)      { y = y2; x = X0 + (X1 - X0) * (y2 - Y0) / (Y1 - Y0); }
        else if (c & 4) { y = y1; x = X0 + (X1 - X0) * (y1 - Y0) / (Y1 - Y0); }
        else if (c & 2) { x = x2; y = Y0 + (Y1 - Y0) * (x2 - X0) / (X1 - X0); }
        else            { x = x1; y = Y0 + (Y1 - Y0) * (x1 - X0) / (X1 - X0); }
        if (c == c0) { X0 = x; Y0 = y; c0 = outcode((WORD)x, (WORD)y, x1, y1, x2, y2); }
        else         { X1 = x; Y1 = y; c1 = outcode((WORD)x, (WORD)y, x1, y1, x2, y2); }
    }
    return 0;
}

static void thin_line(VWK *v, BITMAP *b, WORD xa, WORD ya, WORD xb, WORD yb,
                      WORD pix, UWORD style)
{
    WORD cx1, cy1, cx2, cy2, dx, dy, sx, sy, err, n;
    vwk_clip(v, &cx1, &cy1, &cx2, &cy2);
    if (!clip_line(&xa, &ya, &xb, &yb, cx1, cy1, cx2, cy2)) return;

    if (ya == yb) {                       /* horizontal: span engine */
        WORD x0 = kmin(xa, xb);
        UWORD pat = (UWORD)((style << (x0 & 15)) | (style >> (16 - (x0 & 15))));
        if (style == 0xFFFF) pat = 0xFFFF;
        rast_hline(b, xa, xb, ya, pix, pat, v->wrmode);
        return;
    }
    dx = xb - xa; dy = yb - ya;
    sx = dx < 0 ? -1 : 1; sy = dy < 0 ? -1 : 1;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    if (dx >= dy) {
        err = dx / 2;
        for (n = 0; n <= dx; n++) {
            if (style & 0x8000) rast_pixel(b, xa, ya, pix, v->wrmode);
            else if (v->wrmode == MD_REPLACE) rast_pixel(b, xa, ya, 0, MD_REPLACE);
            style = (UWORD)((style << 1) | (style >> 15));
            xa += sx; err -= dy;
            if (err < 0) { ya += sy; err += dx; }
        }
    } else {
        err = dy / 2;
        for (n = 0; n <= dy; n++) {
            if (style & 0x8000) rast_pixel(b, xa, ya, pix, v->wrmode);
            else if (v->wrmode == MD_REPLACE) rast_pixel(b, xa, ya, 0, MD_REPLACE);
            style = (UWORD)((style << 1) | (style >> 15));
            ya += sy; err -= dx;
            if (err < 0) { xa += sx; err += dy; }
        }
    }
}

static WORD isqrt(long n)
{
    long x = n, y = (x + 1) / 2;
    if (n <= 0) return 0;
    while (y < x) { x = y; y = (x + n / x) / 2; }
    return (WORD)x;
}

/* polygon scan conversion with an explicit colour/pattern */
static void fill_poly_raw(VWK *v, WORD n, const WORD *pts, WORD pix,
                          const UWORD *pat, WORD patplanes, WORD mode)
{
    BITMAP b;
    WORD cx1, cy1, cx2, cy2, ymin = 32767, ymax = -32768, y, i;
    WORD xs[64];

    if (n < 3) return;
    bm_from_surface(&b, v->s);
    vwk_clip(v, &cx1, &cy1, &cx2, &cy2);
    for (i = 0; i < n; i++) {
        if (pts[2 * i + 1] < ymin) ymin = pts[2 * i + 1];
        if (pts[2 * i + 1] > ymax) ymax = pts[2 * i + 1];
    }
    if (ymin < cy1) ymin = cy1;
    if (ymax > cy2) ymax = cy2;

    for (y = ymin; y <= ymax; y++) {
        WORD nx = 0, j;
        for (i = 0; i < n && nx < 64; i++) {
            WORD x1 = pts[2 * i], y1 = pts[2 * i + 1];
            WORD x2 = pts[2 * ((i + 1) % n)], y2 = pts[2 * ((i + 1) % n) + 1];
            int in;
            if (y1 == y2) continue;
            if (y1 > y2) { WORD t = x1; x1 = x2; x2 = t; t = y1; y1 = y2; y2 = t; }
            in = (y == ymax) ? (y > y1 && y <= y2) : (y >= y1 && y < y2);
            if (in) xs[nx++] = (WORD)(x1 + (long)(y - y1) * (x2 - x1) / (y2 - y1));
        }
        for (i = 1; i < nx; i++) {               /* insertion sort */
            WORD t = xs[i];
            for (j = i - 1; j >= 0 && xs[j] > t; j--) xs[j + 1] = xs[j];
            xs[j + 1] = t;
        }
        for (i = 0; i + 1 < nx; i += 2) {
            WORD a = xs[i], c = xs[i + 1];
            if (a < cx1) a = cx1;
            if (c > cx2) c = cx2;
            if (a > c) continue;
            if (patplanes > 1)
                rast_fill(&b, a, y, c, y, pix, pat, patplanes, mode);
            else
                rast_hline(&b, a, c, y, pix, pat ? pat[y & 15] : 0xFFFF, mode);
        }
    }
}

static void thick_segment(VWK *v, WORD xa, WORD ya, WORD xb, WORD yb, WORD pix, WORD width)
{
    long dx = xb - xa, dy = yb - ya;
    WORD len = isqrt(dx * dx + dy * dy), q[8];
    WORD ox, oy;
    if (len == 0) len = 1;
    ox = (WORD)(-dy * width / (2 * len));
    oy = (WORD)(dx * width / (2 * len));
    q[0] = xa + ox; q[1] = ya + oy; q[2] = xb + ox; q[3] = yb + oy;
    q[4] = xb - ox; q[5] = yb - oy; q[6] = xa - ox; q[7] = ya - oy;
    fill_poly_raw(v, 4, q, pix, NULL, 1, v->wrmode == MD_REPLACE ? MD_REPLACE : v->wrmode);
}

void prim_polyline(VWK *v, WORD n, const WORD *pts, WORD color, UWORD style, WORD width)
{
    BITMAP b;
    WORD i, pix = pen_to_pixel(v->s, color);
    bm_from_surface(&b, v->s);
    for (i = 0; i + 1 < n; i++) {
        if (width > 1)
            thick_segment(v, pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], pix, width);
        else
            thin_line(v, &b, pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], pix, style);
    }
}

static UWORD vwk_line_style(VWK *v)
{
    if (v->l_type == 7) return v->l_udsty;
    if (v->l_type >= 1 && v->l_type <= 6) return line_styles[v->l_type - 1];
    return 0xFFFF;
}

void prim_fillpoly(VWK *v, WORD n, const WORD *pts, int outline)
{
    WORD planes, solid, pix;
    const UWORD *pat = fill_pattern(v, &planes, &solid);
    pix = pen_to_pixel(v->s, v->f_interior == FIS_HOLLOW ? 0 : v->f_color);
    if (v->f_interior == FIS_HOLLOW) pat = NULL;
    fill_poly_raw(v, n, pts, pix, pat, planes, v->wrmode);
    if (outline || v->f_perim) {
        WORD i;
        BITMAP b;
        bm_from_surface(&b, v->s);
        pix = pen_to_pixel(v->s, v->f_color);
        for (i = 0; i < n; i++) {
            WORD j = (i + 1) % n;
            thin_line(v, &b, pts[2 * i], pts[2 * i + 1], pts[2 * j], pts[2 * j + 1], pix, 0xFFFF);
        }
    }
}

void prim_rect(VWK *v, WORD x1, WORD y1, WORD x2, WORD y2, int outline)
{
    BITMAP b;
    WORD cx1, cy1, cx2, cy2, planes, solid, pix;
    const UWORD *pat;
    if (x1 > x2) { WORD t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { WORD t = y1; y1 = y2; y2 = t; }
    bm_from_surface(&b, v->s);
    vwk_clip(v, &cx1, &cy1, &cx2, &cy2);
    pat = fill_pattern(v, &planes, &solid);
    pix = pen_to_pixel(v->s, v->f_interior == FIS_HOLLOW ? 0 : v->f_color);
    {
        WORD a = kmax(x1, cx1), c = kmin(x2, cx2), d = kmax(y1, cy1), e = kmin(y2, cy2);
        if (a <= c && d <= e)
            rast_fill(&b, a, d, c, e, pix, pat, planes, v->wrmode);
    }
    if (outline) {
        WORD p[10];
        p[0] = x1; p[1] = y1; p[2] = x2; p[3] = y1; p[4] = x2; p[5] = y2;
        p[6] = x1; p[7] = y2; p[8] = x1; p[9] = y1;
        prim_polyline(v, 5, p, v->f_color, 0xFFFF, 1);
    }
}

/* ---------------------------------------------------- ellipses & arcs */
static const WORD sintab[91] = {
0, 572, 1144, 1715, 2286, 2856, 3425, 3993, 4560, 5126,
5690, 6252, 6813, 7371, 7927, 8481, 9032, 9580, 10126, 10668,
11207, 11743, 12275, 12803, 13328, 13848, 14364, 14876, 15383, 15886,
16383, 16876, 17364, 17846, 18323, 18794, 19260, 19720, 20173, 20621,
21062, 21497, 21925, 22347, 22762, 23170, 23571, 23964, 24351, 24730,
25101, 25465, 25821, 26169, 26509, 26841, 27165, 27481, 27788, 28087,
28377, 28659, 28932, 29196, 29451, 29697, 29934, 30162, 30381, 30591,
30791, 30982, 31163, 31335, 31498, 31650, 31794, 31927, 32051, 32165,
32269, 32364, 32448, 32523, 32587, 32642, 32687, 32722, 32747, 32762,
32767 };

static WORD isin(WORD tenths)          /* angle in 1/10 degree */
{
    WORD deg, frac, a, b, s = 1, v;
    tenths %= 3600;
    if (tenths < 0) tenths += 3600;
    if (tenths >= 1800) { tenths -= 1800; s = -1; }
    if (tenths > 900) tenths = 1800 - tenths;
    deg = tenths / 10; frac = tenths % 10;
    a = sintab[deg]; b = sintab[deg < 90 ? deg + 1 : 90];
    v = (WORD)(a + (long)(b - a) * frac / 10);
    return s * v;
}
static WORD icos(WORD tenths) { return isin(tenths + 900); }

/* Pixel aspect correction: medium res pixels are half as wide as tall. */
static WORD aspect_y(const SURFACE *s, WORD r)
{
    if (s->rez == XREZ_STMED || s->rez == XREZ_STDUO) return r / 2;
    return r;
}

#define MAXARC 130
static WORD build_arc(WORD *out, WORD cx, WORD cy, WORD xr, WORD yr,
                      WORD beg, WORD end, int pie)
{
    WORD steps, i, n = 0, span;
    if (end < beg) end += 3600;
    span = end - beg;
    steps = kmax(xr, yr) / 2;
    if (steps < 12) steps = 12;
    if (steps > MAXARC - 4) steps = MAXARC - 4;
    steps = (WORD)((long)steps * span / 3600);
    if (steps < 2) steps = 2;
    if (pie) { out[n++] = cx; out[n++] = cy; }
    for (i = 0; i <= steps; i++) {
        WORD a = beg + (WORD)((long)span * i / steps);
        out[n++] = cx + (WORD)(((long)xr * icos(a)) >> 15);
        out[n++] = cy - (WORD)(((long)yr * isin(a)) >> 15);
    }
    return n / 2;
}

static void rounded_box(VWK *v, WORD x1, WORD y1, WORD x2, WORD y2, int filled)
{
    WORD p[2 * 4 * 8 + 4], n = 0, q, i;
    WORD r = kmin(8, kmin((x2 - x1) / 2, (y2 - y1) / 2));
    WORD ry = aspect_y(v->s, r);
    WORD cxs[4], cys[4], a0[4] = { 900, 0, 2700, 1800 };
    if (x1 > x2) { WORD t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { WORD t = y1; y1 = y2; y2 = t; }
    cxs[0] = x2 - r; cys[0] = y1 + ry;     /* top-right    */
    cxs[1] = x2 - r; cys[1] = y2 - ry;     /* bottom-right */
    cxs[2] = x1 + r; cys[2] = y2 - ry;     /* bottom-left  */
    cxs[3] = x1 + r; cys[3] = y1 + ry;     /* top-left     */
    for (q = 0; q < 4; q++)
        for (i = 0; i <= 6; i++) {
            WORD a = a0[q] - i * 150;
            p[n++] = cxs[q] + (WORD)(((long)r * icos(a)) >> 15);
            p[n++] = cys[q] - (WORD)(((long)ry * isin(a)) >> 15);
        }
    if (filled) prim_fillpoly(v, n / 2, p, 0);
    else {
        p[n++] = p[0]; p[n++] = p[1];
        prim_polyline(v, n / 2, p, v->l_color, vwk_line_style(v), v->l_width);
    }
}

void prim_gdp(VWK *v, WORD sub, WORD *intin, WORD *ptsin, WORD nptsin, WORD nintin)
{
    WORD pts[2 * (MAXARC + 2)], n;
    (void)nptsin;
    switch (sub) {
    case 1:  /* v_bar */
        prim_rect(v, ptsin[0], ptsin[1], ptsin[2], ptsin[3], v->f_perim);
        break;
    case 2:  /* v_arc */
        n = build_arc(pts, ptsin[0], ptsin[1], ptsin[6], aspect_y(v->s, ptsin[6]), intin[0], intin[1], 0);
        prim_polyline(v, n, pts, v->l_color, vwk_line_style(v), v->l_width);
        break;
    case 3:  /* v_pieslice */
        n = build_arc(pts, ptsin[0], ptsin[1], ptsin[6], aspect_y(v->s, ptsin[6]), intin[0], intin[1], 1);
        prim_fillpoly(v, n, pts, 0);
        break;
    case 4:  /* v_circle */
        n = build_arc(pts, ptsin[0], ptsin[1], ptsin[4], aspect_y(v->s, ptsin[4]), 0, 3600, 0);
        prim_fillpoly(v, n, pts, 0);
        break;
    case 5:  /* v_ellipse */
        n = build_arc(pts, ptsin[0], ptsin[1], ptsin[2], ptsin[3], 0, 3600, 0);
        prim_fillpoly(v, n, pts, 0);
        break;
    case 6:  /* v_ellarc */
        n = build_arc(pts, ptsin[0], ptsin[1], ptsin[2], ptsin[3], intin[0], intin[1], 0);
        prim_polyline(v, n, pts, v->l_color, vwk_line_style(v), v->l_width);
        break;
    case 7:  /* v_ellpie */
        n = build_arc(pts, ptsin[0], ptsin[1], ptsin[2], ptsin[3], intin[0], intin[1], 1);
        prim_fillpoly(v, n, pts, 0);
        break;
    case 8:  /* v_rbox */
        rounded_box(v, ptsin[0], ptsin[1], ptsin[2], ptsin[3], 0);
        break;
    case 9:  /* v_rfbox */
        rounded_box(v, ptsin[0], ptsin[1], ptsin[2], ptsin[3], 1);
        break;
    case 10: /* v_justified */
        {
            /* contrl[3] = 2 + string length.  The string is NOT zero
               terminated (gemlib reuses one static intin array), so scanning
               for a 0 picked up the rest of an earlier, longer string. */
            WORD cnt = nintin - 2;
            if (cnt < 0) cnt = 0;
            if (cnt > 255) cnt = 255;
            text_draw(v, ptsin[0], ptsin[1], intin + 2, cnt, ptsin[2], intin[0], intin[1]);
        }
        break;
    }
}

void prim_polyline_attr(VWK *v, WORD n, const WORD *pts)
{
    prim_polyline(v, n, pts, v->l_color, vwk_line_style(v), v->l_width);
}

/* -------------------------------------------------------------- markers */
static const signed char mk_plus[]  = { 2, -4,0, 4,0,   2, 0,-4, 0,4, 0 };
static const signed char mk_star[]  = { 2, -4,0, 4,0,   2, 0,-4, 0,4,
                                        2, -3,-3, 3,3,  2, -3,3, 3,-3, 0 };
static const signed char mk_sq[]    = { 5, -4,-4, 4,-4, 4,4, -4,4, -4,-4, 0 };
static const signed char mk_x[]     = { 2, -4,-4, 4,4,  2, -4,4, 4,-4, 0 };
static const signed char mk_dia[]   = { 5, 0,-4, 4,0, 0,4, -4,0, 0,-4, 0 };

void prim_markers(VWK *v, WORD n, const WORD *pts)
{
    const signed char *shape;
    WORD i, scale = v->m_height > 0 ? v->m_height : 8;
    BITMAP b;
    bm_from_surface(&b, v->s);
    switch (v->m_type) {
    case 2: shape = mk_plus; break;
    case 3: shape = mk_star; break;
    case 4: shape = mk_sq; break;
    case 5: shape = mk_x; break;
    case 6: shape = mk_dia; break;
    default: shape = NULL; break;
    }
    for (i = 0; i < n; i++) {
        WORD x = pts[2 * i], y = pts[2 * i + 1];
        const signed char *p = shape;
        if (!p) {
            WORD cx1, cy1, cx2, cy2;
            vwk_clip(v, &cx1, &cy1, &cx2, &cy2);
            if (x >= cx1 && x <= cx2 && y >= cy1 && y <= cy2)
                rast_pixel(&b, x, y, pen_to_pixel(v->s, v->m_color), v->wrmode);
            continue;
        }
        while (*p) {
            WORD cnt = *p++, k, poly[12];
            for (k = 0; k < cnt; k++) {
                poly[2 * k]     = x + (WORD)(p[2 * k] * scale / 8);
                poly[2 * k + 1] = y + aspect_y(v->s, (WORD)(p[2 * k + 1] * scale / 8));
            }
            prim_polyline(v, cnt, poly, v->m_color, 0xFFFF, 1);
            p += 2 * cnt;
        }
    }
}
