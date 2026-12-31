/* PC CPU setup: flat GDT, IDT, 8259 PICs remapped to 0x20, PIT at 200 Hz.
 * The 200 Hz tick stands in for the MFP's Timer C. */
#include <tos/sound.h>
#include <tos/arch.h>
#include <tos/bios.h>
#include <tos/vdi.h>
#include <tos/kprintf.h>
#include <tos/panic.h>
#include <tos/cookie.h>
#include <tos/gemdos.h>
#include <tos/kstring.h>
#include <tos/vm86.h>
#include "cpu.h"

extern ULONG trap2_user;                /* kernel/bios.c: vector 0x122 */
extern const char aes_back[], aes_back_end[];   /* isr.S */
int proc_aesenter(unsigned long ret, unsigned long sp); /* gemdos/proc.c */
unsigned long proc_aesleave(void);
#include "usb/usb.h"
#include "io.h"

void sermouse_poll(void);               /* arch/pc/sermouse.c */
void fdc_tick(void);                    /* arch/pc/fdc.c */
#include <tos/random.h>
void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r);
/* the finest clock there is: the cycle counter, or the timer's own */
static ULONG stamp(void)
{
	static int tsc = -1;
	if (tsc < 0) {
		ULONG r[4] = { 0 };
		pc_cpuid(1, 0, r);
		tsc = r[3] >> 4 & 1;
	}
	if (tsc) {
		ULONG lo;
		__asm__ volatile("rdtsc" : "=a"(lo) : : "edx");
		return lo;
	}
	outb(0x43, 0);
	ULONG v = inb(0x40);
	return v | (ULONG)inb(0x40) << 8;
}
void net_poll(void);                    /* arch/pc/net/net.c */

/* ---- GDT: null, kernel code/data, user code/data, TSS ---------------------
 * Programs run in ring 3 (B5e); the kernel, the VDI, the AES and the desktop
 * in ring 0. Every data segment register holds the user data selector 0x23,
 * in either ring, so an iret to ring 3 never finds one it must clear; only
 * SS is the ring-0 selector 0x10 in ring 0. */
#ifdef __x86_64__
/* Long mode: the same selectors, with 64-bit code segments; the TSS
 * descriptor takes two entries. */
static uint64_t gdt[7] = {
	0,
	0x00AF9A000000FFFFull,      /* 0x08 kernel code, 64-bit */
	0x00CF92000000FFFFull,      /* 0x10 kernel data (SS in ring 0) */
	0x00AFFA000000FFFFull,      /* 0x1B user code, 64-bit */
	0x00CFF2000000FFFFull,      /* 0x23 user data, and DS ES everywhere */
	0, 0,                       /* 0x28 TSS, filled in by tss_load */
};

static struct __attribute__((packed)) {
	ULONG res0;
	uint64_t rsp0, rsp1, rsp2, res1, ist[7], res2;
	UWORD res3, iomap;
} tss;
#else
static uint64_t gdt[9] = {
	0,
	0x00CF9A000000FFFFull,      /* 0x08 kernel code, 4 GB flat */
	0x00CF92000000FFFFull,      /* 0x10 kernel data (SS in ring 0) */
	0x00CFFA000000FFFFull,      /* 0x1B user code */
	0x00CFF2000000FFFFull,      /* 0x23 user data, and DS ES FS GS everywhere */
	0,                          /* 0x28 TSS, filled in by tss_load */
	0,                          /* 0x30 a DOS extender's LDT (arch/pc/v86.c) */
	0,                          /* 0x38 FS of a Windows program: its thread's block (arch_fsbase) */
	0x0000F2000400FFFFull,      /* 0x40 the BIOS's data, for DOS extenders: as in Windows, they count on it */
};

void ldt_use(const void *t, ULONG bytes);
void ldt_use(const void *t, ULONG bytes)
{
	ULONG base = (ULONG)(uintptr_t)t, limit = bytes - 1;
	gdt[6] = (uint64_t)(limit & 0xFFFF) | (uint64_t)(base & 0xFFFFFF) << 16 | (uint64_t)0x82 << 40 |
	         (uint64_t)(limit >> 16 & 0xF) << 48 | (uint64_t)(base >> 24) << 56;
	__asm__ volatile("lldt %w0" : : "r"(0x30));
}

/* The TSS only gives the stack a trap or interrupt from ring 3 lands on:
 * the running process's (gemdos/proc.c, arch_kstack). No I/O bitmap. */
static struct __attribute__((packed)) {
	ULONG link, esp0, ss0, esp1, ss1, esp2, ss2;
	ULONG cr3, eip, eflags, eax, ecx, edx, ebx, esp, ebp, esi, edi;
	ULONG es, cs, ss, ds, fs, gs, ldt;
	UWORD trap, iomap;
	UBYTE io[0x3E0 / 8 + 1];                /* ports a DOS program with the VGA card has: a 0 bit */
} tss;

