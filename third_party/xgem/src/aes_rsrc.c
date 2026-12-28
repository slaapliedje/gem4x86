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
 * aes_rsrc.c - resource files, the shel_* calls, program launching onto a
 *              chosen workspace, and the file selector.
 *
 * rsrc_load runs in the caller's process, so the resource memory belongs
 * to the caller and relative names resolve against its own directory.
 */
#include "aes.h"

char *g_aes_env;                       /* the server's environment block */

/* ------------------------------------------------------------ resources */
static WORD cell_w(WORD ws) { return G.ws[ws].cellw; }
static WORD cell_h(WORD ws) { return G.ws[ws].cellh; }

static void obfix(OBJECT *o, WORD ws)
{
    WORD cw = cell_w(ws), ch = cell_h(ws);
    o->ob_x      = (o->ob_x & 0xFF) * cw + (signed char)(o->ob_x >> 8);
    o->ob_y      = (o->ob_y & 0xFF) * ch + (signed char)(o->ob_y >> 8);
    /* width 80 characters means "full screen width" */
    o->ob_width  = ((o->ob_width & 0xFF) == 80 && cw * 80 > g_surf[ws].w)
                   ? g_surf[ws].w : (o->ob_width & 0xFF) * cw + (signed char)(o->ob_width >> 8);
    o->ob_height = (o->ob_height & 0xFF) * ch + (signed char)(o->ob_height >> 8);
}

static void rsc_fixup(RSHDR *h, WORD ws)
{
    char *base = (char *)h;
    WORD i;
    OBJECT *obs = (OBJECT *)(base + (UWORD)h->rsh_object);
    TEDINFO *teds = (TEDINFO *)(base + (UWORD)h->rsh_tedinfo);
    ICONBLK *ibs = (ICONBLK *)(base + (UWORD)h->rsh_iconblk);
    BITBLK *bbs = (BITBLK *)(base + (UWORD)h->rsh_bitblk);
    LONG *tr = (LONG *)(base + (UWORD)h->rsh_trindex);
    LONG *fs = (LONG *)(base + (UWORD)h->rsh_frstr);
    LONG *fi = (LONG *)(base + (UWORD)h->rsh_frimg);

    for (i = 0; i < h->rsh_nted; i++) {
        teds[i].te_ptext  = base + (long)teds[i].te_ptext;
        teds[i].te_ptmplt = base + (long)teds[i].te_ptmplt;
        teds[i].te_pvalid = base + (long)teds[i].te_pvalid;
    }
    for (i = 0; i < h->rsh_nib; i++) {
        ibs[i].ib_pmask = (WORD *)(base + (long)ibs[i].ib_pmask);
        ibs[i].ib_pdata = (WORD *)(base + (long)ibs[i].ib_pdata);
        ibs[i].ib_ptext = base + (long)ibs[i].ib_ptext;
    }
    for (i = 0; i < h->rsh_nbb; i++) bbs[i].bi_pdata = (WORD *)(base + (long)bbs[i].bi_pdata);
    for (i = 0; i < h->rsh_nstring; i++) fs[i] += (long)base;
    for (i = 0; i < h->rsh_nimages; i++) fi[i] += (long)base;
    for (i = 0; i < h->rsh_ntree; i++) tr[i] += (long)base;
    for (i = 0; i < h->rsh_nobs; i++) {
        OBJECT *o = &obs[i];
        switch (o->ob_type & 0xFF) {
        case G_TEXT: case G_BOXTEXT: case G_FTEXT: case G_FBOXTEXT:
        case G_IMAGE: case G_ICON: case G_STRING: case G_BUTTON: case G_TITLE:
            o->ob_spec += (long)base;
            break;
        case G_CICON:                  /* colour icon tables are not parsed */
            o->ob_type = (o->ob_type & 0xFF00) | G_IBOX;
            o->ob_spec = 0;
            break;
        }
        obfix(o, ws);
    }
}

static void rsc_publish(APP *a, RSHDR *h, long len)
{
    a->rsc = h; a->rsclen = len;
    if (a->global) {
        LONG tr = (LONG)((char *)h + (UWORD)h->rsh_trindex);
        a->global[5] = (WORD)(tr >> 16); a->global[6] = (WORD)tr;
        a->global[7] = (WORD)((LONG)h >> 16); a->global[8] = (WORD)(LONG)h;
        a->global[9] = (WORD)len;
    }
}

static int find_file(const char *name, char *out);

static WORD do_rsrc_load(APP *a, const char *name)
{
    char path[160];
    long fd, len;
    RSHDR *h;
    if (!a || !name) return 0;
    if (!find_file(name, path)) return 0;
    fd = Fopen(path, 0);
    if (fd < 0) return 0;
    len = Fseek(0, (short)fd, 2);
    Fseek(0, (short)fd, 0);
    h = Malloc(len + 2);
    if ((long)h <= 0) { Fclose((short)fd); return 0; }
    if (Fread((short)fd, len, h) != len) { Fclose((short)fd); Mfree(h); return 0; }
    Fclose((short)fd);
#ifdef XGEM_PC
    pc_rsc_swap((char *)h);
#endif
    rsc_fixup(h, a->ws);
    rsc_publish(a, h, len);
    return 1;
}

