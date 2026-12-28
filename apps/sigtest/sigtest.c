/* SIGTEST.PRG: the B5b test (TEST.BAT runs it). Signals and handlers,
 * Talarm, Fselect, Pmsg and Psemaphore, with copies of itself started by
 * Pexec 100 as the other side. Every check prints "SIGTEST ok ..." or
 * "SIGTEST FAIL ..."; the last line counts them. */
#include "tos.h"

#define SIGTERM 15
#define SIGALRM 14
#define SIGKILL 9
#define SIGCHLD 20
#define SIGUSR1 29
#define BOX(a, b, c, d) ((LONG)(a) << 24 | (LONG)(b) << 16 | (LONG)(c) << 8 | (d))

typedef struct { LONG l1, l2; WORD pid; } PMSG;

static int fails, oks;
static volatile int usr1, usr1arg, alrm, term, chld;

static void check(int ok, const char *what, long got)
{
	printf("SIGTEST %s %s (%ld)\n", ok ? "ok" : "FAIL", what, got);
	if (ok)
		oks++;
	else
		fails++;
}

static void on_usr1(long sig) { usr1++; usr1arg = (int)sig; }
static void on_alrm(long sig) { (void)sig; alrm++; }
static void on_term(long sig) { (void)sig; term++; }
static void on_chld(long sig) { (void)sig; chld++; }

static long start(const char *tail)
{
	char t[128];
	t[0] = (char)strlen(tail);
	strcpy(t + 1, tail);
	return Pexec(100, "C:\\SIGTEST.PRG", t, NULL);
}

/* ---- the children ---- */

static int c_pause(void)
{
	for (;;)
		Pause();
}

static int c_term(void)
{
	PMSG m = { 1234, 0, 0 };
	Psignal(SIGTERM, on_term);
	Pmsg(1, BOX('S','I','G','T'), &m);      /* tell the parent we are ready */
	while (!term)
		Pause();
	return 33;
}

static int c_echo(void)
{
	PMSG m, r;
	if (Pmsg(0, BOX('E','C','H','O'), &m))
		return 1;
	r.l1 = m.l1 + 1;
	r.l2 = 0;
	return Pmsg(0x8001, (LONG)(0xFFFF0000UL | (UWORD)m.pid), &r) ? 2 : 0;
}

static int c_sem(void)
{
	PMSG m = { 0, 0, 0 };
	long now = Psemaphore(2, BOX('S','E','M','A'), 0);
	m.l1 = now;
	Pmsg(1, BOX('S','E','M','1'), &m);      /* report the try, then wait */
	long r = Psemaphore(2, BOX('S','E','M','A'), -1);
	return r == 0 ? 44 : 45;                /* ends owning it: released */
}

static volatile unsigned long sink;
static int c_spin(void)                 /* busy; the hosted build does not preempt, */
{                                       /* so it gives the CPU up now and then */
	for (;;)
		if (!(++sink & 0xfffff))
			Syield();
}

