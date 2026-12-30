/* GEMDOS's calls: the dispatcher, handles, the console and the clock. */
#include "fs.h"

jmp_buf errbuf;
const signed char biosdev[NUMSTD] = { 2, 2, 1, 0, 2, 2 };

/* ---- handles ------------------------------------------------------------------------------- */

OFD *syshnd(int h)
{
	if (h < 0)                              /* -1 to -3: con, aux, prn */
		return h >= -3 ? ofdtty(3 + h) : 0;
	return h < (int)run->p_uftsize ? run->p_uft[h] : 0;
}

int uftprobe(void)
{
	for (int h = NUMSTD; h < (int)run->p_uftsize; h++)
		if (!run->p_uft[h])
			return h;
	return (int)ENHNDL;
}

static long give(long r, OFD *o)        /* a handle for what has been opened */
{
	if (r < 0)
		return r;
	int h = uftprobe();
	if (h < 0) {
		f_drop(o);
		return ENHNDL;
	}
	run->p_uft[h] = o;
	return h;
}

static long close(int h)
{
	OFD *o = syshnd(h);
	if (h < 0)
		return 0;
	if (!o)
		return EIHNDL;
	run->p_uft[h] = h < NUMSTD ? ofdtty(biosdev[h]) : 0;
	return ofdisatty(o) ? 0 : f_drop(o);
}

static long dup(int h)
{
	OFD *o = syshnd(h);
	if (!o)
		return EIHNDL;
	int n = uftprobe();
	if (n < 0)
		return ENHNDL;
	if (!ofdisatty(o))
		o->refs++;
	run->p_uft[n] = o;
	return n;
}

static long force(int std, int h)
{
	OFD *o = syshnd(h), *was;
	if (std < 0 || std >= NUMSTD || !o)
		return EIHNDL;
	was = run->p_uft[std];
	if (!ofdisatty(o))
		o->refs++;
	run->p_uft[std] = o;
	return was && !ofdisatty(was) ? f_drop(was) : 0;
}

/* CON:, AUX: and PRN: are files too. */
static long device(const char *p)
{
	static const char names[3][5] = { "CON:", "AUX:", "PRN:" };
	for (int i = 0; i < 3; i++) {
		int k = 0;
		while (k < 5 && (p[k] >= 'a' && p[k] <= 'z' ? p[k] - 32 : p[k]) == names[i][k])
			k++;
		if (k == 5)
			return 0xFFFF - i;
	}
	return 0;
}

/* ---- the console ------------------------------------------------------------------------------ */

/* What was typed while a program wrote, for the next one who reads. Control-S halts what is written until
 * control-Q, control-C ends the program. */
#define NAHEAD 64
static long ahead[NAHEAD];
static uint first, count;
static int column;                      /* the console's, for tabs */

long constat(int dev) { return dev == 2 && count ? -1 : bconstat(dev); }

static long getkey(int dev)
{
	if (dev != 2 || !count)
		return bconin(dev);
	long c = ahead[first];
	first = (first + 1) % NAHEAD;
	count--;
	return c;
}

static void look(void)
{
	int halt = 0;
	while (halt || bconstat(2)) {
		long c = bconin(2);
		switch (c & 255) {
		case 3:
			count = 0;
			x86_pterm((uint)-32);
		case 19: halt = 1; break;
		case 17: halt = 0; break;
		default:
			if (count < NAHEAD)
				ahead[(first + count++) % NAHEAD] = c;
			else
				bconout(2, 7);
		}
	}
}

static void putch(int dev, int c)
{
	if (dev != 2) {
		bconout(dev, c);
		return;
	}
	if (c == 9) {
		do
			putch(dev, ' ');
		while (column & 7);
		return;
	}
	bconout(2, c);
	if (c == 13)
		column = 0;
	else if (c == 8)
		column -= column > 0;
	else if (c >= ' ')
		column++;
}

static long outs(OFD *o, const char *s, ulong n)
{
	if (!o)
		return EIHNDL;
	if (!ofdisatty(o))
		return f_readwrite(o, 1, n, (void *)s);
	int dev = (int)ofddevno(o);
	for (ulong i = 0; i < n; i++) {
		if (dev == 2 && (!i || s[i] == 10))
			look();
		if (dev == 0) {                 /* the printer may say no */
			if (!bconout(0, (uchar)s[i]))
				return (long)i;
		} else
			putch(dev, (uchar)s[i]);
	}
	return (long)n;
}

