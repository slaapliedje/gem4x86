/* A CD or DVD as a FAT32 drive that can't be written, made up as it is read, so
 * that GEMDOS needs to know nothing about ISO 9660.
 *
 * A file on a CD is one run of 2048 byte blocks. So FAT cluster L + 2 is simply
 * block L of the disc, and the FAT says of each cluster that the next one
 * follows. Boot sector, FSInfo and FAT are computed. A block of a directory is
 * turned into a cluster of FAT entries: an ISO record has 34 bytes at least, a
 * FAT entry 32, so they fit where they are. Which blocks are directories is noted
 * when their parent is read, and GEMDOS gets to them in no other way.
 *
 * Names of 8 and 3 characters are the disc's; a longer one becomes ABCDE~nn with
 * the record's number. The long ones GEMDOS gets by cdfs_longname: Joliet's (a
 * second tree of directories, which is used if it is there), Rock Ridge's, or
 * the plain ones if they are long. UDF: not yet. */
#include <tos/disk.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/cdrom.h>

#define RESERVED 32
#define NSEEN    16384                  /* directory blocks, a power of 2 */
#define EMPTY    0xFFFFFFFFu
#define LAST     0x80000000u            /* of its directory */

static struct cdrom *cd, *drive;
static bool mounted;
static bool joliet;
static ULONG blocks, fatsz, root;       /* of the disc; sectors of the FAT; the root's block */
static ULONG seen[NSEEN], nseen;
static UBYTE block[2048] __attribute__((aligned(16))), work[2048];
static ULONG have = EMPTY;              /* what block[] is */

static UWORD le16(const UBYTE *p) { return (UWORD)(p[0] | p[1] << 8); }
static ULONG le32(const UBYTE *p) { return (ULONG)p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16 | (ULONG)p[3] << 24; }
static void put16(UBYTE *p, ULONG v) { p[0] = (UBYTE)v; p[1] = (UBYTE)(v >> 8); }
static void put32(UBYTE *p, ULONG v) { put16(p, v); put16(p + 2, v >> 16); }

static ULONG *slot(ULONG b)
{
	ULONG i = (b * 2654435761u) >> 18 & (NSEEN - 1);
	while (seen[i] != EMPTY && (seen[i] & ~LAST) != b)
		i = (i + 1) & (NSEEN - 1);
	return &seen[i];
}

static bool note(ULONG b, ULONG n)      /* a directory; false: no more room */
{
	if (nseen + n > NSEEN * 3 / 4)
		return false;
	for (ULONG i = 0; i < n; i++) {
		ULONG *s = slot(b + i);
		if (*s == EMPTY) {
			nseen++;
			if (mounted)            /* GEMDOS may have it from before, as it is on the disc: it reads ahead */
				disk_cd_stale(RESERVED + fatsz + (b + i) * 4, 4);
		}
		*s = (b + i) | (i == n - 1 ? LAST : 0);
	}
	return true;
}

static LONG get(ULONG b)
{
	if (have == b)
		return E_OK;
	have = EMPTY;
	LONG r = cd->read(cd, b, 1, block);
	if (r == E_OK)
		have = b;
	return r;
}

static ULONG clamp(ULONG len) { return (len + 2047) / 2048; }

