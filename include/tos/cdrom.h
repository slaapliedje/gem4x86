/* A CD or DVD drive, and the file system on its discs (kernel/cdfs.c). */
#ifndef TOS_CDROM_H
#define TOS_CDROM_H
#include <tos/types.h>
#include <tos/disk.h>

struct cdtoc;
struct cdpacket;
struct cdrom {
	LONG (*open)(struct cdrom *c, ULONG *session, ULONG *blocks);   /* wait for a disc: where its last session starts, its size */
	LONG (*read)(struct cdrom *c, ULONG block, ULONG n, void *buf); /* of 2048 bytes */
	bool (*changed)(struct cdrom *c);                               /* another disc since the last question? */
	LONG (*toc)(struct cdrom *c, struct cdtoc *t);                  /* tracks */
	LONG (*sound)(struct cdrom *c, ULONG block, ULONG n, void *buf);        /* of 2352 bytes */
	LONG (*packet)(struct cdrom *c, struct cdpacket *p);                    /* a real drive's */
};

void cd_register(struct cdrom *c);              /* disk.c: a letter after the disks' */
int cd_letter(bool make);                       /* disk.c: its drive, 2 = C:; 0: none, unless one is made */
struct blkdev *disk_unit(int major);
struct blkdev *cdfs_init(struct cdrom *c);
void cdfs_insert(struct cdrom *image);          /* in the drive's place; NULL: the drive again */
LONG cdimage_xbios(LONG op, const char *path);  /* cdimage.c */
LONG cdaudio_xbios(LONG op, ULONG a, ULONG b, ULONG c);
struct cdrom *cdfs_drive(void);
const char *cdfs_volume(void);          /* the name of the disc that is in, or NULL */                 /* the drive or the image in its place */
bool cdfs_changed(void);
void disk_cd_stale(ULONG sector, ULONG n);        /* kernel/disk.c: these sectors read differently now */
LONG cdfs_login(ULONG *sectors);
bool cdfs_longname(ULONG sector, UWORD off, char *to);
#endif
