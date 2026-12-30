/* VGATEST.EXE: what a program finds the VGA doing, written to OUT.TXT for tests/dos.sh (vgatest.txt is DOSBox's):
 * the write modes, set/reset, rotate and function, the bit mask and the latches (write mode 1 copies), read modes 0
 * and 1, chain-4 turned off and on again with the pixels kept, the DAC and the attribute controller, the BIOS's
 * pixels, palette calls and CGA modes, and the retrace at 3DAh. On a card or the runner's VGA in software. */
#include <dos.h>
#include <conio.h>
#include <stdio.h>
static union REGS r;
static struct SREGS s;
static FILE *f;
static unsigned char far *v;
static void mode(int m) { r.w.ax = m; int86(0x10, &r, &r); }
static void idx(int p, int i, int x) { outp(p, i); outp(p + 1, x); }
static int get(int p, int i) { outp(p, i); return inp(p + 1); }
static int plane(int p, unsigned o) { idx(0x3CE, 4, p); return v[o]; }
static void planes(const char *what, unsigned o)
{
	int p;
	fprintf(f, "%s:", what);
	for (p = 0; p < 4; p++)
		fprintf(f, " %02x", plane(p, o));
	fprintf(f, "\n");
	idx(0x3CE, 4, 0);
}
static void put(unsigned o, int p, int x) { idx(0x3C4, 2, 1 << p); v[o] = (unsigned char)x; idx(0x3C4, 2, 15); }
static unsigned long ticks(void) { r.h.ah = 0; int86(0x1A, &r, &r); return (unsigned long)r.w.cx << 16 | r.w.dx; }
static int pixel(int x, int y) { r.h.ah = 0x0D; r.h.bh = 0; r.w.cx = x; r.w.dx = y; int86(0x10, &r, &r); return r.h.al; }
static void setpixel(int x, int y, int c) { r.h.ah = 0x0C; r.h.al = c; r.h.bh = 0; r.w.cx = x; r.w.dx = y; int86(0x10, &r, &r); }

