/*
 * A DPMI 0.9 host: protected mode for DOS extenders (DOS/4GW, PMODE/W and
 * others). The client runs in ring 3 with its own segments (tos/vm86.h,
 * X_VMLDT) on the same addresses as we do, so its memory is ordinary memory
 * of ours. INT, HLT, CLI and ports trap; we do them here.
 *
 * Going back to real mode for a DOS or BIOS call, and handlers called from
 * there, are nested runs of step(): each ends at a hlt of its own in the ROM.
 */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include "rundos.h"
#include "cpu86.h"

#define PMSTUB  0xD000u                 /* ROM offsets: PMSTUB + 2n is the default handler of INT n */
#define PMBACK  0xD200u                 /* a nested run in protected mode returns here */
#define EXCSTUB 0xD210u                 /* default exception handlers, + 2n */
#define TOREAL  0xD260u                 /* raw mode switch, called in protected mode */
#define TOPM    0xD264u                 /* and in real mode */
#define PMRETF  0xD268u                 /* save state: nothing to save */
#define EXCBACK 0xD26Cu                 /* an exception handler returns here */
#define CALLBK  0xD280u                 /* real-mode callbacks, + 2n */
#define NCB     16

struct seg { u32 base, limit; u16 rights; u8 used; };   /* rights as LAR gives them, >> 8: G D .. P DPL S type */
static struct seg ldt[VM_NLDT];
#define HOSTSTACK 0x4000u               /* linear: 0x4000 to 0x5FF0 */
#define HOSTTOP   0x1FF0u

static u32 hostsp;                      /* the host's stack for handlers, in "DOS" */
static int client, wide;                /* there is one; it is a 32-bit one */
static struct { u16 sel; u32 off; } ivec[256], evec[32];
static struct { u16 sel; u32 off; u16 rsel; u32 roff; int used; } cb[NCB];
static struct { u8 *at; u32 len, gone; } blocks[256];
static u16 romsel, hostsel, dossel[256];
static int back, nest;

static void load(u32 i)                 /* tell the kernel */
{
	const struct seg *s = &ldt[i];
	u32 lim = s->limit, r = s->rights;
	if (!s->used) {
#ifdef CPU86_SOFT
		cpu86_ldt(i, 0, 0);
#else
		(void)__x86_trap14((long)X_VMLDT, (long)i, 0L, 0L);
#endif
		return;
	}
	if (lim > 0xFFFFF) { lim >>= 12; r |= 0x8000; }
	else r &= ~0x8000u;
	u32 lo = (lim & 0xFFFF) | s->base << 16, hi = (s->base >> 16 & 0xFF) | (r & 0xFF) << 8 | (lim & 0xF0000) | (r & 0xD000) << 8 |
	         (s->base & 0xFF000000u);
#ifdef CPU86_SOFT
	cpu86_ldt(i, lo, hi);                   /* the processor in C keeps the table */
#else
	(void)__x86_trap14((long)X_VMLDT, (long)i, (long)lo, (long)hi);
#endif
}

static u32 new_sel(u32 n)               /* n in a row; the first one, or 0 */
{
	for (u32 i = 16; i + n <= VM_NLDT; i++) {
		u32 k = 0;
		while (k < n && !ldt[i + k].used)
			k++;
		if (k == n) {
			for (k = 0; k < n; k++) {
				ldt[i + k] = (struct seg){ 0, 0, 0xF2, 1 };
				load(i + k);
			}
			return i << 3 | 7;
		}
		i += k;
	}
	return 0;
}

static u32 make_sel(u32 base, u32 limit, u32 rights)
{
	u32 s = new_sel(1);
	if (s) {
		ldt[s >> 3] = (struct seg){ base, limit, (u16)rights, 1 };
		load(s >> 3);
	}
	return s;
}

static const u32 *table;                /* the program changes the bases in its table itself (Ultima VIII): there it is */
static struct seg *seg(u32 sel)
{
	struct seg *s = (sel & 4) && sel >> 3 < VM_NLDT ? &ldt[sel >> 3] : NULL;
	if (s && table) {
		const u32 *d = table + (sel >> 3) * 2;
		if ((d[1] & 0x9000) == 0x9000) {
			s->base = d[0] >> 16 | (d[1] & 0xFF) << 16 | (d[1] & 0xFF000000u);
			s->limit = (d[0] & 0xFFFF) | (d[1] & 0xF0000);
			if (d[1] & 0x800000)
				s->limit = s->limit << 12 | 0xFFF;
			s->rights = (u16)((d[1] >> 8 & 0xFF) | (d[1] >> 8 & 0xD000));
			s->used = 1;
		}
	}
	return s && s->used ? s : NULL;
}

/* Such a program copies the interrupt table, too (SIDT), changes gates in its copies and loads one or the other (LIDT).
 * What it sees at the processor's table is this one, with its handlers as we know them. */
u8 *linear(u32 a);
static u16 idt[256][4];
#ifdef TRACE
static u16 idt_was[256][4];
#endif
static u32 see_idt(u32 at)              /* the address a segment is to have: this table's, if it is the processor's */
{
#ifndef CPU86_SOFT
	struct __attribute__((packed)) { u16 limit; u32 base; } g;
	__asm__ volatile("sidt %0" : "=m"(g));
	if (at != g.base || !table)
		return at;
	for (u32 n = 0; n < 256; n++) {
		int fault = n < 8 || (n > 9 && n < 15) || n == 16 || n == 17;
		idt[n][0] = (u16)(fault ? evec[n].off : ivec[n].off);
		idt[n][1] = fault ? evec[n].sel : ivec[n].sel;
		idt[n][2] = 0xE600;
		idt[n][3] = 0;
	}
#ifdef TRACE
	memcpy(idt_was, idt, sizeof idt);
#endif
	return (u32)idt;
#else
	return at;
#endif
}

static void load_idt(u32 at)            /* LIDT */
{
	at = see_idt(at);                       /* the first one again? */
	const u16 *g = (const u16 *)(const void *)(at == (u32)idt ? (const u8 *)idt : linear(at));
	for (u32 n = 0; n < 256; n++, g += 4) {
#ifdef TRACE
		if (memcmp(g, idt_was[n], 4)) fprintf(stderr, "GATE %x: %04x:%04x %04x (was %04x:%04x)\r\n", n, g[1], g[0], g[2], idt_was[n][1], idt_was[n][0]);
#endif
	}
}

