/*
 * Written for the PC version of XGEM (gem4x86).
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.  It is distributed WITHOUT ANY WARRANTY; see
 * the file COPYING for details.
 */
/*
 * STATUS.ACC - clock, processor load, temperature and battery in the menu
 * bar (the PC version).  Its entry in the Desk menu opens the dialog that
 * says what is shown; "Save" keeps that in STATUS.INF beside XGEM.CNF.
 * The numbers come from gem4x86 (X_SENSORS): what a computer does not
 * tell is not shown.  When the battery is nearly empty it says so.
 */
#include <string.h>
#include <osbind.h>
#include "gembind.h"
#include "../crt/crt.h"
CRT_STACK(8192)

struct sensors {
    LONG size, load, cpu, graphics, fan[2], battery, current, voltage, left, mains;
};
#define X_SENSORS 0x560B
extern long __x86_trap14(long op, ...);

#define OF_FL3DIND 0x0200
#define MSG  16
#define TIME 32
#define EV_MESAG 0x10
#define EV_TIMER 0x20
#define AC_OPEN 40

enum { O_ROOT, O_TITLE, O_CLOCK, O_12, O_24, O_SEC, O_DATE, O_LOAD, O_TEMP, O_C, O_F, O_GFX, O_FAN, O_BAT, O_LEFT, O_WATT,
       O_L1, O_L2, O_L3, O_SAVE, O_USE, O_CANCEL, O_N };
static OBJECT o[O_N];
static char l1[48], l2[48], l3[48];
static WORD cw, ch;

/* what is shown: a letter each in STATUS.INF */
#define NSET 11
static const char letter[NSET + 1] = "ChsdlTfgnbt";
enum { S_CLOCK, S_12, S_SEC, S_DATE, S_LOAD, S_TEMP, S_F, S_GFX, S_FAN, S_BAT, S_LEFT };
static const WORD box[NSET] = { O_CLOCK, O_12, O_SEC, O_DATE, O_LOAD, O_TEMP, O_F, O_GFX, O_FAN, O_BAT, O_LEFT };
static WORD set[NSET] = { 1, 1, 0, 0, 1, 1, 0, 0, 0, 1, 1 };

static void mk(WORD i, WORD type, WORD flags, LONG spec, WORD x, WORD y, WORD w, WORD h)
{
    o[i].ob_type = type; o[i].ob_flags = flags; o[i].ob_state = 0; o[i].ob_spec = spec;
    o[i].ob_x = x; o[i].ob_y = y; o[i].ob_width = w; o[i].ob_height = h;
    o[i].ob_head = o[i].ob_tail = NIL;
}

