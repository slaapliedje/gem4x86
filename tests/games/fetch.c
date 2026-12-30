/* The fetching part of GAMES.APP (apps/games/gog.c) on a Linux PC, for tests with one's own games:
 *   fetch signin KEYDIR/ IP PORT       prints the page for a phone, waits for it and signs in
 *   fetch list KEYDIR/                 the library
 *   fetch get KEYDIR/ DIR/ ID          one game, into DIR/ID/ */
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../apps/games/gog.h"
#include "../../apps/games/signin.h"
static int tell(long a, long b, const char *w) { (void)a; (void)b; (void)w; return 0; }
static int bad(void) { fprintf(stderr, "%s\n", gog_error()); return 1; }
int main(int c, char **v)
{
	if (c < 3 || gog_init(v[2])) return bad();
	umask(022);
	if (!strcmp(v[1], "signin") && c == 5) {
		struct signin s;
		int e = si_open(&s, inet_addr(v[3]), atoi(v[4]));
		if (e) { fprintf(stderr, "error %d\n", e); return 1; }
		printf("%s\n", s.url); fflush(stdout);
		for (long i = 0; i < 360000 && s.state != SI_DONE; i++) { si_poll(&s); usleep(20000); }    /* two hours */
		if (s.state != SI_DONE) { printf("nobody came\n"); return 1; }
		if (gog_code(s.code)) return bad();
		si_close(&s); gog_end();
		printf("signed in\n");
		return 0;
	}
	if (!strcmp(v[1], "list")) {
		struct game *g = NULL; int n = 0, pages = 1;
		for (int p = 1; p <= pages; p++) if (gog_page(p, &g, &n, &pages)) return bad();
		for (int i = 0; i < n; i++) printf("%s\t%s\n", g[i].id, g[i].title);
		return 0;
	}
	if (!strcmp(v[1], "get") && c == 5) {
		struct game g; char d[400];
		memset(&g, 0, sizeof g);
		snprintf(g.id, sizeof g.id, "%s", v[4]); snprintf(d, sizeof d, "%s%s/", v[3], v[4]);
		return gog_fetch(&g, d, tell) ? bad() : (gog_end(), 0);
	}
	return 2;
}
