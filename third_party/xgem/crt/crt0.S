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
 * crt0.S - minimal start-up for XGEM.PRG, XDESK.APP and LAUNCH.PRG.
 *
 * Replaces the MiNTLib start-up code, which pulled ~100 KB of library into
 * every program and decided by itself how much of the TPA to keep.  Here
 * the TPA is shrunk to exactly text + data + bss (the stack is an array in
 * the bss, sized per program with CRT_STACK()), so a program never holds
 * more memory than it was linked with.
 */
#ifdef __ELF__
#define C(x) x
#else
#define C(x) _##x
#endif

        .text
        .globl  _start
        .globl  start
_start:
start:
        move.l  4(%sp),%a0              /* basepage */
        move.l  %a0,C(_crt_basepage)
        move.l  12(%a0),%d0             /* p_tlen */
        add.l   20(%a0),%d0             /* p_dlen */
        add.l   28(%a0),%d0             /* p_blen (includes the stack) */
        add.l   #256,%d0                /* the basepage itself */
        lea     C(_crt_stack),%a1       /* switch to our own stack first */
        add.l   C(_crt_stksize),%a1
        move.l  %a1,%sp
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        clr.w   -(%sp)
        move.w  #0x4a,-(%sp)            /* Mshrink(0, basepage, size) */
        trap    #1
        lea     12(%sp),%sp
        jsr     C(_crt_main)
        move.w  %d0,-(%sp)
        move.w  #0x4c,-(%sp)            /* Pterm(rc) */
        trap    #1
