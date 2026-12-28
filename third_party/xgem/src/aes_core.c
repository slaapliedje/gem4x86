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
 * aes_core.c - AES dispatcher, locks, application table, event queues,
 *              appl_*, evnt_*, scrp_*, the XGEM extensions and the XBIOS
 *              screen hooks.
 *
 * Event delivery: every application owns a ring of EVRECs in shared
 * memory plus a MiNT FIFO (U:\PIPE\XGEM.nn).  A poster appends to the
 * ring and, only if the target is asleep, writes one byte to its FIFO.
 * The target sleeps in Fselect() on that FIFO, so a waiting application
 * costs no CPU at all and wakes immediately - in its own process.
 */
#include "aes.h"

AESG G;

/* ----------------------------------------------------------- debug log
 * XGEM.CNF "log=on": events that matter for input/workspace problems are
 * queued here from any process and written to XGEM.LOG by the server.  */
#define LOGN 96
static char logq[LOGN][48];
static volatile UWORD logh, logt;
static volatile char loglk;
WORD g_log_on;
static long logfd = -1;

static char *lnum(char *p, long v)
{
    char t[12];
    kitoa(v, t);
    *p++ = ' ';
    kstrcpy(p, t);
    return p + kstrlen(t);
}

void xlog(const char *tag, WORD a, WORD b, WORD c, WORD d)
{
    char *p;
    if (!g_log_on) return;
    while (!tas_try(&loglk)) Syield();
    if ((UWORD)(logh - logt) < LOGN) {
        p = logq[logh % LOGN];
        p = lnum(p, (long)g_hz200) - 0;
        p[0] = ' '; kstrncpy0(p + 1, tag, 12); p += kstrlen(p);
        p = lnum(p, a); p = lnum(p, b); p = lnum(p, c); p = lnum(p, d);
        p = lnum(p, my_pid());
        logh++;
    }
    tas_release(&loglk);
}

void xlog_flush(const char *path)        /* server only */
{
    if (!g_log_on) return;
    if (logfd < 0) {
        logfd = Fopen(path, 1);                  /* append after the boot trace */
        if (logfd >= 0) Fseek(0, (short)logfd, 2);
        else logfd = Fcreate(path, 0);
        if (logfd < 0) { g_log_on = 0; return; }
        Fwrite((short)logfd, 33, "XGEM log: hz200 event a b c d pid");
        Fwrite((short)logfd, 2, "\r\n");
    }
    while (logt != logh) {
        char *l = logq[logt % LOGN];
        Fwrite((short)logfd, kstrlen(l), l);
        Fwrite((short)logfd, 2, "\r\n");
        logt++;
    }
}

/* ---------------------------------------------------------------- locks */
WORD my_pid(void) { return (WORD)Pgetpid(); }

void mtx_init(MUTEX *m, long id)
{
    m->id = id; m->owner = -1; m->count = 0;
    Psemaphore(1, id, 0);             /* remove a stale one from a crash */
    Psemaphore(0, id, 0);             /* create: the creator owns it ... */
    Psemaphore(3, id, 0);             /* ... so release it right away    */
}

int mtx_lock(MUTEX *m, long timeout)
{
    WORD pid = my_pid();
    if (m->owner == pid) { m->count++; return 1; }
    if (Psemaphore(2, m->id, timeout) < 0) return 0;
    m->owner = pid; m->count = 1;
    return 1;
}

void mtx_unlock(MUTEX *m)
{
    if (m->owner != my_pid()) return;
    if (--m->count <= 0) { m->count = 0; m->owner = -1; Psemaphore(3, m->id, 0); }
}

/* MiNT frees semaphores of a terminated process; forget its ownership. */
void mtx_reap(MUTEX *m, WORD deadpid)
{
    if (m->owner == deadpid) { m->owner = -1; m->count = 0; }
}

/* ----------------------------------------------------------- app table */
APP *app_by_pid(WORD pid)
{
    WORD i;
    for (i = 0; i < MAX_APPS; i++)
        if (G.apps[i].used && G.apps[i].pid == pid) return &G.apps[i];
    return NULL;
}

APP *app_by_apid(WORD apid)
{
    if (apid < 0 || apid >= MAX_APPS || !G.apps[apid].used) return NULL;
    return &G.apps[apid];
}

APP *cur_app(void) { return app_by_pid(my_pid()); }

WORD app_ws(APP *a)
{
    if (a) return a->ws;
    return g_front;
}

WORD ctx_vh(WORD ws)
{
    APP *a = cur_app();
    if (a && !a->is_server && a->ws == ws && a->vh) return a->vh;
    return G.ws[ws].svh;
}

WORD ws_napps(WORD ws)
{
    WORD i, n = 0;
    for (i = 1; i < MAX_APPS; i++) if (G.apps[i].used && G.apps[i].ws == ws) n++;
    return n;
}

void aes_sleep(WORD ms)
{
    if (ms <= 0) { Syield(); return; }
    Fselect((unsigned short)ms, NULL, NULL, NULL);
}

static ULONG now_ms(void) { return g_hz200 * 5; }

void get_mouse(WORD ws, WORD *x, WORD *y, WORD *b, WORD *k)
{
    SURFACE *s = &g_surf[ws];
    *x = s->mx; *y = s->my;
    *b = (ws == g_front || scr_ws_visible(ws)) ? g_mb : 0;
    *k = (WORD)(Kbshift(-1) & 0x0F);
}

/* ------------------------------------------------------------- queues */
static void q_lock(APP *a)   { while (!tas_try(&a->qlock)) Syield(); }
static void q_unlock(APP *a) { tas_release(&a->qlock); }

static void wake(APP *a)
{
    long fd;
    char c = 1;
    if (!a->waiting) return;
    fd = Fopen(a->pipename, 1 | 0x100);      /* write, O_NDELAY */
    if (fd >= 0) { Fwrite((short)fd, 1, &c); Fclose((short)fd); }
}

static void q_remove(APP *a, UWORD idx)
{
    UWORD j;
    for (j = idx; (UWORD)(j + 1) != a->qh; j++) a->q[j % EVQ] = a->q[(j + 1) % EVQ];
    a->qh--;
}

