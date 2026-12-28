/* GEM on the ST's high resolution screen: what the AES and the VDI draw must
 * be in the bit planes, on the logical screen. The same on an ST (TOS 1.04 in
 * Hatari) and on the 68k layer's ST screen; results in HI68K.OUT. */
#include <stdio.h>
#include <string.h>
#include <gem.h>
#include <osbind.h>

static unsigned char *scr, *other_mem;
static FILE *out;
static int failed;

static void check(const char *what, int ok)
{
	fprintf(out, "%s %s\n", ok ? "ok  " : "FAIL", what);
	fflush(out);
	failed += !ok;
}

static int bit(const unsigned char *s, int x, int y)
{
	return s[y * 80 + (x >> 3)] >> (7 - (x & 7)) & 1;
}

static long count(const unsigned char *s, int x, int y, int w, int h)
{
	long n = 0;
	int i, j;
	for (j = y; j < y + h; j++)
		for (i = x; i < x + w; i++)
			n += bit(s, i, j);
	return n;
}

static OBJECT bar[] = {
	{ -1, 1, 4, G_IBOX, 0, 0, { 0 }, 0, 0, 640, 400 },
	{ 4, 2, 2, G_BOX, 0, 0, { 0x1100 }, 0, 0, 640, 18 },
	{ 1, 3, 3, G_IBOX, 0, 0, { 0 }, 16, 0, 56, 19 },
	{ 2, -1, -1, G_TITLE, 0, 0, { 0 }, 0, 0, 56, 19 },
	{ 0, 5, 5, G_IBOX, 0, 0, { 0 }, 0, 19, 640, 380 },
	{ 4, 6, 13, G_BOX, 0, 0, { 0xFF1100L }, 16, 0, 160, 128 },
	{ 7, -1, -1, G_STRING, 0, 0, { 0 }, 0, 0, 160, 16 },
	{ 8, -1, -1, G_STRING, 0, OS_DISABLED, { 0 }, 0, 16, 160, 16 },
	{ 9, -1, -1, G_STRING, 0, 0, { 0 }, 0, 32, 160, 16 },
	{ 10, -1, -1, G_STRING, 0, 0, { 0 }, 0, 48, 160, 16 },
	{ 11, -1, -1, G_STRING, 0, 0, { 0 }, 0, 64, 160, 16 },
	{ 12, -1, -1, G_STRING, 0, 0, { 0 }, 0, 80, 160, 16 },
	{ 13, -1, -1, G_STRING, 0, 0, { 0 }, 0, 96, 160, 16 },
	{ 5, -1, -1, G_STRING, OF_LASTOB, 0, { 0 }, 0, 112, 160, 16 },
};

static OBJECT box[] = {
	{ -1, 1, 1, G_BOX, 0, 0, { 0x011170L }, 0, 0, 200, 60 },
	{ 0, -1, -1, G_STRING, OF_LASTOB, 0, { 0 }, 20, 20, 160, 16 },
};

