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
 * traps.S - XGEM exception entry points (68000, GAS syntax).
 *
 * trap #2  d0 = $C8  AES   -> trampolined to USER MODE in the caller's
 *                             own process, so a long AES call (form_do,
 *                             evnt_multi, a window drag) is preemptible
 *                             and other processes keep running;
 *          d0 = $C9  appl_yield, same path;
 *          d0 = $73  VDI   -> run in supervisor on the caller's kernel
 *                             stack (needed for the BLiTTER registers);
 *          other     -> previous handler.
 * trap #14 Physbase/Logbase/Getrez/Setpalette/Setcolor (and on the TT and
 *          Falcon builds Eset../Egetshift, VsetMode, VsetRGB/VgetRGB)
 *          -> user-mode hook so GEM programs see their own workspace's
 *          screen and palette.
 *
 * The trampoline: rewrite the exception frame's PC to aes_user and push
 * the real return address + arguments on the USER stack, then RTE.  The
 * AES then runs as ordinary user code of the calling process and finally
 * RTSes straight back to the instruction after the TRAP.
 */

#ifdef __ELF__
#define C(x) x
#else
#define C(x) _##x
#endif

        .text
        .globl  C(xgem_trap2)
        .globl  C(xgem_trap14)
        .globl  C(xgem_mousevec)
        .globl  C(xgem_vbl)
        .globl  C(asm_call_vector)
        .globl  C(old_trap2)
        .globl  C(old_trap14)
        .globl  C(old_mousevec)

/* ------------------------------------------------------------ trap #2 */
        .long   0x58425241              /* 'XBRA' */
        .long   0x5847454D              /* 'XGEM' */
C(old_trap2):
        .long   0
C(xgem_trap2):
        cmp.w   #0xC8,%d0
        beq.s   aes_call
        cmp.w   #0xC9,%d0
        beq.s   aes_call
        cmp.w   #0x73,%d0
        beq.s   vdi_call
        move.l  C(old_trap2),-(%sp)
        rts

vdi_call:
        movem.l %d0-%d2/%a0-%a2,-(%sp)
        move.l  %d1,-(%sp)
        jsr     C(vdi_dispatch)
        addq.l  #4,%sp
        movem.l (%sp)+,%d0-%d2/%a0-%a2
        rte

aes_call:
        btst    #5,(%sp)                /* called from supervisor mode? */
        bne.s   aes_super
        move.l  %a0,-(%sp)
        move.l  %usp,%a0
        move.l  6(%sp),-(%a0)           /* real return PC  -> user stack */
        move.l  %d1,-(%a0)              /* AESPB *                       */
        ext.l   %d0
        move.l  %d0,-(%a0)              /* opcode $C8/$C9                */
        move.l  %a0,%usp
        move.l  #aes_user,6(%sp)        /* return into the trampoline    */
        move.l  (%sp)+,%a0
        rte

aes_user:                               /* USER MODE, caller's process   */
        movem.l %d1-%d2/%a0-%a2,-(%sp)  /* 20 bytes                      */
        move.l  24(%sp),-(%sp)          /* pb                            */
        move.l  24(%sp),-(%sp)          /* opcode                        */
        jsr     C(aes_entry)
        addq.l  #8,%sp
        movem.l (%sp)+,%d1-%d2/%a0-%a2
        addq.l  #8,%sp                  /* drop opcode + pb              */
        rts                             /* to the instruction after TRAP */

aes_super:
        movem.l %d0-%d2/%a0-%a2,-(%sp)
        move.l  %d1,-(%sp)
        ext.l   %d0
        move.l  %d0,-(%sp)
        jsr     C(aes_entry)
        addq.l  #8,%sp
        movem.l (%sp)+,%d0-%d2/%a0-%a2
        rte

/* ----------------------------------------------------------- trap #14 */
        .long   0x58425241
        .long   0x5847454D
C(old_trap14):
        .long   0
C(xgem_trap14):
        btst    #5,(%sp)
        bne.s   x14_chain
        move.l  %a0,-(%sp)
        move.l  %usp,%a0
        cmp.w   #2,(%a0)                /* Physbase   */
        beq.s   x14_hook
        cmp.w   #3,(%a0)                /* Logbase    */
        beq.s   x14_hook
        cmp.w   #4,(%a0)                /* Getrez     */
        beq.s   x14_hook
        cmp.w   #6,(%a0)                /* Setpalette */
        beq.s   x14_hook
        cmp.w   #7,(%a0)                /* Setcolor   */
        beq.s   x14_hook
