/* The GDOS calls a program makes, from one source for the 68000 and native
 * x86: fonts, outline text on the screen, sizes with longs in the arrays,
 * a glyph's outline and bitmap, a page printed to PDF, a memory device.
 * The results go to GDOS.OUT; numbers must not depend on the CPU. */
#include <stdio.h>
#include <string.h>
#include <gem.h>
#include <osbind.h>

static short c[16], ii[256], pi[64], io[256], po[64];
static FILE *out;
static int failed;

#if defined(__i386__) || defined(__x86_64__)
long trap2(long d0, void *d1);
static void vdicall(void *pb) { (void)trap2(115, pb); }
#define LO 0
#define HI 1
#else
static void vdicall(void *pb)
{
	register void *d1 __asm__("d1") = pb;
	__asm__ volatile("moveq #115,%%d0; trap #2" : "+d"(d1) : : "d0", "d2", "a0", "a1", "a2", "memory", "cc");
}
#define HI 0
#define LO 1
#endif

static void v(int op, int h, int npts, int nint)
{
	void *pb[5] = { c, ii, pi, io, po };
	c[0] = op; c[1] = npts; c[2] = 0; c[3] = nint; c[4] = 0; c[6] = h;
	vdicall(pb);
}
static void wrl(short *w, long x) { w[HI] = (short)(x >> 16); w[LO] = (short)x; }
static long rdl(const short *w) { return ((long)w[HI] << 16) | (unsigned short)w[LO]; }

static void check(const char *what, int ok)
{
	fprintf(out, "%s %s\n", ok ? "ok  " : "FAIL", what);
	failed += !ok;
}

static int text(const char *s) { int n; for (n = 0; s[n]; n++) ii[n] = (unsigned char)s[n]; return n; }

static unsigned long sum;
static void add(int b) { sum = (sum * 31 + (b & 0xff)) & 0xffffffffUL; }

