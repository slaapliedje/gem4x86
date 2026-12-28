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
 * aes_srv.c - XGEM.PRG main: start-up, configuration, workspaces, and the
 *             server loop that owns keyboard, mouse, window gadgets and
 *             menu bars.
 *
 * The server is the only part of the AES that runs in its own process.
 * It never draws application content and never blocks on applications:
 * input is routed as events into their queues, and any interaction that
 * needs a workspace's screen lock (dragging a window, a drop-down menu)
 * is only started if that lock is free right now.
 */
#include "aes.h"

#include "../crt/crt.h"
CRT_STACK(16384)                      /* server stack */
extern char *g_aes_env;
extern void xgem_trap2(void), xgem_trap14(void), xgem_mousevec(void), xgem_vbl(void);
extern void (*old_trap2)(void), (*old_trap14)(void), (*old_mousevec)(void);

#define MAX_CNF_WS 8
typedef struct { WORD rez, w, h, theme; char name[16], rezs[24]; } WSCFG;
static WSCFG cnf_ws[MAX_CNF_WS];
static WORD  cnf_nws, cnf_cpu16, cnf_blitter = 1, cnf_sound = 1;
#ifdef XGEM_PC
static char  cnf_gdos[128];         /* a GDOS to load on top of our VDI */
#endif
static long  cnf_heap = 64;          /* KB of shared AES heap */
static WORD  cnf_vwk = VWK_DEFAULT;  /* VDI workstation table size */
static char  cnf_fonts[8][128];
static WORD  cnf_nfonts;
static char  cnf_wp[XG_MAXWS][128];
static WORD  cnf_wp_ws[XG_MAXWS], cnf_nwp;

static UWORD btn_tail;
static ULONG last_press_t;
static WORD  last_press_x, last_press_y, route_target = -1;

/* ------------------------------------------------------------- config */
static const char *next_field(const char *s, char *out, WORD max)
{
    WORD n = 0;
    while (*s == ' ') s++;
    while (*s && *s != ',' && n < max - 1) out[n++] = *s++;
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return *s == ',' ? s + 1 : s;
}

static void cnf_line(char *l)
{
    char *v = kstrchr(l, '=');
    char f[64];
    if (!v || l[0] == '#') return;
    *v++ = 0;
    if (!kstricmp(l, "shell")) kstrncpy0(G.shell, v, sizeof G.shell);
    else if (!kstricmp(l, "tosrun")) kstrncpy0(G.tosrun, v, sizeof G.tosrun);
    else if (!kstricmp(l, "path")) kstrncpy0(G.path, v, sizeof G.path);
    else if (!kstricmp(l, "clipboard")) kstrncpy0(G.clipdir, v, sizeof G.clipdir);
    else if (!kstricmp(l, "blitter")) cnf_blitter = kstricmp(v, "off") != 0;
    else if (!kstricmp(l, "sound")) cnf_sound = kstricmp(v, "off") != 0;
    else if (!kstricmp(l, "cpu")) cnf_cpu16 = katoi(v) == 16;
    else if (!kstricmp(l, "desktops")) G.desk_all = !kstricmp(v, "all");
    else if (!kstricmp(l, "launcher")) kstrncpy0(G.launcher, v, sizeof G.launcher);
    else if (!kstricmp(l, "iconify")) G.iconify = !kstricmp(v, "off") ? ICON_OFF : !kstricmp(v, "aware") ? ICON_AWARE : ICON_ALL;
    else if (!kstricmp(l, "depth")) G.depth_gadget = kstricmp(v, "off") != 0;
    else if (!kstricmp(l, "dialogs3d")) G.dialogs3d = !kstricmp(v, "off") ? D3_OFF : !kstricmp(v, "flagged") ? D3_FLAGGED : D3_ALL;
    else if (!kstricmp(l, "animate")) G.animate = kstricmp(v, "off") != 0;
    else if (!kstricmp(l, "windrag")) G.opaque = !kstricmp(v, "opaque");
    else if (!kstricmp(l, "screendrag")) G.screendrag = kstricmp(v, "off") != 0;
    else if (!kstricmp(l, "wallpaper_palette")) G.wp_system = !kstricmp(v, "system");
    else if (!kstricmp(l, "wallpaper") && cnf_nwp < XG_MAXWS) {
        v = (char *)next_field(v, f, sizeof f);
        cnf_wp_ws[cnf_nwp] = (WORD)katoi(f) - 1;
        kstrncpy0(cnf_wp[cnf_nwp], v, 128);
        cnf_nwp++;
    }
    else if (!kstricmp(l, "aesheap")) { cnf_heap = katoi(v); if (cnf_heap < 32) cnf_heap = 32; if (cnf_heap > 512) cnf_heap = 512; }
    else if (!kstricmp(l, "theme")) { WORD t = th_parse(v); if (t >= 0) G.theme = t; }
    else if (!kstricmp(l, "vdihandles")) cnf_vwk = (WORD)katoi(v);
    else if (!kstricmp(l, "bgnice")) { WORD n = !kstricmp(v, "off") ? 0 : (WORD)katoi(v); G.bgnice = n < 0 ? 0 : n > 20 ? 20 : n; }
    else if (!kstricmp(l, "log")) g_log_on = kstricmp(v, "off") != 0;
#ifdef XGEM_PC
    else if (!kstricmp(l, "gdos")) kstrncpy0(cnf_gdos, v, sizeof cnf_gdos);
#endif
    else if (!kstricmp(l, "dclick")) G.dclick_ms = (WORD)katoi(v);
    else if (!kstricmp(l, "font") && cnf_nfonts < 8) kstrncpy0(cnf_fonts[cnf_nfonts++], v, 128);
    else if (!kstricmp(l, "workspace") && cnf_nws < MAX_CNF_WS) {
        WSCFG *c = &cnf_ws[cnf_nws++];
        v = (char *)next_field(v, c->rezs, sizeof c->rezs);     /* parsed once the hardware is known */
        v = (char *)next_field(v, f, sizeof f); c->w = (WORD)katoi(f);
        v = (char *)next_field(v, f, sizeof f); c->h = (WORD)katoi(f);
        v = (char *)next_field(v, c->name, sizeof c->name);
        next_field(v, f, sizeof f);
        c->theme = f[0] ? th_parse(f) : -1;
    } else if (!kstricmp(l, "run") && G.nautorun < 4) {
        v = (char *)next_field(v, f, sizeof f);
        G.autorun_ws[G.nautorun] = (WORD)katoi(f) - 1;
        kstrncpy0(G.autorun[G.nautorun], v, 128);
        G.nautorun++;
    }
}

/* read in pieces: the file is longer than any buffer we want on the stack */
static int load_cnf(const char *path)
{
    long fd = Fopen(path, 0), n;
    char buf[512], line[256];
    WORD i, k = 0;
    if (fd < 0) return 0;
    while ((n = Fread((short)fd, sizeof buf, buf)) > 0)
        for (i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\r') continue;
            if (c == '\n') { line[k] = 0; if (k) cnf_line(line); k = 0; }
            else if (k < 255) line[k++] = c;
        }
    Fclose((short)fd);
    if (k) { line[k] = 0; cnf_line(line); }
    kstrncpy0(G.cnfpath, path, sizeof G.cnfpath);
    return 1;
}