static int own_table(void)              /* it reads the processor's GDT, to find it? */
{
#ifndef CPU86_SOFT
	struct __attribute__((packed)) { u16 limit; u32 base; } g;
	__asm__ volatile("sgdt %0" : "=m"(g));
	if (table || cpu.addr < g.base || cpu.addr > g.base + g.limit)
		return 0;
	long at = __x86_trap14((long)X_VMLDT, -1L, 0L, 0L);
	if (at <= 0)
		return 0;
	table = (const u32 *)at;
	/* It expects to have ring 0, and tells a 386 from a 286 by setting IOPL, which only ring 0 can: PUSHF; POP AX; OR AX,3000h;
	 * PUSH AX; POPF; PUSHF; POP AX; TEST AX,3000h; JZ (a 286). Not to jump is right. */
	static const u8 test[13] = { 0x9C, 0x58, 0x0D, 0, 0x30, 0x50, 0x9D, 0x9C, 0x58, 0xA9, 0, 0x30, 0x74 };
	for (u32 i = 0; i < VM_NLDT; i++) {
		if (!ldt[i].used || !(ldt[i].rights & 8) || ldt[i].limit > 0xFFFF || ldt[i].base < 0x100000)
			continue;
		u8 *c = linear(ldt[i].base);
		for (u32 k = 0; k + 14 <= ldt[i].limit; k++)
			if (c[k] == 0x9C && !memcmp(c + k, test, sizeof test))
				c[k + 12] = c[k + 13] = 0x90;
	}
	return 1;
#else
	return 0;                               /* (cpu86.c: SGDT finds nothing there yet) */
#endif
}

static u32 base(u32 sel)
{
	struct seg *s = seg(sel & 0xFFFF);
	return s ? s->base : (sel & 0xFFFC) == 0x40 ? 0x400 : 0;
}
static int big(u32 sel) { struct seg *s = seg(sel & 0xFFFF); return s && s->rights & 0x4000; }

u8 *linear(u32 a)                       /* where a program's address is for us */
{
	if (a < 0x110000 && !(hw && a >= 0xA0000 && a < 0xC0000))
		return mem + (a & 0xFFFFF);
	return (u8 *)a;
}
#define PR16(p) rd16(p)
#define PR32(p) rd32(p)
#define PW16(p, v) wr16((p), (v))
#define PW32(p, v) wr32((p), (v))

static u32 sp(void) { return big(cpu.ss) ? cpu.esp : SP; }
static void setsp(u32 v) { if (big(cpu.ss)) cpu.esp = v; else SET16(cpu.esp, v); }
static u8 *stack(u32 o) { u32 s = sp() + o; return linear(base(cpu.ss) + (big(cpu.ss) ? s : s & 0xFFFF)); }

static void ppush(u32 x, int w)
{
	setsp(sp() - (w ? 4 : 2));
	if (w) PW32(stack(0), x);
	else PW16(stack(0), (u16)x);
}

int dpmi_active(void) { return client; }
int dpmi_depth(void) { return client ? (int)(HOSTTOP - hostsp) / 0x400 : 0; }  /* handlers inside each other */
static int hostsp_used(void) { return hostsp != HOSTTOP; }      /* in an interrupt handler: off is right */

/* ---- nested runs ------------------------------------------------------------------------ */

struct rmcs {                           /* the client's structure for real-mode registers */
	u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
	u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));

/* It is the client's, in its memory: little-endian. A copy in the host's order and back (nothing on a little-endian
 * host). */
static void rmcs_swap(struct rmcs *r)
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define S32(f) r->f = __builtin_bswap32(r->f)
#define S16(f) r->f = __builtin_bswap16(r->f)
	S32(edi); S32(esi); S32(ebp); S32(res); S32(ebx); S32(edx); S32(ecx); S32(eax);
	S16(flags); S16(es); S16(ds); S16(fs); S16(gs); S16(ip); S16(cs); S16(sp); S16(ss);
#undef S32
#undef S16
#else
	(void)r;
#endif
}

static void run_nested(void)            /* until a hlt that ends one sets back */
{
	int me = ++nest;
	back = 0;
	while (!(back && nest == me))
		step();
	back = 0;
	nest = me - 1;
}

static u32 rm_depth;

/* Real mode from protected: kind 0 INT n, 1 far call, 2 far call with flags. */
static void real(struct rmcs *r, int kind, u32 n, const u8 *args, u32 nargs)
{
	struct vm86 keep = cpu;
	cpu.pm = 0;
	cpu.eax = r->eax; cpu.ebx = r->ebx; cpu.ecx = r->ecx; cpu.edx = r->edx;
	cpu.esi = r->esi; cpu.edi = r->edi; cpu.ebp = r->ebp;
	cpu.ds = r->ds; cpu.es = r->es; cpu.fs = r->fs; cpu.gs = r->gs;
	if (r->ss | r->sp) {
		cpu.ss = r->ss;
		cpu.esp = r->sp;
	} else {                                        /* one of ours: 0100h, 2 KB a level */
		cpu.ss = 0x0100;
		cpu.esp = 0x2FF0 - (rm_depth & 7) * 0x600;
	}
	rm_depth++;
	cpu.eflags = (r->flags & 0xDD5u) | (kind == 1 ? (keep.eflags | r->flags) & FL_I : 0);
	for (u32 i = nargs; i--; )
		rpush(rd16(args + 2 * i));
	if (kind != 1)
		rpush(r->flags & 0xDD5u);
	rpush(ROM);
	rpush(STUBS + 4 * 0xF4);
	if (kind == 0) {
		cpu.eip = R16(4 * n);
		cpu.cs = R16(4 * n + 2);
	} else {
		cpu.eip = r->ip;
		cpu.cs = r->cs;
	}
	run_nested();
	rm_depth--;
	r->eax = cpu.eax; r->ebx = cpu.ebx; r->ecx = cpu.ecx; r->edx = cpu.edx;
	r->esi = cpu.esi; r->edi = cpu.edi; r->ebp = cpu.ebp;
	r->ds = (u16)cpu.ds; r->es = (u16)cpu.es; r->fs = (u16)cpu.fs; r->gs = (u16)cpu.gs;
	r->flags = (u16)cpu.eflags;
	keep.vga = cpu.vga;
	cpu = keep;
}

