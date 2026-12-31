/* Virtual 8086 mode (tos/vm86.h). The runner, a program in ring 3, asks for
 * it with an XBIOS call; its registers are put aside and the DOS program's
 * go on the stack in their place. Until the reason to come back, interrupts
 * from it are served as from any program.
 *
 * It has a page directory of its own: the first megabyte is the runner's
 * block, the 64 KB above it that block's start again (an 8086 has no more
 * address lines, and old programs count on it), the rest the kernel's, closed. The kernel itself always runs on the
 * common one, as it keeps the system variables at 0x400.
 *
 * The flag and interrupt instructions, which trap, are done here, with a
 * virtual IF; an INT goes through the program's own vectors. Whatever else
 * traps is the runner's business. */
#ifndef __x86_64__
#include <tos/types.h>
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/fb.h>
#include <tos/kstring.h>
#include <tos/vm86.h>
#include "cpu.h"
#include "io.h"

int x86_curpid(void);
void mp_sync(void);
void proc_kleave(void);

#define NVM   4
#define VM    0x20000u
#define IF    0x200u
#define VFL   (IF | 0x7000u)            /* kept in u->eflags only: IF, IOPL, NT */
#define TFL   0x0CD5u                   /* what the program may set for real: carry to overflow, no TF */

extern ULONG *mmu_dir(void);
extern void tss_io(bool vga, int gus, int mpu, int fm); /* cpu.c */
int gus_ports(int pid);                 /* snd/gus.c */
bool gus_came(int pid);
int mpu_port(void);                     /* snd/mpu.c */
void mpu_quiet(void);
int fm_port(void);                      /* snd/fm.c */
void fm_quiet(void);
extern void ldt_use(const void *t, ULONG bytes);
_Noreturn void v86_go(const void *frame, ULONG bytes);  /* isr.S */

struct v86frame { struct regs r; ULONG es, ds, fs, gs; };
struct slot {
	int pid;                        /* 0: free */
	struct vm86 *u;
	ULONG vga;                      /* as the page table has it */
	struct regs back;               /* the runner's, while the program runs */
};
static struct slot slots[NVM];
static struct { int pid; ULONG v, p[4]; } ems[NVM];     /* where a runner has its expanded memory (X_VMEMS) */
static ULONG dirs[NVM][2][1024] __attribute__((aligned(4096)));
static ULONG ldts[NVM][VM_NLDT][2] __attribute__((aligned(4096)));      /* (whole pages: see v86_tables) */
static int own = -1, own_open = -1;     /* the slot whose program changes its table itself; the entry that is being written */

static void frame(ULONG *t, ULONG mem, int pid)         /* so in its program's first megabyte */
{
	for (int k = 0; k < NVM; k++)
		if (ems[k].pid == pid && ems[k].v >= mem && ems[k].v <= mem + 0xF0000)
			for (ULONG i = 0; i < 16; i++) {
				ULONG v = ems[k].v + i * 4096, p = ems[k].p[i / 4];
				t[(v - mem) >> 12] = (p ? p + (i & 3) * 4096 : v) | 7;
			}
}

static struct slot *mine(void)
{
	int pid = x86_curpid();
	for (int i = 0; i < NVM; i++)
		if (slots[i].pid == pid)
			return &slots[i];
	return NULL;
}

static void v86_unlimit(int i);
void v86_ended(int pid);
void v86_ended(int pid)
{
	for (int i = 0; i < NVM; i++)
		if (ems[i].pid == pid)
			ems[i].pid = 0;
	for (int i = 0; i < NVM; i++)
		if (slots[i].pid == pid) {
			slots[i].pid = 0;
			v86_unlimit(i);
			memset(ldts[i], 0, sizeof ldts[i]);
			if (own == i) {
				own = own_open = -1;
				slots[i].vga = ~0u;     /* the next one there gets a page table of its own */
				arch_prot((ULONG)(uintptr_t)ldts[i], sizeof ldts[i], 0);
				arch_tlbflush();
			}
			mpu_quiet();
			fm_quiet();
		}
}

static void set_cr3(const ULONG *d) { __asm__ volatile("mov %0, %%cr3" : : "r"(d) : "memory"); }

/* ---- protected mode, for DOS extenders (dos/dpmi.c) ----------------------------------
 * The program runs in ring 3 with a table of its own segments, on the same page
 * directory, so it reaches its megabyte and whatever memory the runner may use. Every
 * instruction that needs ring 0, INT included, traps and is the runner's. */

/* A program that looks for its own table (SGDT, SLDT: any may ask) to change segments there itself, as Ultima VIII does all the
 * time. It may read the table, and the kernel's GDT, which leads there. A write traps: it is let through alone, with a single step,
 * and then looked at, since Ultima VIII gives itself ring 0 this way, by a call gate. It gets the same without the ring: a gate
 * to code of ring 3 is a plain far call, and what its code does there traps as ever. One program at a time, until it ends. */
static ULONG own_raw[VM_NLDT][2];       /* the table as the program wrote it */

static void own_clean(ULONG n)          /* entry n, for the processor */
{
	ULONG lo = own_raw[n][0], hi = own_raw[n][1];
	if (hi & 0x8000) {
		if (hi & 0x1000)
			hi = (hi & 0xFFDFFFFFu) | 0x6000;       /* a segment: ring 3's */
		else if ((hi >> 8 & 7) == 4 && (lo >> 16 & 4))
			hi |= 0x6000;                           /* a call gate to a segment of its own */
		else
			hi &= ~0x8000u;                         /* nothing else */
	}
	ldts[own][n][0] = lo;
	ldts[own][n][1] = hi;
}

