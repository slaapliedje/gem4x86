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
 * aes.h - internal interfaces of the XGEM AES.
 *
 * Execution model
 * ---------------
 * AES calls are trampolined into user mode and run INSIDE THE CALLING
 * PROCESS (see traps.S).  The AES therefore has no central dispatcher
 * that applications queue up behind: ten applications may be inside
 * evnt_multi, form_do and objc_draw at the same time, each preemptible
 * by MiNT like ordinary code.  Re-entrancy is achieved by:
 *
 *   - no hidden per-call state: everything per caller lives in its APP
 *     record (found by MiNT pid), everything per window in its WIN;
 *   - MiNT semaphores (wrapped as recursive MUTEXes) for shared tables
 *     and for each workspace's screen and mouse-control locks;
 *   - lock ordering: workspace screen lock  ->  global table lock, never
 *     the other way round;
 *   - a separate server process (XGEM.PRG's main loop) that owns the
 *     input devices, window gadgets, menu bars and workspace creation.
 *
 * Each application belongs to one workspace.  wind_update() locks only
 * that workspace's screen, so programs on different workspaces never
 * wait for each other at all.
 */
#ifndef AES_H
#define AES_H

#include "klib.h"
#include "xgem.h"
#include "vdi.h"
#include "ste.h"

#define AES_VERSION  0x0410
#define MAX_APPS     24
#define MAX_WIN      40
#define MAX_RL       32
#define BS_RL        8
#define EVQ          24
#define MAX_PENDING  8
#define SERVER_APID  0

/* ------------------------------------------------------------- locks */
typedef struct {
    long          id;
    volatile WORD owner;
    volatile WORD count;
} MUTEX;

void mtx_init(MUTEX *m, long id);
int  mtx_lock(MUTEX *m, long timeout_ms);  /* -1 = forever, 0 = try */
void mtx_unlock(MUTEX *m);
void mtx_reap(MUTEX *m, WORD deadpid);
WORD my_pid(void);

/* ------------------------------------------------------------ events */
#define EV_MSG     1
#define EV_MSGMORE 2
#define EV_KEY     3
#define EV_BUTTON  4

typedef struct { WORD type, len; WORD d[8]; } EVREC;

typedef struct app {
    WORD   used, apid, pid, ppid, ws;
    WORD   is_acc, is_server;
    char   name[9];            /* appl_find name, 8 chars space padded */
    char   regname[33];        /* menu_register name                   */
    WORD   vh;                 /* AES-private VDI handle on our ws     */
    char   pipename[24];
    WORD   pipe_r, pipe_w;     /* valid only in the app's own context  */

    EVREC  q[EVQ];
    volatile UWORD qh, qt;
    volatile char  qlock;
    volatile WORD  waiting;

    OBJECT *menu;
    RSHDR  *rsc;
    long    rsclen;
    WORD   *global;

    WORD    upd_count, mctrl_count;   /* wind_update nesting */
    WORD    search_idx;
    WORD    mouse_hidden;
    char   *cmd;              /* shel_read command + tail, in the AES heap */
    WORD    last_btn_target;
    MFORM   mf_cur, mf_saved, mf_last;
    ULONG   anim_t;          /* last explicit graf_grow/shrinkbox (hz200) */
    WORD    dlg;             /* innermost dialog window (0 = none)        */
    volatile WORD blocked;   /* inside a modal dialog: AES redraws for it */
    WORD    nice_applied;    /* MiNT priority steps taken away (bgnice)   */
} APP;

/* What Atari's AES 4.1 has and XGEM did not: submenus, objc_sysvar, window
 * toolbars and colours, messages for accessories and desktops, and answers of
 * appl_getinfo that say so.  On in the PC version. */
#ifdef XGEM_PC
#define XGEM_AES41
#endif

/* ----------------------------------------------------------- windows */
typedef struct win {
    WORD   used, handle, owner, ws, kind, open;
    GRECT  cur, prev, full, work;
    char  *name, *info;
    WORD   hslide, vslide, hslsize, vslsize;
    WORD   bevent;
    GRECT  rl[MAX_RL];
    WORD   rl_n, rl_i;

    /* iconify: 1 = by the application (WF_ICONIFY), 2 = by the AES */
    WORD   iconified, saved_kind;
    GRECT  icon_save;               /* geometry to restore            */

    /* AES dialog window (form_do / alerts / file selector) */
    WORD   is_dlg, dlg_prev;        /* previous dialog of the same app */
    OBJECT *dtree;
    WORD   dedit, didx;             /* edit field and cursor index     */
    volatile WORD dcur;             /* text cursor currently shown     */

    /* backing store while the owner is blocked in a dialog */
#ifdef XGEM_AES41
    OBJECT *toolbar;                /* WF_TOOLBAR: above the work area  */
    GRECT  tb;                      /* where; g_h 0: none shown         */
    UWORD  col[2][2];               /* WF_COLOR of the title, the info line: normal, on top */
    WORD   colset;                  /* which of them are set            */
#endif
    MFDB   bs;
    void  *bs_mem;
    WORD   bs_x0, bs_y0, bs_n;
    GRECT  bs_valid[BS_RL];
    GRECT  bs_dirty;
} WIN;

/* -------------------------------------------------------- workspaces */
typedef struct {
    WORD    exists;
    MUTEX   scr;              /* wind_update(BEG_UPDATE) and AES drawing */
    MUTEX   mctrl;            /* wind_update(BEG_MCTRL)                  */
    volatile WORD mctrl_apid;
    WORD    phys, svh;        /* VDI physical + server handle            */
    WORD    z[MAX_WIN];       /* window handles, z[0] = top              */
    WORD    nz;
    OBJECT *desk_tree;
    WORD    desk_first, desk_owner;
    WORD    menu_apid;
    WORD    shell_pid;
    WORD    cellw, cellh, gw, gh, mbh;
    GRECT   desk;             /* area below the menu bar                 */
    WORD    want_redraw_bar;
    WORD    close_when_empty;  /* delete once its last application exits */
#ifdef XGEM_PC
    volatile WORD raw_pid;     /* XG_RAWSCREEN: this process draws here itself */
    WORD    back;              /* where to go when the workspace closes */
#endif
    MFDB    wp;                /* wallpaper, device format, display size */
    void   *wp_mem;
    WORD    theme;             /* TH_* (always TH_TOS4 without XGEM_THEMES) */
    WORD    theme_pal;         /* pens 0..3 currently hold an Amiga palette  */
} WSP;

typedef struct {
    WORD  used, ws, is_acc, ppid, pid;
    ULONG t;
    char  cmd[128], tail[128];
} PENDING;

/* requests that must execute in the server process */
#define RQ_WSCREATE 1
#define RQ_WSDELETE 2
#define RQ_WALLPAPER 3
typedef struct {
    volatile WORD busy, done;
    WORD  type, a, b, c, d;
    const char *p;
    WORD  result;
} SRVREQ;

typedef struct {
    APP     apps[MAX_APPS];
    WIN     wins[MAX_WIN + 1];      /* index = handle, 0 unused        */
    WSP     ws[XG_MAXWS];
    PENDING pend[MAX_PENDING];
    MUTEX   glock;
    SRVREQ  req;
    volatile char reqlock;
    WORD    server_pid;
    WORD    dclick_ms;
    char    shell[128], tosrun[128], clipdir[128], path[256], cnfdir[128];
    char    autorun[4][128];
    WORD    autorun_ws[4], nautorun;
    char    shel_buf[2048];
    WORD    shel_len;
    WORD    shutting_down;
    WORD    animate;          /* grow/shrink boxes (XGEM.CNF animate=) */
#ifdef XGEM_PC
    char    status[64];       /* XG_STATUS, and whose it is */
    WORD    status_apid, want_status;
#endif
    WORD    wp_system;        /* wallpaper uses the system palette     */
    WORD    iconify;          /* ICON_OFF / ICON_AWARE / ICON_ALL      */
    WORD    depth_gadget;     /* Amiga-style depth gadget              */
    WORD    dialogs3d;        /* D3_OFF / D3_FLAGGED / D3_ALL          */
    WORD    desk_all;         /* desktops=all: XDesk on every workspace */
    char    launcher[128];    /* LAUNCH.PRG: Start Program on other ws  */
    WORD    bgnice;           /* priority drop off the front ws, 0=off  */
    WORD    theme;            /* default theme for new workspaces       */
    WORD    opaque;           /* windows drag with their contents       */
    WORD    screendrag;       /* STe draggable screens allowed          */
    char    cnfpath[128];     /* the XGEM.CNF that was read             */
} AESG;

extern AESG G;
void draw_depth_gadget(WORD ws, WORD vh, const GRECT *r, int sel);
WORD ws_neighbour(WORD ws, WORD dir);
void sched_update(void);             /* re-apply bgnice after a switch  */
void sched_restore(APP *a);

/* -------------------------------------------------------- core (aes_core.c) */
APP  *cur_app(void);
APP  *app_by_apid(WORD apid);
APP  *app_by_pid(WORD pid);
WORD  app_ws(APP *a);
WORD  ctx_vh(WORD ws);              /* VDI handle for drawing in this context */
int   post_event(APP *a, WORD type, const WORD *d, WORD n);
int   post_msg(WORD apid, const WORD *msg);
void  send_msg8(WORD apid, WORD type, WORD a3, WORD a4, WORD a5, WORD a6, WORD a7);
void  app_cleanup(APP *a, int dead);
void  aes_sleep(WORD ms);
long  aes_entry(long opcode, AESPB *pb);
WORD  server_request(WORD type, WORD a, WORD b, WORD c, WORD d);
WORD  ws_napps(WORD ws);
long  xbios_hook(WORD *args);
WORD  aes_evnt(APP *a, WORD flags, WORD bclk, WORD bmask, WORD bstate, long tms, WORD *msg, WORD *out7);
extern WORD g_log_on;
void  xlog(const char *tag, WORD a, WORD b, WORD c, WORD d);
void  xlog_flush(const char *path);
void  get_mouse(WORD ws, WORD *x, WORD *y, WORD *b, WORD *k);

/* ------------------------------------------------- VDI helpers (aes_vdi.c) */
void xv_clip(WORD h, const GRECT *r);
void xv_fill(WORD h, const GRECT *r, WORD color, WORD interior, WORD style, WORD mode);
void xv_frame(WORD h, const GRECT *r, WORD color, WORD thick);
void xv_line(WORD h, WORD x1, WORD y1, WORD x2, WORD y2, WORD color, WORD mode);
void xv_xorbox(WORD h, const GRECT *r);
void xv_text(WORD h, WORD x, WORD y, const char *s, WORD color, WORD mode, WORD effects);
void xv_textn(WORD h, WORD x, WORD y, const char *s, WORD n, WORD color, WORD mode, WORD effects);
void xv_font(WORD h, WORD small);
void xv_cpyfm(WORD h, WORD mode, WORD *pxy, MFDB *s, MFDB *d);
void xv_rtcpyfm(WORD h, WORD mode, WORD *pxy, MFDB *s, MFDB *d, WORD fg, WORD bg);
void xv_mouse_on(WORD h);
void xv_mouse_off(WORD h);
void xv_mouse_reset(WORD h);
void xv_mform(WORD h, const MFORM *m);
void xv_trap(WORD *contrl, WORD *intin, WORD *ptsin, WORD *intout, WORD *ptsout);

/* --------------------------------------------------- windows (aes_wind.c) */
WIN  *win_get(WORD h);
WORD  win_top(WORD ws);
WORD  win_find(WORD ws, WORD x, WORD y);
void  win_calc(WORD ws, WORD type, WORD kind, const GRECT *in, GRECT *out);
void  win_rects(WIN *w, const GRECT *area, int work_only);
void  desk_rects(WORD ws, const GRECT *area);
void  win_draw_frame(WIN *w, const GRECT *clip);
void  expose_area(WORD ws, const GRECT *area);
void  draw_desktop(WORD ws, const GRECT *area);
void  win_set_top(WIN *w);
void  win_move_to(WIN *w, const GRECT *r);
void  win_close_all_of(WORD apid);
WORD  win_part(WIN *w, WORD x, WORD y);
LONG  win_ekind(WIN *w);
int   win_gadget_rect(WIN *w, WORD part, GRECT *r);
WORD  win_visible(WIN *w, const GRECT *area, GRECT *rl);
void  win_set_bottom(WIN *w);
int   win_obscured(WIN *w);
void  win_depth(WIN *w);
void  win_iconify(WIN *w, const GRECT *r, int by_aes);
void  win_uniconify(WIN *w, const GRECT *r);
void  icon_slot_rect(WORD ws, GRECT *r);
WIN  *dlg_begin(APP *a, OBJECT *tree, const GRECT *r);
void  dlg_end(APP *a);
void  dlg_end_all(APP *a);
WIN  *dlg_of_tree(OBJECT *tree);
void  dlg_extent(OBJECT *tree, GRECT *r);
void  slider_geom(WIN *w, int vert, GRECT *track, GRECT *knob);
WORD  wind_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);
WORD  ws_active_app(WORD ws);
void  ws_pick_menu(WORD ws);

