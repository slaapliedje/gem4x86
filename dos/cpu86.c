/*
 * An x86 processor in C, for the DOS runner on processors without virtual 8086 mode (gem4pi's ARM): what X_VM86 does
 * on the PC (arch/pc/v86.c), with the same struct vm86 and the same reasons for coming back. A 386 in real mode as
 * virtual 8086 mode shows it: 16-bit segments of 64 KB, 32-bit registers and operands with 66h, 32-bit addresses with
 * 67h (beyond 64 KB they fault), FS and GS, and the 486's few instructions. No x87 yet (its instructions do nothing, so
 * programs find none).
 *
 * Protected mode (u->pm), for dos/dpmi.c's clients, as ring 3 on the PC: the segments are the program's table's
 * (cpu86_ldt, which X_VMLDT is there), with their bases, limits, 16 or 32 bits and expanding down. Its memory is the
 * runner's: below 1088 KB the megabyte, as in real mode; above it the runner's own addresses, which must be RAM
 * (_membot to phystop), or it is a page fault (VM_PAGE). An exception is VM_TRAP with u->vec and u->err, and #GP is
 * VM_INSN, as on the PC; INT n is one of those.
 *
 * As on the PC: HLT, IN, OUT, INS, OUTS and what a program may not do come back as VM_INSN, at the instruction, for the
 * runner; CLI, STI, PUSHF, POPF and IRET work on a virtual IF; INT n and exceptions 0 to 7 go through the program's own
 * vectors. The AdLib's status, the timer's channel 0, the DMA count and 22Eh are answered here, as the PC's kernel
 * answers them, and so is the game port. The speed limit (u->speed, thousands of instructions a second) counts
 * instructions; waiting for the retrace (3DAh) is not charged.
 *
 * The flags are lazy: the last result and its carries (one bit for each bit: the carry out of it) give all six.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <string.h>
#include <setjmp.h>
#include <tos/joy.h>
#include "cpu86.h"
#include "vga.h"

typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef short s16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;

#ifndef CPU86_TEST
#include <osbind.h>
#include <mintbind.h>
static int joy_read(struct joy *j) { return __x86_trap14((long)X_JOY, (long)j, 0L, 0L) == 1; }
static void wait_ms(void) { (void)Fselect(1, 0L, 0L, 0L); }
#else
int joy_read(struct joy *j);
void wait_ms(void);
#endif

enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
enum { ES, CS, SS, DS, FS, GS };
#define CF  0x0001u
#define PF  0x0004u
#define AF  0x0010u
#define ZF  0x0040u
#define SF  0x0080u
#define IFL 0x0200u
#define DF  0x0400u
#define OF  0x0800u
#define ARITH (CF | PF | AF | ZF | SF | OF)
#define VFL (IFL | 0x7000u)             /* as v86.c: IF, IOPL, NT, the program's idea of them */
#define TFL 0x0CD5u                     /* what it sets for real: carry to overflow and DF; never TF */

static u32 R[8], sel[6], sbase[6], ip, ip0, sp0, fl;
static u32 slim[6];                     /* the segments' limits */
static u8 sx[6], sbig[6];               /* 1 expands down, 2 a null selector; its B or D bit */
static int pm, c32, ss32;               /* protected mode; the code's and the stack's 32 bits */
static u32 ldt[VM_NLDT][2];             /* the program's descriptors, as X_VMLDT has them */
/* Functions that most instructions don't need (0F-prefixed ones, group 3, strings, protected mode's segments,
 * exceptions, the runner's ports) go out of the way of the rest: on a 68080 the busy part must fit its instruction cache,
 * 32 KB and direct-mapped, or exec1 and the helpers it calls for every operand take the same cache lines and push each
 * other out (dos4v4 measured a "mov ax,bx" at 10.4 us on the V4, 2.6 us with this). Nothing changes in what they do. */
#define COLD __attribute__((cold, noinline))

static u32 ram_lo, ram_hi;              /* the runner's memory, for protected mode */
#ifdef CPU86_JIT                        /* x86jit.c: the 256-byte lines below 1088 KB that hold translated code */
static u8 jline[0x110000 >> 8];
static void jit_wrote(void);
#define JIT_WROTE(lin, n) do { if (jline[(lin) >> 8] | jline[((lin) + (u32)(n) - 1) >> 8]) jit_wrote(); } while (0)
#else
#define JIT_WROTE(lin, n) ((void)0)
#endif
static u32 lres, lcv, lazy;             /* lazy: the arithmetic flags come from lres and lcv */
static int ltop;                        /* 7, 15 or 31 */
static int msz, asz, segov, rep;        /* this instruction's operand and address size, override, F2 or F3 */
static u32 modrm, mreg, mrm, moff;
static int misreg, mseg;
static u8 *pg[272];                     /* the first 1088 KB, 4 KB at a time: where they are; 0: vga.c's */
static u32 pg_mem;
static int planar;                      /* A0000-AFFFF are vga.c's, as pg has it */
static struct { u32 v, p[4]; } ems;
static struct vm86 *U;
static jmp_buf out;

/* Flat real mode ("unreal"): a real-mode program that went into protected mode for a moment, to load segments of 4 GB,
 * and back. The limits stay, and with 67h it reaches all memory. Ultima VII is one ("Voodoo"). See cpu86_flat. */
static int flat;                        /* the data segments reach 4 GB */
static int pe;                          /* it is in that moment: selectors are its own GDT's */
static u32 gdt;                         /* where that is */
static u32 far_at;                      /* set by an access beyond 64 KB */
#define LEAVE 1000                      /* longjmp(out, LEAVE + why); 1: go on (an exception went to its vector) */

/* the time: VM_TICK at each change of the 200 Hz timer; the speed limit; how many instructions a tick */
static u32 tick_at, ins_tick, per_tick = 20000, budget, check, measured;
#define CHECK 1024                      /* instructions between looks at the timer */

/* ---- memory ----------------------------------------------------------------------------------------------------- */
/* The x86's words are little-endian; on a big-endian host (dos4v4's 68080) they are turned round on the way. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define LE16(v) __builtin_bswap16(v)
#define LE32(v) __builtin_bswap32(v)
#else
#define LE16(v) (v)
#define LE32(v) (v)
#endif
static inline u32 ld16(const u8 *p) { u16 v; memcpy(&v, p, 2); return LE16(v); }
static inline u32 ld32(const u8 *p) { u32 v; memcpy(&v, p, 4); return LE32(v); }
static inline void st16(u8 *p, u32 v) { u16 w = LE16((u16)v); memcpy(p, &w, 2); }
static inline void st32(u8 *p, u32 v) { v = LE32(v); memcpy(p, &v, 4); }


static COLD void pages(void)
{
	for (u32 i = 0; i < 272; i++)
		pg[i] = (u8 *)(uintptr_t)(pg_mem + (i & 255) * 4096u);      /* above 1 MB: the A20 line is off */
	if (ems.v >= pg_mem && ems.v <= pg_mem + 0xF0000u)
		for (u32 i = 0; i < 16; i++) {
			u32 at = (ems.v - pg_mem) / 4096 + i, p = ems.p[i / 4];
			if (p && at < 256)
				pg[at] = (u8 *)(uintptr_t)(p + (i & 3) * 4096u);
		}
#ifndef CPU86_SOFT
	if (U && U->vga)                        /* a PC's card, open to the program: to us, too, where it is */
		for (u32 i = 0xA0; i < 0xC0; i++)
			pg[i] = (u8 *)(uintptr_t)(i * 4096u);
#endif
	planar = vga_planar;
	if (planar)
		for (u32 i = 0xA0; i < 0xB0; i++)
			pg[i] = 0;
}

void cpu86_ems(unsigned int v, const unsigned int *p)
{
	ems.v = v;
	memcpy(ems.p, p, sizeof ems.p);
	if (pg_mem)
		pages();
}

static inline u8 *at(u32 lin) { return pg[lin >> 12] + (lin & 0xFFF); }

static _Noreturn void leave(long why)
{
	if (why == VM_INSN || why == VM_TRAP || why == VM_PAGE) {
		ip = ip0;                       /* at the instruction, as it was */
		R[ESP] = sp0;
	}
	if (why == VM_INSN) {
		U->vec = 13;
		U->err = 0;
	}
	longjmp(out, (int)(LEAVE + why));
}

/* What the processor would refuse with #GP: the runner sees it as VM_INSN, as on the PC (v86.c's simple() knows it not) */
static _Noreturn void gp(void) { leave(VM_INSN); }

static COLD _Noreturn void pm_fault(u32 vec, u32 err)        /* protected mode: for the runner's dpmi.c */
{
	if (vec == 13)
		leave(VM_INSN);                 /* (err 0, as dpmi.c takes it) */
	U->vec = vec;
	U->err = err;
	leave(VM_TRAP);
}

static COLD _Noreturn void page_fault(u32 lin, int write)
{
	U->addr = lin;
	U->vec = 14;
	U->err = 4u | (write ? 2u : 0);
	leave(VM_PAGE);
}

