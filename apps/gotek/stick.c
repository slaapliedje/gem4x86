/* The USB stick of a Gotek (FlashFloppy, or an HxC emulator), through the
 * "direct access" track 255 of its drive: any sector of it, its FAT32 or FAT16
 * file system read only, and the one file that is written: HXCSDFE.CFG, whose
 * slots say which images the drive offers and which one is in it now.
 *
 * The track has a status sector 0 and sectors 1 to 8, a window on the stick, or
 * as many as it is told: 32, 16 KB, is three times as fast. A command written to
 * sector 0 moves the window. See FlashFloppy's da.c, da.h and
 * hxc.h (Keir Fraser, public domain).
 *
 * With -DTEST the stick is the file C:\STICK.IMG. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include "stick.h"

#define TRACK 255
#define WIN   32
#define NCACHE 24

char gk_firmware[16];
static u32 base = ~0u;                  /* what the window shows */
static struct { u32 at; u32 used; u8 d[WIN * SEC]; } *cache;
static u32 clock_;
static int drive, size;                 /* size: of the window now */

u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
u32 le16(const u8 *p) { return p[0] | p[1] << 8; }
void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

#ifdef TEST
static int tf = -1;
int gk_open(int drv)
{
	(void)drv;
	if (!cache && !(cache = calloc(NCACHE, sizeof *cache))) return GK_NOMEM;
	for (int i = 0; i < NCACHE; i++) cache[i].at = ~0u;
	if (tf < 0) tf = (int)Fopen("C:\\STICK.IMG", 2);
	strcpy(gk_firmware, "test");
	return tf < 0 ? GK_NOTGOTEK : 0;
}
static int rd(void *p, u32 at, int n) { Fseek(at * SEC, (short)tf, 0); return Fread((short)tf, (long)n * SEC, p) > 0 ? 0 : GK_READ; }
static int wr(u32 at, const void *p) { Fseek(at * SEC, (short)tf, 0); return Fwrite((short)tf, (long)SEC, p) == SEC ? 0 : GK_WRITE; }
void gk_leave(void) { }
#else
static u8 buf[(WIN + 1) * SEC];

/* A write, and then a rest. After a write the drive sends nothing for a moment;
 * a command at once finds no track at all, and the controller waits 2 s for one
 * (FlashFloppy 3.41: 7 of 12 times without the rest, none of 20 with it). */
static long ticks(void) { return *(volatile long *)0x4BA; }
static long put(void *p, int sec, int n)
{
	long r = Flopwr(p, 0L, drive, sec, TRACK, 0, n), t = Supexec(ticks);
	while (Supexec(ticks) - t < 20) ;
	return r;
}

static int status(void)                 /* sector 0 */
{
	long r = 0;
	for (int i = 0; i < 4; i++)
		if ((r = Floprd(buf, 0L, drive, 0, TRACK, 0, 1)) == 0 && !memcmp(buf, "HxCFEDA", 8)) {
			base = le32(buf + 20);
			size = buf[33];
			return 0;
		}
	return r ? GK_READ : GK_NOTGOTEK;
}

int gk_open(int drv)
{
	int r;
	drive = drv;
	if (!cache && !(cache = calloc(NCACHE, sizeof *cache))) return GK_NOMEM;
	for (int i = 0; i < NCACHE; i++) cache[i].at = ~0u;
	if ((r = status())) return r;
	memcpy(gk_firmware, buf + 8, 12);
	return 0;
}

int gk_tries, gk_moves, gk_last;        /* for the diagnosis: reads repeated, window moved, the last error */

/* The n sectors from at on. Sector 0 is read with them, which says what the
 * others are: the drive loses its place when something else moves its head. */
static int rd(void *p, u32 at, int n)
{
	for (int i = 0; i < 8; i++) {
		long r = 0;
		if (base != at || size < n) {
			memset(buf, 0, SEC);
			strcpy((char *)buf, "HxCFEDA");
			buf[8] = 1;                     /* set LBA: address, 0, sectors */
			put32(buf + 9, at);
			buf[14] = (u8)(n < 8 ? 8 : n);
			gk_moves++;
			r = put(buf, 0, 1);
		}
		if (!r) r = Floprd(buf, 0L, drive, 0, TRACK, 0, n + 1);
		if (!r && !memcmp(buf, "HxCFEDA", 8) && le32(buf + 20) == at && buf[33] >= n) {
			base = at;
			size = buf[33];
			memcpy(p, buf + SEC, (size_t)n * SEC);
			return 0;
		}
		gk_tries++;
		gk_last = (int)r;
		base = ~0u;
	}
	return GK_READ;
}