/* parts reported by win_part */
#define WP_NONE   0
#define WP_WORK   1
#define WP_CLOSER 2
#define WP_FULLER 3
#define WP_TITLE  4
#define WP_INFO   5
#define WP_SIZER  6
#define WP_UP     7
#define WP_DOWN   8
#define WP_VTRACK 9
#define WP_VKNOB  10
#define WP_LEFT   11
#define WP_RIGHT  12
#define WP_HTRACK 13
#define WP_HKNOB  14
#define WP_BORDER 15
#define WP_DEPTH  16
#define WP_ICONIFY 17
#define WP_TOOLBAR 18
#ifdef XGEM_AES41
#define WM_TOOLBAR  37
#define SH_WDRAW    72
#define WF_TOOLBAR  30
#define WF_FTOOLBAR 31
#define WF_NTOOLBAR 32
#endif

#define ICON_OFF   0
#define ICON_AWARE 1
#define ICON_ALL   2
#define D3_OFF     0
#define D3_FLAGGED 1
#define D3_ALL     2
#define XK_DEPTH   0x10000L        /* internal: depth gadget in the title bar */

/* ------------------------------------------------- themes (aes_theme.c)
 * A theme is chosen per workspace.  Built without XGEM_THEMES ("make
 * THEMES=0") every workspace is TOS 4 and the other looks compile away. */
