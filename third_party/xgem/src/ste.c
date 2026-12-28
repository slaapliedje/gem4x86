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
 * ste.c - extra STe / Mega STe hardware used by XGEM when present.
 *
 *   - DMA sound (STe, TT, Falcon): short 8-bit chimes for alerts and a
 *     click on workspace switches, played by the DMA sound chip with no CPU involvement
 *     (falls back to the YM2149 bell, Bconout(2,7), on a plain ST);
 *   - Microwire/LMC1992: sets master volume, flat tone, and mixes the
 *     YM in so both sound sources are audible;
 *   - Mega STe: 16 MHz CPU clock and the 16K cache (XGEM.CNF "cpu=16").
 *
 * The STe video features (12-bit palette, word-aligned screen base, line
 * offset + fine scroll panning) live in vdi_scr.c.
 */
#include "vdi.h"
#include "ste.h"

#define SND_CTRL    0xFFFF8900UL
#define SND_STARTHI 0xFFFF8903UL
#define SND_STARTMI 0xFFFF8905UL
#define SND_STARTLO 0xFFFF8907UL
#define SND_ENDHI   0xFFFF890FUL
#define SND_ENDMI   0xFFFF8911UL
#define SND_ENDLO   0xFFFF8913UL
#define SND_MODE    0xFFFF8920UL
#define MW_DATA     0xFFFF8922UL
#define MW_MASK     0xFFFF8924UL
#define MSTE_SPEED  0xFFFF8E21UL

#define RATE        25033L
#define DING_LEN    4000L        /* ~160 ms */
#define CLICK_LEN   500L         /*  ~20 ms */

static signed char *snd_mem;
static signed char *snd_ding, *snd_click;
static volatile const signed char *play_start, *play_end;
static WORD sound_ok;
WORD g_ste_sound_on = 1;

static const signed char sine32[32] = {
    0, 24, 48, 70, 90, 106, 117, 125, 127, 125, 117, 106, 90, 70, 48, 24,
    0,-24,-48,-70,-90,-106,-117,-125,-127,-125,-117,-106,-90,-70,-48,-24
};

static void microwire(UWORD cmd)
{
    int guard = 2000;
    HW16(MW_MASK) = 0x07FF;
    HW16(MW_DATA) = cmd;
    while (HW16(MW_MASK) != 0x07FF && --guard) ;    /* wait for the shift-out */
}

static long ste_super_init(void)
{
    if (g_hw.mach == MACH_FALCON) {      /* no LMC1992 on the Falcon */
        HW16(SND_CTRL) = 0;
        HW16(SND_MODE) = 0x0080 | 2;
        return 0;
    }
    microwire(0x4C0 | 34);       /* master volume -12 dB of 40 steps     */
    microwire(0x540 | 20);       /* left  0 dB                           */
    microwire(0x500 | 20);       /* right 0 dB                           */
    microwire(0x440 | 6);        /* bass flat                            */
    microwire(0x480 | 6);        /* treble flat                          */
    microwire(0x401);            /* mix: YM2149 + DMA                    */
    HW16(SND_CTRL) = 0;
    HW16(SND_MODE) = 0x0080 | 2; /* mono, 25 kHz                         */
    return 0;
}

static long ste_super_play(void)
{
    ULONG s = (ULONG)play_start, e = (ULONG)play_end;
    HW16(SND_CTRL) = 0;
    HW8(SND_STARTHI) = (UBYTE)(s >> 16); HW8(SND_STARTMI) = (UBYTE)(s >> 8); HW8(SND_STARTLO) = (UBYTE)s;
    HW8(SND_ENDHI) = (UBYTE)(e >> 16);   HW8(SND_ENDMI) = (UBYTE)(e >> 8);   HW8(SND_ENDLO) = (UBYTE)e;
    HW16(SND_MODE) = 0x0080 | 2;
    HW16(SND_CTRL) = 1;          /* play once */
    return 0;
}

static long mste_super_speed(void)
{
    HW8(MSTE_SPEED) = 0x03;      /* 16 MHz + cache */
    return 0;
}

/* Called once by the server (user mode) after vdi_init(). */
void ste_init(int cpu16)
{
    long i;
    if (g_hw.is_megaste && cpu16) Supexec(mste_super_speed);
    /* STe-style DMA sound: STe, Mega STe, TT and Falcon */
    if (!g_hw.is_ste && g_hw.mach != MACH_TT && g_hw.mach != MACH_FALCON) return;

    snd_mem = Mxalloc(DING_LEN + CLICK_LEN + 4, MX_STRAM | MX_GLOBAL);
    if ((long)snd_mem <= 0) snd_mem = Mxalloc(DING_LEN + CLICK_LEN + 4, MX_STRAM);
    if ((long)snd_mem <= 0) return;
    snd_ding = (signed char *)(((long)snd_mem + 1) & ~1L);   /* DMA wants even addresses */
    snd_click = snd_ding + DING_LEN;

    for (i = 0; i < DING_LEN; i++) {              /* two partials, linear decay */
        long env = (DING_LEN - i) * 100 / DING_LEN;
        long v = (sine32[i & 31] * 2 + sine32[(i * 3 / 2) & 31]) * env / 300;
        snd_ding[i] = (signed char)v;
    }
    for (i = 0; i < CLICK_LEN; i++) {
        long env = (CLICK_LEN - i) * 100 / CLICK_LEN;
        snd_click[i] = (signed char)(((i & 8) ? 90 : -90) * env / 100);
    }
    Supexec(ste_super_init);
    sound_ok = 1;
}

void ste_sound(WORD which)
{
    if (!g_ste_sound_on) return;
    if (!sound_ok) {
        if (which == STE_SND_ALERT) Bconout(2, 7);
        return;
    }
    if (which == STE_SND_ALERT) { play_start = snd_ding;  play_end = snd_ding + DING_LEN; }
    else                        { play_start = snd_click; play_end = snd_click + CLICK_LEN; }
    Supexec(ste_super_play);
}
