/* JOYSTICK.CPX: the stick at the game port, live: where it is, its buttons, and its hat; and calibrating it. The kernel does
 * the rest (tos/joy.h, X_JOYCAL), so every program has it. An event CPX: a timer looks at the stick 20 times a second.
 * (Hold it in the middle, not let go: a force feedback stick has no spring and falls over without its motors.)
 * Save keeps the places in the module's settings, and at the start the module sets them again. */
#include <string.h>
#include "gem.h"
#include "cpx.h"
#include "../../../include/tos/joy.h"

extern long __x86_trap14(long op, ...);

enum { O_ROOT, O_NAME, O_FIELD, O_SPOT, O_TWIST, O_TWISTAT, O_THROT, O_THROTAT, O_HAT, O_HATAT, O_BUTTON, O_TEXT = O_BUTTON + 9, O_NEXT, O_SAVE, O_OK, O_CANCEL, NOBS };
static OBJECT form[NOBS];
static XCPB *xc;
static CPXINFO info;
static struct joy j;
static struct joycal cal, entry, found;
static const struct joycal none;
static WORD step;                       /* 1: at rest; 2: round and round */
static WORD F = 88;                     /* the field, pixels */
#define SPOT 7
#define BAR 9

static const char *const say[3] = { "Move it, press everything.", "Hold it in the middle and Next", "Move all to its ends, then Next" };

static void ob(WORD n, WORD parent, WORD type, WORD flags, WORD state, long spec, WORD x, WORD y, WORD w, WORD h)
{
	OBJECT *o = &form[n];
	o->ob_next = o->ob_head = o->ob_tail = -1;
	o->ob_type = type; o->ob_flags = flags; o->ob_state = state; o->ob_spec.index = spec;
	o->ob_x = x; o->ob_y = y; o->ob_width = w; o->ob_height = h;
	if (parent >= 0) objc_add(form, parent, n);
}

static const char *name(void) { return j.type == 2 ? "A digital SideWinder" : j.type == 1 ? "An ordinary joystick" : "There is no joystick."; }

static void make(const GRECT *r)
{
	WORD cw, ch, bw, bh, i, x, y;
	graf_handle(&cw, &ch, &bw, &bh);
	F = (WORD)(r->g_h - 5 * ch - 24);
	if (F > 100) F = 100;
	ob(O_ROOT, -1, G_BOX, NONE, NORMAL, 0x00001100L, r->g_x, r->g_y, r->g_w, r->g_h);
	ob(O_NAME, 0, G_STRING, NONE, NORMAL, (long)name(), cw, 4, (WORD)(24 * cw), ch);
	y = (WORD)(ch + 8);
	ob(O_FIELD, 0, G_BOX, NONE, NORMAL, 0x00011100L, cw, y, F, F);
	ob(O_SPOT, O_FIELD, G_BOX, NONE, NORMAL, 0x00001172L, 0, 0, SPOT, SPOT);
	ob(O_TWIST, 0, G_BOX, NONE, NORMAL, 0x00011100L, cw, (WORD)(y + F + 5), F, BAR);
	ob(O_TWISTAT, O_TWIST, G_BOX, NONE, NORMAL, 0x00001172L, 0, 0, SPOT, BAR);
	ob(O_THROT, 0, G_BOX, NONE, NORMAL, 0x00011100L, (WORD)(cw + F + 6), y, BAR, F);
	ob(O_THROTAT, O_THROT, G_BOX, NONE, NORMAL, 0x00001172L, 0, 0, BAR, SPOT);
	x = (WORD)(cw + F + BAR + 18);
	ob(O_HAT, 0, G_BOX, NONE, NORMAL, 0x00011100L, x, y, 31, 31);
	ob(O_HATAT, O_HAT, G_BOX, NONE, NORMAL, 0x00001172L, 12, 12, SPOT, SPOT);
	for (i = 0; i < 9; i++)
		ob((WORD)(O_BUTTON + i), 0, G_BOXCHAR, NONE, NORMAL, (long)('1' + i) << 24 | 0x00011100L, (WORD)(x + 40 + i % 3 * 22), (WORD)(y + i / 3 * (ch + 5)), 18, (WORD)(ch + 1));
	y = (WORD)(r->g_h - 2 * ch - 12);
	ob(O_TEXT, 0, G_STRING, NONE, NORMAL, (long)say[0], cw, y, (WORD)(32 * cw), ch);
	y = (WORD)(r->g_h - ch - 7);
	ob(O_NEXT, 0, G_BUTTON, SELECTABLE | EXIT, NORMAL, (long)"Calibrate", cw, y, (WORD)(10 * cw), (WORD)(ch + 2));
	ob(O_SAVE, 0, G_BUTTON, SELECTABLE | EXIT, NORMAL, (long)"Save", (WORD)(12 * cw), y, (WORD)(5 * cw), (WORD)(ch + 2));
	ob(O_OK, 0, G_BUTTON, SELECTABLE | EXIT | DEFAULT, NORMAL, (long)"OK", (WORD)(18 * cw), y, (WORD)(4 * cw), (WORD)(ch + 2));
	ob(O_CANCEL, 0, G_BUTTON, SELECTABLE | EXIT | LASTOB, NORMAL, (long)"Cancel", (WORD)(r->g_w - 8 * cw), y, (WORD)(7 * cw), (WORD)(ch + 2));
}

