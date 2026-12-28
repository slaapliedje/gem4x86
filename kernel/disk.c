/* Built-in hard disk driver: MBR partitions on registered units become drives
 * C: onwards. Getbpb makes the Atari's BPB from the PC's boot sector, for any
 * number of reserved sectors, with one FAT too.
 *
 * Records: like AHDI, a partition with more than 32767 sectors gets logical
 * records of 2^k sectors, up to 8192 bytes, as long as the FAT, root directory
 * and clusters stay aligned. GEMDOS's record numbers are 32 bits (FAT16 to 2 GB).
 *
 * FAT32 partitions have no BPB: GEMDOS logs them in itself and does their I/O
 * with XHDI calls. Those come here (xhdi_*, from xhcall in gemdos/glue.c).
 *
 * A stick without partitions, its file system at sector 0, is one drive. The
 * boot word bootid=XXXXXXXX (tools/mkboot.py) names the disk TOS was started
 * from by the id in its first sector: that one comes first, as C:.
 *
 * Floppies are A: and B:. A changed disk is reported by Mediach and by Rwabs
 * (E_CHNG) until Getbpb has read the new one's boot sector.
 *
 * Not yet: extended partitions, AHDI root sectors (GEM/BGM
 * partitions). */
#include <tos/disk.h>
#include <tos/cdrom.h>
#include <tos/bios.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/arch.h>

struct drive {
	struct blkdev *unit;
	ULONG start, size;                  /* in sectors, from the unit's LBA 0 */
	UBYTE type;                         /* MBR partition type */
	bool bpb_ok;
	UBYTE shift;                        /* log2(sectors per record) */
};

static struct blkdev *units[NUNITS];
static int nunits;
static struct drive drives[NDRIVES];
/* programs read what Getbpb returns: arch/pc/linker.ld */
static struct bpb bpbs[NDRIVES] __attribute__((section(".udata")));
static ULONG drvbits;
static UBYTE secbuf[512] __attribute__((aligned(16)));

/* etv_critic: the default handler hands the error back; the AES
 * replaces it with its alert. CRITICAL_RETRY asks for a retry. */
static LONG critic(LONG err, WORD dev)
{
	LONG (*h)(WORD, WORD) = (LONG (*)(WORD, WORD))sv.etv[ETV_CRITIC];
	return h ? h((WORD)err, dev) : err;
}

static UWORD le16(const UBYTE *p) { return (UWORD)(p[0] | p[1] << 8); }
static ULONG le32(const UBYTE *p) { return (ULONG)p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16 | (ULONG)p[3] << 24; }

static void (*flushers[4])(void);
static ULONG dirty_at, dirty_from;
static volatile bool dirty;

void disk_flusher(void (*flush)(void))
{
	for (int i = 0; i < 4; i++)
		if (!flushers[i] || flushers[i] == flush) {
			flushers[i] = flush;
			return;
		}
}

void disk_flush_now(void)
{
	if (!dirty)
		return;
	dirty = false;
	for (int i = 0; i < 4 && flushers[i]; i++)
		flushers[i]();
}

void disk_dirty(void)
{
	dirty_at = sv.hz_200;
	if (!dirty)
		dirty_from = dirty_at;
	dirty = true;
	if (dirty_at - dirty_from > 2 * 200)
		disk_flush_now();
}

void disk_quiet(void)
{
	if (dirty && sv.hz_200 - dirty_at > 100)
		disk_flush_now();
}

void disk_register(struct blkdev *d)
{
	if (nunits < NUNITS)
		units[nunits++] = d;
}

void flop_register(int u, struct blkdev *d)
{
	drives[u] = (struct drive){ d, 0, 2880, 0x01, false, 0 };
	drvbits |= 1ul << u;
	sv.nflops++;
}

static int cddev;                       /* the CD's letter and unit; 0: none */
static int cdunit;

/* A CD drive: its file system pretends to be a FAT32 disk (cdfs.c). */
void cd_register(struct cdrom *c)
{
	if (!cddev && nunits < NUNITS) {
		cddev = -1;
		cdunit = nunits;
		units[nunits++] = cdfs_init(c);
	}
}

