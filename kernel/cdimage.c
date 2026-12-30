/* X_CDIMAGE (tos/cdimage.h): a file that is the image of a CD, as the disc in the CD drive.
 *
 * It may have sound tracks: then it comes with a .CUE file, which names the files and says where the tracks are.
 *
 * GEMDOS can't be asked for the file's data while it reads the drive the file pretends to be. So the file is
 * looked up once, on its FAT16 or FAT32 partition, and noted as runs of sectors; reading is then only the disk's. */
#include <tos/disk.h>
#include <tos/cdrom.h>
#include <tos/cdimage.h>
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>

#define EFILNF  -33
#define EPTHNF  -34
#define ENSMEM  -39
#define EDRIVE  -46
#define NRUNS   512

static struct { ULONG at, n; } runs[NRUNS];     /* sectors on the unit */
static int nruns;
static struct file { struct blkdev *u; ULONG bytes; int run, n; } files[32];    /* the image's */
static int nfiles;
static struct track { ULONG start, at; UBYTE file, sound; UWORD size, skip; } tracks[99];       /* at: its first byte in the file; */
static int ntracks;                             /* a block is size bytes there, its data skip on */
static ULONG end;
static UBYTE sec[512] __attribute__((aligned(16))), fat[512] __attribute__((aligned(16)));
static ULONG fat_at;

static UWORD le16(const UBYTE *p) { return (UWORD)(p[0] | p[1] << 8); }
static ULONG le32(const UBYTE *p) { return (ULONG)p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16 | (ULONG)p[3] << 24; }

/* ---- finding the file ----------------------------------------------------------------- */

static struct { struct blkdev *u; ULONG fat, data, rootsec, rootlen, rootcl, spc, ncl; bool f32; } v;

static LONG next(ULONG *c)                      /* cluster; 0 at the end */
{
	ULONG o = *c * (v.f32 ? 4 : 2), s = v.fat + o / 512;
	if (*c < 2 || *c >= v.ncl + 2)
		return EREADF;
	if (fat_at != s) {
		fat_at = 0;
		LONG r = v.u->read(v.u, s, 1, fat);
		if (r < 0)
			return r;
		fat_at = s;
	}
	ULONG n = v.f32 ? le32(fat + o % 512) & 0x0FFFFFFF : le16(fat + o % 512);
	*c = n >= (v.f32 ? 0x0FFFFFF8u : 0xFFF8u) ? 0 : n;
	return E_OK;
}

static LONG volume(int dev)
{
	UWORD major;
	ULONG start, size;
	UBYTE type;
	LONG r = xhdi_partition(dev, &major, &start, &size, &type);
	if (r < 0 || !(v.u = disk_unit(major)))
		return EDRIVE;
	if ((r = v.u->read(v.u, start, 1, sec)) < 0)
		return r;
	ULONG spf = le16(sec + 0x16) ? le16(sec + 0x16) : le32(sec + 0x24), res = le16(sec + 0x0E);
	v.spc = sec[0x0D];
	v.f32 = !le16(sec + 0x16);
	if (le16(sec + 0x0B) != 512 || !v.spc || !spf || !res || !sec[0x10])
		return EDRIVE;
	v.fat = start + res;
	v.rootsec = v.fat + spf * sec[0x10];
	v.rootlen = (le16(sec + 0x11) * 32u + 511) / 512;
	v.data = v.rootsec + v.rootlen;
	v.rootcl = v.f32 ? le32(sec + 0x2C) : 0;
	ULONG all = le16(sec + 0x13) ? le16(sec + 0x13) : le32(sec + 0x20), used = v.data - start;
	v.ncl = all > used ? (all - used) / v.spc : 0;
	fat_at = 0;
	return v.f32 || v.ncl >= 4085 ? E_OK : EDRIVE;  /* no FAT12 */
}