static char volume[33];                         /* the disc's name */
static LONG mount(void)
{
	ULONG start = 0, size = 0;
	mounted = false;
	have = EMPTY;
	if (!cd)                                /* only an image was ever in it */
		return EDRVNR;
	LONG r = cd->open(cd, &start, &size);   /* the last session; the disc's blocks */
	if (r != E_OK)
		return r;
	ULONG first = 0, second = 0;
	for (ULONG i = 16; i < 32; i++) {
		if ((r = get(start + i)) != E_OK)
			return r;
		if (memcmp(block + 1, "CD001", 5) || block[0] == 255)
			break;
		if (block[0] == 1 && !first)
			first = start + i;
		if (block[0] == 2 && block[88] == '%' && block[89] == '/' && (block[90] == '@' || block[90] == 'C' || block[90] == 'E'))
			second = start + i;
	}
	if (!first)                             /* sound, or a file system unknown here */
		return EDRVNR;
	joliet = second != 0;
	if ((r = get(joliet ? second : first)) != E_OK)
		return r;
	if (le16(block + 128) != 2048)
		return EDRVNR;
	blocks = le32(block + 80);
	if (blocks < size)                      /* files of several sessions, and images that say too little */
		blocks = size;
	if (blocks < 32 || blocks > 0x0FFFFF00)
		return EDRVNR;
	fatsz = ((blocks + 2) * 4 + 511) / 512;
	int l = 0;
	for (int i = 0; i < 32; i++) {
		UBYTE c = joliet ? (i & 1 || block[40 + i] ? 0 : block[41 + i]) : block[40 + i];
		if (joliet && i & 1)
			continue;
		volume[l++] = (char)(c < 32 ? joliet && c == 0 ? ' ' : '_' : c);
	}
	while (l && volume[l - 1] == ' ')
		l--;
	volume[l] = 0;
	root = le32(block + 156 + 2);
	ULONG len = clamp(le32(block + 156 + 10));
	if (root >= blocks || !len || len > blocks - root)
		return EDRVNR;
	memset(seen, 0xFF, sizeof seen);
	nseen = 0;
	(void)note(root, len);
	return mounted = true, E_OK;
}

static ULONG total(void) { return RESERVED + fatsz + blocks * 4; }

/* 8.3, upper case, in 11 characters; n: the record's number, for long ones */
static void shorten(UBYTE *d, const UBYTE *s, int l, ULONG n)
{
	static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
	int dot = -1, k = 0;
	for (int i = 0; i < l; i++)
		if (s[i] == ';')
			l = i;
	while (l > 1 && s[l - 1] == '.')
		l--;
	for (int i = 0; i < l; i++)
		if (s[i] == '.')
			dot = i;
	int base = dot > 0 ? dot : l, ext = dot > 0 ? l - dot - 1 : 0;
	bool cut = base > 8 || ext > 3;
	memset(d, ' ', 11);
	for (int i = 0; i < base && k < (cut ? 5 : 8); i++) {
		UBYTE c = s[i];
		if (c >= 'a' && c <= 'z')
			c = (UBYTE)(c - 32);
		if (c == '.' || c == ' ') {
			cut = true;
			if (k > 5)
				k = 5;
			continue;
		}
		if (c < 33 || c == '"' || c == '*' || c == '+' || c == ',' || c == '/' || c == ':' || c == '<' || c == '=' ||
		    c == '>' || c == '?' || c == '[' || c == '\\' || c == ']' || c == '|')
			c = '_';
		d[k++] = c;
	}
	if (cut) {
		if (k > 5)
			k = 5;
		memset(d + k, ' ', (ULONG)(8 - k));
		d[k++] = '~';
		d[k++] = (UBYTE)digits[n / 36 % 36];
		d[k] = (UBYTE)digits[n % 36];
	}
	for (int i = 0; i < 3 && i < ext; i++) {
		UBYTE c = s[dot + 1 + i];
		d[8 + i] = c >= 'a' && c <= 'z' ? (UBYTE)(c - 32) : c <= 32 ? '_' : c;
	}
	if (d[0] == 0xE5)
		d[0] = 5;
}

/* A record's name in to (256 bytes), without its version; its length */
static int name_of(const UBYTE *r, char *to)
{
	int l = r[32], n = 0;
	const UBYTE *s = r + 33;
	if (joliet)
		for (int i = 0; i + 1 < l; i += 2) {
			UWORD c = (UWORD)(s[i] << 8 | s[i + 1]);
			to[n++] = (char)(c < 0x80 || (c >= 0xA0 && c < 0x100) ? c : '_');
		}
	else {
		/* Rock Ridge: NM fields in what follows the name */
		for (int at = 33 + l + !(l & 1); at + 5 <= r[0] && r[at + 2] >= 4 && at + r[at + 2] <= r[0]; at += r[at + 2])
			if (r[at] == 'N' && r[at + 1] == 'M' && !(r[at + 4] & 6))
				for (int k = 5; k < r[at + 2] && n < 255; k++)
					to[n++] = (char)r[at + k];
		if (n)
			return to[n] = 0, n;
		for (; n < l; n++)
			to[n] = (char)s[n];
	}
	for (int i = 0; i < n; i++)
		if (to[i] == ';')
			n = i;
	while (n > 1 && to[n - 1] == '.')
		n--;
	to[n] = 0;
	return n;
}

