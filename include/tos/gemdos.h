/* GEMDOS (trap #1, x86 gate int 0x81) bindings for kernel code and tests.
 * Arguments are 32-bit cdecl slots, as for the BIOS (bios.h). */
#ifndef TOS_GEMDOS_H
#define TOS_GEMDOS_H

#include <tos/types.h>

LONG gemdos(WORD fn, ...);

/* The public DTA (44 bytes, 68000 layout: fattrib at 21, ftime at 22). */
struct __attribute__((packed, aligned(2))) dta {
	char  d_reserved[21];
	UBYTE d_attrib;
	UWORD d_time, d_date;
	ULONG d_length;
	char  d_fname[14];
};
_Static_assert(sizeof(struct dta) == 44, "DTA is 44 bytes");

#define Pterm0()             gemdos(0x00)
#define Cconin()             gemdos(0x01)
#define Cconout(c)           gemdos(0x02, (WORD)(c))
#define Cnecin()             gemdos(0x08)
#define Cconws(s)            gemdos(0x09, (const char *)(s))
#define Cconrs(b)            gemdos(0x0A, (char *)(b))
#define Cconis()             gemdos(0x0B)
#define Dsetdrv(d)           gemdos(0x0E, (WORD)(d))
#define Dgetdrv()            gemdos(0x19)
#define Fsetdta(p)           gemdos(0x1A, (struct dta *)(p))
#define Tgetdate()           gemdos(0x2A)
#define Tgettime()           gemdos(0x2C)
#define Fgetdta()            ((struct dta *)gemdos(0x2F))
#define Sversion()           gemdos(0x30)
#define Dfree(b, d)          gemdos(0x36, (LONG *)(b), (WORD)(d))
#define Dcreate(p)           gemdos(0x39, (const char *)(p))
#define Ddelete(p)           gemdos(0x3A, (const char *)(p))
#define Dsetpath(p)          gemdos(0x3B, (const char *)(p))
#define Fcreate(p, a)        gemdos(0x3C, (const char *)(p), (WORD)(a))
#define Fopen(p, m)          gemdos(0x3D, (const char *)(p), (WORD)(m))
#define Fclose(h)            gemdos(0x3E, (WORD)(h))
#define Fread(h, n, b)       gemdos(0x3F, (WORD)(h), (LONG)(n), (void *)(b))
#define Fwrite(h, n, b)      gemdos(0x40, (WORD)(h), (LONG)(n), (const void *)(b))
#define Fdup(h)              gemdos(0x45, (WORD)(h))
#define Fforce(s, h)         gemdos(0x46, (WORD)(s), (WORD)(h))
#define Fdelete(p)           gemdos(0x41, (const char *)(p))
#define Fseek(o, h, w)       gemdos(0x42, (LONG)(o), (WORD)(h), (WORD)(w))
#define Fattrib(p, w, a)     gemdos(0x43, (const char *)(p), (WORD)(w), (WORD)(a))
#define Dgetpath(b, d)       gemdos(0x47, (char *)(b), (WORD)(d))
#define Super(s)             gemdos(0x20, (LONG)(s))
#define Mxalloc(n, m)        gemdos(0x44, (LONG)(n), (WORD)(m))
#define Malloc(n)            gemdos(0x48, (LONG)(n))
#define Mfree(p)             gemdos(0x49, (void *)(p))
#define Mshrink(p, n)        gemdos(0x4A, 0, (void *)(p), (LONG)(n))
#define Pexec(m, p, t, e)    gemdos(0x4B, (WORD)(m), (const char *)(p), (const char *)(t), (const char *)(e))
#define Pterm(c)             gemdos(0x4C, (WORD)(c))
#define Fsfirst(p, a)        gemdos(0x4E, (const char *)(p), (WORD)(a))
#define Fsnext()             gemdos(0x4F)
#define Frename(o, n)        gemdos(0x56, 0, (const char *)(o), (const char *)(n))
#define Fdatime(b, h, w)     gemdos(0x57, (UWORD *)(b), (WORD)(h), (WORD)(w))
/* MiNT (B5) */
#define Syield()             gemdos(0xFF)
#define Pwait()              gemdos(0x109)
#define Pgetpid()            gemdos(0x10B)
#define Pgetppid()           gemdos(0x10C)
#define Pkill(p, s)          gemdos(0x111, (WORD)(p), (WORD)(s))
#define Pwait3(f, r)         gemdos(0x11C, (WORD)(f), (LONG *)(r))
#define Pwaitpid(p, f, r)    gemdos(0x13A, (WORD)(p), (WORD)(f), (LONG *)(r))
#define Psignal(s, h)        gemdos(0x112, (WORD)(s), (void *)(h))
#define Psigblock(m)         gemdos(0x116, (ULONG)(m))
#define Psigsetmask(m)       gemdos(0x117, (ULONG)(m))
#define Psigreturn()         gemdos(0x11A)
#define Fselect(t, r, w, x)  gemdos(0x11D, (UWORD)(t), (LONG *)(r), (LONG *)(w), (LONG *)(x))
#define Talarm(s)            gemdos(0x120, (LONG)(s))
#define Pause()              gemdos(0x121)
#define Psigpending()        gemdos(0x123)
#define Pmsg(m, b, p)        gemdos(0x125, (WORD)(m), (LONG)(b), (void *)(p))
#define Psemaphore(m, i, t)  gemdos(0x134, (WORD)(m), (LONG)(i), (LONG)(t))
#define Psigpause(m)         gemdos(0x136, (ULONG)(m))
#define Fpipe(f)             gemdos(0x100, (WORD *)(f))
#define Fcntl(h, a, c)       gemdos(0x104, (WORD)(h), (LONG)(a), (WORD)(c))
#define Finstat(h)           gemdos(0x105, (WORD)(h))
#define Foutstat(h)          gemdos(0x106, (WORD)(h))
#define Dcntl(c, p, a)       gemdos(0x130, (WORD)(c), (const char *)(p), (LONG)(a))
#define Salert(s)            gemdos(0x13C, (const char *)(s))