static void own_pages(ULONG rights)     /* for the program: the first 4 MB have a page table of its own */
{
	ULONG *t = dirs[own][1], l = (ULONG)(uintptr_t)ldts[own];
	for (ULONG i = l >> 12; i < (l + sizeof ldts[0]) >> 12; i++)
		t[i] = (t[i] & ~7u) | rights;
}

static void own_map(void)
{
	struct __attribute__((packed)) { UWORD limit; ULONG base; } g;
	__asm__ volatile("sgdt %0" : "=m"(g));
	ULONG *t = dirs[own][1];
	for (ULONG i = g.base >> 12; i <= (g.base + g.limit) >> 12; i++)
		t[i] = (t[i] & ~7u) | 5;
	own_pages(5);
}

static LONG v86_tables(struct slot *s)
{
	ULONG l = (ULONG)(uintptr_t)ldts[s - slots];
	if (own >= 0 || l >= 0x400000 - sizeof ldts[0])
		return -1;
	ULONG f = arch_irq_save();
	own = (int)(s - slots);
	memcpy(own_raw, ldts[own], sizeof own_raw);
	own_map();
	arch_prot(l, sizeof ldts[0], 1);        /* the runner reads it, too */
	arch_tlbflush();
	arch_irq_restore(f);
	return (LONG)l;
}

LONG v86_ldt(ULONG n, ULONG lo, ULONG hi);
LONG v86_ldt(ULONG n, ULONG lo, ULONG hi)       /* X_VMLDT */
{
	struct slot *s = mine();
	if (s && n == ~0u)
		return v86_tables(s);
	if (!s || n >= VM_NLDT)
		return -1;
	if (lo | hi)
		hi = (hi & 0xFFDFFFFF) | 0x7000;        /* ring 3, not a system segment */
	ULONG f = arch_irq_save();
	ldts[s - slots][n][0] = lo;
	ldts[s - slots][n][1] = hi;
	if (own == s - slots) {
		own_raw[n][0] = lo;
		own_raw[n][1] = hi;
	}
	arch_irq_restore(f);
	return 0;
}

/* A selector the processor would refuse must not reach a segment register here: the
 * exception would be the kernel's. */
static ULONG good(const struct slot *s, ULONG sel, int what)    /* 0 data, 1 code, 2 stack */
{
	sel &= 0xFFFF;
	if (!(sel & ~3u) && !what)
		return 0;
	if ((sel & ~3u) == 0x40 && !what)
		return sel;
	const ULONG *d = ldts[s - slots][sel >> 3 & (VM_NLDT - 1)];
	if ((what ? (sel & 7) != 7 : !(sel & 4)) || sel >> 3 >= VM_NLDT || !(d[1] & 0x8000))
		return 0;
	bool code = d[1] & 0x800, rw = d[1] & 0x200;
	if (what == 1 ? !code || (d[1] & 0x400) : what == 2 ? code || !rw : code && !rw)
		return 0;
	return sel;
}

static bool inside(const struct slot *s, ULONG sel, ULONG off)
{
	const ULONG *d = ldts[s - slots][sel >> 3];
	ULONG limit = (d[0] & 0xFFFF) | (d[1] & 0xF0000);
	return off <= (d[1] & 0x800000 ? limit << 12 | 0xFFF : limit);
}

static _Noreturn void leave(struct slot *s, LONG why);

static _Noreturn void run_pm(struct slot *s)
{
	static struct regs f;
	struct vm86 *u = s->u;
	ULONG cs = good(s, u->cs, 1), ss = good(s, u->ss, 2);
	if (!cs || !ss || !inside(s, cs, u->eip)) {
		u->vec = 13;
		u->err = !cs ? u->cs & 0xFFFC : !ss ? u->ss & 0xFFFC : 0;
		leave(s, VM_TRAP);
	}
	mp_sync();                                      /* its memory is the runner's */
	set_cr3(dirs[s - slots][0]);
	tss_io(s->vga, gus_ports(s->pid), mpu_port(), fm_port());
	ldt_use(ldts[s - slots], sizeof ldts[0]);
	f = (struct regs){ .edi = u->edi, .esi = u->esi, .ebp = u->ebp, .ebx = u->ebx, .edx = u->edx, .ecx = u->ecx,
	                   .eax = u->eax, .eip = u->eip, .cs = cs,
	                   .eflags = (u->eflags & TFL) | (u->step && !(u->eflags & IF) ? 0x100u : 0) | IF | 2, .useresp = u->esp,
	                   .ss = ss, .ds = good(s, u->ds, 0), .es = good(s, u->es, 0), .fs = good(s, u->fs, 0),
	                   .gs = good(s, u->gs, 0) };
	v86_go(&f, sizeof f);
}

/* ---- the speed limiter --------------------------------------------------------------
 * Games from before 1990 count on a slow processor. A few thousand instructions a millisecond: one by one, with the
 * processor's single step, and what a tick may have is counted. More: at full speed, for a moment out of every
 * millisecond (or longer, when the moment would be too short for the timer), and the rest of it the processor sleeps.
 * Other programs, sound and mouse get their time as ever. */
