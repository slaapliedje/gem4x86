/*
 * The 68k runner's trap #2: the VDI and the AES.
 *
 * VDI. The arrays are copied native and back. Raster forms in the program's
 * memory are the 68000's: rows of big-endian words, one plane or more, or
 * the screen's pixels as the Falcon keeps them (bytes, or big-endian words
 * in true colour); the rows a call touches are swapped for its duration.
 *
 * AES. Messages, forms and coordinates are words. An object tree is
 * the program's memory, big-endian, and the AES wants it native, for as long
 * as it likes (a menu bar, a desktop background). So every tree a program
 * passes gets a native shadow, at an address that stays. Before each AES
 * call what the program changed goes to the shadow, after it what the AES
 * changed goes back, field by field, so a menu title the AES has selected
 * and an item the program has just disabled don't undo each other.
 * Strings are bytes and are shared.
 *
 * A resource is loaded into the program's memory as its file has it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include <mt_gem.h>
#include "run68k.h"

long trap2(long d0, void *pb);          /* mintlib x86/trap.S */

typedef struct { short v; } __attribute__((packed, may_alias)) s16p;

static void swab_words(u32 a, u32 bytes)
{
	u16p *p = (u16p *)a;
	for (u32 n = bytes / 2; n--; p++)
		p->v = __builtin_bswap16(p->v);
}
static void swab_longs(u32 a, u32 bytes)
{
	u32p *p = (u32p *)a;
	for (u32 n = bytes / 4; n--; p++)
		p->v = __builtin_bswap32(p->v);
}

/* ---- VDI ------------------------------------------------------------------ */

#define NPTS   2048
#define NINT   2048
static short contrl[16], intin[NINT], ptsin[NPTS], intout[NINT], ptsout[NPTS];
int screen_planes;

struct raster {
	MFDB m;                         /* native, for the call */
	u32 g;                          /* the program's */
	u32 at, len;                    /* what was swapped */
	int unit;                       /* 0: nothing, 2: words, 4: longs */
};

/* How is this form's memory laid out: bytes, words, longs? */
static int raster_unit(const MFDB *m, int standard)
{
	if (!standard && m->fd_nplanes == screen_planes) {
		if (screen_planes == 8)
			return 0;
		if (screen_planes == 32)
			return 4;
	}
	return 2;
}

static void raster_swap(const struct raster *r)
{
	if (r->unit == 2)
		swab_words(r->at, r->len);
	else if (r->unit == 4)
		swab_longs(r->at, r->len);
}

/* Read the program's MFDB. y0..y1: the rows in use, or -1 for all. */
static void raster_get(struct raster *r, u32 g, int y0, int y1, int standard)
{
	r->g = g;
	r->unit = 0;
	r->m.fd_addr = (void *)really_at(host(rl(g)));
	r->m.fd_w = (short)rw(g + 4);
	r->m.fd_h = (short)rw(g + 6);
	r->m.fd_wdwidth = (short)rw(g + 8);
	r->m.fd_stand = (short)rw(g + 10);
	r->m.fd_nplanes = (short)rw(g + 12);
	if (!r->m.fd_addr || r->m.fd_wdwidth <= 0 || r->m.fd_nplanes <= 0)
		return;
	u32 row = (u32)r->m.fd_wdwidth * 2 * (u32)r->m.fd_nplanes;
	/* The Atari's raster copies do not look at a form's height, ours does,
	 * and some programs have it wrong (PageStream: one row short). Make it
	 * what is copied. The rows are touched here first, so that memory that
	 * is not the program's stops the program and not the kernel. */
	if (y0 >= 0 && y1 >= r->m.fd_h) {
		int first = r->m.fd_h > y0 ? r->m.fd_h : y0;
		for (int y = first; y <= y1; y++)
			for (u32 b = 0; b < row; b += b + 1024 < row || b + 1 == row ? 1024 : row - 1 - b) {
				volatile u8 *p = (volatile u8 *)r->m.fd_addr + row * (u32)y + b;
				*p = *p;
			}
		r->m.fd_h = (short)(y1 + 1);
	}
	if (r->m.fd_h <= 0)
		return;
	if (y0 < 0 || y1 < y0) {
		y0 = 0;
		y1 = r->m.fd_h - 1;
	}
	if (y1 >= r->m.fd_h)
		y1 = r->m.fd_h - 1;
	if (y0 > y1)
		return;
	r->unit = raster_unit(&r->m, standard);
	r->at = (u32)r->m.fd_addr + row * (u32)y0;
	r->len = row * (u32)(y1 - y0 + 1);
}

static void setptr(short *w, const void *p)
{
	memcpy(w, &p, 4);
}

static int rows(int a, int b, int hi)
{
	return hi ? (a > b ? a : b) : (a < b ? a : b);
}

static void vdi_call(void)
{
	VDIPB pb;
	pb.control = contrl;
	pb.intin = intin;
	pb.ptsin = ptsin;
	pb.intout = intout;
	pb.ptsout = ptsout;
	(void)trap2(0x73, &pb);
}

void learn_planes(short handle)
{
	static short c[16], in[4], out[128], pts[32];
	VDIPB pb;
	c[0] = 102;
	c[1] = 0;
	c[3] = 1;
	c[6] = handle;
	in[0] = 1;
	pb.control = c;
	pb.intin = in;
	pb.ptsin = pts;
	pb.intout = out;
	pb.ptsout = pts;
	(void)trap2(0x73, &pb);
	screen_planes = card ? 8 : out[4];
}

/* The outline font calls (SpeedoGDOS's) have longs and addresses in the word
 * arrays, high word first on the 68000 and low word first here, and fill the
 * program's own arrays. Without a GDOS nothing answers them (contrl[4] and
 * contrl[2] come back 0). */
static void lswap(short *w, int longs)
{
	for (; longs-- > 0; w += 2) {
		short t = w[0];
		w[0] = w[1];
		w[1] = t;
	}
}

static u32 lget(const short *w)
{
	u32 v;
	memcpy(&v, w, 4);
	return v;
}

static void gdos_in(int op)
{
	switch (op) {                           /* contrl[7-10] hold a raster copy's forms */
	case 1: case 239:                       /* bitmaps come as the 68000's */
		contrl[10] = 0x3638;
		contrl[11] = 0x4245;
		break;
	case 246: case 252:                     /* vst_arbpt32, vst_setsize32 */
		if (contrl[3] >= 2)
			lswap(intin, 1);
		break;
	case 229: lswap(intin + 3, 1); break;   /* vqt_xfntinfo */
	case 232: lswap(intin, 1); break;       /* vqt_fontheader */
	case 243: lswap(intin + 2, 2); break;   /* v_getoutline */
	}
}

