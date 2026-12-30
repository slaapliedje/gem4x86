/* gem4x86 core entry point. Each milestone adds a self-test; tests/run.sh waits
 * for the "<milestone>: OK" lines. Boot words: "exit" leaves QEMU at the end,
 * "ub" and "fault" deliberately trip the exception reporting. */
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/bios.h>
#include <tos/vdi.h>
#include <tos/fb.h>
#include <tos/panic.h>
#include <tos/console.h>
#include <tos/cookie.h>
#include <tos/disk.h>
#include <tos/kstring.h>
#ifdef FREE
#define FREE_GEM true                   /* XGEM always runs with several programs */
#else
#define FREE_GEM false
#endif
#include <tos/gemdos.h>
#include <tos/aes.h>

unsigned long blob_move;                /* bdos/exec.c */


bool b2_test(bool testdisk);    /* true when GEMDOS is up */
extern bool start_watch;
bool start_watch;               /* boot word "watch" (cpu.c) */

/* A failed check ends a test's run. A PC goes on: one tick lost in a busy virtual machine is no reason not to start. */
static void stop_in_tests(void)
{
	if (cmdline_has("tee") || cmdline_has("exit"))
		arch_exit(1);
}

static int selftest(void)
{
	int fails = 0;

	if (be16(0x1234) != 0x3412) {
		kputs("  FAIL be16\n");
		fails++;
	}
	if (be32(0x12345678u) != 0x78563412u) {
		kputs("  FAIL be32\n");
		fails++;
	}
	/* The classic 16-bit int trap: a WORD that overflows wraps, an int does not. */
	WORD w = 0x7fff;
	w = (WORD)(w + 1);
	if (w != -32768) {
		kputs("  FAIL WORD wrap\n");
		fails++;
	}
	return fails;
}

static int ticks_seen;
static void count_ticks(WORD ms)
{
	if (ms == 20)
		ticks_seen++;
}

static int deliberate_ub(int x)
{
	int big = 0x7fffffff;
	return big + x;                 /* signed overflow when x > 0 */
}

/* B1a: interrupts, the 200 Hz tick, etv_timer via Setexc, the BIOS/XBIOS gates. */
static void b1a_test(void)
{
	int fails = 0;

	void *old = Setexc(SETEXC_SYSBASE + ETV_TIMER, count_ticks);
	if (Setexc(SETEXC_SYSBASE + ETV_TIMER, -1) != (void *)count_ticks) {
		kputs("  FAIL Setexc read-back\n");
		fails++;
	}
	arch_irq_on();
	ULONG t0 = sv.hz_200;
	while (sv.hz_200 - t0 < 100)    /* half a second */
		__asm__ volatile("" ::: "memory");
	Setexc(SETEXC_SYSBASE + ETV_TIMER, old);
	kprintf("timer  : 100 ticks, etv_timer called %d times\n", ticks_seen);
	if (ticks_seen < 24 || ticks_seen > 26) {
		kputs("  FAIL etv_timer rate (want 25 per 100 ticks)\n");
		fails++;
	}
	if (Tickcal() != 20) {
		kputs("  FAIL Tickcal\n");
		fails++;
	}
	LONG r1 = xbios(X_RANDOM), r2 = xbios(X_RANDOM);
	if (r1 == r2 || (r1 & ~0xffffffL) || (r2 & ~0xffffffL)) {
		kputs("  FAIL Random\n");
		fails++;
	}
	if (bios(99) != -32) {
		kputs("  FAIL unknown BIOS function should give EINVFN\n");
		fails++;
	}
	if (cmdline_has("ub"))
		kprintf("ub     : %d\n", deliberate_ub((int)(sv.hz_200 | 1)));
	if (cmdline_has("fault"))
#if defined(__i386__) || defined(__x86_64__)
		__asm__ volatile("xor %%ecx, %%ecx\n\tdiv %%ecx" ::: "eax", "ecx", "edx");  /* #DE */
#else
		__builtin_trap();       /* an undefined instruction (ARM divides by zero without a fault) */
#endif
	if (fails) {
		kprintf("B1a: FAIL (%d)\n", fails);
		stop_in_tests();
		return;
	}
	kputs("B1a: OK\n");
}

static void con_puts(const char *p)
{
	while (*p)
		Bconout(DEV_CON, (UBYTE)*p++);
}

static int b1b_fails;
#define CHECK(cond, ...) do { if (!(cond)) { kprintf("  FAIL " __VA_ARGS__); kputs("\n"); b1b_fails++; } } while (0)