ULONG pit_part(void);
void pit_pieces(bool on);
bool pit_cut(void);
void pit_after(ULONG n);

void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r);

extern ULONG pit_turns;                 /* cpu.c: somebody else may have set it since */
static struct lim { ULONG speed, was, armed, turn, on, ratio, until, used, in, begun, own, hz, left, late; bool step, asleep, inside; } lim[NVM];      /* used: its own time, not what is done for it */

/* Its own time is counted in the processor's cycles, if it can, and without the way into the program and back: while a
 * game loads that is most of it, thousands of short visits, and it would pay for them with its whole share. */
static ULONG cycles;                    /* for one count of the timer (0.84 us); 0: a processor without a counter */
static ULONG way;                       /* what a visit costs that does nothing: the shortest one seen */
static ULONG tsc(void) { ULONG lo; __asm__ volatile("rdtsc" : "=a"(lo) : : "edx"); return lo; }

static ULONG out_c, out_t;              /* when the program was interrupted, by both clocks */

static ULONG card_time = 256;                /* of 1024: how much of the time counts while a program works on the card */
static ULONG steps = 4000;               /* so many single steps a millisecond, at most: found out below */

static ULONG fastest(void)              /* of this processor, about: with a bit of everything games do */
{
	static ULONG most;
	if (!most) {
		static ULONG cell[4];
		ULONG f = arch_irq_save(), d = 0, id[4] = { 0 }, c0 = 0;
		pc_cpuid(1, 0, id);
		for (ULONG n = 100; pit_part() < 3500 && n < 40000000; n *= 4) {        /* looking at the clock takes long: only before and after */
			ULONG c = n, x, y, p = pit_part();
			if (id[3] & 16)
				c0 = tsc();
			__asm__ volatile("1: mov (%3), %1; add %1, %2; mov %2, 4(%3); push %1; xor $5, %2; cmp %2, 8(%3); je 2f; pop %1; "
			                 "shr $1, %1; mov %1, (%3); jmp 3f; 2: pop %1; 3: dec %0; jnz 1b"
			                 : "+r"(c), "=&r"(x), "=&r"(y) : "r"(cell) : "cc", "memory");
			ULONG c1 = id[3] & 16 ? tsc() - c0 : 0, q = pit_part();
			if (q >= p && (d = q - p) > 400) {
				cycles = c1 / d;
				way = 2 * cycles;
				most = n / d * 13 * 1193 + n % d * 13 * 1193 / d;
				break;
			}
		}
		arch_irq_restore(f);
		if (!most)
			return 0;                       /* (too near to a tick: the next time) */
		if (most > 1000000)
			most /= 3;              /* (several at once: games' code is not so easy for it) */
		if (most < 1000)
			most = 1000;
	}
	return most;
}

static void v86_unlimit(int n)
{
	bool any = false;
	memset(&lim[n], 0, sizeof lim[n]);
	for (int i = 0; i < NVM; i++)
		any |= slots[i].pid && lim[i].on;
	pit_pieces(any);
}

static ULONG now(void) { return sv.hz_200 * 5966 + pit_part(); }

static void limits(struct slot *s, struct lim *l)       /* the speed was changed */
{
	ULONG v = s->u->speed, m = fastest();
	if (!v && l->on && pit_cut()) {         /* a moment without (the BIOS): the account stays open */
		l->speed = s->u->pm << 31;
		return;
	}
	if (v && l->on && l->was == (v | s->u->pm << 31)) {
		l->speed = l->was;
		return;
	}
	s->u->fastest = m;
	if (!m)
		return;                         /* (the next time) */
	l->was = l->speed = v | s->u->pm << 31;
	l->late = 0;
	l->on = 0;
	l->step = false;
	if (v && v < m - m / 10) {
		if (v <= steps && !s->u->pm) {
			l->step = true;
			l->left = v * 5;
			l->hz = sv.hz_200;
		} else {
			if (m > 1000000)                /* a fast one begins every turn with cold caches: a third, as measured */
				m /= 3;
			else                            /* and games' code is slower than fastest()'s: Wing Commander's opening, beside DOSBox's */
				m = m / 5 * 2;
			if (cycles) {                   /* one access in four instructions, say: how long do they take without it? */
				ULONG some = 4 * 1193 * cycles / (m / 1024 + 1), one = ~0u;     /* cycles for four, times 1024 */
				for (int i = 0; i < 4; i++) {
					ULONG t = tsc();
					(void)inb(0x3CC);
					t = tsc() - t;
					if (t < one)
						one = t;
				}
				card_time = some / (some / 1024 + one + 1);
				card_time = card_time < 1 ? 1 : card_time > 256 ? 256 : card_time;
			}
			ULONG on = v >= m ? 1193 : v < 1000000 ? 1193 * v / m : 1193 / 2;
			l->on = on < 36 ? 36 : on;      /* 30 microseconds, or a part of the millisecond: shorter, and it only warms up */
			l->ratio = m / (v / 16 + 1);    /* 16 times what the pause and it are to be together */
			l->used = l->own = 0;
			l->armed = l->begun = now();
			l->asleep = false;
		}
	}
	bool any = false;
	for (int i = 0; i < NVM; i++)
		any |= slots[i].pid && lim[i].on;
	pit_pieces(any);
}

static _Noreturn void leave(struct slot *s, LONG why);

