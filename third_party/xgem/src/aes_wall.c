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
 * aes_wall.c - desktop wallpaper from Degas pictures (.PI1/.PI2/.PI3).
 *
 * Any of the three formats can be shown on any workspace: the picture is
 * scaled to the workspace's display size and converted once, in the
 * server, into a device-format bitmap in ST RAM, which draw_desktop then
 * blits (BLiTTER when available) under the desktop icons.
 *
 * Palette ("wallpaper_palette=" in XGEM.CNF):
 *   image  (default)  the picture's own colours are loaded into the
 *          workspace palette, but remapped so the desktop stays legible:
 *          pen 0 is kept pure white and pen 1 pure black (all GEM text
 *          and frames), and on 16-colour workspaces pens 8/9 stay light
 *          and dark grey for the TOS 4 window frames.  The picture's
 *          colours are clustered into the remaining pens.
 *   system the workspace palette is left alone; every picture colour is
 *          mapped to the nearest existing pen.
 * Mono workspaces get an ordered (Bayer) dither of the picture's
 * brightness.
 */
#include "aes.h"

#define PIC_BYTES 32000L

typedef struct { long r, g, b, n; } CCOL;

static const UBYTE bayer4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static WORD comp(UWORD nib)            /* STe 4-bit (works for ST 3-bit too) -> 0..1000 */
{
    return (WORD)(((((nib & 7) << 1) | ((nib >> 3) & 1)) * 1000L) / 15);
}

static long dist2(long r1, long g1, long b1, long r2, long g2, long b2)
{
    long dr = r1 - r2, dg = g1 - g2, db = b1 - b2;
    return 3 * dr * dr + 4 * dg * dg + 2 * db * db;     /* rough perceptual weights */
}