static void gdos_out(int op)
{
	static u16 table[2 * 256];

	if (op == 247 && contrl[2] >= 4)
		lswap(ptsout + 4, 2);           /* vqt_advance32's part */
	if (op == 1 && contrl[6] >= 450)
		lswap(contrl, 1);
	if (contrl[4] <= 0)
		return;
	switch (op) {
	case 246: case 252:
		if (contrl[4] == 2)
			lswap(intout, 1);
		break;
	case 255: lswap(intout, 1); break;      /* vqt_cachesize */
	case 234: case 235: lswap(intout, 2); break;    /* vqt_trackkern, pairkern */
	case 239: lswap(intout + 2, 5); break;  /* v_getbitmap_info */
	case 254: {                             /* vqt_get_table: words */
		const u16 *t = (const u16 *)lget(intout);
		for (int i = 0; t && i < 224; i++)
			table[i] = __builtin_bswap16(t[i]);
		u32 a = (u32)table;
		memcpy(intout, &a, 4);
		lswap(intout, 1);
		break;
	}
	case 229:
		if (intout[0]) {                /* XFNT_INFO: format, id, index, sizes */
			u32 x = lget(intin + 3);
			swab_words(x + 4, 6);
			if (intin[0] & 0x100)
				swab_words(x + 760, 22);
		}
		break;
	case 243:
		if (contrl[3] >= 6 && intout[0] > 0)
			swab_words(lget(intin + 2), (u32)intout[0] * 4);
		break;
	}
}

u32 do_vdi(u32 pb)
{
	u32 gc = rl(pb), gii = rl(pb + 4), gpi = rl(pb + 8), gio = rl(pb + 12), gpo = rl(pb + 16);
	struct raster s = { .unit = 0 }, d = { .unit = 0 };
	int op, i, n, blit = 0, other;

	for (i = 0; i < 12; i++)
		contrl[i] = (short)rw(gc + 2 * (u32)i);
	op = contrl[0];
	n = contrl[1] < 0 ? 0 : contrl[1] * 2;
	if (n > NPTS)
		contrl[1] = (short)((n = NPTS) / 2);
	for (i = 0; i < n; i++)
		ptsin[i] = (short)rw(gpi + 2 * (u32)i);
	n = contrl[3] < 0 ? 0 : contrl[3];
	if (n > NINT)
		contrl[3] = (short)(n = NINT);
	for (i = 0; i < n; i++)
		intin[i] = (short)rw(gii + 2 * (u32)i);

	if (st_rez >= 0 && contrl[6] < 200 && !(contrl[0] == 1 && intin[0] > 10) && st_vdi(contrl, intin, ptsin, gc)) {
		ww(gc + 4, 0);
		ww(gc + 8, 0);
		return 0;
	}
	if (card && contrl[6] < 200 && op != 1 && card_vdi(contrl, intin, intout)) {
		ww(gc + 4, 0);
		ww(gc + 8, (u32)(op == 26 ? 4 : 0));
		for (i = 0; op == 26 && i < 4; i++)
			ww(gio + 2 * (u32)i, (u16)intout[i]);
		return 0;
	}
	switch (op) {
	case 109:                               /* vro_cpyfm */
	case 121:                               /* vrt_cpyfm */
	case 110:                               /* vr_trnfm */
		blit = 1;
		if (op == 110) {
			raster_get(&s, rl(gc + 14), -1, -1, rw(rl(gc + 14) + 10) != 0);
			raster_get(&d, rl(gc + 18), -1, -1, s.m.fd_stand == 0);
			d.m.fd_h = s.m.fd_h;    /* the VDI goes by the source's size */
			d.m.fd_wdwidth = s.m.fd_wdwidth;
			d.m.fd_nplanes = s.m.fd_nplanes;
			d.unit = raster_unit(&s.m, s.m.fd_stand == 0);
			d.at = (u32)d.m.fd_addr;
			d.len = s.len;
		} else {
			raster_get(&s, rl(gc + 14), rows(ptsin[1], ptsin[3], 0), rows(ptsin[1], ptsin[3], 1), 0);
			raster_get(&d, rl(gc + 18), rows(ptsin[5], ptsin[7], 0),
			           rows(ptsin[5], ptsin[7], 0) + rows(ptsin[1], ptsin[3], 1) - rows(ptsin[1], ptsin[3], 0), 0);        /* as high as the source's part */
			if (s.unit && d.unit && s.m.fd_addr == d.m.fd_addr) {   /* one swap for both */
				u32 end = s.at + s.len > d.at + d.len ? s.at + s.len : d.at + d.len;
				if (d.at < s.at)
					s.at = d.at;
				s.len = end - s.at;
				d.unit = 0;
			}
		}
		setptr(contrl + 7, &s.m);
		setptr(contrl + 9, &d.m);
		raster_swap(&s);
		if (op != 110)
			raster_swap(&d);
		break;
	case 118: case 125: case 126: case 127: {       /* vex_*: hooks.c calls them */
		u32 *v = &vex[op == 118 ? 0 : op - 124];
		if (!*v)
			*v = SYSADDR(rts);
		wl(gc + 18, *v);
		*v = rl(gc + 14);
		if (op == 118)
			ww(gio, rw(0x442));
		return 0;
	}
	}

	if (op == 1)
		other = intin[0] > 10;          /* a printer, metafile or memory device */
	else
		other = contrl[6] >= 200;       /* and its handle */
	gdos_in(op);
	/* the native VDI draws on an ST's high resolution screen too */
	int draws = !other && st_shared() && (op == 5 || op == 6 || op == 7 || op == 8 || op == 10 || op == 11 ||
	                                      op == 103 || op == 241);
	if (draws)
		st_give(1);
	vdi_call();
	if (draws)
		st_take(0);
	gdos_out(op);
	if (op == 1 && other && contrl[6]) {    /* the memory device's bitmap */
		ww(gc, contrl[0]);
		ww(gc + 2, contrl[1]);
	}

	if (card && !other)
		card_after(contrl, intin, intout);
	if (st_rez >= 0 && !other && (op == 1 || op == 100 || (op == 102 && !intin[0]))) {        /* the ST's size */
		intout[0] = (short)(st_w - 1);
		intout[1] = (short)(st_h - 1);
		intout[13] = (short)(1 << st_planes);
		intout[39] = st_planes == 1 ? 2 : 512;
	} else if (st_rez >= 0 && !other && op == 102)
		intout[4] = (short)st_planes;
	if ((op == 124 || op == 28) && contrl[2]) {     /* vq_mouse, the locator */
		int x = ptsout[0], y = ptsout[1];
		st_mouse(&x, &y);
		ptsout[0] = (short)x;
		ptsout[1] = (short)y;
	}
	if (blit) {
		if (op == 110) {
			if (s.m.fd_addr != d.m.fd_addr)
				raster_swap(&s);
			raster_swap(&d);
			ww(s.g + 10, s.m.fd_stand);
			ww(d.g + 10, d.m.fd_stand);
		} else {
			raster_swap(&s);
			raster_swap(&d);
		}
	}
	for (i = 0; i < 7; i++)
		if (i != 1 && i != 3)
			ww(gc + 2 * (u32)i, contrl[i]);
	n = contrl[2] < 0 ? 0 : contrl[2] * 2;
	for (i = 0; i < n && i < NPTS; i++)
		ww(gpo + 2 * (u32)i, ptsout[i]);
	n = contrl[4] < 0 ? 0 : contrl[4];
	for (i = 0; i < n && i < NINT; i++)
		ww(gio + 2 * (u32)i, intout[i]);
	if ((op == 100 || op == 1) && !other && contrl[6])
		vdi_opened = 1;
	if ((op == 100 || op == 1) && !other && contrl[6])
		learn_planes(contrl[6]);
	return 0;
}