int main(void)
{
	short h, w[4], d, i, wi[11], wo[57], win, x, y, cw, ch, pxy[8];
	long n, m;
	unsigned char *page;

	out = fopen("HI68K.OUT", "w");
	appl_init();
	graf_mouse(ARROW, 0);
	h = graf_handle(&cw, &ch, &d, &d);
	for (i = 0; i < 10; i++)
		wi[i] = 1;
	wi[10] = 2;
	v_opnvwk(wi, &h, wo);
	check("640 by 400, two colours", wo[0] == 639 && wo[1] == 399 && wo[13] == 2);
	check("characters 8 by 16", cw == 8 && ch == 16);
	wind_get(0, WF_WORKXYWH, &w[0], &w[1], &w[2], &w[3]);
	check("the desktop is 0, 19, 640, 381", w[0] == 0 && w[1] == 19 && w[2] == 640 && w[3] == 381);
	scr = (unsigned char *)Logbase();

	for (i = 6; i < 14; i++)
		bar[i].ob_spec.free_string = i == 7 ? "--------------------" : "  An item";
	bar[3].ob_spec.free_string = " Title ";
	graf_mouse(M_OFF, 0);
	menu_bar(bar, 1);
	evnt_timer(200);                /* TOS 5 draws it at the next event */
	fprintf(out, "bar:\n");
	for (y = 0; y < 19; y++) {
		for (x = 16; x < 72; x++)
			fputc(bit(scr, x, y) ? '#' : '.', out);
		fputc('\n', out);
	}
	check("the bar's line", count(scr, 0, 18, 640, 1) == 640);
	menu_tnormal(bar, 3, 0);
	evnt_timer(100);
	check("a title turned over", bit(scr, 18, 2) && bit(scr, 69, 16));
	menu_tnormal(bar, 3, 1);
	evnt_timer(100);
	check("and back", !bit(scr, 18, 2) && !bit(scr, 69, 16));

	win = wind_create(NAME | CLOSER, 0, 19, 640, 381);
	wind_set_str(win, WF_NAME, " Hi ");
	wind_open(win, 40, 60, 400, 250);
	evnt_timer(100);
	wind_get(win, WF_WORKXYWH, &w[0], &w[1], &w[2], &w[3]);
	pxy[0] = w[0]; pxy[1] = w[1]; pxy[2] = w[0] + w[2] - 1; pxy[3] = w[1] + w[3] - 1;
	vs_clip(h, 1, pxy);
	vsf_interior(h, 0);
	vsf_perimeter(h, 0);
	vswr_mode(h, 1);
	vr_recfl(h, pxy);
	check("the window's work area is white", count(scr, w[0], w[1], w[2], w[3]) == 0);
	check("the window's title is there", count(scr, 60, 62, 360, w[1] - 64) > 60);

	/* what the planes had, the program's own XOR and the AES's */
	n = count(scr, 0, 0, 640, 400);
	graf_mouse(M_ON, 0);
	graf_mouse(M_OFF, 0);
	check("the pointer leaves nothing", count(scr, 0, 0, 640, 400) == n);

	vsf_interior(h, 1);
	vsf_color(h, 1);
	v_circle(h, w[0] + 100, w[1] + 100, 40);
	m = count(scr, w[0] + 50, w[1] + 50, 101, 101);
	fprintf(out, "circle about 5000: %s\n", m > 4800 && m < 5300 ? "yes" : "no");
	vst_effects(h, 1);
	vst_alignment(h, 0, 5, &d, &d);
	v_gtext(h, w[0] + 200, w[1] + 20, "bold");
	m = count(scr, w[0] + 200, w[1] + 20, 40, 16);
	vst_effects(h, 0);
	v_gtext(h, w[0] + 200, w[1] + 60, "bold");
	n = count(scr, w[0] + 200, w[1] + 60, 40, 16);
	fprintf(out, "plain %ld, bold %ld\n", n, m);

	/* the program's own pixels, and a dialog over them and gone again */
	for (y = 0; y < 8; y++)
		scr[(w[1] + 160 + y) * 80 + 30] = 0xA5;
	Vsync();
	Vsync();
	box[1].ob_spec.free_string = "in the box";
	box[0].ob_x = 300;
	box[0].ob_y = 120;
	objc_draw(box, 0, 8, 0, 0, 640, 400);
	n = count(scr, 320, 140, 80, 16);
	fprintf(out, "box: text %ld\n", n);
	check("the program's pixels stay", scr[(w[1] + 163) * 80 + 30] == 0xA5);

	/* another page to draw on */
	other_mem = (unsigned char *)Malloc(32000L + 256);
	page = (unsigned char *)(((long)other_mem + 255) & ~255L);
	memset(page, 0, 32000);
	n = count(scr, 0, 0, 640, 400);
	Setscreen(page, -1L, -1);
	box[0].ob_x = 100;
	box[0].ob_y = 300;
	objc_draw(box, 0, 8, 0, 0, 640, 400);
	Setscreen(scr, -1L, -1);
	fprintf(out, "page: text %ld\n", count(page, 120, 320, 80, 16));
	check("the screen shown is as it was", count(scr, 0, 0, 640, 400) == n);

	form_center(box, &x, &y, &cw, &ch);
	check("form_center", x + cw / 2 >= 316 && x + cw / 2 <= 324 && y + ch / 2 >= 196 && y + ch / 2 <= 212);
	check("and the box is there", box[0].ob_x >= x && box[0].ob_x <= x + 4 && box[0].ob_y >= y && box[0].ob_y <= y + 4);

	wind_close(win);
	wind_delete(win);
	evnt_timer(100);
	check("the window is gone", count(scr, w[0] + 80, w[1] + 90, 40, 20) < 800);
	menu_bar(bar, 0);
	graf_mouse(M_ON, 0);
	v_clsvwk(h);
	fprintf(out, "%s\n", failed ? "FAILED" : "done");
	fclose(out);
	appl_exit();
	return failed;
}