int main(void)
{
	static short wi[103], wo[57], ext[8], xy[2 * 400], bez[200];
	static struct { long size; short format, id, index; char s[750]; short n, pts[64]; } xf;
	static unsigned short dump[64];
	short h, d, n, i, id = 0, best = 0, wc, hc, wb, hb;
	char name[34];
	long l;
	MFDB scr = { 0 }, m = { 0 };

	appl_init();
	h = graf_handle(&wc, &hc, &wb, &hb);
	out = fopen("GDOS.OUT", "w");
	for (i = 0; i < 10; i++) wi[i] = 1;
	wi[10] = 2;
	v_opnvwk(wi, &h, wo);
	fprintf(out, "vq_vgdos %lx\n", (unsigned long)vq_vgdos());
	check("a GDOS with outline fonts", vq_vgdos() == 0x5F46534DL);
	n = vst_load_fonts(h, 0);
	fprintf(out, "fonts %d\n", n);
	check("8 outline fonts", n == 8);
	for (i = 1; i <= n + 1; i++) {
		int k = vqt_name(h, i, name);
		fprintf(out, "font %d id %d %s\n", i, k, name);
		if (strstr(name, "Charter") && !best) { best = k; id = i; }
	}
	check("Charter is there", best != 0);
	graf_mouse(M_OFF, 0);
	vswr_mode(h, 1); vsf_color(h, 0); pi[0] = 0; pi[1] = 0; pi[2] = wo[0]; pi[3] = wo[1];
	{ short r[4]; memcpy(r, pi, 8); vr_recfl(h, r); }
	if (n > 8) {                                    /* tried by hand: .FNT fonts in ASSIGN.SYS */
		vst_font(h, vqt_name(h, 2, name));
		vst_point(h, 99, &i, &i, &i, &i);
		vswr_mode(h, 2);
		v_gtext(h, 20, 360, "A bitmap font: ABC xyz 0123");
		vst_effects(h, 1 | 4); v_gtext(h, 20, 420, "bold and slanted"); vst_effects(h, 0);
	}
	vst_font(h, best);

	wrl(ii, 24L << 16 | 0x8000);                   /* vst_arbpt32: 24.5 points */
	v(246, h, 0, 2);
	fprintf(out, "arbpt32 %lx, char %d %d cell %d %d\n", rdl(io), po[0], po[1], po[2], po[3]);
	check("vst_arbpt32 returns 24.5", rdl(io) == (24L << 16 | 0x8000));
	vswr_mode(h, 2);
	v_gtext(h, 20, 60, "Charter 24.5 pt on the screen");
	vqt_extent(h, "Charter 24.5 pt", ext);
	fprintf(out, "extent %d %d\n", ext[2], ext[5]);
	ii[0] = 'W'; v(247, h, 0, 1); fprintf(out, "advance W %d %d %d %d\n", po[0], po[1], po[2], po[3]);
	d = c[5]; c[5] = 1; v(247, h, 0, 1); c[5] = d;  /* Atari Works leaves a 1 there */
	fprintf(out, "advance32 W %lx\n", rdl(po + 4));
	check("both advances agree", (rdl(po + 4) >> 16) == po[0] && ((rdl(po + 4) & 0xffff) >> 2) == po[2]);

	n = text("ftext, rotated:"); pi[0] = 20; pi[1] = 110; v(241, h, 1, n);
	vst_rotation(h, 150); v_gtext(h, 260, 130, "15 degrees"); vst_rotation(h, 0);
	vst_effects(h, 16); v_gtext(h, 20, 170, "outlined"); vst_effects(h, 0);
	vst_color(h, 2); v_gtext(h, 260, 170, "in red"); vst_color(h, 1);

	/* the screen's pixels of the first line, through vro_cpyfm + v_get_pixel */
	for (sum = 0, d = 30; d < 70; d++)
		for (i = 20; i < 340; i++) { short pel, ix; v_get_pixel(h, i, d, &pel, &ix); add(ix != 0); }
	fprintf(out, "screen text %lx\n", sum);

	xf.size = sizeof xf;                            /* vqt_xfntinfo */
	ii[0] = 0x10f; ii[1] = 0; ii[2] = id;
	{ void *p = &xf; short w[2]; memcpy(w, &p, 4); ii[3] = w[0]; ii[4] = w[1]; }
	v(229, h, 0, 5);
	fprintf(out, "xfntinfo format %d id %d index %d '%s' '%s' %d sizes %d %d\n",
	        xf.format, xf.id, xf.index, xf.s, xf.s + 150, xf.n, xf.pts[0], xf.pts[9]);
	check("vqt_xfntinfo", xf.id == best && xf.index == id && xf.n == 10 && xf.pts[9] == 48);

	ii[0] = 'g'; ii[1] = 200;                       /* v_getoutline */
	{ void *p = xy; memcpy(ii + 2, &p, 4); p = bez; memcpy(ii + 4, &p, 4); }
	v(243, h, 0, 6);
	for (sum = 0, i = 0; i < io[0]; i++) { add(xy[2 * i]); add(xy[2 * i + 1]); add(((char *)bez)[i]); }
	fprintf(out, "outline g: %d points, %d,%d %lx\n", io[0], xy[0], xy[1], sum);
	check("v_getoutline has points", io[0] > 10);

	ii[0] = 'R'; v(239, h, 0, 1);                   /* v_getbitmap_info */
	{ void *p; memcpy(&p, io + 10, 4);
	  m.fd_addr = p; m.fd_w = io[0]; m.fd_h = io[1]; m.fd_wdwidth = (io[0] + 15) / 16; m.fd_nplanes = 1; }
	for (sum = 0, i = 0; m.fd_addr && i < m.fd_wdwidth * m.fd_h; i++) {
		add(((unsigned short *)m.fd_addr)[i] >> 8); add(((unsigned short *)m.fd_addr)[i]);
	}
	fprintf(out, "bitmap R %d x %d, advance %lx, words %lx\n", io[0], io[1], rdl(io + 2), sum);
	check("v_getbitmap_info", m.fd_addr != 0 && m.fd_h > 10);
	if (m.fd_addr) {
		short p[8] = { 0, 0, m.fd_w - 1, m.fd_h - 1, 400, 150, 400 + m.fd_w - 1, 150 + m.fd_h - 1 }, col[2] = { 4, 0 };
		vrt_cpyfm(h, 2, p, &m, &scr, col);
	}

	/* the memory device (61): draw in it, show it, read its first words */
	memcpy(ii, wi, 22); ii[0] = 61; pi[0] = 320; pi[1] = 80;
	v(1, 0, 1, 11);
	d = c[6];
	{ void *p; memcpy(&p, c, 4); m.fd_addr = p; }
	check("memory device opens", d > 0);
	if (d > 0) {
		short p[8] = { 0, 0, 319, 79, 20, 200, 339, 279 }, col[2] = { 1, 0 }, box[4] = { 3, 2, 100, 20 };
		m.fd_w = 320; m.fd_h = 80; m.fd_wdwidth = 20; m.fd_nplanes = 1; m.fd_stand = 0;
		vsf_interior(d, 2); vsf_style(d, 4); vsf_color(d, 1); vr_recfl(d, box);
		vst_load_fonts(d, 0); vst_font(d, best); vst_point(d, 24, &i, &i, &i, &i);
		v_gtext(d, 10, 60, "memory device");
		for (sum = 0, l = 0; l < 20L * 80; l++) { unsigned short w = ((unsigned short *)m.fd_addr)[l]; add(w >> 8); add(w); }
		fprintf(out, "memory device %lx\n", sum);
		vrt_cpyfm(h, 1, p, &m, &scr, col);
		v_clswk(d);
	}

	/* the printer (21): a page to PDF */
	memset(wo, 0, sizeof wo);
	wi[0] = 21; v_opnwk(wi, &d, wo); wi[0] = 1;
	fprintf(out, "printer %d x %d\n", wo[0], wo[1]);
	check("printer opens", d > 0);
	if (d > 0) {
		short box[4] = { 300, 1200, 2400, 1260 };
		vst_load_fonts(d, 0); vst_font(d, best); vst_point(d, 36, &i, &i, &i, &i);
		v_gtext(d, 300, 1000, "Printed by XGDOS on TOS/x86");
		vsf_interior(d, 1); vsf_color(d, 2); vr_recfl(d, box);
		for (i = 0; i < 64; i++) dump[i] = i & 4 ? 0xF00F : 0x0FF0;
		m.fd_addr = dump; m.fd_w = 16; m.fd_h = 64; m.fd_wdwidth = 1; m.fd_nplanes = 1; m.fd_stand = 0;
		{ short p[8] = { 0, 0, 15, 63, 300, 1500, 315, 1563 }, col[2] = { 1, 0 }; vrt_cpyfm(d, 1, p, &m, &scr, col); }
		v_updwk(d);
		v_clswk(d);
	}
	vst_unload_fonts(h, 0);
	graf_mouse(M_ON, 0);
	fprintf(out, "GDOS: %d failed\n", failed);
	fclose(out);
	evnt_timer(30000);                      /* the picture is taken meanwhile (tests/m68k.sh, gdos-smooth) */
	v_clsvwk(h);
	appl_exit();
	return 0;
}
