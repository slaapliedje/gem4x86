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
 * vdi_blit.c - the blitter job engine.
 *
 * Every raster operation in the VDI is expressed as a BJOB: exactly the
 * register set of the ST/STE BLiTTER.  Two backends execute jobs:
 *
 *   blt_hw  programs the BLiTTER (shared-bus mode with the restart loop,
 *           so interrupts and the mouse keep running during big blits);
 *   blt_sw  is a bit-exact C emulation of the same chip: halftone RAM,
 *           HOP, the 16 logic ops, end masks, skew, FXSR/NFSR and the
 *           X/Y increment rules, with hand-specialised inner loops for
 *           the common ops.
 *
 * Because both run the same job description, switching the blitter off
 * (or not having one) changes speed only, never output.
 */
#include "vdi.h"

volatile WORD g_blit_on;
static volatile char blit_lock;

#define SB(p, n) ((const UWORD *)((const char *)(p) + (n)))
#define DB(p, n) ((UWORD *)((char *)(p) + (n)))

static inline UWORD lop(UBYTE op, UWORD s, UWORD d)
{
    switch (op & 15) {
    case 0:  return 0;
    case 1:  return s & d;
    case 2:  return s & ~d;
    case 3:  return s;
    case 4:  return ~s & d;
    case 5:  return d;
    case 6:  return s ^ d;
    case 7:  return s | d;
    case 8:  return ~(s | d);
    case 9:  return ~(s ^ d);
    case 10: return ~d;
    case 11: return s | ~d;
    case 12: return ~s;
    case 13: return ~s | d;
    case 14: return ~(s & d);
    default: return 0xFFFF;
    }
}

/* Middle words have mask em2; when em2 == $FFFF and the op does not read
 * the destination we can store directly.  Specialised loops for the ops
 * the VDI actually issues keep the software path reasonably quick.     */
#define MID_LOOP(EXPR)                                                   \
    do {                                                                 \
        UWORD n_ = mid;                                                  \
        if (em2 == 0xFFFF) {                                             \
            while (n_--) {                                               \
                if (usesrc) { buf = neg ? ((ULONG)*s << 16) | (buf >> 16) \
                                        : (buf << 16) | *s;              \
                              s = SB(s, sxinc); }                        \
                { UWORD S_ = srcword(); UWORD D_ = *d; (void)D_; (void)S_;        \
                  *d = (EXPR); }                                         \
                d = DB(d, dxinc);                                        \
            }                                                            \
        } else {                                                         \
            while (n_--) {                                               \
                if (usesrc) { buf = neg ? ((ULONG)*s << 16) | (buf >> 16) \
                                        : (buf << 16) | *s;              \
                              s = SB(s, sxinc); }                        \
                { UWORD S_ = srcword(); UWORD D_ = *d; (void)S_;        \
                  *d = (D_ & ~em2) | ((EXPR) & em2); }                   \
                d = DB(d, dxinc);                                        \
            }                                                            \
        }                                                                \
    } while (0)