/* above 1088 KB, in protected mode: the runner's memory */
static inline u8 *host(u32 lin, int n, int write)
{
	if (lin < ram_lo || lin > ram_hi - (u32)n || (!pm && !flat))
		page_fault(lin, write);
	return (u8 *)(uintptr_t)lin;
}

static u32 vga_rdn(u32 lin, int n)
{
	u32 v = 0;
	for (int i = 0; i < n; i++)
		v |= (pg[(lin + (u32)i) >> 12] ? *at(lin + (u32)i) : vga_rd(lin + (u32)i - 0xA0000)) << (8 * i);
	return v;
}

static void vga_wrn(u32 lin, int n, u32 v)
{
	for (int i = 0; i < n; i++)
		if (pg[(lin + (u32)i) >> 12])
			*at(lin + (u32)i) = (u8)(v >> (8 * i));
		else
			vga_wr(lin + (u32)i - 0xA0000, v >> (8 * i) & 0xFF);
}

static u32 rd_high(u32 lin, int n)
{
	u32 v = 0;
	if (lin >= 0x110000u && lin <= ~0u - 3) {
		const u8 *p = host(lin, n, 0);
		return n == 4 ? ld32(p) : n == 2 ? ld16(p) : *p;
	}
	for (int i = 0; i < n; i++) {
		u32 a = lin + (u32)i;
		v |= (u32)(a < 0x110000u ? *at(a) : *host(a, 1, 0)) << (8 * i);
	}
	return v;
}

static void wr_high(u32 lin, int n, u32 v)
{
	if (lin >= 0x110000u && lin <= ~0u - 3) {
		u8 *p = host(lin, n, 1);
		if (n == 4)
			st32(p, v);
		else if (n == 2)
			st16(p, v);
		else
			*p = (u8)v;
		return;
	}
	for (int i = 0; i < n; i++) {
		u32 a = lin + (u32)i;
		if (a < 0x110000u)
			JIT_WROTE(a, 1);
		*(a < 0x110000u ? at(a) : host(a, 1, 1)) = (u8)(v >> (8 * i));
	}
}

static u32 rdlin(u32 lin, int n)
{
	if (lin > 0x10FFFCu)
		return rd_high(lin, n);
	if (!pg[lin >> 12] || !pg[(lin + (u32)n - 1) >> 12])
		return vga_rdn(lin, n);
	if ((lin & 0xFFF) <= 0x1000u - (u32)n) {
		const u8 *p = at(lin);
		if (n == 1)
			return *p;
		return n == 2 ? ld16(p) : ld32(p);
	}
	u32 v = 0;
	for (int i = 0; i < n; i++)
		v |= (u32)*at(lin + (u32)i) << (8 * i);
	return v;
}

static void wrlin(u32 lin, int n, u32 v)
{
	if (lin > 0x10FFFCu) {
		wr_high(lin, n, v);
		return;
	}
	JIT_WROTE(lin, n);
	if (!pg[lin >> 12] || !pg[(lin + (u32)n - 1) >> 12]) {
		vga_wrn(lin, n, v);
		return;
	}
	if ((lin & 0xFFF) <= 0x1000u - (u32)n) {
		u8 *p = at(lin);
		if (n == 1)
			*p = (u8)v;
		else if (n == 2)
			st16(p, v);
		else
			st32(p, v);
		return;
	}
	for (int i = 0; i < n; i++)
		*at(lin + (u32)i) = (u8)(v >> (8 * i));
}

/* beyond the segment's limit: #GP in real mode (for the runner, as v86 mode has it), #SS or #GP in protected */
static COLD void lim_slow(int s, u32 off, int n)
{
	if (sx[s] == 1) {                       /* expanding down: above the limit, up to 64 KB or 4 GB */
		u32 top = sbig[s] ? ~0u : 0xFFFFu;
		if (off > slim[s] && off <= top && top - off >= (u32)n - 1)
			return;
	}
	if (!pm)
		gp();
	pm_fault(s == SS ? 12 : 13, 0);
}

static inline void lim(int s, u32 off, int n)
{
	if (sx[s] || off > slim[s] || slim[s] - off < (u32)n - 1)
		lim_slow(s, off, n);
}

static inline u32 rd(int s, u32 off, int n)
{
	lim(s, off, n);
	far_at |= off;
	return rdlin(sbase[s] + off, n);
}

static inline void wr(int s, u32 off, int n, u32 v)
{
	lim(s, off, n);
	far_at |= off;
	wrlin(sbase[s] + off, n, v);
}

static inline u32 fetch8(void)
{
	if (ip > slim[CS])
		lim_slow(CS, ip, 1);
	u32 a = sbase[CS] + ip++;
	return a < 0x110000u ? *at(a) : *host(a, 1, 0);
}
static inline u32 fetch16(void) { u32 v = fetch8(); return v | fetch8() << 8; }
static inline u32 fetch32(void) { u32 v = fetch16(); return v | fetch16() << 16; }
static inline u32 fetchn(int n) { return n == 1 ? fetch8() : n == 2 ? fetch16() : fetch32(); }

static void real_seg(int s, u32 v)
{
	sel[s] = v & 0xFFFF;
	sbase[s] = sel[s] << 4;
	slim[s] = flat && s != CS ? ~0u : 0xFFFF;
	sx[s] = sbig[s] = 0;
}

/* a segment register in the moment of protected mode: from the program's GDT; 0 for one that isn't there */
static COLD void pe_seg(int s, u32 v)
{
	u32 d = gdt + (v & 0xFFF8), lo = 0, hi = 0;
	sel[s] = v & 0xFFFF;
	if (v & 0xFFF8) {
		lo = rdlin(d, 4);
		hi = rdlin(d + 4, 4);
	}
	sbase[s] = lo >> 16 | (hi & 0xFF) << 16 | (hi & 0xFF000000u);
	slim[s] = (lo & 0xFFFF) | (hi & 0xF0000);
	if (hi & 0x800000)
		slim[s] = slim[s] << 12 | 0xFFF;
	sx[s] = sbig[s] = 0;
}

/* A selector's descriptor, from the program's table (and 40h, the BIOS's data, as the PC's kernel has it): its high
 * word, 0 if there is none */
static COLD u32 descriptor(u32 v, u32 *base, u32 *limit)
{
	u32 lo, hi;
	v &= 0xFFFF;
	if ((v & 0xFFFC) == 0x40) {
		lo = 0x0400FFFFu;
		hi = 0x0000F200u;
	} else {
		if (!(v & 4) || v >> 3 >= VM_NLDT)
			return 0;
		lo = ldt[v >> 3][0];
		hi = ldt[v >> 3][1];
		if (!hi)
			return 0;
	}
	*base = lo >> 16 | (hi & 0xFF) << 16 | (hi & 0xFF000000u);
	*limit = (lo & 0xFFFF) | (hi & 0xF0000);
	if (hi & 0x800000)
		*limit = *limit << 12 | 0xFFF;
	return hi;
}

/* Protected mode: v into segment register s, as the processor checks it; false (fault 0), or the fault */
static COLD int pm_seg(int s, u32 v, int fault)
{
	u32 base = 0, limit = 0, hi, err = v & 0xFFFC;
	v &= 0xFFFF;
	if (!(v & ~3u)) {                       /* null: for data only, and no use */
		if (s == CS || s == SS)
			goto bad;
		sel[s] = v;
		sbase[s] = slim[s] = 0;
		sx[s] = 2;
		sbig[s] = 0;
		return 1;
	}
	hi = descriptor(v, &base, &limit);
	if (!hi || ((v & 0xFFFC) == 0x40 && (s == CS || s == SS)))
		goto bad;
	int code = hi >> 11 & 1, rw = hi >> 9 & 1;
	if (s == CS ? !code : s == SS ? code || !rw : code && !rw)
		goto bad;
	if (!(hi & 0x8000)) {                   /* not there */
		if (fault)
			pm_fault(s == SS ? 12 : 11, err);
		return 0;
	}
	sel[s] = s == CS ? v | 3 : v;
	sbase[s] = base;
	slim[s] = limit;
	sx[s] = !code && (hi & 0x400) ? 1 : 0;
	sbig[s] = hi >> 22 & 1;
	if (s == CS)
		c32 = sbig[s];
	else if (s == SS)
		ss32 = sbig[s];
	return 1;
bad:
	if (fault)
		pm_fault(13, err);
	return 0;
}

static inline void setseg(int s, u32 v)
{
	if (pm)
		(void)pm_seg(s, v, 1);
	else if (pe)
		pe_seg(s, v);
	else
		real_seg(s, v);
}

void cpu86_ldt(unsigned int n, unsigned int lo, unsigned int hi)
{
	if (n >= VM_NLDT)
		return;
	if (lo | hi)
		hi = (hi & 0xFFDFFFFFu) | 0x7000;       /* ring 3, not a system segment: as v86.c's v86_ldt */
	ldt[n][0] = lo;
	ldt[n][1] = hi;
}

/* ---- registers -------------------------------------------------------------------------------------------------- */

static inline u32 mask(int n) { return n == 4 ? 0xFFFFFFFFu : n == 2 ? 0xFFFFu : 0xFFu; }