static void *rsc_addr(APP *a, WORD type, WORD idx, void ***slot)
{
    char *b;
    RSHDR *h;
    *slot = NULL;
    if (!a || !a->rsc) return NULL;
    h = a->rsc; b = (char *)h;
    switch (type) {
    case 0:  *slot = (void **)(b + (UWORD)h->rsh_trindex) + idx; return **slot;
    case 1:  return (OBJECT *)(b + (UWORD)h->rsh_object) + idx;
    case 2:  return (TEDINFO *)(b + (UWORD)h->rsh_tedinfo) + idx;
    case 3:  return (ICONBLK *)(b + (UWORD)h->rsh_iconblk) + idx;
    case 4:  return (BITBLK *)(b + (UWORD)h->rsh_bitblk) + idx;
    case 5:  *slot = (void **)(b + (UWORD)h->rsh_frstr) + idx; return **slot;
    case 6:  *slot = (void **)(b + (UWORD)h->rsh_frimg) + idx; return **slot;
    case 7:  return &((OBJECT *)(b + (UWORD)h->rsh_object))[idx].ob_spec;
    case 8:  return &((TEDINFO *)(b + (UWORD)h->rsh_tedinfo))[idx].te_ptext;
    case 9:  return &((TEDINFO *)(b + (UWORD)h->rsh_tedinfo))[idx].te_ptmplt;
    case 10: return &((TEDINFO *)(b + (UWORD)h->rsh_tedinfo))[idx].te_pvalid;
    case 11: return &((ICONBLK *)(b + (UWORD)h->rsh_iconblk))[idx].ib_pmask;
    case 12: return &((ICONBLK *)(b + (UWORD)h->rsh_iconblk))[idx].ib_pdata;
    case 13: return &((ICONBLK *)(b + (UWORD)h->rsh_iconblk))[idx].ib_ptext;
    case 14: return &((BITBLK *)(b + (UWORD)h->rsh_bitblk))[idx].bi_pdata;
    case 15: return (void **)(b + (UWORD)h->rsh_frstr) + idx;
    case 16: return (void **)(b + (UWORD)h->rsh_frimg) + idx;
    }
    return NULL;
}

WORD rsrc_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout)
{
    APP *a = cur_app();
    void **slot;
    (void)out;
    switch (op) {
    case 110: return do_rsrc_load(a, ain[0]);
    case 111:
        if (!a || !a->rsc) return 0;
        Mfree(a->rsc); a->rsc = NULL;
        return 1;
    case 112: {
        void *p = rsc_addr(a, in[0], in[1], &slot);
        aout[0] = p;
        return p != NULL;
    }
    case 113:
        rsc_addr(a, in[0], in[1], &slot);
        if (!slot) return 0;
        *slot = ain[0];
        return 1;
    case 114: {
        OBJECT *t = ain[0];
        if (!t) return 0;
        obfix(&t[in[0]], app_ws(a));
        return 1;
    }
    case 115:
        if (!a || !ain[0]) return 0;
        rsc_fixup(ain[0], a->ws);
        rsc_publish(a, ain[0], ((RSHDR *)ain[0])->rsh_rssize);
        return 1;
    }
    return 0;
}

/* --------------------------------------------------------------- paths */
static int exists(const char *p)
{
    XDTA d, *old = XFgetdta();
    long r;
    XFsetdta(&d);
    r = Fsfirst(p, 0x17);
    XFsetdta(old);
    return r == 0;
}

static int find_file(const char *name, char *out)
{
    const char *p;
    char dir[160];
    long drv;
    if (exists(name)) {
        if (name[1] == ':' || name[0] == '\\') { kstrncpy0(out, name, 160); return 1; }
        drv = Dgetdrv();
        out[0] = (char)('A' + drv); out[1] = ':';
        Dgetpath(out + 2, 0);
        if (out[kstrlen(out) - 1] != '\\') kstrcat(out, "\\");
        kstrcat(out, name);
        return 1;
    }
    for (p = G.path; *p; ) {
        WORD k = 0;
        while (*p && *p != ';' && *p != ',' && k < 140) dir[k++] = *p++;
        dir[k] = 0;
        if (*p) p++;
        if (!k) continue;
        if (dir[k - 1] != '\\') kstrcat(dir, "\\");
        kstrcat(dir, name);
        if (exists(dir)) { kstrncpy0(out, dir, 160); return 1; }
    }
    return 0;
}

/* -------------------------------------------------------------- launch */
WORD pending_claim(WORD ppid, APP *a)
{
    WORD i, best = -1, ws = -1;
    ULONG now = g_hz200;
    mtx_lock(&G.glock, -1);
    for (i = 0; i < MAX_PENDING; i++) {
        PENDING *p = &G.pend[i];
        if (!p->used) continue;
        if (now - p->t > 200UL * 60) { p->used = 0; continue; }      /* stale after a minute */
        if (p->pid && p->pid == a->pid) { best = i; break; }
#ifdef XGEM_PC
        if (p->pid) continue;                /* another one's, which has not come to the AES yet */
#endif
        if (p->ppid == ppid && (best < 0 || p->t < G.pend[best].t)) best = i;
    }
    if (best >= 0) {
        PENDING *p = &G.pend[best];
        ws = p->ws;
        a->is_acc = p->is_acc;
        a->cmd = kalloc(256);                /* only programs we started have one */
        if (a->cmd) { kstrcpy(a->cmd, p->cmd); kmemcpy(a->cmd + 128, p->tail, 128); }
        p->used = 0;
    }
    mtx_unlock(&G.glock);
    return ws;
}