/* name (11 letters) in the directory from cluster c, 0: the root of a FAT16 */
static LONG look(ULONG c, const char *name, bool dir, ULONG *first, ULONG *len)
{
	ULONG s = v.rootsec, n = v.rootlen;
	LONG r;
	for (ULONG guard = 0; guard < 65536; guard++) {
		if (c) {
			if (c < 2 || c >= v.ncl + 2)
				return EREADF;
			s = v.data + (c - 2) * v.spc;
			n = v.spc;
		}
		for (; n; n--, s++) {
			if ((r = v.u->read(v.u, s, 1, sec)) < 0)
				return r;
			for (const UBYTE *e = sec; e < sec + 512; e += 32) {
				if (!e[0])
					return dir ? EPTHNF : EFILNF;
				if (e[0] == 0xE5 || (e[11] & 0x08) || memcmp(e, name, 11) || !(e[11] & 0x10) == dir)
					continue;
				*first = le16(e + 26) | (v.f32 ? (ULONG)le16(e + 20) << 16 : 0);
				*len = le32(e + 28);
				return E_OK;
			}
		}
		if (!c)
			break;
		if ((r = next(&c)) < 0)
			return r;
		if (!c)
			break;
	}
	return dir ? EPTHNF : EFILNF;
}

static LONG find(const char *path)              /* one more of files */
{
	char name[11];
	ULONG c, len = 0, first = 0;
	int dev = path[0] >= 'a' ? path[0] - 'a' : path[0] - 'A';
	LONG r;
	if (dev < 0 || dev >= NDRIVES || path[1] != ':' || path[2] != '\\')
		return EPTHNF;
	if ((r = volume(dev)) < 0)
		return r;
	c = v.rootcl;
	for (path += 3;;) {
		int i = 0;
		memset(name, ' ', sizeof name);
		for (; *path && *path != '\\'; path++) {
			if (*path == '.')
				i = 8;
			else if (i != 11 && (i != 8 || path[-1] == '.'))
				name[i++] = *path >= 'a' && *path <= 'z' ? (char)(*path - 32) : *path;
		}
		bool dir = *path == '\\';
		if ((r = look(c, name, dir, &first, &len)) < 0)
			return r;
		if (!dir)
			break;
		path++;
		c = first;
	}
	if (nfiles == (int)(sizeof files / sizeof *files))
		return ENSMEM;
	int run = nruns;
	for (ULONG need = (len + 511) / 512; need;) {
		if (first < 2 || first >= v.ncl + 2)
			return EREADF;
		ULONG at = v.data + (first - 2) * v.spc, n = need < v.spc ? need : v.spc;
		if (nruns > run && runs[nruns - 1].at + runs[nruns - 1].n == at)
			runs[nruns - 1].n += n;
		else if (nruns < NRUNS) {
			runs[nruns].at = at;
			runs[nruns++].n = n;
		} else
			return ENSMEM;
		need -= n;
		if (need && (r = next(&first)) < 0)
			return r;
	}
	files[nfiles++] = (struct file){ v.u, len, run, nruns - run };
	return E_OK;
}

/* ---- the drive ------------------------------------------------------------------------ */

static LONG direct(const struct file *f, ULONG s, ULONG n, UBYTE *p)
{
	for (int i = f->run; i < f->run + f->n && n; i++) {
		if (s >= runs[i].n) {
			s -= runs[i].n;
			continue;
		}
		ULONG k = runs[i].n - s < n ? runs[i].n - s : n;
		LONG r = f->u->read(f->u, runs[i].at + s, (UWORD)k, p);
		if (r < 0)
			return r;
		n -= k;
		p += 512 * k;
		s = 0;
	}
	return n ? ESECNF : E_OK;
}

/* Films and speech are read a few KB at a time, one behind the other, fifty times a second. Each time the disk would be
 * waited for, so what follows is read along, 64 KB at once. */
#define AHEAD 128
static UBYTE along[512 * AHEAD] __attribute__((aligned(16)));
static const struct file *along_f;
static ULONG along_s, along_n, next_s;