/* The one sector at: read first, so that the window is there. */
static int wr(u32 at, const void *p)
{
	static u8 was[SEC];
	int r;
	for (int i = 0; i < 4; i++) {
		if ((r = rd(was, at, 1))) return r;
		if (!put((void *)p, 1, 1)) return 0;
	}
	return GK_WRITE;
}

/* Back to a real track: only then the Gotek looks which image is wanted. */
void gk_leave(void)
{
	(void)Floprd(buf, 0L, drive, 1, 0, 0, 1);
	base = ~0u;
}
#endif

/* Sectors seen before. Whole: 16 KB from the start of a cluster, for a folder;
 * otherwise the one sector, which is four times as quick. */
#define NONE 64
static struct { u32 at; u32 used; u8 d[SEC]; } one[NONE];

static int sector(u32 lba, const u8 **p)
{
	int old = 0, r;
	for (int i = 0; i < NCACHE; i++)
		if (cache[i].at != ~0u && lba - cache[i].at < WIN) { *p = cache[i].d + (lba - cache[i].at) * SEC; cache[i].used = ++clock_; return 0; }
	for (int i = 0; i < NONE; i++) {
		if (one[i].used && one[i].at == lba) { one[i].used = ++clock_; *p = one[i].d; return 0; }
		if (one[i].used < one[old].used) old = i;
	}
	one[old].used = 0;
	if ((r = rd(one[old].d, lba, 1))) return r;
	one[old].at = lba;
	one[old].used = ++clock_;
	*p = one[old].d;
	return 0;
}

static int whole(u32 at)
{
	int old = 0, r;
	for (int i = 0; i < NCACHE; i++) {
		if (cache[i].at == at) return 0;
		if (cache[i].used < cache[old].used) old = i;
	}
	cache[old].at = ~0u;
	if ((r = rd(cache[old].d, at, WIN))) return r;
	cache[old].at = at;
	cache[old].used = ++clock_;
	return 0;
}

static void forget(u32 lba)
{
	for (int i = 0; i < NCACHE; i++) if (cache[i].at != ~0u && lba - cache[i].at < WIN) cache[i].at = ~0u;
	for (int i = 0; i < NONE; i++) if (one[i].used && one[i].at == lba) one[i].used = 0;
}

/* Write one sector, and read it back from the stick. */
static int put_sector(u32 lba, const u8 *d)
{
	const u8 *p;
	int r = wr(lba, d);
	forget(lba);
	if (r || (r = sector(lba, &p))) return r;
	return memcmp(p, d, SEC) ? GK_WRITE : 0;
}

/* ---- FAT ------------------------------------------------------------------- */
static u32 part, fat, data, spc, rootclus, rootsec, rootlen, nclus;
static int fat32;

int fs_mount(void)
{
	const u8 *p;
	int r;
	u32 res, nf, spf, all;
	part = 0;
	if ((r = sector(0, &p))) return r;
	if (p[510] != 0x55 || p[511] != 0xAA) return GK_NOTFAT;
	if (!(p[0] == 0xEB || p[0] == 0xE9) || le16(p + 11) != SEC || !le16(p + 14)) {
		part = le32(p + 0x1BE + 8);     /* a partition table: the first one */
		if (!part) return GK_NOTFAT;
		if ((r = sector(part, &p))) return r;
	}
	if (p[510] != 0x55 || p[511] != 0xAA || le16(p + 11) != SEC || !p[13]) return GK_NOTFAT;
	spc = p[13]; res = le16(p + 14); nf = p[16];
	spf = le16(p + 22) ? le16(p + 22) : le32(p + 36);
	all = le16(p + 19) ? le16(p + 19) : le32(p + 32);
	rootlen = (le16(p + 17) * 32 + SEC - 1) / SEC;
	if (!spf || !nf || all < res + nf * spf + rootlen) return GK_NOTFAT;
	fat = part + res;
	rootsec = fat + nf * spf;
	data = rootsec + rootlen;
	nclus = (all - (data - part)) / spc;
	fat32 = !le16(p + 22);
	if (!fat32 && nclus < 4085) return GK_NOTFAT;
	rootclus = fat32 ? le32(p + 44) : 0;
	return 0;
}

static int next(u32 *c)                 /* the next cluster; 0 after the last */
{
	const u8 *p;
	u32 o = *c * (fat32 ? 4 : 2), v;
	int r = sector(fat + o / SEC, &p);
	if (r) return r;
	v = fat32 ? le32(p + o % SEC) & 0x0FFFFFFF : le16(p + o % SEC);
	*c = v < 2 || v >= nclus + 2 ? 0 : v;
	return 0;
}

static u32 where(u32 clus) { return data + (clus - 2) * spc; }