/* Protected mode, a handler that ends with iret. The caller has set cpu's
 * other registers; keep is what comes back. */
static void handler(u32 sel, u32 off)
{
	u32 was = hostsp;
	cpu.pm = 1;
	cpu.ss = hostsel;
	cpu.esp = hostsp;
	ppush((cpu.eflags & 0xFFFF) | 2, wide);
	ppush(romsel, wide);
	ppush(PMBACK, wide);
	hostsp -= 0x400;
	if (hostsp < 0x400) {
		trouble("too many interrupts inside each other");
		quit(255);
	}
	cpu.eflags &= ~FL_I;
	cpu.cs = sel;
	cpu.eip = off;
	run_nested();
	hostsp = was;
}

/* A hardware interrupt while there is a client: its handler, in whatever
 * mode the program is; or else real mode's. */
int dpmi_irq(int n)
{
	if (!client)
		return 0;
	if (ivec[8 + n].sel != romsel) {
		struct vm86 keep = cpu;
		cpu.ds = cpu.es = cpu.fs = cpu.gs = 0;
#ifdef TRACE
		fprintf(stderr, "(irq%d at %d %04x:%08x sp %04x:%08x hsp%x\r\n", n, keep.pm, keep.cs, keep.eip, keep.ss, keep.esp, hostsp);
#endif
		handler(ivec[8 + n].sel, ivec[8 + n].off);
#ifdef TRACE
		fprintf(stderr, ")irq%d hsp%x\r\n", n, hostsp);
#endif
		keep.vga = cpu.vga;
		cpu = keep;
		return 1;
	}
	if (!cpu.pm)
		return 0;
	struct rmcs r;
	memset(&r, 0, sizeof r);
	real(&r, 0, 8 + (u32)n, NULL, 0);
	return 1;
}

/* a far call in real mode with these registers, from protected mode (the mouse's handler) */
void dpmi_far(u32 cs, u32 ip, u32 ax, u32 bx, u32 cx, u32 dx, u32 si, u32 di)
{
	struct rmcs r;
	memset(&r, 0, sizeof r);
	r.eax = ax; r.ebx = bx; r.ecx = cx; r.edx = dx; r.esi = si; r.edi = di;
	r.cs = (u16)cs;
	r.ip = (u16)ip;
	real(&r, 1, 0, NULL, 0);
}

void dpmi_call(u32 cs, u32 ip, u32 ax, u32 es, u32 si)
{
	struct rmcs r;
	u32 was = cpu.eflags;
	memset(&r, 0, sizeof r);
	r.eax = ax; r.esi = si; r.es = (u16)es;
	r.cs = (u16)cs;
	r.ip = (u16)ip;
	cpu.eflags &= ~FL_I;
	real(&r, 1, 0, NULL, 0);
	cpu.eflags = was;
}

/* ---- entering ------------------------------------------------------------------------------ */

/* The far call INT 2Fh, 1687h gives out: the caller goes on in protected mode. */
void dpmi_enter(void)
{
	u32 ret = R16(LIN(cpu.ss, SP)), cs = R16(LIN(cpu.ss, SP + 2)), p;
	if (client) {
		cpu.eip = ret;
		cpu.cs = cs;
		SET16(cpu.esp, SP + 4);
		cpu.eflags |= FL_C;
		return;
	}
	client = 1;
	wide = AX & 1;
#ifdef TRACE
	fprintf(stderr, "<DPMI %d bit>\r\n", wide ? 32 : 16);
#endif
	memset(ldt, 0, sizeof ldt);
	romsel = (u16)make_sel(ROM * 16, 0xFFFF, 0xFA);
	hostsel = (u16)make_sel(HOSTSTACK, 0x1FFF, wide ? 0x40F2 : 0xF2);
	hostsp = HOSTTOP;
	for (u32 n = 0; n < 256; n++) {
		M8(ROM * 16 + PMSTUB + 2 * n) = 0xF4;
		ivec[n].sel = romsel;
		ivec[n].off = PMSTUB + 2 * n;
	}
	for (u32 n = 0; n < 32; n++) {
		M8(ROM * 16 + EXCSTUB + 2 * n) = 0xF4;
		evec[n].sel = romsel;
		evec[n].off = EXCSTUB + 2 * n;
	}
	for (u32 n = 0; n < NCB; n++) {
		M8(ROM * 16 + CALLBK + 2 * n) = 0xF4;
		cb[n].used = 0;
	}
	M8(ROM * 16 + PMBACK) = M8(ROM * 16 + TOREAL) = M8(ROM * 16 + TOPM) = M8(ROM * 16 + EXCBACK) = 0xF4;
	M8(ROM * 16 + PMRETF) = 0xCB;                   /* retf; 66h before it for 32 bits */
	if (wide) {
		M8(ROM * 16 + PMRETF) = 0x66;
		M8(ROM * 16 + PMRETF + 1) = 0xCB;
	}
	M8(ROM * 16 + PMRETF + 2) = 0xCB;
	memset(dossel, 0, sizeof dossel);
	memset(blocks, 0, sizeof blocks);
	back = nest = 0;
	rm_depth = 0;

	p = dos_psp();
	u32 ds = cpu.ds, ss = cpu.ss, s = SP + 4;
	cpu.cs = make_sel(cs * 16, 0xFFFF, 0xFA);
	cpu.ds = make_sel(ds * 16, 0xFFFF, 0xF2);
	cpu.ss = ds == ss ? cpu.ds : make_sel(ss * 16, 0xFFFF, wide ? 0x40F2 : 0xF2);
	if (ds == ss && wide) {
		ldt[cpu.ds >> 3].rights = 0x40F2;
		load(cpu.ds >> 3);
	}
	cpu.es = make_sel(p * 16, 0xFF, 0xF2);
	W16(p * 16 + 0x2C, (u16)(R16(p * 16 + 0x2C) ? make_sel(R16(p * 16 + 0x2C) * 16, 0xFFFF, 0xF2) : 0));
	cpu.fs = cpu.gs = 0;
	cpu.esp = s & 0xFFFF;
	cpu.eip = ret;
	cpu.eflags &= ~FL_C;
	cpu.pm = 1;
}

