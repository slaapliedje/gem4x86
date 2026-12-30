/* U:\ and MiNT file handles (B5c), in front of Atari's GEMDOS like proc.c.
 *
 * - U:\DEV: CONSOLE, MODEM1, PRN, NULL and the devices programs install
 *   with Dcntl(DEV_INSTALL), MiNT device drivers (the AES's AES_MT and
 *   AES_BIOS). Dcntl returns the kerinfo table they call the kernel with.
 * - U:\PIPE: FIFOs made with Fcreate (or Fopen with O_CREAT) and Fpipe:
 *   the maker is the server, the others are clients; bidirectional unless
 *   FA_UNIDIR, FA_SOFTPIPE gives EOF and SIGPIPE when the other side is
 *   gone. Salert writes into U:\PIPE\ALERT.
 * - U:\PROC: a NAME.PID entry for every process; Frename renames it,
 *   Fcntl PGETFLAGS/PSETFLAGS read and set its program flags.
 *
 * A MiNT file is a FILEPTR (MiNT's own layout: drivers are handed one).
 * Its handle is a slot of GEMDOS's handle table holding the "TTY" value
 * ofdtty(UFS_DEV + n): GEMDOS copies such values for Fdup, Fforce and a
 * child's standard handles and frees nothing for them, and every call
 * that takes a handle looks here first. O_GLOBAL opens give handles from
 * 100, valid in every process (MiNT). */
#include "fs.h"
#include "proc.h"
#include "ufs.h"

extern int kprintf(const char *fmt, ...);
extern long bios_dispatch(const long *a);

#define UFS_DEV   0x100                         /* ofddevno of a MiNT file: UFS_DEV + index */
#define NFILE     64
#define NGLOBAL   16
#define GLOBAL0   100                           /* O_GLOBAL handles */
#define NFIFO     16
#define PIPESIZE  4096
#define NDEVS     16
#define NSEARCH   8

/* Fopen modes (MiNT) */
#define O_ACCMODE 3
#define O_RDONLY  0
#define O_WRONLY  1
#define O_RDWR    2
#define O_NDELAY  0x100
#define O_CREAT   0x200
#define O_GLOBAL  0x1000
#define O_TTY     0x2000

/* Fcntl */
#define F_DUPFD   0
#define F_GETFD   1
#define F_SETFD   2
#define F_GETFL   3
#define F_SETFL   4
#define FIONREAD  (('F' << 8) | 1)
#define FIONWRITE (('F' << 8) | 2)
#define PSETFLAGS (('P' << 8) | 4)
#define PGETFLAGS (('P' << 8) | 5)

/* Fcreate attributes in U:\PIPE */
#define FA_UNIDIR   1
#define FA_SOFTPIPE 2

#define SIGPIPE   13
#define EINTR     -128L
#define DEV_INSTALL 0xde02

/* ---- MiNT's driver structures (the AES's mintbind.h, native layout) ------- */

struct dev_descr {
	DEVDRV *driver;
	short dinfo;
	short flags;
	void *tty;
	long reserved[4];
};

typedef long (*LongFunc)();
struct kerinfo {
	short maj_version, min_version;
	unsigned short default_mode;
	short reserved1;
	LongFunc *bios_tab, *dos_tab;
	void (*drvchng)(short);
	void (*trace)(char *, ...);
	void (*debug)(char *, ...);
	void (*alert)(char *, ...);
	void (*fatal)(char *, ...);
	void *(*kmalloc)(long);
	void (*kfree)(void *);
	void *(*umalloc)(long);
	void (*ufree)(void *);
	short (*strnicmp)(char *, char *, short);
	short (*stricmp)(char *, char *);
	char *(*strlwr)(char *);
	char *(*strupr)(char *);
	short (*sprintf)(char *, char *, ...);
	void (*millis_time)(unsigned long, short *);
	long (*unixtim)(unsigned short, unsigned short);
	long (*dostim)(long);
	void (*nap)(unsigned short);
	void (*sleep)(short que, long cond);
	void (*wake)(short que, long cond);
	void (*wakeselect)(long param);
	short (*denyshare)(FILEPTR *, FILEPTR *);
	void *(*denylock)(void *, void *);
	long res2[9];
};

/* ---- tables ---------------------------------------------------------------- */

enum { K_FREE, K_DEV, K_PIPE, K_PROC };

struct pipe {                                   /* one direction of a FIFO */
	char buf[PIPESIZE];
	uint head, len;
};

static struct fifo {
	int used;
	int unlinked;                           /* Fdelete'd: gone when the last handle closes */
	char name[14];
	int attr;                               /* FA_UNIDIR, FA_SOFTPIPE */
	int servers, clients;                   /* open files on each side */
	int met;                                /* somebody has opened it: before, its maker waits,
	                                         * even with FA_SOFTPIPE (MiNT's "virgin" pipe) */
	struct pipe s2c, c2s;                   /* unidirectional: s2c only */
} fifos[NFIFO];

static FILEPTR files[NFILE];
static struct fx {                              /* ours, beside each FILEPTR */
	int kind;
	struct fifo *fifo;
	int server;
	int pid;                                /* K_PROC */
} fx[NFILE];

static FILEPTR *globals[NGLOBAL];

static struct devent {
	char name[14];
	DEVDRV *drv;
	short dinfo, flags;
} devs[NDEVS];

static char selwait;                            /* Fselect sleeps here */

static struct search {                          /* Fsfirst/Fsnext in U:\ */
	int dir;                                /* 0 root, 1 DEV, 2 PIPE, 3 PROC */
	int next;
	char pat[14];
	uint gen;
} searches[NSEARCH];
static uint search_gen, search_rr;

/* ---- small helpers --------------------------------------------------------- */

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int ieq(const char *a, const char *b)
{
	while (*a && up(*a) == up(*b))
		a++, b++;
	return up(*a) == up(*b);
}

static void scopy(char *d, const char *s, int n)
{
	while (--n > 0 && *s)
		*d++ = *s++;
	*d = 0;
}

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

/* GEMDOS wildcards, per name part: '*' the rest of the part, '?' one
 * character; "*.*" also matches a name without an extension. */
static int part_match(const char *p, int pl, const char *n, int nl)
{
	int i;
	for (i = 0; i < pl; i++) {
		if (p[i] == '*')
			return 1;
		if (i >= nl || (p[i] != '?' && up(p[i]) != up(n[i])))
			return p[i] == '?' && i >= nl;
	}
	return i >= nl;
}

