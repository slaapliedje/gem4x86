/* Programs: a file becomes a basepage with the program behind it (Pexec 3), or a basepage alone (5, 7). Starting and
 * ending processes is gemdos/proc.c's.
 *
 * The file is Atari's: a header of 28 bytes, big-endian, then text, data, symbols, and the list of the longs that the
 * program's address is added to. A native program's magic is 0x6086 (0x6064 for x32, 0x60AA for 32-bit ARM), its
 * longs are little-endian and may be at odd addresses. In place of a 68000 program (0x601A) the kernel's 68k runner is loaded, in place of a DOS
 * one ("MZ", or called .COM) the DOS runner, in place of a Windows one ("PE") the runner of win/; the file's path follows the environment, and is at p_runfile. */
#include "fs.h"

#ifdef __x86_64__
#define MAGIC 0x6064
#elif defined(__arm__)
#define MAGIC 0x60AA                    /* 32-bit ARM, gem4pi's */
#else
#define MAGIC 0x6086
#endif

PD *run, *pdtab[NUMPDS];
static struct pdx pdxs[NUMPDS + 8];

extern const uchar m68k_prg[], m68k_prg_end[], dos_prg[], dos_prg_end[], win_prg[], win_prg_end[];
extern unsigned long blob_move;         /* they may be elsewhere than they were linked for (arch/pc/pc.c) */
extern void arch_code(const void *p, unsigned long len);  /* include/tos/arch.h: the instruction cache, after a load */

static struct { OFD *file; char *env; PD *pd; } load;   /* under way: exec_undo */
static struct src { OFD *file; const uchar *p, *end; } src;
static struct { long n; const uchar *p; } list;         /* bytes of the relocation list, read and not used yet */

struct pdx *pdx_of(PD *pd)
{
	for (struct pdx *x = pdxs; x < &pdxs[NUMPDS + 8]; x++)
		if (x->pd == pd)
			return x;
	return 0;
}

void pdx_free(PD *pd)                   /* pd may be any address */
{
	struct pdx *x = pd ? pdx_of(pd) : 0;
	if (!x)
		return;
	for (int i = 0; i < OPNFILES; i++)
		if (x->uft[i] && !ofdisatty(x->uft[i])) {
			OFD *o = x->uft[i];
			x->uft[i] = 0;
			f_let_go(o);
		}
	x->pd = 0;
}

void exec_undo(void)
{
	OFD *o = load.file;
	char *env = load.env;
	PD *pd = load.pd;
	load.file = 0;
	load.env = 0;
	load.pd = 0;
	if (o)
		f_drop(o);
	if (env)
		xmfree(env);
	if (pd)
		xmfree(pd);
}

static long undo(long err) { exec_undo(); return err; }

static ulong be32(const uchar *p) { return (ulong)p[0] << 24 | (ulong)p[1] << 16 | (ulong)p[2] << 8 | p[3]; }

static long get(void *to, ulong n)      /* the program's next bytes */
{
	if (src.file)
		return f_readwrite(src.file, 0, n, to);
	if (n > (ulong)(src.end - src.p))
		n = (ulong)(src.end - src.p);
	memcpy(to, src.p, n);
	src.p += n;
	return (long)n;
}

static ulong len(const char *s) { ulong n = 0; while (s[n]) n++; return n; }

static ulong envlen(const char *e)      /* with its end: an empty string */
{
	ulong n = 0;
	while (e[n])
		n += len(e + n) + 1;
	return n + 1 + (n == 0);
}

/* The basepage: its memory, the parent's directories and standard handles. */
/* A program gets all the memory there is, and gives back what it doesn't want: so it always was. The Windows runner says
 * beforehand: the program that started it goes on meanwhile, and wants memory too. */
static ulong modest;                    /* so much behind the program, 0: all */

static long makepd(ulong need, const char *tail, const char *env, ulong flags, const char *path)
{
	if (!env)
		env = run->p_env;
	ulong n = envlen(env), k = path ? len(path) + 1 : 0;
	char *e = (char *)xmalloc((long)(n + k));
	if (!e)
		return ENSMEM;
	load.env = e;
	memcpy(e, env, n);
	if (path)
		memcpy(e + n, path, k);

	long most = xmalloc(-1);
	struct pdx *x = pdx_of(0);
	if (!x || (ulong)most < need + sizeof(PD))
		return undo(ENSMEM);
	if (modest && (ulong)most > need + sizeof(PD) + modest)
		most = (long)((need + sizeof(PD) + modest + 15) & ~15ul);
	PD *pd = (PD *)xmalloc(most);
	if (!pd)
		return undo(ENSMEM);
	load.pd = pd;
	memset(pd, 0, sizeof *pd);
	pd->p_lowtpa = (char *)pd;
	pd->p_hitpa = (char *)pd + most;
	pd->p_xdta = (DTA *)pd->p_cmdlin;
	pd->p_parent = run;
	pd->p_hflags = flags;
	pd->p_env = e;
	if (path)
		pd->p_runfile = e + n;
	if (tail)
		for (int i = 0; i < 127 && (i == 0 || tail[i]); i++)
			pd->p_cmdlin[i] = tail[i];

	const struct pdx *mine = pdx_of(run);
	memset(x, 0, sizeof *x);
	x->pd = pd;
	memcpy(x->cwd, mine->cwd, sizeof x->cwd);
	for (int i = 0; i < NUMSTD; i++) {
		x->uft[i] = mine->uft[i];
		if (x->uft[i] && !ofdisatty(x->uft[i]))
			x->uft[i]->refs++;
	}
	pd->p_uft = x->uft;
	pd->p_uftsize = OPNFILES;
	pd->p_x = x;
	pd->p_curdrv = run->p_curdrv;
	return (long)pd;
}