static char *num(char *p, long v, WORD least)
{
    char b[12];
    WORD n = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    do b[n++] = (char)('0' + v % 10); while ((v /= 10) != 0);
    while (n < least) b[n++] = '0';
    while (n) *p++ = b[--n];
    *p = 0;
    return p;
}
static char *str(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *degrees(char *p, long tenths, WORD f)
{
    if (f) tenths = tenths * 9 / 5 + 320;
    p = num(p, (tenths + 5) / 10, 1);
    *p++ = (char)0xF8; *p++ = f ? 'F' : 'C'; *p = 0;
    return p;
}

/* hours and minutes the battery lasts, from its use smoothed over a minute or so; -1: not known */
static long minutes(const struct sensors *s)
{
    static long use;
    if (s->battery < 0 || s->current >= 0 || s->left <= 0) { use = 0; return -1; }
    use = use ? use + (-s->current - use) / 8 : -s->current;
    return use > 0 ? s->left * 60 / use : -1;
}

static void ask(struct sensors *s)
{
    memset(s, 0xFF, sizeof *s);
    s->size = sizeof *s;
    if (__x86_trap14(X_SENSORS, s) != 1) { memset(s, 0xFF, sizeof *s); s->load = -1; }
}

static void line(char *t, const struct sensors *s, long left)
{
    static const char month[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char *p = t;
    *p = 0;
    if (set[S_LOAD] && s->load >= 0) {
        long v = (s->load + 5) / 10;
        p = str(p, "CPU ");
        if (v < 100) *p++ = ' ';
        if (v < 10) *p++ = ' ';
        p = num(p, v, 1); p = str(p, "%  ");
    }
    if (set[S_TEMP] && s->cpu > 0) {
        p = degrees(p, s->cpu, set[S_F]);
        if (set[S_GFX] && s->graphics > 0) { *p++ = '/'; p = degrees(p, s->graphics, set[S_F]); }
        p = str(p, "  ");
    }
    if (set[S_FAN] && s->fan[0] > 0) { p = num(p, s->fan[0] / 10 * 10, 4); p = str(p, " rpm  "); }
    if (set[S_BAT] && s->battery >= 0) {
        p = str(p, s->mains == 1 || s->current > 0 ? "Chg " : "Bat "); p = num(p, s->battery, 1); *p++ = '%'; *p = 0;
        if (set[S_LEFT] && left >= 0) { *p++ = ' '; p = num(p, left / 60, 1); *p++ = ':'; p = num(p, left % 60, 2); }
        p = str(p, "  ");
    }
    if (set[S_DATE]) {
        UWORD d = (UWORD)Tgetdate();
        WORD m = ((d >> 5) & 15) - 1, i;
        if (m >= 0 && m < 12) { for (i = 0; i < 3; i++) *p++ = month[3 * m + i]; *p++ = ' '; p = num(p, d & 31, 1); p = str(p, "  "); }
    }
    if (set[S_CLOCK]) {
        UWORD c = (UWORD)Tgettime();
        WORD h = c >> 11;
        p = num(p, set[S_12] ? (h % 12 ? h % 12 : 12) : h, set[S_12] ? 1 : 2);
        *p++ = ':'; p = num(p, (c >> 5) & 63, 2);
        if (set[S_SEC]) { *p++ = ':'; p = num(p, (c & 31) * 2, 2); }
        if (set[S_12]) p = str(p, h < 12 ? " AM" : " PM");
    }
    while (p > t && p[-1] == ' ') p--;
    *p = 0;
}

/* ------------------------------------------------------ STATUS.INF */
static void inf(char *path)
{
    char *b;
    path[0] = 0;
    xg_cnfpath(path);
    b = strrchr(path, '\\');
    strcpy(b ? b + 1 : path, "STATUS.INF");
}

static void load(void)
{
    char path[140], b[64];
    long fd, n;
    WORD i;
    inf(path);
    fd = Fopen(path, 0);
    if (fd < 0) return;
    n = Fread((short)fd, sizeof b - 1, b);
    Fclose((short)fd);
    if (n < 5 || memcmp(b, "SHOW=", 5)) return;
    b[n] = 0;
    for (i = 0; i < NSET; i++) set[i] = strchr(b + 5, letter[i]) != NULL;
}

static int save(void)
{
    char path[140], b[64], *p = str(b, "SHOW=");
    long fd, n;
    WORD i;
    for (i = 0; i < NSET; i++) if (set[i]) *p++ = letter[i];
    p = str(p, "\r\n");
    inf(path);
    fd = Fcreate(path, 0);
    if (fd < 0) return 0;
    n = Fwrite((short)fd, p - b, b);
    return Fclose((short)fd) == 0 && n == p - b;
}

/* ---------------------------------------------------------- dialog */
static void dialog(const struct sensors *s, long left)
{
    WORD x, y, w, h, r, i, W = 46 * cw, a = 2 * cw, b = 5 * cw, half = 24 * cw, H = ch + 4;
    char *p;
    memset(o, 0, sizeof o);
    mk(O_ROOT, G_BOX, OF_FL3DBAK, 0x00021100L, 0, 0, W, 20 * ch);
    o[O_ROOT].ob_state = OS_OUTLINED;
    mk(O_TITLE, G_STRING, 0, (LONG)"In the menu bar", (W - 15 * cw) / 2, ch / 2, 15 * cw, ch);
#define BUT (OF_SELECTABLE | OF_FL3DIND)
    mk(O_CLOCK, G_BUTTON, BUT, (LONG)"Clock", a, 2 * ch, 20 * cw, ch);
    mk(O_12, G_BUTTON, BUT | OF_RBUTTON, (LONG)"12 h", b, 2 * ch + H, 8 * cw, ch);
    mk(O_24, G_BUTTON, BUT | OF_RBUTTON, (LONG)"24 h", b + 9 * cw, 2 * ch + H, 8 * cw, ch);
    mk(O_SEC, G_BUTTON, BUT, (LONG)"Seconds", b, 2 * ch + 2 * H, 17 * cw, ch);
    mk(O_DATE, G_BUTTON, BUT, (LONG)"Date", a, 2 * ch + 3 * H, 20 * cw, ch);
    mk(O_LOAD, G_BUTTON, BUT, (LONG)"Processor load", a, 2 * ch + 5 * H, 20 * cw, ch);
    mk(O_FAN, G_BUTTON, BUT, (LONG)"Fan", a, 2 * ch + 6 * H, 20 * cw, ch);
    mk(O_TEMP, G_BUTTON, BUT, (LONG)"Temperature", half, 2 * ch, 20 * cw, ch);
    /* (a box of their own for the second pair: radio buttons go by their parent) */
    mk(O_C, G_BUTTON, OF_SELECTABLE | OF_FL3DIND | OF_TOUCHEXIT, (LONG)"Celsius", half, 2 * ch + H, 9 * cw, ch);
    mk(O_F, G_BUTTON, OF_SELECTABLE | OF_FL3DIND | OF_TOUCHEXIT, (LONG)"Fahrenheit", half + 9 * cw + cw / 2, 2 * ch + H, 21 * cw / 2, ch);
    mk(O_GFX, G_BUTTON, BUT, (LONG)"Graphics chip too", half, 2 * ch + 2 * H, 20 * cw, ch);
    mk(O_BAT, G_BUTTON, BUT, (LONG)"Battery", half, 2 * ch + 5 * H, 20 * cw, ch);
    mk(O_LEFT, G_BUTTON, BUT, (LONG)"Time left", half + 3 * cw, 2 * ch + 6 * H, 17 * cw, ch);
    mk(O_WATT, G_STRING, 0, (LONG)"Now:", a, 2 * ch + 8 * H, 4 * cw, ch);
    p = l1; *p = 0;
    if (s->cpu > 0) { p = str(p, "processor "); p = degrees(p, s->cpu, set[S_F]); }
    if (s->graphics > 0) { p = str(p, ", graphics "); p = degrees(p, s->graphics, set[S_F]); }
    if (p == l1) str(p, "no temperatures on this computer");
    p = l2; *p = 0;
    if (s->fan[0] > 0) { p = str(p, "fans "); p = num(p, s->fan[0], 1); if (s->fan[1] > 0) { p = str(p, " and "); p = num(p, s->fan[1], 1); } p = str(p, " rpm"); }
    p = l3; *p = 0;
    if (s->battery >= 0) {
        long mw = s->voltage > 0 ? s->voltage / 10 * (s->current < 0 ? -s->current : s->current) / 100 : 0;
        p = str(p, "battery "); p = num(p, s->battery, 1); p = str(p, "%, ");
        p = str(p, s->current < 0 ? "uses " : "charges with "); p = num(p, (mw + 500) / 1000, 1); p = str(p, " W");
        if (left >= 0) { p = str(p, ", "); p = num(p, left / 60, 1); *p++ = ':'; p = num(p, left % 60, 2); p = str(p, " left"); }
    } else str(p, "no battery");
    mk(O_L1, G_STRING, 0, (LONG)l1, 7 * cw, 2 * ch + 8 * H, 36 * cw, ch);
    mk(O_L2, G_STRING, 0, (LONG)l2, 7 * cw, 3 * ch + 8 * H, 36 * cw, ch);
    mk(O_L3, G_STRING, 0, (LONG)l3, 7 * cw, 4 * ch + 8 * H, 36 * cw, ch);
    mk(O_SAVE, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, (LONG)"Save", 4 * cw, 6 * ch + 8 * H, 10 * cw, ch + 2);
    mk(O_USE, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT | OF_FL3DACT, (LONG)"Use", 18 * cw, 6 * ch + 8 * H, 10 * cw, ch + 2);
    mk(O_CANCEL, G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, (LONG)"Cancel", 32 * cw, 6 * ch + 8 * H, 10 * cw, ch + 2);
    o[O_ROOT].ob_height = 8 * ch + 8 * H;
    o[O_ROOT].ob_next = NIL; o[O_ROOT].ob_head = 1; o[O_ROOT].ob_tail = O_N - 1;
    for (i = 1; i < O_N; i++) o[i].ob_next = (i + 1 < O_N) ? i + 1 : O_ROOT;
    o[O_N - 1].ob_flags |= OF_LASTOB;
    for (i = 0; i < NSET; i++) if (set[i]) o[box[i]].ob_state |= OS_SELECTED;
    o[set[S_12] ? O_12 : O_24].ob_state |= OS_SELECTED;
    if (!set[S_F]) o[O_C].ob_state |= OS_SELECTED;
    if (s->cpu <= 0) o[O_TEMP].ob_state |= OS_DISABLED, o[O_C].ob_state |= OS_DISABLED, o[O_F].ob_state |= OS_DISABLED;
    if (s->graphics <= 0) o[O_GFX].ob_state |= OS_DISABLED;
    if (s->fan[0] <= 0) o[O_FAN].ob_state |= OS_DISABLED;
    if (s->battery < 0) o[O_BAT].ob_state |= OS_DISABLED, o[O_LEFT].ob_state |= OS_DISABLED;

    for (i = 1; i < O_N; i++)            /* (selected and disabled can't be read) */
        if (o[i].ob_state & OS_DISABLED) o[i].ob_state &= ~OS_SELECTED;

    form_center(o, &x, &y, &w, &h);
    form_dial(0, 0, 0, 0, 0, x, y, w, h);
    objc_draw(o, 0, 8, x, y, w, h);
    for (;;) {
        r = form_do(o, 0) & 0x7FFF;
        if (r != O_C && r != O_F) break;
        o[O_C].ob_state = (WORD)((o[O_C].ob_state & ~OS_SELECTED) | (r == O_C ? OS_SELECTED : 0));
        o[O_F].ob_state = (WORD)((o[O_F].ob_state & ~OS_SELECTED) | (r == O_F ? OS_SELECTED : 0));
        objc_draw(o, O_C, 0, x, y, w, h);
        objc_draw(o, O_F, 0, x, y, w, h);
    }
    form_dial(3, 0, 0, 0, 0, x, y, w, h);
    if (r == O_SAVE || r == O_USE) {
        for (i = 0; i < NSET; i++) if (!(o[box[i]].ob_state & OS_DISABLED)) set[i] = (o[box[i]].ob_state & OS_SELECTED) != 0;
        if (r == O_SAVE && !save()) form_alert(1, "[3][STATUS.INF can't be written.|The settings hold until the|computer is switched off.][ OK ]");
    }
}

int main(void)
{
    struct sensors s;
    char now[128], was[128] = "";
    WORD id = appl_init(), msg[8], d, ev, warned = 0;
    long left = -1;
    if (id < 0) return 1;
    graf_handle(&cw, &ch, &d, &d);
    if (menu_register(id, "  Menu Bar...") < 0 || !xg_status("")) { appl_exit(); return 1; }
    load();
    for (;;) {
        ask(&s);
        left = minutes(&s);
        line(now, &s, left);
        now[63] = 0;
        if (strcmp(now, was)) { xg_status(now); strcpy(was, now); }
        if (s.battery < 0 || s.current >= 0 || s.battery > 15) warned = 0;
        else if ((s.battery <= 10 && warned < 1) || (s.battery <= 4 && warned < 2)) {
            warned = s.battery <= 4 ? 2 : 1;
            form_alert(1, "[1][The battery is nearly empty.|Save your work, or connect|the charger.][ OK ]");
        }
        ev = evnt_multi(EV_MESAG | EV_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, set[S_SEC] ? 1000L : 2000L, &d, &d, &d, &d, &d, &d);
        if (ev & EV_MESAG) {
            if (msg[0] == AC_OPEN) { ask(&s); dialog(&s, left); was[0] = 1; was[1] = 0; }
            else if (msg[0] == 50) break;           /* AP_TERM */
        }
    }
    xg_status(NULL);
    appl_exit();
    return 0;
}
