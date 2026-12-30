/* The file system: FAT12, FAT16 and FAT32.
 *
 * - Names have 8 and 3 characters, and may have a long form beside (VFAT). Any program can use either to say which file it
 *   means. A program that has said Pdomain(1) also gives its new files long names, and is told the long ones; to all others
 *   a longer name is cut to 8 and 3 as ever.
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

static ulong strlen(const char *s) { ulong n = 0; while (s[n]) n++; return n; }
static void strcpy(char *d, const char *s) { while ((*d++ = *s++)) ; }
static bool strchr(const char *s, int c) { while (*s && (uchar)*s != (uchar)c) s++; return *s != 0; }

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
static uchar (*data)[BSEC * SEC];        /* whole pages */
extern void *arch_big(ulong bytes);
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

/* What a CD's sectors hold changes when the CD driver learns of a folder there: they are read again. */
void fs_stale(short drv, ulong lba, ulong n);
void fs_stale(short drv, ulong lba, ulong n)
{
	for (struct buf *b = bufs; b < &bufs[NBUF]; b++)
		if (b->v && (short)b->v->drv == drv && b->lba < lba + n && lba < b->lba + b->n) {
			b->v = 0;
			if (lately == b)
				lately = 0;
		}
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
	if (!reserved)                          /* many old ST floppies say so and mean the boot sector */
		reserved = 1;
	if (le16(b + 11) != SEC || !v->spc || (v->spc & (v->spc - 1)) || !nfat || !v->spf)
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

/* Long names: in entries before the short one, 13 characters each, last part first. lname is the one of the entry dir_find
 * came back with, "" if it has none. Characters are the same as Latin 1's here; others become _. */
static char lname[261];
static const uchar lfn_at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
int disk_longname(short dev, ulong sector, uint off, char *to) __attribute__((weak));   /* kernel/disk.c: a CD's */

static uchar lfn_sum(const uchar *n)
{
	uchar c = 0;
	for (int i = 0; i < 11; i++)
		c = (uchar)((c << 7 | c >> 1) + n[i]);
	return c;
}

/* The next entry from *s on whose name is like pat, and which is asked for: want 0 any but a label. */
static struct ent *dir_find(VOL *v, ulong start, const uchar *pat, struct slot *s)
{
	static char part[261];
	int next = 0, sum = -1;                 /* the part of a long name that comes next; whose it is */
	for (;; s->no++) {
		if (!dir_at(v, start, s->no, &s->sec, &s->off))
			return 0;
		struct ent *e = at(v, s, 0);
		if (!e->name[0])
			return 0;
		if (e->name[0] == 0xE5) {
			sum = -1;
			continue;
		}
		if ((e->attr & 0x3F) == A_LFN) {
			const uchar *u = (const uchar *)e;
			int n = u[0] & 0x3F;
			if (u[0] & 0x40 && n && n <= 20) {
				next = n;
				sum = u[13];
				part[13 * n] = 0;
			}
			if (sum != u[13] || n != next || !n) {
				sum = -1;
				continue;
			}
			next--;
			for (int i = 0; i < 13; i++) {
				uint c = (uint)(u[lfn_at[i]] | u[lfn_at[i] + 1] << 8);
				part[13 * next + i] = (char)(c < 0x80 || (c >= 0xA0 && c < 0x100) ? c : '_');
			}
			continue;
		}
		if (like(pat, e->name)) {
			lname[0] = 0;
			if (sum >= 0 && !next && sum == lfn_sum(e->name))
				strcpy(lname, part);
			else if (disk_longname && !disk_longname((short)v->drv, s->sec, s->off, lname))
				lname[0] = 0;
			return e;
		}
		sum = -1;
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

/* A place for new entries, so many that follow each other; s is the last of them. 0: there is none (the root of a FAT12 or
 * 16 is full, or the disk). */
static bool dir_room(VOL *v, ulong start, struct slot *s, int want)
{
	int have = 0;
	for (s->no = 0;; s->no++) {
		if (!dir_at(v, start, s->no, &s->sec, &s->off)) {
			if ((!start && v->bits != 32) || s->no >= 65536)
				return 0;
			ulong c = start ? start : v->rootcl, n;
			while ((n = fat_get(v, c)) != EOC && n)
				c = n;
			if (!(c = fat_new(v, c)))
				return 0;
			for (uint i = 0; i < v->spc; i++)
				memset(sector(v, cl_sec(v, c) + i, 1), 0, SEC);
			if (!dir_at(v, start, s->no, &s->sec, &s->off))
				return 0;
		}
		uchar c = at(v, s, 0)->name[0];
		have = !c || c == 0xE5 ? have + 1 : 0;
		if (have == want)
			return 1;
	}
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

/* The last part of a path, if there is one (any): as in a directory, cut to 8 and 3, and as it was given; exact: that is the
 * same but for upper and lower case. */
struct path { VOL *v; ulong dir; uchar name[11]; bool any, exact; const char *part; int len; };

static uchar big(uchar c) { return c >= 'a' && c <= 'z' ? (uchar)(c - 32) : c; }

static bool is_exact(const char *p, int len)
{
	int dot = -1;
	for (int i = 0; i < len; i++) {
		if (p[i] == '.') {
			if (dot >= 0)
				return 0;
			dot = i;
		} else if (p[i] == ' ' || strchr("+,;=[]", p[i]))
			return 0;
	}
	return dot < 0 ? len <= 8 : dot && dot <= 8 && len - dot - 1 <= 3 && len - dot > 1;
}

static bool same_text(const char *a, const char *b, int len)    /* b may go on */
{
	int i = 0;
	for (; i < len; i++)
		if (big((uchar)a[i]) != big((uchar)b[i]) || !a[i])
			return 0;
	return !b[i];
}

/* The file or directory a part of a path means: by its long name or its short one; and by what is left of a longer one after
 * cutting, unless the program knows of long names. */
static struct ent *look(const struct path *p, ulong dir, struct slot *s)
{
	struct slot cut = { ~0ul, 0, 0 };
	struct ent *e;
	if (p->exact || p->name[0] == '.')      /* (its long name could only be the same) */
		return lookup(p->v, dir, p->name, s);
	for (s->no = 0; (e = dir_find(p->v, dir, (const uchar *)"???????????", s)); s->no++) {
		if (e->attr & A_LABEL)
			continue;
		if (lname[0] && same_text(p->part, lname, p->len))
			return e;
		if (cut.no == ~0ul && !memcmp(e->name, p->name, 11))
			cut = *s;
	}
	if (cut.no == ~0ul || pdx_of(run)->domain)
		return 0;
	*s = cut;
	return at(p->v, s, 0);
}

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
		p->part = s;
		p->len = pack(s, p->name);
		p->exact = is_exact(s, p->len);
		s += p->len;
		if (!*s) {
			p->any = 1;
			return 0;
		}
		if (p->name[0] == '.' && (p->name[1] == ' ' || !p->dir))
			continue;               /* here; and above the root is the root */
		struct slot t;
		const struct ent *e = look(p, p->dir, &t);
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

/* Does a new file of this name get a long one? How long it is */
static int long_len(const struct path *p)
{
	int n = p->len, lower = 0;
	if (!pdx_of(run)->domain)
		return 0;
	while (n && (p->part[n - 1] == ' ' || p->part[n - 1] == '.'))
		n--;
	for (int i = 0; i < n; i++)
		lower |= big((uchar)p->part[i]) != (uchar)p->part[i];
	return p->exact && !lower ? 0 : n;
}

static bool legal(const struct path *p) /* for something new */
{
	int n = p->any ? long_len(p) : 0;
	if (n) {
		for (int i = 0; i < n; i++)
			if ((uchar)p->part[i] < ' ' || strchr("?\"*:<>|", p->part[i]))
				return 0;
		return n <= 255;
	}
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

static void fresh(struct ent *e, const uchar *name, int attr)
{
	memset(e, 0, sizeof *e);
	memcpy(e->name, name, 11);
	e->attr = (uchar)attr;
	e->time = realtime;
	e->date = realdate;
}

/* A short name for a long one that no other file here has: LONGNA~1.EXT */
static bool alias(const struct path *p, int n, uchar *to)
{
	uchar name[11];
	struct slot s;
	int k = 0, dot = n - 1;
	while (dot > 0 && p->part[dot] != '.')
		dot--;
	memset(name, ' ', 11);
	for (int i = 0; i < n && k < 11; i++) {
		uchar c = big((uchar)p->part[i]);
		if (dot > 0 && i == dot)
			k = 8;
		if (c == ' ' || c == '.' || (k >= 6 && k < 8))
			continue;
		name[k++] = c >= 0x80 || strchr("+,;=[]", c) ? '_' : c;
	}
	int base = 0;
	while (base < 6 && name[base] != ' ')
		base++;
	for (int i = 1; i < 100000; i++) {
		char d[7];
		int l = 0, b = base;
		for (int v = i; v; v /= 10)
			d[l++] = (char)('0' + v % 10);
		if (b > 7 - l)
			b = 7 - l;
		memcpy(to, name, 11);
		to[b++] = '~';
		while (l)
			to[b++] = (uchar)d[--l];
		if (!lookup(p->v, p->dir, to, &s))
			return 1;
	}
	return 0;
}

/* A new entry of this name, empty but for that and the attributes. 0: there is no room. */
static struct ent *new_entry(const struct path *p, int attr, struct slot *s)
{
	int n = long_len(p), parts = (n + 12) / 13;
	uchar name[11], sum;
	memcpy(name, p->name, 11);
	if (n && !p->exact && !alias(p, n, name))
		return 0;
	if (!dir_room(p->v, p->dir, s, parts + 1))
		return 0;
	sum = lfn_sum(name);
	for (int k = 1; k <= parts; k++) {
		struct slot t = { s->no - (ulong)k, 0, 0 };
		(void)dir_at(p->v, p->dir, t.no, &t.sec, &t.off);
		uchar *u = (uchar *)at(p->v, &t, 1);
		memset(u, 0, 32);
		u[0] = (uchar)(k | (k == parts ? 0x40 : 0));
		u[11] = A_LFN;
		u[13] = sum;
		for (int i = 0; i < 13; i++) {
			int c = 13 * (k - 1) + i;
			uint x = c < n ? (uchar)p->part[c] : c == n ? 0 : 0xFFFF;
			u[lfn_at[i]] = (uchar)x;
			u[lfn_at[i] + 1] = (uchar)(x >> 8);
		}
	}
	struct ent *e = at(p->v, s, 1);
	fresh(e, name, attr);
	return e;
}

/* ---- open files --------------------------------------------------------------------------------------- */

static DFD dfds[128];
#define NOFD 1024                       /* files open at once, of all programs */
static OFD ofds[NOFD];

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
	for (o = ofds; o < &ofds[NOFD] && o->refs; o++)
		;
	if (o == &ofds[NOFD])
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
	const struct ent *e = look(&p, p.dir, &s);
	if (!e || (e->attr & A_DIR))
		return EFILNF;
	if ((mode & 7) && (e->attr & A_RO))
		return EACCDN;
	return opened(p.v, &s, mode & 7, o);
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
	} else if ((e = look(&p, p.dir, &s))) {
		if ((e->attr & (A_DIR | A_RO)) || is_open(p.v, &s))
			return EACCDN;
		attr |= A_ARCHIVE;
	} else
		attr |= A_ARCHIVE;
	if (e) {
		ulong c = ent_start(p.v, e);
		uchar name[11];
		memcpy(name, attr == A_LABEL ? p.name : e->name, 11);
		fresh(at(p.v, &s, 1), name, attr & 0x2F);
		fat_free(p.v, c);
	} else if (attr == A_LABEL) {
		if (!dir_room(p.v, p.dir, &s, 1))
			return EACCDN;
		fresh(at(p.v, &s, 1), p.name, A_LABEL);
	} else if (!new_entry(&p, attr & 0x2F, &s))
		return EACCDN;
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

/* The file ends after len bytes; it can't become longer this way */
long f_cut(OFD *o, ulong len)
{
	DFD *d = o->o_dfd;
	if (!o->mode || (d->attr & A_RO))
		return EACCDN;
	check(d);
	if (len > d->dfd_fileln)
		return ERANGE;
	if (len == d->dfd_fileln)
		return 0;
	VOL *v = d->vol;
	ulong clsize = v->spc * SEC, rest = 0, last = 0;
	if (!len) {
		rest = d->start;
		d->start = 0;
	} else if ((last = cluster(o, (len - 1) / clsize, 0)) != 0)
		rest = fat_get(v, last);
	d->dfd_fileln = len;
	d->time = realtime;
	d->date = realdate;
	d->attr |= A_ARCHIVE;
	for (OFD *p = ofds; p < &ofds[NOFD]; p++)
		if (p->refs && p->o_dfd == d) {
			p->cl = 0;
			if (p->o_bytnum > len)
				p->o_bytnum = len;
		}
	write_entry(d);
	if (chained(v, rest)) {
		if (last)
			fat_set(v, last, EOC);
		fat_free(v, rest);
	}
	fs_sync();
	return 0;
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
	const struct ent *e = p.any && !wild(p.name) ? look(&p, p.dir, &s) : 0;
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
	struct ent *e = p.any && !wild(p.name) ? look(&p, p.dir, &s) : 0;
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
	const struct ent *e = a.any && !wild(a.name) ? look(&a, a.dir, &s) : 0;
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
	bool there = look(&b, b.dir, &t);
	if (a.v != b.v)
		return there ? EACCDN : ENSAME;
	if (there && (a.dir != b.dir || t.no != s.no))
		return EACCDN;                  /* (the same file: only upper and lower case change) */
	ulong c = ent_start(a.v, &was);
	if ((was.attr & A_DIR) && a.dir != b.dir)       /* not into itself */
		for (ulong up = b.dir; up; up = parent_of(b.v, up))
			if (up == c)
				return EACCDN;
	if (there || (a.dir == b.dir && !long_len(&b))) {       /* its own place will do, or is free first */
		dir_gone(a.v, a.dir, &s);
		if (!long_len(&b))
			memcpy(at(a.v, &s, 1)->name, b.name, 11);
	}
	if (there || a.dir != b.dir || long_len(&b)) {
		struct ent *x = there && !long_len(&b) ? at(a.v, &s, 1) : new_entry(&b, 0, &t);
		if (!x) {
			if (there)
				memcpy(at(a.v, &s, 1)->name, was.name, 11);
			return EACCDN;
		}
		memcpy(was.name, x->name, 11);
		*x = was;
		if (!there)
			dir_gone(a.v, a.dir, &s);
	}
	if ((was.attr & A_DIR) && a.dir != b.dir) {
		struct slot u;
		if (lookup(b.v, c, (const uchar *)"..         ", &u))
			ent_setstart(b.v, at(b.v, &u, 1), b.dir);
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
	if (!legal(&p) || look(&p, p.dir, &s))
		return EACCDN;
	ulong c = fat_new(p.v, 0);
	if (!c)
		return EACCDN;
	if (!new_entry(&p, A_DIR, &s)) {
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
	ent_setstart(p.v, at(p.v, &s, 1), c);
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
	const struct ent *e = look(&p, p.dir, &s);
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
			const struct ent *e = look(&p, p.dir, &s);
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
		static char n[261];
		if (!e)
			return EPTHNF;
		int l = unpack(e->name, n);
		if (pdx_of(run)->domain && lname[0]) {
			strcpy(n, lname);
			l = (int)strlen(n);
		}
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

/* ---- MiNT's way to read directories: Dopendir, Dreaddir, Fxattr -------------------------------------------------------- */

#define NDIRH 128
static struct dirh { PD *pd; VOL *v; uint gen; ulong dir, no; int tos; } dirh[NDIRH];

static bool u_drive(const char *p) { return (p[0] && p[1] == ':' ? (p[0] | 32) - 'a' : run->p_curdrv) == 'u' - 'a'; }

static void xattr(const VOL *v, const struct slot *s, const struct ent *e, uint *x)
{
	const DFD *d = e ? is_open(v, s) : 0;
	ulong size = !e || (e->attr & A_DIR) ? 0 : d ? d->dfd_fileln : e->size, cl = v->spc * SEC;
	ulong ino = e ? ent_start(v, e) : v->rootcl;
	if (!ino && e)
		ino = 0x10000000 + s->sec * 16 + s->off / 32;
	memset(x, 0, 52);
	x[0] = (uint)((!e || (e->attr & A_DIR) ? 0040111 : 0100000) | 0444 | (e && (e->attr & A_RO) ? 0 : 0222));
	memcpy(x + 1, &ino, 4);
	x[3] = (uint)v->drv;
	x[5] = 1;
	memcpy(x + 8, &size, 4);
	memcpy(x + 10, &cl, 4);
	size = (size + cl - 1) / cl;
	memcpy(x + 12, &size, 4);
	for (int i = 14; e && i < 20; i += 2) {
		x[i] = d ? d->time : e->time;
		x[i + 1] = d ? d->date : e->date;
	}
	x[20] = e ? e->attr : A_DIR;
}

long d_opendir(const char *path, int flag)
{
	struct path p;
	struct slot s;
	if (u_drive(path))
		return EINVFN;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	if (p.any && (p.dir || p.name[0] != '.')) {
		const struct ent *e = p.name[0] == '.' && p.name[1] == ' ' ? 0 : look(&p, p.dir, &s);
		if (e && !(e->attr & A_DIR))
			return EPTHNF;
		if (!e && p.name[0] != '.')
			return EPTHNF;
		if (e)
			p.dir = ent_start(p.v, e) == p.v->rootcl ? 0 : ent_start(p.v, e);
	}
	for (int i = 0; i < NDIRH; i++) {
		int used = 0;
		for (int k = 0; k < NUMPDS && dirh[i].pd; k++)  /* a program that has ended left it open */
			used |= pdtab[k] == dirh[i].pd;
		if (used)
			continue;
		dirh[i] = (struct dirh){ run, p.v, p.v->gen, p.dir, 0, flag & 1 };
		return 0x01000000 + i;
	}
	return ENHNDL;
}

static struct dirh *dir_of(ulong h)
{
	h -= 0x01000000;
	return h < NDIRH && dirh[h].pd == run ? &dirh[h] : 0;
}

long d_readdir(int len, ulong h, char *buf, uint *x, long *xr)
{
	struct dirh *d = dir_of(h);
	struct slot s;
	if (!d)
		return EIHNDL;
	if (volume(d->v->drv)->gen != d->gen)
		return EIHNDL;
	const struct ent *e;
	for (;; d->no++) {
		s.no = d->no;
		if (!(e = dir_find(d->v, d->dir, (const uchar *)"???????????", &s)))
			return ENMFIL;
		d->no = s.no;
		if (!(e->attr & A_LABEL))
			break;
	}
	char n[13];
	const char *name = n;
	(void)unpack(e->name, n);
	if (!d->tos && lname[0])
		name = lname;
	int need = (int)strlen(name) + 1 + (d->tos ? 0 : 4);
	if (need > len)
		return ERANGE;
	if (!d->tos) {
		ulong ino = ent_start(d->v, e);
		if (!ino)
			ino = 0x10000000 + s.sec * 16 + s.off / 32;
		memcpy(buf, &ino, 4);
		buf += 4;
	}
	strcpy(buf, name);
	if (x) {
		xattr(d->v, &s, e, x);
		*xr = 0;
	}
	d->no++;
	return 0;
}

long d_rewind(ulong h)
{
	struct dirh *d = dir_of(h);
	if (!d)
		return EIHNDL;
	d->no = 0;
	return 0;
}

long d_closedir(ulong h)
{
	struct dirh *d = dir_of(h);
	if (!d)
		return EIHNDL;
	d->pd = 0;
	return 0;
}

long f_xattr(const char *path, uint *x)
{
	struct path p;
	struct slot s = { 0, 0, 0 };
	if (u_drive(path))
		return EINVFN;
	long r = walk(path, &p);
	if (r < 0)
		return r;
	const struct ent *e = 0;
	if (p.any && (p.dir || p.name[0] != '.')) {
		if (wild(p.name) || !(e = look(&p, p.dir, &s)))
			return EFILNF;
	}
	xattr(p.v, &s, e, x);
	return 0;
}

long d_pathconf(const char *path, int which)
{
	if (u_drive(path))
		return EINVFN;
	(void)volume(path[0] && path[1] == ':' ? (path[0] | 32) - 'a' : run->p_curdrv);
	switch (which) {
	case -1: return 7;
	case 0: return OPNFILES;
	case 1: return 1;                       /* links */
	case 2: return 255;                     /* a path */
	case 3: return pdx_of(run)->domain ? 255 : 12;
	case 4: return 0x7FFFFFFF;              /* bytes at once */
	case 5: return pdx_of(run)->domain ? 0 : 2;     /* names are cut to 8 and 3 */
	case 6: return 2;                       /* upper and lower case are kept, but don't count */
	case 7: return 0x01FF0037;
	}
	return EINVFN;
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
	if (!data)
		data = arch_big(sizeof *data * NBUF);
	memset(vols, 0, sizeof vols);
	memset(bufs, 0, sizeof bufs);
	memset(dfds, 0, sizeof dfds);
	memset(ofds, 0, sizeof ofds);
}
