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
 * xgem.h - XGEM extensions to the AES, callable by any application.
 *
 * Detect XGEM with appl_find("XGEM    ") == 0, or appl_getinfo(XGI_INFO)
 * returning 1 in out1.  All extension calls are normal trap #2 AES calls
 * with opcodes in the 180..189 range, unused by Atari and MultiTOS.
 */
#ifndef XGEM_H
#define XGEM_H

#define XGEM_VERSION     0x0100

/* extension opcodes */
#define XG_WSINFO     180   /* intin[0]=ws, addrin[0]=XG_WSDATA*         -> intout[0]=1/0 */
#define XG_WSCREATE   181   /* intin[0]=rez, [1]=w, [2]=h, [3]=launch shell -> intout[0]=ws or -1 */
#define XG_WSDELETE   182   /* intin[0]=ws (must be empty of apps)        */
#define XG_WSSWITCH   183   /* intin[0]=ws                                */
#define XG_BLITTER    184   /* intin[0]=-1 query, 0 off, 1 on -> intout[0]=state, [1]=present */
#define XG_LAUNCH     185   /* intin[0]=ws, [1]=isgem, addrin[0]=path, [1]=tail(pascal) -> pid */
#define XG_WSOFAPP    186   /* intin[0]=apid (-1 = self) -> intout[0]=ws  */
#define XG_WSLIST     187   /* -> intout[0]=front ws, intout[1]=bitmask of existing ws */
#define XG_SETPAL     188   /* intin[0]=ws, [1]=vdi pen, [2..4]=r,g,b 0..1000 */
#define XG_WSNAME     189   /* intin[0]=ws, addrin[0]=name (max 15 chars) */

#define XG_WALLPAPER  190   /* intin[0]=ws, addrin[0]=.PI1/.PI2/.PI3 path, NULL = none */

#define XGI_INFO      0x5847  /* appl_getinfo type 'XG' */
#define XGI_DESK      0x5848  /* out1: 1 = a desktop on every workspace, 0 = first only */

#define XG_MAXWS      8

/* themes (per workspace) */
#define XTH_TOS4      0     /* TOS 4.0x: 3D grey with 16 colours (default) */
#define XTH_TOS2      1     /* TOS 2.0x: flat black and white              */
#define XTH_MAGIC     2     /* MagiC                                       */
#define XTH_AMIGA13   3     /* AmigaOS 1.3 Workbench                       */
#define XTH_AMIGA20   4     /* AmigaOS 2.0 Workbench                       */
#define XTH_WIN31     5     /* Windows 3.1                                 */
#define XTH_WIN95     6     /* Windows 95/98                               */
#define XTH_CDE       7     /* CDE (Motif)                                 */
#define XTH_WMAKER    8     /* Window Maker (NeXTSTEP)                     */
#define XTH_SUNSET    9     /* Sunset: XGEM's own, warm and gradient       */
#define XTH_N         10
#define XG_THEME      191   /* intin[0]=ws, [1]=theme (-1 = query) -> intout[0]=theme */
#define XGI_THEME     0x5849  /* appl_getinfo: out1 = theme of the caller's workspace */
#define XM_THEME      0x5854  /* message to programs on a workspace whose theme changed:
                                 msg[3] = workspace, msg[4] = theme */

/* resolutions a workspace can be created in */
#define XREZ_STLOW    0     /* 320x200, 16 colours  (4 planes) */
#define XREZ_STMED    1     /* 640x200,  4 colours  (2 planes) */
#define XREZ_STHIGH   2     /* 640x400,  2 colours  (1 plane, mono monitor) */
#define XREZ_STDUO    3     /* 640x200,  2 colours  (1 plane for GEM, shown in
                               medium res on a colour monitor)             */
/* TT (the TT version of XGEM) */
#define XREZ_TTMED    4     /* 640x480,  16 colours (4 planes)             */
#define XREZ_TTHIGH   5     /* 1280x960,  2 colours (1 plane, TT mono monitor) */
#define XREZ_TTLOW    6     /* 320x480, 256 colours (8 planes)             */
/* Falcon (the Falcon version of XGEM): XREZ_FALCON | a VsetMode() mode
 * code (bits 0-2 depth 1/2/4/8/16 bit, 3 80 columns, 4 VGA, 5 PAL,
 * 6 overscan, 7 ST compatible, 8 interlace / line doubling).  The ST
 * codes 0-3 also work there, as the ST compatible modes.              */
#define XREZ_FALCON   0x1000
#define XREZ_PC       0x2000  /* the PC version: the mode at the start; + n: mode n of the card */
#define XREZ_IS_FALCON(r)  (((r) & 0xF000) == XREZ_FALCON)

/* XG_MODES: the workspace modes this machine and monitor can show.
 * intin[0] = index 0.. ; addrin[0] = char[40] for the name, or NULL
 * -> intout[0] = rez (-1 past the end), [1] = width, [2] = height,
 *    [3] = planes (16 = Falcon true colour)                           */
#define XG_MODES      192

/* XG_PREFS: read or change a setting while XGEM runs (what XGEMPREF.APP
 * uses; it also writes them to XGEM.CNF so they hold after a reboot).
 * intin[0] = XP_*, intin[1] = new value or -1 -> intout[0] = value (-1 if
 * the setting does not exist on this machine) */
#define XG_PREFS      193
#define XP_OPAQUE     0     /* 1: windows are dragged with their contents */
#define XP_ANIMATE    1     /* 1: grow/shrink boxes                        */
#define XP_SCRDRAG    2     /* 1: STe draggable screens (-1: not here)     */
#define XP_DEPTH      3     /* 1: Amiga depth gadget in title bars         */
#define XP_3D         4     /* 0 off, 1 flagged, 2 all (TOS 4 3D dialogs)  */
/* XG_CNFPATH: addrin[0] = char[128] <- the XGEM.CNF that was read */
#define XG_CNFPATH    194

/* The PC version: a program that draws in its workspace's memory itself (an ST
 * program with an ST's screen).  intin[0] = 0 ask,
 * 2 move the caller to the empty workspace intin[1] (not if it has windows, a
 * menu or the screen locked), 1 take: from then on the
 * keys that go to the workspace stay in the BIOS's buffer for this process,
 * and the menu bar is not XGEM's; both until the process ends.  A workspace
 * made for it (no desktop, nobody else there) goes with it.
 * addrin[0] = XG_RAW* (.size filled in) -> intout[0] = 1/0 */
#define XG_RAWSCREEN  195
/* The PC version: a line of text at the right of the menu bar, before the
 * workspace's name, on every workspace.  addrin[0] = text (at most 63
 * characters), NULL: none.  It goes with the program that set it. */
#define XG_STATUS     196
typedef struct {
    long  size;
    void *base;
    long  bpl;             /* bytes a line */
    short w, h, planes;
    short alone;           /* no desktop and no other program on the workspace */
    short handle;          /* the VDI's physical workstation of it */
    short ws;
} XG_RAW;

typedef struct {
    short ws;              /* index 0..XG_MAXWS-1           */
    short exists;
    short rez;             /* XREZ_*                         */
    short width, height;   /* virtual size (>= display size) */
    short disp_w, disp_h;  /* visible display size           */
    short planes;
    short napps;           /* applications on this ws        */
    short front;           /* 1 = currently displayed        */
    char  name[16];
    unsigned short palette[16];  /* hardware palette words  */
    short theme;           /* XTH_*                          */
} XG_WSDATA;

#endif
