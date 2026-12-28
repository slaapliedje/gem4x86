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
/*
 * pc_fsel.c - the PC's file selector.
 *
 * It always shows long names.  What it gives back depends on the program: one
 * that has said Pdomain(1) gets long names, any other the short ones, for
 * which it has 13 characters of room.  Directories are read with Dxreaddir,
 * once for each kind of name; where that does not work (drive U:), with Fsfirst.
 * Drive, folders, pattern and order are pop-ups, as in TOS 5.
 */
#include "aes.h"

#define MAXROWS 24
#define MAXCOL  72
#define PATHMAX 256
#define NRECENT 8
#define NPOP    26

enum { O_ROOT, O_TITLE, O_DIRL, O_DIRB, O_DIR, O_SELL, O_SELB, O_SEL, O_CLOSER, O_INFO, O_LIST, O_ROW0,
       O_UP = O_ROW0 + MAXROWS, O_TRACK, O_KNOB, O_DOWN, O_DRIVE, O_PATHS, O_MASK, O_SORT, O_NEW, O_OK, O_CANCEL, O_N };

typedef struct { OBJECT *mn_tree; WORD mn_menu, mn_item, mn_scroll, mn_keystate; } POPUP;

typedef struct {
    char *lng;                  /* the name shown; shrt if it has no other */
    char  shrt[14];
    UBYTE dir;
    unsigned long size;
    UWORD date, time;
} ENTRY;

typedef struct {                /* a line of text that may be longer than its field */
    char  val[PATHMAX];
    WORD  pos, off, vis, obj;
    char  view[MAXCOL + 1], tmpl[MAXCOL + 1];
    TEDINFO ted;
} FIELD;

typedef struct {
    OBJECT  ob[O_N];
    FIELD   dir, sel;
    char    last[PATHMAX], mask[64], appmask[64];
    char    title[48], info[MAXCOL], rows[MAXROWS][MAXCOL + 2];
    char    tdrive[14], tpaths[14], tmask[14], tsort[14];
    TEDINFO tinfo, tpop[5];
    OBJECT  pop[NPOP + 1];
    char    ptxt[NPOP][MAXCOL];
    ENTRY **e;
    WORD    n, cap, top, cur, nrows, cols, lng, sort, full;
} FS;

static char recent[NRECENT][128];
static WORD last_sort;
static const char *const sort_name[] = { "Name", "Date", "Size", "Type", "none" };

/* ------------------------------------------------------------- names */
static int name_match(const char *p, const char *pe, const char *s)
{
    for (; p < pe; p++, s++) {
        if (*p == '*') {
            for (p++; ; s++) { if (name_match(p, pe, s)) return 1; if (!*s) return 0; }
        }
        if (!*s || (*p != '?' && ktoupper(*p) != ktoupper(*s))) return 0;
    }
    return !*s;
}

/* patterns with commas between them; "*.*" is everything, "*." what has no extension */
static int in_mask(const char *m, const char *s)
{
    for (;;) {
        const char *e = m;
        while (*e && *e != ',') e++;
        if (e - m == 3 && !kstrnicmp(m, "*.*", 3)) return 1;
        if (e - m == 2 && m[0] == '*' && m[1] == '.' && !kstrchr(s, '.')) return 1;
        if (name_match(m, e, s)) return 1;
        if (!*e) return 0;
        m = e + 1;
    }
}

static int is_83(const char *s, long n)
{
    WORD i, dot = -1;
    if (!n) return 0;
    for (i = 0; i < n; i++) {
        if (s[i] == '.') { if (dot >= 0 || !i) return 0; dot = i; }
        else if (s[i] == ' ' || kstrchr("+,;=[]\"*?<>|/\\:", s[i])) return 0;
    }
    return dot < 0 ? n <= 8 : dot <= 8 && n - dot - 1 <= 3;
}

static int short_path(const char *p)
{
    const char *e;
    if (p[0] && p[1] == ':') p += 2;
    for (; *p; p = *e ? e + 1 : e) {
        for (e = p; *e && *e != '\\'; e++) ;
        if (e > p && !is_83(p, e - p)) return 0;
    }
    return 1;
}

static void cut_83(char *s)
{
    char o[14], *dot = kstrrchr(s, '.'), *p;
    WORD n = 0, x = 0;
    if (dot == s) dot = NULL;
    for (p = s; *p && p != dot && n < 8; p++) if (is_83((char[2]){ *p, 0 }, 1)) o[n++] = (char)ktoupper(*p);
    if (!n) o[n++] = '_';
    if (dot && dot[1]) {
        o[n++] = '.';
        for (p = dot + 1; *p && x < 3; p++) if (is_83((char[2]){ *p, 0 }, 1)) { o[n++] = (char)ktoupper(*p); x++; }
        if (!x) n--;
    }
    o[n] = 0;
    kstrcpy(s, o);
}

/* ------------------------------------------------------------- the list */
static void list_free(FS *f)
{
    WORD i;
    for (i = 0; i < f->n; i++) kfree(f->e[i]);
    if (f->e) kfree(f->e);
    f->e = NULL; f->n = f->cap = 0;
}