void tss_io(bool vga, int gus, int mpu, int fm);        /* arch/pc/v86.c */
void tss_io(bool vga, int gus, int mpu, int fm) /* the ports a DOS program reaches: the graphics card's, 32 of an UltraSound's, MIDI's, an FM chip's */
{
	static int had = -1;
	int want = (fm != 0) << 30 | mpu << 12 | gus << 1 | vga;
	if (want && want != had) {
		for (unsigned i = 0; i < sizeof tss.io; i++)
			tss.io[i] = 0xFF;
		for (int p = 0x3B0; vga && p < 0x3E0; p++)
			tss.io[p >> 3] &= (UBYTE)~(1u << (p & 7));
		if (vga)
			tss.io[0x1CE >> 3] &= 0x3F;     /* 1CE, 1CF: QEMU's and Bochs's card */
		for (int p = gus; gus && p < gus + 16; p++) {
			tss.io[p >> 3] = 0;
			tss.io[(p + 0x100) >> 3] = 0;
		}
		if (mpu)
			tss.io[mpu >> 3] &= (UBYTE)~(3u << (mpu & 7));
		if (fm)
			tss.io[fm >> 3] &= (UBYTE)~(15u << (fm & 7));
		had = want;
	}
	tss.iomap = want ? (UWORD)((uintptr_t)tss.io - (uintptr_t)&tss) : sizeof tss;
}
#endif

/* The running process's (gemdos/proc.c); a selector is read again on the way back to ring 3 */
void arch_fsbase(ULONG base);
void arch_fsbase(ULONG base)
{
#ifndef __x86_64__
	/* always a valid one: FS may still hold the selector when another process is interrupted in the kernel */
	gdt[7] = 0x00CFF2000000FFFFull | (uint64_t)(base & 0xFFFFFF) << 16 | (uint64_t)(base >> 24) << 56;
#else
	(void)base;
#endif
}

void arch_fsload(void);
void arch_fsload(void)
{
#ifndef __x86_64__
	__asm__ volatile("mov %w0, %%fs" : : "r"(0x3B));
#endif
}

static void tss_load(void)
{
	ULONG base = (ULONG)(uintptr_t)&tss, limit = sizeof tss - 1;
#ifndef __x86_64__
	tss.ss0 = 0x10;
#endif
	tss.iomap = sizeof tss;
	gdt[5] = (uint64_t)(limit & 0xFFFF) | (uint64_t)(base & 0xFFFFFF) << 16 |
	         (uint64_t)0x89 << 40 |             /* present, ring 0, available TSS */
	         (uint64_t)(limit >> 16 & 0xF) << 48 | (uint64_t)(base >> 24) << 56;
	__asm__ volatile("ltr %w0" : : "r"(0x28));
}

#ifdef __x86_64__
void arch_kstack(void *top) { tss.rsp0 = (uintptr_t)top; }
#else
ULONG tss_top;                          /* the same, for v86_go in isr.S */
void arch_kstack(void *top) { tss_top = tss.esp0 = (ULONG)(uintptr_t)top; }
#endif

/* A process whose code starts outside the kernel image runs in ring 3. */
extern char __kernel_start[], __kernel_end[];
int arch_user_entry(ULONG entry)
{
	return entry < (ULONG)(uintptr_t)__kernel_start || entry >= (ULONG)(uintptr_t)__kernel_end;
}

struct __attribute__((packed)) dtr {
	UWORD limit;
#ifdef __x86_64__
	uint64_t base;
#else
	ULONG base;
#endif
};

static void gdt_load(void)
{
	struct dtr d = { sizeof gdt - 1, (uintptr_t)gdt };
#ifdef __x86_64__
	__asm__ volatile(
		"lgdt %0\n\t"
		"pushq $0x08\n\t"
		"leaq 1f(%%rip), %%rax\n\t"
		"pushq %%rax\n\t"
		"lretq\n"
		"1:\n\t"
		"mov $0x10, %%eax\n\t"
		"mov %%eax, %%ss\n\t"
		"mov $0x23, %%eax\n\t"
		"mov %%eax, %%ds\n\t"
		"mov %%eax, %%es\n\t"
		: : "m"(d) : "rax", "memory");
#else
	__asm__ volatile(
		"lgdt %0\n\t"
		"ljmp $0x08, $1f\n"
		"1:\n\t"
		"mov $0x10, %%ax\n\t"
		"mov %%ax, %%ss\n\t"
		"mov $0x23, %%ax\n\t"
		"mov %%ax, %%ds\n\t"
		"mov %%ax, %%es\n\t"
		"mov %%ax, %%fs\n\t"
		"mov %%ax, %%gs\n\t"
		: : "m"(d) : "eax", "memory");
#endif
}

/* ---- IDT ------------------------------------------------------------------ */
struct __attribute__((packed)) idt_entry {
	UWORD off_lo, sel;
	UBYTE zero, type;
	UWORD off_hi;
#ifdef __x86_64__
	ULONG off_top, res;
#endif
};
static struct idt_entry idt[256];

