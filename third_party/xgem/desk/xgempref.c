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
 * XGEMPREF.APP - XGEM preferences.
 *
 * One dialog for the settings people change most: windows dragged with
 * their contents (opaque) or as an outline, the grow/shrink boxes, the
 * STe's draggable screens, the Amiga depth gadget in title bars and the
 * TOS 4 3D dialogs.  "Use" applies them at once (XG_PREFS); "Save" also
 * writes them into XGEM.CNF - replacing those lines, or adding them -
 * so they hold after the next boot.  Everything else in the file is
 * left exactly as it was.
 */
#include <string.h>
#include <osbind.h>
#include "gembind.h"
#include "../crt/crt.h"
CRT_STACK(8192)

#define OF_FL3DIND 0x0200

enum { O_ROOT, O_TITLE, O_OPAQUE, O_ANIM, O_SCRDRAG, O_DEPTH, O_3DLBL, O_3DOFF, O_3DFLAG, O_3DALL,
       O_NOTE, O_SAVE, O_USE, O_CANCEL, O_N };

static OBJECT o[O_N];
static WORD cw, ch;

static void mk(WORD i, WORD type, WORD flags, LONG spec, WORD x, WORD y, WORD w, WORD h)
{
    o[i].ob_type = type; o[i].ob_flags = flags; o[i].ob_state = 0; o[i].ob_spec = spec;
    o[i].ob_x = x; o[i].ob_y = y; o[i].ob_width = w; o[i].ob_height = h;
    o[i].ob_head = o[i].ob_tail = NIL;
}

static void sel(WORD i, int on) { if (on) o[i].ob_state |= OS_SELECTED; else o[i].ob_state &= ~OS_SELECTED; }
static int is(WORD i) { return (o[i].ob_state & OS_SELECTED) != 0; }

/* ------------------------------------------------------- XGEM.CNF */
static const char *keys[5] = { "windrag", "animate", "screendrag", "depth", "dialogs3d" };

static int key_is(const char *line, const char *key)
{
    WORD n = (WORD)strlen(key), i;
    while (*line == ' ' || *line == '\t') line++;
    for (i = 0; i < n; i++) {
        char c = line[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != key[i]) return 0;
    }
    line += n;
    while (*line == ' ' || *line == '\t') line++;
    return *line == '=';
}

static int save_cnf(const char **vals)
{
    char path[128], *buf, *out, *p, *q;
    long fd, len, n, size;
    WORD k, done[5];
    path[0] = 0;
    xg_cnfpath(path);
    if (!path[0]) return 0;
    fd = Fopen(path, 0);
    if (fd < 0) return 0;
    len = Fseek(0L, (short)fd, 2);
    Fseek(0L, (short)fd, 0);
    if (len < 0) len = 0;
    size = len + 512;
    buf = Malloc(2 * size + 2);
    if ((long)buf <= 0) { Fclose((short)fd); return 0; }
    n = len ? Fread((short)fd, len, buf) : 0;
    Fclose((short)fd);
    if (n < 0) n = 0;
    buf[n] = 0;
    out = buf + size + 1;
    q = out;
    for (k = 0; k < 5; k++) done[k] = vals[k] == NULL;
    /* line by line: our keys get their new value, the rest is copied */
    for (p = buf; *p; ) {
        char *e = p, *nl;
        WORD hit = -1;
        while (*e && *e != '\n') e++;
        nl = *e ? e + 1 : e;
        for (k = 0; k < 5; k++) if (vals[k] && key_is(p, keys[k])) hit = k;
        if (hit >= 0 && !done[hit]) {
            strcpy(q, keys[hit]); strcat(q, "="); strcat(q, vals[hit]); strcat(q, "\r\n");
            q += strlen(q);
            done[hit] = 1;
        } else if (hit < 0) {
            memcpy(q, p, nl - p);
            q += nl - p;
        }                                    /* (a second copy of one of ours is dropped) */
        p = nl;
    }
    for (k = 0; k < 5; k++)
        if (!done[k]) {
            if (q > out && q[-1] != '\n') { *q++ = '\r'; *q++ = '\n'; }
            strcpy(q, keys[k]); strcat(q, "="); strcat(q, vals[k]); strcat(q, "\r\n");
            q += strlen(q);
        }
    fd = Fcreate(path, 0);
    if (fd < 0) { Mfree(buf); return 0; }
    n = Fwrite((short)fd, q - out, out);
    Fclose((short)fd);
    Mfree(buf);
    return n == q - out;
}

