/* gem4x86's own GEMDOS: what its files, and gemdos/ (processes, U:\, sockets), share.
 *
 * Written for gem4x86 from the published interface (the Atari Compendium), Microsoft's description of the FAT file
 * system, and, for how calls behave in the odd cases, EmuTOS (GPL). None of Atari's code is in it.
 *
 * `long' is 32 bits in both kernels (i386 and x32), and so is a pointer. */
#ifndef BDOS_FS_H
#define BDOS_FS_H

typedef unsigned char  uchar;
typedef unsigned short uint;            /* a WORD of the interface */
typedef unsigned long  ulong;
typedef long jmp_buf[16];               /* gemdos/gate.S, gate64.S */
int gd_setjmp(jmp_buf b) __attribute__((returns_twice));
#ifdef HOSTED
#define GONE                            /* the address checker would look for a stack that it doesn't know */
#else
#define GONE __attribute__((noreturn))
#endif
void gd_longjmp(jmp_buf b, long r) GONE;

/* ---- errors ---------------------------------------------------------------------- */

#define ERROR   -1L
#define EWRPRO  -13L
#define E_CHNG  -14L
#define EINVFN  -32L
#define EFILNF  -33L
#define EPTHNF  -34L
#define ENHNDL  -35L
#define EACCDN  -36L
#define EIHNDL  -37L
#define ENSMEM  -39L
#define EIMBA   -40L
#define EDRIVE  -46L
#define ENSAME  -48L
#define ENMFIL  -49L
#define ERANGE  -64L
#define EINTRN  -65L
#define EPLFMT  -66L
#define EGSBF   -67L

/* ---- memory (mem.c) ---------------------------------------------------------------- */

typedef struct md MD;
typedef struct pd PD;
struct md { MD *m_link; char *m_start; long m_length; PD *m_own; };     /* as the BIOS's Getmpb has it */
typedef struct { MD *mp_mfl, *mp_mal, *mp_rover; } MPB;
extern MPB pmd;                         /* free blocks, by address; and those in use */

void gd_meminit(void);
long xmalloc(long n);                   /* -1: the largest there is */
long xmfree(void *p);
long xmshrink(void *p, long n);
void xmchown(void *p, PD *owner);
void mem_release(PD *owner);            /* all it has */
void mem_keep(PD *owner);               /* Ptermres: nobody's from now on, and never free */

/* ---- files (fat.c) ------------------------------------------------------------------- */

#define NUMSTD   6                      /* handles 0 to 5: con, con, aux, prn, con, con */
#define OPNFILES 256                    /* handles a process can have */
#define NDRV     26

typedef struct vol VOL;
typedef struct dfd {                    /* a file that is open, once however often it is */
	int refs;
	VOL *vol;
	uint gen;                       /* the volume's, when it was opened: another disk since then? */
	ulong start;                    /* its first cluster */
	ulong dfd_fileln;
	ulong sec;                      /* its directory entry: the sector, and where in it */
	uint off;
	uint time, date;
	uchar attr, dirty;              /* the entry must be written */
} DFD;
typedef struct ofd {                    /* an open descriptor: Fdup's copies and a child's share it */
	DFD *o_dfd;
	ulong o_bytnum;                 /* where it reads */
	int refs, mode;                 /* 0 reads, 1 writes, 2 both */
	ulong ci, cl;                   /* the cluster number ci of the file is cl; cl 0: not known */
} OFD;

/* A handle on a device of the BIOS is a small number in place of the pointer. */
#define ofdtty(dev)   ((OFD *)(long)((dev) + 1))
#define ofdisatty(o)  ((ulong)(o) - 1 < 0xFFFF)
#define ofddevno(o)   ((ulong)(o) - 1)

typedef struct {                        /* Fsfirst's, 44 bytes */
	char dta_sname[21];             /* ours, or ufs.c's */
	uchar fattrib;
	uint ftime, fdate;
	ulong flength;
	char fname[14];
} __attribute__((packed, aligned(2))) DTA;

void fs_init(void);
void fs_retry(long err);                /* a disk has changed: what is known of it goes */
void fs_sync(void);
_Bool fs_due(void);                     /* something has waited to be written for a second: */
void fs_late(void);
void gd_late(void);                     /* dos.c: so do it, if GEMDOS is free */
void fail(long err) GONE;  /* out of the call, with an error */

