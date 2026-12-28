/* SBTEST.EXE: tones through each part of a Sound Blaster and the PC's speaker,
 * each about half a second, for tests/dos.sh to record and measure. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <conio.h>
#include <malloc.h>
static union REGS r;
static unsigned long now(void) { r.h.ah = 0; int86(0x1A, &r, &r); return (unsigned long)r.w.cx << 16 | r.w.dx; }
static void rest(int t) { unsigned long s = now(); while (now() - s < t); }
static void opl(int reg, int v) { int i; outp(0x388, reg); for (i = 0; i < 6; i++) inp(0x388); outp(0x389, v); for (i = 0; i < 35; i++) inp(0x388); }
static void dsp(int v) { while (inp(0x22C) & 0x80); outp(0x22C, v); }
static int get(void) { int i; for (i = 0; i < 9999; i++) if (inp(0x22E) & 0x80) return inp(0x22A); return -1; }
static volatile int irqs;
static void __interrupt __far irq(void) { irqs++; inp(0x22E); outp(0x20, 0x20); }
static unsigned char far *b;
static void dma(unsigned len, int mode)
{
	unsigned long a = ((unsigned long)FP_SEG(b) << 4) + FP_OFF(b);
	outp(0x0A, 5); outp(0x0C, 0); outp(0x0B, mode);
	outp(0x02, (int)a & 255); outp(0x02, (int)(a >> 8) & 255); outp(0x83, (int)(a >> 16));
	outp(0x03, (len - 1) & 255); outp(0x03, (len - 1) >> 8); outp(0x0A, 1);
}
static void voice(int c, int m, int fnum, int block, int con, int feed, int ml, int ar)
{
	static int op[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };
	int o = op[c];
	opl(0x20 + o, 0x20 | m); opl(0x23 + o, 0x21);
	opl(0x40 + o, ml); opl(0x43 + o, 0);
	opl(0x60 + o, ar); opl(0x63 + o, ar);
	opl(0x80 + o, 0x0A); opl(0x83 + o, 0x0A);
	opl(0xE0 + o, 0); opl(0xE3 + o, 0);
	opl(0xC0 + c, feed << 1 | con);
	opl(0xA0 + c, fnum & 255); opl(0xB0 + c, 0x20 | block << 2 | fnum >> 8);
}
int main(void)
{
	int s1, s2, i; unsigned seg, k; void (__interrupt __far *old)();
	FILE *f;
	opl(4, 0x60); opl(4, 0x80); s1 = inp(0x388); opl(2, 0xFF); opl(4, 0x21); for (i = 0; i < 200; i++) inp(0x388); s2 = inp(0x388); opl(4, 0x60); opl(4, 0x80);
	outp(0x226, 1); for (i = 0; i < 20; i++) inp(0x226); outp(0x226, 0);
	i = get();
	dsp(0xE1); k = get(); k = k << 8 | get();
	f = fopen("OUT.TXT", "w");
	fprintf(f, "AdLib %d, DSP %02x, version %s, BLASTER %s\n", (s1 & 0xE0) == 0 && (s2 & 0xE0) == 0xC0, i, k >= 0x201 ? "2.01 or more" : "old", getenv("BLASTER") ? "set" : "not set");
	for (i = 0; i < 256; i++) opl(i == 4 ? 5 : i, 0);
	opl(1, 0x20);
	rest(9);
	voice(0, 1, 0x244, 4, 1, 0, 0x3F, 0xF0); rest(9); opl(0xB0, 0x12); rest(9);      /* a plain 440 Hz */
	voice(0, 2, 0x244, 4, 0, 5, 0x10, 0xF0); rest(9); opl(0xB0, 0x12); rest(9);      /* modulated, with feedback */
	voice(0, 1, 0x2B0, 5, 1, 0, 0x3F, 0xF6); opl(0x80, 0xF6); opl(0x83, 0xF6); opl(0x23, 1); rest(18); opl(0xB0, 0); rest(9);   /* dies away */
	_dos_allocmem(0x2000, &seg); if ((seg & 0xFFF) > 0x800) seg = (seg + 0xFFF) & 0xF000;
	b = MK_FP(seg, 0);
	s1 = getenv("BLASTER") && strchr(getenv("BLASTER"), 'I') ? strchr(getenv("BLASTER"), 'I')[1] - '0' : 5;
	old = _dos_getvect(8 + s1); _dos_setvect(8 + s1, irq); i = inp(0x21); outp(0x21, i & ~(1 << s1));
	{ static signed char q[16] = { 0, 38, 71, 92, 100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38 };
	for (k = 0; k < 8000; k++) b[k] = q[k & 15] + 128; }
	dsp(0xD1); dsp(0x40); dsp(256 - 62);            /* 16129 Hz: 1008 Hz */
	dma(8000, 0x49); dsp(0x14); dsp(7999 & 255); dsp(7999 >> 8);
	rest(12); fprintf(f, "one block: %d interrupt\n", irqs);
	rest(6); irqs = 0;
	dsp(0x40); dsp(256 - 125);                      /* 8000 Hz: 500 Hz */
	dma(8000, 0x59); dsp(0x48); dsp(999 & 255); dsp(999 >> 8); dsp(0x1C);
	rest(9); dsp(0xDA); rest(6); fprintf(f, "blocks: %s\n", irqs >= 4 && irqs <= 6 ? "4 to 6" : "wrong"); 
	fprintf(f, "count reads back below the start: %d\n", (outp(0x0C, 0), k = inp(3), (k | inp(3) << 8) < 8000));
	dsp(0xD3); outp(0x21, i); _dos_setvect(8 + s1, old);
	rest(6);
	sound(800); rest(9); nosound();
	rest(6);
	fclose(f);
	return 0;
}
