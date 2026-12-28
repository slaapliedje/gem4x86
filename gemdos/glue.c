/* Between GEMDOS and the kernel. Compiled with fs.h, not with the kernel's headers.
 * The stack switching itself (gemdos entry, gouser, setjmp) is gate.S. */
#include "fs.h"

/* kernel side, declared here to keep fs.h's world and the kernel's apart */
extern void kpanic(const char *fmt, ...) __attribute__((noreturn));
extern void kprintf(const char *fmt, ...);
extern void prg_exit(void);             /* gate.S: a program's _start returned */
uint bootdev;           /* _bootdev (0x446) */

#ifndef BDOS_FS_H                       /* what only Atari's GEMDOS wants */
BCB *bufl[2];           /* _bufl (0x4B2): the buffer lists, BIOS-owned on the Atari */
void (*otime)();        /* the etv_timer GEMDOS chains to */

/* Timer tick (etv_timer): GEMDOS's clock, then the old vector. */
voidfn tikhnd(int ms)
{
	tikfrk(ms);
	if (otime)
		otime(ms);
}

#endif
/* A vector that may be empty. */
voidfn dojmp(long addr)
{
	if (addr)
		((void (*)(void))addr)();
}

#ifndef BDOS_FS_H
__far voidfn clear(void *start, void *last_plus_1)
{
	char *s = start, *e = last_plus_1;
	if (e > s)
		__builtin_memset(s, 0, (unsigned long)(e - s));
}

/* XHDI (rwa.mac's xhcall): GEMDOS's three calls for FAT32 drives, answered by
 * the kernel's disk driver (kernel/disk.c). 0 or a negative error. */
extern long xhdi_partition(int dev, unsigned short *major, unsigned long *start, unsigned long *size, unsigned char *type);
extern long xhdi_rw(int major, _Bool write, unsigned long sector, unsigned long count, void *buf);

long xhcall(long ent, int op, ...)
{
	__builtin_va_list ap;
	long r = -32;                           /* EINVFN */

	(void)ent;
	__builtin_va_start(ap, op);
	if (op == 10) {                         /* XHReadWrite(major, minor, rw, sector, count, buf) */
		int major = __builtin_va_arg(ap, int);
		(void)__builtin_va_arg(ap, int);
		int rw = __builtin_va_arg(ap, int);
		unsigned long sector = __builtin_va_arg(ap, unsigned long);
		int count = __builtin_va_arg(ap, int);
		r = xhdi_rw(major, rw & 1, sector, (unsigned short)count, __builtin_va_arg(ap, void *));
	} else if (op == 11) {                  /* XHInqTarget2(major, minor, &blocksize, &flags, name, len) */
		(void)__builtin_va_arg(ap, int);
		(void)__builtin_va_arg(ap, int);
		*__builtin_va_arg(ap, unsigned long *) = 512;
		*__builtin_va_arg(ap, unsigned long *) = 0;
		r = 0;
	} else if (op == 12) {                  /* XHInqDev2(drive, &major, &minor, &start, bpb, &blocks, id) */
		int drv = __builtin_va_arg(ap, int);
		unsigned short *major = __builtin_va_arg(ap, unsigned short *);
		*__builtin_va_arg(ap, unsigned short *) = 0;
		unsigned long *start = __builtin_va_arg(ap, unsigned long *);
		(void)__builtin_va_arg(ap, void *);
		unsigned long *blocks = __builtin_va_arg(ap, unsigned long *);
		unsigned char *id = __builtin_va_arg(ap, unsigned char *);
		id[0] = 0;
		id[1] = 'D';                    /* a DOS partition type */
		id[3] = 0;
		r = xhdi_partition(drv, major, start, blocks, &id[2]);
	}
	__builtin_va_end(ap);
	return r;
}

int uc(int c)
{
	return (c >= 'a' && c <= 'z') ? c - 0x20 : c;
}

voidfn xfr2usr(uint n, void *s, void *d)
{
	__builtin_memcpy(d, s, n);
}

voidfn usr2xfr(uint n, void *d, void *s)
{
	__builtin_memcpy(d, s, n);
}

#endif
/* GEMDOS's date and time from the BIOS clock, and back */
voidfn clksync(void)
{
	ulong t = (ulong)trapE(0x17);
	realtime = (uint)t;
	realdate = (uint)(t >> 16);
}

voidfn upd_tod(void)
{
	(void)trapE(0x16, (long)((ulong)realdate << 16 | realtime));
}

#ifndef BDOS_FS_H
/*
 * Start frame for a new process (Pexec go phase). sp points at the basepage
 * pointer already pushed; below it go the return address (prg_exit, so a
 * _start that returns does Pterm(eax)), the frame gate.S resumes into and
 * four zero registers. Returns the saved context for gouser().
 */
long x86_newctx(char *sp, ulong entry)
{
#ifdef __x86_64__
	/* gemdos/proc.c starts every Pexec child itself (spawn) */
	extern void kpanic(const char *fmt, ...) __attribute__((noreturn));
	(void)sp; (void)entry;
	kpanic("x86_newctx: GEMDOS's own Pexec go phase is not used");
#else
	long *p = (long *)sp;
	*--p = (long)prg_exit;
#ifdef HOSTED
	*--p = (long)entry;                     /* ret */
#else
	*--p = 0x202;                           /* iret: eflags (IF on) */
	*--p = 0x08;                            /*       cs */
	*--p = (long)entry;                     /*       eip */
#endif
	*--p = 0;                               /* ebp */
	*--p = 0;                               /* edi */
	*--p = 0;                               /* esi */
	*--p = 0;                               /* ebx */
	return (long)p;
#endif
}
#endif

/* gate.S calls this on the GEMDOS stack; a[0] is the function number. */
long proc_dispatch(long *a);           /* gemdos/proc.c */
long proc_ret(long r);
long proc_super(long arg);
void mp_sync(void);
void proc_kenter(void), proc_kleave(void), proc_init(void), ufs_init(void);

extern void arch_work(void);
long gd_dispatch(long *a)
{
	long r;
	if ((uint)a[0] == 0x20)
	{
		r = proc_super(a[1]);
		mp_sync();
		return r;
	}
	proc_kenter();
	arch_work();
#ifdef BDOS_FS_H
	gd_late();
#endif
	r = proc_dispatch(a);
	proc_kleave();
	r = proc_ret(r);
	mp_sync();                              /* B5e: if it goes back to ring 3 */
	return r;
}

/* Called once by the kernel when the disks are up. */
void gemdos_init(int boot)
{
	/* The root process's environment: what a Pexec with env == NULL copies
	 * (the 68k BIOS hands the first program its own). Double-NUL ended. */
	static char root_env[] = "PATH=C:\\\0";

	bootdev = (uint)boot;
	osi();
	run->p_env = root_env;
	proc_init();
	ufs_init();
}

/* kernel helpers for the self test: GEMDOS's view of things */
long gemdos_run(void) { return (long)run; }
