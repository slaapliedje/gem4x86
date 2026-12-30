/*
 * The 68k runner (B7): runs an unmodified Atari program, 68k code and all.
 * A native ring-3 program; the kernel carries it (kernel/m68kblob.S) and
 * Pexec starts it in place of any file with the Atari's PRG magic, 0x601A,
 * with the file's path in its basepage at 0x60 (gemdos/fsproc.c).
 *
 * It loads that program into memory of its own, relocates it and runs it on
 * Musashi, a 68030. The program's memory is big-endian and at its real
 * addresses, so pointers mean the same on both sides. A TRAP goes through
 * the program's vector table as on the Atari; the default vectors lead to
 * stubs that call the native system (bridge.c), so a program that hooks a
 * trap or chains to the old vector gets what it expects. The table and the
 * system variables (below 0x800) are the program's own copy.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <osbind.h>
#include <mintbind.h>
#include <mint/basepage.h>
#include <mint/ssystem.h>
#include "m68kcpu.h"
#include "run68k.h"

extern short _app;                      /* mintlib: 0 in an accessory */
long _stksize = 128 * 1024L;

struct sys sys __attribute__((aligned(16)));
static u8 low0[LOWMIN] __attribute__((aligned(4)));
u8 *low = low0;
u32 low_size = LOWMIN;
unsigned int io_base = 0xFFFF8000u;
u32 cur_bp;
volatile u32 sig_pending;
u32 sig_handler[32];
static int accessory;                   /* started by the AES as a desk accessory */
static struct level { jmp_buf jb; int code; struct level *up; } *level;

void die(const char *what)
{
	(void)Cconws("\r\n");
	(void)Cconws(what);
	(void)Cconws("\r\n");
}

/* The same to the log only */
static void to_log(const char *what)
{
	(void)trap_14_wl((short)0x5612, (long)what);
}

/* ---- memory below 0x800, and the I/O page ------------------------------ */

static void low32(u32 a, u32 v)
{
	((u32p *)(low + a))->v = __builtin_bswap32(v);
}
static void low16(u32 a, u32 v)
{
	((u16p *)(low + a))->v = __builtin_bswap16((u16)v);
}

/* The variables that change by themselves, before the program reads them. */
int low_due = 1;
static void low_refresh(u32 a)
{
	/* programs wait here for the next frame: pump says when to look again (in a hook it doesn't come) */
	static u8 often;
	if (a >= 0x45F && a < 0x4BE && !low_due && ++often & 31)
		return;
	if (a >= 0x45F && a < 0x4BE)
		low_due = 0;
	if (a + 3 >= 0x4BA && a < 0x4BE)
		low32(0x4BA, (u32)Ssystem(S_GETLVAL, 0x4BA, 0));
	else if (a + 3 >= 0x462 && a < 0x46A) {
		u32 v = (u32)Ssystem(S_GETLVAL, 0x466, 0);
		low32(0x462, v);
		low32(0x466, v);
	} else if (a + 3 >= LOW_KBSHIFT && a <= LOW_KBSHIFT)
		low[LOW_KBSHIFT] = (u8)Kbshift(-1);
}

/* A hardware register: hooks.c has some, at others it is a bus error. */
static u32 io_bad;                      /* the register last looked for in vain */
static int is_io(u32 a)
{
	return a >= 0xFFFF8000u || (io_base < 0xFFFF8000u && a >= 0x00FF8000u && a < 0x01000000u);
}

unsigned int slow_read(unsigned int a, int size)
{
	if (a >= LOWTOP && !is_io(a))
		a = untag(a);
	if (a < low_size) {
		u8 *p = low + a;
		if (a > low_size - 4 && a + (u32)size > low_size)
			return 0;
		low_refresh(a);
		return size == 1 ? *p : size == 2 ? __builtin_bswap16(((u16p *)p)->v)
		                                  : __builtin_bswap32(((u32p *)p)->v);
	}
	if (is_io(a)) {
		if (!io_there(a))
			io_bad = a, m68k_pulse_bus_error(); /* does not return */
		u32 v = 0;
		for (int i = 0; i < size; i++)
			v = v << 8 | io_read(a + (u32)i);
		return v;
	}
	return size == 1 ? *(u8 *)a : size == 2 ? __builtin_bswap16(((u16p *)a)->v)
	                                        : __builtin_bswap32(((u32p *)a)->v);
}