long launch_program(WORD ws, const char *path, const char *tail, int isgem, int isacc)
{
    WORD i;
    char t[128], prog[160];
    long r;
    PENDING *p = NULL;

    if (!path) return -1;
    if (ws < 0 || ws >= XG_MAXWS || !G.ws[ws].exists) ws = app_ws(cur_app());
    kmemset(t, 0, sizeof t);
    if (tail) kmemcpy(t, tail, (UBYTE)tail[0] + 1 < 127 ? (UBYTE)tail[0] + 1 : 127);
    kstrncpy0(prog, path, sizeof prog);

    if (!isgem && G.tosrun[0]) {
        /* TOS/TTP program: run it inside the configured console (MSTerm) */
        char nt[128];
        WORD n = 0, k;
        nt[1] = 0;
        for (k = 0; path[k] && n < 120; k++) nt[1 + n++] = path[k];
        if (t[0] && n < 120) {
            nt[1 + n++] = ' ';
            for (k = 0; k < (UBYTE)t[0] && n < 125; k++) nt[1 + n++] = t[1 + k];
        }
        nt[0] = (char)n; nt[1 + n] = 0;
        kmemcpy(t, nt, sizeof t);
        kstrncpy0(prog, G.tosrun, sizeof prog);
        isgem = 1;
    }

    mtx_lock(&G.glock, -1);
    for (i = 0; i < MAX_PENDING; i++) if (!G.pend[i].used) { p = &G.pend[i]; break; }
    if (p) {
        p->used = 1; p->ws = ws; p->is_acc = isacc; p->ppid = my_pid(); p->t = g_hz200;
#ifdef XGEM_PC
        p->pid = 0;                          /* the last user's may still be there */
#endif
        kstrncpy0(p->cmd, path, sizeof p->cmd);
        kmemcpy(p->tail, t, sizeof p->tail);
    }
    mtx_unlock(&G.glock);

#ifdef XGEM_PC
    if (!isgem && pc_lend(1, 0)) {              /* a TOS program: the screen, as text */
        Cconws("\033E\033e");
        r = Pexec(100, prog, t, NULL);
        pc_lend(r > 0 ? 4 : 2, r);
    } else if (isacc && (r = Pexec(3, prog, t, NULL)) > 0) {
        /* no parent: this is how an accessory knows that it is one; and it has only the memory it is made of (text,
         * data, bss, with a little for the stack it begins on): it asks for more itself */
        long *bp = (long *)r, size = (256 + bp[3] + bp[5] + bp[7] + 2048 + 15) & ~15L;
        bp[9] = 0;
        if (bp[1] - r > size) { Mshrink((void *)r, size); bp[1] = r + size; }
        r = Pexec(106, NULL, (char *)r, NULL);
    } else if (!isacc)
#endif
    r = Pexec(100, prog, t, NULL);
    if (r < 0 && p) p->used = 0;
#ifdef XGEM_PC
    else if (p && p->used) p->pid = (WORD)r;    /* (it may have come and taken it already) */
#else
    else if (p) p->pid = (WORD)r;
#endif
    return r;
}

/* ---------------------------------------------------------------- shel */
typedef struct { char *newcmd; LONG psetlimit, prenice; char *defdir; char *env; } SHELW;