static void drain(void)
{
	while (Bconstat(DEV_CON))
		(void)Bconin(DEV_CON);
}

/* Feed IKBD codes, expect one key long (0 = expect none). */
static void key_case(const char *name, const UBYTE *codes, int n, LONG want)
{
	drain();
	for (int i = 0; i < n; i++)
		kbd_scancode(codes[i]);
	LONG got = Bconstat(DEV_CON) ? Bconin(DEV_CON) : 0;
	CHECK(got == want, "key %s: got %08lx want %08lx", name, got, want);
	drain();
}
#define KEYS(name, want, ...) do { static const UBYTE c_[] = { __VA_ARGS__ }; key_case(name, c_, sizeof c_, want); } while (0)

/* B1b: VT52 console, keyboard translation (Bconin). */
static void b1b_test(void)
{
	int x, y, cols, rows;

	/* VT52 */
	con_puts("\033E\033wHello");
	CHECK(vt52_peek(0, 0) == 'H' && vt52_peek(4, 0) == 'o', "VT52 text at home");
	con_puts("\033Y\042\045X");                  /* row 2, column 5 */
	CHECK(vt52_peek(5, 2) == 'X', "ESC Y");
	con_puts("\033Y\177\177");                   /* row and column 95, clamped */
	vt52_where(&x, &y, &cols, &rows);
	CHECK(x == (cols > 95 ? 95 : cols - 1) && y == (rows > 95 ? 95 : rows - 1),
	      "ESC Y clamps (%d,%d)", x, y);
	con_puts("\033Y\040\040\033B\033B\033C\033C\033C\033C\033C\033K");
	CHECK(vt52_peek(5, 2) == ' ', "ESC K erases from the cursor");
	con_puts("\033Y\041\040AB\033Y\041\040\033L");
	CHECK(vt52_peek(0, 2) == 'A' && vt52_peek(0, 1) == ' ', "ESC L inserts a line");
	con_puts("\033M");
	CHECK(vt52_peek(0, 1) == 'A', "ESC M deletes a line");
	/* no wrap (the boot state): the last column is overwritten */
	con_puts("\033Y\043\040");
	for (int i = 0; i < cols + 2; i++)
		Bconout(DEV_CON, '0' + i % 10);
	vt52_where(&x, &y, &cols, &rows);
	CHECK(y == 3 && x == cols - 1, "no wrap by default");
	con_puts("\033v\033Y\044\040");             /* wrap on */
	for (int i = 0; i < cols + 2; i++)
		Bconout(DEV_CON, 'w');
	vt52_where(&x, &y, &cols, &rows);
	CHECK(y == 5 && x == 2, "ESC v wraps (%d,%d)", x, y);
	con_puts("\033w\033j\033Y\050\050\033k");
	vt52_where(&x, &y, &cols, &rows);
	CHECK(y == 5 && x == 2, "ESC j / ESC k");
	Bconout(DEV_RAW, 27);
	CHECK(vt52_peek(2, 5) == 27, "RAWCON prints ESC as a glyph");
	con_puts("\033E");

	/* Keyboard: the American layout */
	KEYS("a", 0x001E0061, 0x1E, 0x9E);
	KEYS("shift-a", 0x001E0041, 0x2A, 0x1E, 0x9E, 0xAA);
	KEYS("caps a", 0x001E0041, 0x3A, 0xBA, 0x1E, 0x9E, 0x3A, 0xBA);
	KEYS("ctrl-c", 0x002E0003, 0x1D, 0x2E, 0xAE, 0x9D);
	KEYS("ctrl-return", 0x001C000A, 0x1D, 0x1C, 0x9C, 0x9D);
	KEYS("alt-1", 0x00780000, 0x38, 0x02, 0x82, 0xB8);
	KEYS("alt-x", 0x002D0000, 0x38, 0x2D, 0xAD, 0xB8);
	KEYS("shift-F1", 0x00540000, 0x2A, 0x3B, 0xBB, 0xAA);
	KEYS("ctrl-left", 0x00730000, 0x1D, 0x4B, 0xCB, 0x9D);
	KEYS("ctrl-clrhome", 0x00770000, 0x1D, 0x47, 0xC7, 0x9D);
	KEYS("ctrl-6", 0x0007001E, 0x1D, 0x07, 0x87, 0x9D);
	KEYS("alt-kp 6 5", 0x00000041, 0x38, 0x6C, 0xEC, 0x6B, 0xEB, 0xB8);
	KEYS("kp enter", 0x0072000D, 0x72, 0xF2);
	KEYS("help", 0x00620000, 0x62, 0xE2);
	KEYS("alt-help (dump, no key)", 0, 0x38, 0x62, 0xE2, 0xB8);
	sv.conterm |= 8;
	KEYS("kbshift in Bconin", 0x021E0041, 0x2A, 0x1E, 0x9E, 0xAA);
	sv.conterm &= (UBYTE)~8;
	CHECK(Kbshift(-1) == 0, "all modifiers released");
	/* other layouts: Y and Z, AltGr, dead keys; AltGr is an Alt on the American one */
	kbd_init("de");
	KEYS("de z", 0x0015007A, 0x15, 0x95);
	KEYS("de @", 0x00100040, 0x74, 0x10, 0x90, 0xF4);
	KEYS("de <", 0x0060003C, 0x60, 0xE0);
	KEYS("de euro", 0x001200EE, 0x74, 0x12, 0x92, 0xF4);
	KEYS("de ^ a", 0x001E0083, 0x29, 0xA9, 0x1E, 0x9E);
	KEYS("de ^ space", 0x0039005E, 0x29, 0xA9, 0x39, 0xB9);
	KEYS("de caps 1", 0x00020031, 0x3A, 0xBA, 0x02, 0x82, 0x3A, 0xBA);
	KEYS("de caps \"o", 0x00270099, 0x3A, 0xBA, 0x27, 0xA7, 0x3A, 0xBA);
	kbd_init("fr");
	KEYS("fr a", 0x00100061, 0x10, 0x90);
	KEYS("fr 1", 0x00020031, 0x2A, 0x02, 0x82, 0xAA);
	KEYS("fr e acute", 0x00030082, 0x03, 0x83);
	kbd_init("us");
	KEYS("right alt-1", 0x00780000, 0x74, 0x02, 0x82, 0xF4);
	kbd_init(NULL);
	/* repeat: 15 x 20 ms before the first, then every 2 x 20 ms */
	drain();
	kbd_scancode(0x1E);
	ULONG t0 = sv.hz_200;
	while (sv.hz_200 - t0 < 100)
		arch_idle();
	kbd_scancode(0x9E);
	int n = 0;
	while (Bconstat(DEV_CON)) {
		(void)Bconin(DEV_CON);
		n++;
	}
	CHECK(n >= 5 && n <= 7, "key repeat: %d keys in 0.5 s, want 6", n);

	if (b1b_fails) {
		kprintf("B1b: FAIL (%d)\n", b1b_fails);
		stop_in_tests();
		return;
	}
	kputs("B1b: OK\n");

	if (cmdline_has("keys")) {              /* real PS/2 keys, sent by tests/run.sh */
		kputs("KEYS?\n");
		for (int i = 0; i < 4; i++)
			kprintf("key %d: %08lx\n", i, Bconin(DEV_CON));
		kputs("KEYS: done\n");
	}
}

