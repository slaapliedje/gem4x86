/* Processes on top of Atari's GEMDOS (B5): the small MiNT surface the
 * MultiTOS AES uses, added in front of GEMDOS the way MiNT took trap #1.
 * Compiled with bdos/fs.h, as gemdos/glue.c is.
 *
 * The model is a classic non-preemptible Unix kernel:
 * - Each process has a PD (the GEMDOS basepage, `run` while it runs) and a
 *   kernel stack for its GEMDOS calls (gate.S switches to it).
 * - The timer preempts a process only outside every trap (kdepth == 0).
 *   Inside one, a process gives the CPU up only where it sleeps: waiting
 *   for a child, Syield, the keyboard.
 * - GEMDOS itself is not reentrant and can wait inside a call (Cconin), so
 *   one process at a time holds it (gd_owner); the calls this file answers
 *   itself never take it, and they are where processes sleep.
 *
 * Pexec 0/4/6 start the child as a process and wait for it, as MiNT does;
 * 100/104/106 return its pid. GEMDOS loads the program (mode 3) and keeps
 * the memory; xterm (fsproc.c) ends a process through x86_pterm.
 *
 * Signals (B5b) are delivered where a GEMDOS call returns to the program
 * (proc_ret): a handler runs on the program's stack as if called from
 * there, and returns into sigtramp (gate.S), which ends it with
 * Psigreturn and resumes the call's return. Sleeps that wait for another
 * process or for time are interrupted by a signal; waiting for GEMDOS or
 * for a Pexec 0 child is not. */
#include "fs.h"
#include "proc.h"

extern void kpanic(const char *fmt, ...) __attribute__((noreturn));
extern void prg_exit(void);                     /* gate.S */
extern void proc_switch(long *save, long next);  /* gate.S */
extern void proc_enter(long sp, long entry, long arg) __attribute__((noreturn));
extern unsigned long arch_irq_save(void);
extern void arch_irq_restore(unsigned long);
extern void arch_idle(void);
extern void arch_kstack(void *top);
extern void arch_fsload(void) __attribute__((weak));
extern void arch_fsbase(ulong base) __attribute__((weak));      /* arch/pc */
#define ARCH_FPU_SIZE 512                       /* as tos/arch.h */
extern void arch_fpu_new(void *area);
extern long k_ssystem(short mode, unsigned long arg1, unsigned long arg2);
extern void arch_fpu_switch(void *save, const void *load);
extern int arch_user_entry(unsigned long entry);
extern void kprintf(const char *fmt, ...);
#ifndef HOSTED
extern void proc_enter_user(long sp, long entry, long arg) __attribute__((noreturn));
extern void prg_exit_user(void), sigtramp_user(void);  /* gate.S, .utext */
#endif
#ifdef __x86_64__
/* gate64.S: the context gd_trap saves, 8 bytes a slot (see there) */
#define C_IP 6
#define C_CS 7
#define C_FL 8
#define C_SP 9
#define C_SS 10
#define C_N  11
extern void sigcall_user(void);                 /* gate64.S, .utext */
/* A handler's record on the stack it runs on (proc_ret, psigreturn). */
struct sigrec {
	long prev;              /* the record before (p->sigframe) */
	ulong mask;             /* the signal mask to go back to */
	long r;                 /* the interrupted call's return value */
	long pad;
	unsigned long long ctx[C_N];    /* its context */
};
#elif defined(__arm__)
/* gem4pi's arch/pi: the context a trap saves (start.S), 4 bytes a slot:
 *   r0-r12 | sp lr | pc cpsr          sp and lr the caller's mode's */
#define C_SP  13
#define C_LR  14
#define C_IP  15
#define C_PSR 16
#define C_N   17
#define PSR_MODE 0x1FUL
#define PSR_USER 0x10UL
#define PSR_SVC  0x13UL
#define PSR_I    0x80UL
#define PSR_THUMB 0x0600FC20UL                  /* T and the IT bits: a handler starts in ARM state */
extern void sigcall_user(void);                 /* gdgate.S, .utext */
struct sigrec {
	long prev;              /* the record before (p->sigframe) */
	ulong mask;             /* the signal mask to go back to */
	long r;                 /* the interrupted call's return value */
	long pad;
	ulong ctx[C_N];         /* its context */
};
#endif

extern char *gd_kbase, *gd_ktop;                /* gate.S: the running process's kernel stack */
extern char gd_stack[], gd_stack_top[];         /* the root's */
extern void sigtramp(void);                     /* gate.S: a handler returns here */

/* The hosted build's ASan does not know the kernel stacks; these leave
 * one for good (proc_enter, sched), which it would warn about. */
#define NOASAN __attribute__((no_sanitize("address")))

#define NSEM 32
static struct sem {
	int used;
	long id;
	struct proc *owner;
} sems[NSEM];

typedef struct pmsg PMSG;

struct proc procs[NPROC];
/* Each process's FPU and SSE registers while another one runs. */
static unsigned char fpstate[NPROC][ARCH_FPU_SIZE] __attribute__((aligned(16)));
extern void *arch_big(ulong bytes);             /* the kernel's larger memory, not in its image */
extern void arch_vmaps(const struct vmap *m, int n) __attribute__((weak));     /* arch/pc/mmu.c */
static char (*kstacks)[KSTACK], (*tstacks)[TSTACK];
struct proc *curproc;
static struct proc *gd_owner;                   /* holds GEMDOS */
static int nextpid = 1, slice;
volatile ulong proc_ticks;                      /* 200 Hz */
#define ticks proc_ticks

/* ---- scheduling ------------------------------------------------------------ */

static struct proc *pick(void)
{
	struct proc *p = curproc;
	for (int i = 0; i < NPROC; i++) {
		if (++p == &procs[NPROC])
			p = procs;
		if (p->state == P_READY)
			return p;
	}
	return 0;
}

/* Run something else; return when this process is chosen again. Called with
 * interrupts off; if nothing is ready, wait for an interrupt to make
 * something ready (the timer, the keyboard). */
static void sched(void)
{
	struct proc *p;
	while (!(p = pick())) {
		arch_irq_restore(0x200);
		arch_idle();
		arch_irq_save();
	}
	slice = 0;
	if (p == curproc)
		return;
	struct proc *me = curproc;
	curproc = p;
	run = p->pd;
	gd_kbase = p->kstack;
	gd_ktop = p->kstack + KSTACK;
	arch_kstack(p->tstack + TSTACK);
	if (arch_fsbase)
		arch_fsbase(p->fsbase);
	if (arch_vmaps && (me->nvmap || p->nvmap))
		arch_vmaps(p->vmap, p->nvmap);
	arch_fpu_switch(fpstate[me - procs], fpstate[p - procs]);
	proc_switch(&me->ksp, p->ksp);
	if (me->fsbase && arch_fsload)          /* GEMDOS's way out doesn't restore FS */
		arch_fsload();
	/* back: proc_switch restored this process's flags */
}

void sleep_on(void *chan)
{
	unsigned long s = arch_irq_save();
	curproc->wchan = chan;
	curproc->intr = 0;
	curproc->wake_tick = 0;
	curproc->state = P_SLEEP;
	sched();
	arch_irq_restore(s);
}

static void wake(struct proc *p, int why)
{
	p->wchan = 0;
	p->why = why;
	p->state = P_READY;
}

void wakeup(void *chan)
{
	unsigned long s = arch_irq_save();
	for (struct proc *p = procs; p < &procs[NPROC]; p++)
		if (p->state == P_SLEEP && p->wchan == chan)
			wake(p, W_WAKE);
	arch_irq_restore(s);
}

