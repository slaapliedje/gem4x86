/*
 * XGEM - Copyright (C) 2026 Francis C Bullen
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * longname.h - the PC desktop's long names.
 *
 * XDesk works with short names, which every program understands, and shows the
 * long ones.  A directory is read twice at once, for each kind of name; new
 * names are given under Pdomain(1), or the file system would cut them.
 */
#define LN_MAX 260                      /* a name and its zero */
#define PL     400                      /* a path */

typedef struct {
    long  h, g;                         /* long names, short names; g < 0: neither works here */
    int   first;
    XDTA  dta;
    char  pat[PL];
    char  s[14], l[LN_MAX];
    UBYTE attr;
    long  size;
    UWORD date, time;
} LDIR;

static void ld_open(LDIR *d, const char *dir)       /* with or without a backslash at the end */
{
    long n = (long)strlen(dir);
    memset(d, 0, sizeof *d);
    strcpy(d->pat, dir);
    if (n && dir[n - 1] != '\\') strcat(d->pat, "\\");
    d->first = 1;
    d->h = Dopendir(d->pat, 0);
    d->g = d->h >= 0 ? Dopendir(d->pat, 1) : -1;
    if (d->h >= 0 && d->g < 0) Dclosedir(d->h);
    if (d->g < 0) strcat(d->pat, "*.*");
}

static int ld_next(LDIR *d)                         /* no ".", "..", hidden files or disk names */
{
    for (;;) {
        if (d->g >= 0) {
            UWORD x[32], y[32];
            char ln[LN_MAX + 4], sn[20];
            long xr;
            if (Dxreaddir(sizeof ln, d->h, ln, (void *)x, &xr)) return 0;
            do if (Dxreaddir(sizeof sn, d->g, sn, (void *)y, &xr)) return 0;
            while (x[1] != y[1] || x[2] != y[2]);
            strncpy(d->s, sn, 13); d->s[13] = 0;
            strcpy(d->l, ln + 4);
            d->attr = (UBYTE)x[20];
            d->size = (d->attr & 0x10) ? 0 : (long)(x[8] | (unsigned long)x[9] << 16);
            d->time = x[14]; d->date = x[15];
        } else {
            XDTA *old = XFgetdta();
            long r;
            XFsetdta(&d->dta);
            r = d->first ? Fsfirst(d->pat, 0x11) : Fsnext();
            XFsetdta(old);
            d->first = 0;
            if (r) return 0;
            strcpy(d->s, d->dta.name); strcpy(d->l, d->s);
            d->attr = d->dta.attrib; d->size = d->dta.length; d->date = d->dta.date; d->time = d->dta.time;
        }
        if ((d->attr & 0x0E) || !strcmp(d->s, ".") || !strcmp(d->s, "..")) continue;
        return 1;
    }
}

static void ld_close(LDIR *d)
{
    if (d->g >= 0) { Dclosedir(d->h); Dclosedir(d->g); }
}

/* The long name of `name' in the folder `dir' */
static void ln_of(const char *dir, const char *name, char *to)
{
    LDIR d;
    strcpy(to, name);
    for (ld_open(&d, dir); ld_next(&d); )
        if (!strcmp(d.s, name)) { strcpy(to, d.l); break; }
    ld_close(&d);
}

/* A folder's path (it ends in a backslash) with long names, for people to read */
static void ln_path(const char *path, char *to, long max)
{
    char was[PL], now[PL];
    WORD drv = (WORD)((path[0] & 0x5F) - 'A');
    long dom, r;
    strncpy(to, path, max - 1); to[max - 1] = 0;
    if (path[1] != ':' || drv < 0 || drv > 25 || !path[3] || drv == 'U' - 'A') return;
    if (Dgetpath(was, drv + 1) < 0) return;
    if (Dsetpath((char *)path) < 0) return;
    dom = Pdomain(1);
    r = Dgetpath(now, drv + 1);
    Pdomain((short)dom);
    if (r >= 0 && (long)strlen(now) + 4 < max) {
        to[2] = 0; strcat(to, now); strcat(to, "\\");
    }
    now[0] = path[0]; now[1] = ':'; now[2] = 0;
    strcat(now, was[0] ? was : "\\");
    Dsetpath(now);
}

static long ln_create(const char *p) { long d = Pdomain(1), r = Fcreate(p, 0); Pdomain((short)d); return r; }
static long ln_mkdir(const char *p) { long d = Pdomain(1), r = Dcreate(p); Pdomain((short)d); return r; }
static long ln_rename(const char *a, const char *b) { long d = Pdomain(1), r = Frename(0, a, b); Pdomain((short)d); return r; }

/* As much of a name as n characters hold, without what means something in an alert */
static char *ln_cut(char *to, const char *s, WORD n)
{
    WORD i, l = (WORD)strlen(s);
    for (i = 0; i < l && i < n; i++) to[i] = s[i] == '|' || s[i] == '[' || s[i] == ']' ? '_' : s[i];
    to[i] = 0;
    if (l > n && n > 3) to[n - 1] = to[n - 2] = '.';
    return to;
}