#define GATE_INT  0x8E              /* present, ring 0, interrupt gate (IF off) */
#define GATE_TRAP 0xEF              /* present, ring 3 may call, trap gate (IF kept) */

static void idt_set(int n, void (*fn)(void), UBYTE type)
{
	ULONG a = (ULONG)(uintptr_t)fn;
	idt[n] = (struct idt_entry){ .off_lo = (UWORD)a, .sel = 0x08, .type = type,
	                             .off_hi = (UWORD)(a >> 16) };   /* x32: off_top 0 */
}

#define X(n) extern void isr##n(void);
X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14)
X(15) X(16) X(17) X(18) X(19)
X(32) X(33) X(34) X(35) X(36) X(37) X(38) X(39) X(40) X(41) X(42) X(43) X(44)
X(45) X(46) X(47)
X(130) X(141) X(142)
#undef X
extern void gd_trap(void);       /* gemdos/gate.S */

static void idt_load(void)
{
	static void (*const exc[20])(void) = {
		isr0, isr1, isr2, isr3, isr4, isr5, isr6, isr7, isr8, isr9,
		isr10, isr11, isr12, isr13, isr14, isr15, isr16, isr17, isr18, isr19,
	};
	static void (*const irq[16])(void) = {
		isr32, isr33, isr34, isr35, isr36, isr37, isr38, isr39,
		isr40, isr41, isr42, isr43, isr44, isr45, isr46, isr47,
	};
	for (int i = 0; i < 20; i++)
		idt_set(i, exc[i], GATE_INT);
	for (int i = 0; i < 16; i++)
		idt_set(0x20 + i, irq[i], GATE_INT);
	/* TOS traps keep interrupts on, as a 68k trap keeps the IPL. */
	idt_set(TRAP_GEMDOS, gd_trap, GATE_TRAP);  /* switches stacks itself */
	idt_set(TRAP_AES, isr130, GATE_TRAP);
	idt_set(TRAP_BIOS, isr141, GATE_TRAP);
	idt_set(TRAP_XBIOS, isr142, GATE_TRAP);

	struct dtr d = { sizeof idt - 1, (uintptr_t)idt };
	__asm__ volatile("lidt %0" : : "m"(d));
}

/* ---- 8259 PIC and 8253 PIT ------------------------------------------------ */
#define PIC1 0x20
#define PIC2 0xA0
#define PIT_HZ 1193182u

static void io_wait(void) { outb(0x80, 0); }

static void pic_init(void)
{
	outb(PIC1, 0x11); io_wait();        /* ICW1: init, ICW4 follows */
	outb(PIC2, 0x11); io_wait();
	outb(PIC1 + 1, 0x20); io_wait();    /* ICW2: vector base */
	outb(PIC2 + 1, 0x28); io_wait();
	outb(PIC1 + 1, 0x04); io_wait();    /* ICW3: slave on IRQ2 */
	outb(PIC2 + 1, 0x02); io_wait();
	outb(PIC1 + 1, 0x01); io_wait();    /* ICW4: 8086 mode */
	outb(PIC2 + 1, 0x01); io_wait();
	outb(PIC1 + 1, 0xFE);               /* only IRQ0 (timer) for now */
	outb(PIC2 + 1, 0xFF);
}

static void pit_init(unsigned hz)
{
	unsigned div = (PIT_HZ + hz / 2) / hz;
	outb(0x43, 0x34);                   /* channel 0, lo/hi, mode 2: pit_part reads it */
	outb(0x40, (UBYTE)div);
	outb(0x40, (UBYTE)(div >> 8));
}

#ifndef __x86_64__
/* How much of the 200 Hz tick has gone, 0 to 5965 (1193182 a second). Read from
 * the timer itself the first time after a tick, by the processor's own counter
 * from there on where it has one: the timer's ports take microseconds. */
ULONG pit_part(void);
/* For the speed limiter (v86.c) the tick is cut into pieces: channel 0 counts one piece after the other (mode 0, which goes
 * on counting below 0, so nothing is lost), and only when 5966 are together it was a tick. */
static ULONG piece, gone;               /* the piece it counts, 0: whole ticks, by itself; what went before it in this tick */
static bool pieces;                     /* wanted */

static ULONG count0(void)
{
	outb(0x43, 0);
	ULONG v = inb(0x40);
	return v | (ULONG)inb(0x40) << 8;
}

extern ULONG pit_turns;
ULONG pit_turns;                        /* how often it was set */
static void piece_go(ULONG n)
{
	pit_turns++;
	piece = n < 6 ? 6 : n;
	outb(0x43, 0x30);
	outb(0x40, (UBYTE)piece);
	outb(0x40, (UBYTE)(piece >> 8));
	gone += 3;                              /* what that took */
}

/* Whole ticks at once: before the interrupts are off for long. Interrupts are off. */
void pit_whole(void);
void pit_whole(void)
{
	if (!piece)
		return;
	piece = 0;
	pit_init(200);
}