long f_open(const char *path, int mode, OFD **o);
long f_create(const char *path, int attr, OFD **o);
long f_readwrite(OFD *o, int write, ulong n, void *buf);
long f_seek(OFD *o, long where, int how);
long f_cut(OFD *o, ulong len);
void f_let_go(OFD *o);                  /* the same outside of a call, when a program ends: its disk may be gone (dos.c) */
long f_drop(OFD *o);                    /* one reference */
long f_delete(const char *path);
long f_rename(const char *from, const char *to);
long f_attrib(const char *path, int set, int attr);
long f_datime(OFD *o, uint *t, int set);
long f_first(const char *path, int attr);
long f_next(void);
long f_xattr(const char *path, uint *x);
long d_opendir(const char *path, int flag);
long d_readdir(int len, ulong h, char *buf, uint *x, long *xr);
long d_rewind(ulong h);
long d_closedir(ulong h);
long d_pathconf(const char *path, int which);
long d_create(const char *path);
long d_delete(const char *path);
long d_setpath(const char *path);
long d_getpath(char *buf, int drive);
long d_free(long *buf, int drive);

/* ---- processes (exec.c) ---------------------------------------------------------------- */

#define NUMPDS 48
struct cwd { ulong cluster; uint gen; };
struct pdx {                            /* what the kernel keeps of a process: not in its own memory */
	PD *pd;
	OFD *uft[OPNFILES];
	struct cwd cwd[NDRV];
	uchar domain;                   /* Pdomain: 1 it knows of long file names */
};
struct pd {                             /* the basepage */
	char *p_lowtpa, *p_hitpa;
	ulong p_tbase, p_tlen;
	ulong p_dbase, p_dlen;
	ulong p_bbase, p_blen;
	DTA *p_xdta;
	PD *p_parent;
	ulong p_hflags;                 /* the program header's */
	char *p_env;
	OFD **p_uft;                    /* 0x30: its handles, in the pdx */
	uint p_uftsize;
	uchar p_1fill, p_curdrv;        /* 0x37 */
	struct pdx *p_x;
	ulong p_2fill[9];
	char *p_runfile;                /* 0x60: for the 68k and the DOS runner: the program's file */
	ulong p_3fill;
	ulong p_dreg[1];                /* 0x68: gate.S */
	ulong p_areg[5];                /* [4] is 0x7C, gate.S's */
	char p_cmdlin[128];             /* 0x80 */
};
_Static_assert(sizeof(struct pd) == 256 && __builtin_offsetof(struct pd, p_uft) == 0x30 && __builtin_offsetof(struct pd, p_curdrv) == 0x37 &&
               __builtin_offsetof(struct pd, p_runfile) == 0x60 && __builtin_offsetof(struct pd, p_dreg) == 0x68 &&
               __builtin_offsetof(struct pd, p_cmdlin) == 0x80, "the basepage");

extern PD *run, *pdtab[NUMPDS];
long xexec(int mode, char *path, char *tail, char *env);        /* 3, 5, 7 */
void exec_undo(void);                   /* a load that failed: its file and memory */
void ixterm(PD *pd);                    /* a process has ended: its files and memory */
struct pdx *pdx_of(PD *pd);
void pdx_free(PD *pd);
void x86_pterm(uint code) GONE;    /* gemdos/proc.c */

/* ---- the calls (dos.c) ------------------------------------------------------------------- */

extern jmp_buf errbuf;
extern const signed char biosdev[NUMSTD];       /* the standard handles' devices */
void osi(void);
long osif(volatile int *a);
int uftprobe(void);                     /* a free handle, or negative */
OFD *syshnd(int h);                     /* the handle's; NULL: there is none */
long constat(int dev);

/* the clock */
extern uint gd_time, gd_date;
#define realtime gd_time
#define realdate gd_date
void tikfrk(int ms);
void clksync(void);                     /* gemdos/glue.c: from the BIOS's, and back */
void upd_tod(void);

/* ---- the system below ---------------------------------------------------------------------- */

long bios(long fn, ...);
long xbios(long fn, ...);
long gemdos(short fn, ...);
#define trapD bios
#define trapE xbios
#define bconstat(d)   bios(1L, (long)(d))
#define bconin(d)     bios(2L, (long)(d))
#define bconout(d, c) bios(3L, (long)(d), (long)(c))
#define bcostat(d)    bios(8L, (long)(d))
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n);
void *memset(void *d, int c, __SIZE_TYPE__ n);
int memcmp(const void *a, const void *b, __SIZE_TYPE__ n);
extern uint bootdev;
#define voidfn void
void dojmp(long addr);

#endif