/* Interruptible sleep for at most `t` ticks (0: no limit): W_WAKE, W_TIME
 * or W_SIG. A signal already waiting ends it before it starts. */
int tsleep(void *chan, ulong t)
{
	struct proc *p = curproc;
	unsigned long s = arch_irq_save();
	if (p->sigpend & ~p->sigmask) {
		arch_irq_restore(s);
		return W_SIG;
	}
	p->wchan = chan;
	p->intr = 1;
	p->why = W_WAKE;
	p->wake_tick = t ? ticks + t : 0;
	p->state = P_SLEEP;
	sched();
	p->intr = 0;
	p->wake_tick = 0;
	int w = p->why;
	arch_irq_restore(s);
	return w;
}

static ulong ms_ticks(ulong ms) { return ms ? (ms + 4) / 5 : 0; }

/* ---- signals --------------------------------------------------------------- */

/* Make sig pending for p; wake p if it sleeps where a signal may end it.
 * Interrupts may be off (the alarm comes from the timer). */
void post(struct proc *p, int sig)
{
	ulong h = p->handler[sig];
	if (h == SIG_IGN || (h == SIG_DFL && (DFL_IGNORE & SIGBIT(sig))))
		return;
	unsigned long s = arch_irq_save();
	p->sigpend |= SIGBIT(sig);
	if (p->state == P_SLEEP && p->intr && !(p->sigmask & SIGBIT(sig)))
		wake(p, W_SIG);
	arch_irq_restore(s);
}

/* Give the CPU to another ready process, if there is one. */
static void yield(void)
{
	unsigned long s = arch_irq_save();
	sched();
	arch_irq_restore(s);
}

/* The kernel waits for input (the BIOS keyboard): let others run. */
void proc_wait(void)
{
	if (!curproc || !pick())
		arch_idle();
	else
		yield();
}

/* Every tick (the PC's timer interrupt, the hosted SIGALRM): timed sleeps
 * and Talarm. */
void proc_timer(void)
{
	ulong now = ++ticks;
	for (int i = 0; i < 2 && curproc && curproc->winclock[i] && curproc->state == P_READY; i++)
		*curproc->winclock[i] = now;
	for (struct proc *p = procs; p < &procs[NPROC]; p++) {
		if (p->state == P_SLEEP && p->wake_tick && (long)(now - p->wake_tick) >= 0)
			wake(p, W_TIME);
		if (p->alarm_tick && p->state != P_FREE && p->state != P_ZOMBIE &&
		    (long)(now - p->alarm_tick) >= 0) {
			p->alarm_tick = 0;
			post(p, SIGALRM);
		}
	}
}

/* Timer interrupt (arch/pc): preempt a process that is in none of the traps. */
void proc_tick(void)
{
	proc_timer();
	if (curproc && curproc->kdepth == 0 && ++slice >= QUANTUM && pick())
		sched();
}

void proc_kenter(void) { if (curproc) curproc->kdepth++; }
void proc_kleave(void) { if (curproc) curproc->kdepth--; }

/* ---- GEMDOS ownership ------------------------------------------------------ */

void gd_lock(void)
{
	while (gd_owner && gd_owner != curproc)
		sleep_on(&gd_owner);
	gd_owner = curproc;
}

void gd_unlock(void)
{
	gd_owner = 0;
	wakeup(&gd_owner);
}

/* ---- processes ------------------------------------------------------------- */

struct proc *findpid(int pid)
{
	for (struct proc *p = procs; p < &procs[NPROC]; p++)
		if (p->state != P_FREE && p->pid == pid)
			return p;
	return 0;
}

/* A new process's first switch lands here, on its kernel stack. */
#ifdef __x86_64__
/* The program starts as the call _start(pd), pd in rdi, returning to
 * prg_exit: the return address on a 16-byte aligned stack. */
NOASAN static void proc_first(void)
{
	PD *pd = curproc->pd;
	unsigned long long *sp = (unsigned long long *)((ulong)pd->p_hitpa & ~15UL);
	if (curproc->user) {                    /* a program: ring 3 */
		*--sp = (ulong)prg_exit_user;
		pd->p_areg[7-3] = (ulong)sp;
		curproc->kdepth = 0;
		mp_sync();
		proc_enter_user((long)sp, (long)pd->p_tbase, (long)pd);   /* turns interrupts on */
	}
	*--sp = (ulong)prg_exit;
	pd->p_areg[7-3] = (ulong)sp;
	curproc->kdepth = 0;
	arch_irq_restore(0x200);                /* sched switched here with them off */
	proc_enter((long)sp, (long)pd->p_tbase, (long)pd);
}
#elif defined(__arm__)
/* The program starts as the call _start(pd), pd in r0, returning (lr) to
 * prg_exit: on an 8-byte aligned stack. */
static void proc_first(void)
{
	PD *pd = curproc->pd;
	ulong sp = (ulong)pd->p_hitpa & ~7UL;
	pd->p_areg[7-3] = sp;
	curproc->kdepth = 0;
	if (curproc->user) {                    /* a program: user mode */
		mp_sync();
		proc_enter_user((long)sp, (long)pd->p_tbase, (long)pd);   /* turns interrupts on */
	}
	arch_irq_restore(0x200);                /* sched switched here with them off */
	proc_enter((long)sp, (long)pd->p_tbase, (long)pd);
}
#else
NOASAN static void proc_first(void)
{
	PD *pd = curproc->pd;
	long *sp = (long *)pd->p_hitpa;
	*--sp = (long)pd;                       /* _start(PD *bp) */
#ifndef HOSTED
	if (curproc->user) {                    /* a program: ring 3 */
		*--sp = (long)prg_exit_user;
		pd->p_areg[7-3] = (ulong)sp;
		curproc->kdepth = 0;
		mp_sync();
		proc_enter_user((long)sp, (long)pd->p_tbase, 0);   /* turns interrupts on */
	}
#endif
	*--sp = (long)prg_exit;                 /* _start returns: Pterm(eax) */
	pd->p_areg[7-3] = (ulong)sp;
	curproc->kdepth = 0;
	arch_irq_restore(0x200);                /* sched switched here with them off */
	proc_enter((long)sp, (long)pd->p_tbase, 0);
}
#endif