/* For linea.c and hooks.c: calls of their own. */
void vdi_native(short *c, short *ii, short *pi, short *io, short *po)
{
	VDIPB pb = { c, ii, pi, io, po };
	if (st_own && c[6] == 1)                /* the physical workstation of our workspace */
		c[6] = (short)st_own;
	(void)trap2(0x73, &pb);
}

void handle_phys(int op, int nint, short *ii)
{
	static short c[12], io[4], p[4];
	memset(c, 0, sizeof c);
	c[0] = (short)op;
	c[3] = (short)nint;
	c[6] = 1;
	vdi_native(c, ii, p, io, p);
}

/* ---- object trees ---------------------------------------------------------- */

#define OBSIZE 24
struct spec {                           /* what a shadow's ob_spec points at */
	union {
		TEDINFO ted;
		BITBLK bit;
		ICONBLK icon;
		USERBLK user;
	} u;
	u16 *img;                       /* native copies of image words */
	u32 imglen;
	struct tree *tree;              /* a user object's */
	u32 ub;                         /* and its USERBLK, the program's */
};
struct tree {
	struct tree *next;
	u32 g;                          /* the program's tree */
	int n, cap;
	int kept;                       /* the AES holds on to it */
	OBJECT *o;                      /* the shadow */
	u8 *last;                       /* the program's bytes as of the last sync */
	struct spec *sp;
};
static struct tree *trees;
int aes_on;
static int in_aes;                      /* this program is inside an AES call */

/* Colour icons: the program's CICONBLK and the AES's, from rsrc_load. */
static struct cic { u32 g; long native; } *cics;
static int ncics;

static void sync_in(struct tree *t);
static void sync_out(struct tree *t);

/* A user object: run the program's 68k code, in the middle of an AES call. */
static short user_draw(PARMBLK *pb)
{
	struct spec *sp = (struct spec *)pb->pb_parm;
	static u16 frame[2][15];
	static int depth;
	u32 f;

	if (!in_aes || depth > 1)               /* the AES draws it by itself, elsewhere */
		return (short)pb->pb_currstate;
	f = (u32)frame[depth++];
	wl(f, sp->tree->g);
	ww(f + 4, pb->pb_obj);
	ww(f + 6, pb->pb_prevstate);
	ww(f + 8, pb->pb_currstate);
	ww(f + 10, pb->pb_x);
	ww(f + 12, pb->pb_y);
	ww(f + 14, pb->pb_w);
	ww(f + 16, pb->pb_h);
	ww(f + 18, pb->pb_xc);
	ww(f + 20, pb->pb_yc);
	ww(f + 22, pb->pb_wc);
	ww(f + 24, pb->pb_hc);
	wl(f + 26, rl(sp->ub + 4));
	short r = (short)call_guest(rl(sp->ub), f);
	depth--;
	return r;
}

static u16 *image(struct spec *sp, u32 at, u32 bytes, u32 off, u32 total)
{
	if (sp->imglen < total) {
		u16 *p = malloc(total);
		if (!p)
			return sp->img;
		sp->img = p;                    /* the old one stays: the AES may be drawing it */
		sp->imglen = total;
	}
	for (u32 i = 0; i < bytes / 2; i++)
		sp->img[off / 2 + i] = (u16)rw(at + 2 * i);
	return sp->img + off / 2;
}

static char nothing[4];

static char *str_in(u32 v)
{
	return v ? (char *)really_at(host(v)) : nothing;
}

/* The native ob_spec for one of the program's. */
static long spec_in(struct tree *t, int i, int type, int flags, u32 v)
{
	struct spec *sp = &t->sp[i];

	if (flags & OF_INDIRECT)
		v = v ? rl(v) : 0;
	switch (type & 0xFF) {
	case G_TEXT: case G_BOXTEXT: case G_FTEXT: case G_FBOXTEXT: {
		TEDINFO *te = &sp->u.ted;
		if (!v) {                       /* Calamus: on an ST, whatever address 0 has */
			memset(te, 0, sizeof *te);
			te->te_ptext = te->te_ptmplt = te->te_pvalid = nothing;
			te->te_font = 3;
			return (long)te;
		}
		te->te_ptext = str_in(rl(v));
		te->te_ptmplt = str_in(rl(v + 4));
		te->te_pvalid = str_in(rl(v + 8));
		for (u32 k = 0; k < 8; k++)
			(&te->te_font)[k] = (short)rw(v + 12 + 2 * k);
		return (long)te;
	}
	case G_IMAGE: {
		BITBLK *b = &sp->u.bit;
		if (!v)
			return 0;
		b->bi_wb = (short)rw(v + 4);
		b->bi_hl = (short)rw(v + 6);
		b->bi_x = (short)rw(v + 8);
		b->bi_y = (short)rw(v + 10);
		b->bi_color = (short)rw(v + 12);
		u32 len = (u32)(b->bi_wb & ~1) * (u32)b->bi_hl;
		if (b->bi_wb <= 0 || b->bi_hl <= 0 || len > 0x100000)
			len = 0;
		b->bi_pdata = (short *)image(sp, rl(v), len, 0, len);
		return (long)b;
	}
	case G_CICON:
		for (int k = 0; k < ncics; k++)
			if (cics[k].g == v)
				return cics[k].native;
		/* fall through: built by hand, its monochrome form */
	case G_ICON: {
		ICONBLK *b = &sp->u.icon;
		if (!v)
			return 0;
		for (u32 k = 0; k < 11; k++)
			(&b->ib_char)[k] = (short)rw(v + 12 + 2 * k);
		b->ib_ptext = (char *)really_at(host(rl(v + 8)));
		u32 len = (u32)((b->ib_wicon + 15) / 16 * 2) * (u32)b->ib_hicon;
		if (b->ib_wicon <= 0 || b->ib_hicon <= 0 || len > 0x40000)
			len = 0;
		(void)image(sp, rl(v), len, 0, 2 * len);
		b->ib_pdata = (short *)image(sp, rl(v + 4), len, len, 2 * len);
		b->ib_pmask = (short *)sp->img;
		return (long)b;
	}
	case G_USERDEF:
		if (!v)
			return 0;
		sp->u.user.ub_code = user_draw;
		sp->u.user.ub_parm = (long)sp;
		sp->tree = t;
		sp->ub = v;
		return (long)&sp->u.user;
	case G_BUTTON: case G_STRING: case G_TITLE:
		return (long)str_in(v);
	}
	return (long)v;                         /* a box's value or a string's address */
}