WORD shel_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout)
{
    APP *a = cur_app();
    (void)out; (void)aout;
    switch (op) {
    case 120:                                            /* shel_read */
        if (!a) return 0;
        if (ain[0]) kstrcpy(ain[0], a->cmd ? a->cmd : "");
        if (ain[1]) { if (a->cmd) kmemcpy(ain[1], a->cmd + 128, 128); else ((char *)ain[1])[0] = ((char *)ain[1])[1] = 0; }
        return 1;
    case 121: {                                          /* shel_write */
        WORD mode = in[0] & 0xFF, ext = in[0] & 0xFF00, i;
        char *cmd = ain[0], *defdir = NULL;
        switch (mode) {
        case 0: case 1: case 3: {
            char olddir[160];
            long olddrv = 0, r;
            if (ext) {
                SHELW *sw = ain[0];
                cmd = sw->newcmd;
                if (ext & 0x0400) defdir = sw->defdir;
            }
            if (!cmd) return 0;
            if (defdir) {
                olddrv = Dgetdrv();
                Dgetpath(olddir, 0);
                if (defdir[1] == ':') Dsetdrv((short)(ktoupper(defdir[0]) - 'A'));
                Dsetpath(defdir);
            }
            r = launch_program(app_ws(a), cmd, ain[1], mode == 3 || in[1] != 0, mode == 3);
            if (defdir) { Dsetdrv((short)olddrv); Dsetpath(olddir); }
            return r > 0 ? (WORD)r : 0;
        }
        case 4:                                          /* shutdown */
            for (i = 1; i < MAX_APPS; i++)
                if (G.apps[i].used && (!a || i != a->apid))
                    send_msg8(i, AP_TERM, 0, 0, AP_TERM, 0, 0);
            return 1;
        case 5: {                                        /* resolution change */
            /* XGEM never changes the resolution under running programs:
             * it opens a new workspace in the requested mode instead.   */
            /* in[1]: Getrez()+2; on a Falcon with in[2] = 1, a VsetMode code */
            static const WORD from_getrez[8] = { XREZ_STLOW, XREZ_STMED, XREZ_STHIGH, -1,
                                                 XREZ_TTMED, -1, XREZ_TTHIGH, XREZ_TTLOW };
            WORD rez, ws;
            if (in[2] == 1) rez = (WORD)(XREZ_FALCON | (in[1] & 0x1FF));
            else rez = (in[1] >= 2 && in[1] < 10) ? from_getrez[in[1] - 2] : -1;
            if (rez < 0 || !scr_hw_rez_ok(rez)) return 0;
            ws = server_request(RQ_WSCREATE, rez, 0, 0, 1);
            if (ws < 0) return 0;
            ws_switch(ws);
            return 1;
        }
        case 7:                                          /* broadcast */
            if (!ain[0]) return 0;
            for (i = 1; i < MAX_APPS; i++)
                if (G.apps[i].used && (!a || i != a->apid)) post_msg(i, ain[0]);
            return 1;
        case 9: return 1;                                /* AP_TERM understood */
        case 10:                                         /* message to the AES */
            return 1;
        }
        return 0;
    }
    case 122: {
#ifdef XGEM_AES41
        if (in[0] == -1) return G.shel_len;     /* how much there is */
#endif
        WORD n = kmin(in[0], G.shel_len);
        if (ain[0]) kmemcpy(ain[0], G.shel_buf, n);
        return 1;
    }
    case 123: {
        WORD n = kmin(in[0], (WORD)sizeof G.shel_buf);
        if (ain[0]) kmemcpy(G.shel_buf, ain[0], n);
        G.shel_len = n;
        return 1;
    }
    case 124: {
        char found[160];
        if (!ain[0] || !find_file(ain[0], found)) return 0;
        kstrcpy(ain[0], found);
        return 1;
    }
    case 125: {
        char **res = ain[0];
        const char *name = ain[1], *e = g_aes_env;
        long n;
        if (!res || !name) return 0;
        *res = NULL;
        n = kstrlen(name);
        while (e && *e) {
            if (!kstrnicmp(e, name, n)) { *res = (char *)e + n; break; }
            e += kstrlen(e) + 1;
        }
        return 1;
    }
    }
    return 0;
}

/* ------------------------------------------------------- file selector
 * TOS 4 style item selector: directory and selection fields, a file list
 * with a closer (parent folder), mask title and scroll bar, a drive
 * button grid A..P (absent drives disabled), OK and Cancel.  On 16-colour
 * workspaces it is drawn with the 3D grey look; elsewhere flat.  It runs
 * in an AES dialog window, so only the calling program waits.
 */
#define FS_ROWS  10
#define FS_MAX   256
#define FS_PATHW 36

#ifdef XGEM_PC
#define FS_GROW (th_get(app_ws(cur_app()))->look == LK_TOS4 && th_get(app_ws(cur_app()))->is3d ? 2 : 0)
#endif
enum { FS_ROOT, FS_TITLE, FS_DIRL, FS_PATH, FS_SELL, FS_FILE, FS_DRVL, FS_LIST,
       FS_CLOSER, FS_MASK, FS_ROW0,
       FS_UP = FS_ROW0 + FS_ROWS, FS_TRACK, FS_KNOB, FS_DOWN,
       FS_DRV0, FS_OK = FS_DRV0 + 24, FS_CANCEL, FS_NOBJ };
#define FS_NDRV 24          /* buttons: the drives that exist, A..Z (U: on MiNT too) */

typedef struct {
    OBJECT  ob[FS_NOBJ];
    TEDINFO ted[3];
    char    ptext[128], ptmpl[FS_PATHW + 1], pvalid[2];
    char    ftext[14], ftmpl[14], fvalid[2];
    char    mask[16];
    char    rows[FS_ROWS][16];
    char    title[40];
    char    drv[FS_NDRV][2];
    char    lastpath[128];
    char    names[FS_MAX][14];
    UBYTE   isdir[FS_MAX];
    WORD    n, top;
} FSEL;

static void fs_mask_of(FSEL *f)
{
    char *bs = kstrrchr(f->ptext, '\\');
    kstrncpy0(f->mask, bs ? bs + 1 : "*.*", sizeof f->mask);
    if (!f->mask[0]) kstrcpy(f->mask, "*.*");
}