extern void fs_stale(short drv, ULONG sector, ULONG n) __attribute__((weak));   /* bdos/fat.c */
void disk_cd_stale(ULONG sector, ULONG n)
{
	if (cddev > 0 && fs_stale)
		fs_stale((short)cddev, sector, n);
}

/* A machine without a CD drive gets one for its first image. */
int cd_letter(bool make)
{
	if (cddev <= 0 && make && nunits < NUNITS) {
		int next = 2;
		while (next < NDRIVES && (drvbits & 1ul << next))
			next++;
		if (next == NDRIVES)
			return 0;
		cdunit = nunits;
		units[nunits++] = cdfs_init(NULL);
		cddev = next;
		drives[next] = (struct drive){ units[cdunit], 0, 0, 0x0C, false, 0 };
		drvbits |= 1ul << next;
		sv.drvbits |= 1ul << next;
	}
	return cddev > 0 ? cddev : 0;
}

struct blkdev *disk_unit(int major) { return major >= 2 && major < nunits + 2 ? units[major - 2] : NULL; }

static bool changed(WORD dev) {
	if (dev && dev == cddev)
		return cdfs_changed();
	return dev >= 0 && dev < 2 && drives[dev].unit && flop_changed && flop_changed(dev);
}

static bool fat32_type(UBYTE t) { return t == 0x0B || t == 0x0C; }

static bool fat_type(UBYTE t)
{
	return fat32_type(t) || t == 0x01 || t == 0x04 || t == 0x06 || t == 0x0E;   /* FAT12, FAT16 <32M, FAT16, FAT16 LBA */
}

static bool boot_sector(const UBYTE *s, UBYTE *type)     /* a FAT file system's? */
{
	if ((s[0] != 0xEB && s[0] != 0xE9) || le16(s + 0x0B) != 512 || !s[0x0D] || (s[0x0D] & (s[0x0D] - 1)) ||
	    !le16(s + 0x0E) || (s[0x10] != 1 && s[0x10] != 2) || (!le16(s + 0x16) && !le32(s + 0x24)))
		return false;
	*type = le16(s + 0x16) ? 0x06 : 0x0C;
	return true;
}

static void boot_disk_first(void)
{
	const char *w = arch_cmdline();
	ULONG id = 0;
	while (*w && memcmp(w, "bootid=", 7))
		w++;
	if (!*w)
		return;
	for (w += 7; (*w >= '0' && *w <= '9') || (*w >= 'a' && *w <= 'f'); w++)
		id = id << 4 | (ULONG)(*w <= '9' ? *w - '0' : *w - 'a' + 10);
	for (int u = 0; u < nunits; u++) {
		struct blkdev *d = units[u];
		if ((cddev && u == cdunit) || d->read(d, 0, 1, secbuf) < 0 || le32(secbuf + 0x1B8) != id)
			continue;
		if (cddev && cdunit < u)
			cdunit++;
		for (; u; u--)
			units[u] = units[u - 1];
		units[0] = d;
		return;
	}
	kprintf("the disk TOS was started from (id %08lx) is not there\n", id);
}

