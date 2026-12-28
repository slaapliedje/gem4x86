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
 * XCLOCK.APP - desktop clock for XGEM.
 *
 * An analogue clock in a resizable window: hour and minute hands, an
 * optional second hand and an optional date line, both switched from the
 * Options menu.  Drawn in the workspace's theme: the Workbench clock look
 * (white face, black hands, blue or orange second hand) in the AmigaOS
 * themes, TOS colours otherwise, and plain black and white on two-colour
 * workspaces.  The face stays round on screens with tall or wide pixels.
 * Each second only the hands that moved are rubbed out and redrawn, so it
 * does not flicker.  The window position and the options are kept in
 * XCLOCK.INF next to the program.
 */
#include <string.h>
#include <osbind.h>
#include "gembind.h"
#include "../crt/crt.h"
CRT_STACK(8192)

/* sin(i * 6 degrees) * 1000 */
static const WORD sin60[60] = {
    0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000, 995, 978, 951, 914,
    866, 809, 743, 669, 588, 500, 407, 309, 208, 105, 0, -105, -208, -309, -407, -500, -588, -669, -743,
    -809, -866, -914, -951, -978, -995, -1000, -995, -978, -951, -914, -866, -809, -743, -669, -588, -500,
    -407, -309, -208, -105 };
#define SIN(i) sin60[((i) % 60 + 60) % 60]
#define COS(i) sin60[((i) % 60 + 75) % 60]

static WORD apid, vh, cw, ch, win = -1, theme, planes;
static WORD ax = 1, ay = 1;                  /* pixel shape: x and y units of one length */
static WORD opt_sec = 1, opt_date = 1;
static WORD wx = -1, wy, ww, wh;             /* window outer rectangle */
static WORD p_bg, p_face, p_rim, p_hand, p_sec, p_text;
static WORD last_h = -1, last_m = -1, last_s = -1;
static char inf_path[128];

#define KIND (NAME | CLOSER | MOVER | SIZER | FULLER)

/* ------------------------------------------------------------ menu */
static const char *titles[] = { " Clock ", " File ", " Options ", 0 };
static const char *it_desk[] = { "  About XClock...  ", "-------------------", 0 };
static const char *it_file[] = { "  Quit       ^Q ", 0 };
static const char *it_opt[]  = { "  Second Hand  ", "  Date         ", 0 };
static const char **menus[] = { it_desk, it_file, it_opt };
static OBJECT menu[40];
static WORD mi_about, mi_quit, mi_sec, mi_date;

static void build_menu(WORD sw, WORD sh)
{
    OBJECT *o = menu;
    WORD nt = 3, i, k, x = 0, n, mbh = ch + 3, scr;
    memset(menu, 0, sizeof menu);
    o[0].ob_type = G_IBOX; o[0].ob_width = sw; o[0].ob_height = sh; o[0].ob_head = 1;
    o[1].ob_type = G_BOX; o[1].ob_spec = 0x00001100L; o[1].ob_width = sw; o[1].ob_height = mbh;
    o[1].ob_head = o[1].ob_tail = 2;
    o[2].ob_type = G_IBOX; o[2].ob_x = 2 * cw; o[2].ob_height = mbh + 1; o[2].ob_next = 1;
    o[2].ob_head = 3; o[2].ob_tail = 3 + nt - 1;
    for (i = 0; i < nt; i++) {
        WORD t = 3 + i, len = (WORD)strlen(titles[i]);
        o[t].ob_type = G_TITLE; o[t].ob_spec = (LONG)titles[i];
        o[t].ob_x = x; o[t].ob_width = len * cw; o[t].ob_height = mbh - 1;
        o[t].ob_next = (i + 1 < nt) ? t + 1 : 2; o[t].ob_head = o[t].ob_tail = NIL;
        x += len * cw;
    }
    o[2].ob_width = x;
    scr = 3 + nt;
    o[1].ob_next = scr;
    o[scr].ob_type = G_IBOX; o[scr].ob_y = mbh; o[scr].ob_width = sw; o[scr].ob_height = sh - mbh;
    o[scr].ob_next = 0; o[0].ob_tail = scr;
    n = scr + 1;
    o[scr].ob_head = n;
    for (i = 0; i < nt; i++) {
        WORD bx = n, cnt = 0, wmax = 0;
        const char **it = menus[i];
        while (it[cnt]) { if ((WORD)strlen(it[cnt]) > wmax) wmax = (WORD)strlen(it[cnt]); cnt++; }
        o[bx].ob_type = G_BOX; o[bx].ob_spec = 0x00FF1100L;
        o[bx].ob_x = 2 * cw + o[3 + i].ob_x; o[bx].ob_width = wmax * cw; o[bx].ob_height = cnt * ch;
        o[bx].ob_head = bx + 1; o[bx].ob_tail = bx + cnt;
        for (k = 0; k < cnt; k++) {
            OBJECT *p = &o[bx + 1 + k];
            p->ob_type = G_STRING; p->ob_spec = (LONG)it[k];
            p->ob_y = k * ch; p->ob_width = wmax * cw; p->ob_height = ch;
            p->ob_next = (k + 1 < cnt) ? bx + 2 + k : bx;
            p->ob_head = p->ob_tail = NIL;
            if (it[k][0] == '-') p->ob_state = OS_DISABLED;
        }
        if (i == 0) mi_about = bx + 1;
        if (i == 1) mi_quit = bx + 1;
        if (i == 2) { mi_sec = bx + 1; mi_date = bx + 2; }
        o[bx].ob_next = (i + 1 < nt) ? bx + cnt + 1 : scr;
        n = bx + cnt + 1;
    }
    {   /* the last drop-down box is the tail of the screen box */
        WORD b = o[scr].ob_head, last = b;
        while (o[b].ob_next != scr) { last = o[b].ob_next; b = last; }
        o[scr].ob_tail = last;
    }
    o[n - 1].ob_flags |= OF_LASTOB;
    menu_icheck(menu, mi_sec, opt_sec);
    menu_icheck(menu, mi_date, opt_date);
}

