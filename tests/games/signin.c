/* apps/games/signin.c on this PC: signin PORT: prints the address, then the code */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include "../../apps/games/signin.h"
int main(int c, char **v)
{
	struct signin s; char b[600]; int e; long i;
	static const struct { const char *in, *out; } t[] = {
		{ "https://embed.gog.com/on_login_success?origin=client&code=abcdefghijklmnopqrstuvwxyz_-0", "abcdefghijklmnopqrstuvwxyz_-0" },
		{ "https://x/?code=ABCDEFGHIJKLMNOPQRSTUV&x=1", "ABCDEFGHIJKLMNOPQRSTUV" }, { "  ABCDEFGHIJKLMNOPQRSTUV\n", "ABCDEFGHIJKLMNOPQRSTUV" },
		{ "https://login.gog.com/login?client_id=46899977096215655", 0 }, { "https://x/?zipcode=ABCDEFGHIJKLMNOPQRSTUV", 0 }, { "", 0 },
		{ "ABCDEFGHIJKLMNOPQRSTUVW and more words", 0 }, { "code=short", 0 } };
	for (e = 0; e < (int)(sizeof t / sizeof *t); e++)
		if (si_code(t[e].in, b, sizeof b) != (t[e].out != 0) || (t[e].out && strcmp(b, t[e].out))) { printf("code %d\n", e); return 1; }
	if ((e = si_open(&s, inet_addr("127.0.0.1"), atoi(v[c - 1])))) { printf("error %d\n", e); return 1; }
	printf("%s\n", s.url); fflush(stdout);
	for (i = 0; i < 1500 && s.state != SI_DONE; i++) { si_poll(&s); usleep(10000); }
	printf("%d %s\n", s.state, s.code); si_close(&s); return 0;
}