int main(int argc, char **argv)
{
	if (argc == 2) {
		if (!strcmp(argv[1], "pause")) return c_pause();
		if (!strcmp(argv[1], "term"))  return c_term();
		if (!strcmp(argv[1], "echo"))  return c_echo();
		if (!strcmp(argv[1], "sem"))   return c_sem();
		if (!strcmp(argv[1], "spin"))  return c_spin();
		return 99;
	}

	long r, pid, w;
	PMSG m;

	/* Psignal */
	check(Psignal(SIGKILL, on_usr1) == -36, "SIGKILL cannot be caught", Psignal(SIGKILL, on_usr1));
	check(Psignal(0, on_usr1) == -64, "signal 0 is out of range", Psignal(0, on_usr1));
	r = Psignal(SIGUSR1, on_usr1);
	check(r == 0, "Psignal returns the old handler (SIG_DFL)", r);
	check(Psignal(SIGCHLD, on_chld) == 0, "SIGCHLD handler", 0);

	/* a handler runs as the call that raised it returns */
	r = Pkill(Pgetpid(), SIGUSR1);
	check(usr1 == 1 && usr1arg == SIGUSR1 && r == 0, "handler ran once with its signal number", usr1arg);

	/* masked: pending until unmasked; the unmasking call keeps its value */
	Psigblock(1UL << SIGUSR1);
	Pkill(Pgetpid(), SIGUSR1);
	check(usr1 == 1, "masked signal waits", usr1);
	check(Psigpending() == (1L << SIGUSR1), "Psigpending shows it", Psigpending());
	r = Psigsetmask(0);
	check(usr1 == 2 && r == (1L << SIGUSR1), "unmasking delivers it; Psigsetmask still returns the old mask", r);

	/* Talarm and Pause */
	Psignal(SIGALRM, on_alrm);
	check(Talarm(1) == 0, "Talarm(1)", 0);
	check(Talarm(-1) == 1, "Talarm(-1) reports 1 s left", Talarm(-1));
	r = Pause();
	check(alrm == 1 && r == 0, "Pause ends with the alarm's handler", alrm);

	/* Fselect: a timeout, and a signal ending a wait with no limit */
	r = Fselect(100, NULL, NULL, NULL);
	check(r == 0, "Fselect(100 ms) times out with 0", r);
	LONG wr = 0x6;
	r = Fselect(100, NULL, &wr, NULL);
	check(r == 2 && wr == 0x6, "Fselect: handles are ready to write", r);
	Talarm(1);
	r = Fselect(0, NULL, NULL, NULL);
	check(alrm == 2 && r == 0, "a signal ends Fselect(0)", alrm);

	/* default action ends a child: Pkill SIGTERM, then SIGKILL of a busy one */
	pid = start("pause");
	Pkill(pid, SIGTERM);
	w = Pwait3(0, NULL);
	check(w == (pid << 16 | 0xF00), "SIGTERM ends a child: exit code 0x0F00", w & 0xffff);
	pid = start("spin");
	Fselect(50, NULL, NULL, NULL);
	Pkill(pid, SIGKILL);
	w = Pwait3(0, NULL);
	check(w == (pid << 16 | 0x900), "SIGKILL ends a busy child: 0x0900", w & 0xffff);

	/* a child that catches SIGTERM; Pmsg tells us when it is ready */
	pid = start("term");
	r = Pmsg(0, BOX('S','I','G','T'), &m);
	check(r == 0 && m.l1 == 1234 && m.pid == pid, "Pmsg read: the writer's message and pid", m.pid);
	Pkill(pid, SIGTERM);
	w = Pwait3(0, NULL);
	check(w == (pid << 16 | 33), "the child's SIGTERM handler ran; it ended with 33", w & 0xffff);

	/* Pmsg mode 2: write, then the reply on 0xFFFF0000 | pid */
	check(Pmsg(0x8000, BOX('N','O','N','E'), &m) == -1, "Pmsg without waiting: -1 when nobody writes", -1);
	pid = start("echo");
	m.l1 = 41;
	m.l2 = 0;
	r = Pmsg(2, BOX('E','C','H','O'), &m);
	check(r == 0 && m.l1 == 42 && m.pid == pid, "Pmsg mode 2 gets the reply", m.l1);
	w = Pwait3(0, NULL);
	check((w & 0xffff) == 0, "echo child ended with 0", w & 0xffff);

	/* Psemaphore */
	LONG sema = BOX('S','E','M','A');
	check(Psemaphore(0, sema, 0) == 0, "Psemaphore create", 0);
	check(Psemaphore(0, sema, 0) == -36, "create twice: EACCDN", 0);
	check(Psemaphore(2, sema, 0) == -1, "locking one we own: -1", 0);
	pid = start("sem");
	r = Pmsg(0, BOX('S','E','M','1'), &m);
	check(r == 0 && m.l1 == -36, "the child's lock with timeout 0 fails: EACCDN", m.l1);
	Fselect(50, NULL, NULL, NULL);
	check(Psemaphore(3, sema, 0) == 0, "unlock", 0);
	w = Pwait3(0, NULL);
	check((w & 0xffff) == 44, "the waiting child got it and ended with 44", w & 0xffff);
	check(Psemaphore(2, sema, 100) == 0, "its end released it: we lock it again", 0);
	check(Psemaphore(1, sema, 0) == 0, "destroy", 0);
	check(Psemaphore(2, sema, 0) == -64, "locking a destroyed one: ERANGE", 0);

	/* five children ended; the parent heard each through SIGCHLD */
	check(chld == 5, "SIGCHLD for every child", chld);
	check(Pwait3(1, NULL) == -33, "no more children", -33);

	printf("SIGTEST done: %d ok, %d failed\n", oks, fails);
	return fails ? 1 : 0;
}