/* The basepage (GEMDOS's PD), as a program sees it. */
struct basepage {
	struct basepage *p_lowtpa;
	char  *p_hitpa;
	char  *p_tbase;
	ULONG  p_tlen;
	char  *p_dbase;
	ULONG  p_dlen;
	char  *p_bbase;
	ULONG  p_blen;
	struct dta *p_dta;
	struct basepage *p_parent;
	ULONG  p_hflags;
	char  *p_env;
	char   p_reserved[0x80 - 0x30];
	char   p_cmdlin[0x80];      /* length byte, then the command tail */
};
_Static_assert(sizeof(struct basepage) == 256, "basepage is 256 bytes");

/* gemdos/glue.c (kernel only) */
void gemdos_init(int bootdev);

/* gemdos/proc.c: processes (B5) */
void proc_tick(void);                   /* timer interrupt: may preempt */
void proc_timer(void);                  /* every tick: timed sleeps, Talarm */
void proc_kenter(void);                 /* a trap starts ... */
void proc_kleave(void);                 /* ... and ends: preemptible only outside */
void proc_wait(void);                   /* waiting for input: run other processes */
ULONG proc_fault_handler(int sig, ULONG sp);
void prg_exit_user(void);               /* gate.S: Pterm(eax), from ring 3 */
void proc_fault(int sig, ULONG vec, ULONG eip, ULONG addr, ULONG sp) __attribute__((noreturn));
                                        /* a ring-3 program faulted: it ends */
void mp_sync(void);                     /* gemdos/memprot.c: before a return to ring 3 */
LONG bios_trap(const LONG *a);          /* gemdos/ufs.c: a program's BIOS trap */

#endif