static bool calm(void);                 /* a program is timing the joystick */
static void slow(struct slot *s)        /* before the program goes on: is it its turn? */
{
	struct lim *l = &lim[s - slots];
	if (l->speed != (s->u->speed | s->u->pm << 31))
		limits(s, l);
	if (l->step && s->u->speed) {
		if (l->hz != sv.hz_200) {
			ULONG all = s->u->speed * 5;
			l->hz = sv.hz_200;
			/* it never gets that far: this processor can't step so fast */
			l->late = l->left > all / 8 && l->left < all ? l->late + 1 : 0;
			if (l->late == 20) {
				steps = (all - l->left) / 5;
				l->speed = ~0u;
				limits(s, l);
				if (!l->step)
					goto turns;
			}
			l->left = all;
		}
		while (!l->left && !calm()) {
			__asm__ volatile("sti; hlt; cli" : : : "memory");
			if (l->hz != sv.hz_200)
				leave(s, VM_TICK);
		}
		return;
	}
turns:
	if (!l->on || !s->u->speed || calm())
		return;
	while (!pit_cut()) {                            /* from the next tick on: until then it would run free */
		ULONG h = sv.hz_200;
		__asm__ volatile("sti; hlt; cli" : : : "memory");
		if (h != sv.hz_200)
			leave(s, VM_TICK);
	}
	ULONG t = now(), hz = sv.hz_200;
	if (!l->asleep && l->used >= l->on) {           /* (used is what it really was: the timer can be late) */
		ULONG off = (l->used < 6000 ? l->used : 6000) * l->ratio / 16, gone = t - l->begun;
		off = off > gone ? off - gone : 0;      /* (what was done for it meanwhile was a pause, too) */
		l->used = l->own = 0;
		l->asleep = true;
		l->until = t + (off > 30000 ? 30000 : off);
		l->armed = t;
	}
	while (l->asleep) {
		if ((LONG)(l->until - t) <= 0) {
			l->asleep = false;
			l->begun = t;
			break;
		}
		pit_after(l->until - t);
		__asm__ volatile("sti; hlt; cli" : : : "memory");
		if (hz != sv.hz_200)
			leave(s, VM_TICK);
		t = now();
	}
	if ((LONG)(l->armed - t) <= 0 || l->turn != pit_turns) {                /* else the timer is still set for this turn: setting it takes longer than many a call */
		pit_after(l->on - l->used);
		t = now();
		l->armed = t + l->on - l->used;
		l->turn = pit_turns;
	}
	l->in = cycles ? tsc() : t;             /* (setting the timer takes as long as a short turn) */
	l->inside = true;
}

/* A single step's trap. True: on with the next instruction. */
/* The time goes by the processor's speed, but a port or the graphics card's memory takes as long as hundreds of
 * instructions, and a game that sets all colours or copies a picture would wait for ever. Where it was interrupted tells
 * what it was doing, more often than not: the interrupt comes when the slow instruction is through. */
static ULONG stalls(const struct vm86 *u, const struct regs *r, ULONG ds, ULONG es)         /* how much of the time counts, of 1024 */
{
	const UBYTE *q = (const UBYTE *)(uintptr_t)(u->mem + ((((r->cs & 0xFFFF) << 4) + (r->eip & 0xFFFF)) & 0xFFFFF));
	if ((r->eip & 0xFFFF) >= 2 && ((q[-1] >= 0xEC && q[-1] <= 0xEF) || (q[-2] >= 0xE4 && q[-2] <= 0xE7)))
		/* Who waits for the retrace is to see it: it is there for 64 us, and a pause of a millisecond would miss it. */
		return q[-1] >= 0xEC && q[-1] <= 0xED && (r->edx & 0xFFFF) == 0x3DA ? 0 : card_time < 64 ? card_time : 64;    /* after IN or OUT */
	const UBYTE *p = q;
	if (*p == 0x26 || *p == 0x2E || *p == 0x66)
		p++;
	bool rep = *p == 0xF3 || *p == 0xF2, vga = es >= 0xA000 && es < 0xC000;
	if (rep && (p[1] & 0xFC) == 0x6C)
		return card_time < 64 ? card_time : 64;           /* within REP INS or OUTS */
	if (rep && vga && (p[1] & 0xF4) == 0xA4)
		return card_time < 64 ? card_time : 64;           /* within REP MOVS or STOS to the card */
	return vga || (ds >= 0xA000 && ds < 0xC000) ? card_time : 1024;
}

void v86_out(void);
void v86_out(void)                      /* first of all: what comes now is not its own time */
{
	if (cycles)
		out_c = tsc();
	else
		out_t = now();
}