void disk_init(void)
{
	int next = 2;                       /* C: */

	boot_disk_first();
	for (int u = 0; u < nunits; u++) {
		struct blkdev *d = units[u];
		UBYTE whole;
		if (cddev && u == cdunit)
			continue;
		if (d->read(d, 0, 1, secbuf) < 0 || secbuf[510] != 0x55 || secbuf[511] != 0xAA)
			continue;
		if (next < NDRIVES && boot_sector(secbuf, &whole)) {
			drives[next] = (struct drive){ d, 0, d->sectors, whole, false, 0 };
			kprintf("drive %c: %s, no partitions, %lu sectors\n", 'A' + next, d->name, d->sectors);
			drvbits |= 1ul << next++;
			continue;
		}
		for (int i = 0; i < 4 && next < NDRIVES; i++) {
			const UBYTE *e = secbuf + 0x1BE + i * 16;
			UBYTE type = e[4];
			ULONG start = le32(e + 8), size = le32(e + 12);
			static UBYTE first[512] __attribute__((aligned(16)));
			if (!fat_type(type) || !size || start + size > d->sectors)
				continue;
			UBYTE real;                     /* sticks are often marked FAT32 and formatted FAT16 */
			if (d->read(d, start, 1, first) >= 0 && boot_sector(first, &real) && fat32_type(real) != fat32_type(type))
				type = real;
			drives[next] = (struct drive){ d, start, size, type, false, 0 };
			kprintf("drive %c: %s partition %d, type %02x, %lu sectors at %lu\n",
				'A' + next, d->name, i + 1, type, size, start);
			drvbits |= 1ul << next;
			next++;
		}
	}
	if (cddev && next < NDRIVES) {          /* after the disks, whatever is in it */
		cddev = next;
		drives[next] = (struct drive){ units[cdunit], 0, 0, 0x0C, false, 0 };
		kprintf("drive %c: CD or DVD\n", 'A' + next);
		drvbits |= 1ul << next;
	}
	sv.drvbits = drvbits;
}

/* Transfer in pieces the unit's UWORD count can hold. */
extern bool arch_moved(const void *b, ULONG n) __attribute__((weak));   /* arch/pc/mmu.c */

/* reads: commands, sectors, 200ths of a second; writes: the same. For the remote link (tools/) */
extern ULONG disk_stats[6];
ULONG disk_stats[6];

static LONG unit_xfer1(struct blkdev *u, bool write, ULONG lba, ULONG count, void *buf)
{
	UBYTE *p = buf;
	while (count) {
		UWORD n = count > 0x4000 ? 0x4000 : (UWORD)count;
		ULONG t0 = sv.hz_200;
		LONG r = write ? u->write(u, lba, n, p) : u->read(u, lba, n, p);
		disk_stats[write ? 3 : 0]++, disk_stats[write ? 4 : 1] += n, disk_stats[write ? 5 : 2] += sv.hz_200 - t0;
		if (r < 0)
			return r;
		lba += n;
		count -= n;
		p += (ULONG)n * 512;
	}
	return E_OK;
}

static LONG unit_xfer(struct blkdev *u, bool write, ULONG lba, ULONG count, void *buf)
{
	static UBYTE own[4096] __attribute__((aligned(4096)));
	if (!arch_moved || !arch_moved(buf, count * 512))
		return unit_xfer1(u, write, lba, count, buf);
	for (UBYTE *b = buf; count;) {          /* a page at a time: a device can't write there itself */
		ULONG n = count < 8 ? count : 8;
		if (write)
			memcpy(own, b, n * 512);
		LONG r = unit_xfer1(u, write, lba, n, own);
		if (r < 0)
			return r;
		if (!write)
			memcpy(b, own, n * 512);
		b += n * 512;
		lba += n;
		count -= n;
	}
	return 0;
}

static LONG unit_io(struct drive *dr, bool write, ULONG lba, ULONG count, void *buf, WORD dev)
{
	LONG r;
	do {
		r = unit_xfer(dr->unit, write, lba, count, buf);
		if (r < 0)
			r = critic(r, dev);
	} while (r == CRITICAL_RETRY);
	return r;
}