static int list_add(FS *f, const char *s, const char *l, WORD attr, unsigned long size, UWORD date, UWORD time)
{
    ENTRY *e;
    long ln = kstrlen(l);
    if (attr & 0x0E) return 1;                  /* hidden, system, the disk's name */
    if (s[0] == '.' && (!s[1] || (s[1] == '.' && !s[2]))) return 1;
    if (!(attr & 0x10) && !in_mask(f->mask, s) && !in_mask(f->mask, l)) return 1;
    if (f->n == f->cap) {
        ENTRY **t = f->cap < 8000 ? kalloc((long)(f->cap + 256) * (long)sizeof *t) : NULL;
        if (!t) return 0;
        if (f->e) { kmemcpy(t, f->e, (long)f->n * (long)sizeof *t); kfree(f->e); }
        f->e = t; f->cap += 256;
    }
    e = kalloc((long)sizeof *e + ln + 1);
    if (!e) return 0;
    kstrncpy0(e->shrt, s, sizeof e->shrt);
    e->lng = (char *)(e + 1);
    kstrcpy(e->lng, l);
    e->dir = (attr & 0x10) != 0; e->size = size; e->date = date; e->time = time;
    f->e[f->n++] = e;
    return 1;
}

static const char *ext_of(const char *s) { const char *d = kstrrchr(s, '.'); return d ? d + 1 : ""; }

static int before(const ENTRY *a, const ENTRY *b, WORD sort)
{
    int c = 0;
    if (sort == 4) return 0;
    if (a->dir != b->dir) return a->dir > b->dir;
    if (sort == 1) c = a->date != b->date ? (a->date > b->date ? -1 : 1) : a->time != b->time ? (a->time > b->time ? -1 : 1) : 0;
    if (sort == 2 && !a->dir) c = a->size != b->size ? (a->size > b->size ? -1 : 1) : 0;
    if (sort == 3) c = kstricmp(ext_of(a->lng), ext_of(b->lng));
    return c ? c < 0 : kstricmp(a->lng, b->lng) < 0;
}

static void list_sort(FS *f)
{
    WORD gap, i, j;
    if (f->sort == 4) return;
    for (gap = f->n / 2; gap > 0; gap /= 2)
        for (i = gap; i < f->n; i++) {
            ENTRY *t = f->e[i];
            for (j = i; j >= gap && before(t, f->e[j - gap], f->sort); j -= gap) f->e[j] = f->e[j - gap];
            f->e[j] = t;
        }
}

static unsigned long get32(const UWORD *x) { return x[0] | (unsigned long)x[1] << 16; }

static void list_read(FS *f)
{
    char dir[PATHMAX], ln[PATHMAX + 8], sn[32], *bs;
    UWORD x[32], y[32];
    long h, g, xr, r;

    list_free(f);
    f->top = 0; f->cur = -1; f->full = 0;
    if (f->dir.val[0] && f->dir.val[1] != ':' && f->dir.val[0] != '\\') {     /* no drive: the current one */
        kstrcpy(dir, f->dir.val);
        f->dir.val[0] = (char)('A' + Dgetdrv()); f->dir.val[1] = ':'; f->dir.val[2] = '\\';
        kstrncpy0(f->dir.val + 3, dir, PATHMAX - 3);
    }
    bs = kstrrchr(f->dir.val, '\\');
    if (!bs) { kstrcpy(f->dir.val + 2, "\\"); bs = f->dir.val + 2; }
    if (!bs[1]) kstrncpy0(bs + 1, f->mask[0] ? f->mask : "*.*", 60);
    kstrncpy0(f->mask, bs + 1, sizeof f->mask);
    kstrcpy(f->last, f->dir.val);
    kstrcpy(dir, f->dir.val);
    dir[bs - f->dir.val + 1] = 0;

    h = Dopendir(dir, 0);
    g = h >= 0 ? Dopendir(dir, 1) : -1;
    if (h >= 0 && g >= 0) {
        while ((r = Dxreaddir(PATHMAX + 4, h, ln, (void *)x, &xr)) == 0) {
            do r = Dxreaddir(sizeof sn, g, sn, (void *)y, &xr);     /* the same file's other name */
            while (r == 0 && (x[1] != y[1] || x[2] != y[2]));
            if (r) break;
            if (!list_add(f, sn, ln + 4, x[20], get32(x + 8), x[15], x[14])) { f->full = 1; break; }
        }
    } else {
        XDTA d, *old = XFgetdta();
        kstrcat(dir, "*.*");
        XFsetdta(&d);
        for (r = Fsfirst(dir, 0x10); r == 0; r = Fsnext())
            if (!list_add(f, d.name, d.name, d.attrib, (unsigned long)d.length, d.date, d.time)) { f->full = 1; break; }
        XFsetdta(old);
    }
    if (h >= 0) Dclosedir(h);
    if (g >= 0) Dclosedir(g);
    list_sort(f);
}

static WORD list_find(FS *f, const char *name)
{
    WORD i;
    for (i = 0; i < f->n; i++)
        if (!kstricmp(f->e[i]->lng, name) || !kstricmp(f->e[i]->shrt, name)) return i;
    return -1;
}