static u8 new_conterm;
static long set_conterm(void)            /* Supexec */
{
	*(volatile u8 *)0x484 = new_conterm;
	return 0;
}

void slow_write(unsigned int a, unsigned int v, int size)
{
	if (a >= LOWTOP && !is_io(a))
		a = untag(a);
	u8 *p = (u8 *)a;
	if (a < low_size) {
		if (a > low_size - 4 && a + (u32)size > low_size)
			return;
		p = low + a;
		if (a <= 0x484 && a + (u32)size > 0x484) {      /* conterm: the kernel's too */
			new_conterm = (u8)(v >> (8 * (a + (u32)size - 0x485)));
			(void)__x86_trap14(38L, (long)set_conterm);
		}
	} else if (is_io(a)) {
		if (!io_there(a))
			io_bad = a, m68k_pulse_bus_error();
		for (int i = 0; i < size; i++)
			io_write(a + (u32)i, v >> (8 * (size - 1 - i)) & 0xFF);
		return;
	}
	if (size == 1)
		*p = (u8)v;
	else if (size == 2)
		((u16p *)p)->v = __builtin_bswap16((u16)v);
	else
		((u32p *)p)->v = __builtin_bswap32(v);
}

/* ---- loading ------------------------------------------------------------ */

static u32 be(const void *p)
{
	return __builtin_bswap32(((const u32p *)p)->v);
}

#ifdef __arm__
/* Pexec's TPA on a Pi: the largest free block is most of a gigabyte, and
 * XGEM's autorun starts the next program before this one has shrunk. So, as
 * on a TT or Falcon: a program for ST-RAM gets 14 MB at most (a Falcon's
 * ST-RAM); one whose header lets it load into TT-RAM (FastRAM, PRGFLAGS bit
 * 1) gets the block but for 16 MB, which stay for the others, as the ST-RAM
 * does there. On the PC a program keeps what it gets. */
#define ST_MOST  0xE00000L
#define ST_KEPT  0x1000000L
static long tpa_arm(int ttram)
{
	long size = g_malloc(-1L);
	if (ar_lo)
		return size;
	if (!ttram)
		return size > ST_MOST ? ST_MOST : size;
	return size > 2 * ST_KEPT ? size - ST_KEPT : size;
}
#endif

/* A block with a basepage at its start, as Pexec makes it: the largest free
 * one, or size bytes. */
static u32 basepage(const char *tail, const char *env, long size, long *err)
{
	if (!size) {
#ifdef __arm__
		size = tpa_arm(0);
#else
		size = g_malloc(-1L);
#endif
	}
	char *b = size > 0x900 ? (char *)g_malloc(size) : NULL;
	if (!b) {
		*err = -39;
		return 0;
	}
	u32 bp = (u32)b;
	memset(b, 0, 256);
	wl(bp, bp);
	wl(bp + 4, bp + (u32)size);
	wl(bp + 0x08, bp + 256);
	wl(bp + 0x10, bp + 256);
	wl(bp + 0x18, bp + 256);
	wl(bp + 0x20, bp + 0x80);               /* p_dta */
	wl(bp + 0x24, cur_bp ? cur_bp : SYSADDR(parent));
	const char *e = env ? env : (const char *)_base->p_env;
	if (ar_lo && e) {                       /* where it can be read with 24 address lines */
		u32 n = 0;
		while (e[n])
			n += (u32)strlen(e + n) + 1;
		char *c = (char *)g_malloc_top((long)n + 2);
		if (c)
			memcpy(c, e, n), c[n] = c[n + 1] = 0, e = c;
	}
	wl(bp + 0x2C, (u32)e);
	for (int i = 0; i < 0x7D && tail && tail[i]; i++)
		b[0x80 + i] = tail[i];
	return bp;
}

