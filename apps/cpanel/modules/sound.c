/* SOUND.CPX: how loud everything is (XBIOS X_VOLUME, tos/volume.h). Five sliders, heard while they are moved; Save
 * keeps them in the module's settings, and at the start the module puts them back (its header says bootinit). */
#include "gem.h"
#include "cpx.h"
#include "../../../include/tos/volume.h"

extern long __x86_trap14(long op, ...);
#define STEP 5                          /* percent for an arrow */

static const char *const names[NVOL] = { "Master", "System", "Effects", "Music", "CD" };
static char value[NVOL][5];
static WORD vol[NVOL], entry[NVOL];
static XCPB *xc;
static CPXINFO info;

/* the form: title, and for each volume its name, two arrows, a track with its thumb, a number; then the buttons */
enum { O_ROOT, O_TITLE, O_ROW };
#define PER 6
#define O_NAME(i)  (O_ROW + (i) * PER)
#define O_LESS(i)  (O_NAME(i) + 1)
#define O_TRACK(i) (O_NAME(i) + 2)
#define O_THUMB(i) (O_NAME(i) + 3)
#define O_MORE(i)  (O_NAME(i) + 4)
#define O_VALUE(i) (O_NAME(i) + 5)
enum { O_TEST = O_ROW + NVOL * PER, O_SAVE, O_OK, O_CANCEL, NOBS };
static OBJECT form[NOBS];

static long call(long op, long which, long v) { return __x86_trap14(X_VOLUME, op, which, v); }

static void number(WORD i)
{
	WORD v = vol[i];
	value[i][0] = (char)(v >= 100 ? '1' : ' ');
	value[i][1] = (char)(v >= 10 ? '0' + v / 10 % 10 : ' ');
	value[i][2] = (char)('0' + v % 10);
	value[i][3] = '%';
}

static void ob(WORD n, WORD parent, WORD type, WORD flags, WORD state, long spec, WORD x, WORD y, WORD w, WORD h)
{
	OBJECT *o = &form[n];
	o->ob_next = o->ob_head = o->ob_tail = -1;
	o->ob_type = type;
	o->ob_flags = flags;
	o->ob_state = state;
	o->ob_spec.index = spec;
	o->ob_x = x;
	o->ob_y = y;
	o->ob_width = w;
	o->ob_height = h;
	if (parent >= 0)
		objc_add(form, parent, n);
}

static void make(const GRECT *r)
{
	WORD cw, ch, bw, bh, i, y, bh2, tx, tw;
	graf_handle(&cw, &ch, &bw, &bh);
	bh2 = (WORD)(ch + 2);
	tx = (WORD)(11 * cw);
	tw = (WORD)(r->g_w - tx - 8 * cw);
	ob(O_ROOT, -1, G_BOX, NONE, NORMAL, 0x00001100L, r->g_x, r->g_y, r->g_w, r->g_h);
	ob(O_TITLE, 0, G_STRING, NONE, NORMAL, (long)"Volume", cw, ch / 2, (WORD)(6 * cw), ch);
	for (i = 0; i < NVOL; i++) {
		y = (WORD)(2 * ch + i * (r->g_h - 4 * ch - 8) / NVOL);
		number(i);
		ob(O_NAME(i), 0, G_STRING, NONE, NORMAL, (long)names[i], cw, (WORD)(y + 1), (WORD)(7 * cw), ch);
		ob(O_LESS(i), 0, G_BOXCHAR, TOUCHEXIT, NORMAL, 0x04FF1100L, (WORD)(tx - 2 * cw), y, (WORD)(2 * cw), bh2);
		ob(O_TRACK(i), 0, G_BOX, TOUCHEXIT, NORMAL, 0x00011111L, tx, y, tw, bh2);
		ob(O_THUMB(i), O_TRACK(i), G_BOX, TOUCHEXIT, NORMAL, 0x00011100L, 0, 0, (WORD)(2 * cw), bh2);
		ob(O_MORE(i), 0, G_BOXCHAR, TOUCHEXIT, NORMAL, 0x03FF1100L, (WORD)(tx + tw), y, (WORD)(2 * cw), bh2);
		ob(O_VALUE(i), 0, G_STRING, NONE, NORMAL, (long)value[i], (WORD)(tx + tw + 3 * cw - cw / 2), (WORD)(y + 1), (WORD)(4 * cw), ch);
	}
	y = (WORD)(r->g_h - ch - 8);
	ob(O_TEST, 0, G_BUTTON, SELECTABLE | EXIT, NORMAL, (long)"Test", cw, y, (WORD)(6 * cw), (WORD)(ch + 2));
	ob(O_SAVE, 0, G_BUTTON, SELECTABLE | EXIT, NORMAL, (long)"Save", (WORD)(8 * cw + cw / 2), y, (WORD)(6 * cw), (WORD)(ch + 2));
	ob(O_OK, 0, G_BUTTON, SELECTABLE | EXIT | DEFAULT, NORMAL, (long)"OK", (WORD)(16 * cw), y, (WORD)(6 * cw), (WORD)(ch + 2));
	ob(O_CANCEL, 0, G_BUTTON, SELECTABLE | EXIT | LASTOB, NORMAL, (long)"Cancel", (WORD)(r->g_w - 8 * cw), y, (WORD)(7 * cw), (WORD)(ch + 2));
}

