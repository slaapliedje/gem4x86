/* the judgements of apps/games/match.c, on this PC: tests/games.sh */
#include <stdio.h>
#include <string.h>
#include "../../apps/games/match.h"
static int bad;
static void is(const struct pc *pc, const char *what, const char *line, const char *tried, int group, const char *why)
{
	struct game g; char l[200], t[200];
	snprintf(l, sizeof l, "%s", line);
	if (!match_line(&g, l)) { printf("FAIL %s: not read\n", what); bad = 1; return; }
	if (tried) { snprintf(t, sizeof t, "%s", tried); match_tried(&g, 1, t); }
	match_judge(pc, &g);
	if (g.group != group || (why && strcmp(why, g.why))) { printf("FAIL %s: group %d, \"%s\"\n", what, g.group, g.why); bad = 1; }
}
int main(void)
{
	struct pc k6 = { 5, 400, 256, 1, "K6-2" }, dx = { 4, 66, 8, 0, "" }, sx = { 3, 16, 4, 0, "" }, now = { 6, 3000, 256, 0, "" };
	is(&k6, "an old DOS game", "1\t1990\tD\t6\tA", 0, G_LIKELY, "");
	is(&sx, "the same on a 386", "1\t1989\tD\t6\tA", 0, G_LIKELY, "");
	is(&sx, "1994 on a 386", "1\t1994\tD\t6\tA", 0, G_NOT, "needs 8 MB of memory");
	is(&dx, "1994 on a 486", "1\t1994\tD\t6\tA", 0, G_LIKELY, "");
	is(&dx, "1997 on a 486", "1\t1997\tD\t6\tA", 0, G_NOT, "needs 16 MB of memory");
	is(&k6, "Windows, 1999", "1\t1999\tW\t600\tA", 0, G_TRY, "");
	is(&k6, "Windows, 2002", "1\t2002\tW\t600\tA", 0, G_NOT, "needs a faster processor");
	is(&now, "the same on a new PC", "1\t2002\tW\t600\tA\r\n", 0, G_TRY, "");
	is(&now, "Windows, 2020", "1\t2020\tW\t600\tA", 0, G_NOT, "needs a later Windows");
	is(&now, "87 GB", "1\t2001\tW\t86912\tA", 0, G_NOT, "too large to be the old game");
	is(&k6, "a year in the title", "1\t1994\tW\t218\tA (1998)", 0, G_TRY, "");
	is(&k6, "a word in the title", "1\t1994\tW\t218\tA (Game)", 0, G_NOT, "a later remake");
	is(&k6, "many films", "1\t1996\tW\t6566\tA", 0, G_TRY, "");
	is(&k6, "a remake", "1\t1989\tW\t14\tA", 0, G_NOT, "a later remake");
	is(&k6, "tried", "1\t2002\tW\t600\tA", "1\ty\tin 800x600", G_TESTED, "in 800x600");
	is(&k6, "tried in vain", "1\t1990\tD\t6\tA", "1\tn\t", G_NOT, "tried: doesn't work yet");
	is(&k6, "another one tried", "1\t1990\tD\t6\tA", "2\tn\t", G_LIKELY, "");
	is(&k6, "a Glide game", "1\t1998\tG\t600\tA", 0, G_TRY, "made for your 3dfx card");
	is(&now, "without the card", "1\t1998\tG\t600\tA", 0, G_TRY, "wants a 3dfx card");
	is(&k6, "a new program", "1\t1998\tN\t97\tA", 0, G_NOT, "a later remake");
	is(&k6, "nothing known", "1\t0\t?\t0\tA", 0, G_NOT, "not known what it needs");
	return bad;
}