static inline u32 getreg(u32 r, int n)
{
	if (n == 1)
		return r < 4 ? R[r] & 0xFF : R[r - 4] >> 8 & 0xFF;
	return R[r] & mask(n);
}

static inline void setreg(u32 r, int n, u32 v)
{
	if (n == 1) {
		if (r < 4)
			R[r] = (R[r] & ~0xFFu) | (v & 0xFF);
		else
			R[r - 4] = (R[r - 4] & ~0xFF00u) | (v & 0xFF) << 8;
	} else if (n == 2)
		R[r] = (R[r] & 0xFFFF0000u) | (v & 0xFFFF);
	else
		R[r] = v;
}

/* a register that counts or points, as wide as the addresses (CX, SI, DI) */
static inline u32 areg(int r) { return asz == 4 ? R[r] : R[r] & 0xFFFF; }
static inline void set_areg(int r, u32 v) { if (asz == 4) R[r] = v; else R[r] = (R[r] & 0xFFFF0000u) | (v & 0xFFFF); }

static void decode(void)
{
	modrm = fetch8();
	u32 mod = modrm >> 6;
	mreg = modrm >> 3 & 7;
	mrm = modrm & 7;
	if (mod == 3) {
		misreg = 1;
		return;
	}
	misreg = 0;
	int s = DS;
	u32 a;
	if (asz == 2) {
		switch (mrm) {
		case 0: a = R[EBX] + R[ESI]; break;
		case 1: a = R[EBX] + R[EDI]; break;
		case 2: a = R[EBP] + R[ESI]; s = SS; break;
		case 3: a = R[EBP] + R[EDI]; s = SS; break;
		case 4: a = R[ESI]; break;
		case 5: a = R[EDI]; break;
		case 6:
			if (mod == 0)
				a = fetch16();
			else {
				a = R[EBP];
				s = SS;
			}
			break;
		default: a = R[EBX]; break;
		}
		if (mod == 1)
			a += (u32)(s32)(s8)fetch8();
		else if (mod == 2)
			a += fetch16();
		a &= 0xFFFF;
	} else {
		u32 base = mrm;
		if (mrm == 4) {
			u32 sib = fetch8(), idx = sib >> 3 & 7;
			base = sib & 7;
			a = idx == 4 ? 0 : R[idx] << (sib >> 6);
			if (base == 5 && mod == 0)
				a += fetch32();
			else {
				a += R[base];
				if (base == ESP || base == EBP)
					s = SS;
			}
		} else if (mrm == 5 && mod == 0)
			a = fetch32();
		else {
			a = R[mrm];
			if (mrm == EBP)
				s = SS;
		}
		if (mod == 1)
			a += (u32)(s32)(s8)fetch8();
		else if (mod == 2)
			a += fetch32();
	}
	moff = a;
	mseg = segov >= 0 ? segov : s;
}

static inline u32 getrm(int n) { return misreg ? getreg(mrm, n) : rd(mseg, moff, n); }
static inline void setrm(int n, u32 v) { if (misreg) setreg(mrm, n, v); else wr(mseg, moff, n, v); }

/* ---- flags ------------------------------------------------------------------------------------------------------ */

static inline u32 parity(u32 v)
{
	v &= 0xFF;
	v ^= v >> 4;
	v ^= v >> 2;
	v ^= v >> 1;
	return ~v & 1;
}

static inline u32 topmask(int top) { return top == 31 ? 0xFFFFFFFFu : (2u << top) - 1; }

static inline void setlazy(u32 res, u32 cv, int top)
{
	lres = res;
	lcv = cv;
	ltop = top;
	lazy = 1;
}

/* any CF, OF and AF with the result's ZF, SF and PF */
static inline void setres(u32 res, int top, u32 c, u32 o, u32 a)
{
	setlazy(res, c << top | (c ^ o) << (top - 1) | a << 3, top);
}

static u32 flags(void)
{
	if (!lazy)
		return fl;
	u32 f = fl & ~ARITH, c = lcv >> ltop & 1;
	f |= c;
	f |= ((lcv >> ltop ^ lcv >> (ltop - 1)) & 1) << 11;
	f |= (lcv >> 3 & 1) << 4;
	if (!(lres & topmask(ltop)))
		f |= ZF;
	f |= (lres >> ltop & 1) << 7;
	f |= parity(lres) << 2;
	return f;
}

static inline void setflags(u32 f)
{
	fl = f;
	lazy = 0;
}

static inline u32 gCF(void) { return lazy ? lcv >> ltop & 1 : fl & CF; }
static inline u32 gZF(void) { return lazy ? !(lres & topmask(ltop)) : fl >> 6 & 1; }
static inline u32 gSF(void) { return lazy ? lres >> ltop & 1 : fl >> 7 & 1; }
static inline u32 gOF(void) { return lazy ? (lcv >> ltop ^ lcv >> (ltop - 1)) & 1 : fl >> 11 & 1; }
static inline u32 gPF(void) { return lazy ? parity(lres) : fl >> 2 & 1; }
static inline u32 gAF(void) { return lazy ? lcv >> 3 & 1 : fl >> 4 & 1; }

static void set_cf_of(u32 c, u32 o)     /* only these two */
{
	setflags((flags() & ~(CF | OF)) | c | o << 11);
}

static int cond(u32 c)
{
	int r;
	switch (c >> 1 & 7) {
	case 0: r = (int)gOF(); break;
	case 1: r = (int)gCF(); break;
	case 2: r = (int)gZF(); break;
	case 3: r = gCF() || gZF(); break;
	case 4: r = (int)gSF(); break;
	case 5: r = (int)gPF(); break;
	case 6: r = gSF() != gOF(); break;
	default: r = gZF() || gSF() != gOF(); break;
	}
	return c & 1 ? !r : r;
}

/* ---- arithmetic ------------------------------------------------------------------------------------------------- */

static u32 alu(u32 op, u32 a, u32 b, int n)     /* ADD OR ADC SBB AND SUB XOR CMP */
{
	int top = n * 8 - 1;
	u32 m = mask(n), r, c;
	a &= m;
	b &= m;
	switch (op) {
	case 0: r = a + b; setlazy(r, (a & b) | ((a | b) & ~r), top); break;
	case 1: r = a | b; setlazy(r, 0, top); break;
	case 2: c = gCF(); r = a + b + c; setlazy(r, (a & b) | ((a | b) & ~r), top); break;
	case 3: c = gCF(); r = a - b - c; setlazy(r, (~a & b) | ((~a | b) & r), top); break;
	case 4: r = a & b; setlazy(r, 0, top); break;
	case 6: r = a ^ b; setlazy(r, 0, top); break;
	default: r = a - b; setlazy(r, (~a & b) | ((~a | b) & r), top); break;
	}
	return r & m;
}

static u32 incdec(u32 a, int n, int dec)
{
	int top = n * 8 - 1;
	u32 c = gCF(), r, cv;
	a &= mask(n);
	if (dec) {
		r = a - 1;
		cv = (~a & 1) | ((~a | 1) & r);
	} else {
		r = a + 1;
		cv = (a & 1) | ((a | 1) & ~r);
	}
	setres(r, top, c, (cv >> top ^ cv >> (top - 1)) & 1, cv >> 3 & 1);
	return r & mask(n);
}

static u32 shift(u32 op, u32 a, u32 cnt, int n)
{
	int bits = n * 8, top = bits - 1;
	u32 m = mask(n), r, c, k;
	a &= m;
	cnt &= 31;
	if (!cnt)
		return a;                       /* the flags as they were */
	switch (op) {
	case 0:                                 /* ROL */
		k = cnt % (u32)bits;
		r = k ? ((a << k) | (a >> (bits - (int)k))) & m : a;
		c = r & 1;
		set_cf_of(c, (r >> top ^ c) & 1);
		return r;
	case 1:                                 /* ROR */
		k = cnt % (u32)bits;
		r = k ? ((a >> k) | (a << (bits - (int)k))) & m : a;
		set_cf_of(r >> top & 1, (r >> top ^ r >> (top - 1)) & 1);
		return r;
	case 2: case 3: {                       /* RCL, RCR: through CF, bits + 1 wide */
		u64 v = (u64)gCF() << bits | a, w = (2ull << bits) - 1;
		k = cnt % (u32)(bits + 1);
		if (k)
			v = op == 2 ? ((v << k) | (v >> (bits + 1 - (int)k))) & w : ((v >> k) | (v << (bits + 1 - (int)k))) & w;
		r = (u32)v & m;
		c = (u32)(v >> bits) & 1;
		set_cf_of(c, op == 2 ? (r >> top ^ c) & 1 : (r >> top ^ r >> (top - 1)) & 1);
		return r;
	}
	case 4: case 6:                         /* SHL */
		r = (a << cnt) & m;
		c = (a << (cnt - 1)) >> top & 1;
		setres(r, top, c, (r >> top ^ c) & 1, 0);
		return r;
	case 5:                                 /* SHR */
		r = a >> cnt;
		setres(r, top, (a >> (cnt - 1)) & 1, a >> top & 1, 0);
		return r;
	default: {                              /* SAR */
		s32 s = n == 1 ? (s8)a : n == 2 ? (s16)a : (s32)a;
		r = (u32)(s >> cnt) & m;
		setres(r, top, (u32)(s >> (cnt - 1)) & 1, 0, 0);
		return r;
	}
	}
}

