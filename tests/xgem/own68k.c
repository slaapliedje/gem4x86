/*
 * OWN68K.PRG: a program with an ST's screen, for tests/xgem.sh. It asks for
 * low resolution, draws 16 bars, and polls: b makes the lower half blue, a
 * mouse button makes the lowest lines red, q ends it.
 */
#include <gem.h>
#include <osbind.h>
#include <string.h>

static char mem[32000 + 256];

static void fill(short *s, int y1, int y2, int c)       /* c < 0: bars */
{
	for (int y = y1; y < y2; y++)
		for (int x = 0; x < 20; x++)
			for (int p = 0; p < 4; p++)
				s[y * 80 + x * 4 + p] = (c < 0 ? (x * 16 / 20) >> p & 1 : c >> p & 1) ? -1 : 0;
}

int main(void)
{
	static const short pal[16] = { 0x000, 0x700, 0x070, 0x007, 0x770, 0x707, 0x077, 0x777,
	                               0x333, 0x300, 0x030, 0x003, 0x330, 0x303, 0x033, 0x555 };
	short in[11] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2 }, work[57], vh, d, x, y, b;
	short *s = (short *)(((long)mem + 255) & ~255L);
	long log = (long)Logbase(), phys = (long)Physbase();
	int rez = Getrez();

	appl_init();
	vh = graf_handle(&d, &d, &d, &d);
	v_opnvwk(in, &vh, work);
	graf_mouse(M_OFF, 0L);
	Setscreen(s, s, 0);
	Setpalette(pal);
	fill(s, 0, 200, -1);
	for (;;) {
		long k = Bconstat(2) ? Bconin(2) & 0xFF : 0;
		if (k == 'q')
			break;
		if (k == 'b')
			fill(s, 100, 180, 3);
		vq_mouse(vh, &b, &x, &y);
		if (b)
			fill(s, 190, 200, 1);
		Vsync();
	}
	Setscreen(log, phys, rez);
	v_clsvwk(vh);
	appl_exit();
	return 0;
}
