/* NETWORK.CPX: the network card, and its addresses by DHCP or fixed (XBIOS X_NET, tos/netinfo.h); and what uses the
 * network, on a page of its own: the remote link, and the clock from a time server. Set tries things at once; Save
 * keeps them in the module's settings, and at the start they are put back (bootinit). */
#include "gem.h"
#include "cpx.h"
#include "../../../include/tos/netinfo.h"

extern long __x86_trap14(long op, ...);
#define LEN 15                          /* 255.255.255.255 */

enum { F_IP, F_MASK, F_GATE, F_DNS, NF };
static const char *const names[NF] = { "Address", "Mask", "Gateway", "Name server" };
static char text[NF][LEN + 1], line[3][40];
static char blank[LEN + 1], any[LEN + 1];
static TEDINFO te[NF];
static struct netinfo info;
static struct netset entry;
static XCPB *xc;
static CPXINFO mod;

enum { O_ROOT, O_CARD, O_CABLE, O_MAC, O_AUTO, O_FIXED, O_NAME, O_FIELD = O_NAME + NF, O_SET = O_FIELD + NF, O_SAVE, O_OK, O_CANCEL, O_SERV, NOBS };
static OBJECT card[NOBS];
enum { S_ROOT, S_TITLE, S_REMOTE, S_CLOCK, S_TSERV, S_TZONE, S_TSUM, S_STATE, S_SERVER, S_LESS, S_ZONE, S_MORE, S_SUM,
       S_NOW = S_SUM + 3, S_SAVE, S_OK, S_CANCEL, SNOBS };
static OBJECT serv[SNOBS];
static OBJECT *form = card;             /* the page */

static long net(long op, void *p) { return __x86_trap14((long)X_NET, op, p); }

static char *put(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }

static char *dec(char *d, unsigned v)
{
	char t[12];
	int n = 0;
	do
		t[n++] = (char)('0' + v % 10);
	while (v /= 10);
	while (n)
		*d++ = t[--n];
	*d = 0;
	return d;
}

static void show(char *d, unsigned a)
{
	int i;
	*d = 0;
	if (a)
		for (i = 0; i < 4; i++) {
			if (i)
				*d++ = '.';
			d = dec(d, a >> 8 * i & 255);
		}
}

/* 1: an address; an empty field is 0 */
static int read_ip(const char *s, unsigned *a)
{
	unsigned v = 0, b;
	int i, n;
	*a = 0;
	while (*s == ' ')
		s++;
	if (!*s)
		return 1;
	for (i = 0; i < 4; i++) {
		if (i && *s++ != '.')
			return 0;
		for (b = 0, n = 0; *s >= '0' && *s <= '9' && n < 3; n++)
			b = b * 10 + (unsigned)(*s++ - '0');
		if (!n || b > 255)
			return 0;
		v |= b << 8 * i;
	}
	while (*s == ' ')
		s++;
	*a = v;
	return !*s;
}

static void ob(WORD n, WORD type, WORD flags, long spec, WORD x, WORD y, WORD w, WORD h)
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
	if (n)
		objc_add(form, 0, n);
}

static void lines(void)
{
	static const char hex[] = "0123456789ABCDEF";
	char *d = put(line[0], info.name);
	int i;
	d = put(line[1], "Cable: ");
	if (info.cable == NET_DOWN)
		put(d, "not connected");
	else if (info.speed) {
		d = put(dec(d, info.speed), " Mbit, ");
		put(d, info.full ? "full duplex" : "half duplex");
	} else
		put(d, info.cable == NET_UP ? "connected" : "the card can't tell");
	d = put(line[2], "Card:  ");
	for (i = 0; i < 6; i++) {
		if (i)
			*d++ = ':';
		*d++ = hex[info.mac[i] >> 4];
		*d++ = hex[info.mac[i] & 15];
	}
	*d = 0;
}

static void fields(void)                /* what is set now */
{
	show(text[F_IP], info.now.ip);
	show(text[F_MASK], info.now.mask);
	show(text[F_GATE], info.now.gate);
	show(text[F_DNS], info.now.dns);
}

static void mode(int fixed)
{
	int i;
	form[O_SET].ob_spec.index = (long)(fixed ? "Set" : "Renew");       /* automatic: another address, whatever there is */
	form[O_AUTO].ob_state = fixed ? NORMAL : SELECTED;
	form[O_FIXED].ob_state = fixed ? SELECTED : NORMAL;
	for (i = 0; i < NF; i++) {
		form[O_FIELD + i].ob_flags = fixed ? EDITABLE : NONE;
		form[O_FIELD + i].ob_state = fixed ? NORMAL : DISABLED;
	}
}