/* Getbpb: read the partition's boot sector and build the BPB from the DOS one. */
static LONG default_getbpb(WORD dev)
{
	if ((UWORD)dev >= NDRIVES || !drives[dev].unit || fat32_type(drives[dev].type))
		return 0;
	struct drive *dr = &drives[dev];
	dr->shift = 0;
	bool other = changed(dev);
	if (unit_io(dr, false, dr->start, 1, secbuf, dev) < 0)
		return 0;
	if (dev < 2) {
		if (other)
			flop_seen(dev);
		dr->size = dr->unit->sectors;
	}

	UWORD bps = le16(secbuf + 0x0B);
	UBYTE spc = secbuf[0x0D];
	UWORD reserved = le16(secbuf + 0x0E);
	UBYTE nfats = secbuf[0x10];
	UWORD ndirs = le16(secbuf + 0x11);
	ULONG nsects = le16(secbuf + 0x13);
	UWORD spf = le16(secbuf + 0x16);
	if (!nsects)
		nsects = le32(secbuf + 0x20);
	if (!reserved)                          /* old ST floppies */
		reserved = 1;
	if (bps != 512 || !spc || !spf)    /* records are 512 bytes here */
		return 0;
	if (nsects > dr->size)
		nsects = dr->size;

	/* All in 512-byte sectors first. */
	ULONG rootsecs = (((ULONG)ndirs << 5) + bps - 1) / bps;
	ULONG fatrec = reserved + (nfats >= 2 ? spf : 0u);   /* the last FAT; GEMDOS writes the one before too */
	ULONG datrec = reserved + (ULONG)(nfats ? nfats : 2) * spf + rootsecs;
	if (datrec >= nsects)
		return 0;

	/* Logical records: double until the record count fits a positive WORD. */
	UBYTE k = 0;
	while ((nsects >> k) > 32767 && k < 4) {
		ULONG m = (2ul << k) - 1;           /* the next size must divide all of these */
		if ((spc & m) || (reserved & m) || (spf & m) || (rootsecs & m))
			break;
		k++;
	}
	if ((datrec >> k) > 0xFFFF)
		return 0;                           /* the BPB can't say where the data starts */
	dr->shift = k;

	struct bpb *p = &bpbs[dev];
	p->recsiz = (UWORD)(bps << k);
	p->clsiz = (UWORD)(spc >> k);
	p->clsizb = (UWORD)(bps * spc);
	p->fsiz = (UWORD)(spf >> k);
	p->rdlen = (UWORD)(rootsecs >> k);
	p->fatrec = (UWORD)(fatrec >> k);
	p->datrec = (UWORD)(datrec >> k);
	ULONG numcl = (nsects - datrec) / spc;
	p->numcl = (UWORD)(numcl > 0xFFFF ? 0xFFFF : numcl);
	p->b_flags = 0;
	if (nfats < 2)
		p->b_flags |= 2;
	if (numcl >= 4085)                  /* MS-DOS's rule for a 16-bit FAT */
		p->b_flags |= 1;
	dr->bpb_ok = true;
	return (LONG)(uintptr_t)p;
}

static LONG default_rwabs(WORD mode, void *buf, WORD count, WORD recno, WORD dev, LONG lrecno)
{
	ULONG rec = recno == -1 ? (ULONG)lrecno : (UWORD)recno;
	ULONG n = (UWORD)count;                 /* GEMDOS passes up to 65535 records */
	if (!n)
		return E_OK;

	if (mode & RW_NOTRANSLATE) {        /* physical: dev 2.. are the units */
		int u = dev - 2;
		if (u < 0 || u >= nunits)
			return EUNDEV;
		struct blkdev *d = units[u];
		if (rec + n > d->sectors)
			return ESECNF;
		LONG r = unit_xfer(d, mode & RW_WRITE, rec, n, buf);
		return r < 0 ? r : E_OK;
	}
	if ((UWORD)dev >= NDRIVES || !drives[dev].unit)
		return EUNDEV;
	struct drive *dr = &drives[dev];
	if (!(mode & RW_NOMEDIACH) && changed(dev))
		return E_CHNG;
	rec <<= dr->shift;
	n <<= dr->shift;
	if (rec + n > dr->size)
		return ESECNF;
	LONG r = unit_io(dr, mode & RW_WRITE, dr->start + rec, n, buf, dev);
	return r < 0 ? r : E_OK;
}

/* What GEMDOS asks of an XHDI driver for its FAT32 drives. The major number
 * is the unit's, 2 for the first. */
LONG xhdi_partition(int dev, UWORD *major, ULONG *start, ULONG *size, UBYTE *type)
{
	if (dev < 0 || dev >= NDRIVES || !drives[dev].unit)
		return EUNDEV;
	if (dev && dev == cddev) {
		LONG r = cdfs_login(&drives[dev].size);
		if (r != E_OK)
			return r;
	}
	for (int u = 0; u < nunits; u++)
		if (units[u] == drives[dev].unit)
			*major = (UWORD)(u + 2);
	*start = drives[dev].start;
	*size = drives[dev].size;
	*type = drives[dev].type;
	return E_OK;
}

