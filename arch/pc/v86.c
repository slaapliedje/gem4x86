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
static ULONG dirs[NVM][2][1024] __attribute__((aligned(4096)));
static ULONG ldts[NVM][VM_NLDT][2] __attribute__((aligned(8)));

static struct slot *mine(void)
{
	int pid = x86_curpid();
	for (int i = 0; i < NVM; i++)
		if (slots[i].pid == pid)
			return &slots[i];
	return NULL;
}

void v86_ended(int pid);
void v86_ended(int pid)
{
	for (int i = 0; i < NVM; i++)
		if (slots[i].pid == pid) {
			slots[i].pid = 0;
			memset(ldts[i], 0, sizeof ldts[i]);
			mpu_quiet();
			fm_quiet();
		}
}

static void set_cr3(const ULONG *d) { __asm__ volatile("mov %0, %%cr3" : : "r"(d) : "memory"); }

/* ---- protected mode, for DOS extenders (dos/dpmi.c) ----------------------------------
 * The program runs in ring 3 with a table of its own segments, on the same page
 * directory, so it reaches its megabyte and whatever memory the runner may use. Every
 * instruction that needs ring 0, INT included, traps and is the runner's. */

LONG v86_ldt(ULONG n, ULONG lo, ULONG hi);
LONG v86_ldt(ULONG n, ULONG lo, ULONG hi)       /* X_VMLDT */
{
	struct slot *s = mine();
	if (!s || n >= VM_NLDT)
		return -1;
	if (lo | hi)
		hi = (hi & 0xFFDFFFFF) | 0x7000;        /* ring 3, not a system segment */
	ULONG f = arch_irq_save();
	ldts[s - slots][n][0] = lo;
	ldts[s - slots][n][1] = hi;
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
	if ((sel & 7) != 7 || sel >> 3 >= VM_NLDT || !(d[1] & 0x8000))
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

static _Noreturn void run(struct slot *s)       /* from u's registers; interrupts are off */
{
	if (s->u->pm)
		run_pm(s);
	static struct v86frame f;
	const struct vm86 *u = s->u;
	f.r = (struct regs){ .edi = u->edi, .esi = u->esi, .ebp = u->ebp, .ebx = u->ebx, .edx = u->edx, .ecx = u->ecx,
	                     .eax = u->eax, .eip = u->eip & 0xFFFF, .cs = u->cs & 0xFFFF,
	                     .eflags = (u->eflags & TFL) | VM | IF | 2, .useresp = u->esp, .ss = u->ss & 0xFFFF };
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
latch:                  v = u->pitcount + (sv.hz_200 - u->pithz) * 5966 + pit_part();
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
	return true;                                    /* a waiting interrupt comes with the next tick, within 5 ms */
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
	if (u->pm && r->vec != 14) {
		u->vec = r->vec;
		leave(s, r->vec == 13 ? VM_INSN : VM_TRAP);
	}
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