int post_event(APP *a, WORD type, const WORD *d, WORD n)
{
    EVREC *r;
    if (!a || !a->used) return 0;
    q_lock(a);
    if ((UWORD)(a->qh - a->qt) >= EVQ) {           /* full: drop oldest input */
        UWORD i;
        for (i = a->qt; i != a->qh; i++)
            if (a->q[i % EVQ].type == EV_BUTTON || a->q[i % EVQ].type == EV_KEY) { q_remove(a, i); break; }
        if ((UWORD)(a->qh - a->qt) >= EVQ) { q_unlock(a); return 0; }
    }
    r = &a->q[a->qh % EVQ];
    r->type = type; r->len = n * 2;
    kmemset(r->d, 0, sizeof r->d);
    kmemcpy(r->d, d, n * 2);
    a->qh++;
    q_unlock(a);
    wake(a);
    return 1;
}

/* WM_REDRAWs for the same window are merged into one bounding box. */
int post_msg(WORD apid, const WORD *msg)
{
    APP *a = app_by_apid(apid);
    if (!a) return 0;
    if (msg[0] == WM_REDRAW) {
        UWORD i;
        q_lock(a);
        for (i = a->qt; i != a->qh; i++) {
            EVREC *r = &a->q[i % EVQ];
            if (r->type == EV_MSG && r->d[0] == WM_REDRAW && r->d[3] == msg[3]) {
                WORD x1 = kmin(r->d[4], msg[4]), y1 = kmin(r->d[5], msg[5]);
                WORD x2 = kmax(r->d[4] + r->d[6], msg[4] + msg[6]);
                WORD y2 = kmax(r->d[5] + r->d[7], msg[5] + msg[7]);
                r->d[4] = x1; r->d[5] = y1; r->d[6] = x2 - x1; r->d[7] = y2 - y1;
                q_unlock(a);
                return 1;
            }
        }
        q_unlock(a);
    }
    return post_event(a, EV_MSG, msg, 8);
}

void send_msg8(WORD apid, WORD type, WORD a3, WORD a4, WORD a5, WORD a6, WORD a7)
{
    WORD m[8];
    APP *me = cur_app();
    m[0] = type; m[1] = me ? me->apid : 0; m[2] = 0;
    m[3] = a3; m[4] = a4; m[5] = a5; m[6] = a6; m[7] = a7;
    post_msg(apid, m);
}

/* appl_write with arbitrary length: one EV_MSG + EV_MSGMORE chunks. */
static WORD do_appl_write(WORD apid, WORD len, const WORD *buf)
{
    APP *a = app_by_apid(apid);
    WORD chunks, i;
#ifdef XGEM_AES41
    /* to the desktop, as programs know it: application 0.  Every workspace's */
    if (apid == 0 && len >= 8 && buf[0] == SH_WDRAW) {
        WORD m[8];
        kmemset(m, 0, 16);
        kmemcpy(m, buf, kmin(len, 16));
        for (i = 0; i < XG_MAXWS; i++) {
            APP *d = G.ws[i].exists ? app_by_pid(G.ws[i].shell_pid) : NULL;
            if (d) post_msg(d->apid, m);
        }
        return 1;
    }
#endif
    if (!a || len <= 0) return 0;
    if (len <= 16) {
        WORD m[8];
        kmemset(m, 0, 16);
        kmemcpy(m, buf, len);
        return (WORD)post_msg(apid, m);
    }
    chunks = (len + 15) / 16;
    q_lock(a);
    if ((UWORD)(a->qh - a->qt) + chunks > EVQ) { q_unlock(a); return 0; }
    for (i = 0; i < chunks; i++) {
        EVREC *r = &a->q[a->qh % EVQ];
        WORD n = kmin(16, len - i * 16);
        r->type = i ? EV_MSGMORE : EV_MSG;
        r->len = i ? n : len;
        kmemset(r->d, 0, 16);
        kmemcpy(r->d, (const char *)buf + i * 16, n);
        a->qh++;
    }
    q_unlock(a);
    wake(a);
    return 1;
}

/* ---------------------------------------------------------- evnt_multi */
typedef struct {
    WORD flags, bclk, bmask, bstate;
    WORD m1f; GRECT m1; WORD m2f; GRECT m2;
    long tms;
    WORD *msg;
    WORD out[7];          /* events, mx, my, mb, ks, kr, clicks */
} EVP;

static int btn_match(WORD clk, WORD mask, WORD want, WORD state)
{
#ifdef XGEM_PC
    /* 0x100 asks for anything but that state: 0x102, 3, 0 is "either button
     * goes down", which the release that follows must not be, as for Atari's AES */
    if (clk & 0x100) return (state & mask) != (want & mask);
#endif
    if (clk & 0x100) {
        WORD i;
        for (i = 0; i < 4; i++)
            if ((mask >> i) & 1)
                if (((state >> i) & 1) == ((want >> i) & 1)) return 1;
        return 0;
    }
    return (state & mask) == (want & mask);
}

static void drain_pipe(APP *a)
{
    long n = 0;
    char buf[64];
    if (Fcntl(a->pipe_r, (long)&n, 0x4601) < 0) n = 1;   /* FIONREAD */
    while (n > 0) {
        long k = n > 64 ? 64 : n;
        if (Fread(a->pipe_r, k, buf) <= 0) break;
        n -= k;
    }
}