/* A write to its table: true if the program can go on. */
bool v86_table(struct regs *r);
bool v86_table(struct regs *r)
{
	if (own < 0 || (r->eflags & VM) || mine() != &slots[own])
		return false;
	if (own_open >= 0) {                    /* it is done, or something came up */
		for (int n = own_open; n < own_open + 2 && n < VM_NLDT; n++) {
			memcpy(own_raw[n], ldts[own][n], 8);
			own_clean((ULONG)n);
		}
		own_open = -1;
		own_pages(5);
		set_cr3(dirs[own][0]);
		r->eflags &= ~0x100u;
		if (r->vec == 1) {              /* a register with a segment that is no longer one would trap in the kernel */
			r->ds = good(&slots[own], r->ds, 0);
			r->es = good(&slots[own], r->es, 0);
			r->fs = good(&slots[own], r->fs, 0);
			r->gs = good(&slots[own], r->gs, 0);
			return true;
		}
		return false;
	}
	if (r->vec != 14 || (r->err & 7) != 7)
		return false;
	ULONG a, l = (ULONG)(uintptr_t)ldts[own];
	__asm__ volatile("mov %%cr2, %0" : "=r"(a));
	if (a < l || a >= l + sizeof ldts[0])
		return false;
	own_open = (int)((a - l) >> 3);
	for (int n = own_open; n < own_open + 2 && n < VM_NLDT; n++)
		memcpy(ldts[own][n], own_raw[n], 8);
	own_pages(7);
	set_cr3(dirs[own][0]);
	r->eflags |= 0x100;
	return true;
}

bool v86_step(struct regs *r);
bool v86_step(struct regs *r)
{
	if (!(r->eflags & VM))
		return false;
	struct slot *s = mine();
	if (!s || !lim[s - slots].step)
		return false;
	struct lim *l = &lim[s - slots];
	if (l->left && --l->left)
		return true;
	return false;
}

static _Noreturn void run(struct slot *s)       /* from u's registers; interrupts are off */
{
	slow(s);
	if (s->u->pm)
		run_pm(s);
	static struct v86frame f;
	const struct vm86 *u = s->u;
	f.r = (struct regs){ .edi = u->edi, .esi = u->esi, .ebp = u->ebp, .ebx = u->ebx, .edx = u->edx, .ecx = u->ecx,
	                     .eax = u->eax, .eip = u->eip & 0xFFFF, .cs = u->cs & 0xFFFF,
	                     .eflags = (u->eflags & TFL) | (lim[s - slots].step ? 0x100u : 0) | VM | IF | 2, .useresp = u->esp, .ss = u->ss & 0xFFFF };
	f.es = u->es & 0xFFFF;
	f.ds = u->ds & 0xFFFF;
	f.fs = u->fs & 0xFFFF;
	f.gs = u->gs & 0xFFFF;
	set_cr3(dirs[s - slots][0]);
	tss_io(s->vga, gus_ports(s->pid), mpu_port(), fm_port());
	v86_go(&f, sizeof f);
}

static _Noreturn void leave(struct slot *s, LONG why)
{
	s->back.eax = (ULONG)why;
	mp_sync();
	v86_go(&s->back, sizeof s->back);
}

/* The XBIOS call: r is the runner's frame. */
LONG v86_enter(struct regs *r, struct vm86 *u);
LONG v86_enter(struct regs *r, struct vm86 *u)
{
	ULONG *common = mmu_dir();
	ULONG at = (ULONG)(uintptr_t)u;
	if (!common || !(r->cs & 3) || (at & 3) || at < sv.membot || at > sv.phystop - sizeof *u || (u->mem & 0xFFF) ||
	    u->mem < sv.membot || u->mem > sv.phystop - 0x100000)
		return -32;
	struct slot *s = mine();
	for (int i = 0; !s && i < NVM; i++)
		if (!slots[i].pid)
			s = &slots[i];
	if (!s)
		return -39;                             /* ENSMEM */
	(void)arch_irq_save();
	s->pid = x86_curpid();
	s->u = u;
	s->back = *r;
	ULONG *dir = dirs[s - slots][0], *t = dirs[s - slots][1];
	const ULONG *low = (const ULONG *)(uintptr_t)(common[0] & ~0xFFFu);
	if (s->vga != u->vga || dir[0] != ((ULONG)(uintptr_t)t | 7) || t[0] != (u->mem | 7) || memcmp(dir + 1, common + 1, 1023 * 4)) {
		memcpy(dir, common, 4096);
		dir[0] = (ULONG)(uintptr_t)t | 7;
		for (ULONG i = 0; i < 1024; i++)
			t[i] = i < 256 + 16 ? (u->mem + (i & 255) * 4096) | 7 : low[i] & ~4u;
		frame(t, u->mem, s->pid);
		if (own == s - slots)
			own_map();
		s->vga = u->vga;
		if (u->vga) {
			for (ULONG i = 0xA0; i < 0xC0; i++)
				t[i] = i << 12 | 0x1F;          /* the card's memory, not cached */
		}
	}
	if (gus_came(s->pid))
		return VM_HWIRQ;
	proc_kleave();                                  /* as if the call had returned */
	run(s);
}

void v86_frame(ULONG v, const ULONG *p);
void v86_frame(ULONG v, const ULONG *p)
{
	int pid = x86_curpid(), k;
	for (k = 0; k < NVM && ems[k].pid != pid; k++)
		;
	for (int i = 0; k == NVM && i < NVM; i++)
		if (!ems[i].pid)
			k = i;
	if (k == NVM)
		return;
	ems[k].pid = pid;
	ems[k].v = v;
	memcpy(ems[k].p, p, sizeof ems[k].p);
	for (int i = 0; i < NVM; i++)
		if (slots[i].pid == pid && slots[i].u)
			frame(dirs[i][1], slots[i].u->mem, pid);
}

/* ---- traps from the program ------------------------------------------------------- */

