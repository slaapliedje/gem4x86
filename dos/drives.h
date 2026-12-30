/* Drives of the DOS side: a letter can stand for a folder (as DOSBox's "mount c .." does), and DOS's current drive and
 * directories are kept apart from GEMDOS's then. Who includes this gets GEMDOS's calls with DOS's paths. */
#ifndef DRIVES_H
#define DRIVES_H
int drv_map(int d, const char *folder);                 /* d: 0 is A:. The folder is GEMDOS's: "E:\GOG\GAME", or "F:". 1, or 0: it isn't there */
int drv_dos(int d);                                     /* the letter that stands for a whole GEMDOS drive, or that itself */
const char *drv_real(const char *p);                    /* a DOS path for GEMDOS; good until the call after the next */
long drv_setdrv(int d);
int drv_getdrv(void);
long drv_drives(void);
long drv_setpath(const char *p);
long drv_getpath(char *b, int d);                       /* d: 0 the current one, 1 is A: */
int drv_free(int d);                                    /* the drive to ask for Dfree */
#ifndef DRIVES_C
#undef Fopen
#undef Fcreate
#undef Fdelete
#undef Frename
#undef Fattrib
#undef Fsfirst
#undef Dcreate
#undef Ddelete
#undef Dsetdrv
#undef Dgetdrv
#undef Drvmap
#undef Dsetpath
#undef Dgetpath
#undef Dfree
#define GD(n, ...) __x86_trap1(n, __VA_ARGS__)
#define Fopen(p, m)      GD(0x3DL, drv_real(p), (long)(m))
#define Fcreate(p, a)    GD(0x3CL, drv_real(p), (long)(a))
#define Fdelete(p)       GD(0x41L, drv_real(p))
#define Frename(z, p, q) GD(0x56L, 0L, drv_real(p), drv_real(q))
#define Fattrib(p, w, a) GD(0x43L, drv_real(p), (long)(w), (long)(a))
#define Fsfirst(p, a)    GD(0x4EL, drv_real(p), (long)(a))
#define Dcreate(p)       GD(0x39L, drv_real(p))
#define Ddelete(p)       GD(0x3AL, drv_real(p))
#define Dfree(b, d)      GD(0x36L, b, (long)drv_free(d))
#define Dsetdrv(d)       drv_setdrv(d)
#define Dgetdrv()        drv_getdrv()
#define Drvmap()         drv_drives()
#define Dsetpath(p)      drv_setpath(p)
#define Dgetpath(b, d)   drv_getpath(b, d)
#endif
#endif
