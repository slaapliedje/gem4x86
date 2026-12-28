/* HELLO.PRG: the first x86 program on gem4x86. Prints its basepage and
 * arguments, reads a file, borrows some memory and exits with 42. */
#include "tos.h"

static char bss_buf[4096];              /* must arrive zeroed */
static const char *const greeting = "Hello from an x86 PRG";   /* a fixup in data */

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "exit"))     /* HELLO exit N: Pterm(N) */
		Pterm((WORD)atol(argv[2]));
	printf("%s! basepage %08lx, text %lu data %lu bss %lu\n", greeting,
	       (ULONG)_base, _base->p_tlen, _base->p_dlen, _base->p_blen);
	printf("%d argument(s):", argc - 1);
	for (int i = 1; i < argc; i++)
		printf(" [%s]", argv[i]);
	printf("\n");

	for (size_t i = 0; i < sizeof bss_buf; i++)
		if (bss_buf[i]) {
			printf("BSS not cleared\n");
			return 1;
		}

	LONG h = Fopen("C:\\HELLO.TXT", 0);
	if (h >= 0) {
		char buf[64];
		LONG n = Fread(h, sizeof buf - 1, buf);
		Fclose(h);
		buf[n > 0 ? n : 0] = 0;
		printf("HELLO.TXT says: %s", buf);
	}

	LONG p = Malloc(100000);
	printf("Malloc(100000) = %08lx, Mfree = %ld\n", (ULONG)p, Mfree((void *)p));
	return 42;
}
