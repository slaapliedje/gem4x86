/* The file system: FAT12, FAT16 and FAT32, names of 8 and 3 characters.
 *
 * - A volume is logged in when it is first used, and again when its disk has changed (fs_retry). `gen' counts that:
 *   files and current directories of the disk before are no longer valid.
 * - Sectors of the FAT and of directories, and parts of files, go through a cache of 4 KB blocks. Long pieces of files
 *   go straight between the disk and the program, whole runs of clusters at once. What was changed in the cache is
 *   written at the end of every call that changes a directory, when a file is closed, and a second after a program
 *   began to write at the latest (fs_late), with the lengths of the files that are open: should the power go.
 * - A directory is known by its first cluster, 0 for the root. Its path is found by going up.
 * - A file that is open can't be deleted, renamed, or created again.
 * - An error of the disk leaves the call from wherever it is (fail). */
#include "fs.h"

typedef _Bool bool;
long disk_login(short dev, ulong *sectors);     /* kernel/disk.c */
long disk_io(short dev, bool write, ulong sector, ulong n, void *buf);

#define SEC   512u
#define EOC   0x0FFFFFFFul              /* the end of a chain, in our hands */
#define ROFS(a) ((a) & 0x01)
enum { A_RO = 1, A_HIDDEN = 2, A_SYSTEM = 4, A_LABEL = 8, A_DIR = 16, A_ARCHIVE = 32, A_LFN = 15 };

struct vol {
	int drv;
	uint gen;                       /* 0: never logged in */
	bool in;
	bool told;                      /* FSInfo's count of free clusters is marked as unknown */
	int bits;                       /* 12, 16, 32 */
	ulong size;                     /* in sectors */
	ulong fat, spf;                 /* the first FAT in use, its length */
	int copies;                     /* FATs to write */
	ulong root, nroot;              /* FAT12 and 16: the root directory's sector, its entries */
	ulong rootcl;                   /* FAT32: its cluster */
	ulong data, ncl;                /* cluster 2's sector; how many clusters */
	uint spc;                       /* sectors a cluster */
	ulong info;                     /* FAT32: FSInfo's sector */
	ulong next, nfree;              /* where to look for a free cluster; how many, ~0: not counted */
};
static VOL vols[NDRV];

struct ent {                            /* a directory entry on the disk */
	uchar name[11], attr, res[8];
	uint clhi, time, date, cllo;
	ulong size;
} __attribute__((packed));

/* ---- the cache --------------------------------------------------------------------------- */

#define NBUF 64
#define BSEC 8
static struct buf { VOL *v; ulong lba, used; uchar n, dirty; } bufs[NBUF];
static uchar data[NBUF][BSEC * SEC] __attribute__((aligned(4096)));
static ulong clock;
static struct buf *lately;
extern volatile ulong proc_ticks;       /* gemdos/proc.c, 200 Hz */
static ulong since;                     /* something waits to be written since then; 0: nothing */

static void io(VOL *v, bool write, ulong lba, ulong n, void *b)
{
	long r = disk_io((short)v->drv, write, lba, n, b);
	if (r < 0)
		fail(r);
}

static struct { VOL *v; ulong start, no, cl; uint gen; } lastdir;       /* where dir_at was */

/* What could not be written has not happened: nothing of it may stay in the cache. */
static void unwritten(VOL *v)
{
	for (struct buf *b = bufs; b < &bufs[NBUF]; b++)
		if (b->v == v && b->dirty) {
			b->dirty = 0;
			b->v = 0;
		}
	lately = 0;
	lastdir.v = 0;
	v->nfree = ~0ul;
	v->next = 2;
}

static void out(VOL *v, ulong lba, ulong n, void *b)
{
	long r = disk_io((short)v->drv, 1, lba, n, b);
	if (r < 0) {
		unwritten(v);
		fail(r);
	}
}

static void put(struct buf *b)          /* its changed sectors to the disk */
{
	VOL *v = b->v;
	uint d = b->dirty;
	for (uint i = 0; i < b->n; i++) {
		if (!(d >> i & 1))
			continue;
		uint k = i + 1;
		ulong at = b->lba + i;
		bool fat = at >= v->fat && at < v->fat + v->spf;
		while (k < b->n && (d >> k & 1) && (at + (k - i) >= v->fat && at + (k - i) < v->fat + v->spf) == fat)
			k++;
		uchar *p = data[b - bufs] + i * SEC;
		out(v, at, k - i, p);
		for (int c = 1; fat && c < v->copies; c++)
			out(v, at + (ulong)c * v->spf, k - i, p);
		i = k - 1;
	}
	b->dirty = 0;
}

void fs_sync(void)
{
	since = 0;
	for (struct buf *b = bufs; b < &bufs[NBUF]; b++)
		if (b->v && b->dirty)
			put(b);
}