/* ------------------------------------------------------------ theme */
static void get_theme(void)
{
    WORD t = 0, o2, o3, o4;
    if (!appl_getinfo(XGI_THEME, &t, &o2, &o3, &o4)) t = XTH_TOS4;
    theme = t;
    if (planes < 2) {                          /* two colours: paper and ink */
        p_bg = 0; p_face = 0; p_rim = 1; p_hand = 1; p_sec = 1; p_text = 1;
    } else if (theme == XTH_AMIGA13) {         /* blue white black orange */
        p_bg = 0; p_face = 1; p_rim = 2; p_hand = 2; p_sec = 3; p_text = 1;
    } else if (theme == XTH_AMIGA20) {         /* grey black white blue */
        p_bg = 0; p_face = 2; p_rim = 1; p_hand = 1; p_sec = 3; p_text = 1;
    } else {                                   /* TOS: grey window, white face, red seconds */
        p_bg = planes >= 4 ? 8 : 0; p_face = 0; p_rim = 1; p_hand = 1; p_sec = 2; p_text = 1;
    }
}

/* --------------------------------------------------------- geometry */
typedef struct { WORD cx, cy, rx, ry, datey, x, y, w, h; } FACE;

static void work_rect(WORD *x, WORD *y, WORD *w, WORD *h)
{
    wind_get(win, WF_WORKXYWH, x, y, w, h);
}

static void face_of(FACE *f)
{
    WORD x, y, w, h, r, hh;
    work_rect(&x, &y, &w, &h);
    f->x = x; f->y = y; f->w = w; f->h = h;
    hh = opt_date ? h - ch - 4 : h;            /* the date line under the face */
    r = (WORD)((w - 8) / (2 * ax));
    if ((hh - 8) / (2 * ay) < r) r = (WORD)((hh - 8) / (2 * ay));
    if (r < 4) r = 4;
    f->rx = (WORD)(r * ax); f->ry = (WORD)(r * ay);
    f->cx = x + w / 2; f->cy = y + hh / 2;
    f->datey = f->cy + f->ry + 3;
}

static void pt(const FACE *f, WORD pos60, long len1000, WORD *px, WORD *py)
{
    *px = (WORD)(f->cx + (long)SIN(pos60) * f->rx / 1000 * len1000 / 1000);
    *py = (WORD)(f->cy - (long)COS(pos60) * f->ry / 1000 * len1000 / 1000);
}

/* a hand as a filled kite: tip at len, tail behind the centre, width w (per mille) */
static void hand_poly(const FACE *f, WORD pos, WORD len, WORD wide, WORD *p)
{
    pt(f, pos, len, &p[0], &p[1]);
    pt(f, pos + 15, wide, &p[2], &p[3]);
    pt(f, pos + 30, 120, &p[4], &p[5]);
    pt(f, pos + 45, wide, &p[6], &p[7]);
}

static void draw_hand(const FACE *f, WORD pos, WORD len, WORD wide, WORD col)
{
    WORD p[8];
    hand_poly(f, pos, len, wide, p);
    vsf_color(vh, col); vsf_interior(vh, 1); vsf_perimeter(vh, 1);
    vsl_color(vh, col);
    v_fillarea(vh, 4, p);
}