void pit_pieces(bool on);
void pit_pieces(bool on) { pieces = on; }       /* from the next tick on */
bool pit_cut(void);
bool pit_cut(void) { return piece != 0; }

/* The next interrupt is to come in n counts, or at the tick's end. Interrupts are off. */
void pit_after(ULONG n);
void pit_after(ULONG n)
{
	if (!piece)
		return;
	ULONG v = count0();
	if (!v || v > 5966)
		return;                         /* it has just come */
	gone += piece - v;
	ULONG rest = gone < 5966 ? 5966 - gone : 6;
	piece_go(n < rest ? n : rest);
}

static bool pit_fired(void)             /* the interrupt: was it a tick? */
{
	if (!piece) {
		if (pieces) {
			gone = 0;
			piece_go(5960);
		}
		return true;
	}
	ULONG v = count0();
	if (v && v <= 5966) {                   /* from the piece before, and this one still counts? Or was the interrupt kept waiting */
		outb(0x43, 0xE2);               /* so long that the counter came round? Its output tells: high, it has fired. */
		if (inb(0x40) & 0x80)           /* (Without a new piece there would never be another tick.) */
			v = 0;
	}
	if (v && v <= 5966)
		return false;
	gone += piece + (-v & 0xFFFF);
	bool tick = gone >= 5966;
	if (tick)
		gone -= 5966;
	if (tick && !pieces) {
		piece = 0;
		pit_init(200);
		return true;
	}
	piece_go(gone < 5966 ? 5966 - gone : 6);
	return tick;
}

static ULONG timer_part(void)
{
	if (piece) {
		ULONG c = count0(), g = gone + (c && c <= 5966 ? piece - c : piece);
		return g > 5965 ? 5965 : g;
	}
	outb(0x43, 0);
	ULONG v = inb(0x40);
	v |= (ULONG)inb(0x40) << 8;
	return v > 5966 ? 0 : 5966 - v;
}

ULONG pit_part(void)
{
	static ULONG hz, t0, p0, per, at_hz, at_t;      /* per: the counter's steps in 16 ticks */
	static int tsc = -1;
	ULONG t, d;
	if (tsc < 0) {
		ULONG r[4] = { 0 };
		pc_cpuid(1, 0, r);
		tsc = r[3] >> 4 & 1;
	}
	if (!tsc)
		return timer_part();
	__asm__ volatile("rdtsc" : "=a"(t) : : "edx");
	if (sv.hz_200 != hz) {
		ULONG p = timer_part();
		hz = sv.hz_200;
		t0 = t;
		p0 = p;
		if (hz - at_hz >= 16) {                 /* how fast it is, now and then */
			d = hz - at_hz;
			per = d < 64 ? (t - at_t) / d * 16 : 0;
			at_hz = hz;
			at_t = t;
		}
		return p;
	}
	if (per < 16 * 5966)
		return timer_part();
	d = p0 + (t - t0) / (per / (16 * 5966));
	return d > 5965 ? 5965 : d;
}
#endif

void pc_irq_unmask(int irq)
{
	UWORD port = irq < 8 ? PIC1 + 1 : PIC2 + 1;
	outb(port, (UBYTE)(inb(port) & ~(1u << (irq & 7))));
	if (irq >= 8)
		pc_irq_unmask(2);
}

#ifndef __x86_64__
void gdt_again(void);                   /* after real mode: fb.c */
void gdt_again(void) { gdt_load(); }
#endif

void cpu_init(void)
{
	gdt_load();
	tss_load();
	idt_load();
	pic_init();
	pit_init(200);
	arch_fpu_init();
}

void cpu_irq_on(void) { __asm__ volatile("sti"); }

/* ---- Trap and interrupt entry --------------------------------------------- */
static const char *const exc_name[20] = {
	"divide error", "debug", "NMI", "breakpoint", "overflow", "bound range",
	"invalid opcode", "no FPU", "double fault", "coprocessor overrun",
	"invalid TSS", "segment not present", "stack fault", "general protection",
	"page fault", "reserved", "FPU error", "alignment check", "machine check",
	"SIMD error",
};

void (*pc_irq_handler[16])(void);

/* A fault in a ring-3 program is its own: MiNT's signal for it ends it
 * (gemdos/proc.c). Page fault SIGBUS as MiNT's memory protection sends,
 * privileged instruction SIGPRIV, arithmetic SIGFPE, the rest SIGILL. */
static int fault_signal(ULONG vec)
{
	switch (vec) {
	case 0: case 16: case 19: return 8;         /* SIGFPE */
	case 1: case 3:           return 5;         /* SIGTRAP */
	case 13:                  return 7;         /* SIGPRIV */
	case 10: case 11: case 12: case 14: case 17: return 10;  /* SIGBUS */
	default:                  return 4;         /* SIGILL */
	}
}

/* Boot word "watch": until the desktop starts, every five seconds where the kernel is and how the
 * network does: for a computer that stops on the way and has no serial port. */