static void fs_read(FSEL *f)
{
    XDTA d, *old = XFgetdta();
    char pat[140];
    long r;
    char *last;
    WORD i, j;
    f->n = 0; f->top = 0;
    kstrncpy0(pat, f->ptext, sizeof pat);
    XFsetdta(&d);
    for (r = Fsfirst(pat, 0x10); r == 0 && f->n < FS_MAX; r = Fsnext()) {
        if (d.name[0] == '.') continue;
        kstrncpy0(f->names[f->n], d.name, 14);
        f->isdir[f->n] = (d.attrib & 0x10) != 0;
        f->n++;
    }
    last = kstrrchr(pat, '\\');                /* folders regardless of the mask */
    if (last) {
        kstrcpy(last + 1, "*.*");
        for (r = Fsfirst(pat, 0x10); r == 0 && f->n < FS_MAX; r = Fsnext()) {
            WORD k, dup = 0;
            if (!(d.attrib & 0x10) || d.name[0] == '.') continue;
            for (k = 0; k < f->n; k++) if (!kstrcmp(f->names[k], d.name)) dup = 1;
            if (dup) continue;
            kstrncpy0(f->names[f->n], d.name, 14);
            f->isdir[f->n] = 1;
            f->n++;
        }
    }
    XFsetdta(old);
    for (i = 1; i < f->n; i++) {               /* folders first, then by name */
        char tmp[14]; UBYTE td = f->isdir[i];
        kstrcpy(tmp, f->names[i]);
        for (j = i - 1; j >= 0 && (f->isdir[j] < td || (f->isdir[j] == td && kstricmp(f->names[j], tmp) > 0)); j--) {
            kstrcpy(f->names[j + 1], f->names[j]);
            f->isdir[j + 1] = f->isdir[j];
        }
        kstrcpy(f->names[j + 1], tmp);
        f->isdir[j + 1] = td;
    }
    kstrcpy(f->lastpath, f->ptext);
    fs_mask_of(f);
}

/* "NAME    .EXT" columns, folders marked with the TOS folder glyph */
#ifdef XGEM_PC
/* The field's template has the dot: its text is the name padded to eight and
 * the extension, as with Atari's file selector. */
static void fs_name_in(char *to, const char *name)
{
    WORD n = 0;
    while (*name && *name != '.' && n < 8) to[n++] = *name++;
    while (*name && *name != '.') name++;
    if (*name == '.' && name[1]) {
        while (n < 8) to[n++] = ' ';
        for (name++; *name && n < 11; ) to[n++] = *name++;
    }
    to[n] = 0;
}

static void fs_name_out(char *to, const char *text)
{
    WORD i, n = 0, len = (WORD)kstrlen(text);
    for (i = 0; i < len && i < 8; i++) if (text[i] != ' ') to[n++] = text[i];
    if (len > 8 && text[8] != ' ') {
        to[n++] = '.';
        for (; i < len && i < 11; i++) if (text[i] != ' ') to[n++] = text[i];
    }
    to[n] = 0;
}
#else
#define fs_name_in(to, name)  kstrncpy0(to, name, 14)
#define fs_name_out(to, text) kstrcpy(to, text)
#endif

static void fs_rows(FSEL *f)
{
    WORD i;
    OBJECT *o = f->ob;
    for (i = 0; i < FS_ROWS; i++) {
        WORD k = f->top + i, c;
        char *r = f->rows[i];
        o[FS_ROW0 + i].ob_state = 0;
        if (k >= f->n) {
            r[0] = 0;
            o[FS_ROW0 + i].ob_flags &= ~(OF_SELECTABLE | OF_TOUCHEXIT);
            continue;
        }
        kmemset(r, ' ', 14); r[14] = 0;
        r[0] = f->isdir[k] ? 0x07 : ' ';
        {
            const char *nm = f->names[k], *dot = kstrchr(nm, '.');
            WORD nl = dot ? (WORD)(dot - nm) : (WORD)kstrlen(nm);
            for (c = 0; c < nl && c < 8; c++) r[2 + c] = nm[c];
            if (dot) { r[10] = '.'; for (c = 0; c < 3 && dot[1 + c]; c++) r[11 + c] = dot[1 + c]; }
        }
        o[FS_ROW0 + i].ob_flags |= OF_SELECTABLE | OF_TOUCHEXIT;
#ifdef XGEM_PC
        char nm83[14];
        fs_name_in(nm83, f->names[k]);
        if (!kstricmp(nm83, f->ftext)) o[FS_ROW0 + i].ob_state = OS_SELECTED;
#else
        if (!kstricmp(f->names[k], f->ftext)) o[FS_ROW0 + i].ob_state = OS_SELECTED;
#endif
    }
    /* scroll bar knob */
    {
        WORD th = o[FS_TRACK].ob_height, kh = th, ky = 0;
        if (f->n > FS_ROWS) {
            kh = (WORD)((long)th * FS_ROWS / f->n);
            if (kh < 12) kh = 12;
            ky = (WORD)((long)(th - kh) * f->top / (f->n - FS_ROWS));
        }
        o[FS_KNOB].ob_height = kh;
        o[FS_KNOB].ob_y = o[FS_TRACK].ob_y + ky;
#ifdef XGEM_PC
        o[FS_KNOB].ob_height -= 2 * FS_GROW; o[FS_KNOB].ob_y += FS_GROW;
#endif
    }
}

static void mk(OBJECT *o, WORD idx, WORD type, WORD flags, LONG spec, WORD x, WORD y, WORD w, WORD h)
{
    o[idx].ob_type = type; o[idx].ob_flags = flags; o[idx].ob_state = 0; o[idx].ob_spec = spec;
    o[idx].ob_x = x; o[idx].ob_y = y; o[idx].ob_width = w; o[idx].ob_height = h;
    o[idx].ob_head = o[idx].ob_tail = NIL;
}