int main(void)
{
	static unsigned char pal[6];
	unsigned i, n;
	int a, b, c, p;
	v = MK_FP(0xA000, 0);
	f = fopen("OUT.TXT", "w");

	/* 16 colours */
	mode(0x12);
	r.h.ah = 0x0F; int86(0x10, &r, &r); fprintf(f, "mode %02x, %d columns\n", r.h.al, r.h.ah);
	for (p = 0; p < 4; p++) put(0, p, 0x11 << p);
	planes("one byte a plane", 0);
	(void)v[0];                             /* the latches */
	idx(0x3CE, 5, 1); v[1] = 0; idx(0x3CE, 5, 0);
	planes("write mode 1, copied", 1);
	idx(0x3CE, 1, 0x0F); idx(0x3CE, 0, 0x05); v[2] = 0x00; idx(0x3CE, 1, 0);
	planes("set/reset 5", 2);
	(void)v[0]; idx(0x3CE, 8, 0x0F); v[3] = 0xFF; idx(0x3CE, 8, 0xFF);
	planes("bit mask 0f over the latches", 3);
	(void)v[0]; idx(0x3CE, 3, 0x08); v[4] = 0xF0;
	planes("and", 4);
	(void)v[0]; idx(0x3CE, 3, 0x10); v[5] = 0xF0;
	planes("or", 5);
	(void)v[0]; idx(0x3CE, 3, 0x18); v[6] = 0xF0;
	planes("xor", 6);
	idx(0x3CE, 3, 0x03); v[7] = 0x81; idx(0x3CE, 3, 0);
	planes("rotated by 3", 7);
	idx(0x3CE, 5, 2); v[8] = 0x0A; idx(0x3CE, 5, 0);
	planes("write mode 2, colour a", 8);
	idx(0x3CE, 0, 0x0C); idx(0x3CE, 5, 3); v[9] = 0x3C; idx(0x3CE, 5, 0); idx(0x3CE, 0, 0);
	planes("write mode 3, colour c, 3c", 9);
	/* read mode 1: which pixels are colour 5, and with plane 2 not looked at */
	idx(0x3CE, 5, 8); idx(0x3CE, 2, 5); idx(0x3CE, 7, 0x0F); a = v[0]; b = v[2];
	idx(0x3CE, 7, 0x0B); c = v[0];
	idx(0x3CE, 5, 0); idx(0x3CE, 7, 0x0F); idx(0x3CE, 2, 0);
	fprintf(f, "read mode 1: %02x %02x, plane 2 left out %02x\n", a, b, c);
	fprintf(f, "registers: map mask %02x, bit mask %02x, mode %02x\n", get(0x3C4, 2), get(0x3CE, 8), get(0x3CE, 5));

	setpixel(10, 10, 5); a = pixel(10, 10);
	setpixel(10, 10, 0x83); b = pixel(10, 10);
	fprintf(f, "BIOS pixel 5: %d, xor 3: %d\n", a, b);
	r.w.ax = 0x1007; r.h.bl = 6; int86(0x10, &r, &r); fprintf(f, "attribute 6: %02x\n", r.h.bh);
	r.w.ax = 0x1000; r.h.bl = 6; r.h.bh = 0x21; int86(0x10, &r, &r);
	inp(0x3DA); outp(0x3C0, 6); a = inp(0x3C1); outp(0x3C0, 0x20);
	fprintf(f, "attribute 6 set: %02x\n", a);
	r.w.ax = 0x1010; r.w.bx = 7; r.h.dh = 1; r.h.ch = 2; r.h.cl = 3; int86(0x10, &r, &r);
	outp(0x3C7, 7); for (i = 0; i < 3; i++) pal[i] = (unsigned char)inp(0x3C9);
	fprintf(f, "DAC 7: %d %d %d, state %d\n", pal[0], pal[1], pal[2], inp(0x3C7) & 3);
	outp(0x3C8, 9); outp(0x3C9, 60); outp(0x3C9, 61); outp(0x3C9, 62);
	r.w.ax = 0x1015; r.h.bl = 9; int86(0x10, &r, &r);
	fprintf(f, "DAC 9: %d %d %d, write index %d\n", r.h.dh, r.h.ch, r.h.cl, inp(0x3C8));
	r.h.ah = 0x0E; r.h.al = 'A'; r.h.bl = 14; int86(0x10, &r, &r);
	for (n = 0, i = 0; i < 16 * 8; i++) n += pixel(i % 8, i / 8) == 14;
	fprintf(f, "teletype: pixels of colour 14 %d, cursor at %d\n", n > 10 && n < 60, *(unsigned char far *)MK_FP(0x40, 0x50));

	/* 256 colours, chained, then in planes and back */
	mode(0x13);
	for (i = 0; i < 8; i++) v[i] = (unsigned char)(0x40 + i);
	setpixel(9, 0, 0x77);
	fprintf(f, "13h: BIOS pixel %02x, colour 20 %d\n", v[9], (outp(0x3C7, 20), inp(0x3C9)));
	idx(0x3C4, 4, 6); idx(0x3D4, 0x14, 0); idx(0x3D4, 0x17, 0xE3);
	planes("unchained, at 0", 0);
	planes("unchained, at 4", 4);
	idx(0x3C4, 2, 4); v[8] = 0x99; idx(0x3C4, 2, 15);
	idx(0x3C4, 4, 0x0E); idx(0x3D4, 0x14, 0x40); idx(0x3D4, 0x17, 0xA3);
	fprintf(f, "chained again:");
	for (i = 0; i < 12; i++) fprintf(f, " %02x", v[i]);
	fprintf(f, "\n");

	/* CGA */
	mode(4);
	setpixel(1, 1, 3); setpixel(5, 0, 2);
	fprintf(f, "mode 4: %02x %02x, back %d\n", *(unsigned char far *)MK_FP(0xB800, 0x2000), *(unsigned char far *)MK_FP(0xB800, 1), pixel(1, 1));
	mode(6);
	setpixel(9, 2, 1);
	fprintf(f, "mode 6: %02x, back %d\n", *(unsigned char far *)MK_FP(0xB800, 81), pixel(9, 2));

	/* the retrace: about 70 a second, and display-enable many times in each frame */
	mode(0x13);
	{
		unsigned long t;
		unsigned frames = 0, enable = 0, k;
		int was = 0, de = 0;
		t = ticks(); while (ticks() == t) ;
		t = ticks();
		while (ticks() - t < 9)                 /* half a second */
			for (k = 0; k < 200; k++) {
				int x = inp(0x3DA);
				if ((x & 8) && !was) frames++;
				if ((x & 1) != de) enable++;
				was = x & 8; de = x & 1;
			}
		fprintf(f, "retrace: about 70 a second %d, display-enable within the frame %d\n", frames >= 30 && frames <= 40,
		        enable > frames * 20);
	}
	mode(3);
	fclose(f);
	return 0;
}