static void draw(WORD n)                /* this object, from the window's rectangles only */
{
	GRECT a, r;
	WORD more;
	objc_offset(form, n, &a.g_x, &a.g_y);
	a.g_x -= 1; a.g_y -= 1;
	a.g_w = (WORD)(form[n].ob_width + 2);
	a.g_h = (WORD)(form[n].ob_height + 2);
	wind_update(BEG_UPDATE);
	for (more = cpx_first_rect(xc, &a, &r); more; more = cpx_next_rect(xc, &r))
		objc_draw(form, 0, MAX_DEPTH, r.g_x, r.g_y, r.g_w, r.g_h);
	wind_update(END_UPDATE);
}

static WORD at(long v, WORD room) { return (WORD)((v + 512) * room / 1023); }

static void put(WORD n, WORD parent, WORD x, WORD y)
{
	if (form[n].ob_x == x && form[n].ob_y == y) return;
	form[n].ob_x = x; form[n].ob_y = y;
	draw(parent);
}

static void show(void)
{
	static const signed char hx[9] = { 0, 0, 1, 1, 1, 0, -1, -1, -1 }, hy[9] = { 0, -1, -1, 0, 1, 1, 1, 0, -1 };
	WORD h = (WORD)(j.hat >= 0 && j.hat <= 8 ? j.hat : 0);
	if (form[O_NAME].ob_spec.free_string != name()) { form[O_NAME].ob_spec.free_string = (char *)name(); draw(O_NAME); }
	put(O_SPOT, O_FIELD, at(j.axis[0], (WORD)(F - SPOT)), at(j.axis[1], (WORD)(F - SPOT)));
	put(O_TWISTAT, O_TWIST, at(j.axis[2], (WORD)(F - SPOT)), 0);
	put(O_THROTAT, O_THROT, 0, at(j.axis[3], (WORD)(F - SPOT)));
	put(O_HATAT, O_HAT, (WORD)(12 + 11 * hx[h]), (WORD)(12 + 11 * hy[h]));
	for (WORD i = 0; i < 9; i++) {
		WORD s = j.buttons >> i & 1 ? SELECTED : NORMAL;
		if (form[O_BUTTON + i].ob_state != s) { form[O_BUTTON + i].ob_state = s; draw((WORD)(O_BUTTON + i)); }
	}
}

static void set(const struct joycal *c) { __x86_trap14(X_JOYCAL, 1L, c); }

static void words(WORD s)               /* what to do now, and what the button says */
{
	step = s;
	form[O_TEXT].ob_spec.free_string = (char *)say[s];
	form[O_NEXT].ob_spec.free_string = (char *)(s ? "Next" : "Calibrate");
	draw(O_TEXT);
	draw(O_NEXT);
}