/* ------------------------------------------------------------- what is shown */
static void field_view(FIELD *e)
{
    WORD len = (WORD)kstrlen(e->val), i;
    if (e->pos > len) e->pos = len;
    if (e->pos < e->off) e->off = e->pos;
    if (e->pos - e->off > e->vis - 1) e->off = e->pos - e->vis + 1;
    if (e->off > 0 && len - e->off < e->vis - 1) e->off = kmax(0, len - e->vis + 1);
    for (i = 0; i < e->vis; i++) e->view[i] = e->off + i < len ? e->val[e->off + i] : ' ';
    e->view[e->vis] = 0;
}

static void field_set(FIELD *e, const char *s)
{
    if (s != e->val) kstrncpy0(e->val, s, PATHMAX);
    e->pos = (WORD)kstrlen(e->val); e->off = 0;
    field_view(e);
}

static void num(char *to, unsigned long v, WORD w)      /* right-justified, in K or M where it has to */
{
    char b[14], u = 0;
    WORD l;
    if (v > 9999999UL) { v >>= 10; u = 'K'; }
    if (v > 999999UL && u) { v >>= 10; u = 'M'; }
    kitoa((long)v, b);
    l = (WORD)kstrlen(b);
    if (u) { b[l++] = u; b[l] = 0; }
    if (l <= w) kmemcpy(to + w - l, b, l);
}

static void rows(FS *f)
{
    OBJECT *o = f->ob;
    WORD i, c, sized = f->cols >= 28, nw = f->cols - (sized ? 11 : 2), files = 0;    /* no room: names only */
    char b[14];
    if (f->top > f->n - f->nrows) f->top = f->n - f->nrows;
    if (f->top < 0) f->top = 0;
    for (i = 0; i < f->nrows; i++) {
        WORD k = f->top + i;
        char *r = f->rows[i];
        ENTRY *e;
        kmemset(r, ' ', f->cols); r[f->cols] = 0;
        o[O_ROW0 + i].ob_state = 0;
        o[O_ROW0 + i].ob_flags &= ~(OF_SELECTABLE | OF_TOUCHEXIT);
        if (k >= f->n) continue;
        e = f->e[k];
        if (e->dir) r[0] = 0x07;
        for (c = 0; c < nw && e->lng[c]; c++) r[2 + c] = e->lng[c];
        if (e->lng[c]) r[nw - 1] = r[nw] = r[nw + 1] = '.';
        if (!e->dir && sized) num(r + f->cols - 8, e->size, 8);
        o[O_ROW0 + i].ob_flags |= OF_TOUCHEXIT;
        if (k == f->cur) o[O_ROW0 + i].ob_state = OS_SELECTED;
    }
    for (i = 0; i < f->n; i++) files += !f->e[i]->dir;
    kstrncpy0(f->info, f->mask, 24);
    kstrcat(f->info, "  ");
    kitoa(files, b); kstrcat(f->info, b);
    kstrcat(f->info, files == 1 ? " file" : " files");
    if (f->full) kstrcat(f->info, " (not all)");
    {
        WORD th = o[O_TRACK].ob_height, kh = th - 4, ky = 0;
        if (f->n > f->nrows) {
            kh = kmax(12, (WORD)((long)(th - 4) * f->nrows / f->n));
            ky = (WORD)((long)(th - 4 - kh) * f->top / (f->n - f->nrows));
        }
        o[O_KNOB].ob_height = kh;
        o[O_KNOB].ob_y = o[O_TRACK].ob_y + 2 + ky;
    }
}

static void labels(FS *f)
{
    kstrcpy(f->tdrive, "Drive C:");
    f->tdrive[6] = f->dir.val[1] == ':' ? (char)ktoupper(f->dir.val[0]) : (char)('A' + Dgetdrv());
    kstrcpy(f->tpaths, "Folders");
    kstrncpy0(f->tmask, f->mask, 12);
    kstrcpy(f->tsort, f->sort == 4 ? "unsorted" : "by ");
    if (f->sort != 4) kstrcat(f->tsort, sort_name[f->sort]);
}

static void mk(OBJECT *o, WORD type, WORD flags, WORD state, LONG spec, WORD x, WORD y, WORD w, WORD h)
{
    o->ob_type = type; o->ob_flags = flags; o->ob_state = state; o->ob_spec = spec;
    o->ob_x = x; o->ob_y = y; o->ob_width = w; o->ob_height = h;
    o->ob_head = o->ob_tail = NIL;
}

static LONG ted(TEDINFO *t, char *s, WORD just, WORD color, WORD thick)
{
    t->te_ptext = s; t->te_ptmplt = ""; t->te_pvalid = "";
    t->te_font = 3; t->te_just = just; t->te_color = color; t->te_thickness = thick;
    return (LONG)t;
}

static void mk_field(FS *f, FIELD *e, WORD box, WORD x, WORD y, WORD cols, WORD cw, WORD ch)
{
    e->vis = cols; e->obj = box + 1;
    kmemset(e->tmpl, '_', cols); e->tmpl[cols] = 0;
    (void)ted(&e->ted, e->view, 0, 0x1100, 0);
    e->ted.te_ptmplt = e->tmpl; e->ted.te_pvalid = "X"; e->ted.te_txtlen = cols + 1; e->ted.te_tmplen = cols + 1;
    mk(&f->ob[box], G_BOX, OF_TOUCHEXIT, 0, 0x00FF1170L, x, y - 2, cols * cw + 6, ch + 4);
    mk(&f->ob[box + 1], G_FTEXT, OF_TOUCHEXIT, 0, (LONG)&e->ted, x + 3, y, cols * cw, ch);
}