/* Start pd (loaded, or a Pexec 5/7 basepage) as a child of the caller. */
static long spawn(PD *pd, int own)
{
	struct proc *p;
	int i;
	for (p = &procs[1]; p < &procs[NPROC]; p++)
		if (p->state == P_FREE)
			break;
	if (p == &procs[NPROC])
		return ENSMEM;
	for (i = 0; i < NUMPDS && pdtab[i]; i++)
		;
	if (i == NUMPDS)
		return ENSMEM;
	pdtab[i] = pd;
	if (pd->p_parent)                       /* 0 in a basepage the caller made: a desk accessory (XGEM), which tells by that */
		pd->p_parent = run;
	if (own) {
		xmchown(pd, pd);
		xmchown(pd->p_env, pd);
	}
	__builtin_memset(p, 0, sizeof *p);
	p->pd = pd;
	p->pid = nextpid++;
	if (nextpid > 0x7fff)
		nextpid = 1;
	p->ppid = curproc->pid;
	/* MiNT: the mask and the ignored signals carry over, handlers do not */
	p->sigmask = curproc->sigmask;
	for (i = 1; i < NSIG; i++)
		if (curproc->handler[i] == SIG_IGN)
			p->handler[i] = SIG_IGN;
	ufs_spawn(curproc, p);
	p->kdepth = 1;
	p->kstack = kstacks[p - procs - 1];
	p->tstack = tstacks[p - procs];
	p->user = arch_user_entry((ulong)pd->p_tbase);
	arch_fpu_new(fpstate[p - procs]);
	if (!own)
		p->share = run;                 /* the parent's: it made the basepage */
	mp_dirty();                             /* new owners */
#ifdef __x86_64__
	unsigned long long *k = (unsigned long long *)(p->kstack + KSTACK);
	*--k = 0;                               /* proc_first's return address: never used */
	*--k = (ulong)proc_first;               /* proc_switch's ret */
	*--k = 0x2;                             /* rflags: interrupts off until proc_enter */
	for (i = 0; i < 6; i++)
		*--k = 0;                       /* rbp rbx r12 r13 r14 r15 */
#elif defined(__arm__)
	ulong *k = (ulong *)(p->kstack + KSTACK);
	*--k = (ulong)proc_first;               /* proc_switch's lr */
	for (i = 0; i < 8; i++)
		*--k = 0;                       /* r4-r11 */
	*--k = PSR_I | 0x40 | PSR_SVC;          /* cpsr: interrupts off until proc_enter */
#else
	long *k = (long *)(p->kstack + KSTACK);
	*--k = 0;                               /* proc_first's return address: never used */
	*--k = (long)proc_first;                /* proc_switch's ret */
	*--k = 0x2;                             /* eflags: interrupts off until proc_enter */
	*--k = 0; *--k = 0; *--k = 0; *--k = 0; /* ebp edi esi ebx */
#endif
	p->ksp = (long)k;
	p->state = P_READY;
	return p->pid;
}

/* Collect an ended child: pid -1 for any. Returns Pwait3's value; EINTR if
 * `intr` and a signal came first. */
static long reap(int pid, int nohang, int intr)
{
	for (;;) {
		int children = 0;
		for (struct proc *p = procs; p < &procs[NPROC]; p++) {
			if (p->state == P_FREE || p->ppid != curproc->pid || p == curproc || p->orphan)
				continue;
			if (pid != -1 && p->pid != pid)
				continue;
			children++;
			if (p->state == P_ZOMBIE) {
				long r = ((long)p->pid << 16) | (p->exitcode & 0xffff);
				p->state = P_FREE;
				return r;
			}
		}
		if (!children)
			return EFILNF;
		if (nohang)
			return 0;
		if (!intr)
			sleep_on(curproc);
		else if (tsleep(curproc, 0) == W_SIG)
			return EINTR;
	}
}

/* U:\PROC's name: the program file's, without its extension. */
static void procname(struct proc *p, const char *path)
{
	const char *b = path;
	for (const char *q = path; *q; q++)
		if (*q == '\\' || *q == '/' || *q == ':')
			b = q + 1;
	int i = 0;
	while (b[i] && b[i] != '.' && i < 8) {
		p->name[i] = b[i] >= 'a' && b[i] <= 'z' ? (char)(b[i] - 32) : b[i];
		i++;
	}
	p->name[i] = 0;
}

static long pexec(int mode, char *s, char *t, char *v)
{
	long pd, pid;
	int wait = mode < 100;
	int m = wait ? mode : mode - 100;

	switch (m) {
	case 0:
		gd_lock();
		{                               /* as a call of its own: a disk that can't be read comes back as an error */
			long b[5] = { 0x4B, 3, (long)s, (long)t, (long)v };
			pd = osif((volatile int *)b);
		}
		pid = pd;
		if (pd > 0 && (pid = spawn((PD *)pd, 1)) < 0)
			ixterm((PD *)pd);
#ifdef BDOS_FS_H
		if (pd > 0 && pid < 0) {        /* never started: still the parent's memory */
			xmfree(((PD *)pd)->p_env);
			xmfree((PD *)pd);
		}
#endif
		if (pid > 0)
			procname(findpid((int)pid), s);
		gd_unlock();
		break;
	case 4:
	case 6:
		gd_lock();
		pid = spawn((PD *)t, m == 6);
		gd_unlock();
		break;
	default:
		return EINVFN;
	}
	if (pid < 0)
		return pid;
	if (!wait) {
		/* GEMDOS gave the child the largest free block; wait until its
		 * start-up has run its first call (crt0's Mshrink) or it ended,
		 * or the parent's next Pexec finds no memory. */
		struct proc *c = findpid((int)pid);
		if ((m == 0 || m == 6) && c) {
			c->starting = 1;
			while ((c = findpid((int)pid)) && c->starting && c->state != P_ZOMBIE)
				sleep_on(c);
		}
		return pid;
	}
	return reap((int)pid, 0, 0) & 0xffff;
}

/* p has ended (its files and memory are gone): what remains of it goes,
 * its children become orphans, its parent hears of it (SIGCHLD, a waiting
 * Pwait). Interrupts off. */