static uchar *sector(VOL *v, ulong lba, bool change)
{
	ulong first = lba & ~(BSEC - 1ul);
	struct buf *b = lately, *old = bufs;
	if (!b || b->v != v || b->lba != first) {
		for (b = bufs; b < &bufs[NBUF]; b++) {
			if (b->v == v && b->lba == first)
				break;
			if (!b->v ? old->v || b->used < old->used : old->v && b->used < old->used)
				old = b;
		}
		if (b == &bufs[NBUF]) {
			b = old;
			if (b->v && b->dirty)
				put(b);
			b->v = 0;
			lately = 0;
			if (lba >= v->size)
				fail(EINTRN);
			ulong n = v->size - first < BSEC ? v->size - first : BSEC;
			io(v, 0, first, n, data[b - bufs]);
			b->n = (uchar)n;
			b->dirty = 0;
			b->lba = first;
			b->v = v;
		}
	}
	b->used = ++clock;
	lately = b;
	if (change) {
		b->dirty |= (uchar)(1u << (lba - first));
		if (!since)
			since = proc_ticks | 1;
	}
	return data[b - bufs] + (lba - first) * SEC;
}

/* n whole sectors between the disk and the program; the cache agrees with both. */
static void direct(VOL *v, bool write, ulong lba, ulong n, uchar *p)
{
	if (write)
		out(v, lba, n, p);
	for (struct buf *b = bufs; b < &bufs[NBUF]; b++)
		if (b->v == v && b->lba < lba + n && lba < b->lba + b->n) {
			if (!write && b->dirty)
				put(b);
			for (ulong s = b->lba; write && s < b->lba + b->n; s++)
				if (s >= lba && s < lba + n) {
					memcpy(data[b - bufs] + (s - b->lba) * SEC, p + (s - lba) * SEC, SEC);
					b->dirty &= (uchar)~(1u << (s - b->lba));
				}
		}
	if (!write)
		io(v, 0, lba, n, p);
}

/* ---- volumes ------------------------------------------------------------------------------ */

static int faildrv;

void fail(long err)
{
	gd_longjmp(errbuf, err);
}

static void forget(VOL *v)
{
	for (struct buf *b = bufs; b < &bufs[NBUF]; b++)
		if (b->v == v)
			b->v = 0;
	lately = 0;
	v->in = 0;
}

void fs_retry(long err)
{
	(void)err;
	if (faildrv >= 0 && faildrv < NDRV)
		forget(&vols[faildrv]);
}

static uint le16(const uchar *p) { return (uint)(p[0] | p[1] << 8); }
static ulong le32(const uchar *p) { return (ulong)le16(p) | (ulong)le16(p + 2) << 16; }

static VOL *volume(int drv)
{
	if (drv < 0 || drv >= NDRV)
		fail(EDRIVE);
	VOL *v = &vols[drv];
	faildrv = drv;
	if (v->in) {
		if (!bios(9L, (long)drv))       /* Mediach */
			return v;
		forget(v);
	}
	uint gen = (uint)(v->gen + 1);
	memset(v, 0, sizeof *v);
	v->gen = gen ? gen : 1;
	v->drv = drv;
	long r = disk_login((short)drv, &v->size);
	if (r < 0)
		fail(r);
	uchar b[SEC] __attribute__((aligned(16)));
	io(v, 0, 0, 1, b);
	uint reserved = le16(b + 14), nroot = le16(b + 17);
	ulong total = le16(b + 19) ? le16(b + 19) : le32(b + 32);
	int nfat = b[16];
	v->spc = b[13];
	v->spf = le16(b + 22) ? le16(b + 22) : le32(b + 36);
	if (le16(b + 11) != SEC || !v->spc || (v->spc & (v->spc - 1)) || !reserved || !nfat || !v->spf)
		fail(EDRIVE);
	if (total && total < v->size)
		v->size = total;
	v->fat = reserved;
	v->copies = nfat;
	v->root = reserved + (ulong)nfat * v->spf;
	v->nroot = nroot;
	v->data = v->root + (nroot * 32ul + SEC - 1) / SEC;
	if (v->data >= v->size)
		fail(EDRIVE);
	v->ncl = (v->size - v->data) / v->spc;
	v->bits = !le16(b + 22) ? 32 : v->ncl < 4085 ? 12 : 16;
	ulong most = (v->bits == 12 ? v->spf * SEC * 2 / 3 : v->bits == 16 ? v->spf * (SEC / 2) : v->spf * (SEC / 4)) - 2;
	if (v->ncl > most)                      /* the FAT is shorter than the disk */
		v->ncl = most;
	if (v->bits == 32) {
		v->rootcl = le32(b + 44);
		v->info = le16(b + 48);
		if (b[40] & 0x80) {             /* only one FAT is in use */
			v->fat += (b[40] & 15u) * v->spf;
			v->copies = 1;
		}
		if (v->rootcl < 2 || v->rootcl >= v->ncl + 2)
			fail(EDRIVE);
	}
	v->next = 2;
	v->nfree = ~0ul;
	v->in = 1;
	return v;
}

/* ---- the FAT -------------------------------------------------------------------------------- */

