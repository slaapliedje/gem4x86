/* DOSTEST.EXE: asks DOS and the BIOS for things and prints the answers. The
 * output must be dostest.txt, which is DOSBox's (tests/dos.sh). 16-bit, for
 * Open Watcom: wcl -bt=dos -ml -0 dostest.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <io.h>
#include <fcntl.h>
#include <direct.h>
#include <process.h>
#include <conio.h>
#include <signal.h>

static union REGS r;
static struct SREGS s;
static int dos(int ax) { r.w.ax = ax; intdosx(&r, &r, &s); return r.w.cflag ? -(int)r.w.ax : (int)r.w.ax; }
static void ptr(void far *p) { s.ds = FP_SEG(p); r.w.dx = FP_OFF(p); }

static volatile int ticks, clicks;
static void (__interrupt __far *old)();
static void __interrupt __far tick(void) { ticks++; _chain_intr(old); }
static void __interrupt __far mine(union INTPACK q) { q.w.ax = q.w.bx + 1; clicks++; }

static void files(void)
{
	int h, h2, n;
	long at;
	char b[64];
	unsigned d, t, a;
	struct find_t f;

	n = mkdir("DTEST");
	h = mkdir("DTEST");
	printf("mkdir %d again %d\n", n, h);
	h = open("DTEST\\A.TXT", O_CREAT | O_TRUNC | O_RDWR | O_BINARY, 0600);
	n = write(h, "hello, world", 12);
	at = lseek(h, 7, 0);
	read(h, b, 5); b[5] = 0;
	printf("wrote %d, at %ld read '%s'\n", n, at, b);
	at = lseek(h, 20, 0);                   /* behind the end */
	write(h, "x", 1);
	printf("size %ld after a gap to %ld\n", filelength(h), at);
	h2 = open("DTEST\\C.TXT", O_CREAT | O_TRUNC | O_RDWR | O_BINARY, 0600);
	for (n = 0; n < 300; n++) write(h2, "a line of thirty characters...", 30);
	lseek(h2, 4000, 0); _dos_write(h2, "", 0, &d); at = filelength(h2);
	lseek(h2, 0, 2); write(h2, "more", 4);
	printf("cut to %ld, then %ld", at, filelength(h2)); close(h2);
	h2 = open("DTEST\\C.TXT", O_CREAT | O_TRUNC | O_RDWR | O_BINARY, 0600);
	printf(", made anew %ld\n", filelength(h2)); close(h2); remove("DTEST\\C.TXT");
	_dos_setftime(h, (1995 - 1980) << 9 | 6 << 5 | 15, 12 << 11 | 30 << 5);
	_dos_getftime(h, &d, &t);
	printf("stamp %04x %04x\n", d, t);
	h2 = dup(h); lseek(h2, 3, 0);
	printf("dup shares the position: %ld\n", tell(h));
	close(h); close(h2);
	r.w.bx = h;
	n = dos(0x3E00);
	printf("closed: %d\n", n);
	ptr("NOSUCH.TXT");
	n = dos(0x3D00);
	ptr("NODIR\\X");
	h = dos(0x3D00);
	printf("open nothing %d, bad path %d\n", n, h);
	printf("rename %d\n", rename("DTEST\\A.TXT", "DTEST\\B.TXT"));
	_dos_setfileattr("DTEST\\B.TXT", _A_RDONLY); _dos_getfileattr("DTEST\\B.TXT", &a);
	printf("attribute %02x, delete %d\n", a & 0x1F, (ptr("DTEST\\B.TXT"), dos(0x4100)));
	_dos_setfileattr("DTEST\\B.TXT", 0);
	for (n = _dos_findfirst("DTEST\\*.*", _A_SUBDIR, &f); !n; n = _dos_findnext(&f))
		printf("  %-12s %02x %ld\n", f.name, f.attrib & 0x1F, f.attrib & 0x10 ? 0L : f.size);
	h = open("DTEST\\B.", O_CREAT | O_RDWR | O_BINARY, 0600); close(h);     /* a dot at the end is none */
	n = open("DTEST\\B", O_RDONLY); printf("a dot at the end: %d", n == h); if (n >= 0) close(n);
	h = open("DTEST\\LONGERNAME.TEXT", O_CREAT | O_RDWR | O_BINARY, 0600); close(h);
	n = open("DTEST\\LONGERNA.TEX", O_RDONLY); printf(", names are cut: %d\n", n == h); if (n >= 0) close(n);
	h = open("DTEST\\SP .TXT", O_CREAT | O_RDWR | O_BINARY, 0600); close(h);
	n = open("DTEST\\SP.TXT", O_RDONLY); printf("a space is none: %d\n", n == h); if (n >= 0) close(n);
	remove("DTEST\\SP.TXT");
	remove("DTEST\\B"); remove("DTEST\\LONGERNA.TEX");
	printf("find ends with %d\n", (r.w.dx = 0, dos(0x4F00)));
	chdir("DTEST"); getcwd(b, 64); printf("cwd %s\n", b + 2);
	printf("remove the current one %d\n", remove("B.TXT"));
	chdir(".."); printf("rmdir %d\n", rmdir("DTEST"));
	h = open("NUL", O_RDWR); n = write(h, "abc", 3);
	h2 = read(h, b, 3);
	printf("NUL: wrote %d read %d\n", n, h2);
	r.w.bx = h; n = dos(0x4400); printf("NUL is a device: %d\n", r.w.dx >> 7 & 1); close(h);
	r.w.bx = 1; n = dos(0x4400); printf("ioctl 0 ok: %d\n", !r.w.cflag);
	ptr("a/b\\..\\c.x"); s.ds = FP_SEG((void far *)"x");
}

