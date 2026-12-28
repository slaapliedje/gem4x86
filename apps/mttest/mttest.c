/* MTTEST.PRG: two GEM programs at once, for B5d (the AES multitasking under
 * MiNT). tests/desk.py starts it from the desktop. The parent starts a
 * second copy with shel_write ("CHILD <parent's id>"), which the AES runs
 * beside it as a process of its own:
 * - the child says hello with appl_write and waits for the parent's answer;
 * - then it computes, with no system calls at all, between two messages;
 *   the parent's evnt_multi timer keeps firing meanwhile, which only the
 *   timer switching processes can do;
 * - it ends with 42, and the AES sends the parent CH_EXIT.
 * Each step is reported on AUX. */
#include "tos.h"
#include "aes.h"

LONG bios(WORD fn, ...);                /* apps/lib/crt0.S */

#define HELLO   0x4000
#define ANSWER  0x4001
#define BUSY    0x4002
#define DONE    0x4003

static void report(const char *fmt, ...)
{
	char buf[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	for (const char *p = buf; *p; p++)
		bios(3, 1, (WORD)*p);           /* Bconout(AUX) */
}

static void send(short to, short what, short me, short arg)
{
	short m[8] = { what, me, 0, arg, 0, 0, 0, 0 };
	appl_write(to, 16, m);
}

static int child(short parent)
{
	short id = appl_init(), m[8];
	report("MTTEST child %d of %d\n", id, parent);
	if (id < 0)
		return 1;
	send(parent, HELLO, id, 0);
	do
		evnt_mesag(m);
	while (m[0] != ANSWER);
	report("MTTEST child got answer %d\n", m[3]);
	send(parent, BUSY, id, 0);
	/* about two seconds in QEMU; the compiler must not drop it */
	unsigned long x = 1;
	for (unsigned long i = 0; i < 400000000UL; i++)
		__asm__ volatile("" : "+r"(x) : "r"(i));
	send(parent, DONE, id, (short)(x & 1));
	appl_exit();
	return 42;
}

int main(int argc, char **argv)
{
	if (argc > 2 && !strcmp(argv[1], "CHILD"))
		return child((short)atol(argv[2]));

	short id = appl_init(), m[8], mx, my, mb, ks, kr, nc;
	char tail[32];
	report("MTTEST parent %d\n", id);
	if (id < 0)
		return 1;
	snprintf(tail + 1, sizeof tail - 1, "CHILD %d", id);
	tail[0] = (char)strlen(tail + 1);
	short r = shel_write(1, 1, 0, "C:\\MTTEST.PRG", tail);
	report("MTTEST shel_write %d\n", r);

	short hello = -1;
	int busy = 0, during = -1, code = -1000, kid = -1;
	for (int t = 0; t < 600 && code == -1000; t++) {       /* 30 s at most */
		short ev = evnt_multi(MU_MESAG | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0,
		                      0, 0, 0, 0, 0, m, 50, &mx, &my, &mb, &ks, &kr, &nc);
		if ((ev & MU_TIMER) && busy)
			busy++;
		if (!(ev & MU_MESAG))
			continue;
		switch (m[0]) {
		case HELLO:
			hello = m[1];
			report("MTTEST hello from %d\n", hello);
			send(hello, ANSWER, id, 77);
			break;
		case BUSY:
			busy = 1;
			break;
		case DONE:
			during = busy - 1;
			busy = 0;
			report("MTTEST the child computed: %s\n",
			       during >= 2 ? "timer events came meanwhile" : "no timer events meanwhile");
			break;
		case CH_EXIT:
			kid = m[3];
			code = m[4];
			report("MTTEST CH_EXIT %s, code %d\n", kid == hello ? "from the child" : "from another", code);
			break;
		}
	}
	appl_exit();
	report("MTTEST done\n");
	return 0;
}
