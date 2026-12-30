/* PLAY.APP: starts the game in E:\G\ as GAMES.APP would (apps/games/start.c), and says so in the log: tests/games/run.py */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include <gem.h>
#include "../../apps/games/start.h"
#include "../../include/tos/cdimage.h"
extern long __x86_trap14(long op, ...);
static void say(const char *s) { __x86_trap14(0x5612, s); }
int main(void)
{
	static struct start s;
	static char tail[130], d[300], l[700];
	char *p;
	appl_init();
	if (!start_find("E:\\G\\", &s)) { say("PLAY: no start"); appl_exit(); return 1; }
	snprintf(l, sizeof l, "PLAY: %s | %s | %s", s.prog, s.args, s.disc); say(l);
	if (s.conf[0]) { strcpy(s.prog, s.conf); snprintf(s.args, sizeof s.args, "%s%s%s", s.work, s.speed[0] ? "|" : "", s.speed); { FILE *f = fopen("E:\\G\\NET.TXT", "r"); char n[60]; if (f) { if (fgets(n, sizeof n, f)) { n[strcspn(n, "\r\n")] = 0; if (!s.speed[0]) strcat(s.args, "|"); strcat(s.args, "|"); strcat(s.args, n); } fclose(f); } } say(s.conf); say(s.args); }
	else if (s.disc[0]) { snprintf(l, sizeof l, "PLAY: disc %ld", __x86_trap14(X_CDIMAGE, 1L, s.disc)); say(l); }
	strcpy(d, s.prog); p = strrchr(d, '\\'); if (p) p[p == d + 2] = 0;
	Dsetdrv(d[0] - 'A'); Dsetpath(d + 2);
	strcpy(tail + 1, s.args); tail[0] = (char)strlen(tail + 1);
	snprintf(l, sizeof l, "PLAY: started %d", shel_write(1, 0, 0, s.prog, tail)); say(l);
	evnt_timer(600000); appl_exit();
	return 0;
}
