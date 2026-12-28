/* Block devices, partitions and the BIOS disk calls (Rwabs, Getbpb, Mediach,
 * Drvmap). On the Atari a hard disk driver (AHDI) hooks hdv_bpb/hdv_rw/
 * hdv_mediach; gem4x86 has the driver built in and keeps the hooks. */
#ifndef TOS_DISK_H
#define TOS_DISK_H

#include <tos/types.h>

/* BIOS Parameter Block: the documented ABI is nine WORDs. (GEMDOS's own
 * struct uses `uint`, which is 32 bits here; B2 makes it UWORD.) */
struct bpb {
	UWORD recsiz;       /* bytes per record */
	UWORD clsiz;        /* records per cluster */
	UWORD clsizb;       /* bytes per cluster */
	UWORD rdlen;        /* root directory length in records */
	UWORD fsiz;         /* FAT size in records */
	UWORD fatrec;       /* first record of the last FAT */
	UWORD datrec;       /* first data record */
	UWORD numcl;        /* data clusters */
	UWORD b_flags;      /* bit 0: 16-bit FAT; bit 1: only one FAT */
};

/* A physical unit, registered by a back end. */
struct blkdev {
	const char *name;
	ULONG sectors;                      /* 512-byte sectors */
	LONG (*read)(struct blkdev *d, ULONG lba, UWORD count, void *buf);
	LONG (*write)(struct blkdev *d, ULONG lba, UWORD count, const void *buf);
	void *priv;
};

#define NDRIVES 26
#define NUNITS  8

/* Rwabs mode bits */
#define RW_WRITE        1
#define RW_NOMEDIACH    2
#define RW_NORETRIES    4
#define RW_NOTRANSLATE  8

/* BIOS error codes */
#define E_OK      0
#define ERROR    -1
#define EDRVNR   -2     /* drive not ready */
#define EUNDEV  -15     /* unknown device */
#define ESECNF   -8     /* sector not found */
#define EREADF  -11
#define EWRITF  -10
#define EBADSF   -16    /* bad sectors */
#define E_CHNG   -14    /* media changed */
#define CRITICAL_RETRY 0x00010000L

/* floppies: A: and B:, with disks that change (arch/pc/fdc.c; none elsewhere) */
void flop_register(int u, struct blkdev *d);
bool flop_changed(int u) __attribute__((weak));         /* since flop_seen */
void flop_seen(int u) __attribute__((weak));
bool flop_xbios(const LONG *a, LONG *r) __attribute__((weak));

/* Disks with a write cache are told to empty it not after each write (5 ms on a
 * CompactFlash card, however little was written) but when they have been quiet
 * for half a second, after two seconds of writing at the latest, and before a
 * restart. A driver calls disk_dirty after a write; its flush does it, unless a
 * command is under way (now: from an interrupt, perhaps, before a restart). */
void disk_flusher(void (*flush)(void));
void disk_dirty(void);
void disk_quiet(void);                  /* from the idle loop */
void disk_flush_now(void);

void disk_register(struct blkdev *d);   /* back ends: add a unit */
void disk_init(void);                   /* scan partitions, assign C: onwards */

LONG b_rwabs(WORD mode, void *buf, WORD count, WORD recno, WORD dev, LONG lrecno);
LONG b_getbpb(WORD dev);
LONG b_mediach(WORD dev);
LONG b_drvmap(void);
LONG xhdi_partition(int dev, UWORD *major, ULONG *start, ULONG *size, UBYTE *type);
LONG xhdi_rw(int major, bool write, ULONG sector, ULONG count, void *buf);
LONG disk_login(WORD dev, ULONG *sectors);              /* for bdos/: a drive's size, once its disk has been looked at */
LONG disk_io(WORD dev, bool write, ULONG sector, ULONG n, void *buf);
#define EDRIVE -46

#endif
