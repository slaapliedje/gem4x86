/* B2 self-test: GEMDOS on the B1 BIOS, called the way a program calls it
 * (through the gate), as the root process. Needs tests/mkdisk.sh's disk. */
#include <tos/gemdos.h>
#include <tos/bios.h>
#include <tos/disk.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/arch.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { kprintf("  FAIL " __VA_ARGS__); kputs("\n"); fails++; } } while (0)

#define EFILNF  -33
#define EPTHNF  -34

static UBYTE pat[20000], rd[20000];

static void fill(UBYTE *p, ULONG n, UBYTE seed)
{
	for (ULONG i = 0; i < n; i++)
		p[i] = (UBYTE)(seed + i * 7 + (i >> 8));
}

/* Write n bytes to a new file, read them back, check, return the handle's error. */
static void file_roundtrip(const char *name, ULONG n, UBYTE seed)
{
	fill(pat, n, seed);
	LONG h = Fcreate(name, 0);
	CHECK(h >= 6, "Fcreate %s = %ld", name, h);
	if (h < 0)
		return;
	CHECK(Fwrite(h, n, pat) == (LONG)n, "Fwrite %s", name);
	CHECK(Fclose(h) == 0, "Fclose %s", name);

	h = Fopen(name, 0);
	CHECK(h >= 6, "Fopen %s = %ld", name, h);
	if (h < 0)
		return;
	memset(rd, 0, sizeof rd);
	LONG got = Fread(h, sizeof rd, rd);
	CHECK(got == (LONG)n && !memcmp(rd, pat, n), "read back %s (%ld of %lu bytes)", name, got, n);
	CHECK(Fseek(0, h, 2) == (LONG)n, "Fseek to the end of %s", name);
	CHECK(Fseek(n / 2, h, 0) == (LONG)(n / 2), "Fseek to the middle of %s", name);
	CHECK(Fread(h, 16, rd) == 16 && !memcmp(rd, pat + n / 2, 16), "read in the middle of %s", name);
	CHECK(Fclose(h) == 0, "Fclose %s", name);
}

static bool in_dir(const char *spec, const char *name, ULONG *size)
{
	struct dta d;
	Fsetdta(&d);
	for (LONG r = Fsfirst(spec, 0x10); r == 0; r = Fsnext()) {
		if (!strcmp(d.d_fname, name)) {
			if (size)
				*size = d.d_length;
			return true;
		}
	}
	return false;
}