static const char kinds[][4] = { "img", "ima", "st", "msa", "hfe", "adf", "dsk", "vfd", "xdf", "d81", "d64", "ssd", "dsd", "adl", "adm",
                                 "trd", "scl", "mgt", "opd", "sdu", "jvc", "vdk", "fdi", "ti", "lif", "hdm", "tfd", "pdi", "cas", "sf7" };

static int kind(const char *name, char *ext)
{
	const char *d = strrchr(name, '.');
	int n = 0;
	ext[0] = 0;
	if (!d || !d[1] || strlen(d + 1) > 3) return 0;
	for (d++; *d; d++) ext[n++] = (char)(*d >= 'A' && *d <= 'Z' ? *d + 32 : *d);
	ext[n] = 0;
	for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++) if (!strcmp(ext, kinds[i])) return 1;
	return 0;
}

static int cmp(const void *a, const void *b)
{
	const struct item *x = a, *y = b;
	if (x->dir != y->dir) return y->dir - x->dir;
	const u8 *s = (const u8 *)x->name, *t = (const u8 *)y->name;
	for (;; s++, t++) {
		int c = *s >= 'a' && *s <= 'z' ? *s - 32 : *s, d = *t >= 'a' && *t <= 'z' ? *t - 32 : *t;
		if (c != d || !c) return c - d;
	}
}

/* The folder at cluster clus (0: the root): folders and images, or with find
 * only that file (8.3, upper case, in item[0]). Returns their number. */
static int scan(u32 clus, struct item *it, int max, const char *find)
{
	char lfn[261];
	int n = 0, r, have = 0;
	u32 c = clus ? clus : rootclus, s = 0, left = c ? 65536 : rootlen;
	u8 sum = 0;
	memset(lfn, 0, sizeof lfn);
	for (; left && n < max; left--) {
		const u8 *p;
		if (!find && !(s % WIN) && (c ? spc : rootlen) - s >= WIN && (r = whole(c ? where(c) + s : rootsec + s))) return r;
		if ((r = sector(c ? where(c) + s : rootsec + s, &p))) return r;
		for (int i = 0; i < SEC && n < max; i += 32) {
			const u8 *e = p + i;
			if (!e[0]) return n;
			if (e[0] == 0xE5) { have = 0; continue; }
			if (e[11] == 0x0F) {                    /* a part of a long name */
				static const u8 at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
				int k = (e[0] & 0x1F) - 1;
				if (e[0] & 0x40) { memset(lfn, 0, sizeof lfn); have = 1; sum = e[13]; }
				if (k < 0 || k > 19 || e[13] != sum) { have = 0; continue; }
				for (int j = 0; j < 13; j++) {
					u32 u = le16(e + at[j]);
					if (k * 13 + j < 260) lfn[k * 13 + j] = (char)(u == 0xFFFF ? 0 : u > 126 || (u && u < 32) ? '?' : u);
				}
				continue;
			}
			u8 x = 0;
			for (int j = 0; j < 11; j++) x = (u8)((x >> 1 | x << 7) + e[j]);
			struct item *t = &it[n];
			char sh[13];
			int k = 0;
			for (int j = 0; j < 8 && e[j] != ' '; j++) sh[k++] = (char)e[j];
			if (e[8] != ' ') { sh[k++] = '.'; for (int j = 8; j < 11 && e[j] != ' '; j++) sh[k++] = (char)e[j]; }
			sh[k] = 0;
			int longer = have && x == sum && lfn[0];
			have = 0;
			if (e[11] & 0x08 || e[0] == '.') continue;
			memset(t, 0, sizeof *t);
			strncpy(t->name, longer ? lfn : sh, sizeof t->name - 1);
			t->dir = (e[11] & 0x10) != 0;
			t->attr = e[11];
			t->clus = le16(e + 26) | (fat32 ? le16(e + 20) << 16 : 0);
			t->size = le32(e + 28);
			t->at = (c ? where(c) + s : rootsec + s) * 16 + (u32)i / 32;
			if (find) { if (!t->dir && !strcmp(sh, find)) return 1; continue; }
			if (!t->dir && (!kind(t->name, t->ext) || !t->size)) continue;
			if (t->dir && (e[11] & 0x06)) continue;         /* System Volume Information */
			n++;
		}
		if (++s == spc && c) {
			s = 0;
			if ((r = next(&c))) return r;
			if (!c) return n;
		}
	}
	return n;
}

int fs_dir(u32 clus, struct item *it, int max)
{
	int n = scan(clus, it, max, NULL);
	if (n > 0) qsort(it, (size_t)n, sizeof *it, cmp);
	return n;
}