/* ---- the stack, interrupts -------------------------------------------------------------------------------------- */

static inline u32 spm(void) { return ss32 ? ~0u : 0xFFFFu; }   /* SP or ESP */
static inline void add_sp(u32 d) { u32 m = spm(); R[ESP] = (R[ESP] & ~m) | ((R[ESP] + d) & m); }

static void push(u32 v, int n)
{
	u32 m = spm(), sp = (R[ESP] - (u32)n) & m;
	wr(SS, sp, n, v);
	R[ESP] = (R[ESP] & ~m) | sp;
}

static u32 pop(int n)
{
	u32 m = spm(), sp = R[ESP] & m, v = rd(SS, sp, n);
	R[ESP] = (R[ESP] & ~m) | ((sp + (u32)n) & m);
	return v;
}

static COLD void vector(u32 n)               /* as v86.c's vector() */
{
	push((flags() & 0xFFFF) | 2, 2);
	push(sel[CS], 2);
	push(ip & 0xFFFF, 2);
	fl = flags() & ~IFL;
	lazy = 0;
	ip = rdlin(n * 4, 2);
	setseg(CS, rdlin(n * 4 + 2, 2));
}

static COLD _Noreturn void exc(u32 n)        /* an exception: at the instruction, through its vector */
{
	if (pm)
		pm_fault(n, 0);
	ip = ip0;
	R[ESP] = sp0;
	vector(n);
	longjmp(out, 1);
}

static void irq_check(void)             /* after IF went on */
{
	if (U->pending && (fl & IFL))
		leave(VM_IRQ);
}

static void popflags(u32 f)
{
	setflags((flags() & ~(TFL | VFL)) | (f & (TFL | VFL)));
}

/* ---- ports: what the PC's kernel answers itself (v86.c's opl_quick, pit_quick, joy_*) ----------------------------- */

static struct { int there, busy; u8 buttons, axes; u32 reads, n[4]; } gp_;

static void joy_begin(void)
{
	struct joy j = { .size = sizeof j };
	u32 v = U->speed && U->speed < 4000 ? U->speed : 4000;
	if (U->fastest && U->fastest / 20 < v)
		v = U->fastest / 20;
	v = v < 480 ? 60 : v / 8;               /* reads a millisecond: about eight instructions for each */
	gp_.there = joy_read(&j);
	gp_.buttons = (u8)(~(u32)j.buttons << 4);
	gp_.busy = 1;
	gp_.axes = (u8)j.axes;
	gp_.reads = 0;
	for (int i = 0; i < 4; i++) {           /* 24 to 1124 us, as 0 to 100 kOhm */
		u32 us = 24 + (u32)(j.axis[i] + 512) * 1100 / 1023;
		gp_.n[i] = !(j.axes >> i & 1) ? ~0u : us * v / 1000 + 1;
	}
}

static u32 joy_port(void)
{
	u32 v = gp_.buttons, n = gp_.reads++;
	if (!gp_.there)
		return 0xFF;
	for (int i = 0; i < 4; i++)
		if (n < gp_.n[i])
			v |= 1u << i;
	gp_.busy = (v & gp_.axes) != 0;
	return v;
}

static int opl_quick(u32 op, u32 dx)
{
	dx &= 0xFFFF;
	if (!(U->oplst & 0x100) || !((dx & 0xFFFC) == 0x388 || (dx & 0xFFFC) == 0x220 || (dx & 0xFFFE) == 0x228))
		return 0;
	if (op == 0xEC) {
		setreg(EAX, 1, dx & 1 ? 0 : U->oplst & 0xFF);
		return 1;
	}
	u32 v = R[EAX] & 0xFF;
	if (U->opln >= VM_NOPL || ((dx & 1) && U->oplreg >= 2 && U->oplreg <= 4))
		return 0;
	if (!(dx & 1))
		U->oplreg = v | (dx & 2 ? 0x100 : 0);
	U->oplq[U->opln++] = dx << 8 | v;
	return 1;
}

static u32 pit_part(void)               /* how much of the tick has gone, of 5966: as many instructions as there were */
{
	u32 p = per_tick ? (u32)((u64)ins_tick * 5966 / per_tick) : 0;
	return p > 5965 ? 5965 : p;
}

static COLD int pit_quick(int in, u32 port)
{
	u32 v;
	switch (port & 0xFFFF) {
	case 0x43:
		if (in || (R[EAX] & 0xF0) || !U->pitdiv)
			return 0;
		goto latch;
	case 0x40:
		if (!in || !U->pitdiv)
			return 0;
		if (!(U->pitst & 1)) {
latch:                  v = U->pitcount + (hz200() - U->pithz) * 5966 + pit_part();
			if (v >= U->pitdiv)
				v = U->pitdiv - 1;
			U->pitlatch = U->pithalf ? U->pitdiv - (v * 2) % U->pitdiv : U->pitdiv - v;
			if (!in) {
				U->pitst = 1;
				return 1;
			}
		}
		v = U->pitst & 2 ? U->pitlatch >> 8 : U->pitlatch;
		U->pitst = U->pitst & 2 ? 0 : U->pitst | 2;
		break;
	case 0x201:
		if (!in) {
			joy_begin();
			return 1;
		}
		v = joy_port();
		break;
	case 0x0C:
		if (in || !(U->dma1 & 0x10000))
			return 0;
		U->dmaflip = 0;
		return 1;
	case 0x03:
		if (!in || !(U->dma1 & 0x10000))
			return 0;
		v = U->dmaflip ? U->dma1 >> 8 : U->dma1;
		U->dmaflip ^= 1;
		break;
	case 0x22E:
		if (!in || !(U->sb22e & 0x100))
			return 0;
		v = U->sb22e;
		break;
	default:
		return 0;
	}
	setreg(EAX, 1, v);
	return 1;
}

/* vga.c's ports, without leaving; reading 3DAh is not counted against the program's share of the tick, but its
 * clock goes on with it */
static u32 waited;

static COLD int vga_quick(u32 op)
{
	u32 p = R[EDX] & 0xFFFF, v;
	if (!soft_vga || !vga_on() || p < 0x3C0 || p > 0x3DA)
		return 0;
	int n = op & 1 ? msz : 1;
	if (op == 0xEC || op == 0xED) {
		u32 r = 0;
		for (int i = 0; i < n; i++) {
			v = 0xFF;
			(void)vga_in(p + (u32)i, &v);
			r |= v << (8 * i);
		}
		if (p == 0x3DA) {
			waited++;
			ins_tick = ins_tick ? ins_tick - 1 : 0;
		}
		setreg(EAX, n, r);
		return 1;
	}
	for (int i = 0; i < n; i++)
		(void)vga_out(p + (u32)i, R[EAX] >> (8 * i) & 0xFF);
	if (vga_planar != planar)
		pages();
	return 1;
}

static u32 now_us(void)                 /* the time as the program has seen it go */
{
	u32 part = per_tick ? (u32)((u64)(ins_tick + waited) * 5000 / per_tick) : 0;
	return hz200() * 5000u + (part > 4999 ? 4999 : part);
}

/* cpu86_flat on a PC: ports are the processor's own again. The card's are open to the program there, and the timer's and
 * the AdLib's are the kernel's; here nobody would know of them. */
static inline void pc_ports(void)
{
#ifndef CPU86_SOFT
	if (flat && !pm) {
		ip = ip0;
		leave(VM_IRQ);
	}
#endif
}

static COLD _Noreturn void port_insn(void)   /* for the runner; waiting for the retrace is not counted */
{
	if ((R[EDX] & 0xFFFF) == 0x3DA)
		ins_tick = ins_tick > 6 ? ins_tick - 6 : 0;
	leave(VM_INSN);
}

/* ---- strings ---------------------------------------------------------------------------------------------------- */

static COLD void string(u32 op)
{
	int n = op & 1 ? msz : 1, src = segov >= 0 ? segov : DS;
	u32 d = fl & DF ? (u32)-n : (u32)n;
	for (;;) {
		if (rep && !areg(ECX))
			return;
		u32 a, b;
		switch (op) {
		case 0xA4: case 0xA5:
			wr(ES, areg(EDI), n, rd(src, areg(ESI), n));
			set_areg(ESI, areg(ESI) + d);
			set_areg(EDI, areg(EDI) + d);
			break;
		case 0xA6: case 0xA7:
			a = rd(src, areg(ESI), n);
			b = rd(ES, areg(EDI), n);
			(void)alu(7, a, b, n);
			set_areg(ESI, areg(ESI) + d);
			set_areg(EDI, areg(EDI) + d);
			break;
		case 0xAA: case 0xAB:
			wr(ES, areg(EDI), n, R[EAX]);
			set_areg(EDI, areg(EDI) + d);
			break;
		case 0xAC: case 0xAD:
			setreg(EAX, n, rd(src, areg(ESI), n));
			set_areg(ESI, areg(ESI) + d);
			break;
		default:                        /* SCAS */
			(void)alu(7, R[EAX], rd(ES, areg(EDI), n), n);
			set_areg(EDI, areg(EDI) + d);
			break;
		}
		if (!rep)
			return;
		set_areg(ECX, areg(ECX) - 1);
		if ((op & 0xF6) == 0xA6 && (rep == 0xF3 ? !gZF() : gZF()))
			return;
	}
}