static WORD evnt_core(APP *a, EVP *e)
{
    ULONG start = now_ms();
    WORD ws = app_ws(a);

    for (;;) {
        WORD ev = 0, mx, my, mb, ks;
        UWORD i;

        if (a) a->waiting = 1;           /* set BEFORE checking the queue */
        get_mouse(ws, &mx, &my, &mb, &ks);
        e->out[1] = mx; e->out[2] = my; e->out[3] = mb; e->out[4] = ks;

        if (a) {
            q_lock(a);
            for (i = a->qt; i != a->qh; i++) {
                EVREC *r = &a->q[i % EVQ];
                if (r->type == EV_MSG && (e->flags & MU_MESAG)) {
                    if (e->msg) kmemcpy(e->msg, r->d, 16);
                    q_remove(a, i);
                    ev |= MU_MESAG;
                    break;
                }
                if (r->type == EV_KEY && (e->flags & MU_KEYBD)) {
                    e->out[5] = r->d[0]; e->out[4] = r->d[1];
                    q_remove(a, i);
                    ev |= MU_KEYBD;
                    break;
                }
                if (r->type == EV_BUTTON && (e->flags & MU_BUTTON)) {
                    WORD st = r->d[0], clicks = r->d[1];
                    if (btn_match(e->bclk, e->bmask, e->bstate, st)) {
                        e->out[1] = r->d[2]; e->out[2] = r->d[3]; e->out[3] = st;
                        e->out[4] = r->d[4]; e->out[6] = clicks;
                        q_remove(a, i);
                        ev |= MU_BUTTON;
                        break;
                    }
                    q_remove(a, i);       /* stale transition: state has moved on */
                    i--;
                }
            }
            q_unlock(a);
        }

        /* a release wait is level triggered, as in GEM */
        if (!(ev & MU_BUTTON) && (e->flags & MU_BUTTON) && !(e->bclk & 0x100)
            && (e->bstate & e->bmask) == 0 && (mb & e->bmask) == 0
            && (!a || a->qh == a->qt) && e->bclk <= 1) {
            ev |= MU_BUTTON; e->out[6] = 1;
        }
        if (e->flags & MU_M1)
            if (rc_inside(mx, my, &e->m1) != (e->m1f != 0)) ev |= MU_M1;
        if (e->flags & MU_M2)
            if (rc_inside(mx, my, &e->m2) != (e->m2f != 0)) ev |= MU_M2;
        if ((e->flags & MU_TIMER) && (long)(now_ms() - start) >= e->tms) ev |= MU_TIMER;

        if (ev) {
            if (a) a->waiting = 0;
            e->out[0] = ev;
            return ev;
        }

        /* sleep until woken, the timer runs out, or (for M1/M2) 20 ms */
        {
            long left = 1000;
            if (e->flags & MU_TIMER) {
                long rem = e->tms - (long)(now_ms() - start);
                if (rem < left) left = rem < 1 ? 1 : rem;
            }
            if (e->flags & (MU_M1 | MU_M2)) left = kmin((WORD)left, 20);
            if (a && a->pipe_r > 0) {
                long rfd = 1L << a->pipe_r;
                if (Fselect((unsigned short)left, &rfd, NULL, NULL) > 0) drain_pipe(a);
            } else {
                aes_sleep((WORD)kmin((WORD)left, 20));
            }
        }
    }
}

/* Sleep until something is posted to us (or ms elapse). */
static void wait_wake(APP *a, WORD ms)
{
    long rfd;
    if (!a || a->pipe_r <= 0) { aes_sleep(20); return; }
    a->waiting = 1;
    rfd = 1L << a->pipe_r;
    if (Fselect((unsigned short)ms, &rfd, NULL, NULL) > 0) drain_pipe(a);
    a->waiting = 0;
}

/* evnt_multi-style wait used by form_do and friends inside the AES. */
WORD aes_evnt(APP *a, WORD flags, WORD bclk, WORD bmask, WORD bstate, long tms, WORD *msg, WORD *out7)
{
    EVP e;
    kmemset(&e, 0, sizeof e);
    e.flags = flags; e.bclk = bclk; e.bmask = bmask; e.bstate = bstate;
    e.tms = tms; e.msg = msg;
    evnt_core(a, &e);
    if (out7) kmemcpy(out7, e.out, sizeof e.out);
    return e.out[0];
}

static WORD evnt_simple(APP *a, WORD flags, WORD *msg, long tms, WORD *out)
{
    EVP e;
    kmemset(&e, 0, sizeof e);
    e.flags = flags; e.msg = msg; e.tms = tms;
    evnt_core(a, &e);
    if (out) kmemcpy(out, e.out, sizeof e.out);
    return e.out[0];
}

static WORD do_appl_read(APP *a, WORD id, WORD len, WORD *buf)
{
    WORD got = 0;
    if (!a) return 0;
    while (got < len) {
        UWORD i;
        int found = 0;
        a->waiting = 1;                  /* before scanning: no lost wakeup */
        q_lock(a);
        for (i = a->qt; i != a->qh; i++) {
            EVREC *r = &a->q[i % EVQ];
            if (r->type == EV_MSG || r->type == EV_MSGMORE) {
                WORD n = kmin(16, len - got);
                kmemcpy((char *)buf + got, r->d, n);
                got += n;
                q_remove(a, i);
                found = 1;
                break;
            }
        }
        q_unlock(a);
#ifdef XGEM_AES41
        if (!found && id == -1) { a->waiting = 0; break; }      /* only what is there */
#else
        (void)id;
#endif
        if (!found) wait_wake(a, 1000);
    }
#ifdef XGEM_AES41
    if (id == -1 && !got) return 0;
#endif
    return 1;
}

/* ------------------------------------------------------------ appl_* */
static void app_name_from_path(char *dst, const char *path)
{
    const char *p = kstrrchr(path, '\\'), *q;
    WORD i;
    if (!p) p = kstrrchr(path, ':');
    p = p ? p + 1 : path;
    q = p;
    for (i = 0; i < 8 && *q && *q != '.'; i++) dst[i] = (char)ktoupper(*q++);
    for (; i < 8; i++) dst[i] = ' ';
    dst[8] = 0;
}

/* Find our own process name in U:\PROC (entries are NAME.pid). */
static void name_from_proc(char *dst, WORD pid)
{
    long dh = Dopendir("U:\\PROC", 0);
    char ent[64], num[8];
    kitoa(pid, num);
    kstrcpy(dst, "        ");
    if (dh < 0) return;
    while (Dreaddir(64, dh, ent) == 0) {
        char *dot = kstrrchr(ent + 4, '.');
        if (dot && !kstrcmp(dot + 1, num)) { *dot = 0; app_name_from_path(dst, ent + 4); break; }
    }
    Dclosedir(dh);
}

