/* CARD68K.PRG (68000): a program for a graphics card with 256 colours, as the runner gives it one (ST68K.INF: 256). It
 * asks the VDI, sets colours, draws bars into the card's memory, and says on the drive what it was told. */
#include <stdio.h>
#include <osbind.h>
#include <gem.h>
int main(void)
{
	short in[11] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2 }, out[57], ext[57], h, x, y, rgb[3];
	appl_init();
	h = graf_handle(&x, &y, &x, &y);
	v_opnvwk(in, &h, out);
	vq_extnd(h, 1, ext);
	v_clrwk(h);
	unsigned char *s = (unsigned char *)Logbase();
	for (x = 0; x < 8; x++) {               /* pens 32 to 39: from black to orange */
		rgb[0] = x * 1000 / 7; rgb[1] = x * 500 / 7; rgb[2] = 0;
		vs_color(h, 32 + x, rgb);
	}
	for (y = 0; y < 480; y++)
		for (x = 0; x < 640; x++)
			s[y * 640L + x] = 32 + x / 80;
	vq_color(h, 39, 1, rgb);
	FILE *f = fopen("C:\\CARD.LOG", "w");
	fprintf(f, "%d x %d, %d colours, %d planes, pen 39 %d %d %d\n", out[0] + 1, out[1] + 1, out[13], ext[4], rgb[0], rgb[1], rgb[2]);
	fclose(f);
	evnt_timer(16000);
	v_clsvwk(h);
	appl_exit();
	return 0;
}