#include "xgem.h"
#define TH_TOS4    XTH_TOS4
#define TH_TOS2    XTH_TOS2
#define TH_MAGIC   XTH_MAGIC
#define TH_AMIGA13 XTH_AMIGA13
#define TH_AMIGA20 XTH_AMIGA20
#define TH_WIN31   XTH_WIN31
#define TH_WIN95   XTH_WIN95
#define TH_CDE     XTH_CDE
#define TH_WMAKER  XTH_WMAKER
#define TH_SUNSET  XTH_SUNSET
#define TH_N       XTH_N
#ifdef XGEM_THEMES
#define TH(w_)     (G.ws[w_].theme)
#else
#define TH(w_)     TH_TOS4
#endif

/* What the drawing code switches on: the theme resolved against the
 * workspace's colours (TOS 4 and MagiC are only 3D with 16 colours). */
enum { LK_FLAT, LK_TOS4, LK_MAGIC, LK_AMIGA13, LK_AMIGA20,
       LK_WIN31, LK_WIN95, LK_CDE, LK_WMAKER, LK_SUNSET };     /* from LK_WIN31 on: aes_wind.c's own gadgets */
typedef struct {
    WORD look, is3d;
    WORD face, light, shadow, outline, text, dim;   /* 3D/frame pens        */
    WORD act, act_text, inact, inact_text;          /* title bar fill/text  */
    WORD desk, desk_style;                          /* desktop: pen, 1=solid, else pattern */
    WORD track;                                     /* slider track pen     */
} THEME;
const THEME *th_get(WORD ws);
WORD  th_parse(const char *name);                 /* -1 if unknown        */
const char *th_name(WORD th);
void  th_apply(WORD ws, WORD th, int redraw);     /* palette + repaint    */
void  th_menu_map(WORD ws, WORD vh, int on);      /* menu colours on/off  */
void  xv_penmap(WORD vh, const WORD *map);        /* aes_vdi.c            */
int   xv_penmap_on(WORD vh);
void  xv_penmap_sel(WORD vh, int sel);           /* 0 normal, 1 selected, 2 bar title */
void  xv_hline_pat(WORD h, WORD x1, WORD x2, WORD y, WORD color, UWORD pat);