extern void snd_ended(int pid);         /* kernel/sound.c */
extern void raw_ended(int pid) __attribute__((weak));   /* arch/pc: the DOS runner's */
extern void v86_ended(int pid) __attribute__((weak));
void x86_fsbase(ulong base);
void x86_fsbase(ulong base)             /* X_WINFS */
{
	unsigned long s = arch_irq_save();
	curproc->fsbase = base;
	if (arch_fsbase)
		arch_fsbase(base);
	arch_irq_restore(s);
}
extern _Bool arch_vmap_ok(ulong v, ulong n) __attribute__((weak));
_Bool mp_owns(ulong a, ulong n);         /* memprot.c */
long x86_vmap(ulong v, ulong p, ulong n);
extern _Bool arch_in_window(unsigned long v) __attribute__((weak));
long x86_vmap(ulong v, ulong p, ulong n)        /* X_VMAP */
{
	struct proc *me = curproc;
	n = (n + 4095) & ~4095UL;
	if (!arch_vmaps || !me->user || (v | p) & 4095 || !n || v + n < v || me->nvmap == NVMAP)
		return -32;
	for (int i = 0; i < me->nvmap; i++)
		if (v < me->vmap[i].v + me->vmap[i].n && me->vmap[i].v < v + n)
			return -40;
	if (!arch_vmap_ok(v, n))
		return -40;
	if (!p) {                               /* the window's own memory: is it in use? */
		if (!arch_in_window(v))
			return -40;
		for (struct proc *q = procs; q < &procs[NPROC]; q++)
			for (int i = 0; q->state != P_FREE && q->state != P_ZOMBIE && i < q->nvmap; i++)
				if (q->vmap[i].p < v + n && v < q->vmap[i].p + q->vmap[i].n)
					return -39;
		p = v;
	} else if (!mp_owns(p, n))
		return -40;
	unsigned long s = arch_irq_save();
	me->vmap[me->nvmap++] = (struct vmap){ v, p, n };
	arch_vmaps(me->vmap, me->nvmap);
	arch_irq_restore(s);
	if (p == v)
		__builtin_memset((void *)v, 0, n);
	return 0;
}
long x86_vmems(ulong v, const ulong *p);
long x86_vmems(ulong v, const ulong *p)         /* X_VMEMS */
{
	struct proc *me = curproc;
	if (!arch_vmaps || !me->user || (v & 4095) || !mp_owns(v, 0x10000) || (me->nvmap && (me->nvmap != 4 || me->vmap[0].v != v)))
		return -32;
	for (int i = 0; i < 4; i++)
		if ((p[i] & 4095) || (p[i] && !mp_owns(p[i], 0x4000)))
			return -40;
	unsigned long s = arch_irq_save();
	for (ulong i = 0; i < 4; i++)
		me->vmap[i] = (struct vmap){ v + i * 0x4000, p[i] ? p[i] : v + i * 0x4000, 0x4000 };
	me->nvmap = 4;
	arch_vmaps(me->vmap, me->nvmap);
	arch_irq_restore(s);
	return 0;
}
_Bool mp_owned(struct proc *p, ulong a, ulong n);
/* A fault of a Windows program: where it wants to hear of it, if its stack can take the news; 0: nowhere */
ulong x86_winexc(ulong sp);
ulong x86_winexc(ulong sp)
{
	struct proc *p = curproc;
	return p && p->user && p->winexc && mp_owned(p, sp - 256, 256) ? p->winexc : 0;
}
/* The timer has interrupted a Windows program with several threads: every 10 ms it hears of it */
ulong x86_winslice(ulong sp);
ulong x86_winslice(ulong sp)
{
	ulong t = curproc ? curproc->winslice : 0;
	return t && !(ticks & 1) && t - sp > 8192 ? t : 0;      /* not while it hears of the one before */
}
long x86_winproc(ulong op, ulong pid, ulong its, ulong here, ulong n);
long x86_winproc(ulong op, ulong pid, ulong its, ulong here, ulong n)   /* X_WINPROC */
{
	struct proc *q = curproc, *me = curproc;
	if (op == 2) {
		me->winctx = its;
		return 0;
	}
	if (op == 6) {
		me->winslice = here && mp_owns(here - 8192, 8192) ? here : 0;
		return 0;
	}
	if (op == 5) {                          /* a word of its own where the clock is to be */
		if (!mp_owns(its, 4) || its & 3)
			return -40;
		me->winclock[me->winclock[0] != 0] = (volatile ulong *)its;
		return 0;
	}
	if (op == 4) {
		me->winexc = its;
		return 0;
	}
	for (q = procs; q < &procs[NPROC]; q++)
		if (q->state != P_FREE && q->state != P_ZOMBIE && q->pid == (int)pid && (q == me || q->ppid == me->pid))
			break;
	if (q == &procs[NPROC])
		return -20;
	if (op == 3)
		return (long)q->winctx;
	if (op > 1 || its + n < its)
		return -32;
	int there = mp_owned(q, its, n);
	for (int i = 0; i < q->nvmap; i++)
		there |= its >= q->vmap[i].v && n <= q->vmap[i].n && its - q->vmap[i].v <= q->vmap[i].n - n;
	if (!there)
		return -40;
	while (n) {                             /* its addresses hold while its map is in */
		char part[256];
		ulong k = n < sizeof part ? n : sizeof part;
		if (op)
			__builtin_memcpy(part, (const void *)here, k);
		unsigned long s = arch_irq_save();
		if (arch_vmaps)
			arch_vmaps(q->vmap, q->nvmap);
		if (op)
			__builtin_memcpy((void *)its, part, k);
		else
			__builtin_memcpy(part, (const void *)its, k);
		if (arch_vmaps)
			arch_vmaps(me->vmap, me->nvmap);
		arch_irq_restore(s);
		if (!op)
			__builtin_memcpy((void *)here, part, k);
		its += k, here += k, n -= k;
	}
	return 0;
}

/* Named memory of Windows programs (X_WINSHARE) */
long x86_share(ulong op, const char *name, ulong a, ulong n);
long x86_share(ulong op, const char *name, ulong a, ulong n)
{
	static struct { char name[64]; ulong a, n; int pid; } sh[32];
	int spare = -1;
	for (int i = 0; i < 32; i++) {
		int alive = 0, k = 0;
		for (struct proc *q = procs; q < &procs[NPROC]; q++)
			alive |= q->state != P_FREE && q->state != P_ZOMBIE && q->pid == sh[i].pid;
		if (!sh[i].name[0] || !alive) {
			sh[i].name[0] = 0;
			spare = i;
			continue;
		}
		while (k < 63 && sh[i].name[k] && sh[i].name[k] == name[k])
			k++;
		if (sh[i].name[k] != name[k])
			continue;
		if (op)
			return -36;
		((ulong *)a)[0] = sh[i].a;
		((ulong *)a)[1] = sh[i].n;
		return 0;
	}
	if (!op)
		return -33;
	if (spare < 0 || !name[0] || !mp_owns(a, n))
		return -39;
	for (int k = 0; k < 63 && (sh[spare].name[k] = name[k]) != 0; k++)
		;
	sh[spare].a = a;
	sh[spare].n = n;
	sh[spare].pid = curproc->pid;
	return 0;
}
int x86_curpid(void);
int x86_curpid(void) { return curproc ? curproc->pid : 0; }
int x86_parent(void);
int x86_parent(void) { return curproc && curproc->ppid ? curproc->ppid : -1; }
void proc_kill(int pid);
void proc_kill(int pid)                 /* from an interrupt too */
{
	struct proc *p = findpid(pid);
	if (p && p->state != P_ZOMBIE)
		post(p, SIGKILL);
}
int proc_alive(int pid);
int proc_alive(int pid)
{
	const struct proc *p = findpid(pid);
	return p && p->state != P_ZOMBIE;
}

static void ended(struct proc *p, ulong code)
{
	mp_dirty();                             /* its memory is free */
	if (!p->resident)
		snd_ended(p->pid);
	if (raw_ended) {
		raw_ended(p->pid);
		v86_ended(p->pid);
	}
	p->exitcode = code;
	p->mb_mode = MB_NONE;
	p->alarm_tick = 0;
	p->wake_tick = 0;
	for (struct sem *m = sems; m < &sems[NSEM]; m++)
		if (m->used && m->owner == p) {
			m->owner = 0;
			wakeup(m);
		}
	for (struct proc *c = procs; c < &procs[NPROC]; c++)
		if (c->state != P_FREE && c->ppid == p->pid && c != p) {
			if (c->state == P_ZOMBIE)
				c->state = P_FREE;
			else
				c->orphan = 1;
		}
	wakeup(p);                              /* a Pexec 100 parent waiting for its start */
	if (p->orphan) {
		p->state = P_FREE;
	} else {
		p->state = P_ZOMBIE;
		struct proc *parent = findpid(p->ppid);
		if (parent) {
			wakeup(parent);
			post(parent, SIGCHLD);
		}
	}
}

/* Pterm, Pterm0, Ptermres, ^C. GEMDOS is
 * held (the call came through gd_dispatch). Never returns. */
NOASAN void x86_pterm(uint rc)
{
	struct proc *me = curproc;
	if (me == procs)
		kpanic("Pterm from the kernel (rc %u)", rc);
	dojmp(trapD(5, 0x102, -1L));            /* etv_term */
	clksync();
	ufs_exit(me);
	ixterm(run);                            /* close its files, free its memory */
	gd_unlock();
	(void)arch_irq_save();
	ended(me, rc);
	sched();
	kpanic("an ended process ran again");
}

/* Pkill: signal 0 asks whether pid exists. A signal p catches, ignores or
 * has masked waits for p's next return from GEMDOS (proc_ret); one that
 * ends p ends it here, unless p is the caller or holds GEMDOS. */
