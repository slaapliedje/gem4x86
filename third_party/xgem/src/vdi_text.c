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
 * vdi_text.c - bitmap fonts and text output.
 *
 * A string is composed into a 1-plane scratch bitmap (byte copies for the
 * 8-pixel ROM fonts, bit-field copies otherwise), effects are applied
 * there, and the result is expanded onto the destination by the blitter
 * in one job per plane.
 *
 * Bounds: every write in compose() is checked against the buffer it was
 * given, whatever the font header says (thicken, top, widths ...) and
 * however long the string.  Long strings are drawn in chunks, tall fonts
 * in horizontal bands, each leaving room for bold, skew and outline.
 *
 * Scratch sizing: rows grow at font registration (in the AES server's
 * context, so XGEM owns the block) to the tallest font + 2 outline rows.
 *
 * Re-entrancy: the main scratch is taken with TAS.  A nested entry
 * (interrupt, vex_ vector, another process) that finds it busy uses a
 * small static nest buffer with its own TAS.  Nothing large ever goes on
 * the caller's kernel stack (MiNT kernel stacks are small).
 */
#include "vdi.h"

#ifndef TXT_OUTLINED
#define TXT_OUTLINED 0x10
#endif

FONTHDR *g_fonts[MAX_FONTS];
WORD     g_nfonts, g_nsysfonts;

#define TXT_WW      82          /* words per scratch line (1312 px)        */
#define TXT_H0      34          /* built-in rows: 32-line font + outline   */
#define TXT_HMAX    400         /* never grow the scratch beyond this      */
#define BOLD_MAX    8           /* clamp for the font's thicken value      */

static UWORD  txt_static[TXT_WW * TXT_H0];
static UWORD *volatile txt_scratch = txt_static;
static volatile WORD   txt_rows = TXT_H0;
static volatile char   txt_lock;

#define NEST_WW     8           /* nested entries: 128 px chunks ...       */
#define NEST_H      64          /* ... in 64-row bands, no outline         */
static UWORD nest_scratch[NEST_WW * NEST_H];
static volatile char nest_lock;

static UWORD ol_vt[TXT_WW], ol_prev[TXT_WW], ol_cur[TXT_WW];  /* under txt_lock */

/* ------------------------------------------------------------- fonts */

static void scratch_fit(WORD form_h)
{
    WORD need = form_h + 2;
    UWORD *nb, *old;

    if (need > TXT_HMAX) need = TXT_HMAX;
    if (need <= txt_rows) return;
    nb = (UWORD *)Mxalloc((long)TXT_WW * 2L * need, MX_PREFST | MX_GLOBAL);
    if ((long)nb <= 0) return;              /* keep the old one: tall text in bands */
    while (!tas_try(&txt_lock))             /* let text in progress finish */
        Syield();
    old = txt_scratch;
    txt_scratch = nb;
    txt_rows = need;
    tas_release(&txt_lock);
    if (old != txt_static) Mfree(old);
}

void font_init_rom(void *lineA_fonts)
{
    FONTHDR **tab = lineA_fonts;
    WORD i;
    g_nfonts = 0;
    for (i = 0; i < 3; i++)
        if (tab && tab[i]) g_fonts[g_nfonts++] = tab[i];
    g_nsysfonts = g_nfonts;
}

WORD font_register(FONTHDR *f)
{
    WORD i;
    if (g_nfonts >= MAX_FONTS) return -1;
    scratch_fit((WORD)f->form_height);
    i = g_nfonts;
    g_fonts[i] = f;
    g_nfonts = i + 1;           /* publish after the slot is valid */
    return i;
}