static bool chained(const VOL *v, ulong c) { return c >= 2 && c < v->ncl + 2; }

static ulong fat_get(VOL *v, ulong c)
{
	ulong x;
	if (!chained(v, c))
		return EOC;
	if (v->bits == 32)
		x = le32(sector(v, v->fat + c / 128, 0) + c % 128 * 4) & 0x0FFFFFFF;
	else if (v->bits == 16)
		x = le16(sector(v, v->fat + c / 256, 0) + c % 256 * 2);
	else {
		ulong at = c + c / 2;
		x = sector(v, v->fat + at / SEC, 0)[at % SEC];
		at++;
		x |= (ulong)sector(v, v->fat + at / SEC, 0)[at % SEC] << 8;
		x = c & 1 ? x >> 4 : x & 0xFFF;
	}
	return x && !chained(v, x) ? EOC : x;
}

static void fat_set(VOL *v, ulong c, ulong x)
{
	if (!chained(v, c))
		return;
	if (v->bits == 32) {
		uchar *p = sector(v, v->fat + c / 128, 1) + c % 128 * 4;
		x = (x & 0x0FFFFFFF) | (le32(p) & 0xF0000000);
		memcpy(p, &x, 4);
	} else if (v->bits == 16) {
		uchar *p = sector(v, v->fat + c / 256, 1) + c % 256 * 2;
		p[0] = (uchar)x;
		p[1] = (uchar)(x >> 8);
	} else {
		ulong at = c + c / 2;
		uchar *p = &sector(v, v->fat + at / SEC, 1)[at % SEC];
		*p = (uchar)(c & 1 ? (*p & 0x0F) | (x & 15) << 4 : x);
		at++;
		p = &sector(v, v->fat + at / SEC, 1)[at % SEC];
		*p = (uchar)(c & 1 ? x >> 4 : (*p & 0xF0) | (x >> 8 & 15));
	}
}

static ulong entry32(VOL *v, ulong c)   /* free? without the special values */
{
	return v->bits == 32 ? le32(sector(v, v->fat + c / 128, 0) + c % 128 * 4) & 0x0FFFFFFF :
	       v->bits == 16 ? le16(sector(v, v->fat + c / 256, 0) + c % 256 * 2) : fat_get(v, c);
}

/* A free cluster, the end of a chain now, after prev if that is one; 0: the disk is full. */
static ulong fat_new(VOL *v, ulong prev)
{
	ulong c = prev ? prev + 1 : v->next;
	if (!v->nfree)
		return 0;
	for (ulong i = 0; i < v->ncl; i++, c++) {
		if (!chained(v, c))
			c = 2;
		if (entry32(v, c))
			continue;
		if (v->info && !v->told) {      /* we don't keep its count of free clusters */
			uchar *p = sector(v, v->info, 0);
			v->told = 1;
			if (le32(p) == 0x41615252 && le32(p + 484) == 0x61417272)
				memset(sector(v, v->info, 1) + 488, 0xFF, 8);
		}
		fat_set(v, c, EOC);
		if (prev)
			fat_set(v, prev, c);
		v->next = c + 1;
		if (v->nfree != ~0ul)
			v->nfree--;
		return c;
	}
	v->nfree = 0;
	return 0;
}

static void fat_free(VOL *v, ulong c)   /* a whole chain */
{
	lastdir.v = 0;
	while (chained(v, c)) {
		ulong n = fat_get(v, c);
		if (!n)
			break;
		fat_set(v, c, 0);
		if (v->nfree != ~0ul)
			v->nfree++;
		if (c < v->next)
			v->next = c;
		c = n;
	}
}

static ulong cl_sec(const VOL *v, ulong c) { return v->data + (c - 2) * v->spc; }

/* ---- directories ------------------------------------------------------------------------------ */

/* Entry no. i of the directory at start: its sector, and where in it. 0: the directory ends before. */
static bool dir_at(VOL *v, ulong start, ulong i, ulong *sec, uint *off)
{
	*off = (uint)(i % 16 * 32);
	if (!start && v->bits != 32) {
		*sec = v->root + i / 16;
		return i < v->nroot;
	}
	if (!start)
		start = v->rootcl;
	ulong no = i / 16 / v->spc, k = 0, c = start;
	if (lastdir.v == v && lastdir.gen == v->gen && lastdir.start == start && lastdir.no <= no) {
		k = lastdir.no;
		c = lastdir.cl;
	}
	for (; k < no && c != EOC; k++)
		c = fat_get(v, c);
	if (!chained(v, c))
		return 0;
	lastdir.v = v;
	lastdir.gen = v->gen;
	lastdir.start = start;
	lastdir.no = no;
	lastdir.cl = c;
	*sec = cl_sec(v, c) + i / 16 % v->spc;
	return 1;
}

struct slot { ulong no, sec; uint off; };

static struct ent *at(VOL *v, const struct slot *s, bool change) { return (struct ent *)(sector(v, s->sec, change) + s->off); }