static LONG sectors(const struct file *f, ULONG s, ULONG n, UBYTE *p)
{
	LONG r;
	ULONG all = (f->bytes + 511) / 512;
	if (f != along_f) {
		along_f = f;
		along_n = 0;
		next_s = ~0u;
	}
	bool follows = s <= next_s && next_s - s <= 8;  /* (raw blocks begin inside a sector: that one comes twice) */
	next_s = s + n;
	if (n > AHEAD / 2)
		return direct(f, s, n, p);
	if (s >= along_s && s + n <= along_s + along_n) {
		memcpy(p, along + 512 * (s - along_s), 512 * n);
		return E_OK;
	}
	if (!follows || s >= all)
		return direct(f, s, n, p);
	ULONG k = all - s < AHEAD ? all - s : AHEAD;
	if (k < n)
		return direct(f, s, n, p);
	along_n = 0;
	if ((r = direct(f, s, k, along)) < 0)
		return direct(f, s, n, p);
	along_s = s;
	along_n = k;
	memcpy(p, along, 512 * n);
	return E_OK;
}

/* n blocks of a track, len bytes of each */
static LONG blocks(const struct track *t, ULONG b, ULONG n, ULONG len, UBYTE *p)
{
	static UBYTE part[512 * 38] __attribute__((aligned(16)));       /* 8 raw blocks, wherever they start */
	const struct file *f = &files[t->file];
	ULONG at = t->at + (b - t->start) * t->size;
	LONG r;
	if (len == t->size && !(at % 512) && !(len % 512))
		return at + n * len <= f->bytes ? sectors(f, at / 512, n * len / 512, p) : ESECNF;
	while (n) {
		ULONG k = n < 8 ? n : 8, o = at % 512, all = k * t->size;
		if (at >= f->bytes || all > f->bytes - at) {            /* a last block that isn't whole, or a gap */
			if (!t->sound)
				return ESECNF;
			memset(part, 0, sizeof part);
			if (at < f->bytes && (r = sectors(f, at / 512, (o + f->bytes - at + 511) / 512, part)) < 0)
				return r;
		} else if ((r = sectors(f, at / 512, (o + all + 511) / 512, part)) < 0)
			return r;
		for (ULONG i = 0; i < k; i++, p += len)
			memcpy(p, part + o + i * t->size + t->skip, len);
		at += all;
		n -= k;
	}
	return E_OK;
}

static ULONG data_end(void) { return ntracks > 1 ? tracks[1].start : end; }

static LONG i_open(struct cdrom *c, ULONG *session, ULONG *size)
{
	(void)c;
	*session = 0;
	*size = data_end();
	return tracks[0].sound ? EDRVNR : E_OK;
}

static LONG i_read(struct cdrom *c, ULONG b, ULONG n, void *buf)
{
	(void)c;
	return b < data_end() && n <= data_end() - b ? blocks(&tracks[0], b, n, 2048, buf) : ESECNF;
}

static bool i_changed(struct cdrom *c) { (void)c; return false; }

static LONG i_toc(struct cdrom *c, struct cdtoc *t)
{
	(void)c;
	t->first = 1;
	t->tracks = (ULONG)ntracks;
	t->end = end;
	for (int i = 0; i < ntracks; i++) {
		t->t[i].start = tracks[i].start;
		t->t[i].control = tracks[i].sound ? 0 : 4;
	}
	return ntracks;
}

static LONG i_sound(struct cdrom *c, ULONG b, ULONG n, void *buf)
{
	UBYTE *p = buf;
	(void)c;
	while (n) {
		int i = ntracks;
		while (i && tracks[i - 1].start > b)
			i--;
		if (!i || b >= end || !tracks[i - 1].sound)
			return ESECNF;
		ULONG next = i < ntracks ? tracks[i].start : end, k = next - b < n ? next - b : n;
		LONG r = blocks(&tracks[i - 1], b, k, 2352, p);
		if (r < 0)
			return r;
		b += k;
		n -= k;
		p += k * 2352;
	}
	return E_OK;
}