u32 make_basepage(const char *tail, const char *env, long *err)
{
	return basepage(tail, env, 0, err);
}

/* Load a 0x601A program: header, text, data, the relocation list. */
u32 load_guest(const char *path, const char *tail, const char *env, long *err)
{
	u8 h[28];
	int fh = (int)Fopen(path, 0);
	if (fh < 0) {
		*err = fh;
		return 0;
	}
	*err = -66;                             /* EPLFMT */
	if (Fread(fh, 28L, h) != 28 || h[0] != 0x60 || h[1] != 0x1A) {
		(void)Fclose(fh);
		return 0;
	}
	u32 tlen = be(h + 2), dlen = be(h + 6), blen = be(h + 10), slen = be(h + 14);
	int absflag = h[26] || h[27];
	/* An accessory gets what it needs and the AES's few bytes of stack, all
	 * others what there is. */
	u32 st_size = 0;                        /* an ST program: 4 MB, below 16 MB if it can be */
	if (st_rez >= 0 && g_malloc(-1L) > 0x480000)
		st_size = 0x400000;
#ifdef __arm__
	else if (st_rez < 0)
		st_size = (u32)tpa_arm(h[25] & 2);
#endif
	u32 bp = basepage(tail, env, accessory ? (long)((256 + tlen + dlen + blen + 4096 + 3) & ~3u) : (long)st_size, err);
	if (!bp) {
		(void)Fclose(fh);
		return 0;
	}
	u32 text = bp + 256, bss = text + tlen + dlen, top = rl(bp + 4);
	if (tlen > top || dlen > top || blen > top || bss + blen + 0x400 > top || bss < text) {
		*err = -39;
		goto fail;
	}
	*err = -66;
	if (Fread(fh, (long)(tlen + dlen), (char *)text) != (long)(tlen + dlen))
		goto fail;
	wl(bp + 0x0C, tlen);
	wl(bp + 0x10, text + tlen);
	wl(bp + 0x14, dlen);
	wl(bp + 0x18, bss);
	wl(bp + 0x1C, blen);
	if (!absflag) {
		u8 b[512];
		long n = 0, i = 0;
		u32 at;
		(void)Fseek((long)(28 + tlen + dlen + slen), fh, 0);
		if (Fread(fh, 4L, b) == 4 && (at = be(b)) != 0) {
			int c = 0;
			for (;;) {
				if (c != 1) {           /* c is a step: relocate there */
					if (at + 4 > tlen + dlen || (at & 1))
						goto fail;
					wl(text + at, rl(text + at) + text);
				}
				if (i == n) {
					n = Fread(fh, (long)sizeof b, b);
					i = 0;
					if (n <= 0)
						break;
				}
				c = b[i++];
				if (c == 0)
					break;
				at += c == 1 ? 254 : (u32)c;
			}
		}
	}
	(void)Fclose(fh);
	/* Clear the rest of the TPA, as GEMDOS does unless the header says not
	 * to: up to 4 MB after the BSS, all that an ST could have. Hundreds of
	 * them would take a PC seconds. */
	memset((char *)bss, 0, (h[25] & 1) || top - bss < blen ? blen : top - bss - blen > 0x400000 ? blen + 0x400000 : top - bss);
	*err = 0;
	return bp;
fail:
	(void)Fclose(fh);
	(void)g_mfree(bp);
	return 0;
}

/* ---- the 68k side ------------------------------------------------------- */

static const char *const excname[] = {
	[2] = "bus error", [3] = "address error", [4] = "illegal instruction", [5] = "division by zero",
	[6] = "CHK", [7] = "TRAPV", [8] = "privilege violation", [9] = "trace",
	[10] = "Line-A", [11] = "Line-F", [14] = "format error",
};