void idle_tick(void);                   /* sensors.c */
void idle_irq(void);
extern bool start_watch;                /* main.c */
void net_watch(void);
static void watch(const struct regs *r)
{
	static ULONG last;
	static bool in;
	if (in || sv.hz_200 - last < 1000)
		return;
	in = true;
	last = sv.hz_200;
	kprintf("watch: %lu s, at %08lx\n", last / 200, (ULONG)R_IP(r));
	net_watch();
	in = false;
}

#ifndef __x86_64__
ULONG x86_winexc(ULONG sp);             /* gemdos/proc.c */
ULONG x86_winslice(ULONG sp);
/* Back to ring 3 another way: to where a Windows program wants to hear of its faults, and of the timer when it has threads.
 * What was interrupted lies below its stack. */
static bool to_windows(struct regs *r, ULONG vec, ULONG cr2, ULONG stack)
{
	ULONG h = x86_winexc(r->useresp);
	if (!h)
		return false;
	ULONG *f = (ULONG *)(uintptr_t)(stack ? stack : (r->useresp & ~3UL) - 128) - 14;
	const ULONG v[14] = { vec, r->err, cr2, r->edi, r->esi, r->ebp, 0, r->ebx, r->edx, r->ecx, r->eax, r->eip, r->eflags, r->useresp };
	for (int i = 0; i < 14; i++)
		f[i] = v[i];
	r->useresp = (ULONG)(uintptr_t)f;
	r->eip = h;
	r->eflags &= ~0x500UL;                  /* no single steps, strings upwards */
	return true;
}
#endif

static void exception(struct regs *r)
{
	const UBYTE *ip = (const UBYTE *)(uintptr_t)R_IP(r);
	ULONG cr2 = 0, vec = R_VEC(r);
	if (vec == 14) {
#ifdef __x86_64__
		unsigned long long c;             /* a 64-bit register in long mode */
#else
		ULONG c;
#endif
		__asm__ volatile("mov %%cr2, %0" : "=r"(c));
		cr2 = (ULONG)c;
	}
	if (R_CS(r) & 3) {
		int sig = fault_signal(vec);
#ifdef __x86_64__
		ULONG h = proc_fault_handler(sig, (ULONG)r->rsp);
		if (h) {                        /* called: handler(sig) */
			r->rsp = ((r->rsp - 128) & ~15ULL) - 8;
			*(uint64_t *)(uintptr_t)r->rsp = (uintptr_t)prg_exit_user;
			r->rdi = (uint64_t)sig;
			r->rip = h;
			return;
		}
#else
		if (to_windows(r, vec, cr2, 0))    /* a Windows program's: it makes an exception of it (win/runwin.c) */
			return;
		ULONG h = proc_fault_handler(sig, r->useresp);
		if (h) {
			ULONG *sp = (ULONG *)(uintptr_t)((r->useresp & ~15UL) - 16);
			sp[1] = (ULONG)sig;
			sp[0] = (ULONG)(uintptr_t)prg_exit_user;
			r->useresp = (ULONG)(uintptr_t)sp;
			r->eip = h;
			return;
		}
#endif
#ifdef __x86_64__
		proc_fault(sig, vec, R_IP(r), cr2, (ULONG)r->rsp);      /* never returns */
#else
		proc_fault(sig, vec, R_IP(r), cr2, r->useresp);         /* never returns */
#endif
	}
	if (vec == 6 && ip[0] == 0x67)          /* x32: ud1 (%eax), with the address-size prefix */
		ip++;
	if (vec == 6 && ip[0] == 0x0F && (ip[1] == 0x0B || ip[1] == 0xB9))   /* ud2 / ud1: clang's trap */
		kprintf("\nUBSAN: undefined behaviour trapped at EIP=%08lx\n", R_IP(r));
	else
		kprintf("\nEXCEPTION %lu (%s) err=%08lx at EIP=%08lx\n",
			vec, exc_name[vec], (ULONG)r->err, R_IP(r));
#ifdef __x86_64__
	kprintf("RAX=%016llx RBX=%016llx RCX=%016llx RDX=%016llx\n", r->rax, r->rbx, r->rcx, r->rdx);
	kprintf("RSI=%016llx RDI=%016llx RBP=%016llx RSP=%016llx\n", r->rsi, r->rdi, r->rbp, r->rsp);
	kprintf("R8=%016llx R9=%016llx R12=%016llx R13=%016llx\n", r->r8, r->r9, r->r12, r->r13);
	kprintf("CS=%04lx RFLAGS=%08lx CR2=%08lx\n", (ULONG)r->cs, (ULONG)r->rflags, cr2);
	uintptr_t fp = (uintptr_t)r->rbp;
	const uint64_t *bp = (const uint64_t *)fp;
#else
	kprintf("EAX=%08lx EBX=%08lx ECX=%08lx EDX=%08lx\n", r->eax, r->ebx, r->ecx, r->edx);
	kprintf("ESI=%08lx EDI=%08lx EBP=%08lx CS=%04lx EFLAGS=%08lx CR2=%08lx\n",
		r->esi, r->edi, r->ebp, r->cs, r->eflags, cr2);
	const ULONG *bp = (const ULONG *)(uintptr_t)r->ebp;
#endif
	/* Walk the frame-pointer chain (built with -fno-omit-frame-pointer). */
	kputs("trace:");
	for (int i = 0; i < 8 && bp && ((uintptr_t)bp & 3) == 0 &&
	     (uintptr_t)bp >= 0x100000 && (uintptr_t)bp < 0x10000000; i++) {
		kprintf(" %08lx", (ULONG)bp[1]);
		bp = (const void *)(uintptr_t)bp[0];
	}
	kputs("\n");
	kpanic("CPU exception");
}