static struct cdrom image = { i_open, i_read, i_changed, i_toc, i_sound, NULL };
static bool in;

/* ---- .CUE files ------------------------------------------------------------------------- */

static bool word(const char *l, const char *w)  /* does the line begin with it? */
{
	for (; *w; l++, w++)
		if ((*l & 0xDF) != *w)
			return false;
	return *l == ' ' || *l == '\t';
}

static const char *after(const char *l)         /* the next word */
{
	while (*l && *l != ' ' && *l != '\t')
		l++;
	while (*l == ' ' || *l == '\t')
		l++;
	return l;
}

static ULONG num(const char **l)
{
	ULONG n = 0;
	while (**l >= '0' && **l <= '9')
		n = n * 10 + (ULONG)(*(*l)++ - '0');
	return n;
}

static ULONG msf(const char *l)
{
	ULONG m = num(&l), s = *l == ':' ? (l++, num(&l)) : 0, f = *l == ':' ? (l++, num(&l)) : 0;
	return (m * 60 + s) * 75 + f;
}

static LONG cue(const char *path)
{
	static char text[8192 + 512], name[128];
	ULONG base = 0, gap = 0;                        /* the disc's block at the file's start; silence put in */
	bool wave = false;
	int dir = 0, file = -1;
	bool seen = false;                              /* this track's INDEX */
	struct track *t = NULL;
	if (files[0].bytes > 8192 || !files[0].bytes)
		return EDRVNR;
	LONG r = sectors(&files[0], 0, (files[0].bytes + 511) / 512, (UBYTE *)text);
	if (r < 0)
		return r;
	text[files[0].bytes] = 0;
	nfiles = nruns = ntracks = 0;
	for (int i = 0; path[i]; i++)
		if (path[i] == '\\')
			dir = i + 1;
	for (char *l = text, *e; *l; l = e) {
		for (e = l; *e && *e != '\r' && *e != '\n'; e++)
			;
		while (*e == '\r' || *e == '\n')
			*e++ = 0;
		while (*l == ' ' || *l == '\t')
			l++;
		if (word(l, "FILE")) {
			if (file >= 0 && t)                     /* the disc goes on after the one before */
				base += files[file].bytes / t->size;
			const char *n = after(l);
			char stop = *n == '"' ? *n++ : ' ';
			int k = dir;
			memcpy(name, path, (ULONG)dir);
			while (*n && *n != stop && k < (int)sizeof name - 1)
				name[k++] = *n++;
			name[k] = 0;
			n = after(n);
			wave = (*n & 0xDF) == 'W';
			if (!wave && (*n & 0xDF) != 'B')
				return EDRVNR;                  /* MP3 and the like */
			if ((r = find(name)) < 0)
				return r;
			file = nfiles - 1;
		} else if (word(l, "TRACK")) {
			const char *m = after(after(l));
			if (file < 0 || ntracks == 99)
				return EDRVNR;
			t = &tracks[ntracks++];
			*t = (struct track){ base + gap, 0, (UBYTE)file, (*m & 0xDF) == 'A', 2352, 0 };
			if (!t->sound) {
				bool two = m[4] == '2';         /* MODE1/2048, MODE1/2352, MODE2/2352 */
				if (m[6] == '2' && m[7] == '0')
					t->size = 2048;
				else
					t->skip = two ? 24 : 16;
			}
			t->at = wave ? 44 : 0;
			seen = false;
		} else if (word(l, "PREGAP")) {
			if (!t)
				return EDRVNR;
			gap += msf(after(l));
			t->start = base + gap;
		} else if (word(l, "INDEX")) {
			const char *n = after(l);
			ULONG i = num(&n), at = msf(after(n));
			if (!t)
				return EDRVNR;
			if (i == 1 || (i && !seen)) {           /* (some have only an INDEX 02) */
				t->start = base + gap + at;
				t->at = (wave ? 44 : 0) + at * t->size;
				seen = true;
			}
		}
	}
	if (!t)
		return EDRVNR;
	end = t->start + (files[t->file].bytes - t->at + t->size - 1) / t->size;
	for (int i = 1; i < ntracks; i++)
		if (tracks[i].start < tracks[i - 1].start)
			return EDRVNR;
	return E_OK;
}

