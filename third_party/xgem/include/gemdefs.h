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
 * gemdefs.h - GEM data structures and constants shared by the XGEM AES,
 * the XGEM VDI and XDESK.  Layouts match the Atari GEM binding exactly
 * (16-bit words, big-endian, 32-bit pointers) so existing applications
 * and resource files work unchanged.
 */
#ifndef GEMDEFS_H
#define GEMDEFS_H

typedef short          WORD;
typedef unsigned short UWORD;
typedef long           LONG;
typedef unsigned long  ULONG;
typedef unsigned char  UBYTE;

/* gem4x86 has the 68000's layout: nothing aligned to more than 2 bytes */
#if defined(__i386__) || defined(__x86_64__)
#pragma pack(push, 2)
#endif

/* ---------------------------------------------------------------- AES */

typedef struct {
    WORD  ob_next, ob_head, ob_tail;
    UWORD ob_type, ob_flags, ob_state;
    LONG  ob_spec;
    WORD  ob_x, ob_y, ob_width, ob_height;
} OBJECT;

typedef struct {
    char *te_ptext, *te_ptmplt, *te_pvalid;
    WORD  te_font, te_fontid, te_just, te_color, te_fontsize;
    WORD  te_thickness, te_txtlen, te_tmplen;
} TEDINFO;

typedef struct {
    WORD *ib_pmask, *ib_pdata;
    char *ib_ptext;
    WORD  ib_char, ib_xchar, ib_ychar;
    WORD  ib_xicon, ib_yicon, ib_wicon, ib_hicon;
    WORD  ib_xtext, ib_ytext, ib_wtext, ib_htext;
} ICONBLK;

typedef struct cicon {
    WORD  num_planes;
    WORD *col_data, *col_mask;     /* standard format, pixel = VDI pen */
    WORD *sel_data, *sel_mask;     /* may be NULL                      */
    struct cicon *next_res;
} CICON;

typedef struct {
    ICONBLK monoblk;
    CICON  *mainlist;
} CICONBLK;

typedef struct {
    WORD *bi_pdata;
    WORD  bi_wb, bi_hl, bi_x, bi_y, bi_color;
} BITBLK;

typedef struct {
    OBJECT *pb_tree;
    WORD    pb_obj, pb_prevstate, pb_currstate;
    WORD    pb_x, pb_y, pb_w, pb_h;
    WORD    pb_xc, pb_yc, pb_wc, pb_hc;
    LONG    pb_parm;
} PARMBLK;

typedef struct {
    LONG (*ub_code)(PARMBLK *);
    LONG   ub_parm;
} USERBLK;

typedef struct { WORD g_x, g_y, g_w, g_h; } GRECT;

typedef struct {
    WORD rsh_vrsn, rsh_object, rsh_tedinfo, rsh_iconblk, rsh_bitblk;
    WORD rsh_frstr, rsh_string, rsh_imdata, rsh_frimg, rsh_trindex;
    WORD rsh_nobs, rsh_ntree, rsh_nted, rsh_nib, rsh_nbb;
    WORD rsh_nstring, rsh_nimages, rsh_rssize;
} RSHDR;

typedef struct {
    WORD *control, *global, *intin, *intout;
    void **addrin, **addrout;
} AESPB;

typedef struct {
    WORD *contrl, *intin, *ptsin, *intout, *ptsout;
} VDIPB;

/* object types */
#define G_BOX      20
#define G_TEXT     21
#define G_BOXTEXT  22
#define G_IMAGE    23
#define G_USERDEF  24
#define G_IBOX     25
#define G_BUTTON   26
#define G_BOXCHAR  27
#define G_STRING   28
#define G_FTEXT    29
#define G_FBOXTEXT 30
#define G_ICON     31
#define G_TITLE    32
#define G_CICON    33

/* object flags */
#define OF_SELECTABLE 0x0001
#define OF_DEFAULT    0x0002
#define OF_EXIT       0x0004
#define OF_EDITABLE   0x0008
#define OF_RBUTTON    0x0010
#define OF_LASTOB     0x0020
#define OF_TOUCHEXIT  0x0040
#define OF_HIDETREE   0x0080
#define OF_INDIRECT   0x0100
#define OF_FL3DIND    0x0200   /* AES 4 3D indicator  */
#define OF_FL3DBAK    0x0400   /* AES 4 3D background */
#define OF_FL3DACT    0x0600   /* AES 4 3D activator  */
#define OF_FL3DMASK   0x0600

/* object states */
#define OS_SELECTED   0x0001
#define OS_CROSSED    0x0002
#define OS_CHECKED    0x0004
#define OS_DISABLED   0x0008
#define OS_OUTLINED   0x0010
#define OS_SHADOWED   0x0020

#define NIL  (-1)
#define ROOT 0
#define MAX_DEPTH 8

/* events */
#define MU_KEYBD  0x0001
#define MU_BUTTON 0x0002
#define MU_M1     0x0004
#define MU_M2     0x0008
#define MU_MESAG  0x0010
#define MU_TIMER  0x0020