#ifdef __x86_64__
/* x32: the function number and five arguments in rdi, rsi, rdx, rcx, r8,
 * r9, the rest on the caller's stack above the binding's return address.
 * Laid out as the array of longs the i386 stack gives (gemdos/gate64.S). */
#define TRAP_NARGS 16
static const LONG *trap_args(const struct regs *r, LONG *a)
{
	a[0] = (LONG)r->rdi; a[1] = (LONG)r->rsi; a[2] = (LONG)r->rdx;
	a[3] = (LONG)r->rcx; a[4] = (LONG)r->r8;  a[5] = (LONG)r->r9;
	const uint64_t *sp = (const uint64_t *)(uintptr_t)r->rsp + 1;
	for (int i = 6; i < TRAP_NARGS; i++)
		a[i] = (LONG)sp[i - 6];
	return a;
}
#else
#define TRAP_NARGS 1
static const LONG *trap_args(const struct regs *r, LONG *a)
{
	/* A ring-0 caller's stack continues right where the CPU frame ends; a
	 * ring-3 caller's is in useresp. Skip the binding's return address. */
	(void)a;
	ULONG sp = (r->cs & 3) ? r->useresp : (ULONG)(uintptr_t)&r->useresp;
	return (const LONG *)(uintptr_t)(sp + 4);
}
#endif

#ifndef __x86_64__
/* A 386 has no BSWAP, which compilers use even when told to build for one
 * (the kernel, and programs made with the SDK): do its work here. */
static bool emulate_386(struct regs *r)
{
	const UBYTE *ip = (const UBYTE *)(uintptr_t)r->eip;
	if (r->vec != 6 || ip[0] != 0x0F || (ip[1] & 0xF8) != 0xC8)
		return false;
	ULONG *const reg[8] = { &r->eax, &r->ecx, &r->edx, &r->ebx, NULL, &r->ebp, &r->esi, &r->edi };
	ULONG *v = reg[ip[1] & 7];
	if (!v)
		return false;
	/* in assembly: from C the compiler makes a BSWAP of it */
	__asm__("rorw $8, %w0\n\trorl $16, %0\n\trorw $8, %w0" : "+q"(*v) : : "cc");
	r->eip += 2;
	return true;
}
#endif