/* A CPU exception nothing in the program handles: say what and end it, as
 * the Atari's bombs do. */
u32 fsize = 8, kbdv_at;

static void bombs(int v)
{
	char b[160];
	u32 sp = REG(A7);
	void (*say)(const char *) = die;
	if (aes_on && st_rez < 0) {        /* a GEM program: an alert, and the rest to the log */
		static const short one = 1;
		short out[8];
		char name[14];
		const char *p = *(const char **)((char *)_base + 0x60), *q = p ? strrchr(p, '\\') : NULL;
		snprintf(name, sizeof name, "%s", q ? q + 1 : p ? p : "");
		snprintf(b, sizeof b, "[3][%s|has made an error|and was ended.|(%s)][  OK  ]", name[0] ? name : "The program",
		         v < 15 && excname[v] ? excname[v] : "exception");
		aes_native(78, 1, 1, 1, (const short[1]){ 0 }, out, 0);
		aes_native(52, 1, 1, 1, &one, out, (long)b);
		say = to_log;
	}
	snprintf(b, sizeof b, "68k program: %s (vector %d) at %08lx (text+%lx), sr %04x\r\n"
	         "d0 %08x d1 %08x a0 %08x a1 %08x",
	         v < 15 && excname[v] ? excname[v] : "exception", v, (unsigned long)rl(sp + 2),
	         (unsigned long)(rl(sp + 2) - rl(cur_bp + 8)), rw(sp), REG(D0), REG(D1), REG(A0), REG(A1));
	say(b);
	if (v == 2 && io_bad) {
		snprintf(b, sizeof b, "hardware: %06x", io_bad & 0xFFFFFF);
		say(b);
	}
	/* What looks like return addresses on the program's stack, innermost first. */
	u32 t = rl(cur_bp + 8), e = t + rl(cur_bp + 12), a = (rw(sp) & 0x2000) ? sp + fsize : REG(USP);
	int n = snprintf(b, sizeof b, "called from text+");
	for (int i = 0, k = 0; i < 200 && k < 8; i++, a += 2) {
		u32 v = rl(a);
		if (v > t && v < e && !(v & 1)) {
			n += snprintf(b + n, sizeof b - (size_t)n, "%x ", v - t);
			k++;
		}
	}
	say(b);
	guest_exit(-1);
}

int nested(void) { return level && level->up != NULL; }
void guest_exit(int code)
{
	level->code = code;
	longjmp(level->jb, 1);
}

static volatile int call_done;
static int irq_vector;                  /* of the interrupt being taken */
static int int_ack(int level)
{
	(void)level;
	return irq_vector;
}

/* An illegal opcode: one of ours, in one of our stubs? Then the PC is past
 * it. Returns 1 when done, 0 for the CPU's illegal instruction exception. */