static UBYTE *lin(const struct vm86 *u, ULONG seg, ULONG off)
{
	return (UBYTE *)(uintptr_t)(u->mem + ((((seg & 0xFFFF) << 4) + (off & 0xFFFF)) & 0xFFFFF));
}
static ULONG get16(const struct vm86 *u, ULONG seg, ULONG off) { return *lin(u, seg, off) | (ULONG)*lin(u, seg, off + 1) << 8; }
static void push16(struct vm86 *u, ULONG v)
{
	ULONG sp = (u->esp - 2) & 0xFFFF;
	u->esp = (u->esp & 0xFFFF0000u) | sp;
	*lin(u, u->ss, sp) = (UBYTE)v;
	*lin(u, u->ss, sp + 1) = (UBYTE)(v >> 8);
}
static ULONG pop16(struct vm86 *u)
{
	ULONG v = get16(u, u->ss, u->esp);
	u->esp = (u->esp & 0xFFFF0000u) | ((u->esp + 2) & 0xFFFF);
	return v;
}

static void vector(struct vm86 *u, ULONG n)
{
	push16(u, (u->eflags & 0xFFFF) | 2);
	push16(u, u->cs);
	push16(u, u->eip);
	u->eflags &= ~IF;
	u->eip = get16(u, 0, n * 4);
	u->cs = get16(u, 0, n * 4 + 2);
}

/* An AdLib port, by IN AL,DX or OUT DX,AL: true if that is done (tos/vm86.h) */
static bool opl_quick(struct vm86 *u, UBYTE op, ULONG *eax, ULONG dx)
{
	dx &= 0xFFFF;
	if (!(u->oplst & 0x100) || !((dx & 0xFFFC) == 0x388 || (dx & 0xFFFC) == 0x220 || (dx & 0xFFFE) == 0x228))
		return false;
	if (op == 0xEC) {
		*eax = (*eax & 0xFFFFFF00u) | (dx & 1 ? 0 : u->oplst & 0xFF);
		return true;
	}
	ULONG v = *eax & 0xFF;
	if (u->opln >= VM_NOPL || ((dx & 1) && u->oplreg >= 2 && u->oplreg <= 4))      /* full, or its timers */
		return false;
	if (!(dx & 1))
		u->oplreg = v | (dx & 2 ? 0x100 : 0);
	u->oplq[u->opln++] = dx << 8 | v;
	return true;
}

/* The game port, for programs. They take an axis's time in one of two ways. Most count how often they read until the
 * bit falls: they get as many reads as a PC of that speed would do, exactly, however fast this one is. Some look at
 * the timer meanwhile: for them real time goes by, and the speed limiter keeps still until they have it (slow()). */
#include <tos/joy.h>
bool joy_get(struct joy *j);
static struct { bool there, busy, clock, timed; int other; UBYTE buttons, axes; ULONG reads, begun, n[4]; } gp;
static ULONG joy_calm;                  /* no pauses until then */
static bool calm(void) { return joy_calm && (LONG)(joy_calm - now()) > 0; }

static void joy_begin(const struct vm86 *u)
{
	struct joy j = { .size = sizeof j };
	ULONG v = u->speed && u->speed < 4000 ? u->speed : 4000;
	if (u->fastest && u->fastest / 20 < v)
		v = u->fastest / 20;
	v = v < 480 ? 60 : v / 8;               /* reads a millisecond: about eight instructions for each */
	gp.there = joy_get(&j);
	gp.buttons = (UBYTE)(~(ULONG)j.buttons << 4);
	gp.other = gp.clock != gp.timed ? gp.other + 1 : 0;     /* twice in a row: music may look at the timer, too */
	if (gp.other == 2) {
		gp.timed = gp.clock;
		gp.other = 0;
	}
	gp.clock = false;
	gp.busy = true;
	gp.axes = (UBYTE)j.axes;
	gp.reads = 0;
	for (int i = 0; i < 4; i++) {           /* 24 to 1124 us, as 0 to 100 kOhm */
		ULONG us = 24 + (ULONG)(j.axis[i] + 512) * 1100 / 1023;
		gp.n[i] = !(j.axes >> i & 1) ? ~0u : gp.timed ? us * 1193 / 1000 : us * v / 1000 + 1;
	}
	gp.begun = now();
	joy_calm = gp.timed ? gp.begun + 2000 : 0;
}

static ULONG joy_port(void)
{
	ULONG v = gp.buttons, n = gp.timed ? now() - gp.begun : gp.reads++;
	if (!gp.there)
		return 0xFF;
	for (int i = 0; i < 4; i++)
		if (n < gp.n[i])
			v |= 1u << i;
	gp.busy = (v & gp.axes) != 0;
	return v;
}