static u8 *room16;
void dpmi_end(void)                     /* the client's program is over */
{
	if (!client)
		return;
	client = 0;
	table = NULL;
	cpu.pm = 0;
	if (room16)
		mem_give(room16);
	for (int i = 0; i < 256; i++)
		if (blocks[i].at) {
			if (!room16)
				mem_give(blocks[i].at);
			blocks[i].at = NULL;
			blocks[i].gone = 0;
		}
	room16 = NULL;
	for (u32 i = 0; i < VM_NLDT; i++)
		if (ldt[i].used) {
			ldt[i].used = 0;
			load(i);
		}
}

/* ---- INT 31h ----------------------------------------------------------------------------------- */

int dpmi_small(void) { return client && !wide; }        /* a 16-bit extender's program: it has all the memory it is to have */

static int d_err(u32 e)
{
#ifdef TRACE
	fprintf(stderr, "DPMI ERR %x: ax%04x bx%04x cx%04x\r\n", e, AX, BX, CX);
#endif
	SETAX(e);
	cpu.eflags |= FL_C;
	return 1;
}

static void setreg(u32 *r, u32 v) { if (wide) *r = v; else SET16(*r, v); }
static u32 reg(u32 r) { return wide ? r : r & 0xFFFF; }

static void blocks_gone(void)           /* the memory is needed now */
{
	for (int i = 0; i < 256; i++)
		if (blocks[i].at && blocks[i].gone) {
			mem_give(blocks[i].at);
			blocks[i].at = NULL;
			blocks[i].gone = 0;
		}
}

/* Many programs still read what they gave back, on their way out (Anvil of Dawn): in DOS it is there as before. So it
 * stays, and is the first to be given out again. */
static void block_free(u32 i) { if (wide) blocks[i].gone = 1; else blocks[i].at = NULL; }
#define BLOCK(i) ((i) && (i) <= 256 && blocks[(i) - 1].at && !blocks[(i) - 1].gone)

/* 16-bit extenders are of the days when a PC had 16 MB at the most, and so were their programs' ideas: Ultima VIII takes all
 * there is, 8 MB at a time, to see how much that is, and gets lost where that never ends, or where the pieces don't lie side by
 * side. So there is one piece of 15 MB for them, and theirs are from it, the first place that is large enough. */
#define MOST16 (15u << 20)
static u32 room16_len;
static u32 gap16(u32 want, u8 **at)     /* the largest free place in it, or the first of that size */
{
	u32 most = 0;
	if (!room16) {
		long n = (mem_most() - 1024 * 1024L) & ~0xFFFFL;
		room16_len = n <= 0 ? 0 : n > (long)MOST16 ? MOST16 : (u32)n;
		room16 = room16_len ? (u8 *)mem_take((long)room16_len) : NULL;
		if ((long)room16 <= 0) {
			room16 = NULL;
			return 0;
		}
	}
	for (u8 *p = room16, *end = room16 + room16_len; p < end;) {
		u8 *next = end, *past = end;
		for (int i = 0; i < 256; i++)
			if (blocks[i].at && blocks[i].at >= p && blocks[i].at < next) {
				next = blocks[i].at;
				past = next + blocks[i].len;
			}
		u32 n = (u32)(next - p);
		if (want && n >= want) {
			*at = p;
			return n;
		}
		if (n > most)
			most = n;
		p = past;
	}
	return want ? 0 : most;
}

static u32 block_new(u32 len)           /* the index + 1, or 0 */
{
	int i, best = -1;
	len = (len + 4095) & ~4095u;
	if (!wide) {
		u8 *at = NULL;
		for (i = 0; i < 256 && blocks[i].at; i++)
			;
		if (i == 256 || !len || !gap16(len, &at))
			return 0;
		blocks[i].at = at;
		blocks[i].len = len;
		return (u32)i + 1;
	}
	for (i = 0; len && i < 256; i++)        /* one that was given back, if it isn't far too large */
		if (blocks[i].at && blocks[i].gone && blocks[i].len >= len && blocks[i].len / 2 <= len && (best < 0 || blocks[i].len < blocks[best].len))
			best = i;
	if (best >= 0) {
		blocks[best].gone = 0;
		return (u32)best + 1;
	}
	if ((long)len > mem_most() - 1024 * 1024L)
		blocks_gone();
	long free = mem_most();
	for (i = 0; i < 256 && blocks[i].at; i++)
		;
	if (i == 256) {
		blocks_gone();
		for (i = 0; i < 256 && blocks[i].at; i++)
			;
	}
	if (i == 256 || !len || (long)len > free - 1024 * 1024L)
		return 0;
	blocks[i].at = (u8 *)mem_take((long)len);
	if ((long)blocks[i].at <= 0) {
		blocks[i].at = NULL;
		return 0;
	}
	blocks[i].len = len;
	return (u32)i + 1;
}