static long outc(int h, int c)
{
	char b = (char)c;
	return outs(syshnd(h), &b, 1);
}

static long inc(int h)                  /* a character, with its scan code from the keyboard */
{
	OFD *o = syshnd(h);
	uchar b;
	if (!o)
		return EIHNDL;
	if (ofdisatty(o))
		return getkey((int)ofddevno(o));
	return f_readwrite(o, 0, 1, &b) == 1 ? b : 0xFF1AL;     /* the end, as MiNT says it */
}

static long ready(int h)
{
	OFD *o = syshnd(h);
	if (!o)
		return 0;
	return ofdisatty(o) ? constat((int)ofddevno(o)) : o->o_bytnum < o->o_dfd->dfd_fileln ? -1 : 0;
}

static long cooked(void)
{
	long c = inc(0);
	if ((c & 255) == 3 && ofdisatty(run->p_uft[0]))
		x86_pterm((uint)-32);
	return c;
}

static int width(const char *b, int n, int from)        /* the column after n characters */
{
	for (int i = 0; i < n; i++)
		from = b[i] == 9 ? (from | 7) + 1 : from + ((uchar)b[i] < ' ' ? 2 : 1);
	return from;
}

static void echo(int c)
{
	if (c != 9 && c < ' ') {
		putch(2, '^');
		c += 64;
	}
	putch(2, c);
}

/* A line from the keyboard, with its few editing keys. */
static int line(int dev, char *b, int max)
{
	int n = 0, from = column;
	while (n < max) {
		int c = (int)(getkey(dev) & 255);
		switch (c) {
		case 13: case 10:
			putch(2, 13);
			return n;
		case 3:
			x86_pterm((uint)-32);
		case 8: case 127: case 24: case 21:     /* one back; X and U: all of it */
			if (!n)
				break;
			n = c == 8 || c == 127 ? n - 1 : 0;
			for (int to = width(b, n, from); column > to;) {
				putch(2, 8);
				putch(2, ' ');
				putch(2, 8);
			}
			break;
		case 18:                                /* R: once more */
			putch(2, '#');
			putch(2, 13);
			putch(2, 10);
			while (column < from)
				putch(2, ' ');
			for (int i = 0; i < n; i++)
				echo((uchar)b[i]);
			break;
		case 0:
			break;
		default:
			b[n++] = (char)c;
			echo(c);
		}
	}
	return n;
}

static long readline(char *b)           /* Cconrs: b[0] is the room, b[1] will be the length */
{
	OFD *o = syshnd(0);
	int max = (uchar)b[0], n = 0;
	if (!o)
		return EIHNDL;
	if (ofdisatty(o))
		n = line((int)ofddevno(o), b + 2, max);
	else {
		char c;
		while (n < max && f_readwrite(o, 0, 1, &c) == 1 && c != 10)
			if (c != 13)
				b[2 + n++] = c;
	}
	b[1] = (char)n;
	return 0;
}

static long readtty(int dev, char *b, long n)
{
	if (n <= 0 || !dev)
		return 0;
	if (dev == 2 && n > 1)
		return line(dev, b, n > 32767 ? 32767 : (int)n);
	for (long i = 0; i < n; i++) {
		b[i] = (char)getkey(dev);
		if (dev == 2)
			putch(2, (uchar)b[i]);
	}
	return n;
}

/* ---- the clock ------------------------------------------------------------------------------------ */

uint gd_time, gd_date;

static int days(int y, int m)
{
	static const uchar d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	return m == 2 && !(y % 4) && y != 2100 - 1980 ? 29 : d[m - 1];
}

void tikfrk(int ms)                     /* etv_timer: so many milliseconds are over */
{
	static int past;
	past += ms;
	while (past >= 2000) {
		past -= 2000;
		if ((++gd_time & 31) < 30)
			continue;
		gd_time = (uint)((gd_time & ~31) + 32);
		if ((gd_time >> 5 & 63) < 60)
			continue;
		gd_time = (uint)((gd_time & ~0x7FF) + 0x800);
		if (gd_time >> 11 < 24)
			continue;
		gd_time = 0;
		int d = (gd_date & 31) + 1, m = gd_date >> 5 & 15, y = gd_date >> 9;
		if (m < 1 || m > 12 || d > days(y, m)) {
			d = 1;
			if (++m > 12) {
				m = 1;
				y++;
			}
		}
		gd_date = (uint)(y << 9 | m << 5 | d);
	}
}

