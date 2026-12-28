/* KEYBOARD.CPX: the keyboard's layout (XBIOS X_KEYB, tos/keytbl.h) and its repeat (Kbrate). Everything is in use at
 * once, and there is a line to try it on; Save keeps it, and at the start it is put back (bootinit). */
#include "gem.h"
#include "cpx.h"

extern long __x86_trap14(long op, ...);
#define X_KEYB 0x5611
#define TRY 28

static XCPB *xc;
static CPXINFO mod;
static char name[34], wait_[8], rate[8], try[TRY + 1], blank[TRY + 1], any[TRY + 1];
static TEDINFO te;
static WORD now, delay, speed;          /* the layout; 50ths of a second before the first repeat; 11 - those between two */
static WORD was[3];

enum { O_ROOT, O_TLAY, O_PREV, O_NAME, O_NEXT, O_TDEL, O_LESSD, O_TRACKD, O_THUMBD, O_MORED, O_VALD,
       O_TREP, O_LESSR, O_TRACKR, O_THUMBR, O_MORER, O_VALR, O_TTRY, O_TRY, O_SAVE, O_OK, O_CANCEL, NOBS };
static OBJECT form[NOBS];

static long keyb(long op, long n, void *p) { return __x86_trap14((long)X_KEYB, op, n, p); }

static void ob(WORD n, WORD parent, WORD type, WORD flags, long spec, WORD x, WORD y, WORD w, WORD h)
{
	OBJECT *o = &form[n];
	o->ob_next = o->ob_head = o->ob_tail = -1;
	o->ob_type = type;
	o->ob_flags = flags;
	o->ob_state = NORMAL;
	o->ob_spec.index = spec;
	o->ob_x = x;
	o->ob_y = y;
	o->ob_width = w;
	o->ob_height = h;
	if (parent >= 0)
		objc_add(form, parent, n);
}

static void texts(void)
{
	char b[32];
	WORD i, v = (WORD)(50 / (11 - speed));
	keyb(1, now, b);
	for (i = 0; i < 22 && (name[i] = b[10 + i]) != 0; i++)
		;
	while (i < 22)
		name[i++] = ' ';
	name[i] = 0;
	wait_[0] = (char)('0' + delay / 50);
	wait_[1] = '.';
	wait_[2] = (char)('0' + delay % 50 / 5);
	wait_[3] = ' ';
	wait_[4] = 's';
	rate[0] = v >= 10 ? (char)('0' + v / 10) : ' ';
	rate[1] = (char)('0' + v % 10);
	rate[2] = '/';
	rate[3] = 's';
}

static void row(WORD first, const char *what, const char *value, WORD y, WORD w, WORD cw, WORD ch)
{
	WORD tx = (WORD)(11 * cw), tw = (WORD)(w - tx - 9 * cw), h = (WORD)(ch + 2);
	ob(first, 0, G_STRING, NONE, (long)what, cw, (WORD)(y + 1), (WORD)(7 * cw), ch);
	ob((WORD)(first + 1), 0, G_BOXCHAR, TOUCHEXIT, 0x04FF1100L, (WORD)(tx - 2 * cw), y, (WORD)(2 * cw), h);
	ob((WORD)(first + 2), 0, G_BOX, TOUCHEXIT, 0x00011111L, tx, y, tw, h);
	ob((WORD)(first + 3), (WORD)(first + 2), G_BOX, TOUCHEXIT, 0x00011100L, 0, 0, (WORD)(2 * cw), h);
	ob((WORD)(first + 4), 0, G_BOXCHAR, TOUCHEXIT, 0x03FF1100L, (WORD)(tx + tw), y, (WORD)(2 * cw), h);
	ob((WORD)(first + 5), 0, G_STRING, NONE, (long)value, (WORD)(tx + tw + 3 * cw), (WORD)(y + 1), (WORD)(5 * cw), ch);
}

static void make(const GRECT *r)
{
	WORD cw, ch, bw, bh, i, y, h;
	graf_handle(&cw, &ch, &bw, &bh);
	h = (WORD)(ch + 2);
	ob(O_ROOT, -1, G_BOX, NONE, 0x00001100L, r->g_x, r->g_y, r->g_w, r->g_h);
	ob(O_TLAY, 0, G_STRING, NONE, (long)"Layout", cw, 4, (WORD)(6 * cw), ch);
	y = (WORD)(ch + 6);
	ob(O_PREV, 0, G_BOXCHAR, TOUCHEXIT, 0x04FF1100L, cw, y, (WORD)(2 * cw), h);
	ob(O_NAME, 0, G_STRING, NONE, (long)name, (WORD)(4 * cw), (WORD)(y + 1), (WORD)(22 * cw), ch);
	ob(O_NEXT, 0, G_BOXCHAR, TOUCHEXIT, 0x03FF1100L, (WORD)(r->g_w - 3 * cw), y, (WORD)(2 * cw), h);
	row(O_TDEL, "Delay", wait_, (WORD)(y + h + 8), r->g_w, cw, ch);
	row(O_TREP, "Repeat", rate, (WORD)(y + 2 * h + 12), r->g_w, cw, ch);
	y = (WORD)(y + 3 * h + 20);
	ob(O_TTRY, 0, G_STRING, NONE, (long)"Try it:", cw, y, (WORD)(7 * cw), ch);
	for (i = 0; i < TRY; i++) {
		blank[i] = '_';
		any[i] = 'X';
	}
	te.te_ptext = try;
	te.te_ptmplt = blank;
	te.te_pvalid = any;
	te.te_font = 3;
	te.te_color = 0x1180;
	te.te_txtlen = te.te_tmplen = TRY + 1;
	ob(O_TRY, 0, G_FTEXT, EDITABLE, (long)&te, cw, (WORD)(y + ch + 2), (WORD)(TRY * cw), ch);
	y = (WORD)(r->g_h - ch - 6);
	ob(O_SAVE, 0, G_BUTTON, SELECTABLE | EXIT, (long)"Save", cw, y, (WORD)(7 * cw), h);
	ob(O_OK, 0, G_BUTTON, SELECTABLE | EXIT | DEFAULT, (long)"OK", (WORD)(12 * cw), y, (WORD)(7 * cw), h);
	ob(O_CANCEL, 0, G_BUTTON, SELECTABLE | EXIT | LASTOB, (long)"Cancel", (WORD)(r->g_w - 8 * cw), y, (WORD)(7 * cw), h);
}

