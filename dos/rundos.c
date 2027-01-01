/*
 * The DOS runner: runs an unmodified DOS program (.EXE, .COM) on the i386
 * kernel. A native ring-3 program; the kernel carries it (kernel/dosblob.S)
 * and Pexec starts it in place of any file that begins with "MZ", or is
 * called .COM, with the file's path in its basepage at 0x60.
 *
 * The program runs on the processor itself, in virtual 8086 mode, in a
 * megabyte of ours (tos/vm86.h, arch/pc/v86.c). Its interrupt vectors lead to
 * a ROM of hlt instructions; each brings us here, and we are the PC's BIOS
 * (pcbios.c) and DOS (dos.c), on top of TOS. The program's own hooks and
 * chains work as on a PC.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <setjmp.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include <mint/basepage.h>
#include <mint/ssystem.h>
#include "rundos.h"
#include "cpu86.h"                      /* a processor in C: where there is no virtual 8086 mode, and for flat real mode */

long _stksize = 64 * 1024L;

struct vm86 cpu __attribute__((aligned(16)));
u8 *mem;
u32 bios10;
int in_bios;
static int bios_back;
static u32 irqs;                        /* raised, not taken yet */

u32 hz200(void) { return (u32)Ssystem(S_GETLVAL, 0x4BA, 0); }

/* Let others run. The timer has gone on meanwhile, in the kernel: the main
 * loop looks before the program continues. */
static int napped;
/* The speed the program gets (the limiter is the kernel's, arch/pc/v86.c). As in DOSBox "auto" means 3000 for a program in
 * real mode, and all there is for one in protected mode. */
static u32 speed_want;
static int speed_auto;
static int speed_own, speed_new;        /* the game's own, remembered (pad.c); just chosen with the keys */

void speed_set(const char *s)
{
	if (speed_own)
		return;
	const char *n = strpbrk(s, "0123456789");
	speed_auto = 0;
	speed_want = 0;
	while (*s == ' ' || *s == '=')
		s++;
	if (!strncasecmp(s, "auto", 4) && !n)
		speed_auto = 1;
	else if (n && !strchr(n, '%'))
		speed_want = (u32)atoi(n);
	/* DOSBox's settings for 3D games: no speed the game wants, but the most that DOSBox can be asked for (Quake) */
	if (!strncasecmp(s, "fixed", 5) && speed_want >= 50000)
		speed_want = 0;
}

void speed_keep(const char *s)
{
	char b[80];
	speed_set(s);
	speed_own = 1;
	snprintf(b, sizeof b, "DOS program: speed %s, remembered", s);
	(void)__x86_trap14(0x5612L, (long)b);
}

int speed_kept(char *b, size_t n)       /* true: it was changed; b: what to remember, or "" */
{
	b[0] = 0;
	if (speed_own && speed_want)
		snprintf(b, n, "%u", (unsigned)speed_want);
	else if (speed_own)
		snprintf(b, n, speed_auto ? "auto" : "max");
	return speed_new;
}

static void speed_now(void)
{
	cpu.speed = in_bios ? 0 : speed_want ? speed_want : speed_auto && !cpu.pm ? 3000 : 0;    /* (the BIOS isn't the game) */
}

void speed_key(int up)                  /* a fifth more or less */
{
	char b[80];
	speed_now();
	u32 v = cpu.speed ? cpu.speed : cpu.fastest ? cpu.fastest : 100000;
	v = up ? v + v / 5 + 1 : v - v / 6;
	if (v < 100)
		v = 100;
	speed_auto = 0;
	speed_own = speed_new = 1;
	speed_want = cpu.fastest && v >= cpu.fastest ? 0 : v;
	sprintf(b, "DOS program: speed %u of %u", (unsigned)speed_want, (unsigned)cpu.fastest);
	(void)__x86_trap14(0x5612L, (long)b);
}

void nap(void)
{
	(void)Fselect(5, 0L, 0L, 0L);
	napped = 1;
}