/* The long name of the entry at `off' in a sector of a directory, if it has one that is more than its short one */
bool cdfs_longname(ULONG s, UWORD off, char *to)
{
	if (!mounted || s < RESERVED + fatsz)
		return false;
	s -= RESERVED + fatsz;
	ULONG want = s % 4 * 16 + off / 32u, at = 0;
	if (*slot(s / 4) == EMPTY || get(s / 4) != E_OK)
		return false;
	for (ULONG n = 0; at + 34 <= 2048; n++) {
		const UBYTE *r = block + at;
		if (r[0] < 34 || at + r[0] > 2048 || r[32] + 33u > r[0])
			return false;
		if (n < want) {
			at += r[0];
			continue;
		}
		if (r[32] == 1 && r[33] < 2)
			return false;
		int l = name_of(r, to), dot = -1;
		bool plain = true;
		for (int i = 0; i < l; i++) {
			plain &= (UBYTE)to[i] > ' ' && !(to[i] >= 'a' && to[i] <= 'z') && !(to[i] == '.' && dot >= 0);
			if (to[i] == '.')
				dot = i;
		}
		/* (one that begins with a dot is not what shorten() makes of it) */
		return !(plain && (dot < 0 ? l <= 8 : dot > 0 && dot <= 8 && l - dot <= 4));
	}
	return false;
}

/* block[] holds the directory block b: work[] gets the same as a FAT directory */
static void convert(ULONG b, bool last)
{
	ULONG at = 0, n = 0;
	memset(work, 0, sizeof work);
	while (at + 34 <= 2048 && n < 64) {
		const UBYTE *r = block + at;
		ULONG len = r[0];
		if (!len)                               /* the rest of the block is empty */
			break;
		if (len < 34 || at + len > 2048 || r[32] + 33u > len)
			break;
		at += len;
		UBYTE *e = work + 32 * n;
		ULONG ext = le32(r + 2) + r[1], size = le32(r + 10);
		bool dir = r[25] & 2, dots = r[32] == 1 && r[33] < 2;
		e[0] = 0xE5;                            /* what is left out counts as deleted */
		n++;
		if (r[25] & 0x84 || r[26] || r[27])     /* continued or interleaved, or for another system */
			continue;
		if (dots) {
			if (b == root && n == 1 && !r[33] && volume[0]) {       /* the root has no "."; the name is there */
				memset(e, ' ', 11);
				for (int i = 0; i < 11 && volume[i]; i++)
					e[i] = (UBYTE)(volume[i] >= 'a' && volume[i] <= 'z' ? volume[i] - 32 : volume[i]);
				e[11] = 8;
				put16(e + 24, 0x21);
				continue;
			}
			if (b == root || (r[33] == 0 && n != 1))
				continue;
			memset(e, ' ', 11);
			e[0] = '.';
			if (r[33])
				e[1] = '.';
		} else {
			if (size && (ext >= blocks || clamp(size) > blocks - ext))
				continue;
			if (dir && (!size || !note(ext, clamp(size))))
				continue;
			if (joliet) {
				static char nm[256];
				int l = name_of(r, nm);
				shorten(e, (const UBYTE *)nm, l, (b * 64 + n) % 1296);
			} else
				shorten(e, r + 33, r[32], (b * 64 + n) % 1296);
		}
		e[11] = (UBYTE)(1 | (r[25] & 1 ? 2 : 0) | (dir ? 0x10 : 0));
		ULONG y = r[18] < 80 ? 80 : r[18], date = (y - 80) << 9 | (ULONG)(r[19] & 15) << 5 | (r[20] & 31);
		put16(e + 22, (ULONG)(r[21] & 31) << 11 | (ULONG)(r[22] & 63) << 5 | r[23] / 2u);
		put16(e + 24, date);
		put16(e + 16, date);
		put16(e + 18, date);
		ULONG c = !dir && !size ? 0 : dots && r[33] && ext == root ? 0 : ext + 2;
		put16(e + 26, c);
		put16(e + 20, c >> 16);
		if (!dir)
			put32(e + 28, size);
	}
	if (!last)                                      /* a 0 would end the directory here */
		for (; n < 64; n++)
			work[32 * n] = 0xE5;
}