static ulong ent_start(const VOL *v, const struct ent *e) { return e->cllo | (v->bits == 32 ? (ulong)(e->clhi & 0x0FFF) << 16 : 0); }
static void ent_setstart(const VOL *v, struct ent *e, ulong c) { e->cllo = (uint)c; if (v->bits == 32) e->clhi = (uint)(c >> 16); }

static bool like(const uchar *pat, const uchar *name)
{
	for (int i = 0; i < 11; i++)
		if (pat[i] != '?' && pat[i] != name[i])
			return 0;
	return 1;
}

/* The next entry from *s on whose name is like pat, and which is asked for: want 0 any but a label. */
static struct ent *dir_find(VOL *v, ulong start, const uchar *pat, struct slot *s)
{
	for (;; s->no++) {
		if (!dir_at(v, start, s->no, &s->sec, &s->off))
			return 0;
		struct ent *e = at(v, s, 0);
		if (!e->name[0])
			return 0;
		if (e->name[0] == 0xE5 || (e->attr & 0x3F) == A_LFN)
			continue;
		if (like(pat, e->name))
			return e;
	}
}

static struct ent *lookup(VOL *v, ulong start, const uchar *name, struct slot *s)       /* a file or directory */
{
	s->no = 0;
	for (;; s->no++) {
		struct ent *e = dir_find(v, start, name, s);
		if (!e || !(e->attr & A_LABEL))
			return e;
	}
}

/* A place for a new entry. 0: there is none (the root of a FAT12 or 16 is full, or the disk). */
static bool dir_room(VOL *v, ulong start, struct slot *s)
{
	for (s->no = 0; dir_at(v, start, s->no, &s->sec, &s->off); s->no++) {
		uchar c = at(v, s, 0)->name[0];
		if (!c || c == 0xE5)
			return 1;
	}
	if ((!start && v->bits != 32) || s->no >= 65536)
		return 0;
	ulong c = start ? start : v->rootcl, n;
	while ((n = fat_get(v, c)) != EOC && n)
		c = n;
	if (!(c = fat_new(v, c)))
		return 0;
	for (uint i = 0; i < v->spc; i++)
		memset(sector(v, cl_sec(v, c) + i, 1), 0, SEC);
	return dir_at(v, start, s->no, &s->sec, &s->off);
}

/* The entry goes, with the pieces of a long name before it. */
static void dir_gone(VOL *v, ulong start, const struct slot *s)
{
	struct slot t = *s;
	at(v, s, 1)->name[0] = 0xE5;
	while (t.no-- && dir_at(v, start, t.no, &t.sec, &t.off)) {
		struct ent *e = at(v, &t, 0);
		if (e->name[0] == 0xE5 || (e->attr & 0x3F) != A_LFN)
			break;
		at(v, &t, 1)->name[0] = 0xE5;
	}
}

static ulong parent_of(VOL *v, ulong start)     /* a directory's ".." */
{
	struct slot s;
	const struct ent *e = lookup(v, start, (const uchar *)"..         ", &s);
	return e ? ent_start(v, e) == v->rootcl ? 0 : ent_start(v, e) : 0;
}

/* ---- paths ---------------------------------------------------------------------------------------- */

static bool slash(char c) { return c == '\\' || c == '/'; }

/* One part of a path as it is in a directory; '*' is '?' to the end. How much of p it was. */
static int pack(const char *p, uchar *n)
{
	int i = 0, k = 0, end = 8;
	memset(n, ' ', 11);
	if (p[0] == '.' && (!p[1] || slash(p[1]) || (p[1] == '.' && (!p[2] || slash(p[2]))))) {
		n[0] = '.';
		if (p[1] == '.')
			n[1] = '.';
		return p[1] == '.' ? 2 : 1;
	}
	for (; p[i] && !slash(p[i]); i++) {
		uchar c = (uchar)p[i];
		if (c == '.') {
			if (end == 8) {
				k = 8;
				end = 11;
			} else
				k = 11;         /* A.B.C is A.B */
		} else if (c == '*') {
			while (k < end)
				n[k++] = '?';
		} else if (k < end)
			n[k++] = c >= 'a' && c <= 'z' ? (uchar)(c - 32) : c;
	}
	if (n[0] == 0xE5)
		n[0] = 5;
	return i;
}

static int unpack(const uchar *n, char *to)
{
	int i, k = 0;
	for (i = 0; i < 8 && n[i] != ' '; i++)
		to[k++] = (char)(!i && n[0] == 5 ? 0xE5 : n[i]);
	if (n[8] != ' ')
		to[k++] = '.';
	for (i = 8; i < 11 && n[i] != ' '; i++)
		to[k++] = (char)n[i];
	to[k] = 0;
	return k;
}

static ulong curdir(VOL *v)
{
	const struct cwd *c = &pdx_of(run)->cwd[v->drv];
	return c->gen == v->gen ? c->cluster : 0;
}

struct path { VOL *v; ulong dir; uchar name[11]; bool any; };   /* any: there is a last part */