int escape68(int opcode)
{
	u32 pc = REG(PC) - 2;
	if ((opcode & 0xFF00) != ESC || pc < (u32)&sys || pc >= SYSADDR(oshdr))
		return 0;
	int e = opcode & 0xFF;
	u32 sp = REG(A7);
	if (e < 64) {                           /* an exception: its frame is at sp */
		low_due = 1;                    /* a call can take long */
		int super = (rw(sp) & 0x2000) != 0;
		u32 args = super ? sp + fsize : REG(USP);
#ifdef TRACE_TRAPS
		{ static int n; char b[90]; u32 at = rl(sp + 2); if (e != 10 && !(e == 33 && rw(args) == 0x3f && rl(args+4) < 9) && n++ < 400) { snprintf(b, sizeof b, "v%d fn %x (%x %x %x) at text+%x sr %x\r\n", e, rw(args), rw(args+2), rw(args+4), rw(args+6), at - rl(cur_bp + 8), rw(sp)); (void)Cconws(b); } }
#endif
		switch (e) {
		case 5:                         /* a division by zero: TOS takes no notice */
			break;
		case V_TRAP(1):
			SETREG(D0, do_gemdos(args, sp, super));
			break;
		case V_TRAP(2):
			SETREG(D0, do_trap2());
			break;
		case V_TRAP(13):
			SETREG(D0, do_bios(args));
			break;
		case V_TRAP(14):
			if (rw(args) == 38) {   /* Supexec: call it, then the stub's RTE */
				SETREG(A7, sp - 4);
				wl(sp - 4, REG(PC));
				SETREG(PC, rl(args + 2));
			} else
				SETREG(D0, do_xbios(args));
			break;
		case 8: {                       /* move sr,<ea>: allowed on the ST */
			u32 at = rl(sp + 2);
			if ((rw(at) & 0xFFC0) == 0x40C0) {
				ww(at, rw(at) | 0x0200);        /* move ccr,<ea>, as TOS 3/4 patch it */
				break;
			}
			bombs(e);
			break;
		}
		case 10:                        /* Line-A: go on after the opcode */
			if (!line_a(rw(rl(sp + 2)) & 0xFFF))
				bombs(e);
			wl(sp + 2, rl(sp + 2) + 2);
			break;
		case 24: case 25: case 26: case 27: case 28: case 29: case 30: case 31:
			break;                  /* interrupts */
		default:
			bombs(e);
		}
		return 1;
	}
	switch (e) {
	case E_SIGRET: {                        /* the frame deliver() pushed; sp is past the rts */
		u32 f = sp + 4;
		for (int i = 0; i < 15; i++)
			m68k_set_reg((m68k_register_t)(M68K_REG_D0 + i), rl(f + 4 * (u32)i));
		SETREG(PC, rl(f + 60));
		SETREG(SR, rw(f + 64));
		SETREG(A7, f + 66);
		return 1;
	}
	case E_CALLRET:
		call_done = 1;
		m68k_end_timeslice();
		return 1;
	case E_START:                           /* rts from the start code */
		guest_exit((int)(short)REG(D0));
	case E_TERM:
		guest_exit((int)(short)REG(D7));
	}
	return 0;
}

/* Call the program's handler for a signal, as if between two instructions. */
static void deliver(void)
{
	for (int s = 1; s < 32; s++) {
		if (!(sig_pending & (1u << s)))
			continue;
		sig_pending &= ~(1u << s);
		if (sig_handler[s] <= 1)
			continue;
		u32 sp = REG(A7) - 66;
		for (int i = 0; i < 15; i++)
			wl(sp + 4 * (u32)i, m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_D0 + i)));
		wl(sp + 60, REG(PC));
		ww(sp + 64, REG(SR));
		wl(sp - 4, (u32)s);
		wl(sp - 8, SYSADDR(sigret));
		SETREG(A7, sp - 8);
		SETREG(PC, sig_handler[s]);
		return;                         /* one at a time */
	}
}

/* Musashi runs inside itself for these two: its way out of a bus error is
 * one jmp_buf, the innermost m68k_execute's, so it is put back after. */
static void save_core(void *jb) { memcpy(jb, &m68ki_bus_error_jmp_buf, sizeof m68ki_bus_error_jmp_buf); }
static void restore_core(const void *jb)
{
	memcpy(&m68ki_bus_error_jmp_buf, jb, sizeof m68ki_bus_error_jmp_buf);
	m68k_end_timeslice();                   /* the cycle count is the inner run's */
}

/* Call one of the program's functions from inside a trap or between two of
 * its instructions: a user object's drawing code, a hook. The program's
 * registers are as before afterwards. */
u32 call_guest(u32 fn, u32 arg)
{
	struct gcall g = { .fn = fn, .arg = arg, .argsize = 4 };
	return call_regs(&g);
}