static void memory(void)
{
	unsigned a, b, c, most;
	_dos_allocmem(0x100, &a); _dos_allocmem(0x100, &b); _dos_allocmem(0x100, &c);
	printf("blocks lie %x and %x apart\n", b - a, c - b);
	_dos_freemem(b);
	printf("grow into the hole: %d\n", _dos_setblock(0x180, a, &most));
	b = _dos_setblock(0x400, a, &most);
	printf("too much: %d, most %x\n", b, most);
	_dos_freemem(a); _dos_freemem(c);
	printf("all of it: %d\n", _dos_allocmem(0xFFFF, &a));
	printf("free nonsense: %d\n", (s.es = 0x1234, dos(0x4900)));
}

static void interrupts(void)
{
	unsigned long t;
	void (__interrupt __far *u)() = _dos_getvect(0x65);
	_dos_setvect(0x65, (void (__interrupt __far *)())mine);
	r.w.bx = 41; int86(0x65, &r, &r);
	printf("own interrupt: %d, called %d\n", r.w.ax, clicks);
	_dos_setvect(0x65, u);
	old = _dos_getvect(0x1C); _dos_setvect(0x1C, tick);
	r.h.ah = 0; int86(0x1A, &r, &r); t = (unsigned long)r.w.cx << 16 | r.w.dx;
	do { r.h.ah = 0; int86(0x1A, &r, &r); } while (((unsigned long)r.w.cx << 16 | r.w.dx) - t < 9);
	_dos_setvect(0x1C, old);
	printf("timer: %s\n", ticks >= 8 && ticks <= 10 ? "9 ticks, 9 calls" : "wrong");
	_disable(); _enable();
	_asm { pushf
	       pop ax
	       mov word ptr clicks, ax }
	printf("interrupts on: %d\n", clicks >> 9 & 1);
}

static void bios(void)
{
	unsigned char far *v = MK_FP(0xB800, 0);
	unsigned i, sum;
	r.w.ax = 3; int86(0x10, &r, &r);
	r.h.ah = 0x0F; int86(0x10, &r, &r); i = r.w.ax;
	r.h.ah = 2; r.h.bh = 0; r.w.dx = 0x0A14; int86(0x10, &r, &r);
	r.w.ax = 0x0941; r.w.bx = 0x1E; r.w.cx = 3; int86(0x10, &r, &r);
	r.h.ah = 8; r.h.bh = 0; int86(0x10, &r, &r); sum = r.w.ax;
	r.w.ax = 0x0E0A; int86(0x10, &r, &r);
	r.h.ah = 3; r.h.bh = 0; int86(0x10, &r, &r); sum ^= r.w.dx;
	v[160 * 10 + 40] = 'Z';
	r.w.ax = 0x0601; r.h.bh = 0x07; r.w.cx = 0; r.w.dx = 0x184F; int86(0x10, &r, &r);
	i ^= v[160 * 9 + 40] << 8;
	r.w.ax = 3; int86(0x10, &r, &r);
	int86(0x12, &r, &r);
	printf("video %04x %04x, memory %d KB\n", i, sum, r.w.ax);
	r.h.ah = 5; r.w.cx = 0x1E61; int86(0x16, &r, &r);
	r.h.ah = 5; r.w.cx = 0x3B00; int86(0x16, &r, &r);
	printf("keys: %d", kbhit() != 0);
	for (i = 0; i < 3; i++) printf(" %d", getch());
	printf(" %d\n", kbhit() != 0);
}

int main(int argc, char **argv)
{
	unsigned env;
	char far *e;
	int i;
	if (argc > 1 && argv[1][0] == '/')      /* for the test: into a file */
		freopen("OUT.TXT", "w", stdout);
	else if (argc > 1) {
		printf("child of %s: ", argv[1]);
		for (i = 2; i < argc; i++) printf("<%s>", argv[i]);
		printf("\n");
		return argc * 10;
	}
	setbuf(stdout, NULL);
	bios();
	printf("DOS %d, argc %d\n", _osmajor, argc);
	files();
	memory();
	interrupts();
	i = spawnl(P_WAIT, argv[0], "x", "me", "one", "two words", NULL);
	printf("exit code %d\n", i);
	r.w.ax = 0x4D00; intdos(&r, &r);
	printf("no such program: %d\n", spawnl(P_WAIT, "NOSUCH.EXE", "x", NULL));
	e = MK_FP(_psp, 0x80); i = e[0];
	printf("tail %d, ends with %02x, all memory ours %d\n", i, e[1 + i], *(unsigned far *)MK_FP(_psp, 2) >= 0x9FFF);
	{       /* the keyboard's lights: it answers each byte */
		int i, k, a[2];
		_disable();
		for (k = 0; k < 2; k++) {
			outp(0x60, k ? 0 : 0xED);
			for (i = 0; i < 30000 && !(inp(0x64) & 1); i++) ;
			a[k] = i < 30000 ? inp(0x60) : -1;
		}
		_enable();
		printf("keyboard: %02x %02x\n", a[0], a[1]);
	}
	{       /* the picture comes 60 to 75 times a second */
		unsigned long far *t = MK_FP(0x40, 0x6C), t0;
		int i, st = *(int far *)MK_FP(0x40, 0x63) + 6;
		for (t0 = *t; *t == t0; ) ;
		t0 = *t;
		for (i = 0; i < 70; i++) {
			while (!(inp(st) & 8)) ;
			while (inp(st) & 8) ;
		}
		t0 = *t - t0;
		printf("70 pictures take a second: %d\n", t0 >= 15 && t0 <= 23);
	}
	printf("float %.4f\n", 22.0 / 7.0);
	return 0;
}