/* The words of an object, big-endian at p, in OBJECT's order. */
static const u8 ob_words[] = { 0, 2, 4, 6, 8, 10, 16, 18, 20, 22 };

static short *ob_field(OBJECT *o, int off)
{
	return (short *)((char *)o + off);
}

/* On an ST screen the AES draws at the size the picture is shown: offsets 16
 * to 22 are x, y, width and height, and only the root has a place of its own. */
#define ST_XY(off, i) (((off) - 16) / 2 & 1), ((off) < 20 && (i) == 0)

static void sync_in(struct tree *t)
{
	for (int i = 0; i < t->n; i++) {
		u32 g = t->g + OBSIZE * (u32)i;
		u8 *last = t->last + OBSIZE * i;
		OBJECT *o = &t->o[i];
		for (unsigned k = 0; k < sizeof ob_words; k++) {
			int off = ob_words[k];
			if (memcmp((char *)g + off, last + off, 2)) {
				short v = (short)rw(g + (u32)off);
				if (off == 8)
					v &= (short)~OF_INDIRECT;
				if (off == 6 && (v & 0xFF) == G_CICON) {        /* ours only as an icon */
					u32 s = rl(g + 12);
					int k2 = 0;
					if (rw(g + 8) & OF_INDIRECT)
						s = rl(s);
					while (k2 < ncics && cics[k2].g != s)
						k2++;
					if (k2 == ncics)
						v = (short)((v & ~0xFF) | G_ICON);
				}
				if (off >= 16)
					v = (short)st_scale(v, ST_XY(off, i));
				*ob_field(o, off) = v;
				memcpy(last + off, (char *)g + off, 2);
			}
		}
		o->ob_spec.index = spec_in(t, i, o->ob_type, (int)rw(g + 8), rl(g + 12));
	}
}

static void sync_out(struct tree *t)
{
	for (int i = 0; i < t->n; i++) {
		u32 g = t->g + OBSIZE * (u32)i;
		u8 *last = t->last + OBSIZE * i;
		for (unsigned k = 0; k < sizeof ob_words; k++) {
			int off = ob_words[k];
			u32 was = __builtin_bswap16(((u16p *)(last + off))->v), now;
			if (off == 6)
				continue;       /* nobody changes a type */
			now = (u16)*ob_field(&t->o[i], off);
			if (off >= 16)
				now = (u16)st_unscale((short)now, ST_XY(off, i));
			if (off == 8)
				now |= was & OF_INDIRECT;
			if (now != was) {
				ww(g + (u32)off, now);
				memcpy(last + off, (char *)g + off, 2);
			}
		}
	}
}

/* How many objects: all that hang together from the root, and on to the
 * one marked last, for those an objc_delete has taken out. */
static int tree_size(u32 g, int upto)
{
	int max = upto, i;
	for (i = 0; i <= max; i++)
		for (u32 k = 0; k < 6; k += 2) {
			int v = (short)rw(g + OBSIZE * (u32)i + k);
			if (v > max && v < 8192)
				max = v;
		}
	for (i = max; i < max + 256; i++) {
		u32 o = g + OBSIZE * (u32)i;
		int type = rw(o + 6) & 0xFF;
		if (type < G_BOX || type > 63 || (short)rw(o) >= 8192 || (short)rw(o) < -1)
			break;
		if (rw(o + 8) & OF_LASTOB)
			return i + 1;
	}
	return max + 1;
}

static struct tree *shadow(u32 g, int upto)
{
	struct tree *t;
	int n;

	if (!g)
		return NULL;
	for (t = trees; t; t = t->next)
		if (t->g == g)
			break;
	n = tree_size(g, upto);
	if (!t) {
		if (!(t = calloc(1, sizeof *t)))
			return NULL;
		t->g = g;
		t->next = trees;
		trees = t;
	}
	if (n > t->cap) {                       /* the old arrays stay: see kept */
		int cap = n + 8;
		OBJECT *o = calloc((size_t)cap, sizeof *o);
		u8 *last = malloc((size_t)cap * OBSIZE);
		struct spec *sp = calloc((size_t)cap, sizeof *sp);
		if (!o || !last || !sp)
			return NULL;
		if (!t->kept) {
			free(t->o);
			for (int i = 0; i < t->cap; i++)
				free(t->sp[i].img);
			free(t->sp);
		}
		free(t->last);
		t->o = o;
		t->last = last;
		t->sp = sp;
		t->cap = cap;
		t->n = 0;
	}
	for (int i = t->n; i < n; i++)          /* new here: every field counts as changed */
		for (int k = 0; k < OBSIZE; k++)
			t->last[OBSIZE * i + k] = (u8)~rb(g + OBSIZE * (u32)i + (u32)k);
	t->n = n;
	return t;
}

/* An address from the AES: the program's tree if it is a shadow. */
static u32 unshadow(u32 v)
{
	for (struct tree *t = trees; t; t = t->next)
		if ((u32)t->o == v)
			return t->g;
	return v;
}

/* ---- AES ------------------------------------------------------------------- */

static short global[16];

/* One call's native parameters; a user object may make AES calls itself. */
struct aescall {
	short control[8], intin[24], intout[24];
	long addrin[12], addrout[8];
	struct tree *used[4];
	int nused;
	short msg[8];
	MENU menu[2];
	MFORM form;
	MN_SET set;
	long shelw[5];
};

/* What the addresses of each call are:
 *   s bytes (a string, a buffer)   T a tree     R a tree the AES keeps
 *   m a message it fills in        f a mouse form
 *   P MENU in   Q MENU out         S MN_SET, both ways   p an address, filled in */