static void fs_build(FSEL *f, WORD cw, WORD ch, const char *title)
{
    OBJECT *o = f->ob;
    WORD i, bh = ch + 2, W = 38 * cw;
    WORD ly = 5 * ch + ch / 2;                 /* list header */
    WORD lx = cw, lw = 18 * cw, rowy = ly + bh, sx = lx + lw, sw = 2 * cw;
    WORD listh = FS_ROWS * ch + 2, dx = 24 * cw, dbw = 4 * cw, dstep = (bh + listh) / 8;
    WORD by = rowy + listh + ch, H = by + bh + ch;
    long drives = Drvmap();

    kmemset(o, 0, sizeof f->ob);
    kstrncpy0(f->title, title ? title : "ITEM SELECTOR", sizeof f->title);
    mk(o, FS_ROOT, G_BOX, OF_FL3DBAK, 0x00021100L, 0, 0, W, H);
    o[FS_ROOT].ob_state = OS_OUTLINED;
    mk(o, FS_TITLE, G_STRING, 0, (LONG)f->title, (W - (WORD)kstrlen(f->title) * cw) / 2, ch / 2, (WORD)kstrlen(f->title) * cw, ch);
    mk(o, FS_DIRL, G_STRING, 0, (LONG)"Directory:", cw, 2 * ch - ch / 4, 10 * cw, ch);

    for (i = 0; i < FS_PATHW; i++) f->ptmpl[i] = '_';
    f->ptmpl[FS_PATHW] = 0; f->pvalid[0] = 'P'; f->pvalid[1] = 0;
    f->ted[0].te_ptext = f->ptext; f->ted[0].te_ptmplt = f->ptmpl; f->ted[0].te_pvalid = f->pvalid;
    f->ted[0].te_font = 3; f->ted[0].te_color = 0x1100; f->ted[0].te_txtlen = 120; f->ted[0].te_tmplen = FS_PATHW + 1;
    mk(o, FS_PATH, G_FTEXT, OF_EDITABLE, (LONG)&f->ted[0], cw, 3 * ch - ch / 4, FS_PATHW * cw, ch);

    mk(o, FS_SELL, G_STRING, 0, (LONG)"Selection:", cw, 4 * ch, 10 * cw, ch);
    kstrcpy(f->ftmpl, "________.___"); f->fvalid[0] = 'F'; f->fvalid[1] = 0;
    f->ted[1].te_ptext = f->ftext; f->ted[1].te_ptmplt = f->ftmpl; f->ted[1].te_pvalid = f->fvalid;
    f->ted[1].te_font = 3; f->ted[1].te_color = 0x1100; f->ted[1].te_txtlen = 13; f->ted[1].te_tmplen = 13;
    mk(o, FS_FILE, G_FTEXT, OF_EDITABLE, (LONG)&f->ted[1], 11 * cw + cw / 2, 4 * ch, 12 * cw, ch);

    mk(o, FS_DRVL, G_STRING, 0, (LONG)"Drive:", dx + cw, 4 * ch, 6 * cw, ch);

    /* list box with its header row */
    mk(o, FS_LIST, G_BOX, 0, 0x00011170L, lx, rowy, lw, listh);
    mk(o, FS_CLOSER, G_BOXCHAR, OF_TOUCHEXIT | OF_FL3DACT, 0x05011100L, lx, ly, 2 * cw + 2, bh);
    f->ted[2].te_ptext = f->mask; f->ted[2].te_ptmplt = ""; f->ted[2].te_pvalid = "";
    f->ted[2].te_font = 3; f->ted[2].te_just = 2; f->ted[2].te_color = 0x1170; f->ted[2].te_thickness = 1;
    mk(o, FS_MASK, G_BOXTEXT, OF_FL3DBAK, (LONG)&f->ted[2], lx + 2 * cw + 1, ly, lw - 2 * cw - 1, bh);
    for (i = 0; i < FS_ROWS; i++)
        mk(o, FS_ROW0 + i, G_STRING, 0, (LONG)f->rows[i], lx + cw / 2, rowy + 1 + i * ch, lw - cw, ch);

    /* scroll bar */
    mk(o, FS_UP, G_BOXCHAR, OF_TOUCHEXIT | OF_FL3DACT, 0x01011100L, sx - 1, ly, sw + 1, bh);
    mk(o, FS_TRACK, G_BOX, OF_TOUCHEXIT, 0x00011111L, sx - 1, ly + bh - 1, sw + 1, listh - bh + 2);
    mk(o, FS_DOWN, G_BOXCHAR, OF_TOUCHEXIT | OF_FL3DACT, 0x02011100L, sx - 1, rowy + listh - bh, sw + 1, bh);
    o[FS_TRACK].ob_height = o[FS_DOWN].ob_y - o[FS_TRACK].ob_y + 1;
    mk(o, FS_KNOB, G_BOX, OF_TOUCHEXIT | OF_FL3DACT, 0x00011100L, sx - 1, o[FS_TRACK].ob_y, sw + 1, 8);

    /* drive buttons: every drive Drvmap() reports (A..Z - under MiNT that
     * includes U: and any network or RAM drives), three columns of eight;
     * the unused ones are hidden */
    {
        WORD n = 0, dw3 = 3 * cw + cw / 2;
        for (i = 0; i < 26 && n < FS_NDRV; i++)
            if (drives & (1L << i)) { f->drv[n][0] = (char)('A' + i); f->drv[n][1] = 0; n++; }
        for (i = 0; i < FS_NDRV; i++) {
            mk(o, FS_DRV0 + i, G_BUTTON, OF_SELECTABLE | OF_RBUTTON | OF_TOUCHEXIT | OF_FL3DACT, (LONG)f->drv[i],
               dx + (i % 3) * (dw3 + 2), ly + (i / 3) * dstep, dw3, dstep - 2);
            if (i >= n) { f->drv[i][0] = 0; o[FS_DRV0 + i].ob_flags |= OF_HIDETREE; }
        }
    }
#ifdef XGEM_PC
    if (FS_GROW) {                      /* what is 3D is drawn 2 pixels larger: these stand close together */
        for (i = FS_CLOSER; i < FS_NOBJ; i++)
            if ((o[i].ob_flags & OF_FL3DMASK) == OF_FL3DACT && i != FS_OK && i != FS_CANCEL) {
                o[i].ob_x += 2; o[i].ob_width -= 4;
                if (i != FS_KNOB) { o[i].ob_y += 2; o[i].ob_height -= 4; }
            }
    }
#endif
    (void)dbw;
    mk(o, FS_OK, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT | OF_FL3DACT, (LONG)"OK", W / 2 - 11 * cw, by, 9 * cw, bh);
    mk(o, FS_CANCEL, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, (LONG)"Cancel", W / 2 + 2 * cw, by, 9 * cw, bh);

    o[FS_ROOT].ob_head = 1; o[FS_ROOT].ob_tail = FS_NOBJ - 1;
    for (i = 1; i < FS_NOBJ; i++) o[i].ob_next = (i + 1 < FS_NOBJ) ? i + 1 : FS_ROOT;
    o[FS_NOBJ - 1].ob_flags |= OF_LASTOB;
}