static void draw(WORD n)                /* from the window's rectangles only */
{
	GRECT a, r;
	WORD more;
	objc_offset(form, n, &a.g_x, &a.g_y);
	a.g_w = form[n].ob_width;
	a.g_h = form[n].ob_height;
	for (more = cpx_first_rect(xc, &a, &r); more; more = cpx_next_rect(xc, &r))
		objc_draw(form, 0, MAX_DEPTH, r.g_x, r.g_y, r.g_w, r.g_h);
}

static void use(void)
{
	keyb(3, now, 0);
	Kbrate(delay, 11 - speed);
}

static void moved(uint32_t pb)
{
	(void)pb;
	use();
	texts();
	draw(O_VALD);
	draw(O_VALR);
}

static void slider(WORD o, WORD first, WORD *v, WORD min, WORD max)
{
	WORD track = (WORD)(first + 2), thumb = (WORD)(first + 3), x, y, mx, my, b, k;
	switch (o - first) {
	case 1: case 4:
		cpx_sl_arrow(xc, form, track, thumb, o, (WORD)(o - first == 1 ? -1 : 1), min, max, v, SL_HORIZONTAL, moved);
		break;
	case 3:
		cpx_sl_drag(xc, form, track, thumb, min, max, v, SL_HORIZONTAL, moved);
		break;
	case 2:
		graf_mkstate(&mx, &my, &b, &k);
		objc_offset(form, thumb, &x, &y);
		cpx_sl_arrow(xc, form, track, thumb, 0, (WORD)(mx < x ? -(max / 5) : max / 5), min, max, v, SL_HORIZONTAL, moved);
	}
}

static SAVEDS void kb_call(uint32_t at)
{
	CPXPB *pb = (CPXPB *)at;
	char *keep, b[32];
	WORD o, i, n, msg[8];
	long r;
	xc = (XCPB *)pb->xcpb;
	keep = (char *)xc->buffer;
	pb->ret = 0;
	n = (WORD)keyb(0, 0, 0);
	if (xc->booting) {
		if (keep[0] == 1 && n > 0) {
			keep[13] = 0;
			if ((r = keyb(4, 0, keep + 4)) >= 0)
				keyb(3, r, 0);
			Kbrate(keep[1], keep[2]);
		}
		return;
	}
	if (n <= 0 || n > 200) {
		form_alert(1, "[1][This TOS has only one|keyboard layout.][ OK ]");
		return;
	}
	now = was[0] = (WORD)keyb(2, 0, 0);
	r = Kbrate(-1, -1);
	delay = was[1] = (WORD)(r >> 8 & 255);
	i = (WORD)(r & 255);
	speed = was[2] = (WORD)(11 - (i < 1 ? 1 : i > 10 ? 10 : i));
	if (delay < 5)
		delay = 5;
	if (delay > 50)
		delay = 50;
	try[0] = 0;
	texts();
	make(&pb->rect);
	cpx_sl_xy(xc, form, O_TRACKD, O_THUMBD, delay, 5, 50, SL_HORIZONTAL, 0);
	cpx_sl_xy(xc, form, O_TRACKR, O_THUMBR, speed, 1, 10, SL_HORIZONTAL, 0);
	draw(O_ROOT);
	for (;;) {
		o = cpx_xform_do(xc, form, 0, msg);
		if (o == -1 && msg[0] == CT_KEY)
			continue;
		if (o == -1 && msg[0] != AC_CLOSE)
			return;
		if (o == -1 || (o & 0x7FFF) == O_CANCEL) {
			now = was[0];
			delay = was[1];
			speed = was[2];
			use();
			return;
		}
		o &= 0x7FFF;
		if (o == O_PREV || o == O_NEXT) {
			now = (WORD)((now + (o == O_NEXT ? 1 : n - 1)) % n);
			use();
			texts();
			draw(O_NAME);
			mt_evnt_timer(200UL, aes_global);
		} else if (o >= O_TDEL && o <= O_VALD)
			slider(o, O_TDEL, &delay, 5, 50);
		else if (o >= O_TREP && o <= O_VALR)
			slider(o, O_TREP, &speed, 1, 10);
		else {
			form[o].ob_state &= (WORD)~SELECTED;
			if (o == O_OK)
				return;
			draw(o);
			if (o == O_SAVE) {
				memset(keep, 0, 64);
				keep[0] = 1;
				keep[1] = (char)delay;
				keep[2] = (char)(11 - speed);
				keyb(1, now, b);
				memcpy(keep + 4, b, 10);
				xc->CPX_Save((uint32_t)xc);
			}
		}
	}
}

CPX_ENTRY CPXINFO *cpx_init(XCPB *pb)
{
	(void)pb;
	mod.cpx_call = kb_call;
	return &mod;
}