/* by_point: match the 'point' field; otherwise match top-line height. */
FONTHDR *font_for(WORD id, WORD h, int by_point)
{
    FONTHDR *best = NULL, *smallest = NULL;
    WORD i;
    for (i = 0; i < g_nfonts; i++) {
        FONTHDR *f = g_fonts[i];
        WORD key = by_point ? f->point : (WORD)f->top;
        if (f->font_id != id) continue;
        if (!smallest || key < (by_point ? smallest->point : (WORD)smallest->top)) smallest = f;
        if (key <= h && (!best || key > (by_point ? best->point : (WORD)best->top))) best = f;
    }
    if (!best) best = smallest;
    if (!best && id != 1) return font_for(1, h, by_point);
    if (!best && g_nfonts) best = g_fonts[g_nfonts > 1 ? 1 : 0];
    return best;
}

WORD text_width(FONTHDR *f, WORD c)
{
    if (c < (WORD)f->first_ade || c > (WORD)f->last_ade) c = '?';
    if (c < (WORD)f->first_ade || c > (WORD)f->last_ade) return f->max_cell_width;
    c -= f->first_ade;
    return f->off_table[c + 1] - f->off_table[c];
}

/* ----------------------------------------------------- effect metrics */

static WORD bold_extra(WORD eff, FONTHDR *f)
{
    WORD e;
    if (!(eff & TXT_THICKENED)) return 0;
#ifdef XGEM_PC
    if (f->flags & 8) return 0;         /* one width for all letters: bold too, as Atari's VDI */
#endif
    e = f->thicken > BOLD_MAX ? BOLD_MAX : (WORD)f->thicken;
    return e < 1 ? 1 : e;
}

static WORD skew_max(WORD eff, FONTHDR *f)
{
    return (eff & TXT_SKEWED) ? (WORD)(f->top / 2 + 1) : 0;
}

/* width in pixels, saturated so long strings can't wrap negative */
static WORD string_width(VWK *v, FONTHDR *f, const WORD *chars, WORD n)
{
    long w = 0;
    WORD i, extra = bold_extra(v->t_effects, f);
    for (i = 0; i < n && w < 32767L; i++) w += (long)text_width(f, chars[i]) + extra;
    w += skew_max(v->t_effects, f);
    if (v->t_effects & TXT_OUTLINED) w += 2;
    return w > 32767L ? 32767 : (WORD)w;
}

void text_extent(VWK *v, const WORD *chars, WORD n, WORD *w, WORD *h)
{
    FONTHDR *f = v->t_font;
    *w = f ? string_width(v, f, chars, n) : 0;
    *h = f ? f->form_height + ((v->t_effects & TXT_OUTLINED) ? 2 : 0) : 0;
}

/* ----------------------------------------------------------- compose */

/* OR 'w' bits from a byte-addressed font form into a word bitmap row. */
static void copy_bits(UWORD *drow, WORD dpos, const UBYTE *srow, WORD spos, WORD w)
{
#if defined(__mc68000__) || defined(__BIG_ENDIAN__)
    if (w == 8 && !(spos & 7) && !(dpos & 7)) {   /* byte fast path (big-endian only) */
        ((UBYTE *)drow)[dpos >> 3] |= srow[spos >> 3];
        return;
    }
#endif
    while (w > 0) {
        WORD nb = w > 16 ? 16 : w;
        const UBYTE *sp = srow + (spos >> 3);
        ULONG v = ((ULONG)sp[0] << 24) | ((ULONG)sp[1] << 16) | ((ULONG)sp[2] << 8);
        UWORD bits;
        ULONG d;
        v <<= (spos & 7);
        bits = (UWORD)(v >> 16) & (UWORD)(0xFFFF << (16 - nb));
        d = ((ULONG)bits << 16) >> (dpos & 15);
        drow[dpos >> 4]       |= (UWORD)(d >> 16);
        drow[(dpos >> 4) + 1] |= (UWORD)d;
        w -= nb; spos += nb; dpos += nb;
    }
}

/* justification state, carried across chunks */
typedef struct { WORD extra, nsp, done; } JUST;

static WORD space_bonus(JUST *j)
{
    if (!j || !j->nsp) return 0;
    j->done++;
    return j->extra / j->nsp + (j->done <= j->extra % j->nsp ? 1 : 0);
}