static WORD nearest_pen(SURFACE *s, long r, long g, long b, WORD npens)
{
    WORD i, best = 0;
    long bd = 0x7FFFFFFFL;
    for (i = 0; i < npens; i++) {
        long d = dist2(r, g, b, s->rgb[i][0], s->rgb[i][1], s->rgb[i][2]);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* Build the palette for 'image' mode and return the pen map. */
static void image_palette(SURFACE *s, CCOL *src, WORD nsrc, WORD *map)
{
    static const WORD free16[12] = { 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15 };
    static const WORD free4[2] = { 2, 3 };
    const WORD *freep = s->planes >= 4 ? free16 : free4;
    WORD nfree = s->planes >= 4 ? 12 : 2, npens = s->planes >= 4 ? 16 : 4;
    CCOL cl[16];
    WORD ncl = 0, i, j;

    /* fixed UI pens */
    surf_set_pen(s, 0, 1000, 1000, 1000);
    surf_set_pen(s, 1, 0, 0, 0);
    if (s->planes >= 4) {
        surf_set_pen(s, 8, 733, 733, 733);
        surf_set_pen(s, 9, 400, 400, 400);
    }
    /* colours the fixed pens already represent well are not clustered */
    for (i = 0; i < nsrc; i++) {
        static const WORD fixedp[4] = { 0, 1, 8, 9 };
        WORD f, nf = s->planes >= 4 ? 4 : 2;
        long bd = 0x7FFFFFFFL;
        if (src[i].n == 0) continue;
        for (f = 0; f < nf; f++) {
            WORD p = fixedp[f];
            long d = dist2(src[i].r, src[i].g, src[i].b, s->rgb[p][0], s->rgb[p][1], s->rgb[p][2]);
            if (d < bd) bd = d;
        }
        if (bd < 9L * 60 * 60) continue;     /* close enough to white/black/grey */
        cl[ncl++] = src[i];
    }
    /* greedy merge of the closest pair until they fit in the free pens */
    while (ncl > nfree) {
        WORD bi = 0, bj = 1;
        long bd = 0x7FFFFFFFL, n;
        for (i = 0; i < ncl; i++)
            for (j = i + 1; j < ncl; j++) {
                long d = dist2(cl[i].r, cl[i].g, cl[i].b, cl[j].r, cl[j].g, cl[j].b);
                if (d < bd) { bd = d; bi = i; bj = j; }
            }
        n = cl[bi].n + cl[bj].n;
        cl[bi].r = (cl[bi].r * cl[bi].n + cl[bj].r * cl[bj].n) / n;
        cl[bi].g = (cl[bi].g * cl[bi].n + cl[bj].g * cl[bj].n) / n;
        cl[bi].b = (cl[bi].b * cl[bi].n + cl[bj].b * cl[bj].n) / n;
        cl[bi].n = n;
        cl[bj] = cl[--ncl];
    }
    for (i = 0; i < ncl; i++) surf_set_pen(s, freep[i], (WORD)cl[i].r, (WORD)cl[i].g, (WORD)cl[i].b);
    for (i = 0; i < nsrc; i++) map[i] = nearest_pen(s, src[i].r, src[i].g, src[i].b, npens);
}

static void free_wallpaper(WSP *w)
{
    if (w->wp_mem) Mfree(w->wp_mem);
    w->wp_mem = NULL;
    kmemset(&w->wp, 0, sizeof w->wp);
}

static void redraw_desk(WORD ws)
{
    WSP *w = &G.ws[ws];
    if (mtx_lock(&w->scr, 5000)) {
        draw_desktop(ws, &w->desk);
        mtx_unlock(&w->scr);
    }
}

#ifdef XGEM_PC
/* A BMP of 24 or 32 bits a pixel, uncompressed, on a true colour workspace: scaled to cover the
 * display (what sticks out is cut off evenly) and dithered to 16 bits, or skies show bands. */
static ULONG le(const UBYTE *p, WORD n) { ULONG v = 0; while (n--) v = v << 8 | p[n]; return v; }

static UWORD shade(const UBYTE *p, WORD t)              /* t: 0 to 15 */
{
    ULONG r = (p[2] * 31UL * 16 + t * 255UL) / (255UL * 16), g = (p[1] * 63UL * 16 + t * 255UL) / (255UL * 16),
          b = (p[0] * 31UL * 16 + t * 255UL) / (255UL * 16);
    return (UWORD)(r << 11 | g << 5 | b);
}

static char *bmp_wallpaper(const SURFACE *s, WORD fd)
{
    UBYTE h[54], *row;
    long sw, sh, up = 1, bytes, stride, at, x, y, cw, ch, x0, y0, have = -1, dw = s->dw, dh = s->dh;
    UWORD *dst;
    char *mem;
    if (Fread(fd, 54, h) != 54 || h[0] != 'B' || h[1] != 'M' || !s->chunky) return NULL;
    at = (long)le(h + 10, 4); sw = (long)le(h + 18, 4); sh = (long)le(h + 22, 4);
    bytes = (long)le(h + 28, 2) / 8;
    if (sh < 0) { sh = -sh; up = 0; }
    if (sw < 1 || sh < 1 || sw > 16384 || sh > 16384 || (bytes != 3 && bytes != 4) || (le(h + 30, 4) != 0 && le(h + 30, 4) != 3)) return NULL;
    stride = (sw * bytes + 3) & ~3L;
    if (sw * dh > sh * dw) { ch = sh; cw = sh * dw / dh; }      /* too wide: the sides go */
    else { cw = sw; ch = sw * dh / dw; }
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    x0 = (sw - cw) / 2; y0 = (sh - ch) / 2;
    row = Malloc(stride);
    if ((long)row <= 0) return NULL;
    mem = Mxalloc(dw * 2 * dh + 2, MX_PREFTT | MX_GLOBAL);
    if ((long)mem <= 0) { Mfree(row); return NULL; }
    dst = (UWORD *)(((long)mem + 1) & ~1L);
    for (y = 0; y < dh; y++) {                          /* in the file's order: from below, usually */
        long dy = up ? dh - 1 - y : y, sy = y0 + dy * ch / dh, line = up ? sh - 1 - sy : sy;
        UWORD *d = dst + dy * dw;
        if (line != have) {
            if (Fseek(at + line * stride, fd, 0) < 0 || Fread(fd, stride, row) != stride) { Mfree(row); Mfree(mem); return NULL; }
            have = line;
        }
        for (x = 0; x < dw; x++) d[x] = shade(row + (x0 + x * cw / dw) * bytes, bayer4[dy & 3][x & 3]);
    }
    Mfree(row);
    return mem;
}
#endif

int ws_wallpaper(WORD ws, const char *path)
{
    WSP *w = &G.ws[ws];
    SURFACE *s = &g_surf[ws];
    UWORD *pic, *dst;
    UWORD pal[16];
    CCOL src[16];
    WORD map[16], rez, sp, sw, sh, x, y, k, i, P = s->planes, dw = s->dw, dh = s->dh;
    WORD *sxtab;
    long fd, n, bpl, size;
    char *mem;

    if (ws < 0 || ws >= XG_MAXWS || !w->exists) return 0;
    if (!path || !path[0]) { free_wallpaper(w); redraw_desk(ws); return 1; }

    fd = Fopen(path, 0);
    if (fd < 0) return 0;
#ifdef XGEM_PC
    if ((mem = bmp_wallpaper(s, (WORD)fd)) != NULL) {
        Fclose((short)fd);
        dst = (UWORD *)(((long)mem + 1) & ~1L);
        sxtab = NULL; pic = NULL;
        goto show;
    }
    Fseek(0, (short)fd, 0);
#endif
    pic = Malloc(PIC_BYTES + 34);          /* temporary: not from the AES heap */
    if ((long)pic <= 0) { Fclose((short)fd); return 0; }
    n = Fread((short)fd, PIC_BYTES + 34, pic);
    Fclose((short)fd);
    rez = pic[0] & 3;
    if (n < PIC_BYTES + 34 || (pic[0] & 0x8000) || rez == 3) {    /* compressed .PC? not supported */
        Mfree(pic);
        return 0;
    }
    kmemcpy(pal, pic + 1, sizeof pal);
    sp = rez == 0 ? 4 : rez == 1 ? 2 : 1;
    sw = rez == 0 ? 320 : 640;
    sh = rez == 2 ? 400 : 200;

    /* colour statistics */
    for (i = 0; i < 16; i++) {
        src[i].r = comp((pal[i] >> 8) & 15); src[i].g = comp((pal[i] >> 4) & 15);
        src[i].b = comp(pal[i] & 15); src[i].n = 0;
    }
    if (sp == 1) {                       /* mono pictures: bit set = black */
        src[1].r = src[1].g = src[1].b = (pal[0] & 1) ? 0 : 1000;
        src[0].r = src[0].g = src[0].b = (pal[0] & 1) ? 1000 : 0;
    }
    {
        UWORD *d = pic + 17;
        long words = PIC_BYTES / 2, wi;
        for (wi = 0; wi < words; wi += sp) {
            UWORD m;
            for (m = 0x8000; m; m >>= 1) {
                WORD c = 0;
                for (k = 0; k < sp; k++) if (d[wi + k] & m) c |= 1 << k;
                src[c].n++;
            }
        }
    }

    if (s->chunky) {                     /* true colour: every colour as it is */
        for (i = 0; i < (1 << sp); i++) {
            WORD c[3];
            c[0] = (WORD)src[i].r; c[1] = (WORD)src[i].g; c[2] = (WORD)src[i].b;
            map[i] = (WORD)((((c[0] * 31L + 500) / 1000) << 11) | (((c[1] * 63L + 500) / 1000) << 5) | ((c[2] * 31L + 500) / 1000));
        }
    } else if (P > 1) {
        if (G.wp_system) {
            for (i = 0; i < (1 << sp); i++) map[i] = nearest_pen(s, src[i].r, src[i].g, src[i].b, surf_npens(s));
        } else {
            image_palette(s, src, (WORD)(1 << sp), map);
        }
        for (i = 0; i < (1 << sp); i++) map[i] = pen_to_pixel(s, map[i]);
    }

    /* destination: device format, display size, ST RAM for the BLiTTER */
    bpl = (long)dw / 16 * P * 2;
    size = bpl * dh;
    mem = Mxalloc(size + 2, MX_STRAM | MX_GLOBAL);
    if ((long)mem <= 0) mem = Mxalloc(size + 2, MX_STRAM);
    sxtab = Malloc((long)dw * sizeof(WORD));
    if ((long)mem <= 0 || (long)sxtab <= 0) {
        if ((long)mem > 0) Mfree(mem);
        if ((long)sxtab > 0) Mfree(sxtab);
        Mfree(pic);
        return 0;
    }
    dst = (UWORD *)(((long)mem + 1) & ~1L);
    kmemset(dst, 0, size);
    for (x = 0; x < dw; x++) sxtab[x] = (WORD)((long)x * sw / dw);

    for (y = 0; y < dh; y++) {
        WORD sy = (WORD)((long)y * sh / dh);
        const UWORD *srow = pic + 17 + (long)sy * (sw / 16) * sp;
        UWORD *drow = (UWORD *)((char *)dst + (long)y * bpl);
        for (x = 0; x < dw; x++) {
            WORD sx = sxtab[x], c = 0, pix;
            const UWORD *sw16 = srow + (sx >> 4) * sp;
            UWORD sm = (UWORD)(0x8000 >> (sx & 15)), dm = (UWORD)(0x8000 >> (x & 15));
            UWORD *dwp = drow + (x >> 4) * P;
            for (k = 0; k < sp; k++) if (sw16[k] & sm) c |= 1 << k;
            if (s->chunky) { drow[x] = (UWORD)map[c]; continue; }
            if (P == 1) {
                long luma = (src[c].r * 3 + src[c].g * 6 + src[c].b) / 10;
                pix = luma < (bayer4[y & 3][x & 3] * 1000L + 500) / 16;    /* 1 = black */
            } else {
                pix = map[c];
            }
            for (k = 0; k < P; k++) if ((pix >> k) & 1) dwp[k] |= dm;
        }
    }
    Mfree(sxtab);
    Mfree(pic);

#ifdef XGEM_PC
show:
#endif
    free_wallpaper(w);
    w->wp_mem = mem;
    w->wp.fd_addr = dst;
    w->wp.fd_w = dw; w->wp.fd_h = dh;
    w->wp.fd_wdwidth = dw / 16; w->wp.fd_stand = 0; w->wp.fd_nplanes = P;
    redraw_desk(ws);
    menu_draw_bar(ws);
    return 1;
}

/* Blit the wallpaper into r (screen coordinates), tiling it over a
 * workspace larger than the display.  Clip is set by the caller. */
void draw_wallpaper(WORD ws, WORD vh, const GRECT *r)
{
    WSP *w = &G.ws[ws];
    MFDB scr;
    WORD tw = w->wp.fd_w, th = w->wp.fd_h, ty, tx;
    if (!w->wp.fd_addr || tw <= 0 || th <= 0) return;
    kmemset(&scr, 0, sizeof scr);
    for (ty = (r->g_y / th) * th; ty < r->g_y + r->g_h; ty += th)
        for (tx = (r->g_x / tw) * tw; tx < r->g_x + r->g_w; tx += tw) {
            GRECT t, c = *r;
            WORD pxy[8];
            t.g_x = tx; t.g_y = ty; t.g_w = tw; t.g_h = th;
            if (!rc_intersect(&t, &c)) continue;
            pxy[0] = c.g_x - tx; pxy[1] = c.g_y - ty;
            pxy[2] = pxy[0] + c.g_w - 1; pxy[3] = pxy[1] + c.g_h - 1;
            pxy[4] = c.g_x; pxy[5] = c.g_y;
            pxy[6] = c.g_x + c.g_w - 1; pxy[7] = c.g_y + c.g_h - 1;
            xv_cpyfm(vh, 3, pxy, &w->wp, &scr);
        }
}
