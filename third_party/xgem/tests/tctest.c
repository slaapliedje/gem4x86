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
/* tctest.c - host tests for the TT/Falcon additions (make hosttest):
 *   - Falcon true colour (16-bit packed pixels): fills in every writing
 *     mode, copies with all 16 logic ops (overlapping too), mono->colour
 *     expansion, spans and pixels, against a pixel-by-pixel reference;
 *   - vr_trnfm of 16-plane images both ways;
 *   - VDI pen <-> pixel mapping for 256 colours;
 *   - the Falcon mode lists for each monitor, and XGEM.CNF mode names.  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vdi_rast.c"
#include "../src/vdi_scr.c"

long Pgetpid(void) { return 1; }
long Syield(void) { return 0; }
volatile char g_xb_bypass;

#define W 96
#define H 24
static UWORD mem[2][W * H + 64], ref[W * H];

static void bm(BITMAP *b, UWORD *base)
{
    memset(b, 0, sizeof *b);
    b->base = base; b->w = W; b->h = H; b->planes = 16; b->bpl = W * 2;
    b->interleave = 1; b->plane_off = 2; b->stride = 16; b->chunky = 1; b->pen0 = 0xFFFF;
}

static UWORD lop(int op, UWORD s, UWORD d)
{
    switch (op) {
    case 0: return 0;          case 1: return s & d;       case 2: return s & ~d;   case 3: return s;
    case 4: return ~s & d;     case 5: return d;           case 6: return s ^ d;    case 7: return s | d;
    case 8: return ~(s | d);   case 9: return ~(s ^ d);    case 10: return ~d;      case 11: return s | ~d;
    case 12: return ~s;        case 13: return ~s | d;     case 14: return ~(s & d); default: return 0xFFFF;
    }
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { if (fails++ < 8) printf(__VA_ARGS__); } } while (0)

int main(void)
{
    int it, i, x, y;
    BITMAP a, b;
    srand(11);
    g_blit_on = 0;

    /* ---- copies */
    for (it = 0; it < 5000; it++) {
        int op = rand() % 16, same = rand() % 2;
        int w = 1 + rand() % 40, h = 1 + rand() % 10;
        int sx = rand() % (W - w), sy = rand() % (H - h), dx = rand() % (W - w), dy = rand() % (H - h);
        UWORD *dst = same ? mem[0] : mem[1];
        static UWORD tmp[W * H];
        for (i = 0; i < W * H; i++) { mem[0][i] = (UWORD)rand(); mem[1][i] = (UWORD)rand(); }
        memcpy(ref, dst, sizeof ref);
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) tmp[y * W + x] = mem[0][(sy + y) * W + sx + x];
        for (y = 0; y < h; y++) for (x = 0; x < w; x++)
            ref[(dy + y) * W + dx + x] = lop(op, tmp[y * W + x], ref[(dy + y) * W + dx + x]);
        bm(&a, mem[0]); bm(&b, dst);
        rast_copy(&a, &b, sx, sy, dx, dy, w, h, op);
        CHECK(!memcmp(ref, dst, sizeof ref), "copy mismatch it=%d op=%d same=%d\n", it, op, same);
    }
    printf("tc copy: %d failures\n", fails);

    /* ---- fills, spans, pixels */
    for (it = 0; it < 3000; it++) {
        int x1 = rand() % W, x2 = x1 + rand() % (W - x1), y1 = rand() % H, y2 = y1 + rand() % (H - y1);
        int mode = 1 + rand() % 4, solid = rand() % 3 == 0;
        UWORD pat[16], pix = (UWORD)rand();
        for (i = 0; i < 16; i++) pat[i] = solid ? 0xFFFF : (UWORD)rand();
        for (i = 0; i < W * H; i++) mem[0][i] = (UWORD)rand();
        memcpy(ref, mem[0], sizeof ref);
        for (y = y1; y <= y2; y++) for (x = x1; x <= x2; x++) {
            int bit = (pat[y & 15] >> (15 - (x & 15))) & 1;
            UWORD *p = &ref[y * W + x];
            switch (mode) {
            case MD_TRANS: if (bit) *p = pix; break;
            case MD_XOR:   if (bit) *p = (UWORD)~*p; break;
            case MD_ERASE: if (!bit) *p = pix; break;
            default:       *p = bit ? pix : 0xFFFF; break;
            }
        }
        bm(&a, mem[0]);
        if (y1 == y2 && rand() % 2) rast_hline(&a, x1, x2, y1, (WORD)pix, pat[y1 & 15], mode);
        else rast_fill(&a, x1, y1, x2, y2, (WORD)pix, pat, 1, mode);
        CHECK(!memcmp(ref, mem[0], sizeof ref), "fill mismatch it=%d mode=%d solid=%d\n", it, mode, solid);
    }
    for (i = 0; i < W * H; i++) mem[0][i] = (UWORD)rand();
    bm(&a, mem[0]);
    rast_pixel(&a, 5, 6, 0x1234, MD_REPLACE);
    CHECK(rast_getpixel(&a, 5, 6) == 0x1234, "pixel\n");
    rast_pixel(&a, 5, 6, 0, MD_XOR);
    CHECK((UWORD)rast_getpixel(&a, 5, 6) == (UWORD)~0x1234, "pixel xor\n");
    printf("tc fill: %d failures\n", fails);

    /* ---- mono -> true colour */
    for (it = 0; it < 2000; it++) {
        static UWORD mono[(W / 16) * H];
        BITMAP m;
        int w = 1 + rand() % 40, h = 1 + rand() % 10, mode = 1 + rand() % 4;
        int sx = rand() % (W - w), sy = rand() % (H - h), dx = rand() % (W - w), dy = rand() % (H - h);
        UWORD fg = (UWORD)rand(), bgc = (UWORD)rand();
        for (i = 0; i < (W / 16) * H; i++) mono[i] = (UWORD)rand();
        for (i = 0; i < W * H; i++) mem[0][i] = (UWORD)rand();
        memcpy(ref, mem[0], sizeof ref);
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
            int bit = (mono[(sy + y) * (W / 16) + ((sx + x) >> 4)] >> (15 - ((sx + x) & 15))) & 1;
            UWORD *p = &ref[(dy + y) * W + dx + x];
            switch (mode) {
            case MD_TRANS: if (bit) *p = fg; break;
            case MD_XOR:   if (bit) *p = (UWORD)~*p; break;
            case MD_ERASE: if (!bit) *p = fg; break;
            default:       *p = bit ? fg : bgc; break;
            }
        }
        memset(&m, 0, sizeof m);
        m.base = mono; m.w = W; m.h = H; m.planes = 1; m.bpl = W / 8; m.interleave = 1; m.plane_off = 2; m.stride = 1;
        bm(&a, mem[0]);
        rast_expand(&m, &a, sx, sy, dx, dy, w, h, mode, (WORD)fg, (WORD)bgc);
        CHECK(!memcmp(ref, mem[0], sizeof ref), "expand mismatch it=%d mode=%d\n", it, mode);
    }
    printf("tc expand: %d failures\n", fails);

    /* ---- vr_trnfm, 16 planes, there and back */
    {
        static UWORD dev[W * H], std[W * H], back[W * H];
        MFDB s, d, e;
        for (i = 0; i < W * H; i++) dev[i] = (UWORD)rand();
        s.fd_addr = dev; s.fd_w = W; s.fd_h = H; s.fd_wdwidth = W / 16; s.fd_stand = 0; s.fd_nplanes = 16;
        d = s; d.fd_addr = std;
        rast_transform(&s, &d);
        CHECK(d.fd_stand == 1, "trnfm flag\n");
        /* pixel (5,3), bit k is in plane k */
        for (i = 0; i < 16; i++) {
            int bit = (std[i * (W / 16) * H + 3 * (W / 16) + 0] >> (15 - 5)) & 1;
            CHECK(bit == ((dev[3 * W + 5] >> i) & 1), "trnfm plane %d\n", i);
        }
        e = d; e.fd_addr = back;
        rast_transform(&d, &e);
        CHECK(!memcmp(dev, back, sizeof dev), "trnfm round trip\n");
    }
    printf("tc trnfm: %d failures\n", fails);

    /* ---- 256-colour pens */
    {
        SURFACE s;
        memset(&s, 0, sizeof s);
        s.planes = 8;
        for (i = 0; i < 256; i++) CHECK(pixel_to_pen(&s, pen_to_pixel(&s, (WORD)i)) == i, "pen %d\n", i);
        CHECK(pen_to_pixel(&s, 1) == 255 && pen_to_pixel(&s, 255) == 15 && pen_to_pixel(&s, 0) == 0, "pen 0/1/255\n");
        surf_reset_pens(&s, 0, 256);
        CHECK(s.rgb[0][0] == 1000 && s.rgb[1][0] == 0 && s.rgb[1][2] == 0, "default white/black\n");
        CHECK(s.hwpal[255] == 0 && s.hwpal[0] == 0xFCFC00FCUL, "falcon registers %lx %lx\n",
              (unsigned long)s.hwpal[255], (unsigned long)s.hwpal[0]);
        /* true colour: pen 0 white, pen 1 black */
        memset(&s, 0, sizeof s);
        s.planes = 16; s.chunky = 1;
        surf_reset_pens(&s, 0, 256);
        CHECK(pen_to_pixel(&s, 0) == (WORD)0xFFFF && pen_to_pixel(&s, 1) == 0, "tc pens\n");
        CHECK(pen_to_pixel(&s, 2) == (WORD)0xF800, "tc red %x\n", (UWORD)pen_to_pixel(&s, 2));
    }
    printf("pens: %d failures\n", fails);

    /* ---- Falcon modes per monitor */
    {
        int mon;
        for (mon = 0; mon < 4; mon++) {
            WORD n, k, w, h, p;
            char name[64];
            g_hw.monitor = (WORD)mon; g_hw.boot_vmode = (WORD)(mon == 2 ? 0x1A : 0x2A);
            falcon_n = -1;
            n = scr_mode_count();
            CHECK(n > 0, "monitor %d: no modes\n", mon);
            for (k = 0; k < n; k++) {
                WORD r = scr_mode_get(k, &w, &h, &p, name);
                CHECK(r >= 0 && scr_hw_rez_ok(r), "monitor %d mode %d not ok\n", mon, k);
                CHECK(strlen(name) < 40, "name too long: %s\n", name);
                CHECK((long)w * p % 16 == 0 && w >= 320 && h >= 200, "geometry %dx%dx%d\n", w, h, p);
                if (mon == 2) CHECK(!(p == 16 && w == 640), "VGA 640 true colour listed\n");
                if (k == 0 && mon == 2) printf("VGA modes: %d, first: %s\n", n, name);
            }
            if (mon == 1) printf("RGB modes: %d\n", n);
        }
        g_hw.monitor = 2; falcon_n = -1;
        CHECK(scr_rez_parse("640x480x256") == (XREZ_FALCON | 0x10 | 0x08 | 3), "parse 640x480x256 -> %x\n", scr_rez_parse("640x480x256"));
        CHECK(scr_rez_parse("320x240xtc") == (XREZ_FALCON | 0x10 | 0x100 | 4), "parse 320x240xtc\n");
        CHECK(scr_rez_parse("640x480xtc") == -1, "VGA 640 tc accepted\n");
        CHECK(scr_rez_parse("med") == XREZ_STMED && scr_hw_rez_ok(XREZ_STMED), "med on VGA\n");
        CHECK(scr_rez_parse("falcon:0x1B") == (XREZ_FALCON | 0x1B), "falcon:0x1B\n");
        g_hw.monitor = 1; g_hw.boot_vmode = 0x2A; falcon_n = -1;
        CHECK(scr_hw_rez_ok((WORD)(XREZ_FALCON | 0x20 | 0x08 | 4)), "RGB 640x200 tc\n");
        CHECK(!scr_hw_rez_ok((WORD)(XREZ_FALCON | 0x10 | 0x08 | 2)), "VGA code on RGB\n");
        {
            WORD w, h, p;
            scr_rez_geom((WORD)(XREZ_FALCON | 0x20 | 0x40 | 0x08 | 2), &w, &h, &p);
            CHECK(w == 768 && h == 240 && p == 4, "overscan %dx%d\n", w, h);
        }
    }
    printf("tctest: %d failures\n", fails);
    return fails != 0;
}
