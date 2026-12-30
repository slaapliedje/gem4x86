/* EMST.EXE: expanded memory: what is written in a page is there again, at whichever place; and how long switching takes. To EMS.TXT.
 * 16-bit, Open Watcom: wcl -bt=dos -ms -0 emst.c */
#include <stdio.h>
#include <string.h>
#include <dos.h>
#include <io.h>
#include <fcntl.h>
static unsigned ax, bx, dx;
static int ems(unsigned a, unsigned b, unsigned d) { union REGS r; r.x.ax = a; r.x.bx = b; r.x.dx = d; int86(0x67, &r, &r); ax = r.x.ax; bx = r.x.bx; dx = r.x.dx; return r.h.ah; }
int main(void)
{
	FILE *f = fopen("EMS.TXT", "w"); unsigned h, g, seg, i, p, bad = 0, n = 40; unsigned long t0, k; volatile unsigned long far *t = MK_FP(0x40, 0x6C); unsigned far *w; int fh; char far *c;
	if (ems(0x4100, 0, 0)) { fprintf(f, "none\n"); return 1; } seg = bx;
	bad += ems(0x4300, n, 0) != 0; h = dx; bad += ems(0x4300, 8, 0) != 0; g = dx;
#define AT(q) ((unsigned far *)MK_FP(seg + (q) * 0x400, 0))
	for (i = 0; i < n; i++) { p = i & 3; bad += ems(0x4400 | p, i, h); w = AT(p); w[0] = i * 7 + 1; w[8191] = i * 5; _fmemset(w + 1, i, 16000); }
	for (i = 0; i < 8; i++) { ems(0x4400, i, g); AT(0)[0] = 9999 - i; }
	for (i = 0; i < n; i++) { p = (i + 1) & 3; ems(0x4400 | p, i, h); w = AT(p); if (w[0] != i * 7 + 1 || w[8191] != i * 5 || w[4000] != i * 257) bad += 100; }
	ems(0x4400, 5, h); ems(0x4402, 5, h); AT(0)[100] = 4711; if (AT(2)[100] != 4711) bad += 1000;           /* one page at two places */
	ems(0x4700, 0, h); ems(0x4400, 6, h); AT(0)[100] = 1; ems(0x4800, 0, h); if (AT(0)[100] != 4711) bad += 2000;   /* kept and brought back */
	fh = open("EMST.EXE", O_RDONLY | O_BINARY); ems(0x4401, 7, h); ems(0x4403, 7, h); _dos_read(fh, MK_FP(seg + 0x400, 0), 8192, &i); c = MK_FP(seg + 0xC00, 0); if (i != 8192 || c[0] != 'M' || c[1] != 'Z') bad += 4000; close(fh);  /* a file into a page */
	ems(0x5100, 60, h); ems(0x4400, 39, h); if (AT(0)[0] != 39 * 7 + 1) bad += 8000; ems(0x4400, 59, h); AT(0)[0] = 3;
	for (i = 0; i < 8; i++) { ems(0x4400, i, g); if (AT(0)[0] != 9999 - i) bad += 10000; }
	for (t0 = *t; *t == t0; ) ; t0 = *t; for (k = 0; *t - t0 < 18; k++) { ems(0x4400, (unsigned)k & 31, h); AT(0)[5]++; }
	bad += ems(0x4500, 0, h) != 0; bad += ems(0x4500, 0, g) != 0;
	fprintf(f, "bad %u, %lu switches a second\n", bad, k); fclose(f); return 0;
}