void blt_sw(const BJOB *j)
{
    const UWORD *s = j->src;
    UWORD *d = j->dst;
    ULONG buf = 0;
    UWORD y, ht = 0xFFFF;
    UBYTE line = j->line & 15;
    const int skew = j->skew & 15;
    const int fxsr = (j->skew & SK_FXSR) != 0;
    const int nfsr = (j->skew & SK_NFSR) != 0;
    const int usesrc = (j->hop & 2) != 0;
    const int useht = (j->hop & 1) != 0;
    const int neg = j->sxinc < 0;
    const WORD sxinc = j->sxinc, syinc = j->syinc, dxinc = j->dxinc, dyinc = j->dyinc;
    const UWORD em1 = j->em1, em2 = j->em2, em3 = j->em3;
    const UWORD xcount = j->xcount;
    const UWORD mid = xcount > 2 ? xcount - 2 : 0;
    const int line_step = dyinc < 0 ? -1 : 1;
    UWORD ycount = j->ycount;

#define srcword() ((UWORD)(usesrc ? (useht ? ((UWORD)(buf >> skew) & ht)   \
                                           : (UWORD)(buf >> skew))         \
                                  : (useht ? ht : 0xFFFF)))

    for (y = ycount; y; y--) {
        ht = j->ht[line];

        if (usesrc && fxsr) {
            buf = neg ? ((ULONG)*s << 16) | (buf >> 16) : (buf << 16) | *s;
            s = SB(s, sxinc);
        }

        /* ---- first word (em1; also the last when xcount == 1) */
        {
            int last = (xcount == 1);
            if (usesrc) {
                if (!(last && nfsr))
                    buf = neg ? ((ULONG)*s << 16) | (buf >> 16) : (buf << 16) | *s;
                else
                    buf = neg ? (buf >> 16) : (buf << 16);
                s = SB(s, last ? syinc : sxinc);
            }
            {
                UWORD r = lop(j->op, srcword(), *d);
                *d = (*d & ~em1) | (r & em1);
            }
            d = DB(d, last ? dyinc : dxinc);
            if (last) { line = (line + line_step) & 15; continue; }
        }

        /* ---- middle words */
        if (mid) {
            switch (j->op & 15) {
            case 0:  MID_LOOP(0); break;
            case 1:  MID_LOOP(S_ & D_); break;
            case 3:  MID_LOOP(S_); break;
            case 4:  MID_LOOP(~S_ & D_); break;
            case 6:  MID_LOOP(S_ ^ D_); break;
            case 7:  MID_LOOP(S_ | D_); break;
            case 10: MID_LOOP(~D_); break;
            case 12: MID_LOOP(~S_); break;
            case 13: MID_LOOP(~S_ | D_); break;
            case 15: MID_LOOP(0xFFFF); break;
            default: MID_LOOP(lop(j->op, S_, D_)); break;
            }
        }

        /* ---- last word (em3) */
        if (usesrc) {
            if (!nfsr)
                buf = neg ? ((ULONG)*s << 16) | (buf >> 16) : (buf << 16) | *s;
            else
                buf = neg ? (buf >> 16) : (buf << 16);
            s = SB(s, syinc);
        }
        {
            UWORD r = lop(j->op, srcword(), *d);
            *d = (*d & ~em3) | (r & em3);
        }
        d = DB(d, dyinc);
        line = (line + line_step) & 15;
    }
#undef srcword
}

/* The BLiTTER sits on the ST bus: it can only reach ST RAM (and ROM). */
int blt_hw_ok(const void *a, const void *b)
{
    ULONG lim = g_hw.phystop;
    if ((ULONG)a >= lim && (ULONG)a < 0x00E00000UL) return 0;
    if (b && (ULONG)b >= lim && (ULONG)b < 0x00E00000UL) return 0;
    if ((ULONG)a >= 0x01000000UL || (b && (ULONG)b >= 0x01000000UL)) return 0;
    return 1;
}

void blt_hw(const BJOB *j)
{
#ifdef __mc68000__
    if (j->hop & 1) {
        volatile UWORD *htr = (volatile UWORD *)BLT_HALFTONE;
        const UWORD *p = j->ht;
        int i;
        for (i = 0; i < 16; i++) htr[i] = p[i];
    }
    HW16(BLT_SXINC)  = j->sxinc;
    HW16(BLT_SYINC)  = j->syinc;
    HW32(BLT_SADDR)  = (ULONG)j->src;
    HW16(BLT_EM1)    = j->em1;
    HW16(BLT_EM2)    = j->em2;
    HW16(BLT_EM3)    = j->em3;
    HW16(BLT_DXINC)  = j->dxinc;
    HW16(BLT_DYINC)  = j->dyinc;
    HW32(BLT_DADDR)  = (ULONG)j->dst;
    HW16(BLT_XCOUNT) = j->xcount;
    HW16(BLT_YCOUNT) = j->ycount;
    HW8(BLT_HOP)     = j->hop;
    HW8(BLT_OP)      = j->op;
    HW8(BLT_SKEW)    = j->skew;
    /* start in shared (non-HOG) mode, then keep restarting it: each BSET
     * re-triggers the chip, so the CPU only gets the bus for the time
     * needed to service interrupts.                                      */
    HW8(BLT_LINE)    = 0x80 | (j->line & 15);
    __asm__ volatile (
        "1:\tbset.b #7,0xFFFF8A3C\n\t"
        "nop\n\t"
        "bne.s 1b"
        : : : "cc", "memory");
    cache_flush_data();         /* Falcon: the 68030 must not keep stale data */
#else
    blt_sw(j);
#endif
}

void blt_run(const BJOB *j)
{
    /* no BLiTTER while dragged screens are shown: its bus hogging would
     * delay the Timer B interrupt that switches between them */
    if (g_blit_on && !g_split && blt_hw_ok(j->dst, (j->hop & 2) ? j->src : NULL)
        && tas_try(&blit_lock)) {
        blt_hw(j);
        tas_release(&blit_lock);
    } else {
        blt_sw(j);
    }
}