static void draw_second(const FACE *f, WORD s, WORD col)
{
    WORD p[4];
    pt(f, s + 30, 150, &p[0], &p[1]);
    pt(f, s, 900, &p[2], &p[3]);
    vsl_color(vh, col);
    v_pline(vh, 2, p);
}

/* erase: 0 draw, 1 rub out all, 2 rub out the second hand only */
static void hands(const FACE *f, WORD h, WORD m, WORD s, int erase)
{
    WORD hp = (WORD)((h % 12) * 5 + m / 12);
    if (erase != 2) {
        draw_hand(f, hp, 520, 70, erase ? p_face : p_hand);
        draw_hand(f, m, 820, 55, erase ? p_face : p_hand);
    }
    if (opt_sec && s >= 0) draw_second(f, s, erase ? p_face : p_sec);
    if (!erase) {                                  /* the centre boss */
        WORD c[4];
        c[0] = f->cx - ax; c[1] = f->cy - ay; c[2] = f->cx + ax; c[3] = f->cy + ay;
        vsf_color(vh, p_hand); vr_recfl(vh, c);
    }
}

static long rd_hz(void) { return *(volatile long *)0x4BAL; }

/* GEMDOS time counts in two-second steps: the 200 Hz timer gives the odd
 * seconds in between */
static void now(WORD *h, WORD *m, WORD *s, char *date)
{
    static WORD prev2 = -1;
    static long at;
    UWORD t = Tgettime(), d = Tgetdate();
    WORD dd = d & 31, mm = (d >> 5) & 15, yy = (WORD)(((d >> 9) + 80) % 100), s2 = (WORD)((t & 31) * 2);
    long hz = Supexec(rd_hz);
    if (s2 != prev2) { prev2 = s2; at = hz; }
    *h = (WORD)(t >> 11); *m = (WORD)((t >> 5) & 63);
    *s = (WORD)(s2 + (hz - at >= 200 ? 1 : 0));
    if (*s > 59) *s = 59;
    date[0] = (char)('0' + dd / 10); date[1] = (char)('0' + dd % 10); date[2] = '/';
    date[3] = (char)('0' + mm / 10); date[4] = (char)('0' + mm % 10); date[5] = '/';
    date[6] = (char)('0' + yy / 10); date[7] = (char)('0' + yy % 10); date[8] = 0;
}

/* whole clock, clipped to clip */
static void draw_all(const WORD *clip)
{
    FACE f;
    WORD p[2 * 60 + 2], i, h, m, s, c[4];
    char date[10];
    face_of(&f);
    vs_clip(vh, 1, clip);
    vswr_mode(vh, 1);
    vsf_interior(vh, 1); vsf_perimeter(vh, 0);
    c[0] = f.x; c[1] = f.y; c[2] = f.x + f.w - 1; c[3] = f.y + f.h - 1;
    vsf_color(vh, p_bg); vr_recfl(vh, c);
    /* the face: a 60-sided polygon, filled, with a rim */
    for (i = 0; i < 60; i++) pt(&f, i, 1000, &p[2 * i], &p[2 * i + 1]);
    p[120] = p[0]; p[121] = p[1];
    vsf_color(vh, p_face); vsf_perimeter(vh, 0);
    v_fillarea(vh, 60, p);
    vsl_color(vh, p_rim);
    v_pline(vh, 61, p);
    /* ticks: thick at the hours */
    for (i = 0; i < 60; i++) {
        WORD q[4], big = (i % 5) == 0;
        if (!big && f.rx < 40 * ax) continue;          /* too small for minute ticks */
        pt(&f, i, big ? 840 : 920, &q[0], &q[1]);
        pt(&f, i, 960, &q[2], &q[3]);
        vsl_color(vh, p_rim);
        v_pline(vh, 2, q);
        if (big) { q[0] += ax > 1 ? 1 : 0; q[2] += ax > 1 ? 1 : 0; if (ax > 1) v_pline(vh, 2, q); }
    }
    now(&h, &m, &s, date);
    hands(&f, h, m, s, 0);
    last_h = h; last_m = m; last_s = s;
    if (opt_date) {
        vst_color(vh, p_text); vswr_mode(vh, 2);
        vst_alignment(vh, 1, 5);
        v_gtext(vh, f.cx, f.datey, date);
        vst_alignment(vh, 0, 0);
        vswr_mode(vh, 1);
    }
    vs_clip(vh, 0, NULL);
}