static const struct { short op; char args[4]; } aesargs[] = {
	{ 13, "s" }, { 18, "s" }, { 23, "m" }, { 25, "m" },
	{ 30, "R" }, { 31, "T" }, { 32, "T" }, { 33, "T" }, { 34, "Ts" }, { 35, "s" },
	{ 36, "PQ" }, { 37, "RP" }, { 38, "T" }, { 39, "S" },
	{ 40, "T" }, { 41, "T" }, { 42, "T" }, { 43, "T" }, { 44, "T" }, { 45, "T" }, { 46, "T" }, { 47, "T" },
	{ 50, "T" }, { 52, "s" }, { 54, "T" }, { 55, "T" }, { 56, "T" },
	{ 75, "T" }, { 76, "T" }, { 78, "f" }, { 80, "s" }, { 81, "s" }, { 90, "ss" }, { 91, "sss" },
	{ 120, "ss" }, { 121, "ss" }, { 122, "s" }, { 123, "s" }, { 124, "s" }, { 125, "ps" }, { 127, "ss" },
};

static long use_tree(struct aescall *c, u32 g, int upto, int keep)
{
	struct tree *t = shadow(g, upto);
	if (!t)
		return 0;
	t->kept |= keep;
	sync_in(t);
	if (c->nused < 4)
		c->used[c->nused++] = t;
	return (long)t->o;
}

static void menu_in(struct aescall *c, MENU *m, u32 g)
{
	m->mn_tree = (OBJECT *)use_tree(c, rl(g), 0, 1);
	m->mn_menu = (short)rw(g + 4);
	m->mn_item = (short)rw(g + 6);
	m->mn_scroll = (short)rw(g + 8);
	m->mn_keystate = (short)rw(g + 10);
}
static void menu_out(const MENU *m, u32 g)
{
	wl(g, unshadow((u32)m->mn_tree));
	ww(g + 4, m->mn_menu);
	ww(g + 6, m->mn_item);
	ww(g + 8, m->mn_scroll);
	ww(g + 10, m->mn_keystate);
}

static void words_out(u32 g, const short *w, int n)
{
	for (int i = 0; i < n; i++)
		ww(g + 2 * (u32)i, w[i]);
}

/* A message with a tree's address in it (MN_SELECTED: words 5 and 6). */
static void message_out(u32 g, short *m)
{
	if (m[0] == MN_SELECTED) {
		u32 v = (u32)(u16)m[5] << 16 | (u16)m[6];
		v = unshadow(v);
		m[5] = (short)(v >> 16);
		m[6] = (short)v;
	}
	words_out(g, m, 8);
}

/* ---- resources ------------------------------------------------------------- */

static void native_aes(int op, int nii, int nio, int nai, int nao, short *ii, short *io, long *ai, long *ao)
{
	short ctl[5] = { (short)op, (short)nii, (short)nio, (short)nai, (short)nao };
	AESPB pb;
	pb.control = ctl;
	pb.global = global;
	pb.intin = ii;
	pb.intout = io;
	pb.addrin = ai;
	pb.addrout = ao;
	(void)trap2(200, &pb);
}

/* The program gives this memory back. Trees in it are no more; on an ST they would stay readable, and AtariWorks takes its
 * menu off the bar only after its rsrc_free. So the bar and the desktop let go of theirs here, while all is still there. */
static u32 bar_tree, desk_tree;
void trees_gone(u32 from, u32 size)
{
	short ii[6] = { 0 }, io[8];
	long ai[2] = { 0, 0 }, ao[2];
	if (bar_tree && bar_tree - from < size) {
		native_aes(30, 1, 1, 1, 0, ii, io, ai, ao);
		bar_tree = 0;
	}
	if (desk_tree && desk_tree - from < size) {
		ii[1] = WF_NEWDESK;
		native_aes(105, 6, 1, 0, 0, ii, io, ai, ao);
		desk_tree = 0;
	}
	for (struct tree *t = trees; t; t = t->next)
		if (t->g && t->g - from < size) {
			t->g = 0;               /* (its copy stays: the AES may know it) */
			t->kept = 0;
		}
}

/* One object's coordinates from characters to pixels, by the AES's rules. */
static void obfix(u32 g)
{
	OBJECT o;
	if (st_rez == 0 || st_rez == 1) {       /* its characters are 8 by 8 */
		for (u32 k = 16; k < 24; k += 2) {
			u32 v = rw(g + k);
			ww(g + k, (v & 0xFF) * 8 + (u32)(int)(signed char)(v >> 8));
		}
		return;
	}
	short ii[2] = { 0, 0 }, io[8];
	long ai[2] = { (long)&o, 0 }, ao[2];
	memset(&o, 0, sizeof o);
	o.ob_x = (short)rw(g + 16);
	o.ob_y = (short)rw(g + 18);
	o.ob_width = (short)rw(g + 20);
	o.ob_height = (short)rw(g + 22);
	native_aes(114, 1, 1, 1, 0, ii, io, ai, ao);
	ww(g + 16, o.ob_x);
	ww(g + 18, o.ob_y);
	ww(g + 20, o.ob_width);
	ww(g + 22, o.ob_height);
}

static void relptr(u32 at, u32 base)
{
	u32 v = rl(at);
	if (v != 0xFFFFFFFFu)
		wl(at, v + base);
}

/* The offsets of a resource at base become addresses, its characters pixels. */
static void rsc_fix(u32 b, u32 gglobal)
{
	u32 ob = b + rw(b + 2), ted = b + rw(b + 4), ib = b + rw(b + 6), bb = b + rw(b + 8);
	u32 frstr = b + rw(b + 10), frimg = b + rw(b + 16), tri = b + rw(b + 18);
	u32 i, cic = 0, ncic = 0, k;

	for (i = 0; i < rw(b + 24); i++)
		for (k = 0; k < 12; k += 4)
			relptr(ted + 28 * i + k, b);
	for (i = 0; i < rw(b + 26); i++)
		for (k = 0; k < 12; k += 4)
			relptr(ib + 34 * i + k, b);
	for (i = 0; i < rw(b + 28); i++)
		relptr(bb + 14 * i, b);
	for (i = 0; i < rw(b + 30); i++)
		relptr(frstr + 4 * i, b);
	for (i = 0; i < rw(b + 32); i++)
		relptr(frimg + 4 * i, b);
	for (i = 0; i < rw(b + 22); i++)
		relptr(tri + 4 * i, b);

	if (rw(b) & 4) {                        /* colour icons: a table, then each with its data */
		u32 ext = b + rw(b + 34), off = rl(ext + 4);
		if (off && off != 0xFFFFFFFFu) {
			cic = b + off;
			while (rl(cic + 4 * ncic) != 0xFFFFFFFFu)
				ncic++;
			u32 p = cic + 4 * (ncic + 1);
			for (i = 0; i < ncic; i++) {
				u32 words = rw(p + 22) / 16u * rw(p + 24), nres = rl(p + 34), at = p;
				wl(cic + 4 * i, p);
				p += 38;
				wl(at + 4, p);                  /* ib_pdata, ib_pmask, ib_ptext */
				wl(at, p + 2 * words);
				p += 4 * words;
				if (!rl(at + 8) || rl(at + 8) >= rw(b + 34))
					wl(at + 8, p);
				else
					wl(at + 8, rl(at + 8) + b);
				p += 12;
				u32 link = at + 34;
				for (k = 0; k < nres; k++) {
					u32 planes = rw(p), sel = rl(p + 10), size = 2 * words;
					wl(link, p);
					link = p + 18;
					wl(p + 2, p + 22);
					wl(p + 6, p + 22 + planes * size);
					if (sel) {
						wl(p + 10, p + 22 + (planes + 1) * size);
						wl(p + 14, p + 22 + (2 * planes + 1) * size);
					}
					p += 22 + (planes + 1) * size * (sel ? 2 : 1);
				}
				wl(link, 0);
			}
		}
	}

	for (i = 0; i < rw(b + 20); i++) {      /* rsh_nobs */
		u32 o = ob + 24 * i;
		int type = rw(o + 6) & 0xFF;
		obfix(o);
		switch (type) {
		case G_BOX: case G_IBOX: case G_BOXCHAR:
			break;
		case G_CICON:
			if (rl(o + 12) < ncic)
				wl(o + 12, rl(cic + 4 * rl(o + 12)));
			break;
		default:
			relptr(o + 12, b);
		}
	}
	if (gglobal) {
		wl(gglobal + 10, tri);
		wl(gglobal + 14, b);
		ww(gglobal + 18, rw(b + 34));
	}
}

