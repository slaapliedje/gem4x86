#!/usr/bin/env python3
# XGEM - Copyright (C) 2026 Francis C Bullen
# SPDX-License-Identifier: GPL-2.0-or-later
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation; either version 2 of the License, or (at your
# option) any later version.  It is distributed WITHOUT ANY WARRANTY; see
# the file COPYING for details.
"""Builds BOOTC.PRG (hand-assembled 68000, no relocations). See bootc.S."""
import struct, sys
code = []; labels = {}; fix = []
def w(*ws): code.extend(ws)
def here(): return len(code) * 2
def lab(n): labels[n] = here()
def rel16(n): fix.append((len(code), n)); code.append(0)   # disp from this word
lab('start')
w(0x2A6F, 0x0004)                 # movea.l 4(sp),a5
w(0x487A); rel16('setboot')       # pea setboot(pc)
w(0x3F3C, 38, 0x4E4E, 0x5C8F)     # move.w #38,-(sp); trap #14; addq.l #6,sp
w(0x4A40)                         # tst.w d0
w(0x6700); rel16('nodrive')       # beq.w nodrive
w(0x3F3C, 2, 0x3F3C, 14, 0x4E41, 0x588F)  # Dsetdrv(2)
w(0x202D, 36)                     # move.l 36(a5),d0   p_parent
w(0x6700); rel16('prt')           # beq.w prt
w(0x2040)                         # movea.l d0,a0
w(0x117C, 2, 0x37)                # move.b #2,$37(a0)  p_curdrv
lab('prt')
w(0x487A); rel16('msg')           # pea msg(pc)
w(0x3F3C, 9, 0x4E41, 0x5C8F)      # Cconws
lab('nodrive')
w(0x4267, 0x4E41)                 # clr.w -(sp); trap #1  (Pterm0)
lab('setboot')
w(0x7000)                         # moveq #0,d0
w(0x2238, 0x04C2)                 # move.l $4c2.w,d1   _drvbits
w(0x0801, 2)                      # btst #2,d1
w(0x6708)                         # beq.s nod (+8: skips 3+1 words)
w(0x31FC, 2, 0x0446)              # move.w #2,$446.w   _bootdev
w(0x7001)                         # moveq #1,d0
lab('nod')
w(0x4E75)                         # rts
lab('msg')
for idx, n in fix: code[idx] = (labels[n] - idx * 2) & 0xFFFF
assert labels['nod'] - (labels['setboot'] + 12) == 8
text = b''.join(struct.pack('>H', x) for x in code) + b'BOOTC: boot drive set to C:\r\n\0'
if len(text) & 1: text += b'\0'
hdr = struct.pack('>H6lH', 0x601A, len(text), 0, 0, 0, 0, 0, 0)   # 28-byte header, no symbols
prg = hdr + text + struct.pack('>l', 0)   # empty fixup table
open(sys.argv[1] if len(sys.argv) > 1 else 'BOOTC.PRG', 'wb').write(prg)
