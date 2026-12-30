/* LIBCTEST.PRG: the B6 test of the SDK's C library (mintlib for gem4x86).
 * Built with build/sdk (crt0.o, libc.a) rather than apps/lib, it checks what
 * ported programs lean on: formatted output with floating point, strtod,
 * malloc, stdio files, directories, stat, time, setjmp, qsort, cookies and
 * the command line, and that each process keeps its own FPU registers.
 * TEST.BAT runs it as LIBCTEST one two. Every check prints "LIBCTEST ok ..."
 * or "LIBCTEST FAIL ..."; the last line counts them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <time.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <mint/osbind.h>
#include <mint/cookie.h>
#include <mint/mintbind.h>
#include <mint/ssystem.h>

static int fails, oks;

static void check(int ok, const char *what, const char *got)
{
	printf("LIBCTEST %s %s [%s]\n", ok ? "ok" : "FAIL", what, got);
	if (ok)
		oks++;
	else
		fails++;
}

static void check_str(const char *what, const char *got, const char *want)
{
	check(strcmp(got, want) == 0, what, got);
}

static int cmp_int(const void *a, const void *b)
{
	return *(const int *)a - *(const int *)b;
}

static jmp_buf jb;

static void jump(int v)
{
	longjmp(jb, v);
}

/* The FPU test: a loop long enough for the timer to switch processes in the
 * middle of it, with its values in FPU (x87) or SSE (x32) registers. The
 * parent runs it alone, then again while a child (LIBCTEST fpu) runs the same
 * kind of loop with the FPU rounding toward zero: both runs must give the same
 * bits, which they cannot if a switch leaks one process's registers or
 * control word into the other. */
static double fpu_work(double x, long n)
{
	for (long i = 0; i < n; i++)
		x = x * 1.0000001 + 0.3333333;
	return x;
}

static void round_toward_zero(void)
{
#if defined(__arm__)
	unsigned int fpscr;                     /* FPSCR: RMode (bits 23-22) 3 = toward zero */
	__asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
	fpscr |= 3u << 22;
	__asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#elif defined(__x86_64__)
	unsigned int csr = 0x1F80 | 0x6000;     /* MXCSR: all masked, RC = toward zero */
	__asm__ volatile("ldmxcsr %0" : : "m"(csr));
#else
	unsigned short cw = 0x037F | 0x0C00;    /* FCW: all masked, RC = toward zero */
	__asm__ volatile("fldcw %0" : : "m"(cw));
#endif
}

#define FPU_N 500000L

/* The system variables at their 68000 addresses, read as old programs do:
 * in supervisor mode, through Supexec. */
static long lm_cookies, lm_hz1, lm_hz2;
static int lm_bootdev;
static long read_lowmem(void)
{
	lm_cookies = *(volatile long *)0x5A0;
	lm_bootdev = *(volatile short *)0x446;
	lm_hz1 = *(volatile long *)0x4BA;
	while (*(volatile long *)0x4BA == lm_hz1)
		;
	lm_hz2 = *(volatile long *)0x4BA;
	return 0;
}

/* Floating point that the compiler cannot fold: the values come through
 * volatile, so the FPU (x87 on i386, SSE on x32) does the work at run time. */
static volatile double two = 2.0, three = 3.0;