void quit(int code)
{
	dos_quit();
	pad_close();
	snd_close();
	screen_wait();
	screen_close();
	(void)__x86_trap14((long)X_VMINPUT, 0L);
	(void)Pterm(code);
	for (;;)
		;
}

void trouble(const char *fmt, ...)
{
	char s[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(s, sizeof s, fmt, ap);
	va_end(ap);
	screen_trouble(s);
	screen_close();
	(void)Cconws("\r\nDOS program: ");
	(void)Cconws(s);
	(void)Cconws("\r\n");
}

void irq_raise(int n) { irqs |= 1u << n; }

void rpush(u32 v)
{
	SET16(cpu.esp, SP - 2);
	W16(LIN(cpu.ss, SP), (u16)v);
}

static void take_irq(void)
{
	int n = bios_irq(irqs);
	irqs &= ~(1u << n);
	bios_irq_taken(n);
	if (dpmi_irq(n))
		return;
	rpush((cpu.eflags & 0xFFFF) | 2);
	rpush(cpu.cs);
	rpush(cpu.eip);
	cpu.eflags &= ~FL_I;
	cpu.eip = R16((u32)(8 + n) * 4);
	cpu.cs = R16((u32)(8 + n) * 4 + 2);
}

/* An instruction the kernel left to us, at cs:ip. */
static void instruction(void)
{
	u32 ip = cpu.eip, size = 2, rep = 0;
	int seg = -1, addr32 = 0;
	u8 op;
	for (;;) {
		op = *PTR(cpu.cs, ip++);
		if (op == 0x66) size = 4;
		else if (op == 0x67) addr32 = 1;
		else if (op == 0xF3 || op == 0xF2) rep = 1;
		else if (op == 0x26) seg = (int)cpu.es;
		else if (op == 0x2E) seg = (int)cpu.cs;
		else if (op == 0x36) seg = (int)cpu.ss;
		else if (op == 0x3E) seg = (int)cpu.ds;
		else if (op == 0x64) seg = (int)cpu.fs;
		else if (op == 0x65) seg = (int)cpu.gs;
		else if (op != 0xF0) break;
	}
	if (op == 0xF4) {
		if ((cpu.cs & 0xFFFF) == ROM && cpu.eip == STUBS + 4 * 0xF2) {
			bios_back = 1;
			return;
		}
		if ((cpu.cs & 0xFFFF) == ROM && dpmi_real_hlt())
			return;
		if ((cpu.cs & 0xFFFF) == ROM && cpu.eip >= STUBS && cpu.eip < STUBS + 1024) {
			int n = (int)(cpu.eip - STUBS) / 4;
#ifdef TRACE
			{
				static int c;
				static u32 t0;
				if ((n != 8 && n != 0x1C && n != 9 && n != 0x16 && (n != 0x21 || AH < 0x3D || AH > 0x42) && c < 4000) || hz200() - t0 > 400) {
					c++;
					t0 = hz200();
					fprintf(stderr, "[%02x ax%04x bx%04x cx%04x dx%04x ds%04x es%04x from %04x:%04x]\n", n, AX, BX, CX, DX,
					        cpu.ds, cpu.es, R16(LIN(cpu.ss, SP + 2)), R16(LIN(cpu.ss, SP)));
				}
			}
#endif
			int r = bios_service(n);
			if (r < 0)
				r = dos_service(n);
			if (r == DONE)
				cpu.eip = ip & 0xFFFF;
			else if (r == AGAIN) {
				cpu.eflags |= FL_I;     /* it waits for the keyboard */
				if (!irqs)
					nap();
				bios_tick();
			}
			return;
		}
		if (!(cpu.eflags & FL_I)) {
			trouble("stopped for good (hlt) at %04x:%04x", cpu.cs, cpu.eip);
			quit(255);
		}
		if (!irqs)
			nap();
		bios_tick();
		cpu.eip = ip & 0xFFFF;
		return;
	}
	/* the card's BIOS talks to its card, on whatever ports that has */
	int card = hw && (cpu.cs & 0xFFFF) >= 0xC000 && (cpu.cs & 0xFFFF) < 0xE000;
	if (!(op & 1) && op != 0x6C && op != 0x6E)
		size = 1;
	if (op == 0x6C || op == 0x6E)
		size = 1;
	switch (op) {
	case 0xE4: case 0xE5: case 0xEC: case 0xED: {
		u32 p = op < 0xE8 ? *PTR(cpu.cs, ip++) : DX;
		u32 v = card ? (u32)__x86_trap14((long)X_VMPORT, (long)(p | size << 16), 0L) : port_in(p, (int)size);
		if (size == 1) SETAL(v);
		else if (size == 2) SETAX(v);
		else cpu.eax = v;
		break;
	}
	case 0xE6: case 0xE7: case 0xEE: case 0xEF: {
		u32 p = op < 0xE8 ? *PTR(cpu.cs, ip++) : DX, v = size == 1 ? AL : size == 2 ? AX : cpu.eax;
		if (card)
			(void)__x86_trap14((long)X_VMPORT, (long)(p | size << 16 | 1u << 24), (long)v);
		else
			port_out(p, v, (int)size);
		break;
	}
	case 0x6C: case 0x6D: case 0x6E: case 0x6F: {
		u32 n = rep ? addr32 ? cpu.ecx : CX : 1;
		int step = cpu.eflags & 0x400 ? -(int)size : (int)size;
		while (n--) {
			if (op < 0x6E) {
				u32 v = port_in(DX, (int)size);
				memcpy(PTR(cpu.es, DI), &v, size);
				SET16(cpu.edi, DI + (u32)step);
			} else {
				u32 v = 0;
				memcpy(&v, PTR(seg < 0 ? cpu.ds : (u32)seg, SI), size);
				port_out(DX, v, (int)size);
				SET16(cpu.esi, SI + (u32)step);
			}
		}
		if (rep)
			SET16(cpu.ecx, 0);
		break;
	}
	default: {
		const u8 *b = PTR(cpu.cs, cpu.eip);
		trouble("can't do %02x %02x %02x %02x at %04x:%04x", b[0], b[1], b[2], b[3], cpu.cs, cpu.eip);
		quit(255);
	}
	}
	cpu.eip = ip & 0xFFFF;
}

/* An instruction for cpu86_flat: it makes segments of 4 GB, or uses them. (What else comes here: HLT, IN, OUT.) */
int flat_real;                          /* dos.c: the program knows how to */
static int flat_wants(void)
{
	const u8 *b = PTR(cpu.cs, cpu.eip);
	if (!flat_real)
		return 0;
	for (int i = 0; i < 6; i++, b++)
		if (*b != 0x66 && *b != 0x67 && *b != 0xF3 && *b != 0xF2 && (*b & 0xE7) != 0x26 && *b != 0x64 && *b != 0x65)
			break;
	return *b != 0xF4 && (*b & 0xFC) != 0x6C && (*b & 0xF4) != 0xE4;
}

void step(void)
{
	if (napped) {
		napped = 0;
		bios_tick();
	}
	if ((cpu.eflags & FL_I) && !in_bios && bios_irq(irqs) >= 0)
		take_irq();
	else if ((cpu.eflags & FL_I) && !in_bios && mouse_waits())
		mouse_tell();
	else if ((cpu.eflags & FL_I) && !in_bios && ipx_waits())
		ipx_tell();
	cpu.pending = !in_bios && (bios_irq(irqs) >= 0 || mouse_waits() || ipx_waits());
	dpmi_watch();
	speed_now();
	snd_before();
	pit_before();
#ifdef CPU86_SOFT
	long why = cpu86_run(&cpu);
#else
	long why = __x86_trap14((long)X_VM86, (long)&cpu);
#endif
	if (why == VM_INSN && !cpu.pm && flat_wants())
		why = cpu86_flat(&cpu);
	flip_after();
	if (cpu.opln)
		snd_after();
	switch (why) {
	case VM_TICK:
#ifdef TRACE
		{ static u32 t; if (hz200() - t > 200) { t = hz200(); fprintf(stderr, "{pm%d %04x:%08x fl%x ss%04x sp%08x irqs%x can%d ds%x}\r\n", (int)cpu.pm, cpu.cs, cpu.eip, cpu.eflags, cpu.ss, cpu.esp, irqs, bios_irq(255), cpu.ds); } }
#endif
		bios_tick();
		break;
	case VM_IRQ:
		break;
	case VM_HWIRQ:
		gus_irq();
		break;
	case VM_INSN:
		if (cpu.pm)
			dpmi_instruction();
		else
			instruction();
		break;
	case VM_PAGE:
		if (cpu.pm) {
			dpmi_exception(14);
			break;
		}
		trouble("touched memory at %08x, from %04x:%04x", cpu.addr, cpu.cs, cpu.eip);
		quit(255);
		break;
	case VM_TRAP:
		if (cpu.pm && cpu.vec == 1)             /* the watching is over */
			break;
		if (cpu.pm) {
			dpmi_exception(cpu.vec);
			break;
		}
		trouble("processor exception %u at %04x:%04x", cpu.vec, cpu.cs, cpu.eip);
		quit(255);
		break;
	default:
		trouble("needs memory protection switched on and a 32-bit kernel");
		quit(255);
	}
}

void call_bios(u32 ax, u32 bx, u32 cx, u32 dx)
{
	struct vm86 keep = cpu;
	if (in_bios)
		return;
	in_bios = 1;
	bios_back = 0;
	cpu.eax = ax;
	cpu.ebx = bx;
	cpu.ecx = cx;
	cpu.edx = dx;
	cpu.ebp = 0;
	cpu.ds = cpu.es = 0;
	cpu.ss = 0x0400;                        /* a stack in "DOS" */
	cpu.esp = 0x3FF0;
	cpu.eflags = 0;
	rpush(0);
	rpush(ROM);
	rpush(STUBS + 4 * 0xF2);
	cpu.cs = bios10 >> 16;
	cpu.eip = bios10 & 0xFFFF;
	while (!bios_back)
		step();
	keep.vga = cpu.vga;
	cpu = keep;
	in_bios = 0;
}

static jmp_buf top;
void top_level(void) { longjmp(top, 1); }

extern char **environ;

int main(void)
{
	const char *prog = *(const char **)((char *)_base + 0x60);
	char tail[130], *t;
	long edge = gus_wanted() ? 0x20000 : 4096, block = Mxalloc(0x100000L + edge, 3);
	int n;

	if (!prog)
		return 1;
	if (block <= 0 || !(mem = (u8 *)((block + edge - 1) & ~(edge - 1)))) {
		(void)Cconws("DOS program: not enough memory\r\n");
		return -39;
	}
	memset(mem, 0, 0x100000);
	/* the command line: a length byte and the text; 127 is ARGV's sign */
	t = _base->p_cmdlin;
	n = (u8)t[0];
	if (n > 126)
		n = (int)strlen(t + 1);
	if (n > 126)
		n = 126;
	memcpy(tail, t + 1, (size_t)n);
	tail[n] = 0;
	for (t = tail; *t; t++)
		if (*t == '\r' || *t == '\n')
			*t = 0;

	cpu.mem = (u32)mem;
	bios_init();
	mem_init();
	screen_init();
	bios_fonts();
	(void)__x86_trap14((long)X_VMINPUT, 1L);
	screen_managed();
	snd_open();
	gus_open();
	pad_init(prog, bios_stick());
	dos_init(prog, tail, environ);

	(void)setjmp(top);
	for (;;)
		step();
}
