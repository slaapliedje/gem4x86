/*
 * T68K.TOS: a 68000 program that checks TOS from the program's side, built
 * with m68k-atari-mint-gcc and run unmodified on gem4x86 (tests/m68k.sh) and
 * on a real 68k TOS (Hatari) for comparison. Every line must say ok.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include <mint/basepage.h>
#include <mint/cookie.h>

static int bad, n;
static void check(int ok, const char *what)
{
	n++;
	if (!ok)
		bad++;
	(void)Cconws(ok ? "ok   " : "FAIL ");
	(void)Cconws(what);
	(void)Cconws("\r\n");
}

typedef struct { char res[21]; unsigned char attr; unsigned short time, date; unsigned long len; char name[14]; } MYDTA;

static volatile long hz;
static long rd_hz(void) { hz = *(volatile long *)0x4BA; return 0x12345678L; }
static long rd_sysbase(void) { return *(unsigned short *)(*(long *)0x4F2 + 2); }

/* trap #1 hooked the usual way (XBRA): counts Cconws calls, passes them on */
long trap_count;
extern long old_trap1;
void new_trap1(void);
__asm__(
"	.text\n"
"	.ascii	\"XBRAT68K\"\n"
"	.globl	_old_trap1\n"
"_old_trap1:	.long	0\n"
"	.globl	_new_trap1\n"
"_new_trap1:\n"
"	addq.l	#1,_trap_count\n"
"	move.l	_old_trap1,-(%sp)\n"
"	rts\n");

/* a bus error caught by the program's own handler */
long berr_hit;
short probe(void);
__asm__(
"	.globl	_probe\n"
"_probe:	move.l	8.w,-(%sp)\n"
"	move.l	%sp,%a1\n"
"	move.l	#1f,8.w\n"
"	moveq	#0,%d0\n"
"	tst.b	0xffff8e21.w\n"
"	bra.s	2f\n"
"1:	move.l	%a1,%sp\n"
"	moveq	#1,%d0\n"
"2:	move.l	(%sp)+,8.w\n"
"	rts\n");
static long do_probe(void) { return probe() & 0xffff; }

static unsigned short get_sr(void)
{
	unsigned short v;
	__asm__ volatile("move.w %%sr,%0" : "=d"(v));
	return v;
}

static volatile long sig_got;
static void on_usr1(long sig) { sig_got = sig * 1000 + 1; }