/* B1c: memory map, Getmpb, cookie jar, the clock. */
static void b1c_test(void)
{
	int fails = 0;
	struct mpb mpb;

	Getmpb(&mpb);
	const struct md *md = mpb.mp_mfl;
	kprintf("memory : TPA %08lx-%08lx (%lu KB), phystop %08lx\n",
		sv.membot, sv.memtop, (sv.memtop - sv.membot) / 1024, sv.phystop);
	if (!md || md->m_link || mpb.mp_mal || (ULONG)md->m_start != sv.membot ||
	    (ULONG)md->m_length != sv.memtop - sv.membot || md->m_length < 1024 * 1024) {
		kputs("  FAIL Getmpb\n");
		fails++;
	}
	/* The TPA is real, writable RAM: touch its first and last page. */
	volatile ULONG *lo = (volatile ULONG *)(uintptr_t)sv.membot;
	volatile ULONG *hi = (volatile ULONG *)(uintptr_t)(sv.memtop - 4);
	*lo = 0x12345678u;
	*hi = 0x87654321u;
	if (*lo != 0x12345678u || *hi != 0x87654321u) {
		kputs("  FAIL TPA not writable\n");
		fails++;
	}

	kputs("cookies:");
	for (const struct cookie *c = sv.p_cookies; c->id; c++)
		kprintf(" %c%c%c%c=%08lx", (int)(c->id >> 24 & 0xff), (int)(c->id >> 16 & 0xff),
			(int)(c->id >> 8 & 0xff), (int)(c->id & 0xff), c->value);
	kputs("\n");
	LONG v;
	if (!cookie_get(COOKIE('_', 'M', 'C', 'H'), &v) || (v != MCH_PC && v != MCH_PI) ||
	    !cookie_get(COOKIE('_', 'A', 'K', 'P'), NULL) || cookie_get(COOKIE('N', 'O', 'P', 'E'), NULL)) {
		kputs("  FAIL cookie jar\n");
		fails++;
	}

	ULONG t = Gettime();
	kprintf("clock  : %04lu-%02lu-%02lu %02lu:%02lu:%02lu\n", (t >> 25) + 1980, t >> 21 & 15,
		t >> 16 & 31, t >> 11 & 31, t >> 5 & 63, (t & 31) * 2);
	if ((t >> 25) + 1980 < 2020 || (t >> 21 & 15) < 1 || (t >> 21 & 15) > 12)
		kputs("  the PC's clock is not set\n");
	if (fails) {
		kprintf("B1c: FAIL (%d)\n", fails);
		stop_in_tests();
		return;
	}
	kputs("B1c: OK\n");
}

