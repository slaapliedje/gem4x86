/* UFSTEST.PRG: the B5c test (TEST.BAT runs it). U:\ (DEV, PIPE, PROC),
 * Fpipe and named pipes, handles inherited by a child, an installed MiNT
 * device driver and the kerinfo it gets, Fselect on it, BIOS redirection
 * with Fforce(-1), Salert. Copies of itself started with Pexec 100 are
 * the other side. Every check prints "UFSTEST ok ..." or "UFSTEST FAIL
 * ..."; the last line counts them. */
#include "tos.h"
#include <tos/bios.h>

#define BOX(a, b, c, d) ((LONG)(a) << 24 | (LONG)(b) << 16 | (LONG)(c) << 8 | (d))
#define FIONREAD  (('F' << 8) | 1)
#define PSETFLAGS (('P' << 8) | 4)
#define PGETFLAGS (('P' << 8) | 5)
#define DEV_INSTALL 0xde02

static int fails, oks;

static void check(int ok, const char *what, long got)
{
	printf("UFSTEST %s %s (%ld)\n", ok ? "ok" : "FAIL", what, got);
	if (ok)
		oks++;
	else
		fails++;
}

static long start(const char *tail)
{
	char t[128];
	t[0] = (char)strlen(tail);
	strcpy(t + 1, tail);
	return Pexec(100, "C:\\UFSTEST.PRG", t, NULL);
}

/* Does Fsfirst(pat) find `name` among its entries? */
static int finds(const char *pat, const char *name, int attr)
{
	struct dta d;
	Fsetdta(&d);
	for (long r = Fsfirst(pat, 0x17); r == 0; r = Fsnext())
		if (!strcmp(d.d_fname, name) && (attr < 0 || d.d_attrib == attr))
			return 1;
	return 0;
}

/* ---- a MiNT device driver, as the AES installs one ---- */

typedef struct fileptr {
	short links;
	unsigned short flags;
	long pos, devinfo;
	struct { void *fs; unsigned short dev, aux; long index; } fc;
	void *dev;
	struct fileptr *next;
} FILEPTR;

typedef struct devdrv {
	long (*open)(FILEPTR *);
	long (*write)(FILEPTR *, char *, long);
	long (*read)(FILEPTR *, char *, long);
	long (*lseek)(FILEPTR *, long, short);
	long (*ioctl)(FILEPTR *, short, void *);
	long (*datime)(FILEPTR *, short *, short);
	long (*close)(FILEPTR *, short);
	long (*select)(FILEPTR *, long, short);
	void (*unselect)(FILEPTR *, long, short);
	long reserved[3];
} DEVDRV;

struct kerinfo {
	short maj_version, min_version;
	unsigned short default_mode;
	short reserved1;
	long (**bios_tab)(long, ...);
	long (**dos_tab)(long, ...);
	void (*drvchng)(short);
	void (*trace)(char *, ...);
	void (*debug)(char *, ...);
	void (*alert)(char *, ...);
	void (*fatal)(char *, ...);
	void *kmalloc, *kfree, *umalloc, *ufree, *strnicmp, *stricmp, *strlwr, *strupr, *sprintf;
	void *millis_time, *unixtim, *dostim, *nap, *sleep, *wake;
	void (*wakeselect)(long);
	void *denyshare, *denylock;
	long res2[9];
};

static struct kerinfo *ki;
static volatile long ut_opens, ut_closes, ut_unsel, ut_ready, ut_sel, ut_openpid, ut_last, ut_dinfo;

static long ut_open(FILEPTR *f) { ut_opens++; ut_dinfo = f->devinfo; ut_openpid = ki->dos_tab[0x10B](0); return 0; }
static long ut_close(FILEPTR *f, short pid) { (void)f; (void)pid; ut_closes++; return 0; }
static long ut_write(FILEPTR *f, char *buf, long n)
{
	(void)f;
	if (n == 4)
		memcpy((void *)&ut_last, buf, 4);
	ut_ready = 1;
	if (ut_sel) {                           /* as the AES's mt_wakeup */
		long p = ut_sel;
		ut_sel = 0;
		ki->wakeselect(p);
	}
	return n;
}
static long ut_read(FILEPTR *f, char *buf, long n)
{
	(void)f;
	for (long i = 0; i < n; i++)
		buf[i] = 0;
	if (n == 4)
		buf[0] = 'R';                   /* the long 'R' */
	return n;
}
static long ut_err(void) { return -1; }
static long ut_ioctl(FILEPTR *f, short mode, void *buf)
{
	(void)f;
	if ((mode & 0xffff) == FIONREAD) {
		*(long *)buf = ut_ready;
		return 0;
	}
	return -32;
}
static long ut_select(FILEPTR *f, long p, short mode)
{
	(void)f;
	if (mode == 0 && !ut_ready) {
		if (!ut_sel)
			ut_sel = p;
		return 0;
	}
	return 1;
}
static void ut_unselect(FILEPTR *f, long p, short mode)
{
	(void)f; (void)mode;
	ut_unsel++;
	if (ut_sel == p)
		ut_sel = 0;
}

