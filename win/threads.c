/* Threads of a Windows program: strands of the one process it is to TOS, each with its stack, its block at fs:0 and its
 * FPU registers. One runs until it waits for something; one that only computes is interrupted by the kernel's timer
 * (X_WINPROC 6, `fault' in runwin.c), but never inside this runner, so nothing in here has to fear another strand. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "win.h"
#define F(n) { #n, n }

struct thread {
	struct thread *next;
	struct teb *teb;
	u32 esp, entry, arg, code;
	int over, paused, prio;                 /* it has ended; how often it was suspended */
	void *stack;
	u8 *turn;                               /* where it hears that its time is up: 8 KB */
	u8 fpu[528];
};
static struct thread first, *self = &first, *all = &first;
int nthreads = 1;
static int quiet;                               /* how many waited in vain, one after the other */
static int fx;                                  /* the processor has FXSAVE */

void strand_swap(u32 *was, u32 to);
__asm__("strand_swap: push %ebp; push %ebx; push %esi; push %edi; pushf; mov 24(%esp), %eax; mov 28(%esp), %edx; mov %esp, (%eax); mov %edx, %esp; popf; pop %edi; pop %esi; pop %ebx; pop %ebp; ret");

static void slices(const struct thread *t)      /* the kernel is to interrupt it, if there is anybody else */
{
	(void)trap_14_wllllll(X_WINPROC, 6L, 0L, 0L, nthreads > 1 && t->turn ? (long)(t->turn + 8192) : 0L, 0L, 0L);
}
static void *fpu_of(struct thread *t) { return (void *)(((u32)t->fpu + 15) & ~15u); }
static void go(struct thread *t)
{
	struct thread *was = self;
	if (t == was) return;
	/* Nobody is interrupted until the other one is there: the timer would come to its stack for that, where it may be waiting
	 * itself, and write over what it has there. */
	(void)trap_14_wllllll(X_WINPROC, 6L, 0L, 0L, 0L, 0L, 0L);
	void *a = fpu_of(was), *b = fpu_of(t);
	if (fx) __asm__ volatile("fxsave (%0)" : : "r"(a) : "memory");
	else __asm__ volatile("fnsave (%0)" : : "r"(a) : "memory");
	self = t;
	teb = t->teb;
	u32 sel = (u32)__x86_trap14(0x5613L, (long)teb);        /* X_WINFS */
	__asm__ volatile("mov %w0, %%fs" : : "r"(sel));
	if (fx) __asm__ volatile("fxrstor (%0)" : : "r"(b));
	else __asm__ volatile("frstor (%0)" : : "r"(b));
	strand_swap(&was->esp, t->esp);
	slices(self);                           /* (here is who was away) */
}
static struct thread *next_one(void)            /* the next that may run; this one, if no other */
{
	struct thread *t = self;
	do {
		t = t->next ? t->next : all;
		if (!t->over && !t->paused) return t;
	} while (t != self);
	return self;
}

/* A wait goes in circles through this, asking for itself whether it is over: the others run meanwhile. When all wait, the
 * processor is TOS's for as long. */
void relax(u32 ms)
{
	if (nthreads < 2) { (void)Fselect((u16)(ms ? ms : 1), 0L, 0L, 0L); return; }
	if (++quiet > nthreads) {
		quiet = 0;
		(void)Fselect((u16)(ms ? ms : 1), 0L, 0L, 0L);
	}
	go(next_one());
}
void busy(void) { quiet = 0; }                  /* this wait is over */
void strands_turn(void) { quiet = 0; go(next_one()); }          /* time is up; this one has more to do, so nobody sleeps */