static UBYTE dbuf[16 * 512] __attribute__((aligned(16)));

static int b1d_fails;
#define DCHECK(cond, ...) do { if (!(cond)) { kprintf("  FAIL " __VA_ARGS__); kputs("\n"); b1d_fails++; } } while (0)

/* Find an 8.3 name in a drive's root directory with Rwabs; return its first cluster. */
static int find_root(WORD dev, const struct bpb *b, const char name11[11], ULONG *size)
{
	UWORD root = (UWORD)(b->datrec - b->rdlen);
	for (UWORD r = 0; r < b->rdlen; r++) {
		if (Rwabs(0, dbuf, 1, root + r, dev) != 0)
			return -1;
		for (int e = 0; e < b->recsiz; e += 32) {
			if (dbuf[e] == 0)
				return -1;
			if (!memcmp(dbuf + e, name11, 11)) {
				*size = (ULONG)dbuf[e + 28] | (ULONG)dbuf[e + 29] << 8 |
					(ULONG)dbuf[e + 30] << 16 | (ULONG)dbuf[e + 31] << 24;
				return dbuf[e + 26] | dbuf[e + 27] << 8;
			}
		}
	}
	return -1;
}

/* The disk from tests/mkdisk.sh: the tests below write to it, so they are for
 * no other one. Only looks. */
static bool is_test_disk(void)
{
	ULONG size;
	if ((Drvmap() & 0x0C) != 0x0C)
		return false;
	const struct bpb *c = Getbpb(2), *d = Getbpb(3);
	return c && d && c->recsiz <= sizeof dbuf && d->recsiz <= sizeof dbuf &&
	       find_root(2, c, "HELLO   TXT", &size) >= 2 && size == 23 &&
	       find_root(2, c, "SCRATCH BIN", &size) >= 2 && size == 4096 &&
	       find_root(3, d, "DRIVED  TXT", &size) >= 2 && size == 8;
}