static LONG load(const char *p)
{
	static const UBYTE sync[12] = { 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 };
	static UBYTE vd[2048];
	LONG r;
	nfiles = nruns = ntracks = 0;
	along_f = NULL;
	if ((r = find(p)) < 0)
		return r;
	if (files[0].bytes < 32 * 2048) {       /* no disc is that small: it is a list of tracks, .CUE, or .INS at GOG */
		if ((r = cue(p)) < 0)
			return r;
	} else {
		if ((r = sectors(&files[0], 0, 1, sec)) < 0)
			return EDRVNR;
		bool raw = !memcmp(sec, sync, 12);
		tracks[0] = (struct track){ 0, 0, 0, 0, raw ? 2352 : 2048, raw ? sec[15] == 2 ? 24 : 16 : 0 };
		ntracks = 1;
		end = files[0].bytes / tracks[0].size;
	}
	if (!tracks[0].sound && (i_read(&image, 16, 1, vd) < 0 || memcmp(vd + 1, "CD001", 5)))
		return EDRVNR;
	return E_OK;
}

LONG cdimage_xbios(LONG op, const char *path)
{
	static char p[128];
	ULONG at = (ULONG)(uintptr_t)path;
	LONG r;
	switch (op) {
	case 0:
		return cd_letter(false) | (in ? 256 : 0);
	case 3: {
		if (at < sv.membot || at > sv.phystop - 33)
			return EFILNF;
		const char *name = cdfs_volume();
		if (!name)
			return EDRVNR;
		memcpy((void *)(uintptr_t)at, name, strlen(name) + 1);
		return (LONG)strlen(name);
	}
	case 1:
		if (at < sv.membot || at > sv.phystop - sizeof p)
			return EFILNF;
		memcpy(p, path, sizeof p);
		p[sizeof p - 1] = 0;
		if (in)
			cdfs_insert(NULL);
		in = false;
		if (cd_letter(false) && (p[0] & 0x5F) == 'A' + cd_letter(false))
			return EDRIVE;                  /* an image on the CD itself */
		if ((r = load(p)) < 0)
			return r;
		if (!cd_letter(true))
			return EUNDEV;
		cdfs_insert(&image);
		in = true;
		kprintf("cd: %s, %lu blocks, %d track%s, %d piece%s\n", p, end, ntracks, ntracks == 1 ? "" : "s", nruns, nruns == 1 ? "" : "s");
		return cd_letter(false);
	case 2:
		if (in)
			cdfs_insert(NULL);
		in = false;
		return E_OK;
	}
	return -32;
}

LONG cdaudio_xbios(LONG op, ULONG a, ULONG b, ULONG c)
{
	struct cdrom *cd = cdfs_drive();
	if (!cd)
		return EDRVNR;
	switch (op) {
	case 0: {
		struct cdtoc *t = (struct cdtoc *)(uintptr_t)a;
		if ((a & 3) || a < sv.membot || a > sv.phystop - sizeof *t || t->size != (LONG)sizeof *t)
			return -32;
		return cd->toc(cd, t);
	}
	case 1:
		if (!b || b > 16 || (c & 1) || c < sv.membot || c > sv.phystop - b * 2352)
			return -32;
		return cd->sound(cd, a, b, (void *)(uintptr_t)c);
	case 2:
		if ((a & 3) || a < sv.membot || a > sv.phystop - sizeof(struct cdpacket) || !cd->packet)
			return -32;
		return cd->packet(cd, (struct cdpacket *)(uintptr_t)a);
	}
	return -32;
}