static int wild(const char *pat, const char *name)
{
	const char *pd = pat, *nd = name;
	while (*pd && *pd != '.') pd++;
	while (*nd && *nd != '.') nd++;
	if (!part_match(pat, (int)(pd - pat), name, (int)(nd - name)))
		return 0;
	const char *pe = *pd ? pd + 1 : pd, *ne = *nd ? nd + 1 : nd;
	return part_match(pe, slen(pe), ne, slen(ne));
}

/* "U:\DIR\NAME" (or '/'): 1 for U:, with the directory (0 root, 1 DEV,
 * 2 PIPE, 3 PROC, -1 none of them) and the name after it ("" if none). */
static int upath(const char *p, int *dir, const char **name)
{
	if (!p || up(p[0]) != 'U' || p[1] != ':')
		return 0;
	p += 2;
	while (*p == '\\' || *p == '/')
		p++;
	int i = 0;
	while (p[i] && p[i] != '\\' && p[i] != '/')
		i++;
	*dir = 0;
	*name = p;
	if (!p[i])                              /* a name in the root (or none) */
		return 1;
	char comp[9];
	if (i > 8) {
		*dir = -1;
		return 1;
	}
	for (int k = 0; k < i; k++)
		comp[k] = p[k];
	comp[i] = 0;
	const char *rest = p + i;
	while (*rest == '\\' || *rest == '/')
		rest++;
	*dir = ieq(comp, "DEV") ? 1 : ieq(comp, "PIPE") ? 2 : ieq(comp, "PROC") ? 3 : -1;
	*name = rest;
	return 1;
}

/* ---- MiNT files and handles ------------------------------------------------ */

static FILEPTR *falloc(int kind)
{
	for (int i = 0; i < NFILE; i++)
		if (!files[i].links && fx[i].kind == K_FREE) {
			__builtin_memset(&files[i], 0, sizeof files[i]);
			__builtin_memset(&fx[i], 0, sizeof fx[i]);
			files[i].links = 1;
			fx[i].kind = kind;
			return &files[i];
		}
	return 0;
}

static struct fx *X(FILEPTR *f) { return &fx[f - files]; }

/* The FILEPTR behind handle h of the running process, or 0 (a GEMDOS one). */
static FILEPTR *hfile(int h)
{
	if (h >= GLOBAL0 && h < GLOBAL0 + NGLOBAL)
		return globals[h - GLOBAL0];
	if (h < 0 || h >= (int)run->p_uftsize)
		return 0;
	OFD *o = run->p_uft[h];
	if (!o || !ofdisatty(o) || ofddevno(o) < UFS_DEV)
		return 0;
	uint i = ofddevno(o) - UFS_DEV;
	return i < NFILE ? &files[i] : 0;
}

static FILEPTR *uftfile(OFD *o)
{
	if (!o || !ofdisatty(o) || ofddevno(o) < UFS_DEV || ofddevno(o) - UFS_DEV >= NFILE)
		return 0;
	return &files[ofddevno(o) - UFS_DEV];
}

static long hinstall(FILEPTR *f)
{
	if (f->flags & O_GLOBAL) {
		for (int i = 0; i < NGLOBAL; i++)
			if (!globals[i]) {
				globals[i] = f;
				return GLOBAL0 + i;
			}
		return ENHNDL;
	}
	int h = uftprobe();
	if (h < 0)
		return ENHNDL;
	run->p_uft[h] = ofdtty(UFS_DEV + (int)(f - files));
	return h;
}

static void fifo_gone(struct fifo *q);

/* One reference to f goes (MiNT's do_close). */
static void fdrop(FILEPTR *f)
{
	struct fx *x = X(f);
	f->links--;
	switch (x->kind) {
	case K_DEV:
		if (f->dev && f->dev->close)
			(void)f->dev->close(f, (short)curproc->pid);
		break;
	case K_PIPE:
		if (f->links <= 0) {
			if (x->server)
				x->fifo->servers--;
			else
				x->fifo->clients--;
			wakeup(&x->fifo->s2c);
			wakeup(&x->fifo->c2s);
			ufs_selwake();
			fifo_gone(x->fifo);
		}
		break;
	}
	if (f->links <= 0) {
		f->links = 0;
		x->kind = K_FREE;
	}
}

/* ---- devices --------------------------------------------------------------- */

static int bdev_of(FILEPTR *f) { return (int)f->devinfo; }

static long bd_open(FILEPTR *f) { (void)f; return 0; }
static long bd_close(FILEPTR *f, short pid) { (void)f; (void)pid; return 0; }

static long bd_write(FILEPTR *f, char *buf, long n)
{
	int d = bdev_of(f);
	if (d < 0)
		return n;                       /* NULL */
	for (long i = 0; i < n; i++)
		bconout(d, (uchar)buf[i]);
	return n;
}

static long bd_read(FILEPTR *f, char *buf, long n)
{
	int d = bdev_of(f);
	if (d < 0)
		return 0;
	for (long i = 0; i < n; i++)
		buf[i] = (char)bconin(d);
	return n;
}

static long bd_lseek(FILEPTR *f, long where, short whence)
{
	(void)f; (void)where; (void)whence;
	return 0;
}

static long bd_ioctl(FILEPTR *f, short mode, void *buf)
{
	int d = bdev_of(f);
	switch ((uint)mode & 0xffff) {
	case FIONREAD:
		*(long *)buf = d >= 0 && constat(d) ? 1 : 0;
		return 0;
	case FIONWRITE:
		*(long *)buf = 1;
		return 0;
	}
	return EINVFN;
}

static long bd_datime(FILEPTR *f, short *t, short rw)
{
	(void)f;
	if (!rw)
		t[0] = t[1] = 0;
	return 0;
}

static long bd_select(FILEPTR *f, long p, short mode)
{
	(void)p;
	int d = bdev_of(f);
	if (mode != 0 || d < 0)                  /* writing, or NULL */
		return 1;
	return constat(d) ? 1 : 0;               /* polled: no wakeup */
}

static void bd_unselect(FILEPTR *f, long p, short mode) { (void)f; (void)p; (void)mode; }

static DEVDRV bios_drv = {
	bd_open, bd_write, bd_read, bd_lseek, bd_ioctl, bd_datime, bd_close,
	bd_select, bd_unselect, { 0, 0, 0 }
};