/* B1d: disks. */
static void b1d_test(void)
{

	/* physical sector 0 of the first unit is the MBR */
	DCHECK(Rwabs(RW_NOTRANSLATE, dbuf, 1, 0, 2) == 0 && dbuf[510] == 0x55 && dbuf[511] == 0xAA,
	       "physical read of the MBR");

	const struct bpb *c = Getbpb(2), *d = Getbpb(3);
	DCHECK(c && d, "Getbpb C: and D:");
	if (!c || !d)
		goto out;
	kprintf("C: BPB recsiz %u clsiz %u clsizb %u rdlen %u fsiz %u fatrec %u datrec %u numcl %u flags %u\n",
		c->recsiz, c->clsiz, c->clsizb, c->rdlen, c->fsiz, c->fatrec, c->datrec, c->numcl, c->b_flags);
	kprintf("D: BPB recsiz %u clsiz %u clsizb %u rdlen %u fsiz %u fatrec %u datrec %u numcl %u flags %u\n",
		d->recsiz, d->clsiz, d->clsizb, d->rdlen, d->fsiz, d->fatrec, d->datrec, d->numcl, d->b_flags);
	/* C: has 65536 sectors: 2 KB logical records keep the count a positive WORD */
	DCHECK(c->recsiz == 2048 && c->clsiz == 1 && c->clsizb == 2048 && (c->b_flags & 3) == 1,
	       "C: is FAT16, 2 KB records and clusters");
	DCHECK(d->recsiz == 1024 && d->clsiz == 8 && d->clsizb == 8192 && (d->b_flags & 3) == 0,
	       "D: is FAT12, 8 KB clusters of 1 KB records (32768 sectors)");
	DCHECK(c->fatrec == c->datrec - c->rdlen - c->fsiz, "C: fatrec is the second FAT");

	/* read HELLO.TXT through Rwabs */
	ULONG size;
	int cl = find_root(2, c, "HELLO   TXT", &size);
	DCHECK(cl >= 2 && size == 23, "HELLO.TXT in C:\\ (cluster %d, %lu bytes)", cl, size);
	if (cl >= 2) {
		WORD rec = (WORD)(c->datrec + (cl - 2) * c->clsiz);
		DCHECK(Rwabs(0, dbuf, 1, rec, 2) == 0 && !memcmp(dbuf, "Hello from TOS/x86 B1d\n", 23),
		       "HELLO.TXT contents");
		/* the same record through the long form */
		static UBYTE b2[2048];
		DCHECK(Lrwabs(0, b2, 1, -1, 2, (LONG)rec) == 0 && !memcmp(b2, dbuf, 2048), "Lrwabs");
	}
	cl = find_root(3, d, "DRIVED  TXT", &size);
	DCHECK(cl >= 2, "DRIVED.TXT in D:\\");
	if (cl >= 2) {
		WORD rec = (WORD)(d->datrec + (cl - 2) * d->clsiz);
		DCHECK(Rwabs(0, dbuf, 1, rec, 3) == 0 && !memcmp(dbuf, "drive D\n", 8), "DRIVED.TXT contents");
	}

	/* write SCRATCH.BIN's first cluster; tests/run.sh checks it with mtools */
	cl = find_root(2, c, "SCRATCH BIN", &size);
	DCHECK(cl >= 2, "SCRATCH.BIN in C:\\");
	if (cl >= 2) {
		for (int i = 0; i < c->clsizb; i++)
			dbuf[i] = (UBYTE)"WRITTEN BY B1D. "[i % 16];
		WORD rec = (WORD)(c->datrec + (cl - 2) * c->clsiz);
		DCHECK(Rwabs(RW_WRITE, dbuf, (WORD)c->clsiz, rec, 2) == 0, "Rwabs write");
		memset(dbuf, 0, sizeof dbuf);
		DCHECK(Rwabs(0, dbuf, (WORD)c->clsiz, rec, 2) == 0 && !memcmp(dbuf + 2032, "WRITTEN BY B1D. ", 16),
		       "read back what was written");
	}

	/* errors */
	DCHECK(Getbpb(10) == NULL, "Getbpb of a drive that is not there");
	DCHECK(Rwabs(0, dbuf, 1, 0, 25) == EUNDEV, "Rwabs on Z: gives EUNDEV");
	DCHECK(Lrwabs(0, dbuf, 1, -1, 2, 65536L) == ESECNF, "Rwabs past the partition gives ESECNF");
	DCHECK(Mediach(2) == 0, "fixed disk never changes");
out:
	if (b1d_fails) {
		kprintf("B1d: FAIL (%d)\n", b1d_fails);
		stop_in_tests();
		return;
	}
	kputs("B1d: OK\n");
}

/* B3: "vdraw=CELLS" runs C:\\VDRAW.PRG CELLS, the VDI drawing probes; they
 * leave the picture on the screen and in C:\\DRAW.RAW. */
static void b3_draw(void)
{
	char tail[40];
	if (!cmdline_value("vdraw", tail + 1, sizeof tail - 1))
		return;
	tail[0] = (char)strlen(tail + 1);
	LONG rc = Pexec(0, "C:\\VDRAW.PRG", tail, NULL);
	kprintf("B3: VDRAW.PRG ended (%ld)\n", rc);
}

/* B3: "vmouse" runs C:\\VMOUSE.PRG, the mouse test (tests/run.sh drives it). */
static void b3_mouse(void)
{
	if (!cmdline_has("vmouse"))
		return;
	LONG rc = Pexec(0, "C:\\VMOUSE.PRG", "", NULL);
	kprintf("B3: VMOUSE.PRG ended (%ld)\n", rc);
}

