/* Which games suit a PC. The shops' own "system requirements" are those of the emulator the game comes with
 * (a game of 1980: Windows 10, 1.8 GHz), so what counts here is the year a game is from: it was made for the
 * PCs of its time. What somebody tried counts more. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "match.h"

/* up to this year a game wants at most so much (MHz as a Pentium's) */
struct need { int year, mhz, mb; };
static const struct need dos[] = {
	{ 1989, 5, 2 }, { 1992, 12, 4 }, { 1993, 20, 4 }, { 1994, 35, 8 }, { 1995, 50, 8 }, { 1996, 90, 16 }, { 1997, 133, 16 },
	{ 9999, 200, 32 }
};
static const struct need win[] = {
	{ 1996, 75, 16 }, { 1997, 133, 16 }, { 1998, 166, 32 }, { 1999, 233, 64 }, { 2000, 300, 64 }, { 2001, 450, 128 },
	{ 2002, 700, 128 }, { 9999, 0, 0 }
};
#define WIN_FIRST 1995                  /* a Windows program of a game from before is a later remake */
#define WIN_LAST  2002                  /* later ones want more of Windows than there is */
#define WIN_BIG   10000                 /* MB: no game of those years was that large, with all its films */

static int power(const struct pc *p)    /* in a Pentium's MHz */
{
	int f = p->family;
	int mhz = p->mhz ? p->mhz : f <= 3 ? 33 : f == 4 ? 66 : 100;
	return f <= 3 ? mhz * 3 / 10 : f == 4 ? mhz * 11 / 20 : f == 5 ? mhz : mhz + mhz / 4;
}

static void no(struct game *g, const char *s)
{
	g->group = G_NOT;
	snprintf(g->why, sizeof g->why, "%s", s);
}

static int title_year(const char *t, int year)  /* "X-Wing (1998)", listed with the year of the first X-Wing */
{
	const char *p = strrchr(t, '(');
	int y = p && p[1] && strspn(p + 1, "0123456789") == 4 && p[5] == ')' ? atoi(p + 1) : 0;
	return y > 1975 && y < 2100 ? y : year;
}

void match_judge(const struct pc *pc, struct game *g)
{
	int windows = g->kind == 'W' || g->kind == 'G' || g->kind == 'P';
	const struct need *n = windows ? win : dos;
	int year = title_year(g->title, g->year);
	g->group = windows ? G_TRY : G_LIKELY;          /* DOS games are a safer bet */
	if (!g->tried)
		g->why[0] = 0;
	if (g->tried == 'n') {
		g->group = G_NOT;
		if (!g->why[0]) no(g, "tried: doesn't work yet");
		return;
	}
	if (g->tried) {
		g->group = G_TESTED;
		if (!g->why[0] && g->tried == 's') strcpy(g->why, "slow");
		return;
	}
	if (g->kind == '-') { no(g, "not looked up yet"); return; }
	if (g->kind == 'N') { no(g, "a later remake"); return; }
	if (g->kind != 'D' && g->kind != 'S' && !windows) { no(g, "not known what it needs"); return; }
	if (!g->year) { no(g, "not known how old it is"); return; }
	if (windows) {
		if (year < WIN_FIRST) { no(g, "a later remake"); return; }
		if (year > WIN_LAST) { no(g, "needs a later Windows"); return; }
		if (g->mb > WIN_BIG) { no(g, "too large to be the old game"); return; }
	}
	while (year > n->year)
		n++;
	if (pc->mb && pc->mb < n->mb) {
		snprintf(g->why, sizeof g->why, "needs %d MB of memory", n->mb);
		g->group = G_NOT;
	} else if (power(pc) * 5 < n->mhz * 4)          /* a fifth less is still near enough */
		no(g, "needs a faster processor");
	else if (g->kind == 'S')
		strcpy(g->why, "if the old files are there");
	else if (g->kind == 'G')
		strcpy(g->why, pc->fx ? "made for your 3dfx card" : "wants a 3dfx card");
	else if (g->kind == 'P')
		strcpy(g->why, "patched for new Windows");
}

static char *field(char **p)
{
	char *s = *p, *e;
	if (!s) return "";
	if ((e = strchr(s, '\t')) != NULL) { *e = 0; *p = e + 1; } else *p = NULL;
	return s;
}

static char *clean(char *l)             /* no line end; NULL: nothing in it */
{
	l[strcspn(l, "\r\n")] = 0;
	return !l[0] || l[0] == '#' ? NULL : l;
}

int match_line(struct game *g, char *line)
{
	char *p = clean(line), *t;
	if (!p) return 0;
	memset(g, 0, sizeof *g);
	snprintf(g->id, sizeof g->id, "%s", field(&p));
	g->year = atoi(field(&p));
	g->kind = *field(&p);
	g->mb = atol(field(&p));
	t = field(&p);
	snprintf(g->title, sizeof g->title, "%s", t);
	return g->id[0] && g->title[0];
}

int match_tried(struct game *g, int n, char *line)
{
	char *p = clean(line), *id, *how, *why;
	int k = 0;
	if (!p) return 0;
	id = field(&p); how = field(&p); why = field(&p);
	if (*how != 'y' && *how != 's' && *how != 'n') return 0;
	for (int i = 0; i < n; i++)
		if (!strcmp(g[i].id, id)) {
			g[i].tried = *how;
			snprintf(g[i].why, sizeof g[i].why, "%s", why);
			k++;
		}
	return k;
}

void match_pc(const struct pc *pc, char *s, int size)
{
	char m[24] = "";
	if (pc->mhz) snprintf(m, sizeof m, ", %d MHz", pc->mhz);
	snprintf(s, (size_t)size, "%s%s, %d MB%s", pc->name[0] ? pc->name : pc->family <= 3 ? "386" : pc->family == 4 ? "486" : "Pentium class",
	         m, pc->mb, pc->fx ? ", 3dfx" : "");
}