static void fs_select_drive(FSEL *f)
{
    WORD i;
    char d = (f->ptext[1] == ':') ? (char)ktoupper(f->ptext[0]) : 0;
    for (i = 0; i < FS_NDRV; i++) {
        f->ob[FS_DRV0 + i].ob_state &= ~OS_SELECTED;
        if (d && f->drv[i][0] == d) f->ob[FS_DRV0 + i].ob_state |= OS_SELECTED;
    }
}

static void fs_path_join(FSEL *f, const char *sub)
{
    char *last = kstrrchr(f->ptext, '\\');
    if (!last) return;
    if (!kstrcmp(sub, "..")) {
        char *prev;
        *last = 0;
        prev = kstrrchr(f->ptext, '\\');
        if (prev) prev[1] = 0; else kstrcat(f->ptext, "\\");
    } else {
        last[1] = 0;
        kstrcat(f->ptext, sub);
        kstrcat(f->ptext, "\\");
    }
    kstrcat(f->ptext, f->mask);
}

static void fs_redraw(FSEL *f, WORD obj, WORD vh)
{
    GRECT r;
    ob_offset(f->ob, obj, &r.g_x, &r.g_y);
    r.g_w = f->ob[obj].ob_width; r.g_h = f->ob[obj].ob_height;
    if (obj == FS_LIST) {                       /* list plus its scroll bar */
        r.g_y = f->ob[FS_ROOT].ob_y + f->ob[FS_CLOSER].ob_y;
        r.g_h = f->ob[FS_LIST].ob_y + f->ob[FS_LIST].ob_height - f->ob[FS_CLOSER].ob_y;
        r.g_w = f->ob[FS_UP].ob_x + f->ob[FS_UP].ob_width - f->ob[FS_LIST].ob_x;
    }
    ob_draw(f->ob, FS_ROOT, MAX_DEPTH, &r, vh);
}