/* GRUB's mark that this start is under way (tools/mkboot.py): it has come far enough, the next one takes the same kernel */
static void boot_done(void)
{
	static char b[1024];
	LONG h = Fopen("C:\\BOOT\\GRUB\\GRUBENV", 2), n;
	if (h < 0)
		return;
	n = Fread(h, sizeof b, b);
	for (LONG i = 0; i + 10 <= n; i++)
		if (!memcmp(b + i, "\nbooting=1", 10)) {
			b[i + 9] = '0';
			if (Fseek(0, h, 0) == 0)
				(void)Fwrite(h, (ULONG)n, b);
			break;
		}
	Fclose(h);
}

/* C:\AUTO\*.PRG in directory order, as TOS runs them before the desktop. */
static void auto_folder(void)
{
	static UBYTE dta[44];
	char path[32] = "C:\\AUTO\\";
	(void)gemdos(0x1A, dta);                /* Fsetdta */
	for (LONG r = Fsfirst("C:\\AUTO\\*.PRG", 0); r == 0; r = gemdos(0x4F)) {
		memcpy(path + 8, dta + 30, 14); /* d_fname */
		LONG rc = Pexec(0, path, "", NULL);
		kprintf("AUTO: %s ended (%ld)\n", (const char *)dta + 30, rc);
		(void)gemdos(0x1A, dta);
	}
}

void kmain(void)
{
	arch_init();
	kprintf("gem4x86 %s (%s back end)\n", TOSX_VERSION, arch_name());
	kprintf("cmdline: \"%s\"\n", arch_cmdline());

	int fails = selftest();
	if (fails) {
		kprintf("B0: FAIL (%d)\n", fails);
		stop_in_tests();
	}
	kputs("B0: OK\n");

	bios_init();
#ifndef FREE
	if (fb.base)
		vdi_boot();
#endif
	b1a_test();
	b1b_test();
	b1c_test();
	bios_start_disks();
	kprintf("drvmap : %08lx\n", Drvmap());
	bool testdisk = is_test_disk();
	if (testdisk)
		b1d_test();
	else
		kputs("  not the test disk: B1d and B2 skipped\nB1d: SKIP\n");
	bool dos = b2_test(testdisk);
	b3_draw();
	b3_mouse();

	if (cmdline_has("exit"))
		arch_exit(0);

	/* B5d: with "mint" the kernel says it is MiNT 1.04, and the AES
	 * and desktop run multitasking, as MultiTOS */
	if (dos && fb.base && cmdline_has("gem") && (cmdline_has("mint") || FREE_GEM))
		cookie_add(COOKIE('M', 'i', 'N', 'T'), 0x0104);
	if (dos)
		arch_report();
	if (dos && !cmdline_has("noauto"))
		auto_folder();

	start_watch = false;
	/* boot word "setup", from a start stick: its \\SETUP.TOS brings drive C up to date, once */
	if (dos && cmdline_has("setup")) {
		LONG h = Fopen("C:\\BOOT\\EFIOK", 0);
		if (h >= 0)
			Fclose(h);
		else for (int d = 3; d < 26; d++) {
			static char path[] = "X:\\SETUP.TOS";
			path[0] = (char)('A' + d);
			if ((sv.drvbits & 1ul << d) && (h = Fopen(path, 0)) >= 0) {
				Fclose(h);
				kprintf("%s ended (%ld)\n", path, Pexec(0, path, "", NULL));
				break;
			}
		}
	}
	if (dos)
		boot_done();
	/* B4: the AES and desktop, as TOS runs exec_os after the AUTO folder */
	if (dos && fb.base && cmdline_has("gem")) {
		/* Frank Bullen's XGEM is the AES, VDI and desktop; it takes the screen at 16 or 32 bits a pixel */
#ifdef FREE
		kputs("B4: the desktop starts\n");
		LONG rc = Pexec(0, "C:\\XGEM\\XGEM.PRG", "", NULL);
#else
		LONG rc = cmdline_has("xgem") ? Pexec(0, "C:\\XGEM\\XGEM.PRG", "", NULL) : aes_boot();
#endif
		kprintf("B4: the AES ended (%ld)\n", rc);
	}

	static char key[40];
	/* Boot to the command shell, as TOS boots to the desktop. */
	while (dos) {
		LONG rc = Pexec(0, "C:\\SHELL.PRG", "", NULL);
		kprintf("SHELL.PRG ended (%ld)\n", rc);
		if (rc < 0)                        /* no shell to run, or no disk */
			break;
	}
	if (dos && cmdline_value("remote", key, sizeof key)) {
		kprintf("nothing to run: waiting for the remote link\n");
		for (;;) {
			(void)Sversion();
			arch_idle();
			arch_work();
		}
	}
	arch_halt();
}