/* ---------------------------------------------------- objects (aes_objc.c) */
void  ob_draw(OBJECT *tree, WORD start, WORD depth, const GRECT *clip, WORD vh);
void  ob_draw_cursor(WIN *w, WORD vh);
WORD  ob_find(OBJECT *tree, WORD start, WORD depth, WORD x, WORD y);
void  ob_offset(OBJECT *tree, WORD obj, WORD *x, WORD *y);
WORD  ob_parent(OBJECT *tree, WORD obj);
void  ob_change(OBJECT *tree, WORD obj, const GRECT *clip, WORD newstate, int redraw, WORD vh);
WORD  ob_edit(OBJECT *tree, WORD obj, WORD kc, WORD *idx, WORD kind, WORD vh);
char *ob_string(OBJECT *o);
WORD  objc_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);

/* --------------------------------------------------- forms/graf (aes_form.c) */
WORD  form_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);
WORD  graf_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);
WORD  do_form(OBJECT *tree, WORD start);
#ifdef XGEM_PC
int   form_press(WORD ws, WORD vh, OBJECT *tree, WORD obj);
WORD  pc_fsel(char *path, char *file, WORD *button, const char *title);      /* pc_fsel.c */
#endif
WORD  do_alert(WORD def, const char *str);
void  graf_drag(WORD ws, WORD vh, WORD w, WORD h, WORD sx, WORD sy,
                const GRECT *bound, WORD *x, WORD *y);