static WORD do_appl_init(AESPB *pb)
{
    WORD pid = my_pid(), i, ws = -1;
    APP *a = app_by_pid(pid), *parent;
    char num[8];

    if (!a) {
        mtx_lock(&G.glock, -1);
        for (i = 1; i < MAX_APPS; i++) if (!G.apps[i].used) break;
        if (i == MAX_APPS) { mtx_unlock(&G.glock); return -1; }
        a = &G.apps[i];
        kmemset(a, 0, sizeof *a);
        a->apid = i; a->pid = pid; a->ppid = (WORD)Pgetppid();
        a->used = 1;
        mtx_unlock(&G.glock);

        ws = pending_claim(a->ppid, a);
        if (ws < 0 && (parent = app_by_pid(a->ppid)) != NULL) ws = parent->ws;
        if (ws < 0 || !G.ws[ws].exists) ws = g_front;
        a->ws = ws;
        /* MiNT copies the parent's priority into the child: if the parent
         * was lowered (bgnice), so is this program - count it as applied
         * so it gets it back when its workspace comes to the front */
        if ((parent = app_by_pid(a->ppid)) != NULL && !parent->is_server)
            a->nice_applied = parent->nice_applied;
        if (a->cmd && a->cmd[0]) app_name_from_path(a->name, a->cmd);
        else name_from_proc(a->name, pid);
        a->vh = vdi_open_virtual(ws);
        a->last_btn_target = -1;

        kstrcpy(a->pipename, "U:\\PIPE\\XGEM.");
        kitoa(a->apid, num);
        kstrcat(a->pipename, num);
        Fdelete(a->pipename);
        a->pipe_r = (WORD)Fcreate(a->pipename, 0);
        a->pipe_w = a->pipe_r > 0 ? (WORD)Fopen(a->pipename, 1) : -1;
        if (a->pipe_r < 0) a->pipe_r = -1;
    }
    a->global = pb->global;
    if (pb->global) {
        pb->global[0] = AES_VERSION;
        pb->global[1] = -1;
        pb->global[2] = a->apid;
        pb->global[10] = g_surf[a->ws].planes;
        pb->global[13] = 0; pb->global[14] = 0;
    }
    /* first app with a menu on an empty workspace gets the bar later */
    return a->apid;
}

#ifdef XGEM_PC
extern const MFORM forms[];                      /* aes_form.c: 0 is the arrow */
#endif
void app_cleanup(APP *a, int dead)
{
    WORD ws = a->ws, apid = a->apid, i;
    WSP *w = &G.ws[ws];
    APP *parent;

    if (!a->used || a->is_server) return;
    if (dead) {
        /* MiNT has already freed the dead program's memory */
        for (i = 1; i <= MAX_WIN; i++)
            if (G.wins[i].used && G.wins[i].owner == apid) { G.wins[i].bs_mem = NULL; G.wins[i].bs.fd_addr = NULL; }
    }
    dlg_end_all(a);
    win_close_all_of(apid);

    if (w->mctrl_apid == apid) w->mctrl_apid = -1;
    if (dead) {
        mtx_reap(&w->scr, a->pid);
        mtx_reap(&w->mctrl, a->pid);
        mtx_reap(&G.glock, a->pid);
        kheap_reap(a->pid);
        vdi_reap_owner(a->pid);         /* workstations it never closed */
        if (a->qlock) tas_release(&a->qlock);
    } else {
        while (w->scr.owner == a->pid) mtx_unlock(&w->scr);
        while (w->mctrl.owner == a->pid) mtx_unlock(&w->mctrl);
        if (a->pipe_w > 0) Fclose(a->pipe_w);
        if (a->pipe_r > 0) Fclose(a->pipe_r);
    }
#ifdef XGEM_PC
    if (w->raw_pid == a->pid && !dead) a->mouse_hidden = 0;     /* it goes on without the AES, and without a pointer */
#endif
    if (a->mouse_hidden && a->vh) {
        for (i = 0; i < a->mouse_hidden; i++) xv_mouse_on(a->vh);
    }
    if (w->desk_owner == apid) {
        w->desk_tree = NULL; w->desk_owner = -1;
        if (mtx_lock(&w->scr, dead ? 2000 : -1)) {
            draw_desktop(ws, &w->desk);
            mtx_unlock(&w->scr);
        }
    }
    a->menu = NULL;
#ifdef XGEM_AES41
    menu_detach_all(apid);
#endif
    if (w->menu_apid == apid) { w->menu_apid = -1; ws_pick_menu(ws); }
#ifdef XGEM_PC
    if (a->mf_cur.mf_nplanes && w->phys) {      /* its pointer (an hourglass, say) goes with it */
        APP *n = app_by_apid(w->menu_apid);
        xv_mform(w->phys, n && n != a && n->mf_cur.mf_nplanes ? &n->mf_cur : &forms[0]);
    }
#endif
    if (a->vh) vdi_close_handle(a->vh);
    if (!dead) sched_restore(a);        /* appl_exit but still running */
    a->nice_applied = 0;
    if (w->shell_pid == a->pid) w->shell_pid = -1;

    parent = app_by_pid(a->ppid);
    if (a->cmd) { kfree(a->cmd); a->cmd = NULL; }
    mtx_lock(&G.glock, -1);
    a->used = 0;
    a->pid = -1;
    mtx_unlock(&G.glock);
    xlog("APPEXIT", apid, dead, ws, 0);
    if (parent) send_msg8(parent->apid, CH_EXIT, apid, 0, 0, 0, 0);
    menu_draw_bar(ws);
}

static WORD do_appl_find(void *name)
{
    ULONG v = (ULONG)name;
    WORD i;
    APP *me = cur_app();
    if (!name) return me ? me->apid : -1;
    if ((v & 0xFFFF0000UL) == 0xFFFF0000UL) {           /* pid -> apid */
        APP *a = app_by_pid((WORD)(v & 0xFFFF));
        return a ? a->apid : -1;
    }
    if ((v & 0xFFFF0000UL) == 0xFFFE0000UL) {           /* apid -> pid */
        APP *a = app_by_apid((WORD)(v & 0xFFFF));
        return a ? a->pid : -1;
    }
    for (i = 0; i < MAX_APPS; i++)
        if (G.apps[i].used && !kstrnicmp(G.apps[i].name, name, 8)) return i;
    return -1;
}

static WORD do_appl_search(APP *a, WORD mode, char *name, WORD *type, WORD *id)
{
    WORD i;
    if (!a) return 0;
    if (mode == 2) {                          /* the shell of our workspace */
        APP *s = app_by_pid(G.ws[a->ws].shell_pid);
        if (!s) return 0;
        kstrncpy0(name, s->name, 9); *type = 2 | 8; *id = s->apid;
        return 1;
    }
    if (mode == 0) a->search_idx = 0;
    for (i = a->search_idx; i < MAX_APPS; i++)
        if (G.apps[i].used) {
            APP *t = &G.apps[i];
            kstrncpy0(name, t->name, 9);
            *type = t->is_server ? 1 : t->is_acc ? 4 : 2;
            *id = t->apid;
            a->search_idx = i + 1;
            return 1;
        }
    return 0;
}