/* The AES loads the file too when it has colour icons: it makes them the
 * screen's format, and the shadows use its copies. */
static void color_icons(const char *name, u32 b)
{
	short ii[2], io[8];
	long ai[2] = { (long)really_at((u32)name), 0 }, ao[2];
	native_aes(110, 0, 1, 1, 0, ii, io, ai, ao);
	if (!io[0])
		return;
	/* Atari's AES has the address as a long there, XGEM its high word first (and no colour icons of its own) */
	u32 lo = (u16)global[7] | (u32)(u16)global[8] << 16, hi = (u32)(u16)global[7] << 16 | (u16)global[8];
	u32 tr = (u16)global[5] | (u32)(u16)global[6] << 16;
	if (hi - 0x100000 < 0x7FF00000 && (tr - lo > 0x20000 || lo < 0x100000))
		return;
	u16 *h = (u16 *)lo;
	OBJECT *no = (OBJECT *)(void *)((char *)h + h[1]);
	u32 go = b + rw(b + 2), n = rw(b + 20);
	struct cic *c = realloc(cics, ((u32)ncics + n) * sizeof *c);
	if (!c)
		return;
	cics = c;
	for (u32 i = 0; i < n; i++)
		if ((no[i].ob_type & 0xFF) == G_CICON) {
			cics[ncics].g = rl(go + 24 * i + 12);
			cics[ncics++].native = no[i].ob_spec.index;
		}
}

static int rsrc_load(const char *name, u32 gglobal)
{
	char path[256];
	short ii[2], io[8];
	long ai[2] = { (long)path, 0 }, ao[2];

	strncpy(path, name, sizeof path - 1);
	path[sizeof path - 1] = 0;
	native_aes(124, 0, 1, 1, 0, ii, io, ai, ao);    /* shel_find */
	if (!io[0])
		return 0;
	int fh = (int)Fopen(path, 0);
	if (fh < 0)
		return 0;
	long len = Fseek(0L, fh, 2);
	(void)Fseek(0L, fh, 0);
	u32 b = len >= 36 ? (u32)g_malloc(len + 4) : 0;       /* the program's, but not for its Mfree */
	if ((long)b <= 0) {
		(void)Fclose(fh);
		return 0;
	}
	long got = Fread(fh, len, (void *)b);
	(void)Fclose(fh);
	if (got != len) {
		(void)g_mfree(b);
		return 0;
	}
	int ext = rw(b) & 4;
	rsc_fix(b, gglobal);
	if (ext)
		color_icons(name, b);
	return 1;
}

static u32 rsrc_addr(u32 gglobal, int type, u32 i)
{
	u32 b = rl(gglobal + 14), tri = rl(gglobal + 10);

	if (type == 0)
		return tri ? rl(tri + 4 * i) : 0;
	if (!b)
		return 0;
	switch (type) {
	case 1:  return b + rw(b + 2) + 24 * i;                 /* R_OBJECT */
	case 2:  return b + rw(b + 4) + 28 * i;                 /* R_TEDINFO */
	case 3:  return b + rw(b + 6) + 34 * i;                 /* R_ICONBLK */
	case 4:  return b + rw(b + 8) + 14 * i;                 /* R_BITBLK */
	case 5:  return rl(b + rw(b + 10) + 4 * i);             /* R_STRING */
	case 6:  return rl(b + rw(b + 16) + 4 * i);             /* R_IMAGEDATA */
	case 7:  return b + rw(b + 2) + 24 * i + 12;            /* R_OBSPEC */
	case 8:  return b + rw(b + 4) + 28 * i;                 /* R_TEPTEXT ... */
	case 9:  return b + rw(b + 4) + 28 * i + 4;
	case 10: return b + rw(b + 4) + 28 * i + 8;
	case 11: return b + rw(b + 6) + 34 * i;                 /* R_IBPMASK ... */
	case 12: return b + rw(b + 6) + 34 * i + 4;
	case 13: return b + rw(b + 6) + 34 * i + 8;
	case 14: return b + rw(b + 8) + 14 * i;                 /* R_BIPDATA */
	case 15: return b + rw(b + 10) + 4 * i;                 /* R_FRSTR */
	case 16: return b + rw(b + 16) + 4 * i;                 /* R_FRIMG */
	}
	return 0;
}

/* one of XGEM's own calls: up to two addresses */
void aes_xgem(int op, int nii, int nio, const short *in, short *out, void *a0, void *a1)
{
	short ii[20], io[20] = { 0 };
	long ai[2] = { (long)a0, (long)a1 }, ao[2];
	memcpy(ii, in, (size_t)nii * 2);
	native_aes(op, nii, nio, a1 ? 2 : a0 ? 1 : 0, 0, ii, io, ai, ao);
	memcpy(out, io, 8 * sizeof *out);
}

void aes_native(int op, int nii, int nio, int nai, const short *in, short *out, long addr)
{
	short ii[20], io[20];
	static short dummy[8];
	long ai[2] = { addr ? addr : (long)dummy, 0 }, ao[2];
	memcpy(ii, in, (size_t)nii * 2);
	native_aes(op, nii, nio, nai, 0, ii, io, ai, ao);
	memcpy(out, io, (size_t)nio * 2);
}