u32 call_regs(const struct gcall *g)
{
	static u8 stack[4][4096] __attribute__((aligned(4)));
	static int depth;
	char ctx[sizeof(m68ki_cpu)];
	jmp_buf jb;

	if (depth >= 4)
		return 0;
	save_core(&jb);
	m68k_get_context(ctx);
	u32 sp = (u32)stack[depth++] + sizeof stack[0];
	if (g->vec) {                           /* the 68030's frame, format 0 */
		if (fsize == 8)
			ww(sp -= 2, 4 * (u32)g->vec);
		wl(sp -= 4, SYSADDR(callret));
		ww(sp -= 2, 0x2000 | (u32)g->ipl << 8);
	} else {
		if (g->argsize == 4)
			wl(sp -= 4, g->arg);
		else if (g->argsize == 2)
			ww(sp -= 2, g->arg);
		wl(sp -= 4, SYSADDR(callret));
		SETREG(D0, g->d0);
		SETREG(D1, g->d1);
		SETREG(A0, g->a0);
	}
	CPU_STOPPED = 0;
	u32 sr = REG(SR), ipl = sr >> 8 & 7;
	if (ipl < (u32)g->ipl)
		ipl = (u32)g->ipl;
	SETREG(SR, 0x2000 | ipl << 8);
	SETREG(A7, sp);
	SETREG(PC, g->fn);
	call_done = 0;
	while (!call_done)
		(void)m68k_execute(100000);
	call_done = 0;
	u32 r = REG(D0);
	m68k_set_context(ctx);
	depth--;
	restore_core(&jb);
	return r;
}

/* Run a basepage's program until it ends. Pexec 4 and 6 come here again
 * from inside a trap, so everything the outer program had is put back. */
int run_guest(u32 bp)
{
	static char save[2][1024];              /* one Pexec inside another; deeper ones from malloc */
	struct level l;
	static int depth;
	char *ctx = depth < 2 ? save[depth] : malloc(m68k_context_size());
	u32 old_bp = cur_bp, old_dta = (u32)Fgetdta();

	if (!ctx || m68k_context_size() > sizeof save[0])
		return -39;
	jmp_buf jb;
	save_core(&jb);
	m68k_get_context(ctx);
	depth++;
	l.up = level;
	l.code = 0;
	level = &l;
	cur_bp = bp;
	low32(LOW_RUN, bp);
	(void)Fsetdta((void *)(bp + 0x80));

	if (!setjmp(l.jb)) {
		u32 sp = rl(bp + 4) & ~1u;
		static u8 sstack[2][8192] __attribute__((aligned(4)));
		wl(sp -= 4, bp);
		wl(sp -= 4, SYSADDR(start));
		for (int i = 0; i < 15; i++)
			m68k_set_reg((m68k_register_t)(M68K_REG_D0 + i), 0);
		SETREG(SR, 0x0000);             /* user mode, interrupts allowed (SR alone moves no stack) */
		SETREG(ISP, (u32)sstack[(depth - 1) & 1] + sizeof sstack[0]);
		SETREG(A7, sp);
		if (accessory)                  /* how one tells: a0 is its basepage */
			SETREG(A0, bp);
		SETREG(A5, rl(bp + 0x10));
		SETREG(A4, rl(bp + 0x18));
		SETREG(PC, rl(bp + 8));
		for (;;) {
			m68k_execute(100000);
			if (sig_pending)
				deliver();
			if (CPU_STOPPED) {      /* STOP: until the next VBL */
				nap();
				CPU_STOPPED = 0;
			} else if ((irq_vector = pump_running()) != 0) {
				m68k_set_irq(irq_vector == 28 ? 4 : 6);
				(void)m68k_execute(1);
				m68k_set_irq(0);
			}
		}
	}
	level = l.up;
	depth--;
	hooks_reset();
	cur_bp = old_bp;
	low32(LOW_RUN, old_bp);
	(void)Fsetdta((void *)old_dta);
	m68k_set_context(ctx);
	restore_core(&jb);
	return l.code;
}

