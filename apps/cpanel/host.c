/* What gem4xe's AES does for its control panel (third_party/gem4xe/src/aes/shel.c), for gem4x86: the modules in C:\CPX
 * (or CPXPATH) are found, listed with their settings, loaded, and their small files kept.
 *
 * Two kinds of file are listed. A native module has gem4xe's magic. One of Atari's has $0064, a big-endian header
 * and 68000 code: that one is opened in a window of its own by COPS68.APP, COPS (GPL-2, freemint/cops) as built
 * for a 68000, which the kernel's 68k layer runs. Its settings are kept as on the ST, in the .CPX, by COPS. */
#include "gem.h"
#include "cpx.h"
#include <stdlib.h>
#include <stdio.h>

#define MAXCPX 64
#define ATARI  0x0064
#ifdef __x86_64__
#define CPX_X32 1
#else
#define CPX_X32 0
#endif

static CPXSLOT slots[MAXCPX];
static UBYTE old[MAXCPX];               /* one of Atari's */
static WORD nslots;
static char dir[128];
static int read_yet;

static const char *folder(void)
{
	const char *e;
	if (!dir[0]) {
		e = getenv("CPXPATH");
		strcpy(dir, e && strlen(e) < 100 ? e : "C:\\CPX");
		if (dir[strlen(dir) - 1] != '\\')
			strcat(dir, "\\");
	}
	return dir;
}

static char *path(char *b, const char *name) { return strcat(strcpy(b, folder()), name); }

static UWORD turn(UWORD v) { return (UWORD)(v >> 8 | v << 8); }

static void turn_header(CPXHEAD *h)
{
	int i;
	h->magic = turn(h->magic);
	h->flags = turn(h->flags);
	h->cpx_id = (LONG)__builtin_bswap32((ULONG)h->cpx_id);
	h->cpx_version = turn(h->cpx_version);
	for (i = 0; i < 48; i++)
		h->icon[i] = turn(h->icon[i]);
	h->i_info = turn(h->i_info);
	h->t_info = turn(h->t_info);
}

static LONG small_file(WORD write, WORD n, const char *name, void *buf)
{
	char p[160];
	LONG r, h = write ? Fcreate(path(p, name), 0) : Fopen(path(p, name), 0);
	if (h < 0)
		return h;
	r = write ? Fwrite((short)h, n, buf) : Fread((short)h, n, buf);
	Fclose((short)h);
	return r;
}

static int before(const CPXSLOT *a, const CPXSLOT *b) { return strcmp(a->file, b->file) < 0; }

static void find_all(void)
{
	_DTA d, *was = Fgetdta();
	char p[160];
	LONG r;
	nslots = 0;
	Fsetdta(&d);
	for (r = Fsfirst(path(p, "*.CPX"), 0); r == 0 && nslots < MAXCPX; r = Fsnext()) {
		CPXSLOT s;
		int i, o;
		memset(&s, 0, sizeof s);
		if (small_file(0, CPX_HDR_SIZE, d.dta_name, &s.hdr) != CPX_HDR_SIZE)
			continue;
		o = s.hdr.magic == turn(ATARI);
		if (!o && s.hdr.magic != CPX_MAGIC)
			continue;
		if (o)
			turn_header(&s.hdr);
		else {                          /* its picture comes by bytes */
			for (i = 0; i < 48; i++)
				s.hdr.icon[i] = turn(s.hdr.icon[i]);
		}
		strncpy(s.file, d.dta_name, 13);
		memset(s.hdr.reserved, 0, sizeof s.hdr.reserved);
		if (!o) {                       /* its settings, beside it */
			char *e;
			strcpy(p, s.file);
			if ((e = strrchr(p, '.')))
				*e = 0;
			strcat(p, ".CFG");
			(void)small_file(0, 64, p, s.hdr.buffer);
		}
		for (i = nslots++; i > 0 && before(&s, &slots[i - 1]); i--) {
			slots[i] = slots[i - 1];
			old[i] = old[i - 1];
		}
		slots[i] = s;
		old[i] = (UBYTE)o;
	}
	Fsetdta(was);
	read_yet = 1;
}

WORD host_getinfo(WORD what, WORD *a, WORD *b, WORD *c, WORD *d)
{
	ULONG at = (ULONG)(uintptr_t)slots;
	if (what != AES_CPX)
		return mt_appl_getinfo(what, a, b, c, d, aes_global);
	if (!read_yet)
		find_all();
	*a = nslots;
	*b = (WORD)(at >> 16);
	*c = (WORD)at;
	*d = (WORD)sizeof(CPXSLOT);
	return 1;
}

static void run_old(const char *name)
{
	static char app[160], tail[130];
	short id;
	path(app, "COPS68.APP");
	sprintf(tail + 1, "%s", name);
	tail[0] = (char)strlen(name);
	id = shel_write(1, 1, 100, app, tail);  /* beside us, as a GEM program */
	if (!id)
		form_alert(1, "[1][This module is one of the|Atari ST's. COPS68.APP opens|it, and it is not in the|folder with the modules.][ OK ]");
}

/* A native module: the header, then a program as i386-tos-gcc makes them (elf2prg), linked with modules/start.c
 * instead of a program's start-up code. It is put where there is room and called; it runs as part of the panel. */
static void *code[MAXCPX];