static int int31(void)
{
#ifdef TRACE
	{ static int c; if (c++ < 9000 && AH != 0 && AX != 0x0204) fprintf(stderr, "<31 ax%04x bx%04x cx%04x dx%08x si%04x di%08x es%04x at %04x:%08x>\r\n", AX, BX, CX, cpu.edx, SI, cpu.edi, cpu.es, cpu.cs, cpu.eip); }
#endif
	u32 fn = AX, s = BX, i;
	struct seg *g = seg(BX);
	cpu.eflags &= ~FL_C;
	switch (fn) {
	case 0x0000: i = CX ? new_sel(CX) : 0; if (!i) return d_err(0x8011); SETAX(i); break;
	case 0x0001: if (!g) return d_err(0x8022);
		g->used = 0; load(s >> 3);
		if ((cpu.ds ^ s) < 4) cpu.ds = 0;
		if ((cpu.es ^ s) < 4) cpu.es = 0;
		if ((cpu.fs ^ s) < 4) cpu.fs = 0;
		if ((cpu.gs ^ s) < 4) cpu.gs = 0;
		break;
	case 0x0002: {
		for (i = 0; i < 256; i++)
			if (dossel[i] && base(dossel[i]) == s * 16) {
				SETAX(dossel[i]);
				return 1;
			}
		u32 n = make_sel(s * 16, 0xFFFF, 0xF2);
		if (!n) return d_err(0x8011);
		for (i = 0; i < 256 && dossel[i]; i++)
			;
		if (i < 256) dossel[i] = (u16)n;
		SETAX(n);
		break;
	}
	case 0x0003: SETAX(8); break;
	case 0x0006: if (!g) return d_err(0x8022); SET16(cpu.ecx, g->base >> 16); SET16(cpu.edx, g->base); break;
	case 0x0007: if (!g) return d_err(0x8022); g->base = see_idt(CX << 16 | DX); load(s >> 3); break;
	case 0x0008: if (!g) return d_err(0x8022);
		g->limit = CX << 16 | DX;
		if (g->limit > 0xFFFFF) g->limit |= 0xFFF;
		load(s >> 3);
		break;
	case 0x0009: if (!g) return d_err(0x8022); g->rights = (u16)((CX & 0xD0FF) | 0x70); load(s >> 3); break;
	case 0x000A: if (!g) return d_err(0x8022);
		i = make_sel(g->base, g->limit, (g->rights & 0xFFF1u) | 2);
		if (!i) return d_err(0x8011);
		SETAX(i);
		break;
	case 0x000B: case 0x000C: {
		u8 *p = linear(base(cpu.es) + reg(cpu.edi));
		if (!g && !(fn == 0x000C && (s & 4) && s >> 3 < VM_NLDT)) return d_err(0x8022);
		if (fn == 0x000B) {
			u32 lim = g->limit > 0xFFFFF ? g->limit >> 12 : g->limit, r = g->rights | (g->limit > 0xFFFFF ? 0x8000u : 0);
			PW16(p, (u16)lim);
			PW16(p + 2, (u16)g->base);
			p[4] = (u8)(g->base >> 16);
			p[5] = (u8)r;
			p[6] = (u8)((lim >> 16 & 15) | (r >> 8 & 0xD0));
			p[7] = (u8)(g->base >> 24);
		} else {
			g = &ldt[s >> 3];
			u32 lim = PR16(p) | (u32)(p[6] & 15) << 16;
			g->base = see_idt(PR16(p + 2) | (u32)p[4] << 16 | (u32)p[7] << 24);
			g->limit = p[6] & 0x80 ? lim << 12 | 0xFFF : lim;
			g->rights = (u16)(p[5] | 0x70 | (p[6] & 0xD0) << 8);
			g->used = 1;
			load(s >> 3);
		}
		break;
	}
	case 0x000D: if (!(s & 4) || s >> 3 >= 16 || ldt[s >> 3].used) return d_err(0x8011);
		ldt[s >> 3] = (struct seg){ 0, 0, 0xF2, 1 };
		load(s >> 3);
		break;
	case 0x0100: {
		u32 most, n = dos_alloc(s, &most);
		if (!n) { SET16(cpu.ebx, most); return d_err(8); }
		i = make_sel(n * 16, s * 16 - 1, 0xF2);
		SETAX(n);
		SET16(cpu.edx, i);
		break;
	}
	case 0x0101: g = seg(DX); if (!g) return d_err(0x8022);
		dos_free(g->base >> 4); g->used = 0; load(DX >> 3); break;
	case 0x0102: { g = seg(DX); if (!g) return d_err(0x8022);
		u32 most; if (!dos_resize(g->base >> 4, s, &most)) { SET16(cpu.ebx, most); return d_err(8); }
		g->limit = s * 16 - 1; load(DX >> 3); break; }
	case 0x0200: SET16(cpu.edx, R16(4 * BL)); SET16(cpu.ecx, R16(4 * BL + 2)); break;
	case 0x0201: W16(4 * BL, (u16)DX); W16(4 * BL + 2, (u16)CX); break;
	case 0x0202: SET16(cpu.ecx, evec[BL & 31].sel); setreg(&cpu.edx, evec[BL & 31].off); break;
	case 0x0203: evec[BL & 31].sel = (u16)CX; evec[BL & 31].off = reg(cpu.edx); break;
	case 0x0204: SET16(cpu.ecx, ivec[BL].sel); setreg(&cpu.edx, ivec[BL].off); break;
	case 0x0205: ivec[BL].sel = (u16)CX; ivec[BL].off = reg(cpu.edx); break;
	case 0x0300: case 0x0301: case 0x0302: {
		struct rmcs *r = (struct rmcs *)linear(base(cpu.es) + reg(cpu.edi)), t = *r;
		rmcs_swap(&t);
		real(&t, (int)(fn & 3), BL, stack(0), CX);
		rmcs_swap(&t);
		t.cs = r->cs; t.ip = r->ip; t.ss = r->ss; t.sp = r->sp;     /* (as they were, in its order) */
		*r = t;
		cpu.eflags &= ~FL_C;
		break;
	}
	case 0x0303:
		for (i = 0; i < NCB && cb[i].used; i++)
			;
		if (i == NCB) return d_err(0x8015);
		cb[i].used = 1;
		cb[i].sel = (u16)cpu.ds; cb[i].off = reg(cpu.esi);
		cb[i].rsel = (u16)cpu.es; cb[i].roff = reg(cpu.edi);
		SET16(cpu.ecx, ROM);
		SET16(cpu.edx, CALLBK + 2 * i);
		break;
	case 0x0304: i = (DX - CALLBK) / 2; if (i >= NCB) return d_err(0x8024); cb[i].used = 0; break;
	case 0x0305: SETAX(0); SET16(cpu.ebx, ROM); SET16(cpu.ecx, PMRETF + 2);
		SET16(cpu.esi, romsel); setreg(&cpu.edi, PMRETF); break;
	case 0x0306: SET16(cpu.ebx, ROM); SET16(cpu.ecx, TOPM); SET16(cpu.esi, romsel); setreg(&cpu.edi, TOREAL); break;
	case 0x0400: SETAX(0x005A); SET16(cpu.ebx, 5); SETL(cpu.ecx, 4); SET16(cpu.edx, 0x0870); break;
	case 0x0500: {
		u8 *p = linear(base(cpu.es) + reg(cpu.edi));
		long n = mem_most() - 1024 * 1024L;
		u32 f = n > 0 ? (u32)n & ~4095u : 0;
		if (f > 64u << 20) f = 64u << 20;
		if (!wide) f = gap16(0, NULL);
		memset(p, 0xFF, 48);
		PW32(p, f);
		for (i = 1; i < 10; i++)
			if (i != 8) PW32(p + 4 * i, f >> 12);
		PW32(p + 32, 0);
		break;
	}
	case 0x0501: i = block_new(BX << 16 | CX); if (!i) return d_err(0x8013);
	give:
		SET16(cpu.ebx, (u32)blocks[i - 1].at >> 16); SET16(cpu.ecx, (u32)blocks[i - 1].at);
		SET16(cpu.esi, 0x4D45); SET16(cpu.edi, i);
		break;
	case 0x0502: i = DI; if (SI != 0x4D45 || !BLOCK(i)) return d_err(0x8023);
		block_free(i - 1); break;
	case 0x0503: {
		u32 o = DI, len = BX << 16 | CX;
		if (SI != 0x4D45 || !BLOCK(o)) return d_err(0x8023);
		if (((len + 4095) & ~4095u) <= blocks[o - 1].len) { i = o; goto give; }
		i = block_new(len);
		if (!i) return d_err(0x8013);
		memcpy(blocks[i - 1].at, blocks[o - 1].at, blocks[o - 1].len);
		block_free(o - 1);
		goto give;
	}
	case 0x0600: case 0x0601: case 0x0602: case 0x0603: case 0x0702: case 0x0703: break;
	case 0x0604: SET16(cpu.ebx, 0); SET16(cpu.ecx, 4096); break;
	case 0x0800: break;                             /* addresses are what they are: bx:cx stays */
	case 0x0801: break;
	case 0x0900: case 0x0901: case 0x0902:
		i = cpu.eflags & FL_I ? 1 : 0;
		if (fn == 0x0900) cpu.eflags &= ~FL_I;
		if (fn == 0x0901) cpu.eflags |= FL_I;
		SETAL(i);
		break;
	case 0x0E00: SETAX(0x4D); break;
	case 0x0E01: break;
	default: return d_err(0x8001);
	}
	return 1;
}