static WORD do_appl_getinfo(WORD type, WORD *out)
{
    WORD ws = app_ws(cur_app());
    SURFACE *s = &g_surf[ws];
    FONTHDR *big = font_for(1, surf_hires(s) ? 13 : 6, 0), *small = font_for(1, 4, 0);
    kmemset(out + 1, 0, 8);
    switch (type) {
    case 0: out[1] = big ? big->form_height : 8; out[2] = 1; out[3] = 0; return 1;
    case 1: out[1] = small ? small->form_height : 6; out[2] = 1; out[3] = 0; return 1;
    case 2: out[1] = s->rez; out[2] = surf_npens(s); out[3] = 0; out[4] = 1; return 1;
    case 3: out[1] = 0; return 1;
    case 4: out[1] = 1; out[2] = 1; out[3] = 1; out[4] = 1; return 1;
    case 5: return 1;
    case 6:
#ifdef XGEM_AES41
        out[1] = 1; out[2] = 1; out[3] = 1;     /* appl_read, shel_get, menu_bar(-1) */
#endif
        return 1;
    case 7: return 1;
    case 8: out[1] = 1; out[2] = 1; return 1;
    case 9:
#ifdef XGEM_AES41
        out[1] = 1; out[2] = 1; out[4] = 1;     /* submenus, popups, the tree in MN_SELECTED */
#endif
        return 1;
    case 10: out[1] = 10 | 0x0400; out[2] = 0; out[3] = 0; out[4] = 0; return 1;
    case 11:   /* wind_get/set extras, window messages, components */
        out[1] = 0x0001 | 0x0002 | 0x0010 | 0x0020 | 0x0040 | 0x0080 | 0x0100;
#ifdef XGEM_AES41
        out[1] |= 0x0004;                       /* WF_COLOR */
#endif
        out[2] = 0; out[3] = (G.iconify != ICON_OFF ? 0x0001 : 0) | (G.depth_gadget ? 0x0002 : 0);
        out[4] = 0x0001;
        return 1;
    case 12: out[1] = 0x0001 | 0x0002 | 0x0004 | 0x0008 | 0x0020 | 0x0040 | 0x0080 | 0x0100 | 0x0200;
#ifdef XGEM_AES41
        out[3] = 0x0001;                        /* WM_ICONIFY says where */
#endif
        return 1;
    case 13: out[1] = 0; out[2] = 0; out[3] = 0; out[4] = 0;
#ifdef XGEM_AES41
        out[1] = G.dialogs3d != D3_OFF && th_get(ws)->is3d;
        out[2] = 1;                             /* objc_sysvar */
#endif
        return 1;
    case 14: return 1;
    case XGI_INFO: out[1] = 1; out[2] = XGEM_VERSION; out[3] = XG_MAXWS; out[4] = g_blit_on; return 1;
    case XGI_THEME: out[1] = TH(ws); out[2] = th_get(ws)->look; return 1;
    case XGI_INFO + 1: out[1] = G.desk_all; out[2] = 0; out[3] = 0; out[4] = 0; return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ scrp_* */
static WORD do_scrp(WORD op, char *path)
{
    if (!path) return 0;
    if (op == 80) {
        kstrcpy(path, G.clipdir);
    } else {
        kstrncpy0(G.clipdir, path, sizeof G.clipdir);
    }
    return 1;
}

/* ---------------------------------------------------- server requests */
static WORD srv_req(WORD type, WORD a, WORD b, WORD c, WORD d, const char *req_p);

WORD server_request_p(WORD type, WORD a, const char *p) { return srv_req(type, a, 0, 0, 0, p); }
WORD server_request(WORD type, WORD a, WORD b, WORD c, WORD d) { return srv_req(type, a, b, c, d, NULL); }

static WORD srv_req(WORD type, WORD a, WORD b, WORD c, WORD d, const char *req_p)
{
    WORD r;
    APP *me = cur_app();
    if (me && me->is_server) {
        if (type == RQ_WSCREATE) return (WORD)ws_create(a, b, c, d);
        if (type == RQ_WSDELETE) return (WORD)ws_delete(a);
        if (type == RQ_WALLPAPER) return (WORD)ws_wallpaper(a, req_p);
        return -1;
    }
    while (!tas_try(&G.reqlock)) aes_sleep(10);
    G.req.p = req_p;
    G.req.type = type; G.req.a = a; G.req.b = b; G.req.c = c; G.req.d = d;
    G.req.done = 0;
    G.req.busy = 1;
    while (!G.req.done) aes_sleep(20);
    r = G.req.result;
    G.req.busy = 0;
    tas_release(&G.reqlock);
    return r;
}

/* ------------------------------------------------- XGEM extensions */
static WORD do_xgem(WORD op, WORD *in, WORD *out, void **ain)
{
    APP *a = cur_app();
    WORD ws = in[0];
    switch (op) {
    case XG_WSINFO: {
        XG_WSDATA *d = ain[0];
        SURFACE *s;
        if (ws < 0 || ws >= XG_MAXWS || !d) return 0;
        s = &g_surf[ws];
        kmemset(d, 0, sizeof *d);
        d->ws = ws; d->exists = s->exists && G.ws[ws].exists;
        if (!d->exists) return 1;
        d->rez = s->rez; d->width = s->w; d->height = s->h;
        d->disp_w = s->dw; d->disp_h = s->dh; d->planes = s->planes;
        d->napps = ws_napps(ws); d->front = (ws == g_front);
        kstrncpy0(d->name, s->name, 16);
        { WORD i; for (i = 0; i < 16; i++) d->palette[i] = surf_get_stcolor(s, i); }
        d->theme = TH(ws);
        return 1;
    }
    case XG_WSCREATE:
#ifdef XGEM_PC
        ws = server_request(RQ_WSCREATE, in[0], in[1], in[2], in[3]);
        if (ws > 0) G.ws[ws].back = vdi_caller_ws();
        return ws;
    case XG_RAWSCREEN: {
        XG_RAW *r = ain[0];
        SURFACE *s;
        if (in[0] == 2) {                       /* the caller moves to workspace in[1] */
            WORD i, to = in[1];
            WSP *w;
            if (!a || a->is_server || to <= 0 || to >= XG_MAXWS || !G.ws[to].exists || ws_napps(to)) return 0;
            w = &G.ws[a->ws];
            if (a->menu || w->desk_owner == a->apid || w->mctrl.owner == a->pid || w->scr.owner == a->pid) return 0;
            for (i = 1; i <= MAX_WIN; i++) if (G.wins[i].used && G.wins[i].owner == a->apid) return 0;
            for (i = 0; i < a->mouse_hidden; i++) xv_mouse_on(a->vh);      /* hidden there, not here any more */
            vdi_move_owner(a->pid, to);
            for (i = 0; i < a->mouse_hidden; i++) xv_mouse_off(a->vh);
            if (a->mf_cur.mf_nplanes) xv_mform(a->vh, &a->mf_cur);
            G.ws[to].close_when_empty = 1;
            a->ws = to;
            sched_update();
            xlog("MOVEAPP", a->apid, to, 0, 0);
            return 1;
        }
        ws = vdi_caller_ws();
        if (!r || r->size != sizeof *r || ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return 0;
        s = &g_surf[ws];
        r->base = s->base; r->bpl = s->bpl; r->w = s->w; r->h = s->h; r->planes = s->planes;
        r->handle = G.ws[ws].phys; r->ws = ws;
        r->alone = ws > 0 && G.ws[ws].shell_pid < 0 && ws_napps(ws) <= (a ? 1 : 0)
                   && (!G.ws[ws].raw_pid || G.ws[ws].raw_pid == my_pid());
        if (in[0]) {
            G.ws[ws].raw_pid = my_pid();
            if (r->alone) G.ws[ws].close_when_empty = 1;
        }
        return 1;
    }
#else
        return server_request(RQ_WSCREATE, in[0], in[1], in[2], in[3]);
#endif
    case XG_WSDELETE:
        if (ws <= 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return 0;
        if (ws_napps(ws) > 0 || ws == g_front) {   /* defer until it is empty */
            G.ws[ws].close_when_empty = 1;
            return 1;
        }
        return server_request(RQ_WSDELETE, ws, 0, 0, 0);
    case XG_WSSWITCH:
        if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return 0;
        xlog("XG_SWITCH", ws, a ? a->apid : -1, 0, 0);
        ws_switch(ws);
        return 1;
    case XG_BLITTER:
        if (in[0] >= 0 && g_hw.has_blitter) g_blit_on = in[0] != 0;
        out[1] = g_hw.has_blitter;
        return g_blit_on;
    case XG_LAUNCH: {
        long r = launch_program(ws, ain[0], ain[1], in[1] != 0, 0);
        return (WORD)(r > 0 ? r : 0);
    }
    case XG_WSOFAPP: {
        APP *t = in[0] < 0 ? a : app_by_apid(in[0]);
        return t ? t->ws : -1;
    }
    case XG_WSLIST: {
        WORD i, mask = 0;
        for (i = 0; i < XG_MAXWS; i++) if (G.ws[i].exists) mask |= 1 << i;
        out[1] = mask;
        return g_front;
    }
    case XG_SETPAL:
        if (ws < 0 || ws >= XG_MAXWS || !g_surf[ws].exists) return 0;
        surf_set_pen(&g_surf[ws], in[1], in[2], in[3], in[4]);
        return 1;
    case XG_WALLPAPER:
        if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return 0;
        return server_request_p(RQ_WALLPAPER, ws, ain[0]);
    case XG_THEME:
        if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) return -1;
        if (in[1] >= 0 && in[1] < TH_N && in[1] != TH(ws)) th_apply(ws, in[1], 1);
        return TH(ws);
    case XG_PREFS: {
        WORD v = in[1];
        switch (in[0]) {
        case XP_OPAQUE:  if (v >= 0) G.opaque = v != 0;        return G.opaque;
        case XP_ANIMATE: if (v >= 0) G.animate = v != 0;       return G.animate;
        case XP_DEPTH:
            if (v >= 0 && (v != 0) != (G.depth_gadget != 0)) {
                WORD i;
                G.depth_gadget = v != 0;
                for (i = 0; i < XG_MAXWS; i++) if (G.ws[i].exists) G.ws[i].want_redraw_bar = 1;
            }
            return G.depth_gadget;
        case XP_3D:      if (v >= 0 && v <= 2) G.dialogs3d = v; return G.dialogs3d;
        case XP_SCRDRAG:
            if (!scr_drag_possible()) return -1;
            if (v >= 0) {
                G.screendrag = v != 0;
                if (!G.screendrag) {               /* every screen back to the top */
                    WORD i;
                    for (i = 0; i < XG_MAXWS; i++) g_top[i] = 0;
                }
            }
            return G.screendrag;
        }
        return -1;
    }
    case XG_CNFPATH:
        if (!ain[0]) return 0;
        kstrncpy0((char *)ain[0], G.cnfpath[0] ? G.cnfpath : "C:\\XGEM\\XGEM.CNF", 128);
        return 1;
    case XG_MODES: {
        WORD w, h, p, r = scr_mode_get(in[0], &w, &h, &p, (char *)ain[0]);
        if (r < 0) return -1;
        out[1] = w; out[2] = h; out[3] = p;
        return r;
    }
#ifdef XGEM_PC
    case XG_STATUS: {
        WORD had = (WORD)kstrlen(G.status), i;
        G.status[0] = 0;
        if (ain[0]) kstrncpy0(G.status, ain[0], sizeof G.status);
        G.status_apid = ain[0] ? cur_app()->apid : -1;
        if ((WORD)kstrlen(G.status) < had) for (i = 0; i < XG_MAXWS; i++) G.ws[i].want_redraw_bar = 1;
        else G.want_status = 1;
        return 1;
    }
#endif
    case XG_WSNAME:
        if (ws < 0 || ws >= XG_MAXWS || !g_surf[ws].exists || !ain[0]) return 0;
        kstrncpy0(g_surf[ws].name, ain[0], 16);
        G.ws[ws].want_redraw_bar = 1;
        return 1;
    }
    return 0;
}

/* ----------------------------------------------------- XBIOS screen hook
 * GEM programs see their own workspace: Physbase/Logbase return its
 * framebuffer, Getrez its resolution, Setcolor/Setpalette change its
 * palette.  Other processes get the normal behaviour, emulated here
 * (the trap has already been diverted).                                */
static volatile long xb_arg1, xb_arg2, xb_res;
static volatile char xb_lock;

static long xb_physbase(void)
{
    long b = ((long)HW8(VID_BASEHI) << 16) | ((long)HW8(VID_BASEMID) << 8);
    if (g_hw.is_ste || g_hw.mach == MACH_FALCON) b |= HW8(VID_BASELO);
    return b;
}
static long xb_logbase(void)   { return *(volatile long *)0x44EL; }
#ifndef XGEM_030
static long xb_getrez(void)    { return HW8(VID_SHIFTMD) & 3; }
static long xb_setpal(void)    { *(volatile long *)0x45AL = xb_arg1; return 0; }
static long xb_setcolor(void)
{
    WORD n = (WORD)(xb_arg1 & 15);
    long old = HW16(VID_PALETTE + 2 * n) & 0x0FFF;
    if ((WORD)xb_arg2 >= 0) HW16(VID_PALETTE + 2 * n) = (UWORD)xb_arg2;
    return old;
}
#endif

volatile char g_xb_bypass;     /* XGEM's own VsetMode: straight to TOS (traps.S) */

/* the resolution Getrez reports for a workspace */
static long ws_getrez(const SURFACE *s)
{
    switch (s->rez) {
    case XREZ_STLOW:  return 0;
    case XREZ_STMED:
    case XREZ_STDUO:  return 1;           /* 640x200x2: report medium */
    case XREZ_STHIGH: return 2;
    case XREZ_TTMED:  return 4;
    case XREZ_TTHIGH: return 6;
    case XREZ_TTLOW:  return 7;
    }
    /* Falcon modes: the nearest ST resolution for programs that only know those */
    if (surf_hires(s)) return 2;
    return (s->planes == 4 && surf_narrow(s)) ? 0 : 1;
}

#ifdef XGEM_030
/* TT (Eset...) and Falcon (Vset...) screen calls: all act on the caller's
 * workspace; a program never changes the mode under the others. */
static long xbios_030(SURFACE *s, WORD *args)
{
    WORD op = args[0], i;
    UBYTE c[3];
    switch (op) {
    case 80: case 81:                                     /* EsetShift, EgetShift */
        return (long)(UWORD)(s->hwmode << 8);
    case 82: case 86: case 87: return 0;                  /* bank, grey, smear */
    case 83: {                                            /* EsetColor(idx, c) */
        WORD idx = args[1], col = args[2];
        long old;
        surf_get_rgb8(s, idx, c);
        old = ((c[0] >> 4) << 8) | ((c[1] >> 4) << 4) | (c[2] >> 4);
        if (col >= 0)
            surf_set_rgb8(s, idx, ((col >> 8) & 15) * 17, ((col >> 4) & 15) * 17, (col & 15) * 17);
        return old;
    }
    case 84: case 85: {                                   /* E{set,get}Palette(start, n, p) */
        WORD start = args[1], n = args[2];
        UWORD *p = *(UWORD **)(args + 3);
        if (!p) return 0;
        for (i = 0; i < n && start + i < XG_NPENS; i++) {
            if (op == 84) surf_set_rgb8(s, start + i, ((p[i] >> 8) & 15) * 17, ((p[i] >> 4) & 15) * 17, (p[i] & 15) * 17);
            else { surf_get_rgb8(s, start + i, c); p[i] = (UWORD)(((c[0] >> 4) << 8) | ((c[1] >> 4) << 4) | (c[2] >> 4)); }
        }
        return 0;
    }
    case 88:                                              /* VsetMode: query only */
        return s->hwmode;
    case 93: case 94: {                                   /* V{set,get}RGB(start, n, p) */
        WORD start = args[1], n = args[2];
        ULONG *p = *(ULONG **)(args + 3);
        if (!p) return 0;
        for (i = 0; i < n && start + i < XG_NPENS; i++) {
            if (op == 93) surf_set_rgb8(s, start + i, (WORD)((p[i] >> 16) & 255), (WORD)((p[i] >> 8) & 255), (WORD)(p[i] & 255));
            else { surf_get_rgb8(s, start + i, c); p[i] = ((ULONG)c[0] << 16) | ((ULONG)c[1] << 8) | c[2]; }
        }
        return 0;
    }
    }
    return 0;
}
#endif

long xbios_hook(WORD *args)
{
    APP *a = app_by_pid(my_pid());
    long r;
#ifdef XGEM_030
    if (args[0] >= 80) {          /* TT/Falcon calls: other processes act on the front */
        SURFACE *s = (a && !a->is_server && g_surf[a->ws].exists) ? &g_surf[a->ws] : &g_surf[g_front];
        return xbios_030(s, args);
    }
#endif
    if (a && !a->is_server && g_surf[a->ws].exists) {
        SURFACE *s = &g_surf[a->ws];
        switch (args[0]) {
        case 2: case 3: return (long)s->base;
        case 4: return ws_getrez(s);
        case 6: {
            const UWORD *p = *(const UWORD **)(args + 1);
            WORD i;
            if (p) for (i = 0; i < 16; i++) surf_set_hwcolor(s, i, p[i]);
            return 0;
        }
        case 7: {
            WORD n = args[1] & 15, c = args[2];
            long old = surf_get_stcolor(s, n);
            if (c >= 0) surf_set_hwcolor(s, n, (UWORD)c);
            return old;
        }
        }
    }
    while (!tas_try(&xb_lock)) Syield();
    switch (args[0]) {
    case 2: r = Supexec(xb_physbase); break;
    case 3: r = Supexec(xb_logbase); break;
#ifdef XGEM_030
    case 4: r = g_surf[g_front].exists ? ws_getrez(&g_surf[g_front]) : 0; break;
    case 6: case 7: {             /* the front workspace, like a GEM program's own */
        SURFACE *s = &g_surf[g_front];
        r = 0;
        if (!s->exists) break;
        if (args[0] == 6) {
            const UWORD *p = *(const UWORD **)(args + 1);
            WORD i;
            if (p) for (i = 0; i < 16; i++) surf_set_hwcolor(s, i, p[i]);
        } else {
            r = surf_get_stcolor(s, args[1] & 15);
            if (args[2] >= 0) surf_set_hwcolor(s, args[1] & 15, (UWORD)args[2]);
        }
        break;
    }
#else
    case 4: r = Supexec(xb_getrez); break;
    case 6: xb_arg1 = *(long *)(args + 1); r = Supexec(xb_setpal); break;
    case 7: xb_arg1 = args[1]; xb_arg2 = args[2]; r = Supexec(xb_setcolor); break;
#endif
    default: r = 0;
    }
    tas_release(&xb_lock);
    return r;
}

/* ------------------------------------------------------------ dispatch */
long aes_entry(long opcode, AESPB *pb)
{
    WORD *c, *in, *out, op;
    void **ain, **aout;
    APP *a;

    if (opcode == 0xC9) { Syield(); return 0; }
    c = pb->control; in = pb->intin; out = pb->intout;
    ain = pb->addrin; aout = pb->addrout;
    op = c[0];
    a = cur_app();

    /* a program back in its event loop has finished with any dialog it
     * left on screen without form_dial(FMD_FINISH) */
    if (a && a->dlg && op >= 20 && op <= 25) dlg_end_all(a);

    switch (op) {
    case 10: out[0] = do_appl_init(pb); break;
    case 11: out[0] = do_appl_read(a, in[0], in[1], ain[0]); break;
    case 12: out[0] = do_appl_write(in[0], in[1], ain[0]); break;
    case 13: out[0] = do_appl_find(ain[0]); break;
    case 14: case 15: case 16: out[0] = 0; break;
    case 17: Syield(); out[0] = 1; break;
    case 18: out[0] = do_appl_search(a, in[0], ain[0], &out[1], &out[2]); break;
    case 19: if (a) app_cleanup(a, 0); out[0] = 1; break;

    case 20: {                                         /* evnt_keybd */
        WORD o[7];
        evnt_simple(a, MU_KEYBD, NULL, 0, o);
        out[0] = o[5];
        break;
    }
    case 21: {                                         /* evnt_button */
        EVP e;
        kmemset(&e, 0, sizeof e);
        e.flags = MU_BUTTON; e.bclk = in[0]; e.bmask = in[1]; e.bstate = in[2];
        evnt_core(a, &e);
        out[0] = e.out[6]; out[1] = e.out[1]; out[2] = e.out[2]; out[3] = e.out[3]; out[4] = e.out[4];
        break;
    }
    case 22: {                                         /* evnt_mouse */
        EVP e;
        kmemset(&e, 0, sizeof e);
        e.flags = MU_M1; e.m1f = in[0];
        e.m1.g_x = in[1]; e.m1.g_y = in[2]; e.m1.g_w = in[3]; e.m1.g_h = in[4];
        evnt_core(a, &e);
        out[0] = 1; out[1] = e.out[1]; out[2] = e.out[2]; out[3] = e.out[3]; out[4] = e.out[4];
        break;
    }
    case 23: evnt_simple(a, MU_MESAG, ain[0], 0, NULL); out[0] = 1; break;
    case 24: {                                         /* evnt_timer */
        long ms = ((long)(UWORD)in[1] << 16) | (UWORD)in[0];
        if (ms <= 0) Syield();
        while (ms > 0) {
            WORD st = ms > 30000 ? 30000 : (WORD)ms;
            aes_sleep(st);
            ms -= st;
        }
        out[0] = 1;
        break;
    }
    case 25: {                                         /* evnt_multi */
        EVP e;
        WORD i;
        kmemset(&e, 0, sizeof e);
        e.flags = in[0]; e.bclk = in[1]; e.bmask = in[2]; e.bstate = in[3];
        e.m1f = in[4]; e.m1.g_x = in[5]; e.m1.g_y = in[6]; e.m1.g_w = in[7]; e.m1.g_h = in[8];
        e.m2f = in[9]; e.m2.g_x = in[10]; e.m2.g_y = in[11]; e.m2.g_w = in[12]; e.m2.g_h = in[13];
        e.tms = ((long)(UWORD)in[15] << 16) | (UWORD)in[14];
        e.msg = ain[0];
        evnt_core(a, &e);
        for (i = 0; i < 7; i++) out[i] = e.out[i];
        break;
    }
    case 26: {
        static const WORD ms[5] = { 450, 330, 275, 220, 165 };
        WORD i;
        if (in[1] && in[0] >= 0 && in[0] <= 4) G.dclick_ms = ms[in[0]];
        for (i = 0; i < 4 && ms[i] > G.dclick_ms; i++) ;
        out[0] = i;
        break;
    }

    case 30: case 31: case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39:
        out[0] = menu_dispatch(op, in, out, ain, aout); break;
    case 40: case 41: case 42: case 43: case 44: case 45: case 46: case 47: case 48:
        out[0] = objc_dispatch(op, in, out, ain, aout); break;
    case 50: case 51: case 52: case 53: case 54: case 55: case 56:
        out[0] = form_dispatch(op, in, out, ain, aout); break;
    case 70: case 71: case 72: case 73: case 74: case 75: case 76: case 77: case 78: case 79:
        out[0] = graf_dispatch(op, in, out, ain, aout); break;
    case 80: case 81: out[0] = do_scrp(op, ain[0]); break;
    case 90: case 91: out[0] = fsel_dispatch(op, in, out, ain, aout); break;
    case 100: case 101: case 102: case 103: case 104: case 105: case 106: case 107: case 108: case 109:
        out[0] = wind_dispatch(op, in, out, ain, aout); break;
    case 110: case 111: case 112: case 113: case 114: case 115:
        out[0] = rsrc_dispatch(op, in, out, ain, aout); break;
    case 120: case 121: case 122: case 123: case 124: case 125:
        out[0] = shel_dispatch(op, in, out, ain, aout); break;
    case 130: out[0] = do_appl_getinfo(in[0], out); break;
    case 180: case 181: case 182: case 183: case 184: case 185: case 186: case 187: case 188: case 189: case 190: case 191: case 192: case 193: case 194:
#ifdef XGEM_PC
    case XG_RAWSCREEN: case XG_STATUS:
#endif
        out[0] = do_xgem(op, in, out, ain); break;
    default:
        out[0] = 0;
    }
    return 0;
}