/* glyph column (-1: none) and width, with '?' substitution */
static WORD glyph(FONTHDR *f, WORD c, WORD *col)
{
    if (c < (WORD)f->first_ade || c > (WORD)f->last_ade) c = '?';
    if (c < (WORD)f->first_ade || c > (WORD)f->last_ade) { *col = -1; return f->max_cell_width; }
    *col = f->off_table[c - f->first_ade];
    return f->off_table[c - f->first_ade + 1] - *col;
}

/* shift a row right by sh bits across words (skew) */
static void shift_row(UWORD *row, WORD ww, WORD sh)
{
    WORD wsh = sh >> 4, bsh = sh & 15, k;
    for (k = ww - 1; k >= 0; k--) {
        WORD s = k - wsh;
        UWORD a = s >= 0 ? row[s] : 0, b = s >= 1 ? row[s - 1] : 0;
        row[k] = bsh ? (UWORD)((a >> bsh) | (b << (16 - bsh))) : a;
    }
}

/*
 * Compose font rows [r0, r0+nrows) of chars[0..n) into buf (ww words per
 * line); font row r lands on buffer line y0 + (r - r0); the first glyph at
 * pixel x0.  Effects other than outline are applied.  All writes stay in
 * buf[0 .. ww*(y0+nrows)).  Returns the end x (pen position).
 */
static WORD compose(VWK *v, FONTHDR *f, const WORD *chars, WORD n, JUST *just,
                    UWORD *buf, WORD ww, WORD x0, WORD y0, WORD r0, WORD nrows)
{
    WORD eff = v->t_effects;
    WORD i, r, x = x0, extra = bold_extra(eff, f), fw = f->form_width;
    WORD fh = (WORD)f->form_height, lastk = ww - 1;
    const UBYTE *form = (const UBYTE *)f->dat_table;

    if (r0 + nrows > fh) nrows = fh - r0;
    if (nrows <= 0) return x;

    for (i = 0; i < n; i++) {
        WORD col, gw = glyph(f, chars[i], &col);
        if (gw < 0) gw = 0;
        if ((long)x + gw + extra + 16 > (long)ww * 16) break;   /* never overrun */
        if (col >= 0 && gw > 0)
            for (r = 0; r < nrows; r++)
                copy_bits(buf + (long)(y0 + r) * ww, x, form + (long)(r0 + r) * fw, col, gw);
#ifndef XGEM_PC
        if (extra) {                                        /* emboldening */
            WORD khi = (x + gw + extra) >> 4, klo = x >> 4, e, k;
            if (khi > lastk) khi = lastk;
            for (r = 0; r < nrows; r++) {
                UWORD *row = buf + (long)(y0 + r) * ww;
                for (e = 0; e < extra; e++)
                    for (k = khi; k >= klo; k--)
                        row[k] |= (UWORD)((row[k] >> 1) | (k ? row[k - 1] << 15 : 0));
            }
        }
#endif
        x += gw + extra;
        if (chars[i] == ' ') x += space_bonus(just);
    }
#ifdef XGEM_PC
    if (eff & TXT_THICKENED) {          /* all letters at once, so that none is thickened twice */
        WORD e, k, more = f->thicken < 1 ? 1 : f->thicken > BOLD_MAX ? BOLD_MAX : (WORD)f->thicken;
        for (r = 0; r < nrows; r++) {
            UWORD *row = buf + (long)(y0 + r) * ww;
            for (e = 0; e < more; e++)
                for (k = lastk; k >= 0; k--)
                    row[k] |= (UWORD)((row[k] >> 1) | (k ? row[k - 1] << 15 : 0));
        }
    }
#endif
    if (eff & TXT_LIGHT)
        for (r = 0; r < nrows; r++) {
            UWORD m = ((r0 + r) & 1) ? 0xAAAA : 0x5555;
            WORD k;
            for (k = 0; k < ww; k++) buf[(long)(y0 + r) * ww + k] &= m;
        }
    if (eff & TXT_SKEWED) {
        WORD top = (WORD)f->top;
        for (r = 0; r < nrows; r++) {
            WORD fr = r0 + r, sh = fr < top ? (top - fr) / 2 : 0;
            if (sh > 0) shift_row(buf + (long)(y0 + r) * ww, ww, sh);
        }
    }
    if (eff & TXT_UNDERLINED) {
        WORD ul = f->ul_size ? f->ul_size : 1, u0 = f->top + 1, k, xe = x;
        if (ul > 8) ul = 8;
        if (xe > ww * 16) xe = ww * 16;
        for (r = 0; r < nrows; r++) {
            WORD fr = r0 + r;
            if (fr < u0 || fr >= u0 + ul) continue;
            for (k = x0; k < xe; k++)
                buf[(long)(y0 + r) * ww + (k >> 4)] |= (UWORD)(0x8000 >> (k & 15));
        }
    }
    return x;
}