/* The timer's channel 0 and the sound's place, by IN AL or OUT of AL: true if that is done */
ULONG pit_part(void);                   /* cpu.c: how much of the 200 Hz tick has gone, of 5966 */
static bool pit_quick(struct vm86 *u, bool in, ULONG port, ULONG *eax)
{
	ULONG v;
	switch (port & 0xFFFF) {
	case 0x43:
		if (in || (*eax & 0xF0) || !u->pitdiv)      /* latch channel 0; no more */
			return false;
		goto latch;
	case 0x40:
		if (!in || !u->pitdiv)
			return false;
		if (!(u->pitst & 1)) {
latch:                  gp.clock |= gp.busy;
			v = u->pitcount + (sv.hz_200 - u->pithz) * 5966 + pit_part();
			if (v >= u->pitdiv)             /* its interrupt comes with the next tick: not before that */
				v = u->pitdiv - 1;
			u->pitlatch = u->pithalf ? u->pitdiv - (v * 2) % u->pitdiv : u->pitdiv - v;
			if (!in) {
				u->pitst = 1;
				return true;
			}
		}
		v = u->pitst & 2 ? u->pitlatch >> 8 : u->pitlatch;
		u->pitst = u->pitst & 2 ? 0 : u->pitst | 2;
		break;
	case 0x201:
		if (!in) {
			joy_begin(u);
			return true;
		}
		v = joy_port();
		break;
	case 0x0C:
		if (in || !(u->dma1 & 0x10000))
			return false;
		u->dmaflip = 0;
		return true;
	case 0x03:
		if (!in || !(u->dma1 & 0x10000))
			return false;
		v = u->dmaflip ? u->dma1 >> 8 : u->dma1;
		u->dmaflip ^= 1;
		break;
	case 0x22E:
		if (!in || !(u->sb22e & 0x100))
			return false;
		v = u->sb22e;
		break;
	default:
		return false;
	}
	*eax = (*eax & 0xFFFFFF00u) | (v & 0xFF);
	return true;
}

static bool simple(struct vm86 *u)      /* the instruction at cs:eip, if it is one of these */
{
	ULONG ip = u->eip, wide = 0, f;
	UBYTE op = *lin(u, u->cs, ip++);
	if (op == 0x66) {
		wide = 1;
		op = *lin(u, u->cs, ip++);
	}
	switch (op) {
	case 0xFA: u->eflags &= ~IF; break;
	case 0xFB: u->eflags |= IF; break;
	case 0x9C:
		if (wide)
			push16(u, 0);
		/* IOPL 3 whatever the program made it, as under Windows or EMM386: how
		 * DOS extenders (DOS/32A) tell virtual 8086 mode and ask for DPMI */
		push16(u, (u->eflags & 0xFFFF) | 0x3002);
		break;
	case 0x9D:
		f = pop16(u);
		if (wide)
			(void)pop16(u);
		u->eflags = f & (TFL | VFL);
		break;
	case 0xCF:
		ip = pop16(u);
		if (wide)
			(void)pop16(u);
		u->cs = pop16(u);
		if (wide)
			(void)pop16(u);
		f = pop16(u);
		if (wide)
			(void)pop16(u);
		u->eflags = f & (TFL | VFL);
		break;
	case 0xCD: f = *lin(u, u->cs, ip++); u->eip = ip & 0xFFFF; vector(u, f); return true;
	case 0xCC: u->eip = ip & 0xFFFF; vector(u, 3); return true;
	case 0xCE: u->eip = ip & 0xFFFF; vector(u, 4); return true;
	case 0xEC: case 0xEE:
		f = u->eax;
		if (!opl_quick(u, op, &f, u->edx) && !pit_quick(u, op == 0xEC, u->edx, &f))
			return false;
		u->eax = f;
		break;
	case 0xE4: case 0xE6:
		f = u->eax;
		if (!pit_quick(u, op == 0xE4, *lin(u, u->cs, ip++), &f))
			return false;
		u->eax = f;
		break;
	default: return false;
	}
	u->eip = ip & 0xFFFF;
	return true;
}

/* CLI, STI and what follows a CLI in protected mode, without leaving the program's page
 * tables: games do this thousands of times a second. In ring 3 CLI and STI trap, but
 * POPF and IRET leave IF alone and say nothing, and most programs end with them what
 * CLI began. So after a CLI in 32-bit code the program goes step by step for a while,
 * and its PUSHF, POPF and IRET are looked at. False: the long way. */