/* ---- the two-byte instructions ---------------------------------------------------------------------------------- */

static u32 bitop(u32 op, u32 v, u32 b, int n)  /* BT BTS BTR BTC; v the operand, b its bit */
{
	b &= (u32)n * 8 - 1;
	setflags((flags() & ~CF) | (v >> b & 1));
	switch (op & 3) {
	case 1: return v | 1u << b;
	case 2: return v & ~(1u << b);
	case 3: return v ^ 1u << b;
	default: return v;
	}
}

static COLD void bits_rm(u32 op, u32 b, int byreg)  /* the operand: a register, or memory with b's further words */
{
	int n = msz;
	if (!misreg && byreg) {
		s32 o = n == 2 ? (s16)b : (s32)b;
		u32 d = n == 2 ? (u32)((o >> 4) * 2) : (u32)((o >> 5) * 4);
		moff = asz == 2 ? (moff + d) & 0xFFFF : moff + d;
	}
	u32 v = getrm(n), r = bitop(op, v, b, n);
	if (op & 3)
		setrm(n, r);
}

static u32 dshift(int left, u32 d, u32 s, u32 c, int n)        /* SHLD, SHRD */
{
	int bits = n * 8, top = bits - 1;
	u32 m = mask(n), r, cf;
	c &= 31;
	if (!c)
		return d;
	d &= m;
	s &= m;
	if (n == 4) {
		u64 t = left ? (u64)d << 32 | s : (u64)s << 32 | d;
		if (left) {
			r = (u32)(t << c >> 32);
			cf = (u32)(t >> (64 - c)) & 1;
		} else {
			r = (u32)(t >> c);
			cf = (u32)(t >> (c - 1)) & 1;
		}
	} else {                                /* 16 bits: d, s, d in a row (beyond 16 it is undefined) */
		u64 t = (u64)d << 32 | (u64)s << 16 | d;
		if (left) {
			r = (u32)(t << c >> 32) & m;
			cf = (u32)(t >> (48 - c)) & 1;
		} else {
			r = (u32)(t >> c) & m;
			cf = (u32)(t >> (c - 1)) & 1;
		}
	}
	setres(r, top, cf, (r >> top ^ d >> top) & 1, 0);
	return r;
}

static void imul_flags(s64 full, u32 r, int n)
{
	s64 back = n == 1 ? (s8)r : n == 2 ? (s16)r : (s32)r;
	u32 c = back != full;
	setres(r, n * 8 - 1, c, c, 0);
}

static COLD u32 imul2(u32 a, u32 b, int n)
{
	s64 x = n == 2 ? (s16)a : (s32)a, y = n == 2 ? (s16)b : (s32)b, p = x * y;
	u32 r = (u32)p & mask(n);
	imul_flags(p, r, n);
	return r;
}

static COLD void twobyte(void)
{
	u32 op = fetch8(), v, r;
	int n = msz;
	if (op >= 0x80 && op <= 0x8F) {         /* Jcc near */
		s32 d = n == 2 ? (s16)fetch16() : (s32)fetch32();
		if (cond(op))
			ip = n == 2 ? (ip + (u32)d) & 0xFFFF : ip + (u32)d;
		return;
	}
	if (op >= 0x90 && op <= 0x9F) {         /* SETcc */
		decode();
		setrm(1, (u32)cond(op));
		return;
	}
	if (op >= 0xC8 && op <= 0xCF) {         /* BSWAP */
		r = op - 0xC8;
		v = R[r];
		if (n == 4)
			R[r] = v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24;
		else
			R[r] &= 0xFFFF0000u;
		return;
	}
	switch (op) {
	case 0x00: {                            /* SLDT ... VERW: not in real mode */
		u32 b, l, h;
		if (!pm)
			exc(6);
		decode();
		switch (mreg) {
		case 0: case 1: setrm(misreg ? n : 2, 0); return;      /* SLDT, STR: none the program would know */
		case 4: case 5:                 /* VERR, VERW */
			h = descriptor(getrm(2), &b, &l);
			v = h && (mreg == 4 ? !(h & 0x800) || (h & 0x200) : !(h & 0x800) && (h & 0x200));
			setflags(v ? flags() | ZF : flags() & ~ZF);
			return;
		default: gp();                  /* LLDT, LTR */
		}
	}
	case 0x01:
		decode();
		if (mreg == 4) {                /* SMSW: protected and virtual, maths chip, as v86 mode on a 486 */
			setrm(misreg ? n : 2, flat && !pe ? 0x0032 : 0x0033);
			return;
		}
		if (flat && !misreg && mreg < 4) {
			if (mreg == 2)
				gdt = rd(mseg, moff + 2, 4) & (n == 4 ? ~0u : 0xFFFFFFu);
			else if (mreg < 2) {            /* SGDT, SIDT; what it says of its IDT (LIDT) isn't needed: it has its interrupts off */
				wr(mseg, moff, 2, mreg ? 0x3FF : 0);
				wr(mseg, moff + 2, 4, 0);
			}
			return;
		}
		if (pm && mreg < 2 && !misreg) {        /* SGDT, SIDT: ring 3 may; nothing to see */
			wr(mseg, moff, 2, 0);
			wr(mseg, moff + 2, 4, 0);
			return;
		}
		gp();                           /* LGDT ...: for the runner */
	case 0x02: case 0x03: {                 /* LAR, LSL */
		u32 b, l, h;
		if (!pm)
			exc(6);
		decode();
		h = descriptor(getrm(2), &b, &l);
		if (!h) {
			setflags(flags() & ~ZF);
			return;
		}
		setreg(mreg, n, op == 2 ? h & (n == 4 ? 0x00F0FF00u : 0xFF00u) : l);
		setflags(flags() | ZF);
		return;
	}
	case 0x20: case 0x22:                   /* MOV r,CR0 and MOV CR0,r */
		r = fetch8();
		if (!flat || (r & 0xF8) != 0xC0)
			gp();
		if (op == 0x20)
			R[r & 7] = pe ? 0x33 : 0x32;
		else
			pe = R[r & 7] & 1;
		return;
	case 0x0B: case 0xFF:
		exc(6);
	case 0xA0: push(sel[FS], n); return;
	case 0xA1: setseg(FS, pop(n)); return;
	case 0xA8: push(sel[GS], n); return;
	case 0xA9: setseg(GS, pop(n)); return;
	case 0xA2:                              /* CPUID: a 486 */
		v = R[EAX];
		if (v == 0) {
			R[EAX] = 1;
			R[EBX] = 0x756E6547;            /* "GenuineIntel" */
			R[EDX] = 0x49656E69;
			R[ECX] = 0x6C65746E;
		} else {
			R[EAX] = v == 1 ? 0x0430 : 0;
			R[EBX] = R[ECX] = R[EDX] = 0;
		}
		return;
	case 0xA3: case 0xAB: case 0xB3: case 0xBB:
		decode();
		bits_rm(op >> 3 & 3, getreg(mreg, n), 1);
		return;
	case 0xBA:
		decode();
		if (mreg < 4)
			exc(6);
		bits_rm(mreg & 3, fetch8(), 0);
		return;
	case 0xA4: case 0xA5: case 0xAC: case 0xAD: {
		decode();
		u32 c = op & 1 ? R[ECX] & 0xFF : fetch8();
		setrm(n, dshift(op < 0xA8, getrm(n), getreg(mreg, n), c, n));
		return;
	}
	case 0xAF:
		decode();
		setreg(mreg, n, imul2(getreg(mreg, n), getrm(n), n));
		return;
	case 0xB0: case 0xB1: {                 /* CMPXCHG */
		int k = op & 1 ? n : 1;
		decode();
		v = getrm(k);
		(void)alu(7, R[EAX], v, k);
		if (gZF())
			setrm(k, getreg(mreg, k));
		else {
			setrm(k, v);
			setreg(EAX, k, v);
		}
		return;
	}
	case 0xC0: case 0xC1: {                 /* XADD */
		int k = op & 1 ? n : 1;
		decode();
		v = getrm(k);
		r = alu(0, v, getreg(mreg, k), k);
		setreg(mreg, k, v);
		setrm(k, r);
		return;
	}
	case 0xB2: case 0xB4: case 0xB5: {      /* LSS, LFS, LGS */
		decode();
		if (misreg)
			exc(6);
		v = rd(mseg, moff, n);
		r = rd(mseg, moff + (u32)n, 2);
		setseg(op == 0xB2 ? SS : op == 0xB4 ? FS : GS, r);
		setreg(mreg, n, v);
		return;
	}
	case 0xB6: case 0xB7: case 0xBE: case 0xBF: {
		int k = op & 1 ? 2 : 1;
		decode();
		v = getrm(k);
		if (op >= 0xBE)
			v = k == 1 ? (u32)(s32)(s8)v : (u32)(s32)(s16)v;
		setreg(mreg, n, v);
		return;
	}
	case 0xBC: case 0xBD:                   /* BSF, BSR */
		decode();
		v = getrm(n);
		if (!v) {
			setflags(flags() | ZF);
			return;
		}
		setreg(mreg, n, op == 0xBC ? (u32)__builtin_ctz(v) : 31u - (u32)__builtin_clz(v));
		setflags(flags() & ~ZF);
		return;
	default:                                /* CLTS, INVD, MOV CRn ...: privileged, for the runner; the rest unknown */
		if (op == 0x06 || op == 0x08 || op == 0x09 || (op >= 0x20 && op <= 0x26) || (op >= 0x30 && op <= 0x33))
			gp();
		exc(6);
	}
}