/* messages */
#define MN_SELECTED  10
#define WM_REDRAW    20
#define WM_TOPPED    21
#define WM_CLOSED    22
#define WM_FULLED    23
#define WM_ARROWED   24
#define WM_HSLID     25
#define WM_VSLID     26
#define WM_SIZED     27
#define WM_MOVED     28
#define WM_NEWTOP    29
#define WM_UNTOPPED  30
#define WM_ONTOP     31
#define WM_BOTTOMED  33
#define WM_ICONIFY   34
#define WM_UNICONIFY 35
#define WM_ALLICONIFY 36
#define AC_OPEN      40
#define AC_CLOSE     41
#define AP_TERM      50
#define AP_TFAIL     51
#define AP_RESCHG    57
#define SHUT_COMPLETED 60
#define CH_EXIT      90
#define WS_CHANGED   0x5853   /* XGEM: 'XS' workspace switched (msg[3]=new ws) */

#define WA_UPPAGE 0
#define WA_DNPAGE 1
#define WA_UPLINE 2
#define WA_DNLINE 3
#define WA_LFPAGE 4
#define WA_RTPAGE 5
#define WA_LFLINE 6
#define WA_RTLINE 7

/* window components */
#define NAME    0x0001
#define CLOSER  0x0002
#define FULLER  0x0004
#define MOVER   0x0008
#define INFO    0x0010
#define SIZER   0x0020
#define UPARROW 0x0040
#define DNARROW 0x0080
#define VSLIDE  0x0100
#define LFARROW 0x0200
#define RTARROW 0x0400
#define HSLIDE  0x0800
#define SMALLER 0x4000          /* AES 4.1 iconifier */

/* wind_get / wind_set fields */
#define WF_KIND       1
#define WF_NAME       2
#define WF_INFO       3
#define WF_WORKXYWH   4
#define WF_CURRXYWH   5
#define WF_PREVXYWH   6
#define WF_FULLXYWH   7
#define WF_HSLIDE     8
#define WF_VSLIDE     9
#define WF_TOP       10
#define WF_FIRSTXYWH 11
#define WF_NEXTXYWH  12
#define WF_NEWDESK   14
#define WF_HSLSIZE   15
#define WF_VSLSIZE   16
#define WF_SCREEN    17
#define WF_COLOR     18
#define WF_DCOLOR    19
#define WF_OWNER     20
#define WF_BEVENT    24
#define WF_BOTTOM    25
#define WF_ICONIFY   26
#define WF_UNICONIFY 27
#define WF_UNICONIFYXYWH 28

#define END_UPDATE 0
#define BEG_UPDATE 1
#define END_MCTRL  2
#define BEG_MCTRL  3
#define NO_BLOCK   0x0100

/* graf_mouse */
#define ARROW       0
#define TEXT_CRSR   1
#define BUSYBEE     2
#define POINT_HAND  3
#define FLAT_HAND   4
#define THIN_CROSS  5
#define THICK_CROSS 6
#define OUTLN_CROSS 7
#define USER_DEF  255
#define M_OFF     256
#define M_ON      257
#define M_SAVE    258
#define M_LAST    259
#define M_RESTORE 260

typedef struct {
    WORD mf_xhot, mf_yhot, mf_nplanes, mf_fg, mf_bg;
    UWORD mf_mask[16], mf_data[16];
} MFORM;

/* ---------------------------------------------------------------- VDI */

typedef struct {
    void *fd_addr;
    WORD  fd_w, fd_h, fd_wdwidth, fd_stand, fd_nplanes;
    WORD  fd_r1, fd_r2, fd_r3;
} MFDB;

#define MD_REPLACE 1
#define MD_TRANS   2
#define MD_XOR     3
#define MD_ERASE   4

#define FIS_HOLLOW  0
#define FIS_SOLID   1
#define FIS_PATTERN 2
#define FIS_HATCH   3
#define FIS_USER    4

#define TXT_THICKENED  0x01
#define TXT_LIGHT      0x02
#define TXT_SKEWED     0x04
#define TXT_UNDERLINED 0x08

/* GEM bitmap font header (also used for GDOS .FNT files) */
typedef struct fonthdr {
    WORD  font_id, point;
    char  name[32];
    UWORD first_ade, last_ade;
    UWORD top, ascent, half, descent, bottom;
    UWORD max_char_width, max_cell_width;
    UWORD left_offset, right_offset;
    UWORD thicken, ul_size;
    UWORD lighten, skew;
    UWORD flags;
    UWORD *hor_table;          /* horizontal offsets (unused here)      */
    UWORD *off_table;          /* last-first+2 column offsets           */
    UWORD *dat_table;          /* the font form, form_width bytes/line  */
    UWORD form_width, form_height;
    struct fonthdr *next_font;
} FONTHDR;

#define FONTF_SYSTEM  0x0001
#define FONTF_HORTAB  0x0002
#define FONTF_MOTOROLA 0x0004
#define FONTF_MONO    0x0008

/* GEMDOS disk transfer area.  Declared here with the raw GEMDOS layout
 * because MiNTLib versions disagree on _DTA's member names
 * (d_fname/d_attrib vs dta_name/dta_attribute). */
typedef struct {
    char           reserved[21];
    unsigned char  attrib;
    unsigned short time, date;
    long           length;
    char           name[14];
} XDTA;
#define XFgetdta()   ((XDTA *)Fgetdta())
#define XFsetdta(p)  Fsetdta((void *)(p))

#if defined(__i386__) || defined(__x86_64__)
#pragma pack(pop)
#endif

#endif