/* The program (or a call it made) touched memory that is nobody's or
 * another's. On the ST that was a bus error at best; here it is one always,
 * at the 68k instruction that did it. */
static void on_fault(long sig)
{
	(void)Psignal((short)sig, on_fault);
	m68k_pulse_bus_error();                 /* out through m68k_execute's jmp_buf */
}

/* ---- start -------------------------------------------------------------- */

static void sys_init(void)
{
	for (int v = 0; v < 64; v++) {
		sys.stub[v][0] = __builtin_bswap16((u16)(ESC | v));
		sys.stub[v][1] = __builtin_bswap16(0x4E73);     /* rte */
	}
	/* Spectrum 512 looks in TOS's VBL routine for the call of the floppy's
	 * part, a bsr to something with $FFFF8606 in its first words */
	static const u16 vbl[6] = { 0x6100, 0x0004, 0x4E73, 0x4E75, 0x8606, 0x4E71 };
	for (int i = 0; i < 6; i++)
		sys.vbl[i] = __builtin_bswap16(vbl[i]);
	sys.sigret = __builtin_bswap16(ESC | E_SIGRET);
	sys.start = __builtin_bswap16(ESC | E_START);
	sys.term = __builtin_bswap16(ESC | E_TERM);
	sys.callret = __builtin_bswap16(ESC | E_CALLRET);
	sys.rts = __builtin_bswap16(0x4E75);
	sys.mousedef[0] = __builtin_bswap16(0x5279);
	sys.mousedef[1] = __builtin_bswap16((u16)(SYSADDR(mousehits) >> 16));
	sys.mousedef[2] = __builtin_bswap16((u16)SYSADDR(mousehits));
	sys.mousedef[3] = __builtin_bswap16(0x4E75);
	sys.critic[0] = __builtin_bswap16(0x302F);              /* move.w 4(sp),d0: the error */
	sys.critic[1] = __builtin_bswap16(0x0004);
	sys.critic[2] = __builtin_bswap16(0x48C0);              /* ext.l d0 */
	sys.critic[3] = __builtin_bswap16(0x4E75);
	for (u32 v = 2; v < 256; v++)
		low32(4 * v, DEFVEC(v));
	low32(0x400, SYSADDR(rts));                             /* etv_timer */
	low32(0x404, SYSADDR(critic));
	low32(0x408, SYSADDR(rts));                             /* etv_term */
	low32(0x44E, (u32)Physbase());                          /* _v_bas_ad */
	low[0x44C] = 2;                                         /* sshiftmd */
	low16(0x454, 8);                                        /* nvbls, _vblqueue: at 0x4CE, */
	low32(0x456, 0x4CE);                                    /* where programs expect it */

	static const u16 longs[] = { 0x42E, 0x432, 0x436, 0x4C2 };
	static const u16 words[] = { 0x442, 0x446, 0x452 };
	for (unsigned i = 0; i < sizeof longs / sizeof *longs; i++)
		low32(longs[i], (u32)Ssystem(S_GETLVAL, longs[i], 0));
	for (unsigned i = 0; i < sizeof words / sizeof *words; i++)
		low16(words[i], (u32)Ssystem(S_GETWVAL, words[i], 0));
	if (ar_lo) {                                            /* its RAM: _memtop, phystop, _membot */
		low32(0x42E, ar_hi);
		low32(0x436, ar_hi - 32768);
		low32(0x432, ar_lo);
	}
	low32(0x420, 0x752019F3);                               /* memvalid, memval2, memval3 */
	low32(0x43A, 0x237698AA);
	low32(0x51A, 0x5555AAAA);
	low[0x484] = (u8)Ssystem(S_GETBVAL, 0x484, 0);          /* conterm */
	low32(0x4F2, SYSADDR(oshdr));
	low32(0x5A0, SYSADDR(jar));
}