/* ---- protected mode's interrupts ------------------------------------------------------------------ */

/* INT n that no handler of the client's has taken: DOS's or the BIOS's, in real mode. */
static void reflect(u32 n)
{
	struct rmcs r;
	if (n == 0x31) {
		(void)int31();
		return;
	}
	if (n == 0x2F && AX == 0x1686) {
		SETAX(0);
		return;
	}
	if (n == 0x2F && AX == 0x168A) {
		SETAL(0x01);
		return;
	}
	if (n == 0x21 && AH == 0x4C) {
		dos_exit(AL);                           /* does not return */
	}
	memset(&r, 0, sizeof r);
	r.eax = cpu.eax; r.ebx = cpu.ebx; r.ecx = cpu.ecx; r.edx = cpu.edx;
	r.esi = cpu.esi; r.edi = cpu.edi; r.ebp = cpu.ebp;
	r.flags = (u16)cpu.eflags;
	/* a selector that is a segment goes along: some count on it */
	r.ds = (u16)(base(cpu.ds) < 0x100000 && !(base(cpu.ds) & 15) ? base(cpu.ds) >> 4 : 0);
	r.es = (u16)(base(cpu.es) < 0x100000 && !(base(cpu.es) & 15) ? base(cpu.es) >> 4 : 0);
	real(&r, 0, n, NULL, 0);
	cpu.eax = r.eax; cpu.ebx = r.ebx; cpu.ecx = r.ecx; cpu.edx = r.edx;
	cpu.esi = r.esi; cpu.edi = r.edi; cpu.ebp = r.ebp;
	cpu.eflags = (cpu.eflags & ~0x8D5u) | (r.flags & 0x8D5u);
}

static void iret(void)                  /* of the client's kind; the arithmetic flags stay ours */
{
	int w = wide ? 4 : 2;
	cpu.eip = wide ? PR32(stack(0)) : PR16(stack(0));
	cpu.cs = PR16(stack((u32)w));
	u32 f = PR16(stack((u32)w * 2));
	setsp(sp() + (u32)w * 3);
	/* the IF on the stack says nothing: PUSHF saw the real one. It stays as it is */
	cpu.eflags = (cpu.eflags & (0x8D5u | FL_I)) | (f & 0x400u);
}

static void soft_int(u32 n)             /* the client executes INT n; eip is behind it */
{
#ifdef TRACE
	{ static int c; if (n != 0x31 && (n != 0x21 || AH < 0x3D || AH > 0x42) && c++ < 1500) fprintf(stderr, "<%02x ax%04x bx%04x cx%04x dx%08x at %04x:%08x>\r\n", n, AX, BX, CX, cpu.edx, cpu.cs, cpu.eip); }
#endif
	if (ivec[n].sel == romsel && ivec[n].off == PMSTUB + 2 * n) {
		reflect(n);
		return;
	}
	ppush((cpu.eflags & 0xFFFF) | 2, wide);
	ppush(cpu.cs, wide);
	ppush(cpu.eip, wide);
	cpu.cs = ivec[n].sel;
	cpu.eip = ivec[n].off;
}

static void tell(const char *what)      /* the client can't go on */
{
	const u8 *b = linear(base(cpu.cs) + cpu.eip);
	static struct vm86 c;
	c = cpu;
	trouble("%s at %04x:%08x (%02x %02x %02x %02x)", what, c.cs, c.eip, b[0], b[1], b[2], b[3]);
	fprintf(stderr, "eax %08x ebx %08x ecx %08x edx %08x esi %08x edi %08x\r\nebp %08x ss:esp %04x:%08x ds %04x es %04x fs %04x gs %04x err %x addr %08x\r\n",
	        c.eax, c.ebx, c.ecx, c.edx, c.esi, c.edi, c.ebp, c.ss, c.esp, c.ds, c.es, c.fs, c.gs, c.err, c.addr);
	quit(255);
}

