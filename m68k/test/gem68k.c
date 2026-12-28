/*
 * GEM68K.PRG: the AES and VDI from a program's side. The same source is
 * built for the 68000 and for gem4x86; what it writes to GEM68K.OUT must be
 * the same (tests/m68k.sh), and all "ok" on an Atari (TOS 4.04 in Hatari).
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <gem.h>

static FILE *out;
static int bad;
static void check(int ok, const char *what)
{
	if (!ok)
		bad++;
	fprintf(out, "%s %s\n", ok ? "ok  " : "FAIL", what);
}

static short vh, wout[57], planes;
static char text[12] = "abc", tmplt[] = "Name: ________", valid[] = "XXXXXXXX";
static TEDINFO ted = { text, tmplt, valid, 3, 0, 0, 0x1180, 0, 0, 9, 15 };
static struct { int calls; long parm; short obj, w, h; OBJECT *tree; short prev, curr; } ud;

static short __CDECL draw(PARMBLK *pb)
{
	short xy[4];
	ud.calls++;
	ud.parm = pb->pb_parm;
	ud.obj = pb->pb_obj;
	ud.w = pb->pb_w;
	ud.h = pb->pb_h;
	ud.tree = pb->pb_tree;
	ud.prev = pb->pb_prevstate;
	ud.curr = pb->pb_currstate;
	xy[0] = pb->pb_x;
	xy[1] = pb->pb_y;
	xy[2] = pb->pb_x + pb->pb_w - 1;
	xy[3] = pb->pb_y + pb->pb_h - 1;
	vsf_color(vh, 2);
	vsf_interior(vh, 1);
	vr_recfl(vh, xy);
	return 0;
}
static USERBLK ub = { draw, 0x12345678L };

static OBJECT tree[] = {
	{ -1, 1, 4, G_BOX, OF_NONE, OS_NORMAL, { 0x00021100L }, 100, 100, 200, 120 },
	{ 2, -1, -1, G_BUTTON, OF_SELECTABLE | OF_EXIT, OS_NORMAL, { 0 }, 10, 10, 80, 20 },
	{ 3, -1, -1, G_USERDEF, OF_NONE, OS_NORMAL, { 0 }, 10, 40, 40, 30 },
	{ 4, -1, -1, G_FTEXT, OF_EDITABLE, OS_NORMAL, { 0 }, 10, 80, 120, 16 },
	{ 0, -1, -1, G_STRING, OF_LASTOB, OS_DISABLED, { 0 }, 10, 100, 80, 16 },
};

/* The colour of a pixel by copying it, whatever the screen's format. */
static int same_pixel(int x1, int y1, int x2, int y2)
{
	static short b1[64], b2[64];
	MFDB scr = { 0 }, m = { 0 };
	short p[8];
	m.fd_w = 16;
	m.fd_h = 1;
	m.fd_wdwidth = 1;
	m.fd_nplanes = planes;
	memset(b1, 0, sizeof b1);
	memset(b2, 0, sizeof b2);
	p[4] = p[5] = p[6] = p[7] = 0;
	p[0] = p[2] = (short)x1;
	p[1] = p[3] = (short)y1;
	m.fd_addr = b1;
	vro_cpyfm(vh, S_ONLY, p, &scr, &m);
	p[0] = p[2] = (short)x2;
	p[1] = p[3] = (short)y2;
	m.fd_addr = b2;
	vro_cpyfm(vh, S_ONLY, p, &scr, &m);
	return !memcmp(b1, b2, sizeof b1);
}

static void bar(int x, int y, int w, int h, int color)
{
	short xy[4] = { (short)x, (short)y, (short)(x + w - 1), (short)(y + h - 1) };
	vsf_interior(vh, 1);
	vsf_color(vh, (short)color);
	vr_recfl(vh, xy);
}

