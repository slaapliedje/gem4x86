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
 * gembind.h - small self-contained AES/VDI bindings for XDESK, including
 * the XGEM workspace extensions.  No GEMlib needed.
 */
#ifndef GEMBIND_H
#define GEMBIND_H

#include "gemdefs.h"
#include "xgem.h"

extern WORD ap_global[15];

WORD appl_init(void);
WORD appl_exit(void);
#ifdef XGEM_PC
WORD appl_write(WORD id, WORD len, const WORD *msg);
#endif
WORD appl_find(const char *name);
WORD appl_getinfo(WORD type, WORD *o1, WORD *o2, WORD *o3, WORD *o4);
WORD evnt_multi(WORD flags, WORD bclk, WORD bmsk, WORD bst,
                WORD m1f, WORD m1x, WORD m1y, WORD m1w, WORD m1h,
                WORD m2f, WORD m2x, WORD m2y, WORD m2w, WORD m2h,
                WORD *msg, long ms, WORD *mx, WORD *my, WORD *mb,
                WORD *ks, WORD *kr, WORD *br);
WORD menu_bar(OBJECT *t, WORD show);
WORD menu_icheck(OBJECT *t, WORD item, WORD on);
WORD menu_ienable(OBJECT *t, WORD item, WORD on);
WORD menu_tnormal(OBJECT *t, WORD title, WORD normal);
WORD menu_register(WORD apid, const char *name);
WORD objc_draw(OBJECT *t, WORD start, WORD depth, WORD x, WORD y, WORD w, WORD h);
WORD objc_find(OBJECT *t, WORD start, WORD depth, WORD x, WORD y);
WORD objc_offset(OBJECT *t, WORD obj, WORD *x, WORD *y);
WORD objc_change(OBJECT *t, WORD obj, WORD x, WORD y, WORD w, WORD h, WORD state, WORD redraw);
WORD form_do(OBJECT *t, WORD start);
WORD form_dial(WORD mode, WORD x1, WORD y1, WORD w1, WORD h1, WORD x2, WORD y2, WORD w2, WORD h2);
WORD form_alert(WORD def, const char *s);
WORD form_center(OBJECT *t, WORD *x, WORD *y, WORD *w, WORD *h);
WORD graf_handle(WORD *cw, WORD *ch, WORD *bw, WORD *bh);
WORD graf_mouse(WORD num, const MFORM *f);
WORD graf_mkstate(WORD *x, WORD *y, WORD *b, WORD *k);
WORD graf_rubberbox(WORD x, WORD y, WORD minw, WORD minh, WORD *w, WORD *h);
WORD graf_dragbox(WORD w, WORD h, WORD sx, WORD sy, WORD bx, WORD by, WORD bw, WORD bh, WORD *x, WORD *y);
WORD wind_create(WORD kind, WORD x, WORD y, WORD w, WORD h);
WORD wind_open(WORD h, WORD x, WORD y, WORD w, WORD hh);
WORD wind_close(WORD h);
WORD wind_delete(WORD h);
WORD wind_get(WORD h, WORD f, WORD *a, WORD *b, WORD *c, WORD *d);
WORD wind_set(WORD h, WORD f, WORD a, WORD b, WORD c, WORD d);
WORD wind_find(WORD x, WORD y);
WORD wind_update(WORD mode);
WORD wind_calc(WORD type, WORD kind, WORD x, WORD y, WORD w, WORD h, WORD *ox, WORD *oy, WORD *ow, WORD *oh);
WORD shel_write(WORD doex, WORD isgr, WORD iscr, const char *cmd, const char *tail);
WORD fsel_exinput(char *path, char *file, WORD *button, const char *title);

/* XGEM extensions */
WORD xg_wsinfo(WORD ws, XG_WSDATA *d);
WORD xg_modes(WORD i, WORD *w, WORD *h, WORD *planes, char *name);   /* -> rez, -1 at the end */
WORD xg_wscreate(WORD rez, WORD w, WORD h, WORD launch_shell);
WORD xg_wsdelete(WORD ws);
WORD xg_wsswitch(WORD ws);
WORD xg_blitter(WORD mode, WORD *present);
WORD xg_launch(WORD ws, WORD isgem, const char *path, const char *tail);
WORD xg_wallpaper(WORD ws, const char *path);
WORD xg_wsofapp(WORD apid);
WORD xg_wslist(WORD *mask);
WORD xg_setpal(WORD ws, WORD pen, WORD r, WORD g, WORD b);
WORD xg_prefs(WORD key, WORD value);      /* XP_*, value -1 = query; -1 = not here */
WORD xg_cnfpath(char *buf128);
WORD xg_status(const char *text);      /* the PC version */

/* VDI */
WORD v_opnvwk(WORD phys);
void v_clsvwk(WORD h);
void vs_clip(WORD h, WORD on, const WORD *pxy);
void vswr_mode(WORD h, WORD m);
void vsf_color(WORD h, WORD c);
void vsf_interior(WORD h, WORD i);
void vsf_style(WORD h, WORD s);
void vr_recfl(WORD h, const WORD *pxy);
void vsl_color(WORD h, WORD c);
void v_pline(WORD h, WORD n, const WORD *pxy);
void v_fillarea(WORD h, WORD n, const WORD *pxy);
void vsl_width(WORD h, WORD w);
void vsf_perimeter(WORD h, WORD on);
void vst_color(WORD h, WORD c);
void vst_height(WORD h, WORD ht);
void vst_alignment(WORD h, WORD ha, WORD va);
void v_gtext(WORD h, WORD x, WORD y, const char *s);
void vq_color(WORD h, WORD pen, WORD *rgb);
WORD vq_planes(WORD h);

#endif