/* Single-tasking, accessories run in ring 0, in the AES's process: a fault
 * there is the system's. */
static int ring0(void)
{
#ifdef __arm__
	unsigned cpsr;
	__asm__("mrs %0, cpsr" : "=r"(cpsr));
	return (cpsr & 0x1F) != 0x10;                   /* not user mode */
#else
	unsigned cs;
	__asm__("mov %%cs, %0" : "=r"(cs));
	return (cs & 3) == 0;
#endif
}

int main(void)
{
	const char *path = *(const char **)((char *)_base + 0x60);
	long err;

	if (!path) {
		die("This program runs 68k programs for the system; start one of those instead.");
		return 1;
	}
	accessory = !_app;
	if (accessory && ring0())               /* MultiTOS: a process of its own, so to ring 3 */
		(void)Super(0L);
	/* Our heap, from now: later a Malloc would be another program's, for an
	 * accessory, and others may have taken all there is (Calamus). */
	extern void _mallocChunkSize(size_t);
	_mallocChunkSize(accessory ? 192 * 1024 : 512 * 1024);
	/* bigger than what is free, so a new chunk; and never freed, or the
	 * chunk would go back to the system. Volatile, or clang drops it. */
	static void *volatile anchor;
	anchor = malloc(33 * 1024);
	(void)anchor;
	_mallocChunkSize(8192);
	if (!accessory)
		(void)arena_init();
	sys_init();
	bridge_init();
#ifndef TRACE_TRAPS                     /* (there the kernel says where it was) */
	if (!ring0())
		(void)Psignal(10, on_fault);    /* SIGBUS */
#else
	(void)on_fault;
	{ char b[40]; snprintf(b, sizeof b, "text at %lx\r\n", (unsigned long)_base->p_tbase); (void)Cconws(b); }
#endif
	m68k_init();
	m68k_set_cpu_type(M68K_CPU_TYPE_68030);
	m68k_set_int_ack_callback(int_ack);
	m68k_pulse_reset();
	(void)m68k_execute(1);                  /* the reset's own cycles */
	if (!accessory) {
		int rez = st_wanted(path);
		const char *n = strrchr(path, '\\');
		strncpy(st_name, n ? n + 1 : path, 12);
		if (strchr(st_name, '.'))
			*strchr(st_name, '.') = 0;
		(void)st_enter(rez);
		if (st_rez >= 0 && ar_lo) {     /* made for an ST: some build exceptions' frames themselves */
			m68k_set_cpu_type(M68K_CPU_TYPE_68000);
			m68ki_cpu.address_mask = 0xFFFFFFFF;    /* (untag does that) */
			fsize = 6;
			for (u32 i = 0; i < 11; i++)    /* in the first 32 KB, as TOS has it: some add 16 bits of it to 0 */
				wl(0xDD0 + 4 * i, KBDV(i));
			kbdv_at = 0xDD0;
			cookie_set(0x5F435055, 0);
			cookie_set(0x5F465055, 0);
		}
	}
#ifdef TRACE_TRAPS
	{ char b[200]; snprintf(b, sizeof b, "path %s rez %d want %d mem %lx\r\n", path, st_rez, st_wanted(path), Malloc(-1L)); (void)Cconws(b); }
#endif
	u32 bp = load_guest(path, _base->p_cmdlin, NULL, &err);
	if (!bp) {
		st_leave();
		return (int)err;
	}
	if (rl(bp + 4) <= 0x00FF8000u)          /* the ST's I/O page is not our memory */
		io_base = 0x00FF8000u;
	if (accessory)
		wl(bp + 0x24, 0);               /* no parent */
	int code = run_guest(bp);
	st_leave();
	linea_exit();
	if (accessory && Pgetpid() < 0)         /* no process of its own to end */
		for (;;) {
			short in[2] = { 0, 1 }, out[2];
			aes_native(24, 2, 1, 0, in, out, 0);
		}
	return code;
}