long pkill(int pid, int sig);
long pkill(int pid, int sig)
{
	struct proc *p = findpid(pid);
	if (sig < 0 || sig >= NSIG)
		return ERANGE;
	if (!p || p->state == P_ZOMBIE)
		return EFILNF;
	if (!sig)
		return 0;
	if (p == procs)
		return EACCDN;
	ulong h = p->handler[sig];
	int kills = sig == SIGKILL ||
	            (h == SIG_DFL && !(DFL_IGNORE & SIGBIT(sig)) && !(p->sigmask & SIGBIT(sig)));
	if (!kills || p == curproc || gd_owner == p) {
		post(p, sig);
		return 0;
	}
	/* Its kernel stack is dropped where it stands: it sleeps or waits for
	 * the CPU outside GEMDOS (GEMDOS never sleeps), so nothing is held. */
	gd_lock();
	PD *save = run;
	run = p->pd;
	ufs_exit(p);
	ixterm(p->pd);
	run = save;
	gd_unlock();
	unsigned long s = arch_irq_save();
	ended(p, (uint)sig << 8);
	arch_irq_restore(s);
	return 0;
}

static long psignal(int sig, ulong h)
{
	struct proc *p = curproc;
	if (sig <= 0 || sig >= NSIG)
		return ERANGE;
	if (sig == SIGKILL || sig == SIGSTOP)
		return EACCDN;
	unsigned long s = arch_irq_save();
	ulong old = p->handler[sig];
	p->handler[sig] = h;
	if (h == SIG_IGN || (h == SIG_DFL && (DFL_IGNORE & SIGBIT(sig))))
		p->sigpend &= ~SIGBIT(sig);
	arch_irq_restore(s);
	return (long)old;
}

/* Called by gd_dispatch as a GEMDOS call returns r. If the program has a
 * signal to take, run its default action or set up the handler's frame on
 * the program's stack, below the call's saved context:
 *
 *   ctx:  ebx esi edi ebp | eip [cs eflags]     the call's own return
 *   rec:  prev-rec, old mask, r, ctx            sigtramp's record
 *   arg:  sig                                   (16-byte aligned)
 *         sigtramp                              the handler's return address
 *   new:  ebx esi edi ebp | handler [cs eflags] what gate.S resumes
 *
 * One handler per return: sigtramp's Psigreturn returns through here too,
 * so the next pending signal follows. */
long proc_ret(long r)
{
	struct proc *p = curproc;
	if (!p || p == procs || p->kdepth)
		return r;
	for (;;) {
		unsigned long s = arch_irq_save();
		ulong d = p->sigpend & ~(p->sigmask & ~UNMASKABLE);
		if (!d) {
			if (p->has_savemask) {          /* Psigpause and nothing came */
				p->sigmask = p->savemask;
				p->has_savemask = 0;
			}
			arch_irq_restore(s);
			return r;
		}
		int sig = __builtin_ctzl(d);
		p->sigpend &= ~SIGBIT(sig);
		ulong h = p->handler[sig];
		arch_irq_restore(s);
		if (sig == SIGKILL || h == SIG_DFL) {
			if (sig != SIGKILL && (DFL_IGNORE & SIGBIT(sig)))
				continue;
			p->kdepth = 1;
			gd_lock();
			x86_pterm((uint)sig << 8);
		}
		if (h == SIG_IGN)
			continue;

#ifdef __x86_64__
		/* Long mode, either ring: the frame always has the caller's
		 * stack. The handler runs there, below the red zone, called by
		 * sigcall_user with the record above it:
		 *   rec:  struct sigrec            (16-byte aligned)
		 *   -8:   sig  -16: handler        what sigcall_user pops */
		{
			unsigned long long *ctx = *(unsigned long long **)((char *)run + PD_CTX);
			ulong usp = (ulong)ctx[C_SP] - 128;
			struct sigrec *rec = (struct sigrec *)((usp - sizeof(struct sigrec)) & ~15UL);
			unsigned long long *call = (unsigned long long *)rec - 2;
			rec->prev = (long)p->sigframe;
			rec->mask = p->has_savemask ? p->savemask : p->sigmask;
			rec->r = r;
			rec->pad = 0;
			for (int i = 0; i < C_N; i++)
				rec->ctx[i] = ctx[i];
			call[0] = h;
			call[1] = (ulong)sig;
			ctx[C_IP] = (ulong)sigcall_user;
			ctx[C_SP] = (ulong)call;
			s = arch_irq_save();
			p->sigframe = (long *)rec;
			p->sigmask = rec->mask | SIGBIT(sig);
			p->has_savemask = 0;
			arch_irq_restore(s);
			return r;
		}
#elif defined(__arm__)
		/* As in long mode: the handler runs on the caller's stack,
		 * below 128 bytes it may use, called by sigcall_user with the
		 * record above it:
		 *   rec:  struct sigrec            (16-byte aligned)
		 *   -8:   handler  -4: sig         what sigcall_user takes */
		{
			ulong *ctx = *(ulong **)((char *)run + PD_CTX);
			ulong usp = ctx[C_SP] - 128;
			struct sigrec *rec = (struct sigrec *)((usp - sizeof(struct sigrec)) & ~15UL);
			ulong *call = (ulong *)rec - 2;
			rec->prev = (long)p->sigframe;
			rec->mask = p->has_savemask ? p->savemask : p->sigmask;
			rec->r = r;
			rec->pad = 0;
			for (int i = 0; i < C_N; i++)
				rec->ctx[i] = ctx[i];
			call[0] = h;
			call[1] = (ulong)sig;
			ctx[C_IP] = (ulong)sigcall_user;
			ctx[C_SP] = (ulong)call;
			ctx[C_PSR] &= ~PSR_THUMB;
			s = arch_irq_save();
			p->sigframe = (long *)rec;
			p->sigmask = rec->mask | SIGBIT(sig);
			p->has_savemask = 0;
			arch_irq_restore(s);
			return r;
		}
#else
		long *ctx = *(long **)((char *)run + PD_CTX);
#ifndef HOSTED
		if (ctx[5] & 3) {
			/* Ring 3: the call's context is on the trap stack and the
			 * handler runs on the program's stack, which gets the
			 * record with a copy of that context (Psigreturn takes it
			 * back from there):
			 *   rec:  prev-rec, old mask, r, ebx esi edi ebp eip cs eflags esp ss
			 *   arg:  sig                       (16-byte aligned)
			 *         sigtramp_user             the handler's return address */
			long *usp = (long *)ctx[7];
			long *arg = (long *)(((ulong)(usp - 13)) & ~15UL);
			long *rec = arg + 1;
			rec[0] = (long)p->sigframe;
			rec[1] = (long)(p->has_savemask ? p->savemask : p->sigmask);
			rec[2] = r;
			for (int i = 0; i < 9; i++)
				rec[3 + i] = ctx[i];
			arg[0] = sig;
			arg[-1] = (long)sigtramp_user;
			ctx[4] = (long)h;
			ctx[7] = (long)(arg - 1);
			s = arch_irq_save();
			p->sigframe = rec;
			p->sigmask = (ulong)rec[1] | SIGBIT(sig);
			p->has_savemask = 0;
			arch_irq_restore(s);
			return r;
		}
#endif
		long *arg = (long *)(((ulong)(ctx - 5)) & ~15UL);
		long *rec = arg + 1;
		rec[0] = (long)p->sigframe;
		rec[1] = (long)(p->has_savemask ? p->savemask : p->sigmask);
		rec[2] = r;
		rec[3] = (long)ctx;
		arg[0] = sig;
		arg[-1] = (long)sigtramp;
		long *n = arg - 1 - RETW - 4;
		for (int i = 0; i < 4 + RETW; i++)
			n[i] = ctx[i];
		n[4] = (long)h;                         /* eip */
		*(long **)((char *)run + PD_CTX) = n;
		s = arch_irq_save();
		p->sigframe = rec;
		p->sigmask = (ulong)rec[1] | SIGBIT(sig);
		p->has_savemask = 0;
		arch_irq_restore(s);
		return r;
#endif
	}
}