#ifndef __x86_64__
LONG v86_enter(struct regs *r, struct vm86 *u);         /* arch/pc/v86.c */
void v86_common(void);
bool v86_quick(struct regs *r);
bool v86_step(struct regs *r);
bool v86_table(struct regs *r);
void v86_out(void);
_Noreturn void v86_trap(struct regs *r, bool tick);
#endif
void pc_trap(struct regs *r);
void pc_trap(struct regs *r)
{
	bool tick = true;
#ifndef __x86_64__
	/* a DOS program's (arch/pc/v86.c): virtual 8086 mode, or a selector of its LDT */
	bool vm = (r->eflags & 0x20000) || (r->cs & 4);
	if (vm) {
		v86_out();
		if (r->vec == 1 && v86_step(r))
			return;
		if (v86_table(r))
			return;
		if (v86_quick(r))
			return;
		v86_common();
		if (r->vec < 32)
			v86_trap(r, false);
	}
	if (r->vec == 6 && emulate_386(r))
		return;
#endif
	if (R_VEC(r) < 32) {
		exception(r);
	} else if (R_VEC(r) < 48) {
		int irq = (int)R_VEC(r) - 32;
#ifndef __x86_64__
		if (irq == 0)
			tick = pit_fired();
#endif
		idle_irq();
		if (irq == 7 || irq == 15) {        /* spurious? check the in-service bit */
			outb(irq == 7 ? PIC1 : PIC2, 0x0B);
			if (!(inb(irq == 7 ? PIC1 : PIC2) & 0x80)) {
				if (irq == 15)
					outb(PIC1, 0x20);
#ifndef __x86_64__
				if (vm)
					v86_trap(r, false);
#endif
				return;
			}
		}
		if (irq >= 8)
			outb(PIC2, 0x20);
		outb(PIC1, 0x20);
		random_event(stamp() ^ (ULONG)irq << 28);
		if (irq == 0 && !tick)
			;                       /* a piece of one */
		else if (irq == 0) {
			idle_tick();
			bios_tick();
			fdc_tick();
			usb_poll();
			sermouse_poll();
			snd_tick();
			net_poll();
			if (start_watch)
				watch(r);
			proc_tick();            /* may switch processes (gemdos/proc.c) */
		}
		else if (pc_irq_handler[irq])
			pc_irq_handler[irq]();
	} else {
		LONG a[TRAP_NARGS];
		/* An AES that runs in its caller's process, in user mode (XGEM). The trap was
		 * called like a function of (d0, d1), so going back to the AES's entry
		 * instead of the caller calls it. It returns to aes_back, whose trap ends
		 * the call: meanwhile the process sees all programs' memory. */
		if (R_VEC(r) == TRAP_AES && trap2_user && (R_CS(r) & 3) == 3) {
			ULONG sp = R_SP(r), ret;
			if ((ULONG)R_PC(r) == (ULONG)(uintptr_t)aes_back_end && (ret = proc_aesleave()) != 0) {
				R_PC(r) = ret;
				mp_sync();
				return;
			}
			LONG d0 = trap_args(r, a)[0];
			if ((d0 == 200 || d0 == 201) && !(sp & 3) && sp >= sv.membot && sp < sv.phystop - 8 &&
			    proc_aesenter(*(const ULONG *)(uintptr_t)sp, sp)) {
				*(uintptr_t *)(uintptr_t)sp = (uintptr_t)aes_back;
				R_PC(r) = trap2_user;
				mp_sync();
				return;
			}
		}
		proc_kenter();
		switch (R_VEC(r)) {
		case TRAP_BIOS:
			R_RET(r) = (ULONG)bios_trap(trap_args(r, a));
			break;
		case TRAP_XBIOS:
#ifndef __x86_64__
			if (*trap_args(r, a) == X_WINPROC && trap_args(r, a)[1] == 7 && (R_CS(r) & 3) == 3) {       /* on where that happened, with all its registers */
				const ULONG *f = (const ULONG *)(uintptr_t)trap_args(r, a)[3];
				r->edi = f[3], r->esi = f[4], r->ebp = f[5], r->ebx = f[7], r->edx = f[8], r->ecx = f[9], r->eax = f[10];
				r->eip = f[11];
				r->eflags = (r->eflags & ~0x240DD5UL) | (f[12] & 0x240DD5UL);
				r->useresp = f[13];
				break;
			}
			if (*trap_args(r, a) == X_VM86) {
				R_RET(r) = (ULONG)v86_enter(r, (struct vm86 *)(uintptr_t)trap_args(r, a)[1]);
				break;
			}
#endif
			R_RET(r) = (ULONG)xbios_dispatch(trap_args(r, a));
			break;
		case TRAP_AES:                  /* trap #2: VDI, and later the AES */
			R_RET(r) = (ULONG)trap2_dispatch(trap_args(r, a));
			break;
		default:
			R_RET(r) = (ULONG)-32;          /* EINVFN */
			break;
		}
		proc_kleave();
	}
#ifndef __x86_64__
	if (vm)
		v86_trap(r, r->vec == 32 && tick);
	else if (r->vec == 32 && tick && (r->cs & 3) == 3) {    /* its own stack is left alone: who knows what it keeps there */
		ULONG t = x86_winslice(r->useresp);
		if (t)
			(void)to_windows(r, 32, 0, t);
	}
#endif
	if (R_CS(r) & 3)
		mp_sync();                      /* B5e: the program's view of memory */
}

/* ---- CPU identification for the _X86 cookie ------------------------------- */
static bool eflags_toggles(ULONG bit)
{
#ifdef __x86_64__
	uint64_t a, b;
	__asm__ volatile(
		"pushfq\n\tpopq %0\n\tmovq %0, %1\n\txorq %2, %0\n\t"
		"pushq %0\n\tpopfq\n\tpushfq\n\tpopq %0\n\tpushq %1\n\tpopfq"
		: "=&r"(a), "=&r"(b) : "r"((uint64_t)bit) : "cc");
#else
	ULONG a, b;
	__asm__ volatile(
		"pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl %2, %0\n\t"
		"pushl %0\n\tpopfl\n\tpushfl\n\tpopl %0\n\tpushl %1\n\tpopfl"
		: "=&r"(a), "=&r"(b) : "ri"(bit) : "cc");
#endif
	return ((a ^ b) & bit) != 0;
}