extern void random_bytes(void *p, unsigned long n);     /* kernel/random.c */
extern void random_event(unsigned long v);
static long rd_read(FILEPTR *f, char *buf, long n) { (void)f; random_bytes(buf, (ulong)n); return n; }
static long rd_write(FILEPTR *f, char *buf, long n)      /* mixed in */
{
	(void)f;
	for (long i = 0; i < n; i++)
		random_event((uchar)buf[i]);
	return n;
}
static long rd_ioctl(FILEPTR *f, short mode, void *buf)
{
	(void)f;
	if (mode != FIONREAD && mode != FIONWRITE)
		return EINVFN;
	*(long *)buf = 32768;
	return 0;
}
static long rd_select(FILEPTR *f, long p, short mode) { (void)f; (void)p; (void)mode; return 1; }
static DEVDRV rnd_drv = {
	bd_open, rd_write, rd_read, bd_lseek, rd_ioctl, bd_datime, bd_close,
	rd_select, bd_unselect, { 0, 0, 0 }
};

static void dev_add(const char *name, DEVDRV *drv, short dinfo, short flags)
{
	struct devent *d, *free = 0;
	for (d = devs; d < &devs[NDEVS]; d++) {
		if (d->drv && ieq(d->name, name))
			break;
		if (!d->drv && !free)
			free = d;
	}
	if (d == &devs[NDEVS])
		d = free;
	if (!d)
		return;
	scopy(d->name, name, sizeof d->name);
	d->drv = drv;
	d->dinfo = dinfo;
	d->flags = flags;
}

static struct devent *dev_find(const char *name)
{
	for (struct devent *d = devs; d < &devs[NDEVS]; d++)
		if (d->drv && ieq(d->name, name))
			return d;
	return 0;
}

static long dev_open(struct devent *d, int mode)
{
	FILEPTR *f = falloc(K_DEV);
	if (!f)
		return ENHNDL;
	f->flags = (unsigned short)(mode | d->flags);
	f->devinfo = d->dinfo;
	f->dev = d->drv;
	long r = d->drv->open ? d->drv->open(f) : 0;
	if (r < 0) {
		f->links = 0;
		X(f)->kind = K_FREE;
		return r;
	}
	r = hinstall(f);
	if (r < 0)
		fdrop(f);
	return r;
}

/* ---- pipes ----------------------------------------------------------------- */

static struct fifo *fifo_find(const char *name)
{
	for (struct fifo *q = fifos; q < &fifos[NFIFO]; q++)
		if (q->used && !q->unlinked && ieq(q->name, name))
			return q;
	return 0;
}

static void fifo_gone(struct fifo *q)
{
	if (q->servers <= 0 && q->clients <= 0)
		q->used = 0;
}

static long fifo_open(struct fifo *q, int server, int mode)
{
	FILEPTR *f = falloc(K_PIPE);
	if (!f)
		return ENHNDL;
	f->flags = (unsigned short)mode;
	X(f)->fifo = q;
	X(f)->server = server;
	if (server)
		q->servers++;
	else {
		q->clients++;
		q->met = 1;
	}
	long h = hinstall(f);
	if (h < 0)
		fdrop(f);
	ufs_selwake();
	wakeup(&q->s2c);
	wakeup(&q->c2s);
	return h;
}

static long fifo_create(const char *name, int attr, int mode)
{
	if (!*name || slen(name) > 12)
		return EACCDN;
	if (fifo_find(name))
		return EACCDN;
	struct fifo *q;
	for (q = fifos; q < &fifos[NFIFO] && q->used; q++)
		;
	if (q == &fifos[NFIFO])
		return ENSMEM;
	__builtin_memset(q, 0, sizeof *q);
	q->used = 1;
	scopy(q->name, name, sizeof q->name);
	q->attr = attr;
	long h = fifo_open(q, 1, mode);
	if (h < 0)
		q->used = 0;
	return h;
}

/* The direction f reads from and writes to, and who is at the other end. */
static struct pipe *rpipe(FILEPTR *f, int *writers)
{
	struct fifo *q = X(f)->fifo;
	if (X(f)->server) {
		if (q->attr & FA_UNIDIR)
			return 0;
		*writers = q->met ? q->clients : 1;
		return &q->c2s;
	}
	*writers = q->servers;
	return &q->s2c;
}

static struct pipe *wpipe(FILEPTR *f, int *readers)
{
	struct fifo *q = X(f)->fifo;
	if (X(f)->server) {
		*readers = q->met ? q->clients : 1;
		return &q->s2c;
	}
	if (q->attr & FA_UNIDIR)
		return 0;
	*readers = q->servers;
	return &q->c2s;
}

static long pipe_read(FILEPTR *f, char *buf, long n)
{
	int writers;
	struct pipe *p = rpipe(f, &writers);
	long got = 0;
	if (!p)
		return EACCDN;
	while (got < n) {
		if (p->len) {
			while (got < n && p->len) {
				buf[got++] = p->buf[p->head];
				p->head = (p->head + 1) % PIPESIZE;
				p->len--;
			}
			wakeup(p);
			ufs_selwake();
			continue;
		}
		rpipe(f, &writers);
		if ((X(f)->fifo->attr & FA_SOFTPIPE) && !writers)
			break;                  /* EOF */
		if (f->flags & O_NDELAY)
			break;
		if (tsleep(p, 0) == W_SIG)
			return got ? got : EINTR;
	}
	return got;
}

static long pipe_write(FILEPTR *f, const char *buf, long n)
{
	int readers;
	struct pipe *p = wpipe(f, &readers);
	long put = 0;
	if (!p)
		return EACCDN;
	while (put < n) {
		wpipe(f, &readers);
		if ((X(f)->fifo->attr & FA_SOFTPIPE) && !readers) {
			post(curproc, SIGPIPE);
			return put ? put : EACCDN;
		}
		if (p->len < PIPESIZE) {
			while (put < n && p->len < PIPESIZE) {
				p->buf[(p->head + p->len) % PIPESIZE] = buf[put++];
				p->len++;
			}
			wakeup(p);
			ufs_selwake();
			continue;
		}
		if (f->flags & O_NDELAY)
			break;
		if (tsleep(p, 0) == W_SIG)
			return put ? put : EINTR;
	}
	return put;
}