#if defined(XGEM_TT) || defined(XGEM_FALCON)
        tst.b   C(g_xb_bypass)          /* XGEM's own VsetMode */
        bne.s   x14_pass
        cmp.w   #80,(%a0)               /* TT: EsetShift..EsetSmear (80-87) */
        blo.s   x14_pass
        cmp.w   #88,(%a0)               /* Falcon: VsetMode (88) */
        bls.s   x14_hook
        cmp.w   #93,(%a0)               /* VsetRGB */
        beq.s   x14_hook
        cmp.w   #94,(%a0)               /* VgetRGB */
        beq.s   x14_hook
x14_pass:
#endif
        move.l  (%sp)+,%a0
x14_chain:
        move.l  C(old_trap14),-(%sp)
        rts
x14_hook:
        move.l  6(%sp),-(%a0)           /* real return PC */
        move.l  %a0,%usp
        move.l  #x14_user,6(%sp)
        move.l  (%sp)+,%a0
        rte
x14_user:                               /* (sp)=ret, 4(sp)=opcode, args  */
        movem.l %d1-%d2/%a0-%a2,-(%sp)
        pea     24(%sp)
        jsr     C(xbios_hook)           /* long xbios_hook(short *args)  */
        addq.l  #4,%sp
        movem.l (%sp)+,%d1-%d2/%a0-%a2
        rts

/* -------------------------------------------------- IKBD mouse vector */
        .long   0x58425241
        .long   0x5847454D
C(old_mousevec):
        .long   0
C(xgem_mousevec):                       /* a0 -> 3-byte relative packet  */
        movem.l %d0-%d2/%a0-%a2,-(%sp)
        move.l  %a0,-(%sp)
        jsr     C(scr_mouse_packet)
        addq.l  #4,%sp
        movem.l (%sp)+,%d0-%d2/%a0-%a2
        rts

/* ----------------------------------------------------- VBL queue slot */
C(xgem_vbl):
        movem.l %d0-%d2/%a0-%a2,-(%sp)
        jsr     C(scr_vbl)
        movem.l (%sp)+,%d0-%d2/%a0-%a2
        rts

/* ------------------------------------------- Timer B: dragged screens (STe)
 * The display is a list of bands (vdi_scr.c, TBAND: 44 bytes each), one
 * per visible run of a screen.  The hardware VBL (vector $70, ahead of
 * TOS) takes the list scr_vbl published, sets band 0 up during the
 * vertical blank - base registers and counter, mode, line offset, scroll,
 * palette - and arms Timer B for band 1.  Each band boundary then gets one
 * interrupt, asked for TB_LEAD lines early because MiNT's 200 Hz timer and
 * the keyboard handler share level 6 and can hold it off for lines.  It
 * polls the video counter until the band above has fetched its last word
 * and at once - the border is ~190 cycles - writes the counter, then mode,
 * offset, scroll and palette, and arms the timer for the next band.  Re-armed every frame, it can
 * never drift out of step.
 *   TBAND: 0 target.l  4 cnt.l (lo<<16|hi<<8|mid)  8 mode  9 lw  10 hs
 *          11 count  12 pal[16]                                      */
#define TB_LEAD 12
#define TBAND_SZ 44
#ifdef XGEM_DRAG
        .globl  C(xgem_timerb)
        .globl  C(xgem_vblhw)
        .globl  C(old_vblvec)
        .long   0x58425241
        .long   0x5847454D
C(old_vblvec):
        .long   0
C(xgem_vblhw):
        tst.b   C(g_tb_armed)
        beq     vh_chain
        movem.l %d0-%d7/%a0-%a1,-(%sp)
        move.b  #0,0xfffffa1b.w         /* stop Timer B */
        move.b  #0xfe,0xfffffa0b.w      /* and drop a request still pending */
        move.l  C(g_bd_next),%a1        /* this frame's list */
        move.w  C(g_bd_nnext),%d0
        move.l  4(%a1),%d1              /* band 0's address */
        lea     0xffff8201.w,%a0
        movep.w %d1,0(%a0)              /* base hi/mid (this clears lo) */
        movep.w %d1,4(%a0)              /* counter hi/mid */
        swap    %d1
        move.b  %d1,0xffff820d.w        /* base lo */
        move.b  %d1,0xffff8209.w        /* counter lo */
        move.b  8(%a1),0xffff8260.w
        move.b  9(%a1),0xffff820f.w
        move.b  10(%a1),0xffff8265.w
        movem.l 12(%a1),%d1-%d7/%a0
        movem.l %d1-%d7/%a0,0xffff8240.w
        subq.w  #1,%d0
        ble.s   vh_done
        move.w  %d0,C(g_bd_left)
        lea     TBAND_SZ(%a1),%a1
        move.l  %a1,C(g_bd_ptr)
        move.b  11(%a1),0xfffffa21.w    /* stopped: loads the counter too */
        move.b  #8,0xfffffa1b.w         /* event count: display-enable ends */