static LONG sector(ULONG s, UBYTE *p)   /* one that is not simply the disc's */
{
	memset(p, 0, 512);
	if (s == 0 || s == 6) {
		static const UBYTE head[] = { 0xEB, 0x58, 0x90, 'T', 'O', 'S', 'X', '8', '6', 'C', 'D', 0, 2, 4, RESERVED, 0, 1, 0, 0, 0, 0, 0xF8 };
		memcpy(p, head, sizeof head);
		put32(p + 32, total());
		put32(p + 36, fatsz);
		put32(p + 44, root + 2);
		put16(p + 48, 1);
		put16(p + 50, 6);
		p[66] = 0x29;
		memcpy(p + 71, "CD         FAT32   ", 19);
		put16(p + 510, 0xAA55);
	} else if (s == 1) {
		put32(p, 0x41615252);
		put32(p + 484, 0x61417272);
		put32(p + 488, 0);                      /* nothing is free */
		put32(p + 492, 2);
		put16(p + 510, 0xAA55);
	} else if (s >= RESERVED && s < RESERVED + fatsz) {
		ULONG c = (s - RESERVED) * 128;
		for (int i = 0; i < 128; i++, c++) {
			ULONG v = c + 1;
			if (c < 2 || c >= blocks + 1)
				v = c == 0 ? 0x0FFFFFF8 : 0x0FFFFFFF;
			else if (nseen && (*slot(c - 2) & LAST) && *slot(c - 2) != EMPTY)
				v = 0x0FFFFFFF;
			put32(p + 4 * i, v);
		}
	}
	return E_OK;
}

static LONG cd_xfer(struct blkdev *d, ULONG s0, UWORD count0, void *buf)
{
	LONG r;
	ULONG s, known;
	UWORD count;
	UBYTE *p;
	(void)d;
	if (!mounted && (r = mount()) != E_OK)
		return r;
again:
	s = s0, count = count0, p = buf, known = nseen;
	while (count) {
		ULONG n = 1;
		if (s >= total())
			return ESECNF;
		if (s < RESERVED + fatsz) {
			if ((r = sector(s, p)) != E_OK)
				return r;
		} else {
			ULONG at = s - RESERVED - fatsz, b = at / 4, i = at % 4;
			ULONG e = *slot(b);
			if (e != EMPTY) {                       /* a directory */
				if ((r = get(b)) != E_OK)
					return r;
				convert(b, e & LAST);
				memcpy(p, work + 512 * i, 512);
			} else if (!i && count >= 4) {          /* whole blocks, as many as there are up to a directory */
				for (n = 1; n < count / 4u && n < 32 && *slot(b + n) == EMPTY; n++)
					;
				if ((r = cd->read(cd, b, n, p)) != E_OK)
					return r;
				n *= 4;
			} else {
				if ((r = get(b)) != E_OK)
					return r;
				memcpy(p, block + 512 * i, 512);
			}
		}
		s += n;
		p += 512 * n;
		count = (UWORD)(count - n);
	}
	if (known != nseen && count0 > 1)       /* a folder turned up: perhaps in what is already done */
		goto again;
	return E_OK;
}

static LONG cd_write(struct blkdev *d, ULONG s, UWORD n, const void *p)
{
	(void)d; (void)s; (void)n; (void)p;
	return -13;                             /* EWRPRO */
}

static struct blkdev dev = { "cd0", 0, cd_xfer, cd_write, NULL };
static bool other;                      /* another disc, and GEMDOS doesn't know */

struct blkdev *cdfs_init(struct cdrom *c)
{
	cd = drive = c;
	other = true;
	return &dev;
}

struct cdrom *cdfs_drive(void) { return cd; }
const char *cdfs_volume(void) { return mounted || mount() == E_OK ? volume : NULL; }

void cdfs_insert(struct cdrom *image)
{
	cd = image ? image : drive;
	other = true;
	mounted = false;
}

bool cdfs_changed(void)
{
	if (cd && cd->changed(cd)) {
		other = true;
		mounted = false;
	}
	return other;
}

/* GEMDOS logs the disc in: how large is it? */
LONG cdfs_login(ULONG *sectors)
{
	LONG r;
	(void)cdfs_changed();
	if (!mounted && (r = mount()) != E_OK)
		return r;
	other = false;
	*sectors = dev.sectors = total();
	return E_OK;
}