static long setdate(uint v)
{
	int d = v & 31, m = v >> 5 & 15, y = v >> 9;
	if (m < 1 || m > 12 || !d || d > days(y, m) || y > 119)
		return ERROR;
	gd_date = v;
	upd_tod();
	return 0;
}

static long settime(uint v)
{
	if ((v & 31) >= 30 || (v >> 5 & 63) >= 60 || v >> 11 >= 24)
		return ERROR;
	gd_time = v;
	upd_tod();
	return 0;
}

/* ---- the calls --------------------------------------------------------------------------------------- */

static long call(const volatile long *a)
{
	OFD *o = 0;
	int w1 = (short)a[1], w2 = (short)a[2], w3 = (short)a[3];
	char *p1 = (char *)a[1], *p2 = (char *)a[2], *p3 = (char *)a[3];
	long r;
	switch ((uint)a[0]) {
	case 0x00: x86_pterm(0);
	case 0x01:                              /* Cconin */
		r = cooked();
		if (ofdisatty(run->p_uft[0]))
			outc(1, (int)(r & 255));
		return r;
	case 0x02: outc(1, w1); return 1;       /* Cconout */
	case 0x03: return inc(2);               /* Cauxin */
	case 0x04: return outc(2, w1);          /* Cauxout */
	case 0x05: return outc(3, w1) == 1 ? -1 : 0;    /* Cprnout */
	case 0x06:                              /* Crawio */
		if ((w1 & 255) == 255)
			return ready(0) ? inc(0) : 0;
		outc(1, w1);
		return 0;
	case 0x07: return inc(0);               /* Crawcin */
	case 0x08: return cooked();             /* Cnecin */
	case 0x09: {                            /* Cconws */
		ulong n = 0;
		while (p1[n])
			n++;
		return outs(syshnd(1), p1, n);
	}
	case 0x0A: return readline(p1);         /* Cconrs */
	case 0x0B: return ready(0);             /* Cconis */
	case 0x0E:                              /* Dsetdrv */
		r = bios(10L);
		if (w1 >= 0 && w1 < 32 && (r >> w1 & 1))
			run->p_curdrv = (uchar)w1;
		return r;
	case 0x10: case 0x11: case 0x13:        /* Cconos, Cprnos, Cauxos */
		o = syshnd((uint)a[0] == 0x10 ? 1 : (uint)a[0] == 0x11 ? 3 : 2);
		return !o ? 0 : ofdisatty(o) ? bcostat(ofddevno(o)) : -1;
	case 0x12: return ready(2);             /* Cauxis */
	case 0x19: return run->p_curdrv;        /* Dgetdrv */
	case 0x1A: run->p_xdta = (DTA *)p1; return 0;   /* Fsetdta */
	case 0x2A: return gd_date;
	case 0x2B: return setdate((uint)a[1]);
	case 0x2C: return gd_time;
	case 0x2D: return settime((uint)a[1]);
	case 0x2F: return (long)run->p_xdta;    /* Fgetdta */
	case 0x30: return 0x3000;               /* Sversion: 0.30, as on a Falcon */
	case 0x31:                              /* Ptermres(keep, code) */
		if (a[1] > 0)
			(void)xmshrink(run, a[1]);
		mem_keep(run);
		x86_pterm((uint)a[2]);
	case 0x36: return d_free((long *)p1, w2);
	case 0x39: return d_create(p1);
	case 0x3A: return d_delete(p1);
	case 0x3B: return d_setpath(p1);
	case 0x3C:                              /* Fcreate */
	case 0x3D:                              /* Fopen */
		if ((r = device(p1)))
			return r;
		if (uftprobe() < 0)
			return ENHNDL;
		r = (uint)a[0] == 0x3C ? f_create(p1, w2 & 255, &o) : f_open(p1, w2, &o);
		return give(r, o);
	case 0x3E: return close(w1);
	case 0x3F:                              /* Fread(h, n, buf) */
	case 0x40:                              /* Fwrite */
		if (!(o = syshnd(w1)))
			return EIHNDL;
		if (a[2] < 0)
			return ERANGE;
		if ((uint)a[0] == 0x40)
			return outs(o, p3, (ulong)a[2]);
		return ofdisatty(o) ? readtty((int)ofddevno(o), p3, a[2]) : f_readwrite(o, 0, (ulong)a[2], p3);
	case 0x41: return f_delete(p1);
	case 0x42:                              /* Fseek(where, h, how) */
		if (!(o = syshnd(w2)))
			return EIHNDL;
		return ofdisatty(o) ? 0 : f_seek(o, a[1], w3);
	case 0x43: return f_attrib(p1, w2, w3 & 255);
	case 0x44:                              /* Mxalloc: all memory is of one kind */
	case 0x48: return xmalloc(a[1]);
	case 0x45: return dup(w1);
	case 0x46: return force(w1, w2);
	case 0x47: return d_getpath(p1, w2);
	case 0x49: return xmfree(p1);
	case 0x4A: return xmshrink(p2, a[3]);
	case 0x4B: return xexec(w1, p2, p3, (char *)a[4]);
	case 0x4C: x86_pterm((uint)a[1]);
	case 0x4E: return f_first(p1, w2);
	case 0x4F: return f_next();
	case 0x56: return f_rename(p2, p3);
	case 0x104:                             /* Fcntl(h, &length, FTRUNCATE); gemdos/ufs.c does the others */
		if (!(o = syshnd(w1)))
			return EIHNDL;
		return (uint)a[3] != 0x4604 || ofdisatty(o) ? EINVFN : f_cut(o, *(ulong *)p2);
	case 0x119: {                           /* Pdomain */
		struct pdx *x = pdx_of(run);
		r = x->domain;
		if (w1 >= 0)
			x->domain = w1 != 0;
		return r;
	}
	case 0x124: return d_pathconf(p1, w2);
	case 0x128: return d_opendir(p1, w2);
	case 0x129: return d_readdir(w1, (ulong)a[2], p3, 0, 0);
	case 0x12A: return d_rewind((ulong)a[1]);
	case 0x12B: return d_closedir((ulong)a[1]);
	case 0x12C: return f_xattr(p2, (uint *)p3);
	case 0x142: return d_readdir(w1, (ulong)a[2], p3, (uint *)a[4], (long *)a[5]);
	case 0x57:                              /* Fdatime(buf, h, set) */
		if (!(o = syshnd(w2)))
			return EIHNDL;
		return ofdisatty(o) ? EIHNDL : f_datime(o, (uint *)p1, w3);      /* (so C libraries know a console) */
	}
	return EINVFN;
}