static void redraw(WORD x, WORD y, WORD w, WORD h)
{
    WORD rx, ry, rw, rh, c[4];
    wind_update(1);
    graf_mouse(256, NULL);
    wind_get(win, WF_FIRSTXYWH, &rx, &ry, &rw, &rh);
    while (rw && rh) {
        if (rx < x + w && rx + rw > x && ry < y + h && ry + rh > y) {
            c[0] = rx > x ? rx : x; c[1] = ry > y ? ry : y;
            c[2] = (rx + rw < x + w ? rx + rw : x + w) - 1;
            c[3] = (ry + rh < y + h ? ry + rh : y + h) - 1;
            draw_all(c);
        }
        wind_get(win, WF_NEXTXYWH, &rx, &ry, &rw, &rh);
    }
    graf_mouse(257, NULL);
    wind_update(0);
}

/* once a second: move the hands that moved, through the rectangle list */
static void tick(void)
{
    WORD h, m, s, rx, ry, rw, rh, c[4];
    char date[10];
    FACE f;
    if (win < 0) return;
    now(&h, &m, &s, date);
    if (h == last_h && m == last_m && (!opt_sec || s == last_s)) return;
    if (opt_date && h == 0 && m == 0 && last_h == 23) {     /* midnight: the date changed */
        WORD x, y, w, hh;
        work_rect(&x, &y, &w, &hh);
        redraw(x, y, w, hh);
        return;
    }
    face_of(&f);
    wind_update(1);
    graf_mouse(256, NULL);
    wind_get(win, WF_FIRSTXYWH, &rx, &ry, &rw, &rh);
    while (rw && rh) {
        c[0] = rx; c[1] = ry; c[2] = rx + rw - 1; c[3] = ry + rh - 1;
        vs_clip(vh, 1, c);
        vswr_mode(vh, 1);
        hands(&f, last_h, last_m, opt_sec ? last_s : -1, (h == last_h && m == last_m) ? 2 : 1);
        hands(&f, h, m, opt_sec ? s : -1, 0);
        vs_clip(vh, 0, NULL);
        wind_get(win, WF_NEXTXYWH, &rx, &ry, &rw, &rh);
    }
    graf_mouse(257, NULL);
    wind_update(0);
    last_h = h; last_m = m; last_s = s;
}

/* ------------------------------------------------------------ settings */
static WORD num(const char **p)
{
    WORD v = 0, neg = 0;
    while (**p == ' ' || **p == ',') (*p)++;
    if (**p == '-') { neg = 1; (*p)++; }
    while (**p >= '0' && **p <= '9') v = (WORD)(v * 10 + *(*p)++ - '0');
    return neg ? -v : v;
}

static void load_inf(void)
{
    char buf[80];
    const char *p = buf;
    long fd = Fopen(inf_path, 0), n;
    if (fd < 0) return;
    n = Fread((short)fd, sizeof buf - 1, buf);
    Fclose((short)fd);
    if (n <= 0) return;
    buf[n] = 0;
    opt_sec = num(&p) != 0; opt_date = num(&p) != 0;
    wx = num(&p); wy = num(&p); ww = num(&p); wh = num(&p);
}

static void put(char **p, WORD v)
{
    char t[8];
    WORD i = 0;
    if (v < 0) { *(*p)++ = '-'; v = (WORD)-v; }
    do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (i) *(*p)++ = t[--i];
    *(*p)++ = ',';
}

static void save_inf(void)
{
    char buf[80], *p = buf;
    long fd;
    if (win >= 0) wind_get(win, WF_CURRXYWH, &wx, &wy, &ww, &wh);
    put(&p, opt_sec); put(&p, opt_date); put(&p, wx); put(&p, wy); put(&p, ww); put(&p, wh);
    p[-1] = '\r'; *p++ = '\n';
    fd = Fcreate(inf_path, 0);
    if (fd < 0) return;
    Fwrite((short)fd, p - buf, buf);
    Fclose((short)fd);
}

/* ------------------------------------------------------------ main */
static void about(void)
{
    form_alert(1, "[1][XClock - the XGEM desktop clock|Resize the window to resize|the clock; the Options menu|shows the second hand and date.][ OK ]");
}