bool b2_test(bool testdisk);
bool b2_test(bool testdisk)
{
	if (!(Drvmap() & 4)) {
		kputs("  no C: drive: B2 skipped\nB2: SKIP\n");
		return false;
	}
	sv.bootdev = 2;                 /* _bootdev: we boot from C:, as from a hard disk */
	gemdos_init(2);

	LONG v = Sversion();
	/* major in the low byte, minor in the high byte: 0x3000 is 0.30, TOS 4's GEMDOS */
	kprintf("GEMDOS %ld.%02lx\n", v & 0xff, (v >> 8) & 0xff);
	CHECK(v == 0x3000, "Sversion = %04lx", v);
	CHECK(Dgetdrv() == 2, "boot drive is C:");
	if (!testdisk)                  /* somebody's own disk: leave it alone */
		return true;

	/* read a file the image was made with */
	char buf[64];
	LONG h = Fopen("C:\\HELLO.TXT", 0);
	CHECK(h >= 6, "Fopen HELLO.TXT = %ld", h);
	if (h >= 0) {
		LONG n = Fread(h, sizeof buf, buf);
		CHECK(n == 23 && !memcmp(buf, "Hello from TOS/x86 B1d\n", 23), "Fread HELLO.TXT = %ld", n);
		UWORD dt[2] = { 0, 0 };
		CHECK(Fdatime(dt, h, 0) == 0 && dt[1] != 0, "Fdatime date %04x time %04x", dt[1], dt[0]);
		CHECK(Fclose(h) == 0, "Fclose");
	}
	CHECK(Fopen("C:\\NOPE.TXT", 0) == EFILNF, "Fopen of a missing file gives EFILNF");
	CHECK(Fopen("C:\\NODIR\\X.TXT", 0) == EPTHNF, "missing directory gives EPTHNF");

	/* directory search: the public DTA layout */
	ULONG sz = 0;
	CHECK(in_dir("C:\\*.*", "HELLO.TXT", &sz) && sz == 23, "Fsfirst finds HELLO.TXT (%lu bytes)", sz);
	CHECK(in_dir("C:\\*.BIN", "SCRATCH.BIN", &sz) && sz == 4096, "Fsfirst *.BIN finds SCRATCH.BIN");
	CHECK(in_dir("D:\\*.*", "DRIVED.TXT", NULL), "Fsfirst on D: (FAT12)");

	/* write: several clusters on FAT16 C: and on FAT12 D: */
	file_roundtrip("C:\\B2OUT.TXT", 10000, 1);
	file_roundtrip("D:\\B2D.BIN", 20000, 2);
	CHECK(in_dir("C:\\*.*", "B2OUT.TXT", &sz) && sz == 10000, "B2OUT.TXT is listed with its size");

	/* directories and paths */
	CHECK(Dcreate("C:\\B2DIR") == 0, "Dcreate");
	CHECK(Dsetpath("\\B2DIR") == 0, "Dsetpath");
	buf[0] = 0;
	CHECK(Dgetpath(buf, 0) == 0 && !strcmp(buf, "\\B2DIR"), "Dgetpath = \"%s\"", buf);
	h = Fcreate("INSIDE.TXT", 0);
	CHECK(h >= 6 && Fwrite(h, 3, "abc") == 3 && Fclose(h) == 0, "file in a subdirectory");
	CHECK(Dsetpath("\\") == 0, "Dsetpath back to the root");
	CHECK(in_dir("C:\\B2DIR\\*.*", "INSIDE.TXT", &sz) && sz == 3, "Fsfirst in B2DIR");
	CHECK(Ddelete("C:\\B2DIR") != 0, "Ddelete refuses a directory that isn't empty");
	CHECK(Fdelete("C:\\B2DIR\\INSIDE.TXT") == 0, "Fdelete");
	CHECK(Ddelete("C:\\B2DIR") == 0, "Ddelete");
	CHECK(!in_dir("C:\\*.*", "B2DIR", NULL), "B2DIR is gone");

	/* rename (and back: tests/run.sh checks B2OUT.TXT with mtools) */
	CHECK(Frename("C:\\B2OUT.TXT", "C:\\B2REN.TXT") == 0, "Frename");
	CHECK(Fopen("C:\\B2OUT.TXT", 0) == EFILNF, "old name is gone");
	CHECK(Frename("C:\\B2REN.TXT", "C:\\B2OUT.TXT") == 0, "Frename back");

	/* free space: C: has 16343 clusters of one 2 KB record */
	LONG df[4] = { 0, 0, 0, 0 };
	CHECK(Dfree(df, 3) == 0 && df[1] == 16343 && df[2] == 2048 && df[3] == 1,
	      "Dfree C: free %ld total %ld bytes/rec %ld recs/cl %ld", df[0], df[1], df[2], df[3]);

	/* memory */
	LONG big = Malloc(-1);
	CHECK(big > (1L << 20), "Malloc(-1) = %ld", big);
	LONG p = Malloc(100000);
	CHECK(p > 0, "Malloc(100000) = %08lx", (ULONG)p);
	if (p > 0) {
		memset((void *)(uintptr_t)p, 0xAA, 100000);
		CHECK(Mshrink(p, 5000) == 0, "Mshrink");
		CHECK(Mfree(p) == 0, "Mfree");
	}
	CHECK(Malloc(-1) == big, "all memory back (%ld)", Malloc(-1));
	CHECK(Mfree((void *)0x1234) != 0, "Mfree of a bad block fails");

	CHECK(Tgetdate() != 0, "Tgetdate");

#ifndef B2_NO_PROGRAMS                  /* gem4pi until it has native programs (its step 3) */
	/* x86 programs: Pexec loads and relocates a PRG and returns its Pterm code */
	extern bool con_tee;
	bool tee = con_tee;
	con_tee = true;                     /* tests/run.sh reads the programs' output */
	LONG before = Malloc(-1);
	LONG rc = Pexec(0, "C:\\HELLO.PRG", "\011one \"two\"", NULL);
	CHECK(rc == 42, "Pexec HELLO.PRG = %ld", rc);
	CHECK(Malloc(-1) == before, "the child's memory is free again");
	/* Pterm's code is a 16-bit unsigned value in TOS 4's GEMDOS: -1 arrives as 0xFFFF */
	rc = Pexec(0, "C:\\HELLO.PRG", "\007exit -1", NULL);
	CHECK(rc == 0xFFFF, "Pterm(-1) gives the parent %ld, as on the Falcon (65535)", rc);
	CHECK(Pexec(0, "C:\\HELLO.TXT", "", NULL) == -66, "Pexec of a text file gives EPLFMT");
	CHECK(Pexec(0, "C:\\NOPE.PRG", "", NULL) == EFILNF, "Pexec of a missing file gives EFILNF");

	/* Pexec 3 (load, don't go) then 4 (go) */
	LONG bp = Pexec(3, "C:\\HELLO.PRG", "\005mode3", NULL);
	CHECK(bp > 0, "Pexec 3 = %08lx", (ULONG)bp);
	if (bp > 0) {
		const struct basepage *b = (const struct basepage *)(uintptr_t)bp;
		CHECK(b->p_tbase == (char *)(uintptr_t)bp + 256 && b->p_tlen > 0, "basepage of a loaded program");
		CHECK(Pexec(4, NULL, (const char *)b, NULL) == 42, "Pexec 4 runs it");
		Mfree(b->p_env);
		Mfree(b);
	}
	CHECK(Malloc(-1) == before, "memory back after Pexec 3/4 (%ld vs %ld)", Malloc(-1), before);

	/* the shell runs a script: B2's "a command shell runs" */
	rc = Pexec(0, "C:\\SHELL.PRG", "\010TEST.BAT", NULL);
	CHECK(rc == 7, "SHELL.PRG TEST.BAT = %ld", rc);
	CHECK(Malloc(-1) == before, "memory back after the shell");
	con_tee = tee;
#else
	CHECK(Pexec(0, "C:\\HELLO.TXT", "", NULL) == -66, "Pexec of a text file gives EPLFMT");
	CHECK(Pexec(0, "C:\\NOPE.PRG", "", NULL) == EFILNF, "Pexec of a missing file gives EFILNF");
	kputs("  no programs here yet: Pexec of them skipped\n");
#endif

	if (fails) {
		kprintf("B2: FAIL (%d)\n", fails);
		arch_exit(1);
	}
	kputs("B2: OK\n");
	return true;
}