/* --------------------------------------------------------------- main */
int main(void)
{
    WORD apid, bw, bh, x, y, w, h, r, W, i, d3, scr;
    WORD dims[4];

    apid = appl_init();
    if (apid < 0) return 1;
    if (xg_prefs(XP_OPAQUE, -1) < 0) {
        form_alert(1, "[3][XGEM Preferences needs XGEM|as the AES.][ OK ]");
        appl_exit();
        return 1;
    }
    graf_handle(&cw, &ch, &bw, &bh);
    (void)dims;
    W = 40 * cw;
    memset(o, 0, sizeof o);
    mk(O_ROOT, G_BOX, OF_FL3DBAK, 0x00021100L, 0, 0, W, 17 * ch);
    o[O_ROOT].ob_state = OS_OUTLINED;
    mk(O_TITLE, G_STRING, 0, (LONG)"XGEM Preferences", (W - 16 * cw) / 2, ch, 16 * cw, ch);
    mk(O_OPAQUE, G_BUTTON, OF_SELECTABLE | OF_FL3DIND, (LONG)"Drag windows with their contents", 2 * cw, 3 * ch, 36 * cw, ch);
    mk(O_ANIM, G_BUTTON, OF_SELECTABLE | OF_FL3DIND, (LONG)"Grow and shrink boxes", 2 * cw, 4 * ch + 4, 36 * cw, ch);
    mk(O_SCRDRAG, G_BUTTON, OF_SELECTABLE | OF_FL3DIND, (LONG)"Draggable screens (STe)", 2 * cw, 5 * ch + 8, 36 * cw, ch);
    mk(O_DEPTH, G_BUTTON, OF_SELECTABLE | OF_FL3DIND, (LONG)"Depth gadget in title bars", 2 * cw, 6 * ch + 12, 36 * cw, ch);
    mk(O_3DLBL, G_STRING, 0, (LONG)"3D dialogs:", 2 * cw, 8 * ch + 8, 11 * cw, ch);
    mk(O_3DOFF, G_BUTTON, OF_SELECTABLE | OF_RBUTTON | OF_FL3DIND, (LONG)"Off", 2 * cw, 9 * ch + 12, 10 * cw, ch);
    mk(O_3DFLAG, G_BUTTON, OF_SELECTABLE | OF_RBUTTON | OF_FL3DIND, (LONG)"Flagged", 14 * cw, 9 * ch + 12, 10 * cw, ch);
    mk(O_3DALL, G_BUTTON, OF_SELECTABLE | OF_RBUTTON | OF_FL3DIND, (LONG)"All", 26 * cw, 9 * ch + 12, 10 * cw, ch);
    mk(O_NOTE, G_STRING, 0, (LONG)"Save also writes them to XGEM.CNF.", 2 * cw, 11 * ch + 8, 35 * cw, ch);
    mk(O_SAVE, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, (LONG)"Save", 2 * cw, 14 * ch, 10 * cw, ch + 2);
    mk(O_USE, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT | OF_FL3DACT, (LONG)"Use", 15 * cw, 14 * ch, 10 * cw, ch + 2);
    mk(O_CANCEL, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, (LONG)"Cancel", 28 * cw, 14 * ch, 10 * cw, ch + 2);
    o[O_ROOT].ob_next = NIL; o[O_ROOT].ob_head = 1; o[O_ROOT].ob_tail = O_N - 1;
    for (i = 1; i < O_N; i++) o[i].ob_next = (i + 1 < O_N) ? i + 1 : O_ROOT;
    o[O_N - 1].ob_flags |= OF_LASTOB;

    sel(O_OPAQUE, xg_prefs(XP_OPAQUE, -1) == 1);
    sel(O_ANIM, xg_prefs(XP_ANIMATE, -1) == 1);
    sel(O_DEPTH, xg_prefs(XP_DEPTH, -1) == 1);
    scr = xg_prefs(XP_SCRDRAG, -1);
    if (scr < 0) o[O_SCRDRAG].ob_state |= OS_DISABLED;      /* not an STe (or built without) */
    else sel(O_SCRDRAG, scr == 1);
    d3 = xg_prefs(XP_3D, -1);
    sel(d3 == 0 ? O_3DOFF : d3 == 1 ? O_3DFLAG : O_3DALL, 1);

    form_center(o, &x, &y, &w, &h);
    form_dial(0, 0, 0, 0, 0, x, y, w, h);
    objc_draw(o, 0, 8, x, y, w, h);
    r = form_do(o, 0) & 0x7FFF;
    form_dial(3, 0, 0, 0, 0, x, y, w, h);

    if (r == O_SAVE || r == O_USE) {
        const char *vals[5];
        WORD nd3 = is(O_3DOFF) ? 0 : is(O_3DFLAG) ? 1 : 2;
        xg_prefs(XP_OPAQUE, is(O_OPAQUE));
        xg_prefs(XP_ANIMATE, is(O_ANIM));
        xg_prefs(XP_DEPTH, is(O_DEPTH));
        xg_prefs(XP_3D, nd3);
        if (scr >= 0) xg_prefs(XP_SCRDRAG, is(O_SCRDRAG));
        if (r == O_SAVE) {
            vals[0] = is(O_OPAQUE) ? "opaque" : "outline";
            vals[1] = is(O_ANIM) ? "on" : "off";
            vals[2] = scr >= 0 ? (is(O_SCRDRAG) ? "on" : "off") : NULL;
            vals[3] = is(O_DEPTH) ? "on" : "off";
            vals[4] = nd3 == 0 ? "off" : nd3 == 1 ? "flagged" : "all";
            if (!save_cnf(vals)) form_alert(1, "[3][Could not write XGEM.CNF.|The settings are in use|until the next boot.][ OK ]");
        }
    }
    appl_exit();
    return 0;
}