static void cpuid(ULONG leaf, ULONG *a, ULONG *b, ULONG *c, ULONG *d)
{
	__asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

ULONG arch_random(int i)                 /* RDRAND, else the clocks */
{
	ULONG r[4], v = 0;
	pc_cpuid(1, 0, r);
	if (r[2] & 1u << 30)
		__asm__ volatile("1: rdrand %0; jnc 1b" : "=r"(v) : : "cc");
	return v ^ stamp() ^ (i ? 0 : arch_gettime());
}

void pc_cpuid(ULONG leaf, ULONG sub, ULONG *r)
{
	r[0] = r[1] = r[2] = r[3] = 0;
	if (eflags_toggles(1u << 18) && eflags_toggles(1u << 21))
		__asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

LONG pc_cpu_cookie(void)
{
	static LONG v;                          /* asked once: later, without an FPU, fninit traps */
	if (v)
		return v;
	if (!eflags_toggles(1u << 18)) {
		v = 3;                              /* no AC flag: 386 */
	} else if (!eflags_toggles(1u << 21)) {
		v = 4;                              /* AC but no ID: early 486 */
	} else {
		ULONG a, b, c, d;
		cpuid(1, &a, &b, &c, &d);
		ULONG fam = (a >> 8) & 15;
		if (fam == 15)
			fam += (a >> 20) & 0xFF;
		v = (LONG)(fam > 255 ? 255 : fam) | X86_CPUID;
		if (d & (1u << 4))  v |= X86_TSC;
		if (d & (1u << 6))  v |= X86_PAE;
		if (d & (1u << 9))  v |= X86_APIC;
		if (d & (1u << 26)) v |= X86_SSE2;
		cpuid(0x80000000u, &a, &b, &c, &d);
		if (a >= 0x80000001u) {
			cpuid(0x80000001u, &a, &b, &c, &d);
			if (d & (1u << 29))
				v |= X86_LM;
		}
	}
	/* x87 present? FNINIT then FNSTSW gives 0 only with an FPU. */
	UWORD sw = 0xFFFF;
	__asm__ volatile("fninit\n\tfnstsw %0" : "=m"(sw));
	if (sw == 0)
		v |= X86_FPU;
	return v;
}

/* ---- FPU and SSE state, one per process (B6) ---------------------------------
 * The kernel itself never touches the FPU (-mno-80387 -mno-sse), so a
 * program's FPU registers stay as they are across traps and interrupts and
 * only a process switch must save and load them: eagerly, with fxsave/fxrstor
 * (512 bytes; also the SSE registers, which x32 code uses for all floating
 * point) or fnsave/frstor on an FPU without FXSR. Without an FPU, CR0.EM is
 * set and a floating-point instruction traps ("no FPU", SIGILL). */
static int fpu_have, fpu_fx;
static UBYTE fpu_clean[ARCH_FPU_SIZE] __attribute__((aligned(16)));

void arch_fpu_init(void)
{
	if (!(pc_cpu_cookie() & X86_FPU)) {
#ifndef __x86_64__
		unsigned long em;               /* not every BIOS sets it */
		__asm__ volatile("mov %%cr0, %0" : "=r"(em));
		__asm__ volatile("mov %0, %%cr0" : : "r"(em | 4));
#endif
		return;
	}
	bool sse = false;
	if (eflags_toggles(1u << 21)) {     /* CPUID: FXSR is edx bit 24, SSE bit 25 */
		ULONG a, b, c, d;
		cpuid(1, &a, &b, &c, &d);
		fpu_fx = (d >> 24) & 1;
		sse = (d >> 25) & 1;            /* a Pentium II has FXSR without it */
	}
#ifdef __x86_64__
	unsigned long long cr;              /* control registers are 64 bits wide */
#else
	unsigned long cr;
#endif
	__asm__ volatile("mov %%cr0, %0" : "=r"(cr));
	cr &= ~0xCULL;                       /* EM, TS off */
	cr |= 0x22ULL;                       /* MP, NE: FPU errors as #MF (vector 16) */
	__asm__ volatile("mov %0, %%cr0" : : "r"(cr));
	if (fpu_fx) {
		__asm__ volatile("mov %%cr4, %0" : "=r"(cr));
		cr |= sse ? 0x600ULL : 0x200ULL;     /* OSFXSR; with SSE OSXMMEXCPT: its errors as #XM */
		__asm__ volatile("mov %0, %%cr4" : : "r"(cr));
	}
	/* The state a new process starts with: all exceptions masked,
	 * round to nearest, 64-bit precision (FCW 0x37F, MXCSR 0x1F80). */
	__asm__ volatile("fninit");
	if (fpu_fx)
		__asm__ volatile("fxsave %0" : "=m"(fpu_clean));
	else
		__asm__ volatile("fnsave %0\n\tfrstor %0" : "+m"(fpu_clean));
	fpu_have = 1;
}

void arch_fpu_new(void *area)
{
	memcpy(area, fpu_clean, sizeof fpu_clean);
}

void arch_fpu_switch(void *save, const void *load)
{
	if (!fpu_have)
		return;
	if (fpu_fx)
		__asm__ volatile("fxsave (%0)\n\tfxrstor (%1)" : : "r"(save), "r"(load) : "memory");
	else
		__asm__ volatile("fnsave (%0)\n\tfrstor (%1)" : : "r"(save), "r"(load) : "memory");
}

/* The BIOS data area at 0x400 is only read at boot (Multiboot info is copied
 * out by bios_init, before the timer starts), so the kernel may keep the
 * Atari's system variables there (kernel/bios.c, lowmem_sync). Page 0 is
 * the kernel's: ring 3 reading it faults, as user mode does on the 68000. */
bool arch_lowmem(void) { return true; }