/* Psigreturn: the handler is done (sigtramp), or leaves with a longjmp. */
static long psigreturn(void)
{
	struct proc *p = curproc;
	long r = 0;
#ifdef __x86_64__
	struct sigrec *rec = (struct sigrec *)p->sigframe;
	if (rec) {
		/* From sigtramp_user (its rsp at the record): the interrupted
		 * call returns from here, with its own context and value, in
		 * the ring it was called from. What comes back from the stack
		 * may not change that ring, nor flags other than the program's
		 * own. */
		unsigned long long *ctx = *(unsigned long long **)((char *)run + PD_CTX);
		if ((ulong)ctx[C_SP] == (ulong)rec) {
			int ring3 = (ctx[C_CS] & 3) != 0;
			for (int i = 0; i < C_N; i++)
				ctx[i] = rec->ctx[i];
			ctx[C_CS] = ring3 ? 0x1B : 0x08;
			ctx[C_SS] = ring3 ? 0x23 : 0x10;
			ctx[C_FL] = (ctx[C_FL] & 0x0CD5) | 0x202;  /* CF PF AF ZF SF DF OF; IF */
			r = rec->r;
		}
		unsigned long s = arch_irq_save();
		p->sigmask = rec->mask & ~UNMASKABLE;
		p->sigframe = (long *)rec->prev;
		arch_irq_restore(s);
	}
#elif defined(__arm__)
	struct sigrec *rec = (struct sigrec *)p->sigframe;
	if (rec) {
		/* From sigtramp_user (its sp at the record): the interrupted
		 * call returns from here, with its own context and value, in
		 * the mode it was called from. What comes back from the stack
		 * may not change that mode, nor the interrupt mask. */
		ulong *ctx = *(ulong **)((char *)run + PD_CTX);
		if (ctx[C_SP] == (ulong)rec) {
			ulong keep = ctx[C_PSR] & (PSR_MODE | PSR_I | 0x40);
			for (int i = 0; i < C_N; i++)
				ctx[i] = rec->ctx[i];
			ctx[C_PSR] = (ctx[C_PSR] & ~(PSR_MODE | PSR_I | 0x40)) | keep;
			r = rec->r;
		}
		unsigned long s = arch_irq_save();
		p->sigmask = rec->mask & ~UNMASKABLE;
		p->sigframe = (long *)rec->prev;
		arch_irq_restore(s);
	}
#else
	long *rec = p->sigframe;
	if (rec) {
#ifndef HOSTED
		/* From sigtramp_user (the record right above its arguments): the
		 * interrupted call returns from here, with its own context and
		 * value. What comes back from the program's stack may only make
		 * a ring-3 context, with the program's own flags. */
		long *ctx = *(long **)((char *)run + PD_CTX);
		if ((ctx[5] & 3) && (long *)(ctx[7] + 8) == rec) {
			for (int i = 0; i < 9; i++)
				ctx[i] = rec[3 + i];
			ctx[5] = 0x1B;
			ctx[6] = (ctx[6] & 0x0CD5) | 0x202; /* CF PF AF ZF SF DF OF; IF */
			ctx[8] = 0x23;
			r = rec[2];
		}
#endif
		unsigned long s = arch_irq_save();
		p->sigmask = (ulong)rec[1] & ~UNMASKABLE;
		p->sigframe = (long *)rec[0];
		arch_irq_restore(s);
	}
#endif
	return r;
}

/* A ring-3 program faulted. Its handler for the signal, to run at once on
 * its stack at sp, or 0 for none. Taking it puts the default action back:
 * the faulting instruction can't go on, so the handler leaves by longjmp (or
 * returns, and the program ends) and sets itself again. */
unsigned long proc_fault_handler(int sig, unsigned long sp)
{
	struct proc *p = curproc;
	if (!p || p == procs || !p->user || p->handler[sig] <= SIG_IGN)
		return 0;
	if (sp < (ulong)p->pd->p_lowtpa + 512 || sp > (ulong)p->pd->p_hitpa)
		return 0;                       /* no stack to run it on */
	ulong h = p->handler[sig];
	p->handler[sig] = SIG_DFL;
	return h;
}

/* A ring-3 program faulted (arch/pc/cpu.c) and has no handler: it ends by
 * the signal's default action. */
NOASAN void proc_fault(int sig, unsigned long vec, unsigned long eip, unsigned long addr, unsigned long sp)
{
	struct proc *p = curproc;
	if (!p || p == procs)
		kpanic("fault %lu in ring 3 outside a process", vec);
	kprintf("pid %d (%s): exception %lu at %08lx (address %08lx): signal %d\n",
		p->pid, p->name, vec, eip, addr, sig);
	/* Where in the program (offsets as in its .elf), and what on its stack
	 * looks like return addresses, innermost first. */
	ulong text = p->pd->p_tbase, end = text + p->pd->p_tlen;
	if (eip >= text && eip < end) {
		int n = 0;
		kprintf("  at text+%lx, called from", eip - text);
		for (ulong a = sp & ~3UL; a >= (ulong)p->pd->p_lowtpa && a + 4 <= (ulong)p->pd->p_hitpa &&
		     a < sp + 2048 && n < 10; a += 4) {
			ulong v = *(ulong *)a;
			if (v > text + 5 && v < end &&
			    (((uchar *)v)[-5] == 0xE8 || ((uchar *)v)[-2] == 0xFF || ((uchar *)v)[-3] == 0xFF)) {
				kprintf(" %lx", v - text);
				n++;
			}
		}
		kprintf("\n");
	}
	p->kdepth = 1;
	arch_irq_restore(0x200);                /* the exception gate turned them off */
	gd_lock();
	x86_pterm((uint)sig << 8);
}

/* This process goes on as the program at text (the AES's start of an
 * accessory): still in ring 0, as after Super(0), but Super can now take it
 * to ring 3. The 68k runner does; native accessories stay. */
void proc_accessory(void *text)
{
	curproc->user = arch_user_entry((ulong)text);
}

/* Super() (glue.c). Super(1) asks the mode. From ring 3 any other value
 * enters supervisor mode: the program goes on in ring 0 on the same stack,
 * and gets that stack back as its old SSP. From ring 0 it returns a
 * program to ring 3 on that stack; the SSP it passes has no use here. The
 * AES's own processes always run in ring 0. */