/* Bytes ready to read (Finstat), or space to write (Foutstat). */
static long pipe_stat(FILEPTR *f, int out)
{
	int n;
	struct pipe *p = out ? wpipe(f, &n) : rpipe(f, &n);
	if (!p)
		return 0;
	if (out)
		return (long)(PIPESIZE - p->len);
	if (!p->len && !n && (X(f)->fifo->attr & FA_SOFTPIPE))
		return 1;                       /* EOF: a read does not wait */
	return (long)p->len;
}

/* ---- U:\PROC ---------------------------------------------------------------- */

static int pid_of(const char *name)       /* "NAME.PID": the number after the dot */
{
	const char *d = name;
	while (*d && *d != '.')
		d++;
	if (!*d || !d[1])
		return -1;
	int v = 0;
	for (d++; *d; d++) {
		if (*d < '0' || *d > '9')
			return -1;
		v = v * 10 + *d - '0';
	}
	return v;
}

static void proc_entry(struct proc *p, char *out)
{
	int i = 0;
	for (const char *s = p->name; *s && i < 8; s++)
		out[i++] = *s;
	out[i++] = '.';
	out[i++] = (char)('0' + p->pid / 100 % 10);
	out[i++] = (char)('0' + p->pid / 10 % 10);
	out[i++] = (char)('0' + p->pid % 10);
	out[i] = 0;
}

/* ---- the calls ------------------------------------------------------------- */

static long u_open(const char *path, int mode, int create, int attr)
{
	int dir;
	const char *name;
	upath(path, &dir, &name);
	switch (dir) {
	case 1: {
		struct devent *d = dev_find(name);
		if (create || !d)
			return create ? EACCDN : EFILNF;
		return dev_open(d, mode);
	}
	case 2: {
		if (create)
			return fifo_create(name, attr, mode);
		struct fifo *q = fifo_find(name);
		if (q)
			return fifo_open(q, 0, mode);
		if (mode & O_CREAT)
			return fifo_create(name, 0, mode & ~O_CREAT);
		return EFILNF;
	}
	case 3: {
		struct proc *p = findpid(pid_of(name));
		if (create || !p || p->state == P_ZOMBIE)
			return create ? EACCDN : EFILNF;
		FILEPTR *f = falloc(K_PROC);
		if (!f)
			return ENHNDL;
		f->flags = (unsigned short)mode;
		X(f)->pid = p->pid;
		long h = hinstall(f);
		if (h < 0)
			fdrop(f);
		return h;
	}
	}
	return *name ? EFILNF : EACCDN;
}

/* For sockets.c: a file of a driver of the kernel's, and what a handle is. */
long ufs_file(DEVDRV *drv, long devinfo, int mode)
{
	FILEPTR *f = falloc(K_DEV);
	if (!f)
		return ENHNDL;
	f->flags = (unsigned short)mode;
	f->devinfo = devinfo;
	f->dev = drv;
	long r = hinstall(f);
	if (r < 0) {                            /* not closed: the caller does that */
		f->links = 0;
		X(f)->kind = K_FREE;
	}
	return r;
}
FILEPTR *ufs_handle(int h)
{
	FILEPTR *f = hfile(h);
	return f && X(f)->kind == K_DEV ? f : 0;
}

static long f_close(int h, FILEPTR *f)
{
	if (h >= GLOBAL0) {
		globals[h - GLOBAL0] = 0;
		fdrop(f);
		return 0;
	}
	fdrop(f);
	run->p_uft[h] = 0;                      /* a standard handle goes back to its device */
	if (h < NUMSTD)
		run->p_uft[h] = ofdtty(biosdev[h]);
	return 0;
}

static long f_rw(FILEPTR *f, int wr, long n, char *buf)
{
	if (n < 0)
		return ERANGE;
	switch (X(f)->kind) {
	case K_DEV:
		if (!f->dev)
			return EACCDN;
		return wr ? f->dev->write(f, buf, n) : f->dev->read(f, buf, n);
	case K_PIPE:
		return wr ? pipe_write(f, buf, n) : pipe_read(f, buf, n);
	}
	return EACCDN;
}

static long f_cntl(FILEPTR *f, void *arg, int cmd)
{
	struct fx *x = X(f);
	switch (cmd) {
	case F_GETFL:
		return f->flags & 0xffff;
	case F_SETFL:
		f->flags = (unsigned short)((f->flags & ~O_NDELAY) | ((long)arg & O_NDELAY));
		return 0;
	case F_GETFD:
	case F_SETFD:
		return 0;
	}
	switch (x->kind) {
	case K_DEV:
		return f->dev && f->dev->ioctl ? f->dev->ioctl(f, (short)cmd, arg) : EINVFN;
	case K_PIPE:
		if (cmd == FIONREAD || cmd == FIONWRITE) {
			*(long *)arg = pipe_stat(f, cmd == FIONWRITE);
			return 0;
		}
		return EINVFN;
	case K_PROC: {
		struct proc *p = findpid(x->pid);
		if (!p || p->state == P_ZOMBIE)
			return EFILNF;
		if (cmd == PGETFLAGS) {
			*(long *)arg = (long)p->pd->p_hflags;
			return 0;
		}
		if (cmd == PSETFLAGS) {
			p->pd->p_hflags = (ulong)*(long *)arg;
			return 0;
		}
		return EINVFN;
	}
	}
	return EINVFN;
}

static long f_stat(FILEPTR *f, int out)
{
	long n = 0;
	switch (X(f)->kind) {
	case K_PIPE:
		return pipe_stat(f, out);
	case K_DEV:
		if (f->dev && f->dev->ioctl && f->dev->ioctl(f, (short)(out ? FIONWRITE : FIONREAD), &n) >= 0)
			return n;
		return 1;
	}
	return 0;
}

/* Fsfirst/Fsnext in U:\: the DTA's private part holds 0x01 'U' 'F' and
 * the search slot with its generation. */