/* The client's handler for an exception, called with a far return to us below
 * the frame it may change (DPMI 0.9, 3.1). */
void dpmi_exception(u32 n)
{
#ifdef TRACE
	{ static int c; const u8 *b = linear(base(cpu.cs) + cpu.eip); if (c++ < 60) fprintf(stderr, "EXC %u err %x at %04x:%08x (%02x %02x %02x %02x %02x %02x) addr %x ds %x es %x fs %x gs %x ss:sp %x:%x esi %x edi %x eax %x\r\n", n, cpu.err, cpu.cs, cpu.eip, b[0], b[1], b[2], b[3], b[4], b[5], cpu.addr, cpu.ds, cpu.es, cpu.fs, cpu.gs, cpu.ss, cpu.esp, cpu.esi, cpu.edi, cpu.eax); }
#endif
	if (n == 14 && own_table())
		return;
	if (n > 31 || evec[n].sel == romsel) {
		static char s[40];
		snprintf(s, sizeof s, "exception %u", n);
		tell(s);
	}
	struct vm86 keep = cpu;
	u32 was = hostsp;
	cpu.ss = hostsel;
	cpu.esp = hostsp;
	ppush(keep.ss, wide);
	ppush(keep.esp, wide);
	ppush((keep.eflags & 0xFFFF) | 2, wide);
	ppush(keep.cs, wide);
	ppush(keep.eip, wide);
	ppush(keep.err, wide);
	ppush(romsel, wide);
	ppush(EXCBACK, wide);
	hostsp -= 0x400;
	cpu.eflags &= ~FL_I;
	cpu.cs = evec[n].sel;
	cpu.eip = evec[n].off;
	run_nested();
	/* back by retf: the error code, then the frame */
	u32 w = wide ? 4 : 2;
	keep = cpu;
#define FR(i) (wide ? PR32(stack(w * (i))) : PR16(stack(w * (i))))
	u32 ip = FR(1), cs = FR(2), fl = FR(3), s = FR(4), ss = FR(5);
	keep.eip = ip;
	keep.cs = cs & 0xFFFF;
	keep.eflags = (keep.eflags & ~0xDD5u) | (fl & 0xDD5u) | FL_I;
	keep.esp = s;
	keep.ss = ss & 0xFFFF;
	cpu = keep;
	hostsp = was;
}

/* ---- the hlts ------------------------------------------------------------------------------------------ */

static int pm_hlt(void)                 /* one of ours in the ROM? */
{
	u32 o = cpu.eip;
	if (cpu.cs != romsel)
		return 0;
	if (o >= PMSTUB && o < PMSTUB + 512) {
		reflect((o - PMSTUB) / 2);
		iret();
		return 1;
	}
	if (o == PMBACK || o == EXCBACK) {
		back = 1;
		return 1;
	}
	if (o == TOREAL) {
#ifdef TRACE
		{ static int c; if (c++ < 3000) fprintf(stderr, "to real %04x:%04x ss %04x:%04x\r\n", SI, DI, DX, BX); }
#endif
		u32 ax = AX, cx = CX, dx = DX, bx = cpu.ebx, si = SI, di = DI;
		cpu.pm = 0;
		cpu.ds = ax; cpu.es = cx; cpu.ss = dx; cpu.esp = bx & 0xFFFF; cpu.cs = si; cpu.eip = di;
		cpu.fs = cpu.gs = 0;
		return 1;
	}
	if (o >= EXCSTUB && o < EXCSTUB + 64) {         /* somebody chained to the default */
		tell("exception");
		return 1;
	}
	return 0;
}

int dpmi_real_hlt(void)                 /* in real mode, in the ROM: ours? */
{
	u32 o = cpu.eip;
	if (!client)
		return 0;
	if (o == STUBS + 4 * 0xF4) {
		back = 1;
		return 1;
	}
	if (o == TOPM) {
#ifdef TRACE
		{ static int c; if (c++ < 3000) fprintf(stderr, "to pm %04x:%08x\r\n", SI, cpu.edi); }
#endif
		u32 ax = AX, cx = CX, dx = DX, bx = wide ? cpu.ebx : BX, si = SI, di = wide ? cpu.edi : DI;
		cpu.pm = 1;
		cpu.ds = ax; cpu.es = cx; cpu.ss = dx; cpu.esp = bx; cpu.cs = si; cpu.eip = di;
		cpu.fs = cpu.gs = 0;
		return 1;
	}
	if (o >= CALLBK && o < CALLBK + 2 * NCB) {
		u32 i = (o - CALLBK) / 2;
		struct rmcs *r = (struct rmcs *)linear(base(cb[i].rsel) + cb[i].roff), o = *r;
		struct vm86 keep = cpu;
		rmcs_swap(&o);
		o.eax = cpu.eax; o.ebx = cpu.ebx; o.ecx = cpu.ecx; o.edx = cpu.edx;
		o.esi = cpu.esi; o.edi = cpu.edi; o.ebp = cpu.ebp;
		o.flags = (u16)cpu.eflags;
		o.ds = (u16)cpu.ds; o.es = (u16)cpu.es; o.fs = (u16)cpu.fs; o.gs = (u16)cpu.gs;
		o.cs = (u16)cpu.cs; o.ip = (u16)cpu.eip; o.ss = (u16)cpu.ss; o.sp = (u16)SP;
		rmcs_swap(&o);
		*r = o;
		u32 ss = make_sel(cpu.ss * 16, 0xFFFF, 0xF2);
		cpu.ds = ss;
		cpu.esi = SP;
		cpu.es = cb[i].rsel;
		cpu.edi = cb[i].roff;
		cpu.fs = cpu.gs = 0;
		handler(cb[i].sel, cb[i].off);
		o = *(struct rmcs *)linear(base(cpu.es) + reg(cpu.edi));
		rmcs_swap(&o);
		ldt[ss >> 3].used = 0;
		load(ss >> 3);
		keep.eax = o.eax; keep.ebx = o.ebx; keep.ecx = o.ecx; keep.edx = o.edx;
		keep.esi = o.esi; keep.edi = o.edi; keep.ebp = o.ebp;
		keep.eflags = (keep.eflags & ~0xFD5u) | (o.flags & 0xFD5u);
		keep.ds = o.ds; keep.es = o.es; keep.fs = o.fs; keep.gs = o.gs;
		keep.cs = o.cs; keep.eip = o.ip; keep.ss = o.ss;
		SET16(keep.esp, o.sp);
		keep.vga = cpu.vga;
		cpu = keep;
		return 1;
	}
	return 0;
}

