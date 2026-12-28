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
/* BOOTC.PRG - AUTO-folder helper: make C: the boot drive before MiNT runs.
 * Under Hatari with a GEMDOS-emulated drive at 4 MB, TOS hands MiNT A: as
 * the boot drive, so MiNT never finds C:\MULTITOS\MINT.CNF and exits -34.
 * Does nothing if there is no drive C:.  Position independent, no relocs.
 */
	.text
	.globl	_start
_start:
	move.l	(4,%sp),%a5		/* our basepage */
	pea	(setboot,%pc)
	move.w	#38,-(%sp)		/* Supexec */
	trap	#14
	addq.l	#6,%sp
	tst.w	%d0
	beq	nodrive
	move.w	#2,-(%sp)
	move.w	#14,-(%sp)		/* Dsetdrv(2) */
	trap	#1
	addq.l	#4,%sp
	move.l	(36,%a5),%d0		/* p_parent */
	beq	prt
	move.l	%d0,%a0
	move.b	#2,(0x37,%a0)		/* parent's current drive (p_curdrv) */
prt:	pea	(msg,%pc)
	move.w	#9,-(%sp)		/* Cconws */
	trap	#1
	addq.l	#6,%sp
nodrive:
	clr.w	-(%sp)			/* Pterm0 */
	trap	#1

setboot:				/* supervisor: d0 = 1 if C: exists */
	moveq	#0,%d0
	move.l	0x4c2,%d1		/* _drvbits */
	btst	#2,%d1
	beq	nod
	move.w	#2,0x446		/* _bootdev = C: */
	moveq	#1,%d0
nod:	rts

msg:	.ascii	"BOOTC: boot drive set to C:\r\n\0"
	.p2align 1
