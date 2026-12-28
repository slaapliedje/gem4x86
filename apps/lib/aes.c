/* A small AES binding for gem4x86 programs: see aes.h. */
#include "tos.h"
#include "aes.h"

short aes_global[15];
static short control[5], intin[16], intout[8];
static long addrin[4], addrout[2];
static struct { short *control, *global, *intin, *intout; long *addrin, *addrout; } aespb =
	{ control, aes_global, intin, intout, addrin, addrout };

static short aes(short op, short nin, short nout, short nain, short naout)
{
	control[0] = op; control[1] = nin; control[2] = nout;
	control[3] = nain; control[4] = naout;
	trap2(200, &aespb);
	return intout[0];
}

static void put_addr(short *w, const void *p)
{
	w[0] = (short)((unsigned long)p >> 16);
	w[1] = (short)(unsigned long)p;
}

short appl_init(void) { return aes(10, 0, 1, 0, 0); }
short appl_exit(void) { return aes(19, 0, 1, 0, 0); }

short appl_read(short id, short len, void *buf)
{
	intin[0] = id; intin[1] = len; addrin[0] = (long)buf;
	return aes(11, 2, 1, 1, 0);
}

short appl_write(short id, short len, const void *buf)
{
	intin[0] = id; intin[1] = len; addrin[0] = (long)buf;
	return aes(12, 2, 1, 1, 0);
}

short shel_write(short doex, short isgr, short iscr, const char *cmd, const char *tail)
{
	intin[0] = doex; intin[1] = isgr; intin[2] = iscr;
	addrin[0] = (long)cmd; addrin[1] = (long)tail;
	return aes(121, 3, 1, 2, 0);
}

short graf_handle(short *wchar, short *hchar, short *wbox, short *hbox)
{
	short r = aes(77, 0, 5, 0, 0);
	*wchar = intout[1]; *hchar = intout[2]; *wbox = intout[3]; *hbox = intout[4];
	return r;
}

short graf_mouse(short form, void *mform)
{
	intin[0] = form; addrin[0] = (long)mform;
	return aes(78, 1, 1, 1, 0);
}

short wind_get(short h, short field, short *a, short *b, short *c, short *d)
{
	intin[0] = h; intin[1] = field;
	short r = aes(104, 2, 5, 0, 0);
	*a = intout[1]; *b = intout[2]; *c = intout[3]; *d = intout[4];
	return r;
}

short wind_create(short kind, short x, short y, short w, short h)
{
	intin[0] = kind; intin[1] = x; intin[2] = y; intin[3] = w; intin[4] = h;
	return aes(100, 5, 1, 0, 0);
}

short wind_open(short h, short x, short y, short w, short h2)
{
	intin[0] = h; intin[1] = x; intin[2] = y; intin[3] = w; intin[4] = h2;
	return aes(101, 5, 1, 0, 0);
}

short wind_set_str(short h, short field, const char *s)
{
	intin[0] = h; intin[1] = field; put_addr(&intin[2], s); intin[4] = intin[5] = 0;
	return aes(105, 6, 1, 0, 0);
}

short wind_close(short h) { intin[0] = h; return aes(102, 1, 1, 0, 0); }
short wind_delete(short h) { intin[0] = h; return aes(103, 1, 1, 0, 0); }
short wind_update(short mode) { intin[0] = mode; return aes(107, 1, 1, 0, 0); }

short menu_register(short id, const char *name)
{
	intin[0] = id; addrin[0] = (long)name;
	return aes(35, 1, 1, 1, 0);
}

short evnt_mesag(short *msg)
{
	addrin[0] = (long)msg;
	return aes(23, 0, 1, 1, 0);
}

short form_alert(short def, const char *text)
{
	intin[0] = def; addrin[0] = (long)text;
	return aes(52, 1, 1, 1, 0);
}

short fsel_exinput(char *path, char *file, short *button, const char *title)
{
	addrin[0] = (long)path; addrin[1] = (long)file; addrin[2] = (long)title;
	short r = aes(91, 0, 2, 3, 0);
	*button = intout[1];
	return r;
}

short evnt_timer(long ms)
{
	intin[0] = (short)ms; intin[1] = (short)(ms >> 16);    /* low word first */
	return aes(24, 2, 1, 0, 0);
}

short evnt_multi(short flags, short clicks, short mask, short state,
                 short m1f, short m1x, short m1y, short m1w, short m1h,
                 short m2f, short m2x, short m2y, short m2w, short m2h,
                 short *msg, long ms, short *mx, short *my, short *mb,
                 short *ks, short *kr, short *nc)
{
	short in[16] = { flags, clicks, mask, state, m1f, m1x, m1y, m1w, m1h,
	                 m2f, m2x, m2y, m2w, m2h, (short)ms, (short)(ms >> 16) };
	memcpy(intin, in, sizeof in);
	addrin[0] = (long)msg;
	short r = aes(25, 16, 7, 1, 0);
	*mx = intout[1]; *my = intout[2]; *mb = intout[3];
	*ks = intout[4]; *kr = intout[5]; *nc = intout[6];
	return r;
}
