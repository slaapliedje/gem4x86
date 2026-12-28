/* FATTEST.PRG: filesystem test for big FAT16 and FAT32 partitions.  Run from the AUTO folder.
 * For every drive from C: on (or the drives on the command line, e.g. "DE"): print its BPB (none for
 * FAT32: the GEMDOS mounts those itself) and Dfree, then on every drive except the boot drive: write
 * \FATTEST\BIG.DAT (BIGKB kilobytes of a position-dependent pattern), read it back and compare,
 * create NFILES small files, delete every other one, check Dsetpath/Dgetpath, move a directory with
 * Frename and remove it, put NROOT files in the root (a FAT32 root has to grow for that), and print
 * Dfree again.  The host then checks the partitions with fsck.fat and reads the files.
 * Output: "FAT <drive> <test> ok|FAIL <values>" lines on NatFeats stderr, "FAT END fails <n>" last;
 * without NatFeats (a real machine) on the screen and in FATTEST.LOG on the boot drive.
 * Build: m68k-atari-mint-gcc -O2 -s -Wall -o FATTEST.PRG fattest.c */
#include <osbind.h>
#include <string.h>
static int boot_drv;

#define BIGKB 48000
#define NFILES 600
#define NROOT 200

long nf_id_fn(const char *name);
long nf_call2(long id, long arg);
long xhcall(long fn, long which, long lim);	/* XHDOSLimits(which, lim): word opcode 17, word which, long lim */
__asm__(".text\n_xhcall:\n\tmove.l 4(sp),a0\n\tmove.l 8(sp),d1\n\tmove.l 12(sp),d0\n"
	"\tmovem.l d2-d7/a2-a6,-(sp)\n\tmove.l d0,-(sp)\n\tmove.w d1,-(sp)\n\tmove.w #17,-(sp)\n"
	"\tjsr (a0)\n\taddq.l #8,sp\n\tmovem.l (sp)+,d2-d7/a2-a6\n\trts\n");
long nf_probe(void);
/* nf_probe: NF_VERSION with the illegal-instruction vector caught, so real machines get 0 */
__asm__(".text\n_nf_id_fn:\n\t.dc.w 0x7300\n\trts\n_nf_call2:\n\t.dc.w 0x7301\n\trts\n"
	"_nf_probe:\n"
	"\tmove.l a2,-(sp)\n\tmove.l 0x10,a1\n\tlea nf_ill,a0\n\tmove.l a0,0x10\n\tmove.l sp,a2\n"
	"\tpea nf_name\n\tclr.l -(sp)\n\t.dc.w 0x7300\n"
	"nf_back:\n\tmove.l a2,sp\n\tmove.l a1,0x10\n\tmove.l (sp)+,a2\n\trts\n"
	"nf_ill:\n\tmoveq #0,d0\n\tbra.s nf_back\n"
	"nf_name:\n\t.ascii \"NF_VERSION\\0\"\n\t.even\n");
static long nf_err, nf_exit, fails;
static long lim[16];
static long xhdi_limits(void)
{
	long *jar = *(long **)0x5a0;
	int i;
	for (; jar && jar[0]; jar += 2) if (jar[0] == 0x58484449L) break;
	if (!jar || !jar[0]) { lim[0] = -999; return 0; }
	for (i = 0; i < 15; i++) lim[i] = xhcall(jar[1], i, 0L);
	return 0;
}
static long nf_init(void) { if (nf_probe()) { nf_err = nf_id_fn("NF_STDERR"); nf_exit = nf_id_fn("NF_EXIT"); } return 0; }
static long do_exit(void) { if (nf_exit) nf_call2(nf_exit, 0); return 0; }

static char line[200];
static int pos;
static void put(const char *s) { while (*s && pos < 190) line[pos++] = *s++; }
static void putd(long v)
{
	char t[12]; int n = 0; unsigned long u = v < 0 ? -v : v;
	if (v < 0) put("-");
	do { t[n++] = '0' + u % 10; u /= 10; } while (u);
	while (n) { char c[2] = { t[--n], 0 }; put(c); }
}
static void end(void)
{
	line[pos++] = '\n'; line[pos] = 0;
	if (nf_err) nf_call2(nf_err, (long)line);
	else {		/* real machine: screen, and the boot drive's FATTEST.LOG */
		static char lp[] = "A:\\FATTEST.LOG";
		long h;
		line[pos - 1] = '\r'; line[pos++] = '\n'; line[pos] = 0;
		Cconws(line);
		lp[0] = 'A' + boot_drv;
		h = Fopen(lp, 1);
		if (h < 0) h = Fcreate(lp, 0);
		if (h >= 0) { Fseek(0, (int)h, 2); Fwrite((int)h, pos, line); Fclose((int)h); }
	}
	pos = 0;
}
static void head(int d, const char *test, int ok)
{
	char s[4] = { 'A' + d, 0 };
	put("FAT "); put(s); put(" "); put(test); put(ok ? " ok" : " FAIL");
	if (!ok) fails++;
}