vh_done:
        movem.l (%sp)+,%d0-%d7/%a0-%a1
vh_chain:
        move.l  C(old_vblvec),-(%sp)
        rts

C(xgem_timerb):
        move.b  #0,0xfffffa1b.w         /* stop Timer B */
        movem.l %d0-%d7/%a0-%a6,-(%sp)
        move.l  C(g_bd_ptr),%a0         /* the band starting here: all of */
        move.l  (%a0),%d5               /* it into registers first, the   */
        move.l  4(%a0),%d1              /* border is only ~190 cycles     */
        move.b  9(%a0),%d2
        swap    %d2
        move.b  8(%a0),%d2
        move.b  10(%a0),%d3
        movem.l 12(%a0),%d6-%d7/%a1-%a6 /* palette */
        lea     0xffff8203.w,%a0
        move.w  #(TB_LEAD+6)*512/30,%d0 /* give up after ~TB_LEAD+6 lines */
tb_poll:                                /* 30 cycles a round */
        movep.w 4(%a0),%d4              /* counter mid:lo (a carry between */
        sub.w   %d5,%d4                 /* the reads only reads low)       */
        dbpl    %d0,tb_poll             /* until counter >= target: the   */
                                        /* band above has fetched its last */
                                        /* word and the border has begun   */
        movep.w %d1,2(%a0)              /* counter hi/mid first: it must  */
        swap    %d1                     /* be in before the next line's   */
        move.b  %d1,0xffff8209.w        /* fetch, or the band is skewed   */
        move.b  %d2,0xffff8260.w        /* mode */
        swap    %d2
        move.b  %d2,0xffff820f.w        /* line offset */
        move.b  %d3,0xffff8265.w        /* scroll */
        movem.l %d6-%d7/%a1-%a6,0xffff8240.w
        subq.w  #1,C(g_bd_left)         /* arm the next band, if any */
        ble.s   tb_done
        move.l  C(g_bd_ptr),%a0
        lea     TBAND_SZ(%a0),%a0
        move.l  %a0,C(g_bd_ptr)
        move.b  11(%a0),0xfffffa21.w
        move.b  #8,0xfffffa1b.w
tb_done:
        movem.l (%sp)+,%d0-%d7/%a0-%a6
        bclr    #0,0xfffffa0f.w         /* end of interrupt (software EOI) */
        rte
#endif

/* long probe_blitter(void) - supervisor: 1 if the BLiTTER registers answer,
 * 0 if reading them bus-errors (no blitter fitted). */
        .globl  C(probe_blitter)
C(probe_blitter):
        move.w  %sr,-(%sp)
        or.w    #0x0700,%sr
        move.l  0x8.w,%a1               /* bus error vector */
        move.l  %sp,%a0
        move.l  #probe_fail,0x8.w
        moveq   #0,%d0
        tst.w   0xFFFF8A00              /* halftone RAM, word 0 */
        moveq   #1,%d0
probe_done:
        move.l  %a1,0x8.w
        move.w  (%sp)+,%sr
        rts
probe_fail:
        move.l  %a0,%sp                 /* drop the bus error frame */
        moveq   #0,%d0
        bra.s   probe_done

/* void asm_call_vector(void (*fn)(void), short d0, short d1)
 * Calls an application's vex_ vector with GEM's register conventions. */
C(asm_call_vector):
        movem.l %d2-%d7/%a2-%a6,-(%sp)  /* 44 bytes */
        move.l  48(%sp),%a0
        move.w  54(%sp),%d0
        move.w  58(%sp),%d1
        jsr     (%a0)
        movem.l (%sp)+,%d2-%d7/%a2-%a6
        rts