/* Is the directory entry still what it was? 1 yes, 0 no */
int fs_same(const struct item *it)
{
	const u8 *p;
	u32 lba = it->at / 16;
	forget(lba);                            /* from the stick */
	int r = sector(lba, &p);
	if (r) return r;
	p += it->at % 16 * 32;
	return p[0] && p[0] != 0xE5 && p[11] == it->attr && (le16(p + 26) | (fat32 ? le16(p + 20) << 16 : 0)) == it->clus && le32(p + 28) == it->size;
}

/* ---- HXCSDFE.CFG -------------------------------------------------------------- */
#define CFGSECS 128
static u32 cfgat[CFGSECS];              /* its sectors on the stick */
static u8 head[SEC];
static u32 mapat, slotat;               /* sectors in the file */

int cfg_open(void)
{
	static struct item f;
	const u8 *p;
	int r = scan(0, &f, 1, "HXCSDFE.CFG");
	if (r < 0) return r;
	(void)f;
	if (memcmp(f.name, "", 1) == 0 || f.dir || f.size < 65536) return GK_NOCFG;
	u32 c = f.clus;
	for (u32 i = 0; i < CFGSECS; i++) {
		if (!c) return GK_NOCFG;
		cfgat[i] = where(c) + i % spc;
		if (i % spc == spc - 1 && (r = next(&c))) return r;
	}
	if ((r = sector(cfgat[0], &p))) return r;
	memcpy(head, p, SEC);
	mapat = le32(head + 0x40); slotat = le32(head + 0x48);
	if (memcmp(head, "HXCFECFGV2.0", 12) || le32(head + 0x44) != 1000 || le32(head + 0x4C) != 1 || mapat != 2 || slotat != 3)
		return GK_NOCFG;
	return 0;
}

int cfg_slot(int n, struct slot *s)     /* 1..: what it holds; name empty: nothing */
{
	const u8 *p;
	int r;
	memset(s, 0, sizeof *s);
	if ((r = sector(cfgat[mapat], &p))) return r;
	if (!(p[n / 8] & (0x80 >> (n & 7)))) return 0;
	if ((r = sector(cfgat[slotat + (u32)n / 8], &p))) return r;
	memcpy(s->raw, p + n % 8 * 64, 64);
	memcpy(s->name, s->raw + 12, 51);
	return 0;
}
int cfg_current(void) { return (int)le32(head + 0x50); }

/* The image becomes slot 1 and is chosen; what was in the slots before moves
 * down, NRECENT of them at most, without a second entry for the same file. The
 * slots first, then the map, and the header, which chooses, last. */
int cfg_choose(const struct item *it)
{
	static struct slot s[NRECENT + 2];
	u8 sec[SEC];
	const u8 *p;
	int r, n = 1;
	for (int i = 1; i <= NRECENT; i++) {
		struct slot t;
		if ((r = cfg_slot(i, &t))) return r;
		if (t.name[0] && le32(t.raw + 4) != it->clus && n < NRECENT) s[++n] = t;
	}
	memset(&s[1], 0, sizeof s[1]);
	memcpy(s[1].raw, it->ext, 3);
	s[1].raw[3] = it->attr;
	put32(s[1].raw + 4, it->clus);
	put32(s[1].raw + 8, it->size);
	{
		int k = (int)strlen(it->name) - (int)strlen(it->ext) - 1;
		memcpy(s[1].raw + 12, it->name, (size_t)(k > 51 ? 51 : k));
	}
	for (int b = 0; b <= NRECENT / 8; b++) {
		if ((r = sector(cfgat[slotat + (u32)b], &p))) return r;
		memcpy(sec, p, SEC);
		for (int i = b * 8; i < b * 8 + 8; i++)
			if (i >= 1 && i <= NRECENT) {
				if (i <= n) memcpy(sec + i % 8 * 64, s[i].raw, 64);
				else memset(sec + i % 8 * 64, 0, 64);
			}
		if (memcmp(p, sec, SEC) && (r = put_sector(cfgat[slotat + (u32)b], sec))) return r;
	}
	if ((r = sector(cfgat[mapat], &p))) return r;
	memcpy(sec, p, SEC);
	sec[0] |= 0x80;
	for (int i = 1; i <= NRECENT; i++) {
		if (i <= n) sec[i / 8] |= (u8)(0x80 >> (i & 7));
		else sec[i / 8] &= (u8)~(0x80 >> (i & 7));
	}
	if (memcmp(p, sec, SEC) && (r = put_sector(cfgat[mapat], sec))) return r;
	if ((r = sector(cfgat[0], &p))) return r;
	memcpy(head, p, SEC);
	put32(head + 0x50, 1);
	return put_sector(cfgat[0], head);
}

/* no image: slot 0 */
int cfg_eject(void)
{
	const u8 *p;
	int r = sector(cfgat[0], &p);
	if (r) return r;
	memcpy(head, p, SEC);
	put32(head + 0x50, 0);
	return put_sector(cfgat[0], head);
}
