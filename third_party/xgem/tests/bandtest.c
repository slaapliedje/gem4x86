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
/* Host test for the draggable-screen band list (make bandtest): random
 * screen tops and depth orders; a line-by-line model of the STe shifter
 * walks the published list the way traps.S does and checks every display
 * line shows the right screen's right row, and that each interrupt's
 * target is the counter value at the end of the band above. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vdi_scr.c"

static UWORD mem[8][16384 + 128];

int main(void)
{
    long iter, fails = 0;
    int rezmode[3] = { 0, 1, 2 };
    srand(7);
    for (iter = 0; iter < 20000; iter++) {
        WORD n = 1 + rand() % 6, i, y;
        memset(g_surf, 0, sizeof g_surf);
        g_ndepth = 0;
        for (i = 0; i < n; i++) {
            SURFACE *s = &g_surf[i];
            int m = rezmode[rand() % 3];
            s->exists = 1; s->base = mem[i];
            s->dh = s->h = 200;
            if (m == 0) { s->dw = s->w = 320; s->planes = s->hwplanes = 4; s->hwmode = 0; s->bpl = 160; }
            else if (m == 1) { s->dw = s->w = 640; s->planes = s->hwplanes = 2; s->hwmode = 1; s->bpl = 160; }
            else { s->dw = s->w = 640; s->planes = 1; s->hwplanes = 2; s->hwmode = 1; s->bpl = 160; }
            if (rand() % 5 == 0 && m == 0) { s->w = 512; s->h = 300; s->bpl = 256; s->vx = rand() % 192; s->vy = rand() % 100; }
            s->hwpal[0] = (UWORD)(0x100 + i);
            g_top[i] = (rand() % 3) ? 0 : rand() % 188;
            if (rand() % 4 == 0) g_top[i] = rand() % 200;
            if (g_top[i] > 188) g_top[i] = 188;
        }
        for (i = 0; i < n; i++) g_depth[g_ndepth++] = (WORD)((i * 3 + iter) % n);
        g_front = g_depth[rand() % n];
        depth_fix();
        if (rand() % 3 == 0) depth_move(g_depth[rand() % g_ndepth], rand() % 2 ? -1 : 1);
        compute_bands();
        if (g_nbands < 2) {
            if (g_band_ws[0] != screen_at(0)) { printf("single wrong\n"); fails++; }
            continue;
        }
        bands_publish();
        /* shifter model */
        {
            TBAND *l = g_bd_next;
            ULONG cnt = ((l[0].cnt & 0xFFFF) << 8) | (l[0].cnt >> 16);
            WORD lw = l[0].lw, hs = l[0].hs, mode = l[0].mode, k = 0;
            UWORD pal0 = l[0].pal[0];
            for (y = 0; y < 200; y++) {
                WORD ws = screen_at(y);
                if (k + 1 < g_nbands && y == g_band_line[k + 1]) {
                    TBAND *e = &l[k + 1];
                    /* polls ended: counter must equal the target exactly */
                    if ((cnt ^ e->target) & 0xFFFFFF) { printf("iter %ld band %d target %lx counter %lx\n", iter, k + 1, e->target, cnt); fails++; }
                    cnt = ((e->cnt & 0xFFFF) << 8) | (e->cnt >> 16);
                    lw = e->lw; hs = e->hs; mode = e->mode; pal0 = e->pal[0]; k++;
                }
                if (ws < 0) {
                    if (pal0 != 0) { printf("blank not black\n"); fails++; }
                } else {
                    SURFACE *s = &g_surf[ws];
                    ULONG want = (ULONG)s->base + (long)(s->vy + y - g_top[ws]) * s->bpl + (long)(s->vx >> 4) * s->hwplanes * 2;
                    if (((cnt ^ want) & 0xFFFFFF) || mode != s->hwmode || pal0 != s->hwpal[0]) {
                        printf("iter %ld line %d ws %d: cnt %lx want %lx\n", iter, y, ws, cnt, want); fails++; break;
                    }
                }
                /* fetch the line: visible bytes, + a word per plane when scrolled */
                {
                    SURFACE *s = &g_surf[ws >= 0 ? ws : g_front];
                    WORD fetch = (mode == 0 ? 160 : 160) + (hs ? s->hwplanes * 2 : 0);
                    cnt += fetch;      /* end of display enable: the interrupt fires here */
                    if (k + 1 < g_nbands && y + 1 == g_band_line[k + 1]) {
                        if ((cnt ^ l[k + 1].target) & 0xFFFFFF) { printf("iter %ld pre-offset target mismatch %lx %lx\n", iter, cnt, l[k+1].target); fails++; }
                        continue;      /* the interrupt rewrites the counter in the border */
                    }
                    cnt += lw * 2;
                }
            }
            if (fails > 20) break;
        }
    }
    printf("band tests: %ld failures of %ld\n", fails, iter);
    return fails != 0;
}