/* To the directory the last part of the path is in. */
static long walk(const char *s, struct path *p)
{
	int drv = run->p_curdrv;
	if (s[0] && s[1] == ':') {
		drv = (s[0] | 32) - 'a';
		s += 2;
	}
	p->v = volume(drv);
	p->dir = curdir(p->v);
	p->any = 0;
	if (slash(*s))
		p->dir = 0;
	for (;;) {
		while (slash(*s))
			s++;
		if (!*s)
			return 0;
		s += pack(s, p->name);
		if (!*s) {
			p->any = 1;
			return 0;
		}
		if (p->name[0] == '.' && (p->name[1] == ' ' || !p->dir))
			continue;               /* here; and above the root is the root */
		struct slot t;
		const struct ent *e = lookup(p->v, p->dir, p->name, &t);
		if (!e || !(e->attr & A_DIR))
			return EPTHNF;
		p->dir = ent_start(p->v, e);
		if (p->dir == p->v->rootcl)
			p->dir = 0;
	}
}

static bool wild(const uchar *n)
{
	for (int i = 0; i < 11; i++)
		if (n[i] == '?')
			return 1;
	return 0;
}

static bool legal(const struct path *p) /* for something new */
{
	if (!p->any || p->name[0] == '.' || p->name[0] == ' ')
		return 0;
	for (int i = 0; i < 11; i++) {
		uchar c = p->name[i];
		if (c < ' ' && !(c == 5 && !i))
			return 0;
		for (const char *q = "?\"/\\:<>|"; *q; q++)
			if (c == (uchar)*q)
				return 0;
	}
	return 1;
}

/* ---- open files --------------------------------------------------------------------------------------- */

static DFD dfds[128];
static OFD ofds[256];

static DFD *is_open(const VOL *v, const struct slot *s)
{
	for (DFD *d = dfds; d < &dfds[128]; d++)
		if (d->refs && d->vol == v && d->gen == v->gen && d->sec == s->sec && d->off == s->off)
			return d;
	return 0;
}

static long opened(VOL *v, const struct slot *s, int mode, OFD **to)
{
	DFD *d = is_open(v, s);
	OFD *o;
	for (o = ofds; o < &ofds[256] && o->refs; o++)
		;
	if (o == &ofds[256])
		return ENHNDL;
	if (!d) {
		for (d = dfds; d < &dfds[128] && d->refs; d++)
			;
		if (d == &dfds[128])
			return ENHNDL;
		const struct ent *e = at(v, s, 0);
		*d = (DFD){ 0, v, v->gen, ent_start(v, e), e->size, s->sec, s->off, e->time, e->date, e->attr, 0 };
	}
	d->refs++;
	*o = (OFD){ d, 0, 1, mode, 0, 0 };
	*to = o;
	return 0;
}

static void check(const DFD *d)         /* is it the disk the file is on? */
{
	if (volume(d->vol->drv)->gen != d->gen)
		fail(EIHNDL);
}

static void write_entry(DFD *d)
{
	struct ent *e = (struct ent *)(sector(d->vol, d->sec, 1) + d->off);
	d->dirty = 0;
	ent_setstart(d->vol, e, d->start);
	e->size = d->dfd_fileln;
	e->time = d->time;
	e->date = d->date;
	e->attr = d->attr;
}

bool fs_due(void) { return since && proc_ticks - since > 200; }

void fs_late(void)                      /* from outside of any call (dos.c) */
{
	since = 0;
	for (DFD *d = dfds; d < &dfds[128]; d++)
		if (d->refs && d->dirty && d->vol->in && d->vol->gen == d->gen)
			write_entry(d);
	fs_sync();
}

long f_drop(OFD *o)
{
	if (--o->refs > 0)
		return 0;
	DFD *d = o->o_dfd;
	bool dirty = d->dirty;
	d->refs--;
	if (dirty && d->vol->gen == d->gen && d->vol->in) {
		check(d);
		write_entry(d);
		fs_sync();
	}
	return 0;
}

long f_open(const char *path, int mode, OFD **o)
{
	struct path p;
	struct slot s;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	if ((mode & 7) > 2)
		return EACCDN;
	if (!p.any || wild(p.name))
		return EFILNF;
	const struct ent *e = lookup(p.v, p.dir, p.name, &s);
	if (!e || (e->attr & A_DIR))
		return EFILNF;
	if ((mode & 7) && (e->attr & A_RO))
		return EACCDN;
	return opened(p.v, &s, mode & 7, o);
}

static void fresh(struct ent *e, const uchar *name, int attr)
{
	memset(e, 0, sizeof *e);
	memcpy(e->name, name, 11);
	e->attr = (uchar)attr;
	e->time = realtime;
	e->date = realdate;
}