static WORD do_fsel(char *path, char *file, WORD *button, const char *title)
{
    APP *a = cur_app();
    WORD ws = app_ws(a), vh = ctx_vh(ws);
    WSP *s = &G.ws[ws];
    SURFACE *sf = &g_surf[ws];
    FSEL *f = kcalloc(sizeof(FSEL));
    WORD x, y, start = FS_FILE;
    int windowed;
    GRECT area;
    MFDB save;

    *button = 0;
    if (!f) return 0;
    fs_build(f, s->cellw, s->cellh, title);
    kstrncpy0(f->ptext, path && path[0] ? path : "C:\\*.*", sizeof f->ptext);
    if (!kstrrchr(f->ptext, '\\')) kstrcat(f->ptext, "\\*.*");
    fs_name_in(f->ftext, file ? file : "");
    fs_read(f);
    fs_rows(f);
    fs_select_drive(f);

    x = sf->vx + (sf->dw - f->ob[FS_ROOT].ob_width) / 2;
    y = kmax(s->desk.g_y + 4, sf->vy + (sf->dh - f->ob[FS_ROOT].ob_height) / 2);
    f->ob[FS_ROOT].ob_x = x; f->ob[FS_ROOT].ob_y = y;
    dlg_extent(f->ob, &area);

    windowed = a && !a->is_server && dlg_begin(a, f->ob, NULL) != NULL;
    if (!windowed) { mtx_lock(&s->scr, -1); ws_save_area(ws, vh, &area, &save); }
    ob_draw(f->ob, FS_ROOT, MAX_DEPTH, windowed ? NULL : &area, vh);

    for (;;) {
        WORD r = do_form(f->ob, start), obj = r & 0x7FFF, dbl = (r & 0x8000) != 0;
        start = FS_FILE;
        if (obj == FS_OK) {
            f->ob[FS_OK].ob_state &= ~OS_SELECTED;
            if (kstrcmp(f->ptext, f->lastpath)) {       /* edited directory: show it */
                fs_read(f); fs_rows(f); fs_select_drive(f);
                fs_redraw(f, FS_LIST, vh); fs_redraw(f, FS_PATH, vh);
                ob_draw(f->ob, FS_OK, 0, NULL, vh);
                for (x = 0; x < FS_NDRV; x++) if (f->drv[x][0]) fs_redraw(f, FS_DRV0 + x, vh);
                start = FS_PATH;
                continue;
            }
            *button = 1;
            break;
        }
        if (obj == FS_CANCEL) { *button = 0; break; }
        if (obj == FS_CLOSER) {
            fs_path_join(f, "..");
            fs_read(f);
        } else if (obj >= FS_DRV0 && obj < FS_DRV0 + FS_NDRV && f->drv[obj - FS_DRV0][0]) {
            f->ptext[0] = f->drv[obj - FS_DRV0][0]; f->ptext[1] = ':'; f->ptext[2] = '\\'; f->ptext[3] = 0;
            kstrcat(f->ptext, f->mask);
            fs_read(f);
        } else if (obj == FS_UP || obj == FS_DOWN) {
            WORD mx, my, mb, ks, first = 1;
            do {                                         /* auto-repeat while held */
                WORD old = f->top;
                if (obj == FS_UP && f->top > 0) f->top--;
                if (obj == FS_DOWN && f->top + FS_ROWS < f->n) f->top++;
                if (f->top != old) { fs_rows(f); fs_redraw(f, FS_LIST, vh); }
                aes_sleep(first ? 250 : 60);
                first = 0;
                get_mouse(ws, &mx, &my, &mb, &ks);
            } while (mb & 1);
            continue;
        } else if (obj == FS_TRACK) {
            WORD mx, my, mb, ks, ky;
            get_mouse(ws, &mx, &my, &mb, &ks);
            ob_offset(f->ob, FS_KNOB, &mx, &ky);
            if (my < ky) f->top -= FS_ROWS - 1; else f->top += FS_ROWS - 1;
            if (f->top + FS_ROWS > f->n) f->top = f->n - FS_ROWS;
            if (f->top < 0) f->top = 0;
        } else if (obj == FS_KNOB) {
            WORD pos = 0;
            if (f->n > FS_ROWS) {
                OBJECT *o = f->ob;
                WORD tx, ty, kx, ky, nx, ny, range;
                GRECT b;
                ob_offset(o, FS_TRACK, &tx, &ty);
                ob_offset(o, FS_KNOB, &kx, &ky);
                b.g_x = kx; b.g_y = ty; b.g_w = o[FS_KNOB].ob_width; b.g_h = o[FS_TRACK].ob_height;
                mtx_lock(&s->scr, -1);
                graf_drag(ws, vh, o[FS_KNOB].ob_width, o[FS_KNOB].ob_height, kx, ky, &b, &nx, &ny);
                mtx_unlock(&s->scr);
                range = o[FS_TRACK].ob_height - o[FS_KNOB].ob_height;
                pos = range > 0 ? (WORD)((long)(ny - ty) * (f->n - FS_ROWS) / range) : 0;
            }
            f->top = pos;
        } else if (obj >= FS_ROW0 && obj < FS_ROW0 + FS_ROWS) {
            WORD k = f->top + obj - FS_ROW0;
            if (k < f->n) {
                if (f->isdir[k]) {
                    fs_path_join(f, f->names[k]);
                    fs_read(f);
                } else {
                    fs_name_in(f->ftext, f->names[k]);
                    if (dbl) { *button = 1; break; }
                    fs_rows(f);
                    fs_redraw(f, FS_LIST, vh);
                    fs_redraw(f, FS_FILE, vh);
                    continue;
                }
            }
        }
        fs_rows(f);
        fs_select_drive(f);
        fs_redraw(f, FS_LIST, vh);
        fs_redraw(f, FS_PATH, vh);
        for (x = 0; x < FS_NDRV; x++) if (f->drv[x][0]) fs_redraw(f, FS_DRV0 + x, vh);
    }
    if (windowed) dlg_end(a);
    else {
        if (save.fd_addr) ws_restore_area(vh, &area, &save);
        else expose_area(ws, &area);
        mtx_unlock(&s->scr);
    }
    if (path) kstrcpy(path, f->ptext);
    if (file) fs_name_out(file, f->ftext);
    kfree(f);
    return 1;
}

WORD fsel_dispatch(WORD op, WORD *in, WORD *out, void **ain, void **aout)
{
    WORD b = 0, r;
    (void)in; (void)aout;
    r = do_fsel(ain[0], ain[1], &b, op == 91 ? ain[2] : NULL);
    out[1] = b;
    return r;
}