/* ---- one instruction -------------------------------------------------------------------------------------------- */

static COLD void group3(int n)               /* F6, F7 */
{
	u32 v = getrm(n), m = mask(n), top = (u32)n * 8 - 1;
	switch (mreg) {
	case 0: case 1:
		(void)alu(4, v, fetchn(n), n);
		return;
	case 2: setrm(n, ~v & m); return;
	case 3: setrm(n, alu(5, 0, v, n)); return;
	case 4: {                               /* MUL */
		u64 p = (u64)(R[EAX] & m) * v;
		u32 c;
		if (n == 1) {
			setreg(EAX, 2, (u32)p);
			c = (u32)p >> 8 != 0;
		} else if (n == 2) {
			setreg(EAX, 2, (u32)p);
			setreg(EDX, 2, (u32)p >> 16);
			c = (u32)p >> 16 != 0;
		} else {
			R[EAX] = (u32)p;
			R[EDX] = (u32)(p >> 32);
			c = R[EDX] != 0;
		}
		setres((u32)p, (int)top, c, c, 0);
		return;
	}
	case 5: {                               /* IMUL */
		s64 a = n == 1 ? (s8)R[EAX] : n == 2 ? (s16)R[EAX] : (s32)R[EAX], b = n == 1 ? (s8)v : n == 2 ? (s16)v : (s32)v, p = a * b;
		if (n == 1)
			setreg(EAX, 2, (u32)p);
		else if (n == 2) {
			setreg(EAX, 2, (u32)p);
			setreg(EDX, 2, (u32)p >> 16);
		} else {
			R[EAX] = (u32)p;
			R[EDX] = (u32)((u64)p >> 32);
		}
		imul_flags(p, (u32)p & m, n);
		return;
	}
	case 6: {                               /* DIV */
		if (!v)
			exc(0);
		u64 a = n == 1 ? R[EAX] & 0xFFFF : n == 2 ? (R[EDX] & 0xFFFF) << 16 | (R[EAX] & 0xFFFF) : (u64)R[EDX] << 32 | R[EAX];
		u64 q = a / v, r = a % v;
		if (q > m)
			exc(0);
		if (n == 1)
			setreg(EAX, 2, (u32)(r << 8 | q));
		else {
			setreg(EAX, n, (u32)q);
			setreg(EDX, n, (u32)r);
		}
		return;
	}
	default: {                              /* IDIV */
		s64 d = n == 1 ? (s8)v : n == 2 ? (s16)v : (s32)v;
		if (!d)
			exc(0);
		s64 a = n == 1 ? (s16)R[EAX] : n == 2 ? (s32)((R[EDX] & 0xFFFF) << 16 | (R[EAX] & 0xFFFF)) : (s64)((u64)R[EDX] << 32 | R[EAX]);
		if (n == 4 && a == (s64)0x8000000000000000ull && d == -1)
			exc(0);
		s64 q = a / d, r = a % d, lim = n == 1 ? 0x7F : n == 2 ? 0x7FFF : 0x7FFFFFFF;
		if (q > lim || q < -lim - 1)
			exc(0);
		if (n == 1)
			setreg(EAX, 2, ((u32)r & 0xFF) << 8 | ((u32)q & 0xFF));
		else {
			setreg(EAX, n, (u32)q);
			setreg(EDX, n, (u32)r);
		}
		return;
	}
	}
}

static void jump_near(s32 d)
{
	ip = msz == 2 ? (ip + (u32)d) & 0xFFFF : ip + (u32)d;
}