static void build(FS *f, WORD ws, const char *title)
{
    OBJECT *o = f->ob;
    WSP *s = &G.ws[ws];
    SURFACE *sf = &g_surf[ws];
    WORD cw = s->cellw, ch = s->cellh, bh = ch + 4, i;
    WORD wc = kmin(62, sf->dw / cw - 3), side = 13, W = wc * cw;
    WORD ly = 5 * ch + ch / 2, sw = 2 * cw + 4, lw, rowy, lh, sx, px, by, H, step;

    f->nrows = kmax(4, kmin(MAXROWS, (sf->dh - s->mbh) / ch - 12));
    f->cols = wc - side - 6;
    lw = f->cols * cw + 6; rowy = ly + bh - 1; lh = f->nrows * ch + 4;
    sx = cw + lw - 1; px = W - (side + 1) * cw; by = rowy + lh + ch * 3 / 4; H = by + bh + ch * 3 / 4;
    kstrncpy0(f->title, title && title[0] ? title : "File selector", kmin((WORD)sizeof f->title, wc - 2));

    mk(&o[O_ROOT], G_BOX, OF_FL3DBAK, OS_OUTLINED, 0x00021100L, 0, 0, W, H);
    i = (WORD)kstrlen(f->title) * cw;
    mk(&o[O_TITLE], G_STRING, 0, 0, (LONG)f->title, (W - i) / 2, ch / 2, i, ch);
    mk(&o[O_DIRL], G_STRING, 0, 0, (LONG)"Directory:", cw, 2 * ch, 10 * cw, ch);
    mk_field(f, &f->dir, O_DIRB, 12 * cw, 2 * ch, wc - 14, cw, ch);
    mk(&o[O_SELL], G_STRING, 0, 0, (LONG)"Selection:", cw, 3 * ch + ch * 5 / 8, 10 * cw, ch);
    mk_field(f, &f->sel, O_SELB, 12 * cw, 3 * ch + ch * 5 / 8, wc - 14, cw, ch);

    mk(&o[O_CLOSER], G_BOXCHAR, OF_TOUCHEXIT | OF_FL3DACT, 0, 0x05011100L, cw + 2, ly + 2, 2 * cw, bh - 5);
    mk(&o[O_INFO], G_BOXTEXT, OF_FL3DBAK, 0, ted(&f->tinfo, f->info, 2, 0x1100, 1), 3 * cw + 4, ly, lw - 2 * cw - 4, bh);
    mk(&o[O_LIST], G_BOX, 0, 0, 0x00011170L, cw, rowy, lw, lh);
    for (i = 0; i < MAXROWS; i++)
        mk(&o[O_ROW0 + i], G_STRING, i < f->nrows ? 0 : OF_HIDETREE, 0, (LONG)f->rows[i],
           cw + 3, rowy + 2 + (i < f->nrows ? i : 0) * ch, f->cols * cw, ch);
    mk(&o[O_UP], G_BOXCHAR, OF_TOUCHEXIT | OF_FL3DACT, 0, 0x01011100L, sx + 2, ly + 2, sw - 4, bh - 4);
    mk(&o[O_TRACK], G_BOX, OF_TOUCHEXIT, 0, 0x00011111L, sx, ly + bh, sw, rowy + lh - bh - (ly + bh));
    mk(&o[O_KNOB], G_BOX, OF_TOUCHEXIT | OF_FL3DACT, 0, 0x00011100L, sx + 2, ly + bh, sw - 4, 12);
    mk(&o[O_DOWN], G_BOXCHAR, OF_TOUCHEXIT | OF_FL3DACT, 0, 0x02011100L, sx + 2, rowy + lh - bh + 2, sw - 4, bh - 4);

    step = kmin(ch * 2, (lh + bh) / 5);
    {
        char *t[4]; t[0] = f->tdrive; t[1] = f->tpaths; t[2] = f->tmask; t[3] = f->tsort;
        for (i = 0; i < 4; i++)
            mk(&o[O_DRIVE + i], G_BOXTEXT, OF_TOUCHEXIT, OS_SHADOWED, ted(&f->tpop[i], t[i], 2, 0x1170, -1),
               px, ly + 1 + i * step, side * cw - 2, ch + 3);
    }
    mk(&o[O_NEW], G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, 0, (LONG)"New folder", px + 1, ly + 1 + 4 * step, side * cw - 4, ch + 2);
    mk(&o[O_OK], G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_DEFAULT | OF_FL3DACT, 0, (LONG)"OK", W / 2 - 12 * cw, by, 10 * cw, bh);
    mk(&o[O_CANCEL], G_BUTTON, OF_SELECTABLE | OF_EXIT | OF_FL3DACT, 0, (LONG)"Cancel", W / 2 + 2 * cw, by, 10 * cw, bh);

    o[O_ROOT].ob_next = NIL; o[O_ROOT].ob_head = 1; o[O_ROOT].ob_tail = O_N - 1;
    for (i = 1; i < O_N; i++) o[i].ob_next = i + 1 < O_N ? i + 1 : O_ROOT;
    o[O_N - 1].ob_flags |= OF_LASTOB;
}