static DEVDRV ut_drv = {
	ut_open, ut_write, ut_read, (void *)ut_err, ut_ioctl, (void *)ut_err, ut_close,
	ut_select, ut_unselect, { 0, 0, 0 }
};
static struct { DEVDRV *driver; short dinfo, flags; void *tty; long reserved[4]; } ut_descr = {
	&ut_drv, 77, 0, NULL, { 0, 0, 0, 0 }
};

/* ---- the children ---- */

static int c_client(void)                       /* the other end of U:\PIPE\UTEST */
{
	char buf[8] = { 0 };
	long h = Fopen("U:\\PIPE\\UTEST", 2);
	if (h < 0)
		return 1;
	if (Fwrite((WORD)h, 4, "ping") != 4)
		return 2;
	if (Fread((WORD)h, 4, buf) != 4 || memcmp(buf, "pong", 4))
		return 3;
	Fclose((WORD)h);
	return 0;
}

static int c_hello(void)                        /* stdout is a pipe here */
{
	Cconws("child says hi\r\n");
	return 0;
}

static int c_selwait(void)                      /* sleeps in Fselect on the driver */
{
	long h = Fopen("U:\\DEV\\UTDEV", 0);
	if (h < 0)
		return 9;
	LONG m = 1L << h;
	long r = Fselect(0, &m, NULL, NULL);
	Fclose((WORD)h);
	return r == 1 && m == (1L << h) ? 7 : 8;
}