static int called_com(const char *p)    /* or a batch file, or DOSBox's settings: dos/shell.c */
{
	ulong n = len(p);
	if ((n > 4 && p[n - 4] == '.' && (p[n - 3] | 32) == 'b' && (p[n - 2] | 32) == 'a' && (p[n - 1] | 32) == 't') ||
	    (n > 5 && p[n - 5] == '.' && (p[n - 4] | 32) == 'c' && (p[n - 3] | 32) == 'o' && (p[n - 2] | 32) == 'n' && (p[n - 1] | 32) == 'f'))
		return 1;
	return n > 4 && p[n - 4] == '.' && (p[n - 3] | 32) == 'c' && (p[n - 2] | 32) == 'o' && (p[n - 1] | 32) == 'm';
}

static int nextbyte(void)               /* of the list; -1: the file ends */
{
	static uchar b[512];
	if (!list.n) {
		list.n = get(b, sizeof b);
		list.p = b;
		if (list.n <= 0) {
			list.n = 0;
			return -1;
		}
	}
	list.n--;
	return *list.p++;
}

/* Add the program's address where its list says: the first place as a long, then the distance to each next one;
 * 1 is 254 further without a place there, 0 the end. */
static long relocate(uchar *base, ulong size)
{
	uchar b[4];
	if (get(b, 4) != 4 || !be32(b))
		return 0;                       /* none */
	list.n = 0;
	for (ulong at = be32(b);;) {
		if (at > size || size - at < 4)
			return EPLFMT;
		ulong v;
		memcpy(&v, base + at, 4);
		v += (ulong)base;
		memcpy(base + at, &v, 4);
		int d;
		while ((d = nextbyte()) == 1)
			at += 254;
		if (d <= 0)
			return d ? EPLFMT : 0;
		at += (ulong)d;
	}
}

/* A Windows program behind its DOS one ("cannot be run in DOS mode")? */
static int is_pe(OFD *f)
{
	uchar b[8];
	if (win_prg_end - win_prg < 28 || f_seek(f, 0x3C, 0) != 0x3C || f_readwrite(f, 0, 4, b) != 4)
		return 0;
	long at = (long)(b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24);
	return at > 0 && f_seek(f, at, 0) == at && f_readwrite(f, 0, 6, b) == 6 && b[0] == 'P' && b[1] == 'E' && !b[2] && !b[3] && b[4] == 0x4C && b[5] == 1;
}

static long loadprg(const char *path, const char *tail, const char *env)
{
	uchar h[28];
	const char *runfile = 0;
	long r = f_open(path, 0, &load.file);
	if (r < 0)
		return r;
	src = (struct src){ load.file, 0, 0 };
	long n = get(h, sizeof h);
	int dos = (n >= 2 && h[0] == 'M' && h[1] == 'Z') || (n > 0 && called_com(path));
	if (dos || (n == 28 && h[0] == 0x60 && h[1] == 0x1A)) {
		int win = dos && is_pe(load.file);
		src = win ? (struct src){ 0, win_prg, win_prg_end } : dos ? (struct src){ 0, dos_prg, dos_prg_end } : (struct src){ 0, m68k_prg, m68k_prg_end };
		src.p += blob_move, src.end += blob_move;
		runfile = path;
		n = get(h, sizeof h);
	}
	if (n != 28 || h[0] != MAGIC >> 8 || h[1] != (MAGIC & 255))
		return undo(EPLFMT);
	ulong tlen = be32(h + 2), dlen = be32(h + 6), blen = be32(h + 10), slen = be32(h + 14);
	if ((tlen | dlen | blen | slen) >> 28)
		return undo(EPLFMT);
	modest = src.p && src.end == win_prg_end + blob_move ? 512 * 1024ul : 0;
	r = makepd(tlen + dlen + blen, tail, env, be32(h + 22), runfile);
	modest = 0;
	if (r < 0)
		return undo(r);
	PD *pd = (PD *)r;
	uchar *base = (uchar *)(pd + 1);
	pd->p_tbase = (ulong)base;
	pd->p_tlen = tlen;
	pd->p_dbase = pd->p_tbase + tlen;
	pd->p_dlen = dlen;
	pd->p_bbase = pd->p_dbase + dlen;
	pd->p_blen = blen;
	if (get(base, tlen + dlen) != (long)(tlen + dlen))
		return undo(EPLFMT);
	if (src.file) {
		if (f_seek(src.file, (long)(28 + tlen + dlen + slen), 0) < 0)
			slen = 0;               /* it ends there */
	} else
		src.p += slen;
	if (!h[26] && !h[27] && relocate(base, tlen + dlen) < 0)
		return undo(EPLFMT);
	memset(base + tlen + dlen, 0, blen);
	arch_code(base, tlen + dlen);
	if (load.file)
		f_drop(load.file);
	load.file = 0;
	load.env = 0;
	load.pd = 0;
	return (long)pd;
}

long xexec(int mode, char *path, char *tail, char *env)
{
	long r;
	switch (mode) {
	case 3:
		return loadprg(path, tail, env);
	case 5:
	case 7:
		r = makepd(0, tail, env, mode == 7 ? (ulong)path : 0, 0);
		load.env = 0;
		load.pd = 0;
		return r;
	}
	return EINVFN;
}

void ixterm(PD *pd)
{
	pdx_free(pd);
	for (int i = 0; i < NUMPDS; i++)
		if (pdtab[i] == pd)
			pdtab[i] = 0;
	mem_release(pd);
}