static void redraw(FS *f, WORD from, WORD to, WORD vh)
{
    GRECT r, b;
    WORD x2, y2;
    ob_offset(f->ob, from, &r.g_x, &r.g_y);
    ob_offset(f->ob, to, &b.g_x, &b.g_y);
    x2 = b.g_x + f->ob[to].ob_width + 3; y2 = b.g_y + f->ob[to].ob_height + 3;
    r.g_x -= 3; r.g_y -= 3; r.g_w = x2 - r.g_x; r.g_h = y2 - r.g_y;
    ob_draw(f->ob, O_ROOT, MAX_DEPTH, &r, vh);
}

static void cursor(FS *f, FIELD *e, WORD vh)            /* on, or off again */
{
    WORD idx = e->pos - e->off;
    ob_edit(f->ob, e->obj, 0, &idx, 3, vh);
}

/* ------------------------------------------------------------- pop-ups */
/* the first n of ptxt under the button `at'; which one, or -1 */
static WORD popup(FS *f, WORD n, WORD now, WORD at, WORD cw, WORD ch)
{
    WORD i, w = 0, in[8], out[8];
    void *ain[4], *aout[2];
    POPUP me, res;
    for (i = 0; i < n; i++) w = kmax(w, (WORD)kstrlen(f->ptxt[i]));
    w = kmax((w + 1) * cw, f->ob[at].ob_width);
    mk(&f->pop[0], G_BOX, 0, OS_SHADOWED, 0x00FF1100L, 0, 0, w, n * ch);
    f->pop[0].ob_next = NIL; f->pop[0].ob_head = 1; f->pop[0].ob_tail = n;
    for (i = 0; i < n; i++) {
        mk(&f->pop[i + 1], G_STRING, OF_SELECTABLE, i == now ? OS_CHECKED : 0, (LONG)f->ptxt[i], 0, i * ch, w, ch);
        f->pop[i + 1].ob_next = i + 1 < n ? i + 2 : 0;
    }
    f->pop[n].ob_flags |= OF_LASTOB;
    kmemset(&me, 0, sizeof me); kmemset(&res, 0, sizeof res);
    me.mn_tree = f->pop; me.mn_item = now >= 0 ? now + 1 : 0;
    ob_offset(f->ob, at, &in[0], &in[1]);
    ain[0] = &me; ain[1] = &res;
    if (!menu_dispatch(36, in, out, ain, aout)) {
        WORD o[7];
        (void)aes_evnt(cur_app(), MU_KEYBD | MU_TIMER, 0, 0, 0, 60, NULL, o);     /* the key that closed it is not for us */
        return -1;
    }
    return res.mn_item > 0 && res.mn_item <= n ? res.mn_item - 1 : -1;
}

static int pop_add(FS *f, WORD *n, const char *s)
{
    WORD i;
    if (*n >= NPOP) return -1;
    for (i = 0; i < *n; i++) if (!kstricmp(f->ptxt[i] + 2, s)) return i;
    kstrcpy(f->ptxt[*n], "  ");
    kstrncpy0(f->ptxt[*n] + 2, s, MAXCOL - 2);
    return (*n)++;
}

/* ------------------------------------------------------------- moving about */
static int go_to(FS *f, const char *dir)                /* ends in a backslash; the pattern stays */
{
    if (kstrlen(dir) + kstrlen(f->mask) + 1 > (f->lng ? PATHMAX : 128)) { ste_sound(STE_SND_CLICK); return 0; }
    kstrcpy(f->dir.val, dir);
    kstrcat(f->dir.val, f->mask);
    list_read(f);
    return 1;
}

static void dir_part(const FS *f, char *to)
{
    char *bs;
    kstrcpy(to, f->last);
    bs = kstrrchr(to, '\\');
    if (bs) bs[1] = 0;
}

static void go_up(FS *f)
{
    char d[PATHMAX], was[PATHMAX], *bs;
    dir_part(f, d);
    bs = kstrrchr(d, '\\');
    if (!bs || bs == d || bs[-1] == ':') return;
    *bs = 0;
    bs = kstrrchr(d, '\\');
    if (!bs) return;
    kstrcpy(was, bs + 1);
    bs[1] = 0;
    go_to(f, d);
    f->cur = list_find(f, was);                         /* where one came from */
    if (f->cur >= f->nrows) f->top = f->cur - f->nrows / 2;
}

static void go_in(FS *f, const ENTRY *e)
{
    char d[2 * PATHMAX];
    dir_part(f, d);
    kstrcat(d, f->lng ? e->lng : e->shrt);
    kstrcat(d, "\\");
    if (kstrlen(d) < PATHMAX) go_to(f, d); else ste_sound(STE_SND_CLICK);
}

static void remember(const char *dir)
{
    WORD i;
    if (kstrlen(dir) > 127) return;
    mtx_lock(&G.glock, -1);
    for (i = 0; i < NRECENT - 1 && kstricmp(recent[i], dir); i++) ;
    for (; i > 0; i--) kstrcpy(recent[i], recent[i - 1]);
    kstrcpy(recent[0], dir);
    mtx_unlock(&G.glock);
}

static void show_cur(FS *f)
{
    if (f->cur < 0) return;
    if (f->cur < f->top) f->top = f->cur;
    if (f->cur >= f->top + f->nrows) f->top = f->cur - f->nrows + 1;
}

