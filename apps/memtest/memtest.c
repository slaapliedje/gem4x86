/* MEMTEST.PRG: the B5e test (TEST.BAT runs it). Programs run in ring 3:
 * Super() and Supexec reach ring 0, and a program that faults ends with
 * MiNT's signal for it. Memory protection: a child is handed the address
 * of one of this program's blocks, made with each of Mxalloc's protection
 * modes, and reads or writes it. Each faulting or probing part runs as a
 * child (a copy of itself, Pexec 0). Every check prints "MEMTEST ok ..."
 * or "MEMTEST FAIL ..."; the last line counts them. */
#include "tos.h"
#include <tos/bios.h>

#define SIGBUS 10
#define MX_PRIVATE  0x10                /* Mxalloc's mode, bits 4-7 */
#define MX_GLOBAL   0x20
#define MX_SUPER    0x30
#define MX_READABLE 0x40

/* The instructions of the checks. 32-bit ARM (gem4pi): user mode is "ring
 * 3", a system register is privileged (cpsid is only ignored there), and a
 * division by 0 gives 0, no fault. */
#if defined(__arm__)
#define PRIVILEGED()  __asm__ volatile("mrc p15, 0, r0, c1, c0, 0" : : : "r0")
#define INVALID()     __asm__ volatile("udf #0")
#define INTS_OFF_ON() __asm__ volatile("cpsid i\n\tcpsie i")
#else
#define PRIVILEGED()  __asm__ volatile("cli")
#define INVALID()     __asm__ volatile("ud2")
#define INTS_OFF_ON() __asm__ volatile("cli\n\tsti")
#endif

static int fails, oks;

static void check(int ok, const char *what, long got)
{
	printf("MEMTEST %s %s (%ld)\n", ok ? "ok" : "FAIL", what, got);
	if (ok)
		oks++;
	else
		fails++;
}

static long ring(void)
{
#if defined(__arm__)
	/* Super(1L), not the cpsr: under gem4pi's 64-bit layer the system's supervisor mode is EL0 too, and the cpsr
	 * says user mode in both */
	return Super(1L) == -1 ? 0 : 3;
#else
	unsigned long cs;
	__asm__ volatile("mov %%cs, %0" : "=r"(cs));
	return (long)(cs & 3);
#endif
}

/* Pexec 0 a copy with one argument: its exit code, a signal's << 8. */
static long child(const char *arg)
{
	char t[32];
	t[0] = (char)strlen(arg);
	strcpy(t + 1, arg);
	return Pexec(0, "C:\\MEMTEST.PRG", t, NULL);
}

static unsigned long hex(const char *s)
{
	unsigned long v = 0;
	for (; *s; s++)
		v = v << 4 | (unsigned long)(*s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10);
	return v;
}

/* A child that reads (r), writes (w) or reads in supervisor mode (s) the
 * long at addr: it exits with the low byte of what it read, 99 after a
 * write, unless the access ends it. */
static long probe(char how, volatile long *addr)
{
	char t[16];
	snprintf(t, sizeof t, "%c%lx", how, (unsigned long)addr);
	return child(t);
}

static int c_probe(const char *arg)
{
	volatile long *a = (volatile long *)hex(arg + 1);
	long v;
	switch (arg[0]) {
	case 'r':
		return (int)(*a & 0xff);
	case 'w':
		*a = 99;
		return 99;
	case 's': {
		long ssp = Super(0L);
		v = *a;
		Super(ssp);
		return (int)(v & 0xff);
	}
	}
	return 2;
}

/* ---- the children: each should not get to its return ---- */

static int c_fault(const char *what)
{
	if (!strcmp(what, "cli"))
		PRIVILEGED();
	else if (!strcmp(what, "ud2"))
		INVALID();
#if !defined(__arm__)
	else if (!strcmp(what, "div"))
		__asm__ volatile("xor %%ecx, %%ecx\n\tdiv %%ecx" : : : "eax", "ecx", "edx");
#endif
	else if (!strcmp(what, "back")) {       /* Super and back: ring 3 again */
		long ssp = Super(0L);
		INTS_OFF_ON();
		Super(ssp);
		PRIVILEGED();
	} else
		return 2;
	return 1;
}