int main(int argc, char **argv)
{
	if (argc == 2) {
		if (!strcmp(argv[1], "client"))  return c_client();
		if (!strcmp(argv[1], "hello"))   return c_hello();
		if (!strcmp(argv[1], "selwait")) return c_selwait();
		return 99;
	}

	long r, h, pid, w;
	char buf[64];
	int me = (int)Pgetpid();

	/* U:\ and U:\DEV */
	check(finds("U:\\*.*", "DEV", 0x10) && finds("U:\\*.*", "PIPE", 0x10) && finds("U:\\*.*", "PROC", 0x10),
	      "U:\\ has DEV, PIPE and PROC", 0);
	check(finds("U:\\DEV\\*.*", "CONSOLE", -1) && finds("U:\\DEV\\*.*", "NULL", -1), "U:\\DEV has CONSOLE and NULL", 0);
	h = Fopen("U:\\DEV\\NULL", 2);
	check(h >= 6, "Fopen U:\\DEV\\NULL", h);
	check(Fwrite((WORD)h, 5, "12345") == 5 && Fread((WORD)h, 5, buf) == 0, "NULL takes writes, reads nothing", 0);
	check(Fclose((WORD)h) == 0 && Fclose((WORD)h) == -37, "Fclose; then the handle is gone", 0);
	h = Fopen("u:/dev/console", 1);
	check(h >= 0 && Fwrite((WORD)h, 23, "UFSTEST console write\r\n") == 23, "write to u:/dev/console", h);
	Fclose((WORD)h);
	check(Fopen("U:\\DEV\\NOSUCH", 0) == -33, "an unknown device: EFILNF", 0);

	/* U:\PROC */
	char mine[16], x[24], renamed[24];
	snprintf(mine, sizeof mine, "UFSTEST.%03d", me);
	check(finds("U:\\PROC\\*.*", mine, -1), "U:\\PROC lists us as UFSTEST.<pid>", me);
	snprintf(x, sizeof x, "U:\\PROC\\X.%03d", me);
	snprintf(renamed, sizeof renamed, "U:\\PROC\\RENAMED.%03d", me);
	check(Frename(x, renamed) == 0 && finds("U:\\PROC\\*.*", renamed + 8, -1), "Frename renames us", 0);
	h = Fopen(x, 0);
	LONG flags = -1, nflags;
	r = Fcntl((WORD)h, &flags, PGETFLAGS);
	nflags = flags | 0x8000;
	Fcntl((WORD)h, &nflags, PSETFLAGS);
	nflags = 0;
	Fcntl((WORD)h, &nflags, PGETFLAGS);
	check(h >= 0 && r == 0 && flags != -1 && nflags == (flags | 0x8000), "PGETFLAGS/PSETFLAGS on U:\\PROC\\X.<pid>", nflags);
	Fcntl((WORD)h, &flags, PSETFLAGS);
	Fclose((WORD)h);

	/* Fpipe */
	WORD fd[2];
	check(Fpipe(fd) == 0 && fd[0] >= 0 && fd[1] >= 0, "Fpipe", fd[0]);
	check(Fwrite(fd[1], 5, "hello") == 5 && Finstat(fd[0]) == 5, "5 bytes in; Finstat 5", Finstat(fd[0]));
	memset(buf, 0, sizeof buf);
	check(Fread(fd[0], 5, buf) == 5 && !strcmp(buf, "hello"), "and out again", 0);
	check(Fwrite(fd[0], 1, "x") == -36, "the read end cannot write", 0);
	Fclose(fd[1]);
	check(Fread(fd[0], 5, buf) == 0, "EOF once the write end is closed", 0);
	Fclose(fd[0]);

	/* a named pipe and a client: both directions, Fselect, EOF */
	h = Fcreate("U:\\PIPE\\UTEST", 2);      /* FA_SOFTPIPE */
	check(h >= 0 && Fcreate("U:\\PIPE\\UTEST", 2) == -36, "Fcreate U:\\PIPE\\UTEST; twice: EACCDN", h);
	check(finds("U:\\PIPE\\*.*", "UTEST", -1), "U:\\PIPE lists it", 0);
	pid = start("client");
	LONG m = 1L << h;
	r = Fselect(3000, &m, NULL, NULL);
	check(r == 1 && m == (1L << h), "Fselect: the client wrote", r);
	memset(buf, 0, sizeof buf);
	check(Fread((WORD)h, 4, buf) == 4 && !memcmp(buf, "ping", 4), "server reads ping", 0);
	check(Fwrite((WORD)h, 4, "pong") == 4, "server writes pong", 0);
	w = Pwait3(0, NULL);
	check(w == (pid << 16), "the client read pong and ended with 0", w & 0xffff);
	check(Fread((WORD)h, 4, buf) == 0, "EOF: the client is gone", 0);
	Fclose((WORD)h);
	check(!finds("U:\\PIPE\\*.*", "UTEST", -1), "the pipe went with its last handle", 0);

	/* a child's stdout on a pipe: inherited, and EOF when it ends */
	Fpipe(fd);
	long old = Fdup(1);
	Fforce(1, fd[1]);
	pid = start("hello");
	Fforce(1, (WORD)old);
	Fclose((WORD)old);
	Fclose(fd[1]);
	w = Pwait3(0, NULL);
	memset(buf, 0, sizeof buf);
	r = Fread(fd[0], 60, buf);
	check(r == 15 && !strcmp(buf, "child says hi\r\n"), "the child's Cconws came through the pipe", r);
	Fclose(fd[0]);

	/* an installed driver */
	ki = (struct kerinfo *)Dcntl(DEV_INSTALL, "U:\\DEV\\UTDEV", &ut_descr);
	/* The kerinfo is the kernel's: a driver reads it in supervisor mode
	 * (B5e: programs run in ring 3, and the kernel's memory is closed). */
	long ssp = Super(0L);
	int kok = (long)ki > 0 && ki->dos_tab && ki->wakeselect;
	Super(ssp);
	check(kok, "Dcntl(DEV_INSTALL) returns the kerinfo", (long)ki);
	check(finds("U:\\DEV\\*.*", "UTDEV", -1), "U:\\DEV lists it", 0);
	h = Fopen("U:\\DEV\\UTDEV", 2);
	check(h >= 0 && ut_opens == 1 && ut_dinfo == 77, "Fopen calls the driver's open with dinfo", ut_dinfo);
	check(ut_openpid == me, "dos_tab[0x10B] is Pgetpid", ut_openpid);
	m = 1L << h;
	r = Fselect(50, &m, NULL, NULL);
	check(r == 0 && m == 0 && ut_unsel > 0 && !ut_sel, "Fselect: not ready, timeout, unselect", ut_unsel);
	pid = start("selwait");
	Fselect(100, NULL, NULL, NULL);          /* the child is in Fselect now */
	check(ut_sel != 0, "the child waits in the driver's select", ut_sel);
	Fwrite((WORD)h, 4, "go!!");             /* ready, and wakeselect */
	w = Pwait3(0, NULL);
	check((w & 0xffff) == 7, "wakeselect woke it: its Fselect returned the handle", w & 0xffff);

	/* BIOS redirection: Fforce(-1, h) */
	ut_ready = 0;
	check(Fforce(-1, (WORD)h) == 0, "Fforce(-1, driver)", 0);
	Bconout(2, 'Q');
	check(ut_last == 'Q', "Bconout(2) is a 4-byte write to it", ut_last);
	check(Bconstat(2) == -1 && Bconin(2) == 'R', "Bconstat and Bconin go to it too", 0);
	Fforce(-1, 0);
	Fclose((WORD)h);
	check(ut_closes >= 2, "closes reach the driver", ut_closes);

	/* Salert into U:\PIPE\ALERT */
	h = Fopen("U:\\PIPE\\ALERT", 0x202);
	Salert("hello alert");
	r = Finstat((WORD)h);
	memset(buf, 1, sizeof buf);
	check(r == 12 && Fread((WORD)h, r, buf) == 12 && !strcmp(buf, "hello alert"), "Salert writes into U:\\PIPE\\ALERT", r);
	Fclose((WORD)h);

	/* (UTDEV goes when we end: its driver is in our memory) */
	printf("UFSTEST done: %d ok, %d failed\n", oks, fails);
	return fails ? 1 : 0;
}