static void choose(FS *f, WORD k)
{
    f->cur = k;
    if (k >= 0 && !f->e[k]->dir) field_set(&f->sel, f->e[k]->lng);
    show_cur(f);
}

static void new_folder(FS *f)
{
    char d[2 * PATHMAX];
    long r, dom;
    WORD k;
    if (!f->sel.val[0] || kstrchr(f->sel.val, '\\') || kstrchr(f->sel.val, '*') || kstrchr(f->sel.val, '?')) {
        do_alert(1, "[1][Type the new folder's name|into the line \"Selection\"|first.][  OK  ]");
        return;
    }
    dir_part(f, d);
    if (kstrlen(d) + kstrlen(f->sel.val) >= PATHMAX) return;
    kstrcat(d, f->sel.val);
    dom = Pdomain(1);                                   /* a long name, whoever asks */
    r = Dcreate(d);
    Pdomain((short)dom);
    if (r < 0) {
        do_alert(1, "[1][This folder can't be made:|the name exists already or|isn't allowed, or the disk|is full or protected.][  OK  ]");
        return;
    }
    kstrcpy(d, f->sel.val);
    list_read(f);
    k = list_find(f, d);
    if (k >= 0) { field_set(&f->sel, ""); go_in(f, f->e[k]); }
}

/* OK, or Return: 1 if the answer stands */
static int accept(FS *f)
{
    char *s = f->sel.val, *bs, d[2 * PATHMAX];
    WORD k;
    if (kstrcmp(f->dir.val, f->last)) { list_read(f); return 0; }
    if (!s[0]) {
        if (f->cur >= 0 && f->e[f->cur]->dir) { go_in(f, f->e[f->cur]); return 0; }
        return 1;
    }
    if ((bs = kstrrchr(s, '\\')) != NULL || s[1] == ':') {      /* a path typed into the lower line */
        if (s[1] != ':' && s[0] != '\\') { dir_part(f, d); kstrcat(d, s); }
        else kstrcpy(d, s);
        if (!bs) kstrcat(d, "\\");
        bs = kstrrchr(d, '\\');
        field_set(&f->sel, s[1] == ':' && !s[2] ? "" : bs + 1);
        bs[1] = 0;
        if (kstrlen(d) < PATHMAX) go_to(f, d);
        return 0;
    }
    if (kstrchr(s, '*') || kstrchr(s, '?')) {
        kstrncpy0(f->mask, s, sizeof f->mask);
        dir_part(f, d);
        field_set(&f->sel, "");
        go_to(f, d);
        return 0;
    }
    k = list_find(f, s);
    if (k >= 0 && f->e[k]->dir) { field_set(&f->sel, ""); go_in(f, f->e[k]); return 0; }
    if (f->lng) return 1;
    if (k >= 0) { kstrcpy(s, f->e[k]->shrt); return 1; }
    if (is_83(s, kstrlen(s))) {
        for (; *s; s++) *s = (char)ktoupper(*s);
        return 1;
    }
    cut_83(s);                                          /* this program can't have it longer: show what it will be */
    field_set(&f->sel, s);
    return 0;
}

static int edit_key(FIELD *e, WORD kc, WORD max)        /* 1 if it was for the line */
{
    WORD scan = (kc >> 8) & 0xFF, ch = kc & 0xFF, len = (WORD)kstrlen(e->val);
    char *s = e->val;
    if (scan == 0x0E) { if (e->pos) { kmemmove(s + e->pos - 1, s + e->pos, len - e->pos + 1); e->pos--; } }
    else if (scan == 0x53) { if (e->pos < len) kmemmove(s + e->pos, s + e->pos + 1, len - e->pos); }
    else if (scan == 0x4B) { if (e->pos) e->pos--; }
    else if (scan == 0x4D) { if (e->pos < len) e->pos++; }
    else if (scan == 0x47) e->pos = 0;
    else if (scan == 0x4F) e->pos = len;
    else if (scan == 0x01) { s[0] = 0; e->pos = 0; }
    else if (ch >= ' ' && ch != 127) {
        if (len >= max || kstrchr("\"<>|/", ch)) { ste_sound(STE_SND_CLICK); return 1; }
        kmemmove(s + e->pos + 1, s + e->pos, len - e->pos + 1);
        s[e->pos++] = (char)ch;
    } else return 0;
    field_view(e);
    return 1;
}