void  graf_rubber(WORD ws, WORD vh, WORD x, WORD y, WORD minw, WORD minh, WORD *w, WORD *h);
void  graf_rubber_win(WORD ws, WORD vh, const GRECT *win, WORD minw, WORD minh,
                      WORD maxr, WORD maxb, WORD *w, WORD *h);
GRECT *ws_save_area(WORD ws, WORD vh, const GRECT *r, MFDB *save);
void  ws_restore_area(WORD vh, const GRECT *r, MFDB *save);

/* ------------------------------------------------------ menus (aes_menu.c) */
WORD  menu_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);
void  menu_draw_bar(WORD ws);
#ifdef XGEM_AES41
void  menu_detach_all(WORD apid);
#endif
int   menu_track(WORD ws, WORD mx, WORD my);
WORD  menu_title_at(WORD ws, WORD x, WORD y);

/* ------------------------------------------- rsrc/shel/fsel (aes_rsrc.c) */
WORD  rsrc_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);
WORD  shel_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);
WORD  fsel_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout);
long  launch_program(WORD ws, const char *path, const char *tail, int isgem, int isacc);
WORD  pending_claim(WORD ppid, APP *a);

/* ---------------------------------------------------- server (aes_srv.c) */
int   ws_create(WORD rez, WORD w, WORD h, int launch_shell);
int   ws_delete(WORD ws);
void  ws_switch(WORD ws);
void  ws_activate(WORD ws);       /* active, stacking unchanged */
void  ws_lower(WORD ws);          /* to the back of the stack */
void  srv_launch_shell(WORD ws);
void  srv_start_program(WORD ws);
void  srv_open_desktop(WORD ws);
void  mem_report(const char *what);
int   ws_wallpaper(WORD ws, const char *path);     /* aes_wall.c, server only */
void  menu_draw_status(WORD ws);
void  draw_wallpaper(WORD ws, WORD vh, const GRECT *r);
void  anim_zoom(WORD ws, WORD vh, const GRECT *from, const GRECT *to);

#endif