static unsigned long buf[2048];		/* 8 KB */

static void fill(unsigned long *p, unsigned long at, int n) { while (n--) { *p++ = at * 2654435761UL ^ 0x5a5aa5a5UL; at++; } }

static void mk(char *p, int d, const char *rest)
{
	int i = 0;
	p[i++] = 'A' + d; p[i++] = ':';
	while (*rest) p[i++] = *rest++;
	p[i] = 0;
}

static void dfree(int d, const char *what)
{
	long r[4];
	long e = Dfree(r, d + 1);
	head(d, what, e == 0);
	put(" free "); putd(r[0]); put(" total "); putd(r[1]); put(" secsiz "); putd(r[2]); put(" clsiz "); putd(r[3]);
	put(" freeKB "); putd((long)(((unsigned long)r[0] * (unsigned long)r[2] * (unsigned long)r[3]) >> 10));
	end();
}

static void test_drive(int d)
{
	char p[80], q[80];
	long h, n, e, i, bad = 0;
	unsigned long at;

	mk(p, d, "\\FATTEST");
	e = Dcreate(p);
	head(d, "dcreate", e == 0 || e == -36); putd(e); end();

	/* the big file */
	mk(p, d, "\\FATTEST\\BIG.DAT");
	h = Fcreate(p, 0);
	head(d, "fcreate", h >= 0); putd(h); end();
	if (h < 0) return;
	for (at = 0, i = 0; i < BIGKB / 8; i++) {
		fill(buf, at, 2048); at += 2048;
		n = Fwrite((short)h, 8192L, buf);
		if (n != 8192) { bad = n; break; }
	}
	e = Fclose((short)h);
	head(d, "write", bad == 0 && e == 0); putd(i * 8L); put(" KB rc "); putd(bad); end();

	h = Fopen(p, 0);
	bad = -1;
	if (h >= 0) {
		static unsigned long want[2048];
		for (bad = 0, at = 0, i = 0; i < BIGKB / 8; i++) {
			n = Fread((short)h, 8192L, buf);
			fill(want, at, 2048); at += 2048;
			if (n != 8192) { bad = i + 1; break; }
			for (n = 0; n < 2048; n++) if (buf[n] != want[n]) break;
			if (n < 2048) { bad = i + 1; break; }
		}
		/* seek into the middle and check one block */
		if (!bad) {
			e = Fseek(5000L * 8192, (short)h, 0);
			n = Fread((short)h, 8192L, buf);
			fill(want, 5000L * 2048, 2048);
			for (i = 0; i < 2048 && buf[i] == want[i]; i++) ;
			if (e != 5000L * 8192 || n != 8192 || i < 2048) bad = -2;
		}
		Fclose((short)h);
	}
	head(d, "readback", bad == 0); put("first bad block "); putd(bad); end();

	/* many small files in a directory made after the big file, so its slots and the files sit
	   past record 65535 on a big partition, and it grows over several clusters */
	mk(p, d, "\\FATTEST\\HIGH");
	e = Dcreate(p);
	head(d, "dcreate-high", e == 0 || e == -36); putd(e); end();
	for (bad = 0, i = 0; i < NFILES; i++) {
		char nm[24] = "\\FATTEST\\HIGH\\F000.TXT";
		nm[15] = '0' + i / 100; nm[16] = '0' + i / 10 % 10; nm[17] = '0' + i % 10;
		mk(q, d, nm);
		h = Fcreate(q, 0);
		if (h < 0) { bad = h; break; }
		buf[0] = i; buf[1] = ~i;
		if (Fwrite((short)h, 8L, buf) != 8) bad = -1000 - i;
		Fclose((short)h);
	}
	head(d, "create", bad == 0); putd(NFILES); put(" files rc "); putd(bad); end();
	for (bad = 0, i = 0; i < NFILES; i += 2) {
		char nm[24] = "\\FATTEST\\HIGH\\F000.TXT";
		nm[15] = '0' + i / 100; nm[16] = '0' + i / 10 % 10; nm[17] = '0' + i % 10;
		mk(q, d, nm);
		if ((e = Fdelete(q)) != 0) { bad = e; break; }
	}
	head(d, "delete", bad == 0); put("rc "); putd(bad); end();

	/* directory search must see exactly the files that are left */
	{
		_DTA *dta = Fgetdta();
		long cnt = 0;
		mk(q, d, "\\FATTEST\\HIGH\\F*.TXT");
		for (e = Fsfirst(q, 0); e == 0; e = Fsnext()) cnt++;
		(void)dta;
		head(d, "search", cnt == NFILES / 2); putd(cnt); put(" found"); end();
	}

	/* current directory, and a directory moved into another one: its ".." must follow */
	{
		char g[128];
		int ok;
		mk(p, d, "\\FATTEST\\HIGH");
		e = Dsetpath(p);
		Dsetdrv(d);
		g[0] = 0;
		n = Dgetpath(g, d + 1);
		ok = e == 0 && n == 0 && !strcmp(g, "\\FATTEST\\HIGH");
		head(d, "curdir", ok); putd(e); put(" "); put(g); end();
		mk(p, d, "\\FATTEST\\SUB");
		e = Dcreate(p);
		mk(q, d, "\\FATTEST\\HIGH\\SUB");
		n = Frename(0, p, q);
		head(d, "dir-move", e == 0 && n == 0); putd(e); put(" "); putd(n); end();
		e = Dsetpath(q);
		g[0] = 0;
		n = Dgetpath(g, d + 1);
		ok = e == 0 && n == 0 && !strcmp(g, "\\FATTEST\\HIGH\\SUB");
		head(d, "dir-move-dotdot", ok); putd(e); put(" "); put(g); end();
		e = Dsetpath("..");
		g[0] = 0;
		Dgetpath(g, d + 1);
		head(d, "dotdot", e == 0 && !strcmp(g, "\\FATTEST\\HIGH")); putd(e); put(" "); put(g); end();
		e = Ddelete(q);
		head(d, "ddelete", e == 0); putd(e); end();
		mk(p, d, "\\");
		Dsetpath(p);
		Dsetdrv(boot_drv);
	}

	/* the root directory: NROOT files */
	for (bad = 0, i = 0; i < NROOT; i++) {
		char nm[16] = "\\R000.TXT";
		nm[2] = '0' + i / 100; nm[3] = '0' + i / 10 % 10; nm[4] = '0' + i % 10;
		mk(q, d, nm);
		h = Fcreate(q, 0);
		if (h < 0) { bad = h; break; }
		buf[0] = i; buf[1] = ~i;
		if (Fwrite((short)h, 8L, buf) != 8) bad = -1000 - i;
		Fclose((short)h);
	}
	{
		long cnt = 0;
		mk(q, d, "\\R*.TXT");
		for (e = Fsfirst(q, 0); e == 0; e = Fsnext()) cnt++;
		head(d, "root", bad == 0 && cnt == NROOT); putd(NROOT); put(" files rc "); putd(bad); put(" found "); putd(cnt); end();
	}
}

