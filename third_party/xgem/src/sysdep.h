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
 * sysdep.h - system glue: OS bindings, hardware registers, atomic locks.
 *
 * On the target this pulls in MiNTLib's <osbind.h>/<mintbind.h>, whose
 * bindings are inline traps with no library state, so they are safe to
 * use from AES code running in any client's context.  On a development
 * host (no __mc68000__) the hoststub/ headers are used so the whole tree
 * can be syntax-checked with a native compiler.
 */
#ifndef SYSDEP_H
#define SYSDEP_H

#include <osbind.h>
#include <mintbind.h>
#include "gemdefs.h"

#ifndef NULL
#define NULL ((void *)0)
#endif



/* ---------------------------------------------------------- hardware */
#define HW8(a)   (*(volatile unsigned char  *)(a))
#define HW16(a)  (*(volatile unsigned short *)(a))
#define HW32(a)  (*(volatile unsigned long  *)(a))

#define VID_BASEHI   0xFFFF8201UL
#define VID_BASEMID  0xFFFF8203UL
#define VID_BASELO   0xFFFF820DUL   /* STE */
#define VID_LINEWID  0xFFFF820FUL   /* STE: extra words per line */
#define VID_PALETTE  0xFFFF8240UL
#define VID_SHIFTMD  0xFFFF8260UL
#define VID_HSCROLL  0xFFFF8265UL   /* STE */
#define MFP_GPIP     0xFFFFFA01UL   /* bit 7 = 0 -> mono monitor */
#define MFP_IERA     0xFFFFFA07UL
#define MFP_IPRA     0xFFFFFA0BUL
#define MFP_ISRA     0xFFFFFA0FUL
#define MFP_IMRA     0xFFFFFA13UL
#define MFP_TBCR     0xFFFFFA1BUL   /* Timer B control: 8 = event count (display lines) */
#define MFP_TBDR     0xFFFFFA21UL
#define VEC_TIMERB   0x00000120UL
#define VEC_VBL      0x00000070UL
#define VID_CNTHI    0xFFFF8205UL   /* video address counter (writable on the STe) */
#define VID_CNTMID   0xFFFF8207UL
#define VID_CNTLO    0xFFFF8209UL

#define BLT_HALFTONE 0xFFFF8A00UL
#define BLT_SXINC    0xFFFF8A20UL
#define BLT_SYINC    0xFFFF8A22UL
#define BLT_SADDR    0xFFFF8A24UL
#define BLT_EM1      0xFFFF8A28UL
#define BLT_EM2      0xFFFF8A2AUL
#define BLT_EM3      0xFFFF8A2CUL
#define BLT_DXINC    0xFFFF8A2EUL
#define BLT_DYINC    0xFFFF8A30UL
#define BLT_DADDR    0xFFFF8A32UL
#define BLT_XCOUNT   0xFFFF8A36UL
#define BLT_YCOUNT   0xFFFF8A38UL
#define BLT_HOP      0xFFFF8A3AUL
#define BLT_OP       0xFFFF8A3BUL
#define BLT_LINE     0xFFFF8A3CUL
#define BLT_SKEW     0xFFFF8A3DUL

/* TT shifter */
#define TT_SHIFTMD   0xFFFF8262UL   /* word: bits 8-10 mode, 0-3 bank   */
#define TT_PALETTE   0xFFFF8400UL   /* 256 words, 0RGB 4 bits per gun   */
/* Falcon VIDEL */
#define VDL_SYNC     0xFFFF820AUL
#define VDL_OFFSET   0xFFFF820EUL
#define VDL_WRAP     0xFFFF8210UL
#define VDL_STSHIFT  0xFFFF8260UL
#define VDL_SPSHIFT  0xFFFF8266UL
#define VDL_HHT      0xFFFF8282UL   /* ..FF828C: hht hbb hbe hdb hde hss */
#define VDL_VFT      0xFFFF82A2UL   /* ..FF82AC: vft vbb vbe vdb vde vss */
#define VDL_VCO      0xFFFF82C0UL
#define VDL_VCTL     0xFFFF82C2UL
#define FAL_PALETTE  0xFFFF9800UL   /* 256 longs, RRRRRR00 GGGGGG00 00000000 BBBBBB00 */