int main(void)
{
	short win[16], i, x, y, w, h, msg[8], id, wh, d;
	static short mask[16], col[2] = { 1, 0 };
	short p[8];
	MFDB scr = { 0 }, src = { 0 };

	out = fopen("GEM68K.OUT", "w");
	if (!out)
		return 1;
	id = appl_init();
	check(id >= 0 && aes_global[0] >= 0x300 && aes_global[2] == id, "appl_init and the global array");
	vh = graf_handle(&d, &d, &d, &d);
	for (i = 0; i < 10; i++)
		win[i] = 1;
	win[10] = 2;
	v_opnvwk(win, &vh, wout);
	check(vh > 0 && wout[0] >= 319 && wout[13] >= 2, "v_opnvwk");
	{
		short ext[57];
		vq_extnd(vh, 1, ext);
		planes = ext[4];
	}
	graf_mouse(M_OFF, NULL);

	/* trees: what the AES changes comes back, what we change goes in */
	tree[1].ob_spec.free_string = (char *)"Button";
	tree[2].ob_spec.userblk = &ub;
	tree[3].ob_spec.tedinfo = &ted;
	tree[4].ob_spec.free_string = (char *)"A string";
	bar(90, 90, 240, 150, 0);
	check(objc_draw(tree, 0, 8, 0, 0, 640, 400) != 0, "objc_draw");
	check(ud.calls == 1 && ud.parm == 0x12345678L && ud.obj == 2 && ud.w == 40 && ud.h == 30, "a user object's parameters");
	check(ud.tree == tree, "and its tree");
	bar(20, 20, 8, 8, 2);
	check(same_pixel(120, 150, 22, 22), "and what it drew");
	check(objc_offset(tree, 2, &x, &y) && x == 110 && y == 140, "objc_offset");
	check(objc_find(tree, 0, 8, 115, 115) == 1 && objc_find(tree, 0, 8, 5, 5) == -1, "objc_find");
	objc_change(tree, 1, 0, 0, 0, 640, 400, OS_SELECTED, 0);
	check(tree[1].ob_state == OS_SELECTED, "objc_change's new state");
	tree[1].ob_state = OS_NORMAL;
	objc_change(tree, 2, 0, 0, 0, 640, 400, OS_SELECTED, 1);
	check(ud.calls == 2 && ud.prev == OS_NORMAL && ud.curr == OS_SELECTED && tree[1].ob_state == OS_NORMAL,
	      "a user object told of its new state");
	tree[4].ob_flags &= ~OF_LASTOB;
	tree[4].ob_flags |= OF_LASTOB;
	check(objc_delete(tree, 3) && tree[2].ob_next == 4 && tree[0].ob_tail == 4, "objc_delete");
	check(objc_add(tree, 0, 3) && tree[4].ob_next == 3 && tree[3].ob_next == 0 && tree[0].ob_tail == 3, "objc_add");
	d = 3;
	objc_edit(tree, 3, 0, &d, ED_INIT);
	objc_edit(tree, 3, 0x2064, &d, ED_CHAR);
	check(d == 4 && !strcmp(text, "abcd"), "objc_edit types into the text");
	objc_edit(tree, 3, 0, &d, ED_END);
	form_center(tree, &x, &y, &w, &h);
	check(tree[0].ob_x > 0 && tree[0].ob_x != 100 && w >= 200 && h >= 120, "form_center moves the tree");

	/* menus */
	menu_ienable(tree, 4, 1);
	check(tree[4].ob_state == OS_NORMAL, "menu_ienable");
	menu_icheck(tree, 4, 1);
	check(tree[4].ob_state == OS_CHECKED, "menu_icheck");
	menu_text(tree, 1, "Other");
	check(!strcmp(tree[1].ob_spec.free_string, "Button") || !strcmp(tree[1].ob_spec.free_string, "Other"), "menu_text");

	/* windows, messages */
	wind_get(0, WF_WORKXYWH, &x, &y, &w, &h);
	check(x == 0 && y > 0 && w == wout[0] + 1 && y + h == wout[1] + 1, "wind_get of the desktop");
	wh = wind_create(NAME | MOVER, 50, 50, 200, 100);
	wind_set_str(wh, WF_NAME, "GEM68K");
	wind_open(wh, 50, 50, 200, 100);
	wind_get(wh, WF_CURRXYWH, &x, &y, &w, &h);
	check(wh > 0 && x == 50 && y == 50 && w == 200 && h == 100, "a window's position");
	for (i = 0; i < 8; i++)
		msg[i] = (short)(0x1230 + i);
	msg[1] = id;
	msg[2] = 0;
	appl_write(id, 16, msg);
	for (i = 0; i < 20; i++) {
		short m[8];
		int ev = evnt_multi(MU_MESAG | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, m, 50L, &d, &d, &d, &d, &d, &d);
		if ((ev & MU_MESAG) && m[0] == 0x1230) {
			check(!memcmp(m, msg, 16), "a message to ourselves");
			break;
		}
	}
	if (i == 20)
		check(0, "a message to ourselves");
	wind_close(wh);
	wind_delete(wh);

	/* rasters */
	for (i = 0; i < 16; i++)
		mask[i] = (short)0xF00F;
	src.fd_addr = mask;
	src.fd_w = 16;
	src.fd_h = 16;
	src.fd_wdwidth = 1;
	src.fd_nplanes = 1;
	p[0] = p[1] = 0;
	p[2] = p[3] = 15;
	p[4] = 200;
	p[5] = 170;
	p[6] = 215;
	p[7] = 185;
	bar(20, 20, 8, 8, 1);
	bar(40, 20, 8, 8, 0);
	vrt_cpyfm(vh, MD_REPLACE, p, &src, &scr, col);
	check(same_pixel(200, 175, 22, 22) && same_pixel(204, 175, 42, 22) && same_pixel(211, 175, 42, 22) &&
	      same_pixel(215, 175, 22, 22), "vrt_cpyfm: the bits in their places");
	check(mask[0] == (short)0xF00F && mask[15] == (short)0xF00F, "and the mask as it was");
	{       /* a picture in standard form to the screen's, and back */
		short *a = calloc((size_t)planes, 32), *b = calloc((size_t)planes, 32), *c = calloc((size_t)planes, 32);
		MFDB sa = src, sb = src, sc = src;
		for (i = 0; i < 16 * planes; i++)
			a[i] = (short)(i * 1237 + 11);
		sa.fd_addr = a;
		sa.fd_stand = 1;
		sa.fd_nplanes = sb.fd_nplanes = sc.fd_nplanes = planes;
		sb.fd_addr = b;
		sc.fd_addr = c;
		sc.fd_stand = 1;
		vr_trnfm(vh, &sa, &sb);
		vro_cpyfm(vh, S_ONLY, p, &sb, &scr);
		memset(b, 0, (size_t)planes * 32);
		{
			short q[8] = { 200, 170, 215, 185, 0, 0, 15, 15 };
			vro_cpyfm(vh, S_ONLY, q, &scr, &sb);
		}
		vr_trnfm(vh, &sb, &sc);
		check(!memcmp(a, c, (size_t)planes * 32), "vr_trnfm to the screen and back");
	}

#ifdef __m68k__
	{       /* the Atari's copies do not look at a form's height: PageStream's is one short */
		short *a = calloc((size_t)planes, 2 * 17), q[8] = { 200, 170, 215, 186, 0, 0, 15, 16 };
		MFDB s16 = src;
		s16.fd_addr = a;
		s16.fd_nplanes = planes;
		s16.fd_h = 16;
		for (i = 0; i < 17 * planes; i++)
			a[i] = 0x5A5A;
		vro_cpyfm(vh, ALL_BLACK, q, &scr, &s16);
		for (i = 16 * planes; i < 17 * planes && a[i] == -1; i++)
			;
		check(i == 17 * planes, "a copy past the form's height");
	}
#endif
	{       /* text */
		short e[8], c, l, r;
		vqt_extent(vh, "Extent", e);
		vqt_width(vh, 'W', &c, &l, &r);
		check(e[2] - e[0] == 6 * c && c > 0, "vqt_extent");
	}
	fprintf(out, "GEM68K: %d failed\n", bad);
	fclose(out);
	graf_mouse(M_ON, NULL);
	v_clsvwk(vh);
	appl_exit();
	return bad;
}