int main(int argc, char **argv)
{
	MYDTA d;
	long v, ssp;
	unsigned long f[4];
	short t[2], t2[2];
	int h;
	char buf[64], big[600];

	if (argc == 3 && !strcmp(argv[1], "child"))
		return atoi(argv[2]);

	check(argc == 3 && !strcmp(argv[1], "one") && !strcmp(argv[2], "two"), "arguments");
	check(_base->p_tbase == (char *)_base + 256 && _base->p_dbase == _base->p_tbase + _base->p_tlen, "basepage");

	/* files */
	h = Fcreate("T68K.DAT", 0);
	for (int i = 0; i < 600; i++)
		big[i] = (char)(i * 7);
	check(h >= 6 && Fwrite(h, 600L, big) == 600, "Fcreate, Fwrite");
	t[0] = 0x6B2D; t[1] = 0x2A95;           /* 13:25:26, 21.4.2001 */
	(void)Fdatime((void *)t, h, 1);
	(void)Fclose(h);
	h = Fopen("T68K.DAT", 0);
	memset(t2, 0, 4);
	(void)Fdatime((void *)t2, h, 0);
	check(t2[0] == t[0] && t2[1] == t[1], "Fdatime sets and reads");
	memset(buf, 0, sizeof buf);
	check(Fseek(300L, h, 0) == 300 && Fread(h, 10L, buf) == 10 && !memcmp(buf, big + 300, 10), "Fseek, Fread");
	(void)Fclose(h);
	void *old = (void *)Fgetdta();
	check(old == (void *)_base->p_cmdlin, "Fgetdta: the basepage's");
	Fsetdta((void *)&d);
	check(Fsfirst("T68K.D*", 0) == 0 && d.len == 600 && !strcmp(d.name, "T68K.DAT"), "Fsfirst: name and length");
	check((short)d.time == t[0] && (short)d.date == t[1], "Fsfirst: time and date");
	check(Fsnext() == -49, "Fsnext: no more");
	Fsetdta(old);
	check(Fdelete("T68K.DAT") == 0 && Fopen("T68K.DAT", 0) == -33, "Fdelete");
	check(Dfree((void *)f, 0) == 0 && f[2] >= 512 && f[2] <= 8192 && !(f[2] & 511) && f[3] >= 1 && f[3] <= 64 && f[0] <= f[1], "Dfree");

	/* memory */
	char *m = (char *)Malloc(10000L);
	check(m && !((long)m & 1) && Mshrink(m, 5000L) == 0 && Mfree(m) == 0, "Malloc, Mshrink, Mfree");
	check((long)Malloc(-1L) > 100000L, "Malloc(-1)");

	/* supervisor mode and system variables */
	check(Super(1L) == 0, "user mode at the start");
	check(Supexec(rd_hz) == 0x12345678L && hz > 0, "Supexec returns d0");
	long h1 = hz;
	for (v = 0; v < 2000000 && hz < h1 + 4; v++)
		(void)Supexec(rd_hz);
	check(hz >= h1 + 4, "_hz_200 runs");
	ssp = Super(0L);
	check(Super(1L) == -1 && (get_sr() & 0x2000), "Super(0)");
	Super((void *)ssp);
	check(Super(1L) == 0, "back to user mode");
	check((get_sr() & 0x2000) == 0, "move sr,d0 in user mode");
	v = Supexec(rd_sysbase);
	check(v >= 0x100 && v < 0x600, "os_version in the OS header");
	v = 0;
	check(Getcookie(C__CPU, &v) == 0 && v >= 0 && v <= 60 && v % 10 == 0, "_CPU cookie");

	/* the program's own vectors */
	old_trap1 = (long)Setexc(33, -1L);
	(void)Setexc(33, new_trap1);
	(void)Cconws("");
	(void)Sversion();
	(void)Setexc(33, old_trap1);
	check(trap_count == 2, "trap #1 hooked with XBRA");
	check(Supexec(do_probe) == 1, "bus error handler catches a missing chip");

	/* BIOS and XBIOS */
	unsigned short *bpb = (unsigned short *)Getbpb(2);
	check(bpb && bpb[0] >= 512 && !(bpb[0] & 511) && bpb[2] == bpb[0] * bpb[1], "Getbpb(C:)");
	unsigned char *sec = (unsigned char *)Malloc(8192L);
	check(Rwabs(0, sec, 1, 0, 2) == 0 && sec[510] == 0x55 && sec[511] == 0xAA, "Rwabs reads the boot sector");
	check((Drvmap() & 4) != 0 && Dgetdrv() == 2, "Drvmap, Dgetdrv");
	char **kt = (char **)Keytbl(-1L, -1L, -1L);
	check(kt[0][0x1E] == 'a' && kt[1][0x1E] == 'A' && kt[0][0x39] == ' ', "Keytbl");
	check(Random() != Random(), "Random");
	check(Bconstat(2) == 0, "Bconstat");

	/* MiNT's signals, where the system has them (plain TOS answers EINVFN) */
	v = Psignal(29, on_usr1);
	if (v == -32)
		check(1, "Psignal: not in this TOS");
	else {
		register long keep = 0x13579BDFL;
		__asm__ volatile("" : "+d"(keep));
		(void)Pkill(Pgetpid(), 29);
		for (v = 0; v < 100000 && !sig_got; v++)
			__asm__ volatile("" : "+d"(keep));
		check(sig_got == 29001 && keep == 0x13579BDFL, "Psignal: the handler runs and returns");
		check((long)Psignal(29, 0L) == (long)on_usr1, "Psignal returns the old handler");
	}

	/* programs */
	check(Pexec(0, "T68K.TOS", "\010child 23", 0L) == 23, "Pexec 0: a 68k child's code");
	v = (long)Pexec(3, "T68K.TOS", "\011child 300", 0L);
	check(v > 0 && *(long *)v == v && *(short *)(((BASEPAGE *)v)->p_tbase) != 0, "Pexec 3: loaded");
	check(v > 0 && Pexec(4, 0L, v, 0L) == 300, "Pexec 4: runs it");
	check(Pexec(0, "NOPE.TOS", "", 0L) == -33, "Pexec: no such file");

	sprintf(buf, "T68K: %d checks, %d failed\r\n", n, bad);
	(void)Cconws(buf);
	return bad ? 1 : 0;
}