LONG xhdi_rw(int major, bool write, ULONG sector, ULONG count, void *buf)
{
	int u = major - 2;
	if (u < 0 || u >= nunits)
		return EUNDEV;
	if (cddev > 0 && u == cdunit && cdfs_changed())
		return E_CHNG;
	if (sector >= units[u]->sectors || count > units[u]->sectors - sector)
		return ESECNF;
	LONG r = unit_xfer(units[u], write, sector, count, buf);
	return r < 0 ? r : E_OK;
}

/* For our own GEMDOS (bdos/fat.c), which reads the file systems itself: sectors of a drive. A drive that a program
 * has added (hdv_bpb) is asked for with its records, if they are sectors. */
static const struct bpb *foreign(WORD dev)
{
	return (UWORD)dev < 32 && ((UWORD)dev >= NDRIVES || !drives[dev].unit) && (sv.drvbits >> dev & 1) ?
	       (const struct bpb *)(uintptr_t)b_getbpb(dev) : NULL;
}

LONG disk_login(WORD dev, ULONG *sectors)
{
	if ((UWORD)dev >= NDRIVES || !drives[dev].unit) {
		const struct bpb *p = foreign(dev);
		if (!p || p->recsiz != 512)
			return EDRIVE;
		*sectors = p->datrec + (ULONG)p->numcl * p->clsiz;
		return E_OK;
	}
	struct drive *dr = &drives[dev];
	if (dev == cddev) {
		LONG r = cdfs_login(&dr->size);
		if (r != E_OK)
			return r;
	} else if (dev < 2) {
		bool other = changed(dev);
		LONG r = unit_io(dr, false, 0, 1, secbuf, dev);
		if (r < 0)
			return r;
		if (other)
			flop_seen(dev);
		dr->size = dr->unit->sectors;
	}
	*sectors = dr->size;
	return E_OK;
}

LONG disk_io(WORD dev, bool write, ULONG sector, ULONG n, void *buf)
{
	if ((UWORD)dev >= NDRIVES || !drives[dev].unit)
		return b_rwabs(write, buf, (WORD)n, -1, dev, (LONG)sector);
	struct drive *dr = &drives[dev];
	if (changed(dev))
		return E_CHNG;
	if (sector >= dr->size || n > dr->size - sector)
		return ESECNF;
	/* a CD that can't be written is no disk error */
	LONG r = dev == cddev ? unit_xfer(dr->unit, write, sector, n, buf) : unit_io(dr, write, dr->start + sector, n, buf, dev);
	return r < 0 ? r : E_OK;
}

int disk_longname(WORD dev, ULONG sector, UWORD off, char *to);
int disk_longname(WORD dev, ULONG sector, UWORD off, char *to)  /* for bdos/: names no FAT directory has */
{
	return (UWORD)dev < NDRIVES && dev == cddev && cdfs_longname(sector, off, to);
}

static LONG default_mediach(WORD dev)
{
	return changed(dev) ? 2 : 0;        /* fixed disks never change */
}

/* The hooks a driver may chain, as hdv_bpb/hdv_rw/hdv_mediach (0x472..). */
LONG (*hdv_bpb)(WORD) = default_getbpb;
LONG (*hdv_rw)(WORD, void *, WORD, WORD, WORD, LONG) = default_rwabs;
LONG (*hdv_mediach)(WORD) = default_mediach;

LONG b_getbpb(WORD dev) { return hdv_bpb(dev); }
LONG b_rwabs(WORD mode, void *buf, WORD count, WORD recno, WORD dev, LONG lrecno) { return hdv_rw(mode, buf, count, recno, dev, lrecno); }
LONG b_mediach(WORD dev) { return hdv_mediach(dev); }
LONG b_drvmap(void) { return (LONG)sv.drvbits; }