static void make(const GRECT *r)
{
	WORD cw, ch, bw, bh, i, y, step;
	graf_handle(&cw, &ch, &bw, &bh);
	step = (WORD)((r->g_h - 5 * ch - 26) / NF);
	if (step > ch + 4)
		step = (WORD)(ch + 4);
	ob(O_ROOT, G_BOX, NONE, 0x00001100L, r->g_x, r->g_y, r->g_w, r->g_h);
	for (i = 0; i < 3; i++)
		ob((WORD)(O_CARD + i), G_STRING, NONE, (long)line[i], cw, (WORD)(4 + i * ch), (WORD)(30 * cw), ch);
	y = (WORD)(3 * ch + 8);
	ob(O_AUTO, G_BUTTON, SELECTABLE | RBUTTON | TOUCHEXIT, (long)"Automatic", (WORD)(2 * cw), y, (WORD)(12 * cw), (WORD)(ch + 2));
	ob(O_FIXED, G_BUTTON, SELECTABLE | RBUTTON | TOUCHEXIT, (long)"Fixed", (WORD)(16 * cw), y, (WORD)(12 * cw), (WORD)(ch + 2));
	y = (WORD)(y + ch + 8);
	for (i = 0; i < NF; i++)
		ob((WORD)(O_NAME + i), G_STRING, NONE, (long)names[i], cw, (WORD)(y + i * step), (WORD)(11 * cw), ch);
	for (i = 0; i < NF; i++) {
		te[i].te_ptext = text[i];
		te[i].te_ptmplt = blank;
		te[i].te_pvalid = any;
		te[i].te_font = 3;
		te[i].te_just = 0;
		te[i].te_color = 0x1180;
		te[i].te_thickness = 0;
		te[i].te_txtlen = te[i].te_tmplen = LEN + 1;
		ob((WORD)(O_FIELD + i), G_FTEXT, NONE, (long)&te[i], (WORD)(14 * cw), (WORD)(y + i * step), (WORD)(LEN * cw), ch);
	}
	y = (WORD)(r->g_h - ch - 6);
	ob(O_SET, G_BUTTON, SELECTABLE | EXIT, (long)"Set", cw, y, (WORD)(6 * cw), (WORD)(ch + 2));
	ob(O_SAVE, G_BUTTON, SELECTABLE | EXIT, (long)"Save", (WORD)(8 * cw + cw / 2), y, (WORD)(6 * cw), (WORD)(ch + 2));
	ob(O_OK, G_BUTTON, SELECTABLE | EXIT | DEFAULT, (long)"OK", (WORD)(16 * cw), y, (WORD)(6 * cw), (WORD)(ch + 2));
	ob(O_CANCEL, G_BUTTON, SELECTABLE | EXIT, (long)"Cancel", (WORD)(r->g_w - 8 * cw), y, (WORD)(7 * cw), (WORD)(ch + 2));
	ob(O_SERV, G_BUTTON, SELECTABLE | EXIT | LASTOB, (long)"Services", (WORD)(r->g_w - 11 * cw), 2, (WORD)(10 * cw), ch);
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

static int wrong(int i)
{
	static char msg[80];
	char *d = put(msg, "[1][");
	d = put(d, names[i]);
	put(d, i == F_GATE ? " must be in the|same network as the address.][ OK ]" : " can't be that.|It looks like 192.168.1.20][ OK ]");
	if (i == F_MASK)
		put(d, " can't be that.|It looks like 255.255.255.0][ OK ]");
	form_alert(1, msg);
	return 0;
}

/* ---- the services ------------------------------------------------------------------------ */

static struct netserv now, was;
static char server[40], stext[60], zone[12];
static TEDINFO ste;
static char sblank[21], sany[21];
#define SLEN 20                         /* of the server's name; the window has no more */

static void zones(void)
{
	WORD z = now.zone;
	char *d = put(zone, "UTC ");
	*d++ = z < 0 ? '-' : '+';
	if (z < 0)
		z = (WORD)-z;
	d = dec(d, (unsigned)z / 60);
	*d++ = ':';
	*d++ = (char)('0' + z % 60 / 10);
	*d++ = '0';
	*d = 0;
}

static char *two(char *d, unsigned v) { *d++ = (char)('0' + v / 10 % 10); *d++ = (char)('0' + v % 10); *d = 0; return d; }

static void state(void)
{
	char *d;
	int o = now.off < 0 ? -now.off : now.off;
	switch (now.state) {
	case CLOCK_OFF: put(stext, ""); break;
	case CLOCK_WAIT: put(stext, "Waiting for the network"); break;
	case CLOCK_ASKS: put(stext, "Asking the time server"); break;
	case CLOCK_NONAME: put(stext, "This server isn't found"); break;
	case CLOCK_SILENT: put(stext, "The server doesn't answer"); break;
	case CLOCK_SET:
		d = put(stext, "At ");
		d = two(d, now.when >> 11 & 31);
		*d++ = ':';
		d = put(two(d, now.when >> 5 & 63), !o ? ": was right" : ": was ");
		if (o)
			d = put(dec(d, (unsigned)(o < 100 ? o : o < 6000 ? o / 60 : o / 3600)), o < 100 ? " s" : o < 6000 ? " min" : " h");
		if (o)
			put(d, now.off > 0 ? " fast" : " slow");
	}
}

static void sobs(const GRECT *r)
{
	static const char *const sum[3] = { "None", "USA", "Europe" };
	WORD cw, ch, bw, bh, i, y, h;
	graf_handle(&cw, &ch, &bw, &bh);
	h = (WORD)(ch + 2);
	form = serv;
	ob(S_ROOT, G_BOX, NONE, 0x00001100L, r->g_x, r->g_y, r->g_w, r->g_h);
	ob(S_TITLE, G_STRING, NONE, (long)"Services", cw, 4, (WORD)(8 * cw), ch);
	y = (WORD)(ch + 8);
	ob(S_REMOTE, G_BUTTON, now.can & SERV_REMOTE ? SELECTABLE | TOUCHEXIT : NONE, (long)"Remote link", cw, y, (WORD)(13 * cw), h);
	ob(S_CLOCK, G_BUTTON, now.can & SERV_CLOCK ? SELECTABLE | TOUCHEXIT : NONE, (long)"Clock sync", (WORD)(16 * cw), y, (WORD)(13 * cw), h);
	y = (WORD)(y + h + 6);
	ob(S_TSERV, G_STRING, NONE, (long)"Server", cw, y, (WORD)(6 * cw), ch);
	ob(S_TZONE, G_STRING, NONE, (long)"Zone", cw, (WORD)(y + h + 3), (WORD)(4 * cw), ch);
	ob(S_TSUM, G_STRING, NONE, (long)"Summer", cw, (WORD)(y + 2 * h + 6), (WORD)(6 * cw), ch);
	ob(S_STATE, G_STRING, NONE, (long)stext, cw, (WORD)(y + 3 * h + 9), (WORD)(29 * cw), ch);
	for (i = 0; i < SLEN; i++) {
		sblank[i] = '_';
		sany[i] = 'X';
	}
	ste.te_ptext = server;
	ste.te_ptmplt = sblank;
	ste.te_pvalid = sany;
	ste.te_font = 3;
	ste.te_color = 0x1180;
	ste.te_txtlen = ste.te_tmplen = SLEN + 1;
	ob(S_SERVER, G_FTEXT, EDITABLE, (long)&ste, (WORD)(9 * cw), y, (WORD)(SLEN * cw), ch);
	y = (WORD)(y + h + 2);
	ob(S_LESS, G_BOXCHAR, TOUCHEXIT, 0x04FF1100L, (WORD)(9 * cw), y, (WORD)(2 * cw), h);
	ob(S_ZONE, G_STRING, NONE, (long)zone, (WORD)(12 * cw), (WORD)(y + 1), (WORD)(10 * cw), ch);
	ob(S_MORE, G_BOXCHAR, TOUCHEXIT, 0x03FF1100L, (WORD)(23 * cw), y, (WORD)(2 * cw), h);
	y = (WORD)(y + h + 3);
	for (i = 0; i < 3; i++)
		ob((WORD)(S_SUM + i), G_BUTTON, SELECTABLE | RBUTTON | TOUCHEXIT, (long)sum[i], (WORD)((9 + 7 * i) * cw), y, (WORD)((i == 2 ? 7 : 6) * cw), h);
	y = (WORD)(r->g_h - ch - 6);
	ob(S_NOW, G_BUTTON, SELECTABLE | EXIT, (long)"Set", cw, y, (WORD)(6 * cw), h);
	ob(S_SAVE, G_BUTTON, SELECTABLE | EXIT, (long)"Save", (WORD)(8 * cw + cw / 2), y, (WORD)(6 * cw), h);
	ob(S_OK, G_BUTTON, SELECTABLE | EXIT | DEFAULT, (long)"OK", (WORD)(16 * cw), y, (WORD)(6 * cw), h);
	ob(S_CANCEL, G_BUTTON, SELECTABLE | EXIT | LASTOB, (long)"Cancel", (WORD)(r->g_w - 8 * cw), y, (WORD)(7 * cw), h);
	if (!(now.can & SERV_REMOTE))
		form[S_REMOTE].ob_state = DISABLED;
	else if (now.on & SERV_REMOTE)
		form[S_REMOTE].ob_state = SELECTED;
	if (!(now.can & SERV_CLOCK))
		form[S_CLOCK].ob_state = DISABLED;
	else if (now.on & SERV_CLOCK)
		form[S_CLOCK].ob_state = SELECTED;
	form[S_SUM + now.summer % 3].ob_state = SELECTED;
}

static void sread(void)                 /* what the page says */
{
	int i, n = 0;
	now.on = (form[S_REMOTE].ob_state & SELECTED ? SERV_REMOTE : 0) | (form[S_CLOCK].ob_state & SELECTED ? SERV_CLOCK : 0);
	for (i = 0; i < 3; i++)
		if (form[S_SUM + i].ob_state & SELECTED)
			now.summer = (unsigned char)i;
	memset(now.server, 0, sizeof now.server);
	for (i = 0; server[i] && i < SLEN; i++)
		if (server[i] != ' ')
			now.server[n++] = server[i];
}

static void sput(void)                  /* into use, and see what comes of it */
{
	int i;
	net(3, &now);
	graf_mouse(HOURGLASS, 0);
	for (i = 0; i < 120; i++) {             /* twelve seconds */
		Tgettime();                     /* (the kernel sets the clock while a program asks it something) */
		net(2, &now);
		if (now.state != CLOCK_ASKS)
			break;
		mt_evnt_timer(100UL, aes_global);
	}
	graf_mouse(ARROW, 0);
	state();
	draw(S_ROOT);
}

/* 1: the window is gone, or closed */
static int services(const GRECT *at, char *keep)
{
	WORD o, msg[8], done = 0;
	GRECT r = *at;
	r.g_x = card[0].ob_x;                   /* the window may have moved */
	r.g_y = card[0].ob_y;
	net(2, &now);
	was = now;
	put(server, "");
	for (o = 0; o < SLEN && (server[o] = now.server[o]) != 0; o++)
		;
	server[o] = 0;
	zones();
	state();
	sobs(&r);
	draw(S_ROOT);
	while (!done) {
		o = cpx_xform_do(xc, form, 0, msg);
		if (o == -1) {
			if (msg[0] == CT_KEY)
				continue;
			if (msg[0] == AC_CLOSE)
				net(3, &was);
			return 1;
		}
		o &= 0x7FFF;
		if (o == S_LESS || o == S_MORE) {
			now.zone = (WORD)(now.zone + (o == S_LESS ? -30 : 30));
			if (now.zone < -720)
				now.zone = -720;
			if (now.zone > 840)
				now.zone = 840;
			zones();
			draw(S_ZONE);
			mt_evnt_timer(120UL, aes_global);
			continue;
		}
		if (o < S_NOW)                  /* the buttons that stay down */
			continue;
		form[o].ob_state &= (WORD)~SELECTED;
		if (o == S_CANCEL) {
			net(3, &was);
			break;
		}
		draw(o);
		sread();
		if (o == S_OK) {
			net(3, &now);
			break;
		}
		sput();
		if (o == S_SAVE) {
			keep[20] = 1;
			keep[21] = (char)(now.on | (now.can & SERV_REMOTE ? 0 : SERV_REMOTE));  /* (no key this time: not a no) */
			keep[22] = (char)(now.zone / 30);
			keep[23] = (char)now.summer;
			memcpy(keep + 24, now.server, 39);
			keep[63] = 0;
			xc->CPX_Save((uint32_t)xc);
		}
	}
	card[0].ob_x = serv[0].ob_x;
	card[0].ob_y = serv[0].ob_y;
	form = card;
	return 0;
}

/* what the form says, into use; 0: it can't be. again: ask for an address although there is one (another network?) */
static int apply(struct netset *s, int again)
{
	unsigned *a[NF];
	long r;
	int i;
	memset(s, 0, sizeof *s);
	a[F_IP] = &s->ip; a[F_MASK] = &s->mask; a[F_GATE] = &s->gate; a[F_DNS] = &s->dns;
	if (form[O_FIXED].ob_state & SELECTED) {
		for (i = 0; i < NF; i++)
			if (!read_ip(text[i], a[i]) || (!*a[i] && i <= F_MASK))
				return wrong(i);
		if (info.fixed && !memcmp(s, &info.now, sizeof *s))
			return 1;               /* as it is: connections go on */
	} else if (!info.fixed && info.now.ip && !again)
		return 1;
	r = net(1, s);
	if (r)
		return wrong(r == NET_BADMASK ? F_MASK : r == NET_BADGATE ? F_GATE : F_IP);
	graf_mouse(HOURGLASS, 0);
	for (i = 0; i < 60; i++) {              /* DHCP takes a moment: up to six seconds */
		net(0, &info);
		if (info.now.ip || info.cable == NET_DOWN)
			break;
		mt_evnt_timer(100UL, aes_global);
	}
	graf_mouse(ARROW, 0);
	if (!info.now.ip)
		form_alert(1, info.cable == NET_DOWN ? "[1][The network cable is|not connected.][ OK ]" :
		           "[1][Nobody in this network|gives out addresses.][ OK ]");
	return 1;
}

static void renew_form(void)
{
	net(0, &info);
	lines();
	fields();
	mode(info.fixed);
	draw(O_ROOT);
}

static void back(void)                  /* Cancel */
{
	net(0, &info);
	if (info.fixed != (entry.ip != 0) || (entry.ip && memcmp(&entry, &info.now, sizeof entry)))
		net(1, &entry);
}

static SAVEDS void nw_call(uint32_t at)
{
	CPXPB *pb = (CPXPB *)at;
	struct netset s;
	char *keep;
	WORD o, i, msg[8];
	xc = (XCPB *)pb->xcpb;
	keep = (char *)xc->buffer;
	pb->ret = 0;
	if (xc->booting) {
		if (keep[0] == 1) {
			memcpy(&s, keep + 4, sizeof s);
			if (s.ip)
				net(1, &s);
		}
		if (keep[20] == 1 && net(2, &now) == 0) {
			now.on = (unsigned char)keep[21];
			now.zone = (WORD)((signed char)keep[22] * 30);
			now.summer = (unsigned char)keep[23];
			memcpy(now.server, keep + 24, 40);
			net(3, &now);
		}
		return;
	}
	if (net(0, &info) != 0) {
		form_alert(1, "[1][TOS has no network here:|no card it knows, or it was|started without \"net\".][ OK ]");
		return;
	}
	memset(&entry, 0, sizeof entry);
	if (info.fixed)
		entry = info.now;
	for (i = 0; i < LEN; i++) {
		blank[i] = '_';
		any[i] = 'X';
	}
	form = card;
	make(&pb->rect);
	lines();
	fields();
	mode(info.fixed);
	draw(O_ROOT);
	for (;;) {
		o = cpx_xform_do(xc, form, 0, msg);
		if (o == -1) {
			if (msg[0] == CT_KEY)
				continue;
			if (msg[0] == AC_CLOSE)
				back();
			return;
		}
		o &= 0x7FFF;
		if (o == O_AUTO || o == O_FIXED) {
			if ((o == O_FIXED) != (form[O_FIELD].ob_flags == EDITABLE)) {
				mode(o == O_FIXED);
				draw(O_ROOT);
			}
			continue;
		}
		form[o].ob_state &= (WORD)~SELECTED;
		if (o == O_CANCEL) {
			back();
			return;
		}
		if (o == O_SERV) {
			if (services(&pb->rect, keep))
				return;
			renew_form();
			continue;
		}
		draw(o);
		if (!apply(&s, o == O_SET))
			continue;
		if (o == O_OK)
			return;
		if (o == O_SAVE) {
			memset(keep, 0, 20);
			keep[0] = 1;
			memcpy(keep + 4, &s, sizeof s);
			xc->CPX_Save((uint32_t)xc);
		}
		renew_form();
	}
}

CPX_ENTRY CPXINFO *cpx_init(XCPB *pb)
{
	(void)pb;
	mod.cpx_call = nw_call;
	return &mod;
}