static bool woken;                      /* a POPF has just let a waiting interrupt in: v86_trap */
bool v86_quick(struct regs *r);
bool v86_quick(struct regs *r)
{
	if (!(r->cs & 4) || (r->eflags & VM) || (r->vec != 13 && r->vec != 1))
		return false;
	struct slot *s = mine();
	if (!s)
		return false;
	struct vm86 *u = s->u;
	const ULONG (*t)[2] = (const ULONG (*)[2])ldts[s - slots];
	const ULONG *cd = t[r->cs >> 3], *sd = t[(r->ss & 0xFFFF) >> 3];
#define BASE(d) ((d)[0] >> 16 | ((d)[1] & 0xFF) << 16 | ((d)[1] & 0xFF000000u))
	ULONG a = BASE(cd) + r->eip;
	/* memory of the program's: the megabyte, or RAM of ours */
	if (!(a < 0xA0000 || (a >= sv.membot && a < sv.phystop - 4)))
		return false;
	const UBYTE *c = (const UBYTE *)(uintptr_t)a;
	bool wide = cd[1] & 0x400000, big = sd[1] & 0x400000;
	if (r->vec == 13) {
		if (*c == 0xFA) {
			if (u->eflags & IF)
				u->step = wide ? 10000 : 0;     /* 16-bit code is the extender's own */
			u->eflags &= ~IF;
		} else if (*c == 0xFB) {
			u->eflags |= IF;
			u->step = 0;
			if (u->pending)
				return false;                   /* (again, for the runner: harmless) */
		} else if (*c == 0xEC || *c == 0xEE) {
			if (!opl_quick(u, *c, &r->eax, r->edx) && !pit_quick(u, *c == 0xEC, r->edx, &r->eax))
				return false;
		} else if (*c == 0xE4 || *c == 0xE6) {
			if (!pit_quick(u, *c == 0xE4, c[1], &r->eax))
				return false;
			r->eip++;
		} else
			return false;
		r->eip++;
		r->eflags = (r->eflags & ~0x100u) | (u->step ? 0x100u : 0);
		return true;
	}
	if (!u->step || (u->eflags & IF))
		return false;
	u->step--;
	ULONG len = 1;
	if (*c == 0x66) {
		wide = !wide;
		c++;
		len = 2;
	}
	if (*c == 0x9C || *c == 0x9D || *c == 0xCF) {
		ULONG sp = big ? r->useresp : r->useresp & 0xFFFF, n = wide ? 4 : 2, at = BASE(sd) + sp;
		if (!(at - 4 < 0x9FFF0 || (at >= sv.membot + 4 && at < sv.phystop - 16)))
			return false;
		if (*c == 0x9C) {
			ULONG f = (r->eflags & TFL) | (u->eflags & VFL) | 2;
			if (wide)
				*(ULONG *)(uintptr_t)(at - 4) = f;
			else
				*(UWORD *)(uintptr_t)(at - 2) = (UWORD)f;
			r->eip += len;
			r->useresp -= n;
		} else {
			ULONG f = *(const UWORD *)(uintptr_t)(*c == 0x9D ? at : at + 2 * n);
			if (*c == 0x9D) {
				r->eflags = (r->eflags & ~TFL) | (f & TFL);
				r->eip += len;
				r->useresp += n;
			}
			u->eflags = (u->eflags & ~IF) | (f & IF);
		}
	}
	if (u->eflags & IF)
		u->step = 0;
	r->eflags = (r->eflags & ~0x100u) | (u->step ? 0x100u : 0);
	if (u->pending && (u->eflags & IF)) {           /* now, and not at the next tick: some have it off again at once, and always */
		woken = true;
		return false;
	}
	return true;
}

/* First in pc_trap for a frame from there. */
void v86_common(void);
void v86_common(void)
{
	set_cr3(mmu_dir());
	tss_io(false, 0, 0, 0);
}

/* Last: tick, the timer interrupt has been served; other interrupts too. */
_Noreturn void v86_trap(struct regs *r, bool tick);
_Noreturn void v86_trap(struct regs *r, bool tick)
{
	const struct v86frame *f = (const struct v86frame *)(const void *)r;
	(void)arch_irq_save();
	struct slot *s = mine();
	struct vm86 *u = s->u;
	struct lim *l = &lim[s - slots];
	if (l->inside) {
		l->inside = false;
		if (cycles) {
			ULONG d = out_c - l->in;
			if (d < way)
				way = d;
			d -= way;
			if (r->vec == 13) {     /* it wants something, a port most often. Some read one ten thousand times in a row, a dozen
			                         * instructions for each; the time goes into the processor's finding its way back in */
				ULONG some = d < 8 * way ? d : 8 * way;
				d -= some - some / 16;
			}
			else if (d > 1024 && (r->eflags & VM))
				d = d < 0x3FFFFF ? d * stalls(s->u, r, f->ds & 0xFFFF, f->es & 0xFFFF) / 1024 : d / 1024 * stalls(s->u, r, f->ds & 0xFFFF, f->es & 0xFFFF);
			l->own += d;
			l->used = l->own / cycles;
		} else
			l->used += out_t - l->in;
	}
	u->eax = r->eax; u->ebx = r->ebx; u->ecx = r->ecx; u->edx = r->edx;
	u->esi = r->esi; u->edi = r->edi; u->ebp = r->ebp; u->esp = r->useresp;
	u->eip = r->eip; u->cs = r->cs; u->ss = r->ss;
	if (u->pm) {
		u->ds = r->ds; u->es = r->es; u->fs = r->fs; u->gs = r->gs;
	} else {
		u->ds = f->ds; u->es = f->es; u->fs = f->fs; u->gs = f->gs;
	}
	u->eflags = (u->eflags & VFL) | (r->eflags & TFL);
	u->err = r->err;

	if (r->vec >= 32) {
		if (tick)
			leave(s, VM_TICK);
		if (gus_came(s->pid))
			leave(s, VM_HWIRQ);
		run(s);
	}
	if (woken) {
		woken = false;
		leave(s, VM_IRQ);
	}
	if (u->pm && r->vec != 14) {
		u->vec = r->vec;
		leave(s, r->vec == 13 ? VM_INSN : VM_TRAP);
	}
	if (r->vec == 1 && lim[s - slots].step)
		run(s);
	switch (r->vec) {
	case 13:
		if (!simple(u))
			leave(s, VM_INSN);
		if (u->pending && (u->eflags & IF))
			leave(s, VM_IRQ);
		run(s);
	case 0: case 1: case 3: case 4: case 5: case 6: case 7:
		vector(u, r->vec);                      /* as in real mode */
		run(s);
	case 14: {
		ULONG a;
		__asm__ volatile("mov %%cr2, %0" : "=r"(a));
		u->addr = a;
		leave(s, VM_PAGE);
	}
	default:
		u->vec = r->vec;
		leave(s, VM_TRAP);
	}
}
#else
void v86_ended(int pid);
void v86_ended(int pid) { (void)pid; }
#endif