static ULONG be32(const UBYTE *p) { return (ULONG)p[0] << 24 | (ULONG)p[1] << 16 | (ULONG)p[2] << 8 | p[3]; }

static void *bring(const char *name)
{
	char p[160];
	UBYTE h[28], *fix, *m;
	LONG f = Fopen(path(p, name), 0), size;
	ULONG text, data, bss, len, at;
	if (f < 0)
		return 0;
	size = Fseek(0, (short)f, 2);
	Fseek(CPX_HDR_SIZE, (short)f, 0);
	if (Fread((short)f, 28, h) != 28 || h[0] != 0x60 || h[1] != (CPX_X32 ? 0x64 : 0x86))
		goto no;
	text = be32(h + 2);
	data = be32(h + 6);
	bss = be32(h + 10);
	len = text + data;
	if ((LONG)(CPX_HDR_SIZE + 28 + len) > size || bss > 0x400000 || !(m = malloc(len + bss + 16)))
		goto no;
	memset(m, 0, len + bss + 16);
	if (Fread((short)f, (LONG)len, m) != (LONG)len)
		goto bad;
	size -= CPX_HDR_SIZE + 28 + (LONG)len;
	if (!(fix = malloc((size_t)size + 8)))
		goto bad;
	memset(fix, 0, (size_t)size + 8);
	Fread((short)f, size, fix);
	at = be32(fix);
	if (at) {                               /* one long, then distances; 1: 254 further */
		UBYTE *q = fix + 4;
		for (;;) {
			if (at + 4 > len)
				break;
			{
				ULONG v;
				memcpy(&v, m + at, 4);
				v += (ULONG)(uintptr_t)m;
				memcpy(m + at, &v, 4);
			}
			while (*q == 1) {
				at += 254;
				q++;
			}
			if (!*q)
				break;
			at += *q++;
		}
	}
	free(fix);
	Fclose((short)f);
	return m;
bad:
	free(m);
no:
	Fclose((short)f);
	return 0;
}

LONG Cpxload(WORD i, WORD on)
{
	XCPB *pb;
	CPXINFO *(*start)(XCPB *, const short *);
	if (i < 0 || i >= nslots)
		return -1;
	if (!on) {                              /* closed */
		if (code[i] && !(slots[i].hdr.flags & CPX_RESIDENT)) {
			free(code[i]);
			code[i] = 0;
			slots[i].info = 0;
		}
		return 0;
	}
	pb = *(XCPB **)slots[i].hdr.reserved;
	if (old[i]) {
		if (!pb || !pb->booting)        /* (at the start COPS would come up once for each) */
			run_old(slots[i].file);
		return 0;                       /* and no info: nothing for the panel's own window */
	}
	if (!code[i] && !(code[i] = bring(slots[i].file)))
		return -1;
	start = (CPXINFO *(*)(XCPB *, const short *))code[i];
	slots[i].info = (ULONG)(uintptr_t)start(pb, aes_global);
	return slots[i].info ? 0 : -1;
}

LONG Cpxfile(WORD op, WORD i, const void *a, void *b)
{
	char p[160], q[160];
	switch (op) {
	case CF_RELOAD:
		find_all();
		return nslots;
	case CF_UNLOAD:
		if (i < 0 || i >= nslots)
			return -33;
		for (nslots--; i < nslots; i++) {
			slots[i] = slots[i + 1];
			old[i] = old[i + 1];
		}
		return 0;
	case CF_READ:
	case CF_WRITE:
		return small_file(op == CF_WRITE, i, a, b);
	case CF_RENAME:
		return Frename(0, path(p, a), path(q, b));
	case CF_FIND: {
		_DTA d, *was = Fgetdta();
		LONG r;
		Fsetdta(&d);
		for (r = Fsfirst(path(p, a), 0); r == 0 && i; i--)
			r = Fsnext();
		Fsetdta(was);
		if (r == 0)
			strncpy(b, d.dta_name, 14);
		return r;
	}
	}
	return -32;
}

WORD g4_multi(WORD fl, WORD c, WORD m, WORD s, WORD f1, WORD x1, WORD y1, WORD w1, WORD h1, WORD f2, WORD x2, WORD y2,
              WORD w2, WORD h2, WORD *msg, UWORD lo, UWORD hi, WORD *mx, WORD *my, WORD *mb, WORD *ks, WORD *kr, WORD *nc)
{
	return mt_evnt_multi(fl, c, m, s, f1, x1, y1, w1, h1, f2, x2, y2, w2, h2, msg, (ULONG)hi << 16 | lo, mx, my, mb, ks, kr, nc, aes_global);
}

WORD g4_timer(UWORD lo, UWORD hi) { return mt_evnt_timer((ULONG)hi << 16 | lo, aes_global); }

void rc_union(const GRECT *a, GRECT *b)
{
	WORD r = a->g_x + a->g_w > b->g_x + b->g_w ? a->g_x + a->g_w : b->g_x + b->g_w;
	WORD u = a->g_y + a->g_h > b->g_y + b->g_h ? a->g_y + a->g_h : b->g_y + b->g_h;
	if (a->g_x < b->g_x) b->g_x = a->g_x;
	if (a->g_y < b->g_y) b->g_y = a->g_y;
	b->g_w = r - b->g_x;
	b->g_h = u - b->g_y;
}