/* ------------------------------------------------------------- the dialog */
WORD pc_fsel(char *path, char *file, WORD *button, const char *title)
{
    APP *a = cur_app();
    WORD ws = app_ws(a), vh = ctx_vh(ws), x, y, i, n, k, done = 0;
    WSP *s = &G.ws[ws];
    SURFACE *sf = &g_surf[ws];
    WORD cw = s->cellw, ch = s->cellh;
    FS *f = kcalloc(sizeof(FS));
    FIELD *ed;
    WIN *dw = NULL;
    int windowed;
    GRECT area;
    MFDB save;

    *button = 0;
    if (!f) return 0;
    save.fd_addr = NULL;
    f->lng = Pdomain(-1) == 1;
    f->sort = last_sort;
    build(f, ws, title);
    kstrncpy0(f->dir.val, path && path[0] ? path : "\\*.*", PATHMAX);
    list_read(f);
    kstrcpy(f->appmask, f->mask);
    k = file && file[0] ? list_find(f, file) : -1;
    field_set(&f->sel, k >= 0 ? f->e[k]->lng : file ? file : "");
    choose(f, k);
    rows(f); labels(f); field_set(&f->dir, f->dir.val);
    ed = &f->sel;

    x = sf->vx + (sf->dw - f->ob[O_ROOT].ob_width) / 2;
    y = kmax(s->desk.g_y + 4, sf->vy + (sf->dh - f->ob[O_ROOT].ob_height) / 2);
    f->ob[O_ROOT].ob_x = x; f->ob[O_ROOT].ob_y = y;
    dlg_extent(f->ob, &area);
    windowed = a && !a->is_server && (dw = dlg_begin(a, f->ob, NULL)) != NULL;
    if (!windowed) { mtx_lock(&s->scr, -1); ws_save_area(ws, vh, &area, &save); }
    else if (win_top(ws) != dw->handle) win_set_top(dw);
    ob_draw(f->ob, O_ROOT, MAX_DEPTH, windowed ? NULL : &area, vh);
    cursor(f, ed, vh);

    while (!done) {
        WORD o[7], ev, obj = NIL, dbl = 0, key = 0, all = 0, list = 0;
        ev = aes_evnt(a, MU_KEYBD | MU_BUTTON, 2, 1, 1, 0, NULL, o);
        cursor(f, ed, vh);                              /* off while things change */
        if (ev & MU_KEYBD) {
            WORD scan = (o[5] >> 8) & 0xFF, step = 0;
            key = 1;
            if (scan == 0x1C || scan == 0x72) obj = O_OK;
            else if (scan == 0x61 || (scan == 0x01 && !ed->val[0])) obj = O_CANCEL;     /* Undo; Esc in an empty line */
            else if (scan == 0x0F) ed = ed == &f->sel ? &f->dir : &f->sel;
            else if (scan == 0x59 || scan == 0x5A) { f->top += scan == 0x59 ? -3 : 3; list = 1; }       /* the wheel */
            else if (scan == 0x48) step = -1;
            else if (scan == 0x50) step = 1;
            else if (scan == 0x49) step = -(f->nrows - 1);
            else if (scan == 0x51) step = f->nrows - 1;
            else if (edit_key(ed, o[5], ed == &f->dir && !f->lng ? 126 : PATHMAX - 2)) {
                if (ed == &f->sel) {                    /* the list follows what is typed */
                    WORD l = (WORD)kstrlen(ed->val), was = f->cur, top = f->top;
                    f->cur = -1;
                    for (i = 0; l && i < f->n; i++) if (!kstrnicmp(f->e[i]->lng, ed->val, l)) { f->cur = i; break; }
                    show_cur(f);
                    if (f->cur >= 0 && kstricmp(f->e[f->cur]->lng, ed->val)) f->cur = -1;       /* not that one yet */
                    list = f->cur != was || f->top != top;
                }
                redraw(f, ed->obj - 1, ed->obj - 1, vh);
            }
            if (step && f->n) {
                choose(f, f->cur < 0 ? (step > 0 ? f->top : f->n - 1) : kmax(0, kmin(f->n - 1, f->cur + step)));
                if (f->e[f->cur]->dir) field_set(&f->sel, "");
                ed = &f->sel; list = 1;
                redraw(f, O_SELB, O_SELB, vh);
            }
        } else if (ev & MU_BUTTON) {
            obj = ob_find(f->ob, ROOT, MAX_DEPTH, o[1], o[2]);
            dbl = o[6] > 1;
            if (obj == NIL) ste_sound(STE_SND_CLICK);
        }
        if (obj == O_OK || obj == O_CANCEL || obj == O_NEW) {
            if (!key && !form_press(ws, vh, f->ob, obj)) obj = NIL;
            else ob_change(f->ob, obj, NULL, f->ob[obj].ob_state & ~OS_SELECTED, 1, vh);
        }
        if (obj == O_OK) { if (accept(f)) { *button = 1; done = 1; } else { all = 1; ed = &f->sel; } }
        else if (obj == O_CANCEL) done = 1;
        else if (obj == O_NEW) { new_folder(f); all = 1; ed = &f->sel; }
        else if (obj == O_DIRB || obj == O_DIR || obj == O_SELB || obj == O_SEL) {
            WORD fx, fy;
            ed = obj <= O_DIR ? &f->dir : &f->sel;
            ob_offset(f->ob, ed->obj, &fx, &fy);
            ed->pos = kmax(0, ed->off + (o[1] - fx + cw / 2) / cw);
            field_view(ed);
        } else if (obj == O_CLOSER) { go_up(f); all = 1; }
        else if (obj >= O_ROW0 && obj < O_ROW0 + f->nrows) {
            k = f->top + obj - O_ROW0;
            if (k < f->n && f->e[k]->dir) { go_in(f, f->e[k]); all = 1; }
            else if (k < f->n) {
                choose(f, k);
                ed = &f->sel; list = 1;
                redraw(f, O_SELB, O_SELB, vh);
                if (dbl && accept(f)) { *button = 1; done = 1; }
            }
        } else if (obj == O_UP || obj == O_DOWN) {
            WORD mx, my, mb, ks, first = 1;
            do {                                        /* again while held */
                WORD old = f->top;
                f->top += obj == O_UP ? -1 : 1;
                rows(f);
                if (f->top != old) redraw(f, O_CLOSER, O_DOWN, vh);
                aes_sleep(first ? 250 : 40);
                first = 0;
                get_mouse(ws, &mx, &my, &mb, &ks);
            } while (mb & 1);
        } else if (obj == O_TRACK) {
            WORD kx, ky;
            ob_offset(f->ob, O_KNOB, &kx, &ky);
            f->top += o[2] < ky ? -(f->nrows - 1) : f->nrows - 1;
            list = 1;
        } else if (obj == O_KNOB && f->n > f->nrows) {
            OBJECT *t = f->ob;
            WORD tx, ty, kx, ky, range = t[O_TRACK].ob_height - 4 - t[O_KNOB].ob_height, my, mx, mb, ks, was = -1;
            ob_offset(t, O_TRACK, &tx, &ty);
            ob_offset(t, O_KNOB, &kx, &ky);
            for (;;) {                                  /* the list goes along */
                get_mouse(ws, &mx, &my, &mb, &ks);
                if (!(mb & 1)) break;
                if (range > 0 && my != was) {
                    WORD old = f->top;
                    f->top = (WORD)((long)kmax(0, kmin(range, ky + my - o[2] - ty - 2)) * (f->n - f->nrows) / range);
                    rows(f);
                    if (f->top != old) redraw(f, O_CLOSER, O_DOWN, vh);
                    was = my;
                }
                aes_sleep(20);
            }
        } else if (obj == O_DRIVE) {
            long drives = Drvmap();
            WORD now = -1;
            for (i = n = 0; i < 26; i++)
                if (drives & (1L << i)) {
                    kstrcpy(f->ptxt[n], "  Drive A:"); f->ptxt[n][8] = (char)('A' + i);
                    if (f->ptxt[n][8] == f->tdrive[6]) now = n;
                    n++;
                }
            if ((k = popup(f, n, now, obj, cw, ch)) >= 0 && k != now) {
                char d[4];
                d[0] = f->ptxt[k][8]; d[1] = ':'; d[2] = '\\'; d[3] = 0;
                go_to(f, d); all = 1;
            }
        } else if (obj == O_PATHS) {                    /* the way up from here, and where one has been */
            char d[PATHMAX], *p, c;
            n = 0;
            dir_part(f, d);
            for (p = kstrchr(d, '\\'); p; p = kstrchr(p + 1, '\\')) { c = p[1]; p[1] = 0; if (kstrlen(d) < MAXCOL - 3) pop_add(f, &n, d); p[1] = c; }
            for (i = 0; i < NRECENT; i++)
                if (recent[i][0] && kstrlen(recent[i]) < MAXCOL - 3 && (f->lng || short_path(recent[i]))) pop_add(f, &n, recent[i]);
            if (n && (k = popup(f, n, -1, obj, cw, ch)) >= 0) { kstrcpy(d, f->ptxt[k] + 2); go_to(f, d); all = 1; }
        } else if (obj == O_MASK) {                     /* the program's, all, and what there is */
            char d[PATHMAX], m[64];
            n = 0;
            pop_add(f, &n, "*.*");
            pop_add(f, &n, f->appmask);
            for (i = 0; i < f->n && n < 14; i++) {
                const char *x2 = ext_of(f->e[i]->lng);
                if (f->e[i]->dir || !x2[0] || kstrlen(x2) > 8) continue;
                kstrcpy(m, "*."); kstrcat(m, x2);
                pop_add(f, &n, m);
            }
            k = pop_add(f, &n, f->mask);
            if ((k = popup(f, n, k, obj, cw, ch)) >= 0) {
                dir_part(f, d);
                kstrcpy(f->mask, f->ptxt[k] + 2);
                go_to(f, d); all = 1;
            }
        } else if (obj == O_SORT) {
            for (i = 0; i < 5; i++) { kstrcpy(f->ptxt[i], i == 4 ? "  unsorted" : "  by "); if (i < 4) kstrcat(f->ptxt[i], sort_name[i]); }
            if ((k = popup(f, 5, f->sort, obj, cw, ch)) >= 0 && k != f->sort) {
                WORD was4 = f->sort == 4;
                f->sort = last_sort = k;
                if (k == 4 || was4) list_read(f); else { list_sort(f); f->top = 0; f->cur = -1; }
                all = 1;
            }
        }
        if (all && !done) {
            rows(f); labels(f); field_set(&f->dir, f->dir.val);
            redraw(f, O_DIRB, O_DIRB, vh); redraw(f, O_SELB, O_SELB, vh);
            redraw(f, O_CLOSER, O_DOWN, vh); redraw(f, O_DRIVE, O_SORT, vh);
        } else if (list && !done) { rows(f); redraw(f, O_CLOSER, O_DOWN, vh); }
        if (!done) cursor(f, ed, vh);
    }
    if (windowed) dlg_end(a);
    else {
        if (save.fd_addr) ws_restore_area(vh, &area, &save);
        else expose_area(ws, &area);
        mtx_unlock(&s->scr);
    }
    if (*button) { char d[PATHMAX]; dir_part(f, d); remember(d); }
    if (path) kstrcpy(path, f->last);
    if (file && *button) kstrcpy(file, f->sel.val);
    list_free(f);
    kfree(f);
    return 1;
}