static u32 do_aes(u32 pb)
{
	u32 gc = rl(pb), gg = rl(pb + 4), gii = rl(pb + 8), gio = rl(pb + 12), gai = rl(pb + 16), gao = rl(pb + 20);
	struct aescall c;
	const char *args = "";
	int i, op, nii, nio, nai;
	u32 ga[12];
	AESPB npb;

	memset(&c, 0, sizeof c);
	op = (short)rw(gc);
#ifdef TRACE_AES
	{ char b[80]; snprintf(b, sizeof b, "AES %d (%d %d %d) %x\r\n", op, (short)rw(gc+2), (short)rw(gii), (short)rw(gii+2), rw(gc+6) ? rl(gai) : 0); (void)Cconws(b); }
#endif
	for (i = 0; i < 5; i++)
		c.control[i] = (short)rw(gc + 2 * (u32)i);
	nii = c.control[1] < 0 ? 0 : c.control[1] > 20 ? 20 : c.control[1];
	nio = c.control[2] < 0 ? 0 : c.control[2] > 20 ? 20 : c.control[2];
	nai = c.control[3] < 0 ? 0 : c.control[3] > 8 ? 8 : c.control[3];
	for (i = 0; i < nii; i++)
		c.intin[i] = (short)rw(gii + 2 * (u32)i);
	for (i = 0; i < 12; i++)
		ga[i] = i < nai ? host(rl(gai + 4 * (u32)i)) : 0;
#ifdef TRACE_TRAPS
	{ char b[120]; snprintf(b, sizeof b, " aes %d: gl %x ii %x io %x ai %x ao %x a0 %x '%.20s'\r\n", op, gg, gii, gio, gai, gao, ga[0], op == 110 && ga[0] ? (const char *)ga[0] : ""); (void)Cconws(b); }
#endif

	/* the resource calls are ours: the resource is the program's memory */
	switch (op) {
	case 110:
		ww(gio, rsrc_load((const char *)ga[0], gg));
		return 0;
	case 111: {
		u32 b = rl(gg + 14);
		if (b)
			trees_gone(b, rw(b) & 4 ? rl(b + rw(b + 34)) : rw(b + 34));
		ww(gio, b && g_mfree(b) == 0);
		wl(gg + 14, 0);
		wl(gg + 10, 0);
		return 0;
	}
	case 112: {
		u32 v = rsrc_addr(gg, c.intin[0], (u16)c.intin[1]);
		if (gao)
			wl(gao, v);
		ww(gio, v != 0);
		return 0;
	}
	case 113: {
		u32 v = rsrc_addr(gg, c.intin[0], (u16)c.intin[1]);
		if (v && c.intin[0] >= 7)
			wl(v, ga[0]);
		ww(gio, v != 0);
		return 0;
	}
	case 114:
		obfix(ga[0] + 24 * (u32)(u16)c.intin[0]);
		ww(gio, 1);
		return 0;
	case 115:
		rsc_fix(ga[0], gg);
		ww(gio, 1);
		return 0;
	case 14: case 15:                       /* appl_tplay, appl_trecord: not bridged */
		ww(gio, 0);
		return 0;
	}

	/* what the program changed in trees the AES holds */
	for (struct tree *t = trees; t; t = t->next)
		if (t->kept)
			sync_in(t);

	for (i = 0; i < (int)(sizeof aesargs / sizeof *aesargs); i++)
		if (aesargs[i].op == op)
			args = aesargs[i].args;
	if (op == 30 && c.intin[0] != 1) {      /* menu_bar, off: nobody looks at the tree */
		args = "";
		if (!c.intin[0])
			bar_tree = 0;
	} else if (op == 30)
		bar_tree = ga[0];
	if (op == 78 && c.intin[0] != 255)
		args = "";                      /* graf_mouse: a form only with 255 */
	for (i = 0; i < nai; i++)
		c.addrin[i] = (long)really_at(ga[i]);
	for (i = 0; args[i]; i++) {
		if (!ga[i]) {
			if (args[i] == 'T' || (args[i] == 'R' && op != 30)) {
				ww(gio, 0);     /* no tree, nothing to do: the AES would follow it */
				return 0;
			}
			continue;
		}
		switch (args[i]) {
		case 'T': case 'R': {
			int upto = 0;           /* the objects the call names must be there */
			if (op == 40)
				upto = c.intin[0] > c.intin[1] ? c.intin[0] : c.intin[1];
			else if ((op >= 31 && op <= 34) || op == 41 || (op >= 44 && op <= 47))
				upto = c.intin[0] & 0x7FFF;
			c.addrin[i] = use_tree(&c, ga[i], upto, args[i] == 'R');
			if (!c.addrin[i]) {
				die("68k program: no memory for a copy of its object tree");
				ww(gio, 0);
				return 0;
			}
			break;
		}
		case 'm':
			c.addrin[i] = (long)c.msg;
			break;
		case 'f':
			for (int k = 0; k < 37; k++)
				((short *)&c.form)[k] = (short)rw(ga[i] + 2 * (u32)k);
			c.addrin[i] = (long)&c.form;
			break;
		case 'P':
			menu_in(&c, &c.menu[0], ga[i]);
			c.addrin[i] = (long)&c.menu[0];
			break;
		case 'Q':
			c.addrin[i] = (long)&c.menu[1];
			break;
		case 'S':
			for (u32 k = 0; k < 4; k++)
				((long *)&c.set)[k] = (long)rl(ga[i] + 4 * k);
			((short *)&c.set)[8] = (short)rw(ga[i] + 16);
			c.addrin[i] = (long)&c.set;
			break;
		case 'p':
			c.addrin[i] = (long)&c.shelw[0];
			break;
		}
	}
	switch (op) {
	case 11:                                /* appl_read(id, len, buf): words */
		break;
	case 12:                                /* appl_write */
		swab_words(ga[0], (u16)c.intin[1]);
		break;
	case 105:                               /* wind_set: a tree's address in two words */
		if (c.intin[1] == WF_NEWDESK || c.intin[1] == WF_TOOLBAR) {
			u32 g = (u32)(u16)c.intin[2] << 16 | (u16)c.intin[3];
			if (c.intin[1] == WF_NEWDESK)
				desk_tree = g;
			if (g) {
				u32 n = (u32)use_tree(&c, g, 0, 1);
				c.intin[2] = (short)(n >> 16);
				c.intin[3] = (short)n;
			}
		}
		break;
	case 121:                               /* shel_write: the extended command block */
		if ((c.intin[0] & 0xFF) == 10 || (c.intin[0] & 0xFF) == 7) {
			for (int k = 0; k < 8; k++)
				c.msg[k] = (short)rw(ga[0] + 2 * (u32)k);
			c.addrin[0] = (long)c.msg;
		} else if (c.intin[0] & 0x0F00) {
			for (u32 k = 0; k < 5; k++)
				c.shelw[k] = (c.intin[0] & (k == 1 ? 0x100 : k == 2 ? 0x200 : k == 3 ? 0x400 : k == 4 ? 0x800 : 0xF00))
				             ? (long)rl(ga[0] + 4 * k) : 0;
			c.addrin[0] = (long)c.shelw;
		}
		break;
	}

	if (st_rez >= 0) {                      /* rectangles, first word of each */
		static const struct { short op, at; } r[] = { { 42, 2 }, { 51, 1 }, { 51, 5 }, { 43, 2 } };
		for (unsigned k = 0; k < sizeof r / sizeof *r; k++)
			if (r[k].op == op)
				for (int j = 0; j < (op == 43 ? 2 : 4); j++)
					c.intin[r[k].at + j] = (short)st_scale(c.intin[r[k].at + j], j & 1, j < 2);
	}
	if (st_shared() && op == 42) {          /* objc_draw: nothing past our screen */
		if (c.intin[2] + c.intin[4] > 640)
			c.intin[4] = (short)(640 - c.intin[2]);
		if (c.intin[3] + c.intin[5] > 400)
			c.intin[5] = (short)(400 - c.intin[3]);
	}
	npb.control = c.control;
	npb.global = global;
	npb.intin = c.intin;
	npb.intout = c.intout;
	npb.addrin = c.addrin;
	npb.addrout = c.addrout;
	int dialog = op == 50 || op == 52 || op == 53 || op == 90 || op == 91;
	int shared = st_shared();
	int draws = shared && !(op <= 19 || op == 31 || op == 32 || op == 40 || op == 41 || (op >= 43 && op <= 45) || op == 54 ||
	                        (op >= 77 && op <= 82) || op == 104 || op == 106 || op == 108 || op >= 110);
	if (draws)
		st_give(!dialog && !(op >= 20 && op <= 25));
	if (dialog)
		st_pause(1);
	in_aes++;
	if (op >= 20 && op <= 25 && hooks_on())
		aes_wait(op, c.intin, c.intout, op == 23 || op == 25 ? c.msg : NULL);
	else
		(void)trap2(200, &npb);
	in_aes--;
	if (op == 10 || op == 19)
		aes_on = op == 10 && c.intout[0] >= 0;
	if (dialog)
		st_pause(shared ? 2 : 0);
	if (draws)
		st_take(op >= 20 && op <= 25);
	if (shared && op == 54) {               /* the middle of our screen, not of the real one */
		int dx = (640 - c.intout[3]) / 2 - c.intout[1], dy = (400 - c.intout[4]) / 2 - c.intout[2];
		if (c.intout[2] + dy < 19)      /* not over the menu bar */
			dy = 19 - c.intout[2];
		c.intout[1] = (short)(c.intout[1] + dx);
		c.intout[2] = (short)(c.intout[2] + dy);
		if (c.nused) {                  /* the AES has moved the root too */
			c.used[0]->o[0].ob_x = (short)(c.used[0]->o[0].ob_x + dx);
			c.used[0]->o[0].ob_y = (short)(c.used[0]->o[0].ob_y + dy);
		}
	}
	if (shared && op == 104 && !c.intin[0] && (c.intin[1] == 4 || c.intin[1] == 5 || c.intin[1] == 7 ||
	                                           c.intin[1] == 11 || c.intin[1] == 12)) {
		if (c.intout[1] + c.intout[3] > 640)    /* the desktop's rectangles */
			c.intout[3] = (short)(640 - c.intout[1]);
		if (c.intout[2] + c.intout[4] > 400)
			c.intout[4] = (short)(400 - c.intout[2]);
	}
	if (st_rez >= 0 && (op == 44 || op == 54))
		for (int j = 0; j < (op == 44 ? 2 : 4); j++)
			c.intout[1 + j] = (short)st_unscale(c.intout[1 + j], j & 1, j < 2);
	if ((st_rez == 0 || st_rez == 1) && op == 77) {         /* graf_handle */
		c.intout[1] = c.intout[2] = 8;
		c.intout[3] = c.intout[4] = 11;
	}
	if (st_rez >= 0 && (op == 21 || op == 22 || op == 25 || op == 79)) {    /* the mouse */
		int x = c.intout[1], y = c.intout[2];
		st_mouse(&x, &y);
		c.intout[1] = (short)x;
		c.intout[2] = (short)y;
	}

	for (i = 0; i < c.nused; i++)
		sync_out(c.used[i]);
	for (struct tree *t = trees; t; t = t->next)
		if (t->kept)
			sync_out(t);

	for (i = 0; args[i]; i++) {
		if (!ga[i])
			continue;
		switch (args[i]) {
		case 'm':
			if (op == 23 || (c.intout[0] & MU_MESAG))
				message_out(ga[i], c.msg);
			break;
		case 'Q':
			if (c.intout[0])
				menu_out(&c.menu[1], ga[i]);
			break;
		case 'S':
			for (u32 k = 0; k < 4; k++)
				wl(ga[i] + 4 * k, ((long *)&c.set)[k]);
			ww(ga[i] + 16, ((short *)&c.set)[8]);
			break;
		case 'p':
			wl(ga[i], c.shelw[0]);
			break;
		}
	}
	if (op == 11)
		swab_words(ga[0], (u16)c.intin[1]);
	if (op == 12)
		swab_words(ga[0], (u16)c.intin[1]);
	if (op == 104 && (c.intin[1] == WF_NEWDESK || c.intin[1] == WF_TOOLBAR)) {
		u32 v = unshadow((u32)(u16)c.intout[1] << 16 | (u16)c.intout[2]);
		c.intout[1] = (short)(v >> 16);
		c.intout[2] = (short)v;
	}
	words_out(gio, c.intout, nio);
	for (i = 0; i < 15; i++)                /* 5 to 9 are the resource's, the program's own */
		if (i < 5 || i > 9)
			ww(gg + 2 * (u32)i, global[i]);
	return 0;
}

u32 do_trap2(void)
{
	u32 d0 = REG(D0) & 0xFFFF, pb = REG(D1);

	switch (d0) {
	case 0x73:
		(void)do_vdi(pb);
		return 0;
	case 200:
	case 201:
		if (d0 == 201 || !pb) {         /* appl_yield */
			(void)trap2(201, NULL);
			return 0;
		}
		return do_aes(pb);
	case 0:                                 /* Pterm the old way */
		guest_exit(0);
	}
	if (d0 == 0xFFFE) {                     /* vq_gdos: without a GDOS d0 is unchanged */
		long r = trap2(-2, NULL);
		if (r != -2)
			return (u32)r;
	}
	return REG(D0);
}