/* hollow outline of lines [0, h) of buf: dilate by one pixel, XOR the
   original; needs one free pixel / line of margin all round */
static void outline(UWORD *buf, WORD ww, WORD h)
{
    WORD r, k;
    kmemset(ol_prev, 0, (long)ww * 2);
    for (r = 0; r < h; r++) {
        UWORD *row = buf + (long)r * ww;
        const UWORD *next = (r + 1 < h) ? row + ww : NULL;
        kmemcpy(ol_cur, row, (long)ww * 2);
        for (k = 0; k < ww; k++)
            ol_vt[k] = ol_prev[k] | ol_cur[k] | (next ? next[k] : 0);
        for (k = 0; k < ww; k++) {
            UWORD vv = ol_vt[k];
            UWORD d = vv | (UWORD)(vv << 1) | (UWORD)(vv >> 1);
            if (k + 1 < ww) d |= (UWORD)(ol_vt[k + 1] >> 15);
            if (k > 0)      d |= (UWORD)(ol_vt[k - 1] << 15);
            row[k] = d ^ ol_cur[k];
        }
        kmemcpy(ol_prev, ol_cur, (long)ww * 2);
    }
}

static void expand_out(VWK *v, UWORD *buf, WORD ww, WORD h, WORD w, WORD x, WORD top)
{
    BITMAP src, dst;
    WORD cx1, cy1, cx2, cy2, sx = 0, sy = 0, fg, bg;
    WORD x2, y2;

    if (w > ww * 16) w = ww * 16;
    x2 = x + w - 1; y2 = top + h - 1;
    vwk_clip(v, &cx1, &cy1, &cx2, &cy2);
    if (x > cx2 || x2 < cx1 || top > cy2 || y2 < cy1 || w <= 0 || h <= 0) return;
    if (x < cx1) { sx = cx1 - x; x = cx1; }
    if (top < cy1) { sy = cy1 - top; top = cy1; }
    if (x2 > cx2) x2 = cx2;
    if (y2 > cy2) y2 = cy2;

    src.base = buf; src.w = ww * 16; src.h = h; src.planes = 1;
    src.bpl = ww * 2; src.interleave = 1; src.plane_off = 2; src.stride = 1;
    src.chunky = 0; src.pen0 = 0;
#ifdef XGEM_PC
    src.voff = -1;
#endif
    bm_from_surface(&dst, v->s);
    fg = pen_to_pixel(v->s, v->t_color);
    bg = pen_to_pixel(v->s, 0);
    rast_expand(&src, &dst, sx, sy, x, top, x2 - x + 1, y2 - top + 1, v->wrmode, fg, bg);
}

/*
 * Draw chars[0..n) at pen x, glyph top 'top', through a scratch of bww
 * words x brows lines: long strings in chunks, tall fonts in bands.
 * Outline only when a whole glyph height (+2) fits one band.
 */