long f_create(const char *path, int attr, OFD **o)
{
	struct path p;
	struct slot s;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	if (!legal(&p) || (attr & A_DIR))
		return EACCDN;
	struct ent *e;
	if (attr & A_LABEL) {                   /* a disk has one, in its root */
		attr = A_LABEL;
		p.dir = 0;
		s.no = 0;
		while ((e = dir_find(p.v, 0, (const uchar *)"???????????", &s)) && !(e->attr & A_LABEL))
			s.no++;
	} else if ((e = lookup(p.v, p.dir, p.name, &s))) {
		if ((e->attr & (A_DIR | A_RO)) || is_open(p.v, &s))
			return EACCDN;
		attr |= A_ARCHIVE;
	} else
		attr |= A_ARCHIVE;
	if (e) {
		ulong c = ent_start(p.v, e);
		fresh(at(p.v, &s, 1), p.name, attr & 0x2F);
		fat_free(p.v, c);
	} else {
		if (!dir_room(p.v, p.dir, &s))
			return EACCDN;
		fresh(at(p.v, &s, 1), p.name, attr & 0x2F);
	}
	fs_sync();                              /* first: it may be write protected */
	return opened(p.v, &s, 2, o);
}

/* The cluster number i of the file, or 0. With `more' the file grows to have it. */
static ulong cluster(OFD *o, ulong i, bool more)
{
	DFD *d = o->o_dfd;
	VOL *v = d->vol;
	if (!d->start) {
		if (!more || !(d->start = fat_new(v, 0)))
			return 0;
		d->dirty = 1;
		o->cl = 0;
	}
	if (!o->cl || o->ci > i) {
		o->ci = 0;
		o->cl = d->start;
	}
	while (o->ci < i) {
		ulong n = fat_get(v, o->cl);
		if (n == EOC || !n) {
			if (!more || !(n = fat_new(v, o->cl)))
				return 0;
		}
		o->cl = n;
		o->ci++;
	}
	return o->cl;
}

long f_readwrite(OFD *o, int write, ulong n, void *buf)
{
	DFD *d = o->o_dfd;
	uchar *p = buf;
	ulong done = 0;
	if (write && (d->attr & A_RO) && !o->mode)
		return EACCDN;                  /* otherwise any handle reads and writes, as always on the Atari */
	check(d);
	VOL *v = d->vol;
	if (o->o_bytnum > d->dfd_fileln)        /* another handle has made it shorter */
		o->o_bytnum = d->dfd_fileln;
	if (!write && n > d->dfd_fileln - o->o_bytnum)
		n = d->dfd_fileln - o->o_bytnum;
	if (write && n > 0x7FFFFFFFul - o->o_bytnum)
		n = 0x7FFFFFFFul - o->o_bytnum;
	while (done < n) {
		ulong clsize = v->spc * SEC, in = o->o_bytnum % clsize, left = n - done;
		ulong c = cluster(o, o->o_bytnum / clsize, write);
		if (!c)
			break;                  /* full, or the chain is shorter than the file */
		ulong sec = cl_sec(v, c) + in / SEC, k;
		if (in % SEC || left < BSEC * SEC) {
			k = SEC - in % SEC;
			if (k > left)
				k = left;
			uchar *b = sector(v, sec, write) + in % SEC;
			memcpy(write ? b : p, write ? p : b, k);
		} else {                        /* as many clusters as follow each other */
			ulong run_ = clsize - in, i = o->o_bytnum / clsize;
			while (run_ < left) {
				ulong x = cluster(o, ++i, write);
				if (x != c + 1)
					break;
				c = x;
				run_ += clsize;
			}
			k = (run_ < left ? run_ : left) & ~(SEC - 1ul);
			direct(v, write, sec, k / SEC, p);
		}
		p += k;
		done += k;
		o->o_bytnum += k;
		if (write && o->o_bytnum > d->dfd_fileln)
			d->dfd_fileln = o->o_bytnum;
	}
	if (write && done) {
		d->time = realtime;
		d->date = realdate;
		d->attr |= A_ARCHIVE;
		d->dirty = 1;
		if (!since)
			since = proc_ticks | 1;
	}
	return (long)done;
}

long f_seek(OFD *o, long where, int how)
{
	long len = (long)o->o_dfd->dfd_fileln, to = how == 0 ? where : how == 1 ? (long)o->o_bytnum + where : len + where;
	if (how < 0 || how > 2)
		return EINVFN;
	if (to < 0 || to > len)
		return ERANGE;
	o->o_bytnum = (ulong)to;
	return to;
}

long f_datime(OFD *o, uint *t, int set)
{
	DFD *d = o->o_dfd;
	if (!set) {
		t[0] = d->time;
		t[1] = d->date;
		return 0;
	}
	check(d);
	d->time = t[0];
	d->date = t[1];
	write_entry(d);
	fs_sync();
	return 0;
}

long f_delete(const char *path)
{
	struct path p;
	struct slot s;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	const struct ent *e = p.any && !wild(p.name) ? lookup(p.v, p.dir, p.name, &s) : 0;
	if (!e || (e->attr & A_DIR))
		return EFILNF;
	if ((e->attr & A_RO) || is_open(p.v, &s))
		return EACCDN;
	ulong c = ent_start(p.v, e);
	dir_gone(p.v, p.dir, &s);
	fat_free(p.v, c);
	fs_sync();
	return 0;
}