long osif(volatile int *a)
{
	for (volatile int again = 0;; again++) {
		long r = gd_setjmp(errbuf);
		if (!r)
			return call((const volatile long *)a);
		exec_undo();
		if (r != E_CHNG || again == 2)
			return r;
		fs_retry(r);                    /* another disk: once more, from the beginning */
	}
}

/* gemdos/glue.c, at every call, and before one waits: files that have been written to for a second are saved. */
int gd_ready(void);                     /* gemdos/proc.c */
void gd_late(void)
{
	if (!fs_due() || !gd_ready())
		return;
	jmp_buf keep;
	memcpy(keep, errbuf, sizeof keep);
	if (!gd_setjmp(errbuf))
		fs_late();
	memcpy(errbuf, keep, sizeof keep);
}

void f_let_go(OFD *o)
{
	jmp_buf keep;
	memcpy(keep, errbuf, sizeof keep);
	if (!gd_setjmp(errbuf))
		(void)f_drop(o);
	memcpy(errbuf, keep, sizeof keep);
}

/* ---- the start --------------------------------------------------------------------------------------------- */

static void (*oldtimer)(int);
static void tick(int ms)                /* etv_timer */
{
	tikfrk(ms);
	if (oldtimer)
		oldtimer(ms);
}

void osi(void)
{
	static PD root;
	gd_meminit();
	fs_init();
	run = &root;
	pdtab[0] = run;
	struct pdx *x = pdx_of(0);
	x->pd = run;
	for (int i = 0; i < NUMSTD; i++)
		x->uft[i] = ofdtty(biosdev[i]);
	root.p_uft = x->uft;
	root.p_uftsize = OPNFILES;
	root.p_x = x;
	root.p_curdrv = (uchar)bootdev;
	root.p_xdta = (DTA *)root.p_cmdlin;
	clksync();
	oldtimer = (void (*)(int))bios(5L, 0x100L, (long)tick);
}