int main(int argc, char **argv)
{
	char buf[256];

	if (argc > 1 && strcmp(argv[1], "fpu") == 0) {
		round_toward_zero();
		volatile double r = fpu_work(1.0, 3 * FPU_N);
		(void)r;
		return 0;
	}

	/* the command line */
	snprintf(buf, sizeof buf, "%d %s %s", argc, argc > 1 ? argv[1] : "-", argc > 2 ? argv[2] : "-");
	check_str("argv", buf, "3 one two");

	/* integers */
	snprintf(buf, sizeof buf, "%d %u %x %ld %lld %05d|%-4s|", -42, 42u, 0xbeefu, -100000L,
		 -1234567890123LL, 7, "ab");
	check_str("printf integers", buf, "-42 42 beef -100000 -1234567890123 00007|ab  |");

	/* floating point: printf_fp, strtod, the FPU */
	snprintf(buf, sizeof buf, "%.3f %g %e", two / three, two * 1e10, 1.0 / three);
	check_str("printf floating point", buf, "0.667 2e+10 3.333333e-01");
	double d = strtod("2.5e3x", NULL);
	snprintf(buf, sizeof buf, "%.1f", d);
	check_str("strtod", buf, "2500.0");
	int i1 = 0;
	float f1 = 0;
	char w[16] = "";
	int n = sscanf("17 4.25 word", "%d %f %15s", &i1, &f1, w);
	snprintf(buf, sizeof buf, "%d %d %.2f %s", n, i1, (double)f1, w);
	check_str("sscanf", buf, "3 17 4.25 word");

	/* malloc */
	char *small = malloc(10), *big = malloc(300000);
	int ok = small && big;
	if (ok) {
		memset(big, 0x5a, 300000);
		strcpy(small, "malloc");
		small = realloc(small, 5000);
		ok = small && strcmp(small, "malloc") == 0 && big[299999] == 0x5a;
		free(small);
		free(big);
	}
	check(ok, "malloc, realloc, free", ok ? "300000 bytes" : "NULL");

	/* stdio files */
	FILE *f = fopen("C:\\LIBCTEST.TMP", "w");
	if (f) {
		fprintf(f, "line %d\nsecond line\n", 1);
		fclose(f);
	}
	buf[0] = 0;
	f = fopen("C:\\LIBCTEST.TMP", "r");
	if (f) {
		char l1[32] = "", l2[32] = "";
		if (fgets(l1, sizeof l1, f) && fgets(l2, sizeof l2, f))
			snprintf(buf, sizeof buf, "%s%s", l1, l2);
		fclose(f);
	}
	check(strcmp(buf, "line 1\nsecond line\n") == 0, "fopen, fprintf, fgets", f ? "read back" : strerror(errno));
	check(remove("C:\\LIBCTEST.TMP") == 0, "remove", "C:\\LIBCTEST.TMP");

	/* stat and directories */
	struct stat st;
	int r = stat("C:\\HELLO.TXT", &st);
	snprintf(buf, sizeof buf, "%d %ld", r, (long)st.st_size);
	check_str("stat", buf, "0 23");
	DIR *dir = opendir("C:\\");
	int found = 0, entries = 0;
	if (dir) {
		struct dirent *e;
		while ((e = readdir(dir)) != NULL) {
			entries++;
			if (strcasecmp(e->d_name, "HELLO.TXT") == 0)
				found = 1;
		}
		closedir(dir);
	}
	snprintf(buf, sizeof buf, "%d entries", entries);
	check(found, "opendir, readdir", dir ? buf : strerror(errno));

	/* time */
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	snprintf(buf, sizeof buf, "%ld %d", (long)t, tm ? tm->tm_year + 1900 : 0);
	check(t > 946684800L && tm && tm->tm_year >= 100, "time, localtime", buf);

	/* setjmp, longjmp */
	volatile int stage = 0;
	int v = setjmp(jb);
	if (v == 0) {
		stage = 1;
		jump(7);
	}
	snprintf(buf, sizeof buf, "%d %d", v, stage);
	check_str("setjmp, longjmp", buf, "7 1");

	/* qsort */
	int a[8] = { 5, 3, 9, 1, 7, 2, 8, 0 };
	qsort(a, 8, sizeof a[0], cmp_int);
	snprintf(buf, sizeof buf, "%d%d%d%d%d%d%d%d", a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
	check_str("qsort", buf, "01235789");

	/* cookies (through Ssystem): _MCH is always there, MiNT only when the
	 * kernel was booted with "mint" */
	long mint = 0, mch = 0;
	int c1 = Getcookie(C_MiNT, &mint), c2 = Getcookie(C__MCH, &mch);
	snprintf(buf, sizeof buf, "_MCH %lx, MiNT %s %lx", mch, c1 == C_FOUND ? "found" : "not found", mint);
#ifdef __arm__
	check(c2 == C_FOUND && mch == 0x00090000L, "Getcookie", buf);     /* MCH_PI */
#else
	check(c2 == C_FOUND && mch == 0x00080000L, "Getcookie", buf);     /* MCH_PC */
#endif

	/* Whole sectors read into an odd address: GEMDOS hands the caller's
	 * buffer to the disk driver as it is (SCRATCH.BIN is 4 KB of zeros
	 * until TEST.BAT's earlier steps; any content will do) */
	{
		static char odd[4096 + 2];
		long fh = Fopen("C:\\SCRATCH.BIN", 0), got = fh < 0 ? fh : Fread((short)fh, 4096, odd + 1);
		if (fh >= 0)
			Fclose((short)fh);
		snprintf(buf, sizeof buf, "%ld bytes at %p", got, (void *)(odd + 1));
		check(got == 4096, "Fread of whole sectors to an odd address", buf);
	}

	/* Low memory as on the Atari: the same cookie jar Ssystem reports, the
	 * boot drive C:, and a 200 Hz counter that moves */
#if defined(__arm__)
	if (0) {                                /* ARM has no hosted kernel */
#else
	unsigned short cs;
	__asm__("mov %%cs, %0" : "=r"(cs));
	if ((cs & 3) == 3 && Super(1L) == -1) {
#endif
		/* hosted: a Linux process, which has no address 0x400 */
	} else {
		Supexec(read_lowmem);
		long jar = Ssystem(S_GETLVAL, 0x5A0, 0);
		snprintf(buf, sizeof buf, "_p_cookies %lx (Ssystem %lx) _bootdev %d _hz_200 %ld then %ld",
			 lm_cookies, jar, lm_bootdev, lm_hz1, lm_hz2);
		check(lm_cookies == jar && jar != 0 && lm_bootdev == 2 && lm_hz2 > lm_hz1,
		      "system variables in low memory", buf);
	}

	/* FPU registers per process */
	volatile double alone = fpu_work(1.0, FPU_N);
	long pid = Pexec(100, "C:\\LIBCTEST.PRG", "\003fpu", NULL);
	volatile double shared = fpu_work(1.0, FPU_N);
	long ended = pid > 0 ? Pwaitpid((short)pid, 0, NULL) : pid;
	snprintf(buf, sizeof buf, "%.17g %.17g, child %ld ended %ld", alone, shared, pid, ended & 0xFFFF);
	check(pid > 0 && (ended & 0xFFFF) == 0 && memcmp((const void *)&alone, (const void *)&shared, sizeof alone) == 0,
	      "FPU registers per process", buf);

	printf("LIBCTEST done: %d ok, %d failed\n", oks, fails);
	return fails ? 1 : 0;
}