/* ---------------------------------------------------------- boot trace
 * With log=on every start-up step is written to XGEM.LOG at once, with
 * the free memory at that point, so a failed boot leaves a record. */
static long boot_fd = -1;

static void boot_step(const char *what, long val)
{
    char line[100], num[12];
    long st, alt;
    if (!g_log_on) return;
    if (boot_fd < 0) {
        boot_fd = Fcreate(G.cnfdir[0] ? G.cnfdir : "C:\\XGEM\\XGEM.LOG", 0);
        if (boot_fd < 0) return;
        Fwrite((short)boot_fd, 40, "XGEM boot: step value freeST freeAlt (K)");
        Fwrite((short)boot_fd, 2, "\r\n");
    }
    st = (long)Mxalloc(-1L, 0); alt = (long)Mxalloc(-1L, 1);
    kstrcpy(line, "BOOT ");
    kstrcat(line, what);
    kstrcat(line, " "); kitoa(val, num); kstrcat(line, num);
    kstrcat(line, " "); kitoa(st / 1024, num); kstrcat(line, num);
    kstrcat(line, " "); kitoa(alt > 0 ? alt / 1024 : 0, num); kstrcat(line, num);
    kstrcat(line, "\r\n");
    Fwrite((short)boot_fd, kstrlen(line), line);
}

static void boot_done(void)
{
    if (boot_fd >= 0) { Fclose((short)boot_fd); boot_fd = -1; }
}

/* ---------------------------------------------------------- GDOS fonts */
static UWORD sw16(UWORD v) { return (UWORD)((v << 8) | (v >> 8)); }
static ULONG sw32(ULONG v) { return ((ULONG)sw16((UWORD)v) << 16) | sw16((UWORD)(v >> 16)); }

static void load_font(const char *path)
{
    long fd = Fopen(path, 0), len;
    UBYTE *mem;
    FONTHDR *f;
    UWORD *w;
    WORD i, n;
    if (fd < 0) return;
    len = Fseek(0, (short)fd, 2);
    Fseek(0, (short)fd, 0);
    /* fonts live in their own global block, not in the shared AES heap */
    mem = Mxalloc(len, MX_PREFTT | MX_GLOBAL);
    if ((long)mem <= 0) mem = Malloc(len);
    if ((long)mem <= 0) { Fclose((short)fd); return; }
    if (Fread((short)fd, len, mem) != len) { Fclose((short)fd); Mfree(mem); return; }
    Fclose((short)fd);
    f = (FONTHDR *)mem;
    if (f->first_ade > 255 || f->last_ade > 255) {           /* Intel byte order */
        w = (UWORD *)mem;
        w[0] = sw16(w[0]); w[1] = sw16(w[1]);
        for (i = 18; i < 34; i++) w[i] = sw16(w[i]);         /* first_ade .. flags */
        f->hor_table = (UWORD *)sw32((ULONG)f->hor_table);
        f->off_table = (UWORD *)sw32((ULONG)f->off_table);
        f->dat_table = (UWORD *)sw32((ULONG)f->dat_table);
        f->form_width = sw16(f->form_width);
        f->form_height = sw16(f->form_height);
        n = f->last_ade - f->first_ade + 2;
        w = (UWORD *)(mem + (long)f->off_table);
        for (i = 0; i < n; i++) w[i] = sw16(w[i]);
    }
    f->off_table = (UWORD *)(mem + (long)f->off_table);
    f->dat_table = (UWORD *)(mem + (long)f->dat_table);
    f->hor_table = NULL;
    f->next_font = NULL;
    font_register(f);
}

/* ---------------------------------------------------------- workspaces */
static WORD caller_ws(void)
{
    APP *a = app_by_pid((WORD)Pgetpid());
#ifdef XGEM_PC
    WORD i;
    if (!a) for (i = 0; i < XG_MAXWS; i++) if (G.ws[i].exists && G.ws[i].raw_pid == my_pid()) return i;
#endif
    return a ? a->ws : g_front;
}

int ws_create(WORD rez, WORD w, WORD h, int launch)
{
    WORD i;
    WSP *s;
    SURFACE *sf;
    for (i = 0; i < XG_MAXWS; i++) if (!G.ws[i].exists && !g_surf[i].exists) break;
    if (i == XG_MAXWS) return -1;
    if (!surf_create(i, rez, w, h)) return -1;
    sf = &g_surf[i];
    s = &G.ws[i];
    kmemset(s, 0, sizeof *s);
    mtx_init(&s->scr, 0x58475330L + i);       /* 'XGS0'.. */
    mtx_init(&s->mctrl, 0x58474D30L + i);     /* 'XGM0'.. */
    s->mctrl_apid = -1;
    s->phys = vdi_open_phys(i);
    s->svh = vdi_open_virtual(i);
    s->cellw = 8;
    s->cellh = surf_hires(sf) ? 16 : 8;
    s->gw = 16; s->gh = s->cellh + 3;
    s->mbh = s->cellh + 3;
    s->desk.g_x = 0; s->desk.g_y = s->mbh; s->desk.g_w = sf->w; s->desk.g_h = sf->h - s->mbh;
    s->desk_owner = -1; s->menu_apid = -1; s->shell_pid = -1;
    s->exists = 1;
    th_apply(i, G.theme, 0);                  /* default theme and its palette */
    draw_desktop(i, &s->desk);
    menu_draw_bar(i);
    /* cursor_show() masks interrupts (privileged): go through the VDI trap */
    xv_mouse_reset(s->svh);
    if (launch) srv_launch_shell(i);
    return i;
}

int ws_delete(WORD ws)
{
    WSP *s = &G.ws[ws];
    if (ws < 0 || ws >= XG_MAXWS || !s->exists || ws == g_front || ws_napps(ws) > 0) return 0;
    s->exists = 0;
    Psemaphore(1, s->scr.id, 0);
    Psemaphore(1, s->mctrl.id, 0);
    vdi_close_ws_handles(ws);
    g_vwk[ws].used = 0;
    surf_destroy(ws);
    return 1;
}

/* next (dir 1) or previous (dir -1) existing workspace, wrapping round */
/* The next workspace down (dir 1) or up (dir -1) the stack of screens:
 * creation order until screens are dragged and restacked. */
WORD ws_neighbour(WORD ws, WORD dir)
{
    WORD n = ws, i;
    for (i = 0; i < g_ndepth && g_depth[i] != ws; i++) ;
    if (i < g_ndepth && g_ndepth > 1) {
        WORD k, j = i;
        for (k = 0; k < g_ndepth; k++) {
            j = (WORD)((j + dir + g_ndepth) % g_ndepth);
            if (G.ws[g_depth[j]].exists) return g_depth[j];
        }
    }
    for (i = 0; i < XG_MAXWS; i++) {              /* not stacked yet */
        n = (WORD)((n + dir + XG_MAXWS) % XG_MAXWS);
        if (G.ws[n].exists) return n;
    }
    return ws;
}