long f_attrib(const char *path, int set, int attr)
{
	struct path p;
	struct slot s;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	struct ent *e = p.any && !wild(p.name) ? lookup(p.v, p.dir, p.name, &s) : 0;
	if (!e)
		return EFILNF;
	if (!set)
		return e->attr;
	if ((e->attr & A_DIR) ? (attr & ~(A_DIR | A_HIDDEN | A_SYSTEM | A_RO | A_ARCHIVE)) : (attr & (A_DIR | A_LABEL)))
		return EACCDN;
	attr = (attr & 0x27) | (e->attr & A_DIR);
	DFD *d = is_open(p.v, &s);
	if (d)
		d->attr = (uchar)attr;
	at(p.v, &s, 1)->attr = (uchar)attr;
	fs_sync();
	return attr;
}

long f_rename(const char *from, const char *to)
{
	struct path a, b;
	struct slot s, t;
	long r = walk(from, &a);
	if (r < 0)
		return r;
	const struct ent *e = a.any && !wild(a.name) ? lookup(a.v, a.dir, a.name, &s) : 0;
	if (!e || a.name[0] == '.')
		return EFILNF;
	struct ent was = *e;
	if ((was.attr & A_RO) || is_open(a.v, &s))
		return EACCDN;
	r = walk(to, &b);
	if (r < 0)
		return r;
	if (!legal(&b))
		return EACCDN;
	if (a.v != b.v)
		return lookup(b.v, b.dir, b.name, &t) ? EACCDN : ENSAME;
	bool same = a.dir == b.dir && !memcmp(a.name, b.name, 11);
	if (!same && lookup(b.v, b.dir, b.name, &t))
		return EACCDN;
	if (a.dir == b.dir) {
		dir_gone(a.v, a.dir, &s);       /* a long name would be the old one's */
		memcpy(at(a.v, &s, 1)->name, b.name, 11);
	} else {
		ulong c = ent_start(a.v, &was);
		if (was.attr & A_DIR)           /* not into itself */
			for (ulong up = b.dir; up; up = parent_of(b.v, up))
				if (up == c)
					return EACCDN;
		if (!dir_room(b.v, b.dir, &t))
			return EACCDN;
		memcpy(was.name, b.name, 11);
		*at(b.v, &t, 1) = was;
		dir_gone(a.v, a.dir, &s);
		if (was.attr & A_DIR) {
			struct slot u;
			if (lookup(b.v, c, (const uchar *)"..         ", &u))
				ent_setstart(b.v, at(b.v, &u, 1), b.dir);
		}
	}
	fs_sync();
	return 0;
}

/* ---- searching --------------------------------------------------------------------------------------------- */

struct find {                           /* in the DTA's 21 bytes */
	uchar pat[11], attr, drv;
	ulong dir, no;
} __attribute__((packed));
_Static_assert(sizeof(struct find) == 21, "the DTA's own part");

static long search(struct find *f, VOL *v)
{
	struct slot s = { f->no, 0, 0 };
	DTA *dta = run->p_xdta;
	for (;; s.no++) {
		const struct ent *e = dir_find(v, f->dir, f->pat, &s);
		if (!e)
			return ENMFIL;
		uint a = e->attr;
		/* labels and directories only if asked for; a file if it has one of the attributes asked for, or is
		 * read-only or changed, or has none at all (so a hidden one that is read-only too is found) */
		if (f->attr == A_LABEL || (a & (A_DIR | A_LABEL)) ? !(a & f->attr & (A_DIR | A_LABEL)) :
		    (a & 0x27) && !(a & (f->attr | A_RO | A_ARCHIVE)))
			continue;
		dta->fattrib = (uchar)a;
		dta->ftime = e->time;
		dta->fdate = e->date;
		dta->flength = a & A_DIR ? 0 : e->size;
		const DFD *d = is_open(v, &s);  /* as it is, not as it was written last */
		if (d) {
			dta->ftime = d->time;
			dta->fdate = d->date;
			dta->flength = d->dfd_fileln;
		}
		(void)unpack(e->name, dta->fname);
		f->no = s.no + 1;
		return 0;
	}
}

long f_first(const char *path, int attr)
{
	struct path p;
	struct find *f = (struct find *)(void *)run->p_xdta->dta_sname;
	f->pat[0] = 0;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	if (!p.any)
		return EFILNF;
	memcpy(f->pat, p.name, 11);
	f->attr = (uchar)attr;
	f->drv = (uchar)p.v->drv;
	f->dir = p.dir;
	f->no = 0;
	r = search(f, p.v);
	return r == ENMFIL ? EFILNF : r;
}

long f_next(void)
{
	struct find *f = (struct find *)(void *)run->p_xdta->dta_sname;
	if (f->pat[0] <= ' ' && f->pat[0] != 5)
		return ENMFIL;                  /* there was no Fsfirst */
	return search(f, volume(f->drv));
}