static void tell_dlls(u32 why)                  /* a thread begins, 2, or ends, 3 */
{
	for (struct module *m = modules; m; m = m->next)
		if (m->started && m->entry && !m->driver && !m->nothreads && m != program)
			(void)callw(m->entry, 3, (u32)m->base, why, 0u);
}
static void clear_up(void)                      /* stacks of those that ended */
{
	for (struct thread **e = &all; *e;) {
		struct thread *t = *e;
		if (t->over == 1 && t != self && t != &first) {
			if (t->stack) (void)Mfree(t->stack);
			free(t->teb);
			free(t->turn);
			*e = t->next;
			t->over = 2;                    /* its handle may still ask for its code */
		} else
			e = &t->next;
	}
}
void thread_windows_go(void);                   /* user32.c */
W void ExitThread(u32 code);
W void ExitThread(u32 code)
{
	if (nthreads == 1) win_exit((int)code);
	thread_windows_go();
	tell_dlls(3);
	self->code = code;
	self->over = 1;
	nthreads--;
	busy();
	struct thread *t = next_one();
	if (t == self) win_exit((int)code);
	go(t);
}
static void __attribute__((used)) strand_begin(void)
{
	slices(self);
	__asm__ volatile("fninit; fldcw %0" : : "m"(*(const u16[]){ 0x27F }));
	for (struct module *m = modules; m; m = m->next)        /* __declspec(thread) */
		if (m->tlsdir) {
			const u32 *t = (const u32 *)m->tlsdir;
			u8 *d = calloc(1, t[1] - t[0] + t[4] + 16);
			if (d) memcpy(d, (const void *)t[0], t[1] - t[0]);
			teb->tls[m->tls] = d;
		}
	tell_dlls(2);
	ExitThread((u32)callw(self->entry, 1, self->arg));
}

W HANDLE CreateThread(void *sec, u32 size, u32 entry, u32 arg, u32 how, u32 *id);
W HANDLE CreateThread(void *sec, u32 size, u32 entry, u32 arg, u32 how, u32 *id)
{
	static u32 n = 1;
	(void)sec;
	clear_up();
	struct thread *t = calloc(1, sizeof *t);
	struct teb *b = calloc(1, 2048);
	if (size < 0x40000) size = 0x40000;
	long s = t && b ? Mxalloc((long)size, 3) : 0;
	if (s <= 0) { free(t), free(b); return fail(8); }
	if (nthreads == 1) {
		u32 d, a = 1;
		__asm__("cpuid" : "+a"(a), "=d"(d) : : "ebx", "ecx");
		fx = d >> 24 & 1;
		first.teb = teb;
		if (!first.turn) first.turn = malloc(8192);
	}
	t->stack = (void *)s;
	t->turn = malloc(8192);
	t->entry = entry, t->arg = arg, t->paused = how & 4 ? 1 : 0;
	t->teb = b;
	b->seh = (struct seh *)INVALID;
	b->stackbase = (u32)s, b->stacktop = (u32)s + size;
	b->self = b;
	b->pid = teb->pid, b->tid = teb->pid << 8 | ++n;
	b->tls = calloc(64, sizeof *b->tls);
	b->peb = teb->peb;
	if (fx) __asm__ volatile("fxsave (%0)" : : "r"(fpu_of(t)) : "memory");
	else __asm__ volatile("fnsave (%0); frstor (%0)" : : "r"(fpu_of(t)) : "memory");
	u32 *sp = (u32 *)(b->stacktop - 64);
	*--sp = 0;
	*--sp = (u32)strand_begin;
	for (int i = 0; i < 4; i++) *--sp = 0;
	*--sp = 0x202;
	t->esp = (u32)sp;
	t->next = all->next, all->next = t;
	nthreads++;
	if (id) *id = b->tid;
	slices(self);                           /* its turn comes, whatever this one does */
	return handle_new(H_THREAD, 0, t);
}
int strand_over(void *p, u32 *code) { struct thread *t = p; if (code) *code = t->over ? t->code : 259; return t->over; }
static struct thread *of(HANDLE h)
{
	if (h == INVALID - 1) return self;
	struct handle *p = handle_get(h, H_THREAD);
	return p ? p->p : NULL;
}
u32 strand_pause(HANDLE h, int more)            /* SuspendThread, ResumeThread: how often it was before */
{
	struct thread *t = of(h);
	if (!t) return INVALID;
	u32 was = (u32)t->paused;
	if (more > 0) t->paused++;
	else if (t->paused) t->paused--;
	if (t == self && t->paused) go(next_one());
	return was;
}
W static u32 SuspendThread(HANDLE h) { return strand_pause(h, 1); }
W static u32 TerminateThread(HANDLE h, u32 code)
{
	struct thread *t = of(h);
	if (!t) return 0;
	if (t == self) ExitThread(code);
	if (!t->over) t->over = 1, t->code = code, nthreads--;
	return 1;
}
W static u32 GetExitCodeThread(HANDLE h, u32 *c) { struct thread *t = of(h); if (!t) return 0; (void)strand_over(t, c); return 1; }
W static u32 SetThreadPriority(HANDLE h, int p) { struct thread *t = of(h); if (t) t->prio = p; return 1; }
W static int GetThreadPriority(HANDLE h) { struct thread *t = of(h); return t ? t->prio : 0; }
W static u32 SetPriorityClass(HANDLE h, u32 p) { (void)h, (void)p; return 1; }
W static u32 GetPriorityClass(HANDLE h) { (void)h; return 0x20; }