void ws_switch(WORD ws)
{
    if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return;
    if (ws == g_front_req) return;                       /* repeats: no extra clicks */
    if (ws == g_front && !scr_drag_possible()) return;   /* (dragged screens: */
    xlog("SWITCH", g_front, ws, 0, 0);                   /*  raise it anyway) */
    g_front_raise = 1;
    g_front_req = ws;
    ste_sound(STE_SND_CLICK);
}

void ws_activate(WORD ws)
{
    if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return;
    if (ws == g_front || ws == g_front_req) return;
    xlog("ACTIVATE", g_front, ws, 0, 0);
    g_front_raise = 0;
    g_front_req = ws;
}

void ws_lower(WORD ws)
{
    if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return;
    xlog("LOWER", ws, 0, 0, 0);
    g_lower_req = ws;
    ste_sound(STE_SND_CLICK);
}

void srv_launch_shell(WORD ws)
{
    long r;
    if (!G.shell[0]) return;
    if (!G.desk_all && ws != 0) return;      /* desktops=first */
    r = launch_program(ws, G.shell, "\0", 1, 0);
    if (r > 0) G.ws[ws].shell_pid = (WORD)r;
    else { boot_step("desktop Pexec error", r); mem_report("could not start the desktop"); }
}

/* "Start Program..." on a workspace without a desktop: a tiny helper
 * shows the file selector there and starts the choice on that workspace */
void srv_start_program(WORD ws)
{
    if (!G.launcher[0]) return;
    if (launch_program(ws, G.launcher, "\0", 1, 0) <= 0)
        ste_sound(STE_SND_ALERT);
}

/* "Open Desktop": start XDesk on a workspace that has none, whatever
 * desktops= says. */