/* ---- directories, the calls ---------------------------------------------------------------------------------------- */

long d_create(const char *path)
{
	struct path p;
	struct slot s;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	if (!legal(&p) || lookup(p.v, p.dir, p.name, &s))
		return EACCDN;
	ulong c = fat_new(p.v, 0);
	if (!c)
		return EACCDN;
	if (!dir_room(p.v, p.dir, &s)) {
		fat_free(p.v, c);
		fs_sync();
		return EACCDN;
	}
	for (uint i = 0; i < p.v->spc; i++)
		memset(sector(p.v, cl_sec(p.v, c) + i, 1), 0, SEC);
	struct ent *e = (struct ent *)sector(p.v, cl_sec(p.v, c), 1);
	fresh(e, (const uchar *)".          ", A_DIR);
	ent_setstart(p.v, e, c);
	fresh(e + 1, (const uchar *)"..         ", A_DIR);
	ent_setstart(p.v, e + 1, p.dir);
	e = at(p.v, &s, 1);
	fresh(e, p.name, A_DIR);
	ent_setstart(p.v, e, c);
	fs_sync();
	return 0;
}

long d_delete(const char *path)
{
	struct path p;
	struct slot s, t = { 0, 0, 0 };
	long r = walk(path, &p);
	if (r < 0)
		return r;
	if (!p.any || p.name[0] == '.')
		return EACCDN;
	const struct ent *e = lookup(p.v, p.dir, p.name, &s);
	if (!e || !(e->attr & A_DIR))
		return EPTHNF;
	ulong c = ent_start(p.v, e);
	while ((e = dir_find(p.v, c, (const uchar *)"???????????", &t))) {
		if (e->name[0] != '.')
			return EACCDN;          /* not empty */
		t.no++;
	}
	for (int i = 0; i < NUMPDS; i++) {      /* somebody is in it */
		const struct pdx *x = pdtab[i] ? pdx_of(pdtab[i]) : 0;
		if (x && pdtab[i] != run && x->cwd[p.v->drv].gen == p.v->gen && x->cwd[p.v->drv].cluster == c)
			return EACCDN;
	}
	if (curdir(p.v) == c)
		pdx_of(run)->cwd[p.v->drv].cluster = 0;
	dir_gone(p.v, p.dir, &s);
	fat_free(p.v, c);
	fs_sync();
	return 0;
}

long d_setpath(const char *path)
{
	struct path p;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	if (p.any && !(p.name[0] == '.' && p.name[1] == ' ')) {
		struct slot s;
		if (p.dir || p.name[0] != '.') {
			const struct ent *e = lookup(p.v, p.dir, p.name, &s);
			if (!e || !(e->attr & A_DIR))
				return EPTHNF;
			p.dir = ent_start(p.v, e);
			if (p.dir == p.v->rootcl)
				p.dir = 0;
		}
	}
	pdx_of(run)->cwd[p.v->drv] = (struct cwd){ p.dir, p.v->gen };
	return 0;
}

long d_getpath(char *buf, int drive)
{
	VOL *v = volume(drive ? drive - 1 : run->p_curdrv);
	char way[256];                          /* from its end */
	int k = sizeof way - 1;
	way[k] = 0;
	for (ulong c = curdir(v); c;) {
		ulong up = parent_of(v, c);
		struct slot s = { 0, 0, 0 };
		const struct ent *e;
		while ((e = dir_find(v, up, (const uchar *)"???????????", &s)) &&
		       (!(e->attr & A_DIR) || e->name[0] == '.' || ent_start(v, e) != c))
			s.no++;
		char n[13];
		if (!e)
			return EPTHNF;
		int l = unpack(e->name, n);
		if (k < l + 1)
			return ERANGE;
		k -= l;
		memcpy(way + k, n, (ulong)l);
		way[--k] = '\\';
		c = up;
	}
	memcpy(buf, way + k, sizeof way - (ulong)k);
	return 0;
}

long d_free(long *buf, int drive)
{
	VOL *v = volume(drive ? drive - 1 : run->p_curdrv);
	if (v->nfree == ~0ul) {
		ulong n = 0;
		for (ulong c = 2; c < v->ncl + 2; c++)
			n += !entry32(v, c);
		v->nfree = n;
	}
	/* Big disks have big sectors, as the Atari's hard disk drivers make them: old programs count with words. */
	ulong rec = 1;
	if (v->bits != 32)
		while (v->size / rec > 32767 && rec < 16 && rec < v->spc)
			rec *= 2;
	buf[0] = (long)v->nfree;
	buf[1] = (long)v->ncl;
	buf[2] = (long)(rec * SEC);
	buf[3] = (long)(v->spc / rec);
	return 0;
}

void fs_init(void)
{
	memset(vols, 0, sizeof vols);
	memset(bufs, 0, sizeof bufs);
	memset(dfds, 0, sizeof dfds);
	memset(ofds, 0, sizeof ofds);
}
