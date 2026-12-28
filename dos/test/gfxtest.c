/* GFXTEST.EXE: three VGA pictures, each until a key, for tests/dos.sh to look
 * at: mode 13h with its own palette, 16-colour mode 12h through the card's
 * write modes with the mouse pointer on it, and 256 colours in planes ("mode X"). */
#include <dos.h>
#include <conio.h>
#include <stdio.h>
static union REGS r;
static void mode(int m) { r.w.ax = m; int86(0x10, &r, &r); }
static void idx(int p, int i, int v) { outp(p, i); outp(p + 1, v); }
static int timed;                       /* GFXTEST /T: three seconds each, no keys */
static void pause(void)
{
	unsigned long t;
	if (!timed) { getch(); return; }
	r.h.ah = 0; int86(0x1A, &r, &r); t = (unsigned long)r.w.cx << 16 | r.w.dx;
	do { r.h.ah = 0; int86(0x1A, &r, &r); } while (((unsigned long)r.w.cx << 16 | r.w.dx) - t < 55);
}

int main(int argc, char **argv)
{
	unsigned char far *v = MK_FP(0xA000, 0);
	unsigned x, y, i;
	timed = argc > 1;

	printf("this stays on the text screen\n");
	mode(0x13);
	outp(0x3C8, 0);
	for (i = 0; i < 256; i++) { outp(0x3C9, i >> 2); outp(0x3C9, 63 - (i >> 2)); outp(0x3C9, i & 63); }
	for (y = 0; y < 200; y++) for (x = 0; x < 320; x++) v[y * 320 + x] = (x ^ y) & 255;
	pause();

	mode(0x12);
	idx(0x3CE, 1, 0x0F);                    /* set/reset on all planes */
	for (i = 0; i < 16; i++) {
		idx(0x3CE, 0, i);
		for (y = 0; y < 480; y++) for (x = 0; x < 5; x++) v[y * 80 + i * 5 + x] = 0;
	}
	idx(0x3CE, 0, 15);
	idx(0x3CE, 3, 0x18);                    /* exclusive or, one column of bits */
	idx(0x3CE, 8, 0x10);
	for (y = 0; y < 480; y++) { volatile char c = v[y * 80 + 2]; v[y * 80 + 2] = 0; }
	idx(0x3CE, 3, 0); idx(0x3CE, 8, 0xFF); idx(0x3CE, 1, 0); idx(0x3CE, 0, 0);
	r.w.ax = 0; int86(0x33, &r, &r);
	r.w.ax = 4; r.w.cx = 100; r.w.dx = 200; int86(0x33, &r, &r);
	r.w.ax = 1; int86(0x33, &r, &r);
	pause();
	r.w.ax = 2; int86(0x33, &r, &r);
	pause();

	mode(0x13);
	idx(0x3C4, 4, 6); idx(0x3D4, 0x14, 0); idx(0x3D4, 0x17, 0xE3);
	for (i = 0; i < 4; i++) {
		idx(0x3C4, 2, 1 << i);
		for (y = 0; y < 200; y++) for (x = 0; x < 80; x++) v[y * 80 + x] = 32 + i;
	}
	pause();
	mode(3);
	printf("GFXTEST done\n");
	return 0;
}