void srv_open_desktop(WORD ws)
{
    long r;
    if (!G.shell[0] || ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return;
    if (G.ws[ws].shell_pid >= 0 && Pkill(G.ws[ws].shell_pid, 0) >= 0) return;
    r = launch_program(ws, G.shell, "\0", 1, 0);
    if (r > 0) G.ws[ws].shell_pid = (WORD)r;
    else { mem_report("could not start the desktop"); ste_sound(STE_SND_ALERT); }
}

/* Free memory in KB: largest free ST and alternate RAM blocks, logged and,
 * on failures before the screen is up, printed on the console. */
void mem_report(const char *what)
{
    char line[96], num[12];
    long st = (long)Mxalloc(-1L, 0), alt = (long)Mxalloc(-1L, 1);
    kstrcpy(line, "XGEM: ");
    kstrcat(line, what);
    kstrcat(line, " (largest free ST ");
    kitoa(st / 1024, num); kstrcat(line, num);
    kstrcat(line, "K, alt ");
    kitoa(alt > 0 ? alt / 1024 : 0, num); kstrcat(line, num);
    kstrcat(line, "K)");
    xlog(what, (WORD)(st / 1024), (WORD)(alt / 1024), 0, 0);
    if (!G.ws[0].exists) { Cconws(line); Cconws("\r\n"); }
}

/* ----------------------------------------------------- vector install */
#ifdef XGEM_PC
#define install_vectors   pc_install
#define uninstall_vectors pc_uninstall
#define xgem_mousevec     scr_mouse_packet
#else
static long install_vectors(void)
{
    _KBDVECS *kv = Kbdvbase();
    WORD n = *(volatile WORD *)SYS_NVBLS, i;
    void (**q)(void) = *(void (***)(void))SYS_VBLQUEUE;
    old_trap2 = Setexc(34, (void *)xgem_trap2);
    old_trap14 = Setexc(46, (void *)xgem_trap14);
    old_mousevec = (void (*)(void))kv->mousevec;
    kv->mousevec = (void (*)(void *))xgem_mousevec;
    for (i = 1; i < n; i++)          /* slot 0 is the GEM cursor slot on TOS */
        if (q[i] == NULL) { q[i] = xgem_vbl; break; }
    scr_drag_install();                  /* Timer B for dragged screens (STe) */
    return 0;
}

static long uninstall_vectors(void)
{
    _KBDVECS *kv = Kbdvbase();
    WORD n = *(volatile WORD *)SYS_NVBLS, i;
    void (**q)(void) = *(void (***)(void))SYS_VBLQUEUE;
    Setexc(34, (void *)old_trap2);
    Setexc(46, (void *)old_trap14);
    kv->mousevec = (void (*)(void *))old_mousevec;
    for (i = 0; i < n; i++) if (q[i] == xgem_vbl) q[i] = NULL;
    scr_drag_remove();
    return 0;
}

#endif

/* ---------------------------------------------------------- input */
static WORD key_target(WORD ws)
{
    WSP *s = &G.ws[ws];
    WIN *w;
    if (s->mctrl_apid >= 0) return s->mctrl_apid;
    w = win_get(win_top(ws));
    if (w) return w->owner;
    if (s->menu_apid >= 0) return s->menu_apid;
    return s->desk_owner;
}

/* the workspace keys go to: the screen last clicked, when it is visible */
static WORD key_ws = -1;

static WORD key_workspace(void)
{
    if (key_ws >= 0 && G.ws[key_ws].exists && scr_ws_visible(key_ws))
        return key_ws;
    return g_front;
}

static WORD  hk_scan = -1;      /* last workspace hot key and when (200 Hz) */
static ULONG hk_time;

/* is an autorun= program one for the AES?  (On Ataris they all are: MSTerm.) */
static int auto_gem(const char *path)
{
#ifdef XGEM_PC
    const char *e = path + kstrlen(path);
    if (e - path > 4) {
        e -= 4;
        return kstricmp(e, ".TOS") && kstricmp(e, ".TTP") && kstricmp(e, ".EXE") && kstricmp(e, ".COM");
    }
#else
    (void)path;
#endif
    return 1;
}

#ifdef XGEM_PC
static int auto_acc(const char *path)
{
    const char *e = path + kstrlen(path);
    return e - path > 4 && !kstricmp(e - 4, ".ACC");
}
#define AUTO_ACC(p) auto_acc(p)
#else
#define AUTO_ACC(p) 0
#endif

static void srv_keys(void)
{
#ifdef XGEM_PC
    static WORD keys_to;
    WORD raw = pc_lent ? 0 : G.ws[key_workspace()].raw_pid;
    g_alt_ctrl = (Kbshift(-1) & 0x0C) == 0x0C;
    if (raw != keys_to) { keys_to = raw; pc_lend(6, raw); }
    if (pc_lent) return;                      /* they are for the program that has the screen */
#endif
#ifdef XGEM_PC
    /* the keys of a program with an ST's screen stay where they are, but for Ctrl+Alt+... */
    for (;;) {
        long k = raw ? pc_lend(5, 0) : Bconstat(2) ? Bconin(2) : 0;
        if (!k) break;
#else
    while (Bconstat(2)) {
        long k = Bconin(2);
#endif
        WORD scan = (WORD)((k >> 16) & 0xFF), asc = (WORD)(k & 0xFF);
        WORD ks = (WORD)(Kbshift(-1) & 0x0F), t, d[2];
        xlog("KEY", scan, asc, ks, g_front);
        /* Workspace hot keys: Ctrl+Alt+1..8 (TOS reports Alt+digit as
         * scancodes $78..$7F), Ctrl+Alt+Left/Right for the previous/next
         * workspace, and Ctrl+Alt+F1..F8.  The digits are the
         * ones to document: emulator hosts (Linux VT switching, macOS)
         * swallow Ctrl+Alt+Fn, the key-up never reaches the ST and TOS
         * auto-repeats the key forever.                                 */
        if ((ks & 0x0C) == 0x0C) {
            WORD n = -1;
            if (scan >= 0x02 && scan <= 0x09) n = scan - 0x02;
            else if (scan >= 0x78 && scan <= 0x7F) n = scan - 0x78;
            else if (scan >= 0x3B && scan <= 0x42) n = scan - 0x3B;
            else if (scan == 0x4B || scan == 0x4D)          /* Ctrl+Alt+Left/Right */
                n = ws_neighbour(g_front_req >= 0 ? g_front_req : g_front, scan == 0x4D ? 1 : -1);
            if (n >= 0) {
                /* Auto-repeat of a held hot key: TOS repeats after ~300 ms
                 * and then every ~40 ms, and the repeats can arrive after the
                 * buffer was drained below.  Ignore the same key until it has
                 * been quiet for 400 ms; each repeat extends the wait.  Without
                 * this, Ctrl+Alt+Right with two workspaces bounces back.     */
                ULONG now = g_hz200;
                if (scan == hk_scan && now - hk_time < 80) { hk_time = now; continue; }
                hk_scan = scan; hk_time = now;
                xlog("HOTKEY", scan, n, ks, 0);
                ws_switch(n);
                /* drop auto-repeats of the hot key still in the buffer */
                while (Bconstat(2)) {
#ifdef XGEM_PC
                    if (raw) break;
#endif
                    long k2 = Bconin(2);
                    if (((k2 >> 16) & 0xFF) == scan) hk_time = g_hz200;
                    else {
                        WORD d2[2], t2 = key_target(g_front_req >= 0 ? g_front_req : g_front);
                        d2[0] = (WORD)((((k2 >> 16) & 0xFF) << 8) | (k2 & 0xFF));
                        d2[1] = (WORD)(Kbshift(-1) & 0x0F);
                        if (t2 >= 0) post_event(app_by_apid(t2), EV_KEY, d2, 2);
                    }
                }
                continue;
            }
        }
#ifdef XGEM_PC
        /* the wheel, or two fingers on a trackpad: the arrows of the window under the pointer */
        if (!asc && (scan == 0x59 || scan == 0x5A || scan == 0x5C || scan == 0x5D)) {
            WORD ws = key_workspace(), mx, my, mb, mk, h;
            get_mouse(ws, &mx, &my, &mb, &mk);
            h = win_find(ws, mx, my);
            if (h > 0 && win_get(h) && win_get(h)->is_dlg) {        /* a dialog has no arrows: it gets the key */
                d[0] = (WORD)(scan << 8); d[1] = ks;
                post_event(app_by_apid(win_get(h)->owner), EV_KEY, d, 2);
            } else if (h > 0 && win_get(h) && !raw)
                send_msg8(win_get(h)->owner, WM_ARROWED, h,
                          scan == 0x59 ? WA_UPLINE : scan == 0x5A ? WA_DNLINE : scan == 0x5C ? WA_LFLINE : WA_RTLINE, 0, 0, 0);
            continue;
        }
#endif
        t = key_target(key_workspace());
        d[0] = (WORD)((scan << 8) | asc); d[1] = ks;
        if (t >= 0) post_event(app_by_apid(t), EV_KEY, d, 2);
    }
}

static void post_button(WORD apid, const volatile BTNEV *e, WORD clicks)
{
    WORD d[5];
    d[0] = e->state; d[1] = clicks; d[2] = e->x; d[3] = e->y;
    d[4] = (WORD)(Kbshift(-1) & 0x0F);
    if (apid >= 0) post_event(app_by_apid(apid), EV_BUTTON, d, 5);
}

static int still_down(WORD ws, WORD *x, WORD *y)
{
    WORD b, k;
    get_mouse(ws, x, y, &b, &k);
    return b & 1;
}

/* press feedback for closer/fuller: track until release, return 1 if inside */
static int track_gadget(WORD ws, const GRECT *r)
{
    WORD vh = G.ws[ws].svh, x, y, in = 1, now;
    xv_mouse_off(vh); xv_fill(vh, r, 1, 1, 1, MD_XOR); xv_mouse_on(vh);
    while (still_down(ws, &x, &y)) {
        now = rc_inside(x, y, r);
        if (now != in) { in = now; xv_mouse_off(vh); xv_fill(vh, r, 1, 1, 1, MD_XOR); xv_mouse_on(vh); }
        aes_sleep(20);
    }
    if (in) { xv_mouse_off(vh); xv_fill(vh, r, 1, 1, 1, MD_XOR); xv_mouse_on(vh); }
    return in;
}

static void repeat_arrow(WORD ws, WIN *w, WORD action, WORD part)
{
    WORD x, y, first = 1;
    do {
        get_mouse(ws, &x, &y, &x, &y);
        send_msg8(w->owner, WM_ARROWED, w->handle, action, 0, 0, 0);
        aes_sleep(first ? 300 : 80);
        first = 0;
        if (!still_down(ws, &x, &y)) break;
        if (win_part(w, x, y) != part) break;
    } while (1);
}

static void window_click(WORD ws, WIN *w, WORD part, WORD x, WORD y)
{
    WSP *s = &G.ws[ws];
    WORD vh = s->svh, istop = (win_top(ws) == w->handle);
    GRECT r, t, k;

    switch (part) {
    case WP_CLOSER: case WP_FULLER: {
        GRECT g;
        if (!win_gadget_rect(w, part, &g)) return;
        if (!mtx_lock(&s->scr, 0)) return;
        if (track_gadget(ws, &g))
            send_msg8(w->owner, part == WP_CLOSER ? WM_CLOSED : WM_FULLED, w->handle, 0, 0, 0, 0);
        mtx_unlock(&s->scr);
        return;
    }
    case WP_TITLE: {
        WORD mx, my, moved = 0;
        while (still_down(ws, &mx, &my)) {
            if (mx - x > 2 || x - mx > 2 || my - y > 2 || y - my > 2) { moved = 1; break; }
            aes_sleep(20);
        }
        if (!moved) {
            if (!istop) send_msg8(w->owner, WM_TOPPED, w->handle, 0, 0, 0, 0);
            return;
        }
        if (!(w->kind & MOVER)) return;
        {
            GRECT bound;
            WORD nx, ny;
            bound.g_x = -w->cur.g_w + 2 * s->gw; bound.g_y = s->desk.g_y;
            bound.g_w = g_surf[ws].w + 2 * w->cur.g_w - 4 * s->gw; bound.g_h = g_surf[ws].h - s->desk.g_y + w->cur.g_h - s->gh;
            if (G.opaque) {
                /* the window itself follows the mouse: the AES moves it
                 * (one blit when it is on top, else a redraw) and tells
                 * the program where it ended up, which it then confirms
                 * with wind_set - a no-op by then */
                WORD ox = x - w->cur.g_x, oy = y - w->cur.g_y, cx, cy, moved = 0;
                GRECT start = w->cur;
                while (still_down(ws, &cx, &cy)) {
                    GRECT r = w->cur;
                    nx = cx - ox; ny = cy - oy;
                    if (nx < bound.g_x) nx = bound.g_x;
                    if (ny < bound.g_y) ny = bound.g_y;
                    if (nx + r.g_w > bound.g_x + bound.g_w) nx = bound.g_x + bound.g_w - r.g_w;
                    if (ny + r.g_h > bound.g_y + bound.g_h) ny = bound.g_y + bound.g_h - r.g_h;
                    if (nx != r.g_x || ny != r.g_y) {
                        r.g_x = nx; r.g_y = ny;
                        win_move_to(w, &r);
                        moved = 1;
                    }
                    aes_sleep(20);
                }
                if (moved && (w->cur.g_x != start.g_x || w->cur.g_y != start.g_y))
                    send_msg8(w->owner, WM_MOVED, w->handle, w->cur.g_x, w->cur.g_y, w->cur.g_w, w->cur.g_h);
                return;
            }
            if (!mtx_lock(&s->scr, 0)) return;
            graf_drag(ws, vh, w->cur.g_w, w->cur.g_h, w->cur.g_x, w->cur.g_y, &bound, &nx, &ny);
            mtx_unlock(&s->scr);
            if (nx != w->cur.g_x || ny != w->cur.g_y)
                send_msg8(w->owner, WM_MOVED, w->handle, nx, ny, w->cur.g_w, w->cur.g_h);
        }
        return;
    }
    case WP_ICONIFY: case WP_DEPTH: {
        int split = part == WP_DEPTH && th_get(ws)->look == LK_AMIGA13, front = 0;
        {
            GRECT g;
            if (!win_gadget_rect(w, part, &g) || !mtx_lock(&s->scr, 0)) return;
            if (split) {                /* Workbench 1.3: "to back" left, "to front" right */
                g.g_w /= 2;
                if (x >= g.g_x + g.g_w) { g.g_x += g.g_w; front = 1; }
            }
            if (!track_gadget(ws, &g)) { mtx_unlock(&s->scr); return; }
            mtx_unlock(&s->scr);
        }
        if (split) { if (front) win_set_top(w); else win_set_bottom(w); return; }
        if (part == WP_DEPTH) { win_depth(w); return; }
        if (w->iconified == 2) { win_uniconify(w, NULL); return; }
        if (w->iconified == 1) {
            send_msg8(w->owner, WM_UNICONIFY, w->handle, w->icon_save.g_x, w->icon_save.g_y,
                      w->icon_save.g_w, w->icon_save.g_h);
            return;
        }
        if (w->kind & SMALLER) {                 /* the program iconifies itself */
            GRECT r;
            WORD ks = (WORD)(Kbshift(-1) & 0x0F);
            icon_slot_rect(ws, &r);
            send_msg8(w->owner, (ks & 4) ? WM_ALLICONIFY : WM_ICONIFY, w->handle, r.g_x, r.g_y, r.g_w, r.g_h);
        } else {
            win_iconify(w, NULL, 1);             /* the AES does it */
        }
        return;
    }
    case WP_SIZER: {
        WORD nw, nh;
        if (!mtx_lock(&s->scr, 0)) return;
        graf_rubber_win(ws, vh, &w->cur, 4 * s->gw, 4 * s->gh,
                        s->desk.g_x + s->desk.g_w - 1, s->desk.g_y + s->desk.g_h - 1, &nw, &nh);
        mtx_unlock(&s->scr);
        if (nw != w->cur.g_w || nh != w->cur.g_h)
            send_msg8(w->owner, WM_SIZED, w->handle, w->cur.g_x, w->cur.g_y, nw, nh);
        return;
    }
    case WP_UP:    repeat_arrow(ws, w, WA_UPLINE, part); return;
    case WP_DOWN:  repeat_arrow(ws, w, WA_DNLINE, part); return;
    case WP_LEFT:  repeat_arrow(ws, w, WA_LFLINE, part); return;
    case WP_RIGHT: repeat_arrow(ws, w, WA_RTLINE, part); return;
    case WP_VTRACK:
        slider_geom(w, 1, &t, &k);
        repeat_arrow(ws, w, y < k.g_y ? WA_UPPAGE : WA_DNPAGE, part);
        return;
    case WP_HTRACK:
        slider_geom(w, 0, &t, &k);
        repeat_arrow(ws, w, x < k.g_x ? WA_LFPAGE : WA_RTPAGE, part);
        return;
    case WP_VKNOB: case WP_HKNOB: {
        int vert = part == WP_VKNOB;
        WORD nx, ny, range, pos;
        slider_geom(w, vert, &t, &k);
        if (!mtx_lock(&s->scr, 0)) return;
        r = t;
        if (vert) { r.g_x = k.g_x; r.g_w = k.g_w; } else { r.g_y = k.g_y; r.g_h = k.g_h; }
        graf_drag(ws, vh, k.g_w, k.g_h, k.g_x, k.g_y, &r, &nx, &ny);
        mtx_unlock(&s->scr);
        range = vert ? t.g_h - k.g_h : t.g_w - k.g_w;
        pos = range > 0 ? (WORD)((long)(vert ? ny - t.g_y : nx - t.g_x) * 1000 / range) : 0;
        send_msg8(w->owner, vert ? WM_VSLID : WM_HSLID, w->handle, pos, 0, 0, 0);
        return;
    }
    default:
        if (!istop) send_msg8(w->owner, WM_TOPPED, w->handle, 0, 0, 0, 0);
    }
}

#ifdef XGEM_DRAG
/* A press on the empty part of a menu bar drags that screen up or down,
 * Amiga style, uncovering the screens behind it; any screen can be dragged
 * and they stay where they are left.  The press makes the screen active
 * but never restacks it or moves it unless it is actually dragged.  STe
 * only. */
static int bar_drag(WORD ws)
{
    WORD x, y, b, k, top0;
    if (!scr_drag_possible() || !G.screendrag) return 0;
    top0 = g_top[ws];
    g_drag = ws + 1;
    do { get_mouse(ws, &x, &y, &b, &k); aes_sleep(20); } while (b & 1);
    g_drag = 0;
    if (g_top[ws] - top0 < 3 && top0 - g_top[ws] < 3)
        g_top[ws] = top0;                                  /* a click, not a move */
    else if (g_top[ws] > 0 && g_top[ws] < 6) g_top[ws] = 0;    /* dropped near the top: snap */
    ws_activate(ws);                    /* clicked its title bar: active */
    xlog("SCRDRAG", ws, top0, g_top[ws], g_front);
    sched_update();
    return 1;
}
#endif

#ifdef XGEM_PC
static WORD raw_app(WORD ws)            /* the program with an ST's screen, if it uses the AES */
{
    WORD i;
    for (i = 1; i < MAX_APPS; i++)
        if (G.apps[i].used && G.apps[i].ws == ws && G.apps[i].pid == G.ws[ws].raw_pid) return i;
    return -1;
}
#endif

static void handle_button(const volatile BTNEV *e)
{
    WORD ws = e->ws, h, clicks = 1;
    WSP *s;
    if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) ws = g_front;
    s = &G.ws[ws];
    WIN *w;

    xlog("BUTTON", e->state, e->x, e->y, s->mctrl_apid);
    if (e->state & 3) {
        if ((long)(e->t - last_press_t) * 5 <= G.dclick_ms
            && e->x - last_press_x < 4 && last_press_x - e->x < 4
            && e->y - last_press_y < 4 && last_press_y - e->y < 4) clicks = 2;
        last_press_t = e->t; last_press_x = e->x; last_press_y = e->y;
    }
    if (s->mctrl_apid >= 0) { post_button(s->mctrl_apid, e, clicks); return; }
#ifdef XGEM_PC
    if (s->raw_pid && s->menu_apid < 0 && s->nz == 0) {      /* the program sees to its mouse itself */
        if (e->state & 3) { key_ws = ws; if (ws != g_front) ws_activate(ws); }
        if (ws_napps(ws)) post_button(s->desk_owner >= 0 ? s->desk_owner : raw_app(ws), e, clicks);
        return;
    }
#endif
    if (!(e->state & 3)) {                               /* release */
        if (route_target >= 0) post_button(route_target, e, 1);
        route_target = -1;
        return;
    }
    route_target = -1;
    /* A press made just before a switch but handled after it belongs to
     * the old workspace: its coordinates mean nothing here, and acting on
     * it (on the new menu bar's gadget, say) would switch straight back. */
    if (g_front_req >= 0 || (ws != g_front && !scr_ws_visible(ws))) {
        xlog("STALECLICK", e->ws, g_front, e->x, e->y);
        return;
    }
    key_ws = ws;
    if (e->y < s->mbh) {
        if (menu_track(ws, e->x, e->y)) btn_tail = g_btnq_head;
#ifdef XGEM_DRAG
        else if (bar_drag(ws)) btn_tail = g_btnq_head;
#endif
        return;
    }
    h = win_find(ws, e->x, e->y);
    if (!h) {
        WORD t = s->desk_owner >= 0 ? s->desk_owner : s->menu_apid;
        post_button(t, e, clicks);
        route_target = t;
        return;
    }
    w = win_get(h);
    if (!w) return;
    {
        APP *oa = app_by_apid(w->owner);
        WORD part;
        if (oa && oa->blocked && !w->is_dlg) {
            /* its program is waiting in a dialog: bring the dialog forward */
            WIN *d = win_get(oa->dlg);
            if (d) win_set_top(d);
            ste_sound(STE_SND_CLICK);
            btn_tail = g_btnq_head;
            return;
        }
        if (w->is_dlg && win_top(ws) != h) { win_set_top(w); btn_tail = g_btnq_head; return; }
        part = win_part(w, e->x, e->y);
        if (part == WP_WORK && w->iconified) {
            if (clicks == 2) {
                if (w->iconified == 2) win_uniconify(w, NULL);
                else send_msg8(w->owner, WM_UNICONIFY, w->handle, w->icon_save.g_x, w->icon_save.g_y,
                               w->icon_save.g_w, w->icon_save.g_h);
                btn_tail = g_btnq_head;
                return;
            }
            if (w->iconified == 2) {
                if (win_top(ws) != h) win_set_top(w);
                return;
            }
        }
        if (part == WP_WORK) {
            if (win_top(ws) == h || (w->bevent & 1)) {
                post_button(w->owner, e, clicks);
                route_target = w->owner;
            } else {
                send_msg8(w->owner, WM_TOPPED, h, 0, 0, 0, 0);
            }
            return;
        }
#ifdef XGEM_AES41
        if (part == WP_TOOLBAR) {
            WORD o = ob_find(w->toolbar, ROOT, MAX_DEPTH, e->x, e->y);
            btn_tail = g_btnq_head;
            if (win_top(ws) != h && !(w->bevent & 1)) { send_msg8(w->owner, WM_TOPPED, h, 0, 0, 0, 0); return; }
            if (o != NIL && (w->toolbar[o].ob_flags & (OF_TOUCHEXIT | OF_SELECTABLE | OF_EXIT)) && !(w->toolbar[o].ob_state & OS_DISABLED))
                send_msg8(w->owner, WM_TOOLBAR, h, o, clicks, (WORD)(Kbshift(-1) & 0x0F), 0);
            return;
        }
#endif
        window_click(ws, w, part, e->x, e->y);
        btn_tail = g_btnq_head;              /* the gadget consumed the gesture */
    }
}

static void srv_buttons(void)
{
    while (btn_tail != g_btnq_head) {
        if ((UWORD)(g_btnq_head - btn_tail) > BTNQ) btn_tail = g_btnq_head - BTNQ;
        {
            volatile BTNEV *e = &g_btnq[btn_tail % BTNQ];
            btn_tail++;
            handle_button(e);
        }
    }
}

/* GEM menus drop down when the pointer rests on a title */
static void srv_hover(void)
{
    WORD ws = G.ws[g_ptr_ws].exists ? g_ptr_ws : g_front, x, y, b, k;
    WSP *s = &G.ws[ws];
    if (g_front_req >= 0 || Bconstat(2)) return;     /* switching, or keys to handle */
    get_mouse(ws, &x, &y, &b, &k);
    if (b || s->mctrl_apid >= 0 || y >= s->mbh) return;
#ifdef XGEM_PC
    if (s->raw_pid && s->menu_apid < 0) return;
#endif
    if (menu_title_at(ws, x, y) == NIL) return;
    if (menu_track(ws, x, y)) btn_tail = g_btnq_head;
}

static void srv_reap(void)
{
    WORD i;
    long st;
    while (Pwaitpid(-1, 1, &st) > 0) ;                    /* our own children */
    for (i = 1; i < MAX_APPS; i++) {
        APP *a = &G.apps[i];
        if (a->used && Pkill(a->pid, 0) < 0) app_cleanup(a, 1);
    }
    /* VDI handles left open by programs that exited without v_clsvwk
     * (TOS programs, crashed apps, apps that skip it before Pterm) */
    i = vdi_reap_dead();
    if (i) xlog("VWKREAP", i, vdi_handles_used(), 0, 0);
}

/* ---------------------------------------------------- background priority
 * Programs on workspaces that are not displayed have their MiNT priority
 * lowered by bgnice steps, so the one the user is working with stays
 * responsive.  The amount actually taken (MiNT clamps at its limits) is
 * remembered and given back exactly when the workspace comes to the front.
 * Prenice returns the new priority in the low word, or a negative error.  */
static WORD renice(WORD pid, WORD delta, WORD *pri)
{
    long r = Prenice(pid, delta);
    if (r < 0) return 0;
    *pri = (WORD)r;
    return 1;
}

void sched_restore(APP *a)
{
    WORD p;
    if (a->nice_applied && a->pid > 0) renice(a->pid, (WORD)-a->nice_applied, &p);
    a->nice_applied = 0;
}

void sched_update(void)
{
    WORD i, front = g_front, before, after;
    for (i = 1; i < MAX_APPS; i++) {
        APP *a = &G.apps[i];
        WORD want;
        if (!a->used || a->is_server || a->pid <= 0 || a->pid == G.server_pid) continue;
        want = (G.bgnice && a->ws != front && !scr_ws_visible(a->ws)) ? G.bgnice : 0;
        if (want == a->nice_applied) continue;
        if (want == 0) { sched_restore(a); xlog("PRIUP", a->apid, a->ws, 0, 0); continue; }
        sched_restore(a);
        if (renice(a->pid, 0, &before) && renice(a->pid, want, &after)) {
            a->nice_applied = before - after;
            xlog("PRIDOWN", a->apid, a->ws, a->nice_applied, 0);
        }
    }
}

static void srv_requests(void)
{
    if (!G.req.busy || G.req.done) return;
    switch (G.req.type) {
    case RQ_WSCREATE: G.req.result = (WORD)ws_create(G.req.a, G.req.b, G.req.c, G.req.d); break;
    case RQ_WSDELETE: G.req.result = (WORD)ws_delete(G.req.a); break;
    case RQ_WALLPAPER: G.req.result = (WORD)ws_wallpaper(G.req.a, G.req.p); break;
    default: G.req.result = -1;
    }
    G.req.done = 1;
}

/* ---------------------------------------------------------------- main */
static char *env_block(char **envp)
{
    long n = 2, i;
    char *b, *p;
    for (i = 0; envp && envp[i]; i++) n += kstrlen(envp[i]) + 1;
    b = kalloc(n);
    if (!b) return NULL;
    p = b;
    for (i = 0; envp && envp[i]; i++) { kstrcpy(p, envp[i]); p += kstrlen(p) + 1; }
    *p++ = 0; *p = 0;
    return b;
}

/* Written unconditionally as the very first thing, so there is always a
 * record of whether MiNT started XGEM at all and with how much memory. */
extern void *_crt_basepage;
static void boot_marker(void)
{
    long fd, st = (long)Mxalloc(-1L, 0), alt = (long)Mxalloc(-1L, 1);
    char line[120], num[12];
    long *bp = (long *)_crt_basepage;
    Cconws("XGEM: starting\r\n");
    kstrcpy(line, "XGEM started. TPA ");
    kitoa(bp ? (bp[1] - bp[0]) / 1024 : -1, num); kstrcat(line, num);
    kstrcat(line, "K, program ");
    kitoa(bp ? (bp[3] + bp[5] + bp[7]) / 1024 : -1, num); kstrcat(line, num);
    kstrcat(line, "K, largest free ST ");
    kitoa(st / 1024, num); kstrcat(line, num);
    kstrcat(line, "K, alt ");
    kitoa(alt > 0 ? alt / 1024 : 0, num); kstrcat(line, num);
    kstrcat(line, "K\r\n");
    fd = Fcreate("C:\\XGEM\\XGEMBOOT.LOG", 0);
    if (fd >= 0) { Fwrite((short)fd, kstrlen(line), line); Fclose((short)fd); }
}

int main(int argc, char **argv, char **envp)
{
    WORD i, tick = 0, sched_front = -1;
    APP *sv;
    char cnf[160];

    boot_marker();
    Pdomain(1);

    G.dclick_ms = 250;
    G.animate = 1;
    G.iconify = ICON_ALL;
    G.depth_gadget = 1;
    G.dialogs3d = D3_ALL;
    G.screendrag = 1;
    kstrcpy(G.clipdir, "C:\\CLIPBRD");
    kstrcpy(G.path, "C:\\;C:\\XGEM\\");
    kstrcpy(G.shell, "C:\\XGEM\\XDESK.APP");
    kstrcpy(G.launcher, "C:\\XGEM\\LAUNCH.PRG");
    cnf[0] = 0;
    if (argc > 0 && argv[0] && kstrrchr(argv[0], '\\')) {
        kstrncpy0(cnf, argv[0], sizeof cnf);
        kstrcpy(kstrrchr(cnf, '\\') + 1, "LAUNCH.PRG");
        kstrcpy(G.launcher, cnf);
        kstrcpy(kstrrchr(cnf, '\\') + 1, "XGEM.CNF");
    }
    if (!(cnf[0] && load_cnf(cnf)) && !load_cnf("C:\\XGEM\\XGEM.CNF")) load_cnf("XGEM.CNF");
    Dcreate(G.clipdir);
    if (!cnf[0]) kstrcpy(G.cnfdir, "C:\\XGEM\\XGEM.LOG");
    boot_step("config", cnf_nws);
#ifdef XGEM_PC
    {   /* what menus and dialogs cover is kept in this heap: at 16 bits a pixel that is
         * 100 KB and more. A sixteenth of the memory, 512 KB to 4 MB, is added for it */
        long more = (long)Mxalloc(-1L, 3) / 16384;
        cnf_heap += more < 512 ? 512 : more > 4096 ? 4096 : more;
    }
#endif
    if (!kheap_init(cnf_heap * 1024L)) { boot_step("heap-fail", cnf_heap); mem_report("not enough memory for the AES heap"); return 1; }
    g_aes_env = env_block(envp);
    boot_step("heap", cnf_heap);
    if (cnf[0]) { kstrcpy(G.cnfdir, cnf); kstrcpy(kstrrchr(G.cnfdir, '\\') + 1, "XGEM.LOG"); }

    if (!vdi_init(cnf_vwk)) { boot_step("vdi-fail", cnf_vwk); mem_report("VDI start-up failed (workstation table or ROM fonts)"); return 1; }
#if defined(XGEM_TT) || defined(XGEM_FALCON)
    {   /* the 68030 versions drive their own machine's video hardware */
#ifdef XGEM_TT
        const WORD want = MACH_TT;
        const char *msg = "XGEM: this is the TT version - install the one for this machine\r\n";
#else
        const WORD want = MACH_FALCON;
        const char *msg = "XGEM: this is the Falcon version - install the one for this machine\r\n";
#endif
        if (g_hw.mach != want) { Cconws(msg); boot_step("wrong-machine", g_hw.mach); return 1; }
    }
#endif
    boot_step("vdi handles", g_nvwk);
    boot_step("vdi blitter", g_hw.has_blitter);
    boot_step("vdi ste", g_hw.is_ste);
    boot_step("vdi mono", g_hw.mono);
    if (!cnf_blitter) g_blit_on = 0;
    g_ste_sound_on = cnf_sound;
    ste_init(cnf_cpu16);
    boot_step("ste", 0);
    for (i = 0; i < cnf_nfonts; i++) load_font(cnf_fonts[i]);
    vdi_caller_ws = caller_ws;

    mtx_init(&G.glock, 0x5847474CL);                    /* 'XGGL' */
    G.server_pid = my_pid();
    sv = &G.apps[SERVER_APID];
    sv->used = 1; sv->is_server = 1; sv->apid = SERVER_APID; sv->pid = G.server_pid;
    kstrcpy(sv->name, "XGEM    ");
    kstrcpy(sv->regname, "XGEM");

    /* vectors first: drawing the new workspaces goes through trap #2 */
    Supexec(install_vectors);
    boot_step("vectors", 0);
#ifdef XGEM_PC
    /* From C:\\AUTO it would sit under our VDI and never be asked: it has to
     * come after the vectors. It stays resident. */
    if (cnf_gdos[0]) boot_step("gdos", Pexec(0, cnf_gdos, "\0", NULL));
#endif
    {
        /* Put the IKBD into relative mouse mode with buttons reported in
         * the packets, exactly as the ROM VDI's v_opnwk does.  Nothing
         * else does this once XGEM replaces the VDI.                    */
        static char mparam[4] = { 0, 0, 1, 1 };   /* topmode, buttons, xthresh, ythresh */
        Initmous(1, (void *)mparam, (void *)xgem_mousevec);
    }
    boot_step("mouse", 0);
    if (cnf_nws == 0) {
        cnf_ws[0].rez = scr_default_rez();
        cnf_ws[0].theme = -1;
        cnf_nws = 1;
    } else
        for (i = 0; i < cnf_nws; i++) {
            WORD r = scr_rez_parse(cnf_ws[i].rezs);
            if (r < 0) r = (WORD)katoi(cnf_ws[i].rezs);     /* a bare number */
            cnf_ws[i].rez = r;
        }
    for (i = 0; i < cnf_nws; i++) {
        WORD ws = (WORD)ws_create(cnf_ws[i].rez, cnf_ws[i].w, cnf_ws[i].h, 0);
        /* a mode this machine or monitor cannot show: the first workspace
         * still comes up, in the mode the machine booted in */
        if (ws < 0 && i == 0) ws = (WORD)ws_create(scr_default_rez(), 0, 0, 0);
        if (ws >= 0 && cnf_ws[i].name[0]) kstrncpy0(g_surf[ws].name, cnf_ws[i].name, 16);
        if (ws >= 0 && cnf_ws[i].theme >= 0) th_apply(ws, cnf_ws[i].theme, 1);
        boot_step("workspace", ws);
    }
    if (!G.ws[0].exists) {
        Supexec(uninstall_vectors);
        boot_step("workspace-fail", cnf_ws[0].rez);
        mem_report("could not create the first workspace");
        Cconws("XGEM: check the workspace= lines in XGEM.CNF for this monitor\r\n");
        return 1;
    }

    g_front_req = 0;
    for (i = 0; i < cnf_nwp; i++)
        if (cnf_wp_ws[i] >= 0 && cnf_wp_ws[i] < XG_MAXWS && G.ws[cnf_wp_ws[i]].exists)
            ws_wallpaper(cnf_wp_ws[i], cnf_wp[i]);
    for (i = 0; i < XG_MAXWS; i++) if (G.ws[i].exists) {
        menu_draw_bar(i);
        boot_step("menubar", i);
        srv_launch_shell(i);
        boot_step("desktop pid", G.ws[i].shell_pid);
    }
    for (i = 0; i < G.nautorun; i++)
#ifdef XGEM_PC
    {
    {                                   /* in its own directory, as the desktop starts it */
        char dir[128], *e;
        kstrcpy(dir, G.autorun[i]);
        for (e = dir + kstrlen(dir); e > dir && *e != '\\'; e--) ;
        if (e > dir + 1 && dir[1] == ':') {
            Dsetdrv((short)(ktoupper(dir[0]) - 'A'));
            e[e == dir + 2] = 0;        /* C:\ keeps its backslash */
            Dsetpath(dir + 2);
        }
    }
#endif
        boot_step("autorun pid", launch_program(G.autorun_ws[i] >= 0 ? G.autorun_ws[i] : 0, G.autorun[i], "\0", auto_gem(G.autorun[i]), AUTO_ACC(G.autorun[i])));
#ifdef XGEM_PC
    }
#endif
    boot_step("running", 0);
    boot_done();

    for (;;) {
        Fselect(20, NULL, NULL, NULL);
        srv_requests();
#ifdef XGEM_PC
        pc_follow();
        if (pc_repaint && !pc_lent) {
            pc_repaint = 0;
            for (i = 0; i < XG_MAXWS; i++) if (G.ws[i].exists) th_apply(i, TH(i), 1);
        }
#endif
        if (g_log_on) xlog_flush(G.cnfdir[0] ? G.cnfdir : "C:\\XGEM\\XGEM.LOG");
        srv_keys();
        srv_buttons();
        if ((tick & 3) == 0) srv_hover();
#ifdef XGEM_PC
        if ((tick & 7) == 0)
            for (i = 0; i < XG_MAXWS; i++)
                if (G.ws[i].exists && G.ws[i].raw_pid && Pkill(G.ws[i].raw_pid, 0) < 0) {
                    G.ws[i].raw_pid = 0;                    /* it has ended */
                    if (!G.ws[i].close_when_empty) th_apply(i, TH(i), 1);
                    else tick = 49;                         /* and its screen goes now */
                }
#endif
        /* deferred bar redraws only while nobody holds that screen, so a
         * program busy drawing never stalls hot keys and clicks here */
        for (i = 0; i < XG_MAXWS; i++)
            if (G.ws[i].exists && G.ws[i].want_redraw_bar && G.ws[i].scr.owner < 0) menu_draw_bar(i);
#ifdef XGEM_PC
        if (G.want_status) {
            G.want_status = 0;
            for (i = 0; i < XG_MAXWS; i++)
                if (G.ws[i].exists && scr_ws_visible(i) && G.ws[i].scr.owner < 0) menu_draw_status(i);
        }
        if (G.status[0] && !app_by_apid(G.status_apid)) {
            G.status[0] = 0;
            for (i = 0; i < XG_MAXWS; i++) G.ws[i].want_redraw_bar = 1;
        }
#endif
        if (g_front != sched_front) { sched_front = g_front; sched_update(); }
        if (++tick % 50 == 0) {
            srv_reap();
            sched_update();             /* programs started since the last pass */
            for (i = 1; i < XG_MAXWS; i++)
                if (G.ws[i].exists && G.ws[i].close_when_empty && ws_napps(i) == 0) {
#ifdef XGEM_PC
                    if (G.ws[i].raw_pid) continue;
                    if (i == g_front) {
                        WORD t = G.ws[i].back;
                        ws_switch(t >= 0 && t < XG_MAXWS && t != i && G.ws[t].exists ? t : 0);
                        continue;
                    }
#endif
                    if (i == g_front) { xlog("WSCLOSE", i, 0, 0, 0); ws_switch(0); }
                    else ws_delete(i);
                }
        }
    }
    return 0;
}
