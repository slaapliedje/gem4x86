/* MiNT files inside the kernel: ufs.c, and sockets.c, whose sockets are such files. */
#ifndef UFS_H
#define UFS_H

struct filesys;
struct devdrv;
typedef struct f_cookie {
	struct filesys *fs;
	unsigned short dev, aux;
	long index;
} fcookie;

typedef struct fileptr {
	short links;                    /* copies of this descriptor */
	unsigned short flags;           /* open mode and other flags */
	long pos;
	long devinfo;                   /* the driver's */
	fcookie fc;
	struct devdrv *dev;
	struct fileptr *next;
} FILEPTR;

typedef struct devdrv {
	long (*open)(FILEPTR *f);
	long (*write)(FILEPTR *f, char *buf, long bytes);
	long (*read)(FILEPTR *f, char *buf, long bytes);
	long (*lseek)(FILEPTR *f, long where, short whence);
	long (*ioctl)(FILEPTR *f, short mode, void *buf);
	long (*datime)(FILEPTR *f, short *timeptr, short rwflag);
	long (*close)(FILEPTR *f, short pid);
	long (*select)(FILEPTR *f, long proc, short mode);
	void (*unselect)(FILEPTR *f, long proc, short mode);
	long reserved[3];
} DEVDRV;

long ufs_file(DEVDRV *drv, long devinfo, int mode);     /* a handle, or an error */
FILEPTR *ufs_handle(int h);                             /* NULL: no driver's file */
long sock_call(uint fn, long *a);                       /* sockets.c: 0x160 to 0x16E */
long pkill(int pid, int sig);                           /* proc.c */

#endif