static void next(void)
{
	WORD i;
	if (step == 0) {
		if (!j.type) return;
		set(&none);
		words(1);
	} else if (step == 1) {
		for (i = 0; i < 4; i++) found.low[i] = found.middle[i] = found.high[i] = (short)j.axis[i];
		words(2);
	} else {
		if (j.type == 2) found.middle[3] = (short)((found.low[3] + found.high[3]) / 2);        /* a throttle has none */
		for (i = 0; i < 2; i++)
			if (found.middle[i] - found.low[i] < 100 || found.high[i] - found.middle[i] < 100) {
				form_alert(1, "[1][The stick has not been to all|its ends. Please again.][  OK  ]");
				words(1);
				return;
			}
		cal = found;
		set(&cal);
		words(0);
	}
}

static SAVEDS void sd_draw(uint32_t p)
{
	CPXPB *pb = (CPXPB *)p;
	objc_draw(form, 0, MAX_DEPTH, pb->rect.g_x, pb->rect.g_y, pb->rect.g_w, pb->rect.g_h);
}

static SAVEDS void sd_wmove(uint32_t p)
{
	CPXPB *pb = (CPXPB *)p;
	form[0].ob_x = pb->rect.g_x;
	form[0].ob_y = pb->rect.g_y;
	draw(0);
}

static SAVEDS void sd_timer(uint32_t p)
{
	WORD i;
	(void)p;
	j.size = sizeof j;
	__x86_trap14(X_JOY, &j);
	if (step == 2) {
		for (i = 0; i < 4; i++) {
			if (j.axis[i] < found.low[i]) found.low[i] = (short)j.axis[i];
			if (j.axis[i] > found.high[i]) found.high[i] = (short)j.axis[i];
		}
	}
	show();
}

static void done(WORD o, CPXPB *pb)
{
	char *b = (char *)xc->buffer;
	switch (o) {
	case O_NEXT: next(); break;
	case O_SAVE:
		if (step) break;
		b[0] = 1;
		memcpy(b + 2, &cal, sizeof cal);
		xc->CPX_Save((uint32_t)xc);
		break;
	case O_CANCEL: set(&entry); pb->quit = 1; break;
	case O_OK: if (step) set(&cal); pb->quit = 1; break;
	}
}

static SAVEDS void sd_button(uint32_t p)
{
	CPXPB *pb = (CPXPB *)p;
	WORD o = objc_find(form, 0, MAX_DEPTH, pb->mouse.x, pb->mouse.y), x, y, b, k;
	if (o < O_NEXT) return;
	form[o].ob_state |= SELECTED;
	draw(o);
	do graf_mkstate(&x, &y, &b, &k); while (b & 1);
	form[o].ob_state &= (WORD)~SELECTED;
	draw(o);
	if (objc_find(form, 0, MAX_DEPTH, x, y) == o) done(o, pb);
}

static SAVEDS void sd_key(uint32_t p)
{
	CPXPB *pb = (CPXPB *)p;
	if ((pb->key & 0xFF) == 13) done(step ? O_NEXT : O_OK, pb);
	if ((pb->key & 0xFF) == 27) done(O_CANCEL, pb);
}

static SAVEDS void sd_close(uint32_t p)
{
	CPXPB *pb = (CPXPB *)p;
	set(pb->keep ? &cal : &entry);
}

static SAVEDS void sd_call(uint32_t p)
{
	CPXPB *pb = (CPXPB *)p;
	char *b;
	xc = (XCPB *)pb->xcpb;
	b = (char *)xc->buffer;
	pb->ret = 0;
	if (xc->booting) {
		if (b[0] == 1) { memcpy(&cal, b + 2, sizeof cal); set(&cal); }
		return;
	}
	if (__x86_trap14(X_JOYCAL, 0L, &entry) != 1) {
		form_alert(1, "[1][This system knows nothing of|joysticks yet.][  OK  ]");
		return;
	}
	cal = entry;
	step = 0;
	j.size = sizeof j;
	__x86_trap14(X_JOY, &j);
	make(&pb->rect);
	words(0);
	show();
	draw(0);
	cpx_set_evnt_mask(xc, 0, 0, 0, 50L);
	pb->ret = 1;
}

CPX_ENTRY CPXINFO *cpx_init(XCPB *pb)
{
	(void)pb;
	info.cpx_call = sd_call;
	info.cpx_draw = sd_draw;
	info.cpx_wmove = sd_wmove;
	info.cpx_timer = sd_timer;
	info.cpx_button = sd_button;
	info.cpx_key = sd_key;
	info.cpx_close = sd_close;
	return &info;
}