static long u_next(DTA *dta, struct search *s)
{
	for (;;) {
		char nm[14];
		int attr = 0;
		long size = 0;
		int i = s->next++;
		switch (s->dir) {
		case 0: {
			static const char *const top[] = { "DEV", "PIPE", "PROC" };
			if (i >= 3)
				return ENMFIL;
			scopy(nm, top[i], sizeof nm);
			attr = 0x10;
			break;
		}
		case 1:
			if (i >= NDEVS)
				return ENMFIL;
			if (!devs[i].drv)
				continue;
			scopy(nm, devs[i].name, sizeof nm);
			break;
		case 2:
			if (i >= NFIFO)
				return ENMFIL;
			if (!fifos[i].used || fifos[i].unlinked)
				continue;
			scopy(nm, fifos[i].name, sizeof nm);
			size = (long)(fifos[i].s2c.len + fifos[i].c2s.len);
			break;
		default:
			if (i >= NPROC)
				return ENMFIL;
			if (procs[i].state == P_FREE || procs[i].state == P_ZOMBIE)
				continue;
			proc_entry(&procs[i], nm);
			if (procs[i].pd)
				size = (long)((char *)procs[i].pd->p_hitpa - (char *)procs[i].pd->p_lowtpa);
			break;
		}
		if (!wild(s->pat, nm))
			continue;
		dta->fattrib = (uchar)attr;
		dta->ftime = 0;
		dta->fdate = 0;
		dta->flength = (ulong)size;
		scopy(dta->fname, nm, sizeof dta->fname);
		return 0;
	}
}

static long u_sfirst(const char *path)
{
	int dir;
	const char *name;
	upath(path, &dir, &name);
	if (dir < 0)
		return EFILNF;
	/* the last component is the pattern; with no directory, the root */
	struct search *s = &searches[search_rr++ % NSEARCH];
	s->dir = dir;
	s->next = 0;
	s->gen = ++search_gen;
	if (dir == 0 && *name) {                /* U:\DEV itself and the like */
		s->dir = 0;
	}
	scopy(s->pat, *name ? name : "*.*", sizeof s->pat);
	DTA *dta = run->p_xdta;
	dta->dta_sname[0] = 1;
	dta->dta_sname[1] = 'U';
	dta->dta_sname[2] = 'F';
	dta->dta_sname[3] = (char)(s - searches);
	__builtin_memcpy(&dta->dta_sname[4], &s->gen, sizeof s->gen);
	long r = u_next(dta, s);
	return r == ENMFIL ? EFILNF : r;
}

static struct search *u_dta(DTA *dta)
{
	if (dta->dta_sname[0] != 1 || dta->dta_sname[1] != 'U' || dta->dta_sname[2] != 'F')
		return 0;
	uint i = (uchar)dta->dta_sname[3], gen;
	__builtin_memcpy(&gen, &dta->dta_sname[4], sizeof gen);
	if (i >= NSEARCH || searches[i].gen != gen)
		return 0;
	return &searches[i];
}

static long u_rename(const char *from, const char *to)
{
	int d1, d2;
	const char *n1, *n2;
	if (!upath(to, &d2, &n2))
		return EACCDN;
	upath(from, &d1, &n1);
	if (d1 != 3 || d2 != 3)
		return EACCDN;
	struct proc *p = findpid(pid_of(n1));
	if (!p || p->state == P_ZOMBIE)
		return EFILNF;
	int i = 0;
	while (n2[i] && n2[i] != '.' && i < 8) {
		p->name[i] = n2[i];
		i++;
	}
	p->name[i] = 0;
	return 0;
}

static long u_delete(const char *path)
{
	int dir;
	const char *name;
	upath(path, &dir, &name);
	if (dir != 2)
		return EACCDN;
	struct fifo *q = fifo_find(name);
	if (!q)
		return EFILNF;
	q->unlinked = 1;
	return 0;
}

static long s_alert(const char *msg)
{
	struct fifo *q = fifo_find("ALERT");
	if (!q || !q->servers) {
		kprintf("ALERT: %s\n", msg);
		return 0;
	}
	long h = fifo_open(q, 0, O_WRONLY | O_NDELAY);
	if (h < 0)
		return 0;
	FILEPTR *f = hfile((int)h);
	(void)pipe_write(f, msg, slen(msg) + 1);
	(void)f_close((int)h, f);
	return 0;
}

/* ---- kerinfo ---------------------------------------------------------------- */

extern long proc_dispatch(long *a);
extern char dos_thunks[], bios_thunks[];        /* gate.S: THUNK bytes each */
#define NDOSTAB  0x140
#define NBIOSTAB 12

static LongFunc dos_tab[NDOSTAB], bios_tab[NBIOSTAB];

/* A driver's (*dos_tab[n])(args): the call as from the program, without the
 * trap (the driver runs inside one already). */
__attribute__((no_sanitize("address")))
#ifndef __i386__
/* gate64.S's thunks (gem4pi's on ARM): the driver's arguments as they came, n last. */
long ufs_doscall64(long a1, long a2, long a3, long a4, long a5, long n);
long ufs_doscall64(long a1, long a2, long a3, long a4, long a5, long n)
{
	long a[6] = { n, a1, a2, a3, a4, a5 };
	return proc_dispatch(a);
}

long ufs_bioscall64(long a1, long a2, long a3, long a4, long a5, long n);
long ufs_bioscall64(long a1, long a2, long a3, long a4, long a5, long n)
{
	long a[7] = { n, a1, a2, a3, a4, a5, 0 };
	return bios_dispatch(a);
}
#define THUNK 12
#else
#define THUNK 10
#endif

long ufs_doscall(long n, long ret, long a1, long a2, long a3, long a4, long a5)
{
	(void)ret;
	long a[6] = { n, a1, a2, a3, a4, a5 };
	return proc_dispatch(a);
}

__attribute__((no_sanitize("address")))
long ufs_bioscall(long n, long ret, long a1, long a2, long a3, long a4, long a5)
{
	(void)ret;
	long a[7] = { n, a1, a2, a3, a4, a5, 0 };
	return bios_dispatch(a);
}

static void k_debug(char *fmt, ...) { (void)fmt; }
static void k_alert(char *fmt, ...) { kprintf("kernel alert: %s\n", fmt); }
static void k_fatal(char *fmt, ...)
{
	extern void kpanic(const char *fmt, ...) __attribute__((noreturn));
	kpanic("driver: %s", fmt);
}