int main(int argc, char **argv)
{
	if (argc > 1)
		return strchr("rws", argv[1][0]) ? c_probe(argv[1]) : c_fault(argv[1]);
	/* The hosted build runs programs in a Linux process: ring 3, but every
	 * one "in supervisor mode" and nothing protected. */
	if (ring() == 3 && Super(1L) == -1) {
		printf("MEMTEST done: 0 ok, 0 failed (hosted: no protection)\n");
		return 0;
	}

	check(ring() == 3, "programs run in ring 3", ring());
	check(Super(1L) == 0, "Super(1L): user mode", Super(1L));

	long ssp = Super(0L);
	long r = ring();
	long mode = Super(1L);
	INTS_OFF_ON();                          /* allowed now */
	Super(ssp);
	check(r == 0, "Super(0L) goes on in ring 0", r);
	check(mode == -1, "Super(1L) there: supervisor mode", mode);
	check(ring() == 3, "Super(ssp) returns to ring 3", ring());
	check(Supexec(ring) == 0, "Supexec runs its function in ring 0", Supexec(ring));

	r = child("cli");
	check(r == 0x0700, "a privileged instruction ends it with SIGPRIV", r);
	r = child("ud2");
	check(r == 0x0400, "an invalid instruction: SIGILL", r);
#if !defined(__arm__)
	r = child("div");
	check(r == 0x0800, "a division by 0: SIGFPE", r);
#endif
	r = child("back");
	check(r == 0x0700, "after Super and back it is in ring 3 again", r);
	check(ring() == 3, "and so is this one", ring());

	/* ---- memory protection ---- */
	volatile long *priv = (volatile long *)Malloc(100);   /* the header: private */
	volatile long *glob = (volatile long *)Mxalloc(100, MX_GLOBAL);
	volatile long *rdbl = (volatile long *)Mxalloc(100, MX_READABLE);
	volatile long *supv = (volatile long *)Mxalloc(100, MX_SUPER);
	volatile long *xpriv = (volatile long *)Mxalloc(100, MX_PRIVATE);
	check(priv && glob && rdbl && supv && xpriv, "Malloc and Mxalloc with each mode", (long)glob);
	check(((long)priv & 4095) == 0 && ((long)glob & 4095) == 0, "blocks start on a page", (long)priv);
	*priv = 41; *glob = 42; *rdbl = 43; *supv = 44; *xpriv = 45;
	check(*priv + *glob + *rdbl + *supv + *xpriv == 215, "its owner uses every one of them", *supv);

	r = probe('r', priv);
	check(r == SIGBUS << 8, "another program reads a private block: SIGBUS", r);
	r = probe('r', xpriv);
	check(r == SIGBUS << 8, "Mxalloc private: SIGBUS too", r);
	r = probe('r', supv);
	check(r == SIGBUS << 8, "and a supervisor-only block", r);
	r = probe('s', priv);
	check(r == 41, "but in supervisor mode it reads a private block", r);
	r = probe('r', glob);
	check(r == 42, "a global block: it reads", r);
	r = probe('w', glob);
	check(r == 99 && *glob == 99, "and writes", *glob);
	r = probe('r', rdbl);
	check(r == 43, "a readable block: it reads", r);
	r = probe('w', rdbl);
	check(r == SIGBUS << 8 && *rdbl == 43, "but cannot write", r);
	r = probe('r', (volatile long *)0x100000L);
	check(r == SIGBUS << 8, "the kernel's memory: SIGBUS", r);
	volatile long *scr = (volatile long *)xbios(X_LOGBASE);
	if (scr) {
		r = probe('r', scr);
		check(r >= 0 && r < 256, "the screen is everybody's", r);
	}
	/* A freed block's pages close. Three pages with a block kept after
	 * them, the last one probed: the child's environment may take the
	 * first page of the hole, and its TPA goes to the largest block. */
	volatile char *big = (volatile char *)Mxalloc(3 * 4096, MX_GLOBAL);
	void *fence = (void *)Malloc(100);
	big[2 * 4096] = 46;
	r = probe('r', (volatile long *)(big + 2 * 4096));
	check(r == 46, "a global block of three pages, read at its end", r);
	Mfree((void *)big);
	r = probe('r', (volatile long *)(big + 2 * 4096));
	check(r == SIGBUS << 8, "freed, it is nobody's", r);
	Mfree(fence);
	Mfree((void *)xpriv);
	Mfree((void *)priv);
	Mfree((void *)glob);
	Mfree((void *)rdbl);
	Mfree((void *)supv);

	printf("MEMTEST done: %d ok, %d failed\n", oks, fails);
	return fails ? 1 : 0;
}