long proc_super(long arg)
{
#ifdef __x86_64__
	/* Long mode: the frame has the stack in either ring, so the switch is
	 * the frame's selectors, in place. */
	unsigned long long *ctx = *(unsigned long long **)((char *)run + PD_CTX);
	int ring3 = (ctx[C_CS] & 3) != 0;
	if (arg == 1)
		return ring3 ? 0 : -1;
	if (ring3) {
		ctx[C_CS] = 0x08;
		ctx[C_SS] = 0x10;
		return (long)ctx[C_SP];
	}
	if (!curproc->user)
		return 0;
	ctx[C_CS] = 0x1B;
	ctx[C_SS] = 0x23;
	ctx[C_FL] = (ctx[C_FL] & ~0x3000ULL) | 0x200;  /* IOPL 0 */
	return 0;
#elif defined(__arm__)
	/* The mode is the context's: the program goes on in supervisor mode
	 * on the same stack (arch/pi gives it sp and lr back), or in user
	 * mode again, with interrupts on. */
	ulong *ctx = *(ulong **)((char *)run + PD_CTX);
	int user = (ctx[C_PSR] & PSR_MODE) == PSR_USER;
	if (arg == 1)
		return user ? 0 : -1;
	if (user) {
		ctx[C_PSR] = (ctx[C_PSR] & ~PSR_MODE) | PSR_SVC;
		return (long)ctx[C_SP];
	}
	if (!curproc->user)
		return 0;
	ctx[C_PSR] = (ctx[C_PSR] & ~(PSR_MODE | PSR_I)) | PSR_USER;
	return 0;
#else
	long *ctx = *(long **)((char *)run + PD_CTX);
#ifndef HOSTED
	int ring3 = (ctx[5] & 3) != 0;
	if (arg == 1)
		return ring3 ? 0 : -1;
	if (ring3) {
		long *usp = (long *)ctx[7];
		long *n = usp - 7;                  /* ebx esi edi ebp eip cs eflags */
		for (int i = 0; i < 7; i++)
			n[i] = ctx[i];
		n[5] = 0x08;
		*(long **)((char *)run + PD_CTX) = n;
		return (long)usp;
	}
	struct proc *p = curproc;
	if (!p->user)
		return 0;
	/* The trap stack is empty: this call came from ring 0. */
	long *n = (long *)(p->tstack + TSTACK) - 9;
	for (int i = 0; i < 5; i++)
		n[i] = ctx[i];
	n[5] = 0x1B;
	n[6] = (ctx[6] & ~0x3000L) | 0x200;     /* IOPL 0 */
	n[7] = (long)(ctx + 7);
	n[8] = 0x23;
	*(long **)((char *)run + PD_CTX) = n;
	return 0;
#else
	/* Hosted: every process is "in supervisor mode". */
	if (arg == 1)
		return -1;
	return arg ? 0 : (long)ctx;
#endif
#endif
}

/* Pmsg (MiNT): a writer and a reader of the same mailbox meet; mode 2
 * writes, then reads the reply from 0xFFFF0000 | its pid. */
static long pmsg_read(long id, PMSG *m, int nowait)
{
	struct proc *me = curproc;
	for (struct proc *q = procs; q < &procs[NPROC]; q++)
		if (q->mb_mode == MB_WRITE && q->mb_id == id && q->state == P_SLEEP) {
			m->l1 = q->mb_buf->l1;
			m->l2 = q->mb_buf->l2;
			m->pid = (short)q->pid;
			q->mb_buf->pid = (short)me->pid;
			if (q->mb_reply) {              /* it now waits for the reply */
				q->mb_reply = 0;
				q->mb_mode = MB_READ;
				q->mb_id = (long)(0xFFFF0000UL | (ulong)q->pid);
			} else {
				q->mb_mode = MB_NONE;
				wakeup(&q->mb_mode);
			}
			return 0;
		}
	if (nowait)
		return -1;
	me->mb_mode = MB_READ;
	me->mb_id = id;
	me->mb_buf = m;
	return 1;
}

static long pmsg_write(long id, PMSG *m, int nowait, int reply)
{
	struct proc *me = curproc;
	for (struct proc *q = procs; q < &procs[NPROC]; q++)
		if (q->mb_mode == MB_READ && q->mb_id == id && q->state == P_SLEEP) {
			q->mb_buf->l1 = m->l1;
			q->mb_buf->l2 = m->l2;
			q->mb_buf->pid = (short)me->pid;
			m->pid = (short)q->pid;
			q->mb_mode = MB_NONE;
			wakeup(&q->mb_mode);
			if (!reply)
				return 0;
			return pmsg_read((long)(0xFFFF0000UL | (ulong)me->pid), m, 0);
		}
	if (nowait)
		return -1;
	me->mb_mode = MB_WRITE;
	me->mb_reply = reply;
	me->mb_id = id;
	me->mb_buf = m;
	return 1;
}

static long pmsg(uint mode, long id, PMSG *m)
{
	struct proc *me = curproc;
	int nowait = (mode & 0x8000) != 0;
	long r;
	switch (mode & 0x7fff) {
	case 0: r = pmsg_read(id, m, nowait); break;
	case 1: r = pmsg_write(id, m, nowait, 0); break;
	case 2: r = pmsg_write(id, m, nowait, 1); break;
	default: return EINVFN;
	}
	if (r != 1)
		return r;
	while (me->mb_mode != MB_NONE)          /* registered: wait to be met */
		if (tsleep(&me->mb_mode, 0) == W_SIG && me->mb_mode != MB_NONE) {
			me->mb_mode = MB_NONE;
			me->mb_reply = 0;
			return EINTR;
		}
	return 0;
}

/* Psemaphore: 0 create (and own), 1 destroy, 2 lock (timeout ms, -1 for
 * ever), 3 unlock. */
static struct sem *semfind(long id)
{
	for (struct sem *m = sems; m < &sems[NSEM]; m++)
		if (m->used && m->id == id)
			return m;
	return 0;
}

static long psemaphore(int mode, long id, long timeout)
{
	struct proc *me = curproc;
	struct sem *m = semfind(id);
	switch (mode) {
	case 0:
		if (m)
			return EACCDN;
		for (m = sems; m < &sems[NSEM] && m->used; m++)
			;
		if (m == &sems[NSEM])
			return ENSMEM;
		m->used = 1;
		m->id = id;
		m->owner = me;
		return 0;
	case 1:
		if (!m)
			return ERANGE;
		if (m->owner != me)
			return EACCDN;
		m->used = 0;
		m->owner = 0;
		wakeup(m);
		return 0;
	case 2: {
		if (!m)
			return ERANGE;
		if (m->owner == me)
			return -1;
		ulong end = ticks + ms_ticks((ulong)timeout);
		while (m->owner) {
			if (timeout == 0)
				return EACCDN;
			ulong left = 0;
			if (timeout != -1) {
				if ((long)(end - ticks) <= 0)
					return EACCDN;
				left = end - ticks;
			}
			int w = tsleep(m, left);
			if (!m->used || m->id != id)
				return ERANGE;
			if (w == W_SIG)
				return EINTR;
		}
		m->owner = me;
		return 0;
	}
	case 3:
		if (!m)
			return ERANGE;
		if (m->owner != me)
			return EACCDN;
		m->owner = 0;
		wakeup(m);
		return 0;
	}
	return EINVFN;
}

static long talarm(long sec)
{
	struct proc *p = curproc;
	ulong now = ticks;
	long left = p->alarm_tick ? (long)((p->alarm_tick - now + 199) / 200) : 0;
	if (sec < 0)
		return left;
	p->alarm_tick = sec ? now + (ulong)sec * 200 : 0;
	return left;
}

static long ppause(void)
{
	while (tsleep(&curproc->sigpend, 0) != W_SIG)
		;
	return 0;
}

/* Fopen with MiNT's mode bits: mintlib creates files this way when the
 * MiNT cookie is there. GEMDOS's own Fopen knows the low bits only. */
enum { O_MAPPEND = 0x08, O_MCREAT = 0x200, O_MTRUNC = 0x400, O_MEXCL = 0x800 };

static long osif3(long fn, long x, long y, long z)
{
	long b[4];
	b[0] = fn, b[1] = x, b[2] = y, b[3] = z;
	return osif((volatile int *)b);
}

