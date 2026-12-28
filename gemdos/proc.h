/* The B5 process layer's internals, shared by gemdos/proc.c and gemdos/ufs.c
 * (the U:\ file layer). Compiled in the fs.h world. */
#ifndef GEMDOS_PROC_H
#define GEMDOS_PROC_H

#define NPROC   32
#define KSTACK  16384
#define TSTACK  16384                           /* where a ring-3 trap lands (B5e) */
#define QUANTUM 4                               /* 200 Hz ticks: 20 ms */

#define EINTR   -128L                           /* MiNT */
#define PD_CTX  0x7c                            /* gate.S: the saved context in the basepage */
#ifdef HOSTED
#define RETW    1                               /* the context's return: eip */
#else
#define RETW    3                               /* eip cs eflags (iret) */
#endif

enum { P_FREE, P_READY, P_SLEEP, P_ZOMBIE };
enum { W_WAKE, W_TIME, W_SIG };                 /* why a sleep ended */
enum { MB_NONE, MB_READ, MB_WRITE };            /* Pmsg */

#define NSIG     32
#define SIG_DFL  0UL
#define SIG_IGN  1UL
#define SIGKILL  9
#define SIGSTOP  17
#define SIGALRM  14
#define SIGCHLD  20
#define SIGBIT(n) (1UL << (n))
#define UNMASKABLE (SIGBIT(SIGKILL) | SIGBIT(SIGSTOP))
/* Ignored unless caught: SIGURG SIGCONT SIGCHLD SIGWINCH. The stop signals
 * (SIGSTOP SIGTSTP SIGTTIN SIGTTOU) are ignored too: nothing stops yet. */
#define DFL_IGNORE (SIGBIT(16) | SIGBIT(19) | SIGBIT(20) | SIGBIT(28) | \
                    SIGBIT(17) | SIGBIT(18) | SIGBIT(21) | SIGBIT(22))


struct proc {
	PD *pd;
	int pid, ppid;
	int state;
	int kdepth;             /* traps in progress: preemptible only at 0 */
	int orphan;             /* its parent has gone: nobody waits */
	int starting;           /* Pexec 100: its parent waits for its first call */
	void *wchan;            /* what it sleeps on */
	long ksp;               /* proc_switch's saved stack */
	ulong exitcode;         /* 16 bits, as Pexec 0 returned it */
	char *kstack;
	char *tstack;           /* the TSS's esp0 while it runs: traps from ring 3 */
	ulong fsbase;           /* a Windows program's FS segment (X_WINFS), 0: none */
#define NVMAP 8
	struct vmap { ulong v, p, n; } vmap[NVMAP];     /* memory of its own at other addresses (X_VMAP) */
	int nvmap;
	ulong winctx, winexc;   /* X_WINPROC 2, 4 */
	ulong winslice;         /* 6: it wants to hear of the timer, on this stack of 8 KB (its end); 0: no */
	volatile ulong *winclock[2]; /* 5: the 200 Hz clock is written there */
	int user;               /* a program: runs in ring 3 (not the AES's own) */
	PD *share;              /* Pexec 4/104: it runs in its parent's memory too */
	/* An AES that runs in its callers (XGEM): while a program is inside a call,
	 * and always for the process whose AES it is, all programs' memory is open.
	 * The return addresses are kept here, out of the program's reach. */
	int aesopen, aesdepth;
	struct { ulong ret, sp; } aesret[8];
	/* sleeping */
	int intr;               /* a signal ends this sleep */
	int why;                /* W_WAKE, W_TIME, W_SIG */
	ulong wake_tick;        /* a timed sleep ends here (0: never) */
	ulong alarm_tick;       /* Talarm */
	/* signals */
	ulong sigpend, sigmask, savemask;
	int has_savemask;       /* Psigpause: restore savemask after the handler */
	ulong handler[NSIG];
	long *sigframe;         /* the innermost handler's record (sigtramp's) */
	/* Pmsg */
	int mb_mode;            /* MB_READ, MB_WRITE */
	int mb_reply;           /* mode 2: then read the reply */
	long mb_id;
	struct pmsg *mb_buf;
	/* U:\ (ufs.c) */
	char name[9];           /* U:\PROC\NAME.PID */
	int bredir[3];          /* Fforce(-1..-3): a ufs file for BIOS CON, AUX, PRN; -1 none */
	int resident;           /* ended with Ptermres: its memory stays */
	int selwoke;            /* a driver's wakeselect came: Fselect returns */
};


struct pmsg { long l1, l2; short pid; };

extern struct proc procs[NPROC], *curproc;
extern volatile ulong proc_ticks;

struct proc *findpid(int pid);
void sleep_on(void *chan);
int tsleep(void *chan, ulong ticks);
void wakeup(void *chan);
void post(struct proc *p, int sig);
void gd_lock(void);
void gd_unlock(void);

/* ufs.c */
long ufs_dispatch(long *a, int *done);  /* the calls it answers; *done = 0 for the others */
void ufs_spawn(struct proc *parent, struct proc *child);
void ufs_exit(struct proc *p);          /* run is p's PD */
long ufs_select(uint ms, long *rfds, long *wfds, long *xfds);
void ufs_selwake(void);
long ufs_bios(const long *a, int *done); /* a BIOS trap from a program: Fforce(-1..-3) */

/* memprot.c */
void mp_resident(ulong keep);           /* Ptermres */
void mp_dirty(void);                    /* blocks or owners changed */
void mp_xalloc(long block, ulong len, int mode);
void mp_sync(void);                     /* the running program's view, before ring 3 */

#endif