static void exec1(void)
{
	u32 op, v, r;
	ip0 = ip;
	sp0 = R[ESP];
	msz = asz = c32 ? 4 : 2;
	segov = -1;
	rep = 0;
	for (;;) {
		op = fetch8();
		switch (op) {
		case 0x26: segov = ES; continue;
		case 0x2E: segov = CS; continue;
		case 0x36: segov = SS; continue;
		case 0x3E: segov = DS; continue;
		case 0x64: segov = FS; continue;
		case 0x65: segov = GS; continue;
		case 0x66: msz = c32 ? 2 : 4; continue;
		case 0x67: asz = c32 ? 2 : 4; continue;
		case 0xF0: continue;
		case 0xF2: case 0xF3: rep = (int)op; continue;
		default: break;
		}
		break;
	}
	int n = msz;
	if (op < 0x40 && (op & 7) < 6) {        /* ADD OR ADC SBB AND SUB XOR CMP */
		u32 a = op >> 3;
		switch (op & 7) {
		case 0: decode(); r = alu(a, getrm(1), getreg(mreg, 1), 1); if (a != 7) setrm(1, r); return;
		case 1: decode(); r = alu(a, getrm(n), getreg(mreg, n), n); if (a != 7) setrm(n, r); return;
		case 2: decode(); r = alu(a, getreg(mreg, 1), getrm(1), 1); if (a != 7) setreg(mreg, 1, r); return;
		case 3: decode(); r = alu(a, getreg(mreg, n), getrm(n), n); if (a != 7) setreg(mreg, n, r); return;
		case 4: r = alu(a, R[EAX], fetch8(), 1); if (a != 7) setreg(EAX, 1, r); return;
		default: r = alu(a, R[EAX], fetchn(n), n); if (a != 7) setreg(EAX, n, r); return;
		}
	}
	if (op >= 0x40 && op < 0x50) {
		r = op & 7;
		setreg(r, n, incdec(R[r], n, op >= 0x48));
		return;
	}
	if (op >= 0x50 && op < 0x58) {
		push(R[op & 7], n);             /* PUSH SP: as it was before */
		return;
	}
	if (op >= 0x58 && op < 0x60) {
		v = pop(n);
		setreg(op & 7, n, v);
		return;
	}
	if (op >= 0x70 && op < 0x80) {
		s32 d = (s8)fetch8();
		if (cond(op))
			jump_near(d);
		return;
	}
	if (op >= 0x91 && op <= 0x97) {
		r = op & 7;
		v = getreg(r, n);
		setreg(r, n, R[EAX]);
		setreg(EAX, n, v);
		return;
	}
	if (op >= 0xB0 && op <= 0xB7) {
		setreg(op & 7, 1, fetch8());
		return;
	}
	if (op >= 0xB8 && op <= 0xBF) {
		setreg(op & 7, n, fetchn(n));
		return;
	}
	if (op >= 0xD8 && op <= 0xDF) {         /* the x87: none */
		decode();
		return;
	}
	switch (op) {
	case 0x06: push(sel[ES], n); return;
	case 0x07: setseg(ES, pop(n)); return;
	case 0x0E: push(sel[CS], n); return;
	case 0x0F: twobyte(); return;
	case 0x16: push(sel[SS], n); return;
	case 0x17: setseg(SS, pop(n)); return;
	case 0x1E: push(sel[DS], n); return;
	case 0x1F: setseg(DS, pop(n)); return;
	case 0x27: case 0x2F: {                 /* DAA, DAS */
		u32 al = R[EAX] & 0xFF, old = al, c = gCF(), a = gAF(), cf = 0;
		if ((al & 0xF) > 9 || a) {
			al = op == 0x27 ? al + 6 : al - 6;
			cf = c || al > 0xFF;
			a = 1;
		} else
			a = 0;
		if (old > 0x99 || c) {
			al = op == 0x27 ? al + 0x60 : al - 0x60;
			cf = 1;
		} else if (op == 0x27)
			cf = 0;
		al &= 0xFF;
		setreg(EAX, 1, al);
		setres(al, 7, cf, 0, a);
		return;
	}
	case 0x37: case 0x3F: {                 /* AAA, AAS */
		u32 ax = R[EAX] & 0xFFFF, c = 0;
		if ((ax & 0xF) > 9 || gAF()) {
			ax = op == 0x37 ? ax + 0x106 : ax - 6 - 0x100;    /* as processors since the Pentium Pro */
			c = 1;
		}
		ax &= 0xFF0F;
		setreg(EAX, 2, ax);
		setres(ax & 0xFF, 7, c, 0, c);
		return;
	}
	case 0x60: {                            /* PUSHA */
		u32 sp = R[ESP];
		for (int i = 0; i < 8; i++)
			push(i == ESP ? sp : R[i], n);
		return;
	}
	case 0x61:
		for (int i = 7; i >= 0; i--) {
			v = pop(n);
			if (i != ESP)
				setreg((u32)i, n, v);
		}
		return;
	case 0x62: {                            /* BOUND */
		decode();
		if (misreg)
			exc(6);
		s32 i = n == 2 ? (s16)getreg(mreg, 2) : (s32)R[mreg];
		s32 lo = n == 2 ? (s16)rd(mseg, moff, 2) : (s32)rd(mseg, moff, 4);
		s32 hi = n == 2 ? (s16)rd(mseg, (moff + 2) & (asz == 2 ? 0xFFFF : ~0u), 2) : (s32)rd(mseg, moff + 4, 4);
		if (i < lo || i > hi)
			exc(5);
		return;
	}
	case 0x63:                              /* ARPL: not in real mode */
		if (!pm)
			exc(6);
		decode();
		v = getrm(2);
		r = getreg(mreg, 2);
		if ((v & 3) < (r & 3)) {
			setrm(2, (v & ~3u) | (r & 3));
			setflags(flags() | ZF);
		} else
			setflags(flags() & ~ZF);
		return;
	case 0x68: push(fetchn(n), n); return;
	case 0x6A: push((u32)(s32)(s8)fetch8(), n); return;
	case 0x69: case 0x6B:
		decode();
		v = op == 0x69 ? fetchn(n) : (u32)(s32)(s8)fetch8();
		setreg(mreg, n, imul2(getrm(n), v, n));
		return;
	case 0x6C: case 0x6D: case 0x6E: case 0x6F:
		pc_ports();
		port_insn();
	case 0x80: case 0x82:
		decode();
		v = fetch8();
		r = alu(mreg, getrm(1), v, 1);
		if (mreg != 7)
			setrm(1, r);
		return;
	case 0x81: case 0x83:
		decode();
		v = op == 0x81 ? fetchn(n) : (u32)(s32)(s8)fetch8();
		r = alu(mreg, getrm(n), v, n);
		if (mreg != 7)
			setrm(n, r);
		return;
	case 0x84: decode(); (void)alu(4, getrm(1), getreg(mreg, 1), 1); return;
	case 0x85: decode(); (void)alu(4, getrm(n), getreg(mreg, n), n); return;
	case 0x86: case 0x87: {
		int k = op & 1 ? n : 1;
		decode();
		v = getrm(k);
		setrm(k, getreg(mreg, k));
		setreg(mreg, k, v);
		return;
	}
	case 0x88: decode(); setrm(1, getreg(mreg, 1)); return;
	case 0x89: decode(); setrm(n, getreg(mreg, n)); return;
	case 0x8A: decode(); setreg(mreg, 1, getrm(1)); return;
	case 0x8B: decode(); setreg(mreg, n, getrm(n)); return;
	case 0x8C:
		decode();
		if (mreg > 5)
			exc(6);
		setrm(misreg ? n : 2, sel[mreg]);
		return;
	case 0x8D:
		decode();
		if (misreg)
			exc(6);
		setreg(mreg, n, moff);
		return;
	case 0x8E:
		decode();
		if (mreg > 5 || mreg == CS)
			exc(6);
		setseg((int)mreg, getrm(2));
		return;
	case 0x8F:
		decode();
		v = pop(n);
		setrm(n, v);
		return;
	case 0x90: return;
	case 0x98:
		if (n == 2)
			setreg(EAX, 2, (u32)(s32)(s8)R[EAX]);
		else
			R[EAX] = (u32)(s32)(s16)R[EAX];
		return;
	case 0x99:
		if (n == 2)
			setreg(EDX, 2, R[EAX] & 0x8000 ? 0xFFFF : 0);
		else
			R[EDX] = R[EAX] & 0x80000000u ? 0xFFFFFFFFu : 0;
		return;
	case 0x9A:
		v = fetchn(n);
		r = fetch16();
		push(sel[CS], n);
		push(ip, n);
		setseg(CS, r);
		ip = n == 2 ? v & 0xFFFF : v;
		return;
	case 0x9B: return;                      /* WAIT */
	case 0x9C:                              /* PUSHF: IOPL 3 whatever it made it, as v86.c; 0 in protected mode */
		if (n == 4)
			push(0, 2);
		push(pm ? (flags() & 0x0FFF) | 2 : (flags() & 0xFFFF) | 0x3002, 2);
		return;
	case 0x9D:
		v = pop(2);
		if (n == 4)
			(void)pop(2);
		popflags(v);
		irq_check();
		return;
	case 0x9E: setflags((flags() & ~0xD5u) | (R[EAX] >> 8 & 0xD5)); return;
	case 0x9F: setreg(EAX + 4, 1, (flags() & 0xD5) | 2); return;
	case 0xA0: case 0xA1: case 0xA2: case 0xA3: {
		int k = op & 1 ? n : 1, s = segov >= 0 ? segov : DS;
		u32 off = asz == 2 ? fetch16() : fetch32();
		if (op < 0xA2)
			setreg(EAX, k, rd(s, off, k));
		else
			wr(s, off, k, R[EAX]);
		return;
	}
	case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
		string(op);
		return;
	case 0xA8: (void)alu(4, R[EAX], fetch8(), 1); return;
	case 0xA9: (void)alu(4, R[EAX], fetchn(n), n); return;
	case 0xC0: case 0xC1: {
		int k = op & 1 ? n : 1;
		decode();
		v = getrm(k);
		r = fetch8();
		setrm(k, shift(mreg, v, r, k));
		return;
	}
	case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
		int k = op & 1 ? n : 1;
		decode();
		setrm(k, shift(mreg, getrm(k), op < 0xD2 ? 1 : R[ECX] & 0xFF, k));
		return;
	}
	case 0xC2: case 0xC3:
		v = op == 0xC2 ? fetch16() : 0;
		ip = pop(n);
		add_sp(v);
		return;
	case 0xC4: case 0xC5:
		decode();
		if (misreg)
			exc(6);
		v = rd(mseg, moff, n);
		r = rd(mseg, (moff + (u32)n) & (asz == 2 ? 0xFFFF : ~0u), 2);
		setseg(op == 0xC4 ? ES : DS, r);
		setreg(mreg, n, v);
		return;
	case 0xC6: decode(); setrm(1, fetch8()); return;
	case 0xC7: decode(); setrm(n, fetchn(n)); return;
	case 0xC8: {                            /* ENTER */
		u32 size = fetch16(), level = fetch8() & 31, m = spm();
		push(R[EBP], n);
		u32 frame = R[ESP] & m;
		if (level) {
			for (u32 i = 1; i < level; i++) {
				u32 bp = (R[EBP] - (u32)n) & m;
				R[EBP] = (R[EBP] & ~m) | bp;
				push(rd(SS, bp, n), n);
			}
			push(frame, n);
		}
		setreg(EBP, n, frame);
		add_sp(0u - size);
		return;
	}
	case 0xC9: {
		u32 m = spm();
		R[ESP] = (R[ESP] & ~m) | (R[EBP] & m);
		setreg(EBP, n, pop(n));
		return;
	}
	case 0xCA: case 0xCB:
		v = op == 0xCA ? fetch16() : 0;
		ip = pop(n);
		setseg(CS, pop(n));
		add_sp(v);
		return;
	case 0xCC: if (pm) gp(); vector(3); return;          /* protected mode: the runner's (dpmi.c) */
	case 0xCD: if (pm) gp(); v = fetch8(); vector(v); return;
	case 0xCE: if (gOF()) { if (pm) gp(); vector(4); } return;
	case 0xCF:                              /* IRET */
		v = pop(n);
		r = pop(n);
		{
			u32 f = pop(n);
			ip = n == 2 ? v & 0xFFFF : v;
			setseg(CS, r);
			popflags(f);
		}
		irq_check();
		return;
	case 0xD4:                              /* AAM */
		v = fetch8();
		if (!v)
			exc(0);
		r = R[EAX] & 0xFF;
		setreg(EAX, 2, (r / v) << 8 | r % v);
		setres(r % v, 7, 0, 0, 0);
		return;
	case 0xD5:                              /* AAD */
		v = fetch8();
		r = ((R[EAX] >> 8 & 0xFF) * v + (R[EAX] & 0xFF)) & 0xFF;
		setreg(EAX, 2, r);
		setres(r, 7, 0, 0, 0);
		return;
	case 0xD6: setreg(EAX, 1, gCF() ? 0xFF : 0); return;   /* SALC */
	case 0xD7: {                            /* XLAT */
		int s = segov >= 0 ? segov : DS;
		setreg(EAX, 1, rd(s, (areg(EBX) + (R[EAX] & 0xFF)) & (asz == 2 ? 0xFFFF : ~0u), 1));
		return;
	}
	case 0xE0: case 0xE1: case 0xE2: {      /* LOOPNZ, LOOPZ, LOOP */
		s32 d = (s8)fetch8();
		set_areg(ECX, areg(ECX) - 1);
		if (areg(ECX) && (op == 0xE2 || (op == 0xE1) == (int)gZF()))
			jump_near(d);
		return;
	}
	case 0xE3: {
		s32 d = (s8)fetch8();
		if (!areg(ECX))
			jump_near(d);
		return;
	}
	case 0xE4: case 0xE6:
		pc_ports();
		if (msz == 2 && pit_quick(op == 0xE4, fetch8()))
			return;
		port_insn();
	case 0xEC: case 0xEE:
		pc_ports();
		if (msz == 2 && (opl_quick(op, R[EDX]) || pit_quick(op == 0xEC, R[EDX])))
			return;
		if (vga_quick(op))
			return;
		port_insn();
	case 0xE5: case 0xE7:
		pc_ports();
		port_insn();
	case 0xED: case 0xEF:
		pc_ports();
		if (vga_quick(op))
			return;
		port_insn();
	case 0xE8: {
		s32 d = n == 2 ? (s16)fetch16() : (s32)fetch32();
		push(ip, n);
		jump_near(d);
		return;
	}
	case 0xE9: jump_near(n == 2 ? (s16)fetch16() : (s32)fetch32()); return;
	case 0xEA:
		v = fetchn(n);
		r = fetch16();
		setseg(CS, r);
		ip = n == 2 ? v & 0xFFFF : v;
		return;
	case 0xEB: jump_near((s8)fetch8()); return;
	case 0xF1: if (!pm) vector(1); return;
	case 0xF4: leave(VM_INSN);              /* HLT */
	case 0xF5: setflags(flags() ^ CF); return;
	case 0xF6: decode(); group3(1); return;
	case 0xF7: decode(); group3(n); return;
	case 0xF8: setflags(flags() & ~CF); return;
	case 0xF9: setflags(flags() | CF); return;
	case 0xFA: fl &= ~IFL; return;
	case 0xFB: fl |= IFL; irq_check(); return;
	case 0xFC: fl &= ~DF; return;
	case 0xFD: fl |= DF; return;
	case 0xFE:
		decode();
		if (mreg > 1)
			exc(6);
		setrm(1, incdec(getrm(1), 1, (int)mreg));
		return;
	case 0xFF:
		decode();
		switch (mreg) {
		case 0: case 1: setrm(n, incdec(getrm(n), n, (int)mreg)); return;
		case 2:
			v = getrm(n);
			push(ip, n);
			ip = n == 2 ? v & 0xFFFF : v;
			return;
		case 3: case 5:
			if (misreg)
				exc(6);
			v = rd(mseg, moff, n);
			r = rd(mseg, (moff + (u32)n) & (asz == 2 ? 0xFFFF : ~0u), 2);
			if (mreg == 3) {
				push(sel[CS], n);
				push(ip, n);
			}
			setseg(CS, r);
			ip = n == 2 ? v & 0xFFFF : v;
			return;
		case 4:
			v = getrm(n);
			ip = n == 2 ? v & 0xFFFF : v;
			return;
		case 6: push(getrm(n), n); return;
		default: exc(6);
		}
	default:
		exc(6);
	}
}