static void render(VWK *v, FONTHDR *f, const WORD *chars, WORD n, JUST *just,
                   WORD x, WORD top, UWORD *buf, WORD bww, WORD brows, int allow_ol)
{
    WORD eff = v->t_effects;
    WORD h = (WORD)f->form_height, extra = bold_extra(eff, f);
    WORD sk = skew_max(eff, f);
    int ol = allow_ol && (eff & TXT_OUTLINED) && h + 2 <= brows;
    WORD band = ol ? h : brows, m = ol ? 1 : 0, pos = 0;

    if (sk > bww * 8) sk = 0;           /* tiny nest buffer: no skew room */
    while (pos < n) {
        WORD cnt = 0, cw = 0, ww, r0, i, limit = bww * 16 - 16 - sk - 2 * m;
        JUST save = { 0, 0, 0 };
        if (just) save = *just;
        for (i = pos; i < n; i++) {
            WORD col, gw = glyph(f, chars[i], &col) + extra, bonus = 0;
            if (chars[i] == ' ' && just && save.nsp)
                bonus = save.extra / save.nsp + (save.done + 1 <= save.extra % save.nsp ? 1 : 0);
            if ((long)cw + gw + bonus > limit) break;
            cw += gw + bonus;
            if (chars[i] == ' ' && just && save.nsp) save.done++;
            cnt++;
        }
        if (!cnt) {                     /* glyph wider than the buffer: skip it */
            WORD col;
            x += glyph(f, chars[pos], &col) + extra;
            if (chars[pos] == ' ' && just) (void)space_bonus(just);
            pos++;
            if (x > 30000) break;
            continue;
        }
        ww = ((m + cw + sk + m + 15) >> 4) + 1;
        if (ww > bww) ww = bww;

        for (r0 = 0; r0 < h; r0 += band) {
            WORD nr = (h - r0 < band) ? h - r0 : band, xe;
            JUST jb = { 0, 0, 0 };
            if (just) jb = *just;
            kmemset(buf, 0, (long)ww * 2 * (nr + 2 * m));
            xe = compose(v, f, chars + pos, cnt, just ? &jb : NULL, buf, ww, m, m, r0, nr);
            if (ol) outline(buf, ww, nr + 2);
            expand_out(v, buf, ww, nr + 2 * m, xe + sk + m, x - m, top + r0 - m);
            if (r0 + band >= h && just) *just = jb;    /* commit after the last band */
        }
        x += cw;
        pos += cnt;
        if (x > 30000) break;           /* far off any surface */
    }
}

void text_draw(VWK *v, WORD x, WORD y, const WORD *chars, WORD n,
               WORD justify_w, WORD wordsp, WORD charsp)
{
    FONTHDR *f = v->t_font;
    WORD w, top, i;
    JUST just = { 0, 0, 0 }, *jp = NULL;
    (void)charsp;
    if (!f || n <= 0) return;

    w = string_width(v, f, chars, n);
    if (justify_w > 0 && wordsp) {
        for (i = 0; i < n; i++) if (chars[i] == ' ') just.nsp++;
        if (just.nsp && justify_w > w) { just.extra = justify_w - w; w = justify_w; jp = &just; }
    }
    switch (v->t_halign) {
    case 1: x -= w / 2; break;
    case 2: x -= w; break;
    }
    switch (v->t_valign) {
    case 0: top = y - f->top; break;
    case 1: top = y - (f->top - f->half); break;
    case 2: top = y - (f->top - f->ascent); break;
    case 3: top = y - (f->top + f->bottom); break;
    case 4: top = y - (f->top + f->descent); break;
    default: top = y; break;
    }

    if (tas_try(&txt_lock)) {
        render(v, f, chars, n, jp, x, top, txt_scratch, TXT_WW, txt_rows, 1);
        tas_release(&txt_lock);
    } else if (tas_try(&nest_lock)) {
        render(v, f, chars, n, jp, x, top, nest_scratch, NEST_WW, NEST_H, 0);
        tas_release(&nest_lock);
    }
    /* doubly nested (interrupt inside a nested call): skipped rather than
       risk a buffer on the kernel stack */
}