int main(int argc, char **argv)
{
    WORD msg[8], ev, mx, my, mb, ks, kr, br, bw, bh, dx, dy, dw, dh, quit = 0;
    WORD x, y, w, h;
    XG_WSDATA d;
    char *e;

    apid = appl_init();
    if (apid < 0) return 1;
    /* XCLOCK.INF beside the program */
    inf_path[0] = 0;
    if (argc > 0 && argv[0]) strncpy(inf_path, argv[0], 100);
    e = strrchr(inf_path, '\\');
    if (e) strcpy(e + 1, "XCLOCK.INF"); else strcpy(inf_path, "XCLOCK.INF");

    vh = v_opnvwk(graf_handle(&cw, &ch, &bw, &bh));
    planes = vq_planes(vh);
    if (xg_wsinfo(xg_wsofapp(-1), &d) && d.exists) {
        if (d.disp_w >= 512 && d.disp_h < 400) { ax = 2; ay = 1; }       /* 640x200/240: tall pixels */
        else if (d.disp_w < 512 && d.disp_h >= 400) { ax = 1; ay = 2; }  /* 320x400/480: wide pixels */
    }
    get_theme();
    load_inf();
    wind_get(0, WF_WORKXYWH, &dx, &dy, &dw, &dh);
    build_menu(dx + dw, dy + dh);
    menu_bar(menu, 1);
    menu_register(apid, "  XClock");

    if (wx < 0 || ww < 32 || wh < 32 || wx > dx + dw - 16 || wy > dy + dh - 16) {
        WORD r = 48;                                   /* default: top right */
        wind_calc(0, KIND, 0, 0, (WORD)(2 * r * ax + 8), (WORD)(2 * r * ay + 8 + ch + 4), &x, &y, &ww, &wh);
        wx = dx + dw - ww - 8; wy = dy + 8;
    }
    win = wind_create(KIND, dx, dy, dw, dh);
    if (win < 0) { form_alert(1, "[3][No window left for the clock.][ OK ]"); menu_bar(menu, 0); appl_exit(); return 1; }
    wind_set(win, WF_NAME, (WORD)((long)" Clock " >> 16), (WORD)(long)" Clock ", 0, 0);
    wind_open(win, wx, wy, ww, wh);

    while (!quit) {
        ev = evnt_multi(MU_MESAG | MU_TIMER | MU_KEYBD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                        msg, opt_sec ? 250L : 1000L, &mx, &my, &mb, &ks, &kr, &br);
        if (ev & MU_KEYBD) {
            if ((ks & 4) && (kr & 0xFF) == 17) quit = 1;              /* ^Q */
        }
        if (ev & MU_MESAG) {
            switch (msg[0]) {
            case WM_REDRAW: redraw(msg[4], msg[5], msg[6], msg[7]); break;
            case WM_TOPPED: wind_set(win, WF_TOP, 0, 0, 0, 0); break;
            case WM_CLOSED: quit = 1; break;
            case AP_TERM:   quit = 1; break;
            case WM_MOVED:
                wind_set(win, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
                break;
            case WM_SIZED: {
                WORD mw, mh;
                mw = msg[6] < 64 ? 64 : msg[6]; mh = msg[7] < 64 ? 64 : msg[7];
                wind_set(win, WF_CURRXYWH, msg[4], msg[5], mw, mh);
                work_rect(&x, &y, &w, &h);
                redraw(x, y, w, h);                    /* the whole face scales */
                break;
            }
            case WM_FULLED: {
                WORD cx, cy, cw2, ch2, px, py, pw, ph;
                wind_get(win, WF_CURRXYWH, &cx, &cy, &cw2, &ch2);
                wind_get(win, WF_FULLXYWH, &x, &y, &w, &h);
                if (cx == x && cy == y && cw2 == w && ch2 == h) {
                    wind_get(win, WF_PREVXYWH, &px, &py, &pw, &ph);
                    wind_set(win, WF_CURRXYWH, px, py, pw, ph);
                } else wind_set(win, WF_CURRXYWH, x, y, w, h);
                work_rect(&x, &y, &w, &h);
                redraw(x, y, w, h);
                break;
            }
            case MN_SELECTED: {
                WORD item = msg[4];
                if (item == mi_about) about();
                else if (item == mi_quit) quit = 1;
                else if (item == mi_sec || item == mi_date) {
                    if (item == mi_sec) opt_sec = !opt_sec; else opt_date = !opt_date;
                    menu_icheck(menu, mi_sec, opt_sec);
                    menu_icheck(menu, mi_date, opt_date);
                    work_rect(&x, &y, &w, &h);
                    redraw(x, y, w, h);
                }
                menu_tnormal(menu, msg[3], 1);
                break;
            }
            case XM_THEME:
                get_theme();
                work_rect(&x, &y, &w, &h);
                redraw(x, y, w, h);
                break;
            }
        }
        if (ev & MU_TIMER) tick();
    }
    save_inf();
    wind_close(win);
    wind_delete(win);
    menu_bar(menu, 0);
    v_clsvwk(vh);
    appl_exit();
    return 0;
}