/* ---- the loop --------------------------------------------------------------------------------------------------- */

/* false: protected mode, and its CS or SS is no good (VM_TRAP, #GP, as v86.c's run_pm) */
static COLD int load(struct vm86 *u)
{
	R[EAX] = u->eax; R[EBX] = u->ebx; R[ECX] = u->ecx; R[EDX] = u->edx;
	R[ESI] = u->esi; R[EDI] = u->edi; R[EBP] = u->ebp; R[ESP] = u->esp;
	pm = u->pm != 0;
	if (pm) {
		ip = u->eip;
		if (!pm_seg(CS, u->cs, 0) || !pm_seg(SS, u->ss, 0) || ip > slim[CS]) {
			u->vec = 13;
			u->err = !pm_seg(CS, u->cs, 0) ? u->cs & 0xFFFC : !pm_seg(SS, u->ss, 0) ? u->ss & 0xFFFC : 0;
			return 0;
		}
		const unsigned int *d[4] = { &u->ds, &u->es, &u->fs, &u->gs };
		const int which[4] = { DS, ES, FS, GS };
		for (int i = 0; i < 4; i++)
			if (!pm_seg(which[i], *d[i], 0))
				(void)pm_seg(which[i], 0, 0);   /* one the processor would refuse: none, as the PC's kernel does */
	} else {
		ip = u->eip & 0xFFFF;
		c32 = ss32 = 0;
		real_seg(CS, u->cs); real_seg(SS, u->ss); real_seg(DS, u->ds); real_seg(ES, u->es); real_seg(FS, u->fs);
		real_seg(GS, u->gs);
	}
	fl = u->eflags & (TFL | VFL);
	lazy = 0;
	if (pg_mem != u->mem || planar != vga_planar) {
		pg_mem = u->mem;
		pages();
	}
	return 1;
}

static COLD void store(struct vm86 *u)
{
	u->eax = R[EAX]; u->ebx = R[EBX]; u->ecx = R[ECX]; u->edx = R[EDX];
	u->esi = R[ESI]; u->edi = R[EDI]; u->ebp = R[EBP]; u->esp = R[ESP];
	u->eip = ip;
	u->cs = sel[CS]; u->ss = sel[SS]; u->ds = sel[DS]; u->es = sel[ES]; u->fs = sel[FS]; u->gs = sel[GS];
	u->eflags = flags() & (TFL | VFL);
}

/* Every CHECK instructions: has the timer gone on, has the program had its share of this tick? */
static void timing(void)
{
	u32 t = hz200();
	if (t != tick_at) {
		if (t == tick_at + 1 && !budget && ins_tick > 1000) {
			if (measured++)                 /* (the first tick began somewhere in the middle) */
				per_tick = ins_tick;
			if (measured > 1 && per_tick / 5 > U->fastest)
				U->fastest = per_tick / 5;
		}
		tick_at = t;
		ins_tick = waited = 0;
		leave(VM_TICK);
	}
	if (budget && ins_tick >= budget) {
		while (hz200() == tick_at)
			wait_ms();
		tick_at = hz200();
		ins_tick = waited = 0;
		leave(VM_TICK);
	}
}

#ifdef CPU86_JIT
#define CPU86_JIT_HERE
#include "x86jit.c"
#endif

#ifndef CPU86_TEST
void cpu86_bounds(unsigned int lo, unsigned int hi) { ram_lo = lo; ram_hi = hi; }

static long bounds(void)                /* in supervisor mode: the system's variables */
{
	ram_hi = *(volatile u32 *)0x42E;        /* phystop */
	ram_lo = *(volatile u32 *)0x432;        /* _membot */
	return 0;
}
#endif

long cpu86_run(struct vm86 *u)
{
	soft_vga = 1;                           /* A0000 can go to vga.c here */
	vga_clock = now_us;
	U = u;
#ifndef CPU86_TEST
	if (!ram_hi)
		(void)Supexec(bounds);
#endif
	if (ram_lo < 0x110000u)
		ram_lo = 0x110000u;
	if (!load(u))
		return VM_TRAP;
	/* its share of a tick; the first ticks go as fast as they can, to know how fast that is */
	budget = measured > 2 ? u->speed * 5 : 0;
	if (budget)
		per_tick = budget;
	if (!tick_at)
		tick_at = hz200();
	int j = setjmp(out);
	if (j >= LEAVE) {
		store(u);
		return j - LEAVE;
	}
#ifdef CPU86_JIT
	jit_flush();                            /* (the runner may have written the program's code) */
	if (jit_on)
		for (;;) {
			if (pm || flat || pe) {
				if (++check >= CHECK) {
					check = 0;
					timing();
				}
				ins_tick++;
				exec1();
			} else
				jit_block();
		}
#endif
	for (;;) {
		if (++check >= CHECK) {
			check = 0;
			timing();
		}
		ins_tick++;
		exec1();
	}
}

/* Flat real mode, on the PC too: virtual 8086 mode has segments of 64 KB only, so an access beyond them traps, and so do
 * the instructions that make them longer. Here the program goes on from such a trap until it has done without for a while;
 * then the processor can have it back. Returns what cpu86_run does; VM_INSN also if this isn't it. */
#define QUIET 48                        /* a way in and out costs about as much as so many instructions here */
long cpu86_flat(struct vm86 *u)
{
	static int quiet, n;
#ifndef CPU86_TEST
	if (!ram_hi)
		(void)Supexec(bounds);
#endif
	if (ram_lo < 0x110000u)
		ram_lo = 0x110000u;
	U = u;
	flat = 1;
	pe = 0;
	pg_mem = 0;                             /* (pages: the card may have come or gone) */
	if (!load(u))
		return VM_TRAP;
	quiet = n = 0;
	int j = setjmp(out);
	if (j >= LEAVE) {
		store(u);
		return j - LEAVE;
	}
	for (;; n++) {
		far_at = 0;
		exec1();
		quiet = far_at > 0xFFFF || pe ? 0 : quiet + 1;
		if (quiet < QUIET && ((n & 1023) || pe || hz200() == tick_at))
			continue;
		tick_at = hz200();
		int s = 0;                      /* a segment can still be the GDT's */
		while (s < 6 && sbase[s] == sel[s] << 4)
			s++;
		if (s == 6 || n > 1000000) {
			store(u);
			return quiet < QUIET ? VM_TICK : VM_IRQ;
		}
	}
}