/* ---- critical sections ------------------------------------------------------------------------ */
W static void InitializeCriticalSection(u32 *c) { memset(c, 0, 24); c[1] = INVALID; }
W static void DeleteCriticalSection(u32 *c) { memset(c, 0, 24); }
W static void EnterCriticalSection(u32 *c)
{
	if (c[3] != teb->tid) {
		while (c[3]) relax(2);
		busy();
		c[3] = teb->tid;
	}
	c[1]++, c[2]++;
}
W static u32 TryEnterCriticalSection(u32 *c) { if (c[3] && c[3] != teb->tid) return 0; c[3] = teb->tid, c[1]++, c[2]++; return 1; }
W static void LeaveCriticalSection(u32 *c)
{
	if (c[3] != teb->tid) return;
	c[1]--;
	if (!--c[2]) c[3] = 0;
}

/* ---- the multimedia timer: a thread each ------------------------------------------------------- */
static struct mmtimer { u32 id, ms, fn, user, how; } mm[16];
W static u32 mm_run(u32 i)
{
	struct mmtimer t = mm[i];
	u32 due = ticks() + t.ms;
	for (;;) {
		while ((s32)(ticks() - due) < 0 && mm[i].id == t.id) relax(due - ticks());
		if (mm[i].id != t.id) return 0;
		busy();
		if (t.how & 0x30) { struct handle *h = handle_get(t.fn, H_EVENT); if (h) h->a = 1; }
		else (void)callw(t.fn, 5, t.id, 0u, t.user, 0u, 0u);
		if (!(t.how & 1)) break;
		due += t.ms;
		if ((s32)(ticks() - due) > 200) due = ticks();  /* it can't keep up */
	}
	if (mm[i].id == t.id) mm[i].id = 0;
	return 0;
}
W u32 timeSetEvent(u32 ms, u32 res, u32 fn, u32 user, u32 how);
W u32 timeSetEvent(u32 ms, u32 res, u32 fn, u32 user, u32 how)
{
	static u32 n;
	(void)res;
	for (u32 i = 0; i < 16; i++)
		if (!mm[i].id) {
			n = (n + 16) & 0xFFFF0;
			if (!n) n = 16;
			mm[i] = (struct mmtimer){ n | i, ms ? ms : 1, fn, user, how };
			HANDLE h = CreateThread(NULL, 0, (u32)mm_run, i, 0, NULL);
			struct handle *p = h ? handle_get(h, 0) : NULL;
			if (!p) { mm[i].id = 0; return 0; }
			p->kind = H_FREE;
			return n | i;
		}
	return 0;
}
W u32 timeKillEvent(u32 id);
W u32 timeKillEvent(u32 id) { if (mm[id & 15].id != id) return 97; mm[id & 15].id = 0; return 0; }

struct fn thread_fns[] = {
	F(CreateThread), F(ExitThread), F(SuspendThread), F(TerminateThread), F(GetExitCodeThread), F(SetThreadPriority), F(GetThreadPriority), F(SetPriorityClass), F(GetPriorityClass),
	F(InitializeCriticalSection), F(DeleteCriticalSection), F(EnterCriticalSection), F(TryEnterCriticalSection), F(LeaveCriticalSection),
};
const int thread_n = sizeof thread_fns / sizeof *thread_fns;
