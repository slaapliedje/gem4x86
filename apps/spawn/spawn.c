/* SPAWN.PRG: the B5a test (TEST.BAT runs it). Without arguments it starts
 * two copies of itself with Pexec 100, each printing numbered lines with a
 * busy loop between them and no system call in the loop, then collects
 * both with Pwait3. The children's lines can only interleave if the timer
 * preempts them. "SPAWN child X N CODE" is one of the children. */
#include "tos.h"

/* Registers only: a store each pass lands, for one copy or the other, in
 * the page holding this code, and QEMU then retranslates it every time
 * (one child ran 13 times slower than the other). */
static void spin(void)
{
	unsigned long x = 0;
	for (unsigned long i = 0; i < 120000000; i++)
		__asm__ volatile("" : "+r"(x) : "r"(i));
}

static int child(const char *name, int n, int code)
{
	printf("SPAWN %s pid %ld ppid %ld\n", name, (long)Pgetpid(), (long)Pgetppid());
	for (int i = 1; i <= n; i++) {
		spin();
		printf("SPAWN %s%d\n", name, i);
	}
	return code;
}

static long start(const char *tail)
{
	char t[128];
	t[0] = (char)strlen(tail);
	strcpy(t + 1, tail);
	return Pexec(100, "C:\\SPAWN.PRG", t, NULL);
}

int main(int argc, char **argv)
{
	if (argc == 5 && !strcmp(argv[1], "child"))
		return child(argv[2], (int)atol(argv[3]), (int)atol(argv[4]));

	long a = start("child A 6 11"), b = start("child B 6 22");
	printf("SPAWN started %ld %ld, I am %ld\n", a, b, (long)Pgetpid());
	if (a <= 0 || b <= 0)
		return 1;
	long w1 = Pwait3(0, NULL), w2 = Pwait3(0, NULL), w3 = Pwait3(1, NULL);
	for (long w = w1, i = 0; i < 2; w = w2, i++)
		printf("SPAWN child %ld ended with %ld\n", (w >> 16) & 0xffff, w & 0xffff);
	printf("SPAWN no more children: %ld\n", w3);
	return 0;
}