int main(int argc, char **argv)
{
	unsigned long map;
	int d, boot;
	const char *only = argc > 1 ? argv[1] : 0;

	boot_drv = Dgetdrv();
	Supexec(nf_init);
	if (!nf_err) { static char lp[] = "A:\\FATTEST.LOG"; lp[0] = 'A' + boot_drv; Fdelete(lp); }
	Supexec(xhdi_limits);
	{ int i; put("FAT - xhdi-limits info"); for (i = 0; i < 15; i++) { put(" "); putd(lim[i]); } end(); }
	map = Drvmap();
	boot = boot_drv;
	for (d = 2; d < 26; d++) {
		long *b;
		if (!(map & (1UL << d))) continue;
		if (only) { const char *s = only; while (*s && (*s & 0xdf) != 'A' + d) s++; if (!*s) continue; }
		b = (long *)Getbpb(d);
		head(d, "bpb", 1);
		if (!b) put(" none");
		else {
			unsigned short *w = (unsigned short *)b;
			put(" recsiz "); putd(w[0]); put(" clsiz "); putd(w[1]); put(" clsizb "); putd(w[2]);
			put(" rdlen "); putd(w[3]); put(" fsiz "); putd(w[4]); put(" fatrec "); putd(w[5]);
			put(" datrec "); putd(w[6]); put(" numcl "); putd(w[7]); put(" flags "); putd(w[8]);
		}
		end();
		{
			long r[4];
			if (!b && Dfree(r, d + 1)) continue;	/* not a drive the GEMDOS can mount */
		}
		dfree(d, "dfree");
		if (d == boot) continue;
		test_drive(d);
		dfree(d, "dfree-after");
	}
	put("FAT END fails "); putd(fails); end();
	Supexec(do_exit);
	return 0;
}