static long mint_open(char *name, int mode)
{
	gd_lock();
	long r = osif3(0x3D, (long)name, mode & 0x77, 0);
	if (r >= 0 && (mode & O_MCREAT) && (mode & O_MEXCL)) {
		osif3(0x3E, r, 0, 0);
		r = EACCDN;
	} else if (r >= 0 && (mode & O_MTRUNC)) {
		osif3(0x3E, r, 0, 0);
		r = osif3(0x3C, (long)name, 0, 0);
	} else if (r == EFILNF && (mode & O_MCREAT)) {
		r = osif3(0x3C, (long)name, 0, 0);
	}
	if (r >= 0 && (mode & O_MAPPEND))       /* once, not before each write */
		osif3(0x42, 0, r, 2);
	gd_unlock();
	return r;
}

/* gate.S calls this on the process's kernel stack; a[0] is the function. */
/* Calls to GEMDOS from inside the kernel, wherever a program waits (the remote
 * link's, arch/pc/net/remote.c): also while the program is in GEMDOS itself
 * waiting for a key. GEMDOS then holds nothing but its error exit. */
static uint gd_fn;
extern jmp_buf errbuf;

int gd_ready(void)
{
	return curproc && (!gd_owner || (gd_owner == curproc && (gd_fn == 1 || (gd_fn >= 6 && gd_fn <= 8) || gd_fn == 10)));
}

long gd_nested(long *a)
{
	char *here = (char *)__builtin_frame_address(0);
	if (here < gd_kbase || here > gd_ktop)  /* not on GEMDOS's stack: an ordinary call */
		return gemdos((short)a[0], a[1], a[2], a[3], a[4]);
	jmp_buf keep;
	void *owner = gd_owner;
	uint fn = gd_fn;
	__builtin_memcpy(&keep, &errbuf, sizeof keep);
	gd_owner = curproc;
	gd_fn = 0xFFFF;                         /* not again */
	long r = osif((volatile int *)a);
	__builtin_memcpy(&errbuf, &keep, sizeof keep);
	gd_fn = fn;
	if (owner)
		gd_owner = owner;
	else
		gd_unlock();
	return r;
}

long proc_dispatch(long *a)
{
	long r;
	int done;
	struct proc *p = curproc;
	r = ufs_dispatch(a, &done);             /* U:\ and MiNT handles */
	if (done)
		return r;
	switch ((uint)a[0]) {
	case 0x4B:                              /* Pexec */
		if ((uint)a[1] == 0 || (uint)a[1] == 4 || (uint)a[1] == 6 ||
		    (uint)a[1] == 100 || (uint)a[1] == 104 || (uint)a[1] == 106)
			return pexec((int)(uint)a[1], (char *)a[2], (char *)a[3], (char *)a[4]);
		break;
	case 0xFF:                              /* Syield */
		yield();
		return 0;
	case 0x154:                             /* Ssystem (kernel/cookie.c) */
		return k_ssystem((short)a[1], (ulong)a[2], (ulong)a[3]);
	case 0x109:                             /* Pwait */
		return reap(-1, 0, 1);
	case 0x10B:                             /* Pgetpid */
		return p->pid;
	case 0x10C:                             /* Pgetppid */
		return p->ppid;
	case 0x111:                             /* Pkill */
		return pkill((short)a[1], (short)a[2]);
	case 0x112:                             /* Psignal */
		return psignal((short)a[1], (ulong)a[2]);
	case 0x116: {                           /* Psigblock */
		ulong old = p->sigmask;
		p->sigmask |= (ulong)a[1] & ~UNMASKABLE;
		return (long)old;
	}
	case 0x117: {                           /* Psigsetmask */
		ulong old = p->sigmask;
		p->sigmask = (ulong)a[1] & ~UNMASKABLE;
		return (long)old;
	}
	case 0x11A:                             /* Psigreturn */
		return psigreturn();
	case 0x11C:                             /* Pwait3 */
		return reap(-1, (int)(a[1] & 1), 1);
	case 0x120:                             /* Talarm */
		return talarm(a[1]);
	case 0x121:                             /* Pause */
		return ppause();
	case 0x123:                             /* Psigpending */
		return (long)p->sigpend;
	case 0x125:                             /* Pmsg */
		return pmsg((uint)(a[1] & 0xffff), a[2], (PMSG *)a[3]);
	case 0x134:                             /* Psemaphore */
		return psemaphore((short)a[1], a[2], a[3]);
	case 0x136:                             /* Psigpause */
		p->savemask = p->sigmask;
		p->has_savemask = 1;
		p->sigmask = (ulong)a[1] & ~UNMASKABLE;
		return ppause();
	case 0x13A:                             /* Pwaitpid */
		return reap((short)a[1], (int)(a[2] & 1), 1);
	}
	if ((uint)a[0] == 0x3D && ((uint)a[2] & (O_MCREAT | O_MTRUNC | O_MEXCL | O_MAPPEND)))
		return mint_open((char *)a[1], (int)(uint)a[2]);
	if ((uint)a[0] == 0x31)                 /* Ptermres: what it installed may stay */
		p->resident = 1;
	gd_lock();
	gd_fn = (uint)a[0];
	if ((uint)a[0] == 0x31)
		mp_resident((ulong)a[1]);
	r = osif((volatile int *)a);
	switch ((uint)a[0]) {                   /* memory changed hands */
	case 0x44:                              /* Mxalloc */
		if (a[1] != -1)
			mp_xalloc(r, (ulong)a[1], (short)a[2]);
		/* fall through */
	case 0x31: case 0x48: case 0x49: case 0x4A: case 0x4B:
		mp_dirty();
	}
	gd_unlock();
	if (p->starting) {                      /* Pexec 100's parent waits for this */
		p->starting = 0;
		wakeup(p);
	}
	return r;
}

/* gemdos_init: the kernel is process 0 and its PD the root. */
void proc_init(void)
{
	struct proc *p = procs;
	p->pd = run;
	p->pid = 0;
	p->ppid = 0;
	p->state = P_READY;
	p->kdepth = 1;                          /* kernel code is never preempted */
	p->kstack = gd_stack;
	kstacks = arch_big(sizeof *kstacks * (NPROC - 1));
	tstacks = arch_big(sizeof *tstacks * NPROC);
	p->tstack = tstacks[0];
	arch_kstack(p->tstack + TSTACK);
	gd_kbase = gd_stack;
	gd_ktop = gd_stack_top;
	curproc = p;
}

/* ---- the AES in its caller's process (Setexc 0x122; arch/pc/cpu.c) ---------- */
void proc_aesserver(void)               /* the running program's functions are the AES */
{
	if (curproc)
		curproc->aesopen = 1;
}

/* A call from ring 3 begins; sp is where its return address was. 0: too deep. */
int proc_aesenter(ulong ret, ulong sp)
{
	struct proc *p = curproc;
	if (!p || !p->user)
		return 0;
	while (p->aesdepth && p->aesret[p->aesdepth - 1].sp <= sp)
		p->aesdepth--;                  /* it left that one without returning (longjmp) */
	if (p->aesdepth == 8)
		return 0;
	p->aesret[p->aesdepth].ret = ret;
	p->aesret[p->aesdepth++].sp = sp;
	return 1;
}

ulong proc_aesleave(void)               /* the call is over: where to; 0: there was none */
{
	struct proc *p = curproc;
	return p && p->aesdepth ? p->aesret[--p->aesdepth].ret : 0;
}
