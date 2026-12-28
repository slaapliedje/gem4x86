/*
 * SCR68K.PRG: the ST screen. In low resolution it draws with the VDI and by
 * itself, and writes what is in the screen's memory to SCR68K.OUT.
 * scr68k.txt is what an ST (TOS 1.04 in Hatari, RGB monitor) writes.
 */
#include <stdio.h>
#include <string.h>
#include <gem.h>
#include <osbind.h>

#define H 24
static FILE *out;
static short vh, work[57];
static short *scr;

static void clear(int v) { memset(scr, v, 160 * H); }
static void dump(const char *name)      /* 96 by H pixels, as colour numbers */
{
	int x, y, p;
	fprintf(out, "%s\n", name);
	for (y = 0; y < H; y++) {
		for (x = 0; x < 96; x++) {
			int v = 0;
			for (p = 0; p < 4; p++)
				v |= (scr[80 * y + (x >> 4) * 4 + p] >> (15 - (x & 15)) & 1) << p;
			fputc(v ? "0123456789abcdef"[v] : '.', out);
		}
		fputc('\n', out);
	}
}

static void line(int c, int x1, int y1, int x2, int y2)
{
	short p[4];
	p[0] = x1; p[1] = y1; p[2] = x2; p[3] = y2;
	vsl_color(vh, c);
	v_pline(vh, 2, p);
}
static void box(int c, int in, int st, int x1, int y1, int x2, int y2)
{
	short p[4];
	p[0] = x1; p[1] = y1; p[2] = x2; p[3] = y2;
	vsf_color(vh, c);
	vsf_interior(vh, in);
	vsf_style(vh, st);
	vr_recfl(vh, p);
}

static short form[4 * 4 * 16], glyph[16];

int main(void)
{
	short in[11], d, i, p[10], cols[2];
	MFDB s, m;

	for (i = 0; i < 10; i++)
		in[i] = 1;
	in[10] = 2;
	appl_init();
	if (!(out = fopen("SCR68K.OUT", "w")))
		return 1;
	graf_mouse(M_OFF, 0L);
	vh = graf_handle(&d, &d, &d, &d);
	v_opnvwk(in, &vh, work);
	scr = (short *)Logbase();
	fprintf(out, "rez %d, %d by %d, %d colours\n", Getrez(), work[0] + 1, work[1] + 1, work[13]);
	fprintf(out, "palette %03x\n", Setcolor(3, 0x123) & 0x777);
	fprintf(out, "color 3 %03x\n", Setcolor(3, -1) & 0x777);

	clear(0);
	for (i = 0; i < 16; i++)
		line(i, i * 6, 1, i * 6 + 4, 1);
	line(1, 0, 3, 95, 23);
	line(2, 95, 4, 40, 20);
	line(3, 10, 5, 12, 22);
	line(4, 90, 22, 5, 22);
	dump("lines in all pens");

	clear(0);
	box(1, 1, 1, 0, 0, 20, 10);
	box(2, 1, 1, 10, 5, 40, 15);
	for (i = 1; i < 9; i++)
		box(4, 2, i, 40 + i * 6, 0, 45 + i * 6, 22);
	vswr_mode(vh, 3);
	box(1, 1, 1, 5, 8, 30, 20);
	vswr_mode(vh, 1);
	dump("rectangles, patterns, XOR");

	clear(0);
	p[0] = 8; p[1] = 4; p[2] = 60; p[3] = 18;
	vs_clip(vh, 1, p);
	box(5, 1, 1, 0, 0, 30, 30);
	line(1, 0, 0, 95, 23);
	v_gtext(vh, 40, 12, "Clip");
	vs_clip(vh, 0, p);
	dump("clipped");

	clear(0);
	vst_color(vh, 3);
	v_gtext(vh, 0, 8, "ST low");
	vswr_mode(vh, 2);
	vst_color(vh, 1);
	v_gtext(vh, 4, 20, "jumped {}");
	vswr_mode(vh, 1);
	dump("text");

	clear(0);
	p[0] = 5; p[1] = 2; p[2] = 80; p[3] = 6; p[4] = 40; p[5] = 21;
	vsf_color(vh, 6);
	vsf_interior(vh, 1);
	v_fillarea(vh, 3, p);
	dump("polygon");

	/* a one-plane form, and a piece of the screen */
	for (i = 0; i < 16; i++)
		glyph[i] = i == 0 || i == 15 ? 0xFFFF : 0x8001 | 1 << i | 0x8000u >> i;
	memset(&s, 0, sizeof s);
	memset(&m, 0, sizeof m);
	s.fd_addr = glyph; s.fd_w = 16; s.fd_h = 16; s.fd_wdwidth = 1; s.fd_nplanes = 1;
	clear(0);
	box(3, 1, 1, 0, 0, 95, 23);
	for (i = 1; i < 5; i++) {
		p[0] = p[1] = 0; p[2] = p[3] = 15;
		p[4] = i * 20 - 15; p[5] = 2; p[6] = p[4] + 15; p[7] = 17;
		cols[0] = 2; cols[1] = 0;
		vrt_cpyfm(vh, i, p, &s, &m, cols);
	}
	dump("transparent copies");
	{
		MFDB b;
		memset(&b, 0, sizeof b);
		b.fd_addr = form; b.fd_w = 64; b.fd_h = 16; b.fd_wdwidth = 4; b.fd_nplanes = 4;
		p[0] = 3; p[1] = 2; p[2] = 42; p[3] = 15;
		p[4] = 7; p[5] = 1; p[6] = 46; p[7] = 14;
		vro_cpyfm(vh, 3, p, &m, &b);
		clear(0);
		box(1, 1, 1, 0, 0, 95, 5);
		p[0] = 7; p[1] = 1; p[2] = 46; p[3] = 14;
		p[4] = 1; p[5] = 3; p[6] = 40; p[7] = 16;
		vro_cpyfm(vh, 3, p, &b, &m);
		p[4] = 50; p[6] = 89;
		vro_cpyfm(vh, 6, p, &b, &m);
	}
	dump("opaque copies: to memory, back, XOR");

	clear(0);
	for (i = 0; i < H; i++) {               /* our own bits */
		scr[80 * i + 0] = 0xFF00;
		scr[80 * i + 1] = 0xF0F0;
		scr[80 * i + 6] = i & 1 ? 0xAAAA : 0x5555;
	}
	dump("written directly");
	Setcolor(3, 0x770);
	v_clsvwk(vh);
	graf_mouse(M_ON, 0L);
	fclose(out);
	appl_exit();
	return 0;
}