/* Before every run. Interrupts that stay off for 50 ms are forgotten ones: the
 * kernel (arch/pc/v86.c, v86_quick) looks for the POPF that turns them on again,
 * but not for ever. */
void dpmi_watch(void)
{
	static u32 since;
	if (!cpu.pm || (cpu.eflags & FL_I) || hostsp_used())
		since = 0;
	else if (!since)
		since = hz200();
	else if (hz200() - since > 10) {
		cpu.eflags |= FL_I;
		since = 0;
	}
}

/* ---- an instruction that trapped in protected mode -------------------------------------------------------- */

void dpmi_instruction(void)
{
	const u8 *code = linear(base(cpu.cs) + cpu.eip), *c = code;
	int w = big(cpu.cs), aw = w, rep = 0, sg = -1;
	u8 op;
	for (;;) {
		op = *c++;
		if (op == 0x66) w = !big(cpu.cs);
		else if (op == 0x67) aw = !big(cpu.cs);
		else if (op == 0xF3 || op == 0xF2) rep = 1;
		else if (op == 0x26) sg = (int)cpu.es;
		else if (op == 0x2E) sg = (int)cpu.cs;
		else if (op == 0x36) sg = (int)cpu.ss;
		else if (op == 0x3E) sg = (int)cpu.ds;
		else if (op == 0x64) sg = (int)cpu.fs;
		else if (op == 0x65) sg = (int)cpu.gs;
		else if (op != 0xF0) break;
	}
	int size = op & 1 ? w ? 4 : 2 : 1;
	u32 len = (u32)(c - code);
	switch (op) {
	case 0xF4:
		if (pm_hlt())
			return;
		if (!(cpu.eflags & FL_I)) {
			tell("stopped for good (hlt)");
			return;
		}
		nap();
		break;
	case 0xFA:
		cpu.eflags &= ~FL_I;
		break;
	case 0xFB: cpu.eflags |= FL_I; break;
	case 0xCD: {
		u32 n = *c;
		cpu.eip += len + 1;
		soft_int(n);
		return;
	}
	case 0xCC: cpu.eip += len; soft_int(3); return;
	case 0xE4: case 0xE5: case 0xEC: case 0xED: {
		u32 v = port_in(op < 0xE8 ? *c : DX, size);
		if (op < 0xE8) len++;
		if (size == 1) SETAL(v);
		else if (size == 2) SETAX(v);
		else cpu.eax = v;
		break;
	}
	case 0xE6: case 0xE7: case 0xEE: case 0xEF:
		port_out(op < 0xE8 ? *c : DX, size == 1 ? AL : size == 2 ? AX : cpu.eax, size);
		if (op < 0xE8) len++;
		break;
	case 0x6C: case 0x6D: case 0x6E: case 0x6F: {
		u32 n = rep ? aw ? cpu.ecx : CX : 1;
		int st = cpu.eflags & 0x400 ? -size : size;
		while (n--) {
			u32 v = 0;
			if (op < 0x6E) {
				v = port_in(DX, size);
				memcpy(linear(base(cpu.es) + (aw ? cpu.edi : DI)), &v, (size_t)size);
				if (aw) cpu.edi += (u32)st; else SET16(cpu.edi, DI + (u32)st);
			} else {
				memcpy(&v, linear(base(sg < 0 ? cpu.ds : (u32)sg) + (aw ? cpu.esi : SI)), (size_t)size);
				port_out(DX, v, size);
				if (aw) cpu.esi += (u32)st; else SET16(cpu.esi, SI + (u32)st);
			}
		}
		if (rep) { if (aw) cpu.ecx = 0; else SET16(cpu.ecx, 0); }
		break;
	}
	case 0x0F:
		if (*c == 0x06) { len++; break; }               /* clts */
		if (*c == 0x01 && table && !aw && (c[1] & 0x38) == 0x18 && c[1] < 0xC0) {        /* lidt */
			static const u8 bx[8] = { 1, 1, 0, 0, 0, 0, 0, 1 };
			u32 m = c[1] & 7, mod = c[1] >> 6, a = bx[m] ? BX : m == 2 || m == 3 || (m == 6 && mod) ? cpu.ebp & 0xFFFF : 0;
			a += m < 6 && !(m & 1) ? SI : m < 6 ? DI : 0;
			len += 2;
			if (mod == 1) { a += (u32)(int)(signed char)c[2]; len++; }
			if (mod == 2 || (!mod && m == 6)) { a += PR16(c + 2); len += 2; }
			a = base(sg >= 0 ? (u32)sg : m == 2 || m == 3 || (m == 6 && mod) ? cpu.ss : cpu.ds) + (a & 0xFFFF);
			load_idt(PR32(linear(a) + 2));
			break;
		}
		if (*c == 0x20) {                               /* mov r32, cr0..3: something harmless */
			u32 *r[8] = { &cpu.eax, &cpu.ecx, &cpu.edx, &cpu.ebx, &cpu.esp, &cpu.ebp, &cpu.esi, &cpu.edi };
			*r[c[1] & 7] = (c[1] >> 3 & 7) == 0 ? 0x11 : 0;
			len += 2;
			break;
		}
		if (*c == 0x22 || *c == 0x21 || *c == 0x23) { len += 2; break; }
		/* fall through */
	default:
		cpu.vec = 13;
		dpmi_exception(13);
		return;
	}
	cpu.eip += len;
	if (!big(cpu.cs))
		cpu.eip &= 0xFFFF;
}