#define SYS_HZ200    0x000004BAUL
#define SYS_VBLQUEUE 0x00000456UL
#define SYS_NVBLS    0x00000454UL
#define SYS_COOKIES  0x000005A0UL

/* ------------------------------------------------- atomic test-and-set */
/* Returns 1 if the lock was free and is now ours.  TAS is indivisible on
 * the ST bus, so this is safe against interrupts and other processes.   */
static inline int tas_try(volatile char *lock)
{
#ifdef __mc68000__
    char was;
    __asm__ volatile ("tas %1\n\tsmi %0" : "=d"(was), "+m"(*lock) : : "cc");
    return was == 0;
#elif defined(__i386__) || defined(__x86_64__)
    char was = (char)0x80;
    __asm__ volatile ("xchgb %0,%1" : "+q"(was), "+m"(*lock) : : "memory");
    return was == 0;
#elif defined(__arm__)
    unsigned int was, busy;
    do __asm__ volatile ("ldrexb %0,[%2]\n\tstrexb %1,%3,[%2]"
                         : "=&r"(was), "=&r"(busy) : "r"(lock), "r"(0x80u) : "memory");
    while (busy);
    __asm__ volatile ("dmb" : : : "memory");
    return was == 0;
#else
    if (*lock) return 0;
    *lock = (char)0x80;
    return 1;
#endif
}
static inline void tas_release(volatile char *lock)
{
#ifdef __arm__
    __asm__ volatile ("dmb" : : : "memory");
#endif
    *lock = 0;
}

/* Interrupt mask helpers for the very few places that need them. */
static inline unsigned short irq_off(void)
{
#ifdef __mc68000__
    unsigned short sr;
    __asm__ volatile ("move.w %%sr,%0\n\tor.w #0x0700,%%sr" : "=d"(sr) : : "cc");
    return sr;
#else
    return 0;
#endif
}
static inline void irq_restore(unsigned short sr)
{
#ifdef __mc68000__
    __asm__ volatile ("move.w %0,%%sr" : : "d"(sr) : "cc");
#else
    (void)sr;
#endif
}

/* XBIOS calls MiNTLib may not bind (Falcon), as inline traps */
static inline long xbios_w(short op, short a)
{
#ifdef __mc68000__
    register long r __asm__("d0");
    __asm__ volatile ("move.w %2,-(%%sp)\n\tmove.w %1,-(%%sp)\n\ttrap #14\n\taddq.l #4,%%sp"
                      : "=r"(r) : "d"(op), "d"(a) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
    return r;
#else
    (void)op; (void)a;
    return 0;
#endif
}
static inline long xbios_v(short op)
{
#ifdef __mc68000__
    register long r __asm__("d0");
    __asm__ volatile ("move.w %1,-(%%sp)\n\ttrap #14\n\taddq.l #2,%%sp"
                      : "=r"(r) : "d"(op) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
    return r;
#else
    (void)op;
    return 0;
#endif
}
#define VsetModeX(m)  ((short)xbios_w(88, (short)(m)))   /* -1: query */
#define MontypeX()    ((short)xbios_v(89))

/* 68030 data cache: the BLiTTER writes memory behind its back (Falcon) */
static inline void cache_flush_data(void)
{
#if defined(__mc68000__) && defined(XGEM_FALCON)
    unsigned long c;
    __asm__ volatile ("movec %%cacr,%0\n\tor.w #0x0800,%0\n\tmovec %0,%%cacr" : "=d"(c) : : "memory");
#endif
}

/* GEMDOS memory flags */
#define MX_STRAM  0
#define MX_TTRAM  1
#define MX_PREFST 2
#define MX_PREFTT 3
#define MX_GLOBAL 0x20

#endif