/* kmalloc: a small arena; kfree gives nothing back (no driver here frees). */
static void *k_malloc(long n)
{
	static char arena[16384] __attribute__((aligned(16)));
	static long used;
	n = (n + 15) & ~15L;
	if (n <= 0 || used + n > (long)sizeof arena)
		return 0;
	void *p = arena + used;
	used += n;
	return p;
}
static void k_free(void *p) { (void)p; }
static short k_strnicmp(char *a, char *b, short n)
{
	for (; n > 0; n--, a++, b++) {
		int d = up(*a) - up(*b);
		if (d || !*a)
			return (short)d;
	}
	return 0;
}
static short k_stricmp(char *a, char *b) { return k_strnicmp(a, b, 0x7fff); }
static char *k_strlwr(char *s) { for (char *p = s; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32; return s; }
static char *k_strupr(char *s) { for (char *p = s; *p; p++) *p = (char)up(*p); return s; }
static void k_nap(unsigned short ms) { (void)tsleep(&selwait + 1, (ms + 4) / 5 ? (ms + 4) / 5 : 1); }
static void k_sleep(short que, long cond) { (void)que; sleep_on((void *)cond); }
static void k_wake(short que, long cond) { (void)que; wakeup((void *)cond); }
/* A driver's data came: the process it was given at select wakes up, and
 * its Fselect returns even if the driver still says not ready (MiNT's does;
 * the AES's dispatcher waits so on its AES_MT device). */
static void k_wakeselect(long param)
{
	for (struct proc *p = procs; p < &procs[NPROC]; p++)
		if ((long)p == param && p->state != P_FREE)
			p->selwoke = 1;
	ufs_selwake();
}

static struct kerinfo kerinfo = {
	.maj_version = 1, .min_version = 4,
	.default_mode = 0666,
	.bios_tab = bios_tab, .dos_tab = dos_tab,
	.trace = k_debug, .debug = k_debug, .alert = k_alert, .fatal = k_fatal,
	.kmalloc = k_malloc, .kfree = k_free, .umalloc = k_malloc, .ufree = k_free,
	.strnicmp = k_strnicmp, .stricmp = k_stricmp, .strlwr = k_strlwr, .strupr = k_strupr,
	.nap = k_nap, .sleep = k_sleep, .wake = k_wake, .wakeselect = k_wakeselect,
};

static long d_cntl(int cmd, const char *path, long arg)
{
	int dir;
	const char *name;
	if (cmd != DEV_INSTALL)
		return EINVFN;
	if (!upath(path, &dir, &name) || dir != 1 || !*name || slen(name) > 12)
		return EACCDN;
	struct dev_descr *d = (struct dev_descr *)arg;
	if (!d || !d->driver)
		return ERANGE;
	dev_add(name, d->driver, d->dinfo, d->flags);
	return (long)&kerinfo;
}

/* ---- Fselect ---------------------------------------------------------------- */

void ufs_selwake(void) { wakeup(&selwait); }

/* Ready to read or write: 1, 0; a driver that is not ready has been told
 * to wakeselect us (*registered). Polled ones (the console) set *poll. */
static int fd_ready(int fd, int wr, int *poll, int *registered)
{
	FILEPTR *f = hfile(fd);
	if (!f) {
		OFD *o = syshnd(fd);
		if (!o)
			return -1;
		if (wr || !ofdisatty(o))
			return 1;
		*poll = 1;
		return constat((int)ofddevno(o)) ? 1 : 0;
	}
	switch (X(f)->kind) {
	case K_PIPE:
		return pipe_stat(f, wr) > 0;
	case K_DEV:
		if (!f->dev || !f->dev->select)
			return 1;
		if (f->dev->select(f, (long)curproc, (short)wr))
			return 1;
		if (f->dev == &bios_drv)
			*poll = 1;
		else
			*registered = 1;
		return 0;
	}
	return 1;
}

static void fd_unselect(ulong mask, int wr)
{
	for (int fd = 0; fd < 32; fd++) {
		FILEPTR *f;
		if ((mask & (1UL << fd)) && (f = hfile(fd)) && X(f)->kind == K_DEV &&
		    f->dev && f->dev->unselect)
			f->dev->unselect(f, (long)curproc, (short)wr);
	}
}

long ufs_select(uint ms, long *rfds, long *wfds, long *xfds)
{
	ulong rw = rfds ? (ulong)*rfds : 0, ww = wfds ? (ulong)*wfds : 0;
	ulong end = proc_ticks + (ms ? (ms + 4) / 5 : 0);
	int last = 0;                           /* woken by a driver: ask once more, then return */
	curproc->selwoke = 0;
	for (;;) {
		ulong rr = 0, wr = 0;
		int poll = 0, reg = 0, bad = 0;
		for (int fd = 0; fd < 32; fd++) {
			int r;
			if ((rw & (1UL << fd)) && (r = fd_ready(fd, 0, &poll, &reg)) != 0) {
				bad |= r < 0;
				rr |= 1UL << fd;
			}
			if ((ww & (1UL << fd)) && (r = fd_ready(fd, 1, &poll, &reg)) != 0) {
				bad |= r < 0;
				wr |= 1UL << fd;
			}
		}
		int n = __builtin_popcountl(rr) + __builtin_popcountl(wr), w = W_WAKE;
		ulong left = ms && (long)(end - proc_ticks) > 0 ? end - proc_ticks : 0;
		if (!bad && !n && !(ms && !left) && !last)
			w = tsleep(&selwait, poll ? 1 : left);
		if (reg) {                      /* the drivers forget us; asked again below */
			fd_unselect(rw & ~rr, 0);
			fd_unselect(ww & ~wr, 1);
		}
		if (bad)
			return EIHNDL;
		if (!n && !(ms && !left) && w != W_SIG && !last) {
			last = curproc->selwoke;
			continue;
		}
		if (w == W_SIG)
			rr = wr = 0, n = 0;
		if (rfds) *rfds = (long)rr;
		if (wfds) *wfds = (long)wr;
		if (xfds) *xfds = 0;
		return n;
	}
}

/* ---- processes -------------------------------------------------------------- */

/* A child got the parent's standard handles (GEMDOS copied them) and, as
 * in MiNT, its BIOS redirections. */
void ufs_spawn(struct proc *parent, struct proc *child)
{
	PD *pd = child->pd;
	for (int h = 0; h < NUMSTD && h < (int)pd->p_uftsize; h++) {
		FILEPTR *f = uftfile(pd->p_uft[h]);
		if (f)
			f->links++;
	}
	for (int i = 0; i < 3; i++) {
		child->bredir[i] = parent ? parent->bredir[i] : -1;
		if (child->bredir[i] >= 0)
			files[child->bredir[i]].links++;
	}
	/* its name: the program's, or its parent's for Pexec 4/6 */
	if (!child->name[0] && parent)
		scopy(child->name, parent->name, sizeof child->name);
}

/* p ends; run is its PD: its MiNT files close. */
void ufs_exit(struct proc *p)
{
	PD *pd = p->pd;
	for (int h = 0; h < (int)pd->p_uftsize; h++) {
		FILEPTR *f = uftfile(pd->p_uft[h]);
		if (f) {
			pd->p_uft[h] = 0;
			fdrop(f);
		}
	}
	for (int i = 0; i < 3; i++)
		if (p->bredir[i] >= 0) {
			fdrop(&files[p->bredir[i]]);
			p->bredir[i] = -1;
		}
	/* a driver in a program whose memory goes now goes with it (MiNT keeps
	 * it, and crashes on the next open; a driver that stays uses Ptermres) */
	if (!p->resident)
		for (struct devent *d = devs; d < &devs[NDEVS]; d++)
			if (d->drv && (char *)d->drv >= (char *)pd->p_lowtpa && (char *)d->drv < (char *)pd->p_hitpa)
				d->drv = 0;
}

/* ---- the dispatcher ---------------------------------------------------------- */

/* The standard handles 0 and 1 on a MiNT file: the character calls go to it. */
static long con_call(uint fn, long *a, int *done)
{
	FILEPTR *in = hfile(0), *out = hfile(1);
	char c;
	long r;
	switch (fn) {
	case 0x01: case 0x07: case 0x08:        /* Cconin Crawcin Cnecin */
		if (!in)
			return 0;
		*done = 1;
		r = f_rw(in, 0, 1, &c);
		if (r <= 0)
			return r < 0 ? r : 0;
		if (fn == 0x01 && out)
			(void)f_rw(out, 1, 1, &c);
		return (uchar)c;
	case 0x02:                              /* Cconout */
		if (!out)
			return 0;
		*done = 1;
		c = (char)a[1];
		(void)f_rw(out, 1, 1, &c);
		return 0;
	case 0x09: {                            /* Cconws */
		if (!out)
			return 0;
		*done = 1;
		const char *str = (const char *)a[1];
		return f_rw(out, 1, slen(str), (char *)str);
	}
	case 0x0B:                              /* Cconis */
		if (!in)
			return 0;
		*done = 1;
		return f_stat(in, 0) > 0 ? -1 : 0;
	}
	return 0;
}

long ufs_dispatch(long *a, int *done)
{
	uint fn = (uint)a[0];
	int h = (short)a[1];
	FILEPTR *f;
	*done = 1;
	if (fn >= 0x160 && fn <= 0x16E)
		return sock_call(fn, a);
	switch (fn) {
	case 0x01: case 0x02: case 0x07: case 0x08: case 0x09: case 0x0B:
		*done = 0;
		return con_call(fn, a, done);
	case 0x3C: {                            /* Fcreate */
		int dir;
		const char *name;
		if (!upath((char *)a[1], &dir, &name))
			break;
		return u_open((char *)a[1], O_RDWR, 1, (int)(a[2] & 0xffff));
	}
	case 0x3D: {                            /* Fopen */
		int dir;
		const char *name;
		if (!upath((char *)a[1], &dir, &name))
			break;
		return u_open((char *)a[1], (int)(a[2] & 0xffff), 0, 0);
	}
	case 0x3E:                              /* Fclose */
		if (!(f = hfile(h)))
			break;
		return f_close(h, f);
	case 0x3F:                              /* Fread */
	case 0x40:                              /* Fwrite */
		if (!(f = hfile(h)))
			break;
		return f_rw(f, fn == 0x40, a[2], (char *)a[3]);
	case 0x41: {                            /* Fdelete */
		int dir;
		const char *name;
		if (!upath((char *)a[1], &dir, &name))
			break;
		return u_delete((char *)a[1]);
	}
	case 0x42:                              /* Fseek(where, h, how) */
		if (!(f = hfile((short)a[2])))
			break;
		if (X(f)->kind == K_DEV && f->dev && f->dev->lseek)
			return f->dev->lseek(f, a[1], (short)a[3]);
		return 0;
	case 0x43: {                            /* Fattrib */
		int dir;
		const char *name;
		if (!upath((char *)a[1], &dir, &name))
			break;
		return dir >= 0 && !*name ? 0x10 : 0;
	}
	case 0x45:                              /* Fdup */
	case 0x46: {                            /* Fforce */
		if (fn == 0x46 && h < 0 && h >= -3) {   /* Fforce(-1..-3, h): BIOS CON, AUX, PRN */
			struct proc *p = curproc;
			int i = -h - 1;
			f = hfile((short)a[2]);
			if (f && X(f)->kind == K_PIPE)
				return EIHNDL;
			if (f)
				f->links++;
			if (p->bredir[i] >= 0)
				fdrop(&files[p->bredir[i]]);
			p->bredir[i] = f ? (int)(f - files) : -1;
			return 0;
		}
		/* GEMDOS copies the handle; the references follow */
		OFD *before[OPNFILES];
		int n = (int)run->p_uftsize < OPNFILES ? (int)run->p_uftsize : OPNFILES;
		for (int i = 0; i < n; i++)
			before[i] = run->p_uft[i];
		gd_lock();
		long r = osif((volatile int *)a);
		gd_unlock();
		for (int i = 0; i < n; i++)
			if (run->p_uft[i] != before[i]) {
				FILEPTR *nf = uftfile(run->p_uft[i]), *of = uftfile(before[i]);
				if (nf)
					nf->links++;
				if (of)
					fdrop(of);
			}
		return r;
	}
	case 0x4E: {                            /* Fsfirst */
		int dir;
		const char *name;
		if (!upath((char *)a[1], &dir, &name))
			break;
		return u_sfirst((char *)a[1]);
	}
	case 0x4F: {                            /* Fsnext */
		struct search *s = u_dta(run->p_xdta);
		if (!s)
			break;
		return u_next(run->p_xdta, s);
	}
	case 0x56: {                            /* Frename(0, old, new) */
		int dir;
		const char *name;
		if (!upath((char *)a[2], &dir, &name))
			break;
		return u_rename((char *)a[2], (char *)a[3]);
	}
	case 0x57:                              /* Fdatime(buf, h, rw) */
		if (!(f = hfile((short)a[2])))
			break;
		if (X(f)->kind == K_DEV && f->dev && f->dev->datime)
			return f->dev->datime(f, (short *)a[1], (short)a[3]);
		return 0;
	case 0x100: {                           /* Fpipe(short fds[2]) */
		static uint seq;
		char name[14] = "SYS$PIPE.000";
		short *fds = (short *)a[1];
		long w, r;
		do {
			uint s = seq++ % 1000;
			name[9] = (char)('0' + s / 100);
			name[10] = (char)('0' + s / 10 % 10);
			name[11] = (char)('0' + s % 10);
		} while (fifo_find(name));
		w = fifo_create(name, FA_UNIDIR | FA_SOFTPIPE, O_WRONLY);
		if (w < 0)
			return w;
		r = fifo_open(fifo_find(name), 0, O_RDONLY);
		if (r < 0) {
			f_close((int)w, hfile((int)w));
			return r;
		}
		fifo_find(name)->unlinked = 1;  /* no name: gone with its handles */
		fds[0] = (short)r;
		fds[1] = (short)w;
		return 0;
	}
	case 0x104:                             /* Fcntl(h, arg, cmd) */
		if (!(f = hfile(h))) {
			*done = 0;
			if ((uint)(a[3] & 0xffff) == FIONREAD || (uint)(a[3] & 0xffff) == FIONWRITE) {
				OFD *o = syshnd(h);
				if (!o)
					break;
				*done = 1;
				*(long *)a[2] = (uint)(a[3] & 0xffff) == FIONWRITE ? 1 :
				                ofdisatty(o) ? (constat((int)ofddevno(o)) ? 1 : 0) :
				                (long)(o->o_dfd->dfd_fileln - o->o_bytnum);
				return 0;
			}
			if ((uint)(a[3] & 0xffff) == F_GETFD || (uint)(a[3] & 0xffff) == F_SETFD) {
				*done = 1;
				return syshnd(h) ? 0 : EIHNDL;
			}
			if ((uint)(a[3] & 0xffff) == 0x4604)    /* FTRUNCATE: GEMDOS's */
				return 0;
			*done = 1;
			return EINVFN;
		}
		return f_cntl(f, (void *)a[2], (int)(a[3] & 0xffff));
	case 0x105:                             /* Finstat */
	case 0x106: {                           /* Foutstat */
		if ((f = hfile(h)))
			return f_stat(f, fn == 0x106);
		OFD *o = syshnd(h);
		if (!o)
			return EIHNDL;
		if (fn == 0x106)
			return 1;
		if (ofdisatty(o))
			return constat((int)ofddevno(o)) ? 1 : 0;
		return (long)(o->o_dfd->dfd_fileln - o->o_bytnum);
	}
	case 0x107:                             /* Fgetchar(h, mode) */
	case 0x108: {                           /* Fputchar(h, ch, mode) */
		if (!(f = hfile(h)))
			break;                  /* GEMDOS has none: not ours */
		char c;
		long r;
		if (f->dev == &bios_drv && bdev_of(f) >= 0) {
			if (fn == 0x107)        /* a terminal's: the scan code too */
				return bconin(bdev_of(f));
			bconout(bdev_of(f), (int)(a[2] & 0xff));
			return 4;
		}
		if (fn == 0x108) {
			c = (char)a[2];
			return f_rw(f, 1, 1, &c);
		}
		r = f_rw(f, 0, 1, &c);
		if (r < 0)
			return r;
		return r ? (long)(unsigned char)c : 0x0000FF1AL;       /* MiNT's EOF */
	}
	case 0x11D:                             /* Fselect */
		return ufs_select((uint)(a[1] & 0xffff), (long *)a[2], (long *)a[3], (long *)a[4]);
	case 0x130:                             /* Dcntl(cmd, path, arg) */
		return d_cntl((int)(a[1] & 0xffff), (char *)a[2], a[3]);
	case 0x13C:                             /* Salert */
		return s_alert((char *)a[1]);
	}
	*done = 0;
	return 0;
}

/* A BIOS trap from a program (arch): CON, AUX or PRN redirected with
 * Fforce(-1..-3) goes to that file, a character as a 4-byte long. */
long ufs_bios(const long *a, int *done)
{
	struct proc *p = curproc;
	*done = 0;
	/* only the program's own trap: on the PC GEMDOS's console I/O (trapD)
	 * comes through the trap too, one level deeper */
	if (!p || p == procs || p->kdepth > 1)
		return 0;
	uint fn = (uint)a[0];
	if (fn != 1 && fn != 2 && fn != 3 && fn != 8)
		return 0;
	int dev = (short)a[1], i = dev == 2 ? 0 : dev == 1 ? 1 : dev == 0 ? 2 : -1;
	if (i < 0 || p->bredir[i] < 0)
		return 0;
	FILEPTR *f = &files[p->bredir[i]];
	long c = 0;
	*done = 1;
	switch (fn) {
	case 1:                                 /* Bconstat */
		return f_stat(f, 0) > 0 ? -1 : 0;
	case 2:                                 /* Bconin */
		return f_rw(f, 0, 4, (char *)&c) == 4 ? c : 0;
	case 3:                                 /* Bconout */
		c = (uchar)a[2];
		(void)f_rw(f, 1, 4, (char *)&c);
		return -1;
	default:                                /* Bcostat */
		return f_stat(f, 1) > 0 ? -1 : 0;
	}
}

/* gemdos_init: the built-in devices and the kerinfo tables. */
void ufs_init(void)
{
	dev_add("CONSOLE", &bios_drv, 2, O_TTY);
	dev_add("MODEM1", &bios_drv, 1, O_TTY);
	dev_add("PRN", &bios_drv, 0, 0);
	dev_add("NULL", &bios_drv, -1, 0);
	dev_add("RANDOM", &rnd_drv, 0, 0);
	dev_add("URANDOM", &rnd_drv, 0, 0);
	for (int i = 0; i < NDOSTAB; i++)
		dos_tab[i] = (LongFunc)(dos_thunks + THUNK * i);
	for (int i = 0; i < NBIOSTAB; i++)
		bios_tab[i] = (LongFunc)(bios_thunks + THUNK * i);
	for (int i = 0; i < NPROC; i++)
		procs[i].bredir[0] = procs[i].bredir[1] = procs[i].bredir[2] = -1;
	scopy(procs[0].name, "TOS", sizeof procs[0].name);
}

/* The BIOS trap (arch/pc, arch/hosted): redirected CON, AUX, PRN first. */
long bios_trap(const long *a)
{
	int done;
	long r = ufs_bios(a, &done);
	return done ? r : bios_dispatch(a);
}