/* from the window's rectangles only */
static void draw(WORD n, const GRECT *part)
{
	GRECT a, r;
	WORD more;
	objc_offset(form, n, &a.g_x, &a.g_y);
	a.g_w = form[n].ob_width;
	a.g_h = form[n].ob_height;
	if (part)
		a = *part;
	for (more = cpx_first_rect(xc, &a, &r); more; more = cpx_next_rect(xc, &r))
		objc_draw(form, 0, MAX_DEPTH, r.g_x, r.g_y, r.g_w, r.g_h);
}

static WORD now;                        /* the one that is being moved */

static void moved(uint32_t pb)
{
	(void)pb;
	call(1, now, vol[now]);
	number(now);
	draw(O_VALUE(now), 0);
}

static void place(WORD i) { cpx_sl_xy(xc, form, O_TRACK(i), O_THUMB(i), vol[i], 0, 100, SL_HORIZONTAL, 0); }

static void set_all(const WORD *v)
{
	WORD i;
	for (i = 0; i < NVOL; i++)
		call(1, i, v[i]);
}

static SAVEDS void sd_call(uint32_t at)
{
	CPXPB *pb = (CPXPB *)at;
	char *keep;
	WORD i, o, msg[8], done = 0;
	xc = (XCPB *)pb->xcpb;
	keep = (char *)xc->buffer;
	pb->ret = 0;
	if (xc->booting) {
		if (keep[0] == 1)
			for (i = 0; i < NVOL; i++)
				call(1, i, keep[1 + i]);
		return;
	}
	for (i = 0; i < NVOL; i++) {
		long v = call(0, i, 0);
		if (v < 0 || v > 100) {
			form_alert(1, "[1][This TOS has no volumes|to set yet.][ OK ]");
			return;
		}
		entry[i] = vol[i] = (WORD)v;
	}
	make(&pb->rect);
	for (i = 0; i < NVOL; i++)
		place(i);
	draw(O_ROOT, 0);
	while (!done) {
		o = cpx_xform_do(xc, form, 0, msg);
		if (o == -1) {
			if (msg[0] == CT_KEY)
				continue;
			if (msg[0] == AC_CLOSE)
				set_all(entry);
			return;
		}
		o &= 0x7FFF;
		if (o >= O_ROW && o < O_TEST) {
			now = (WORD)((o - O_ROW) / PER);
			switch ((o - O_ROW) % PER) {
			case 1: case 4:
				i = (WORD)((o - O_ROW) % PER == 1 ? -STEP : STEP);
				cpx_sl_arrow(xc, form, O_TRACK(now), O_THUMB(now), o, i, 0, 100, &vol[now], SL_HORIZONTAL, moved);
				break;
			case 3:
				cpx_sl_drag(xc, form, O_TRACK(now), O_THUMB(now), 0, 100, &vol[now], SL_HORIZONTAL, moved);
				break;
			case 2: {                       /* beside the thumb: a step of 20 that way */
				WORD x, y, mx, my, b, k;
				graf_mkstate(&mx, &my, &b, &k);
				objc_offset(form, O_THUMB(now), &x, &y);
				i = (WORD)(mx < x ? -20 : 20);
				cpx_sl_arrow(xc, form, O_TRACK(now), O_THUMB(now), 0, i, 0, 100, &vol[now], SL_HORIZONTAL, moved);
				break;
			}
			}
			continue;
		}
		form[o].ob_state &= (WORD)~SELECTED;
		draw(o, 0);
		switch (o) {
		case O_TEST:
			Bconout(2, 7);
			break;
		case O_SAVE:
			keep[0] = 1;
			for (i = 0; i < NVOL; i++)
				keep[1 + i] = (char)vol[i];
			xc->CPX_Save((uint32_t)xc);
			break;
		case O_CANCEL:
			set_all(entry);
			done = 1;
			break;
		case O_OK:
			done = 1;
		}
	}
}

CPX_ENTRY CPXINFO *cpx_init(XCPB *pb)
{
	(void)pb;
	info.cpx_call = sd_call;
	return &info;
}
