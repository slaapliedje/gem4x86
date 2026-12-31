/* How a game is started, see start.h. goggame-*.info says which settings are used; their part [autoexec] is a batch file:
 * drives are mounted there, and the first thing in it that is a program is the game. Paths there are as seen from DOSBox's
 * folder, one below the game's. */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "json.h"
#include "start.h"

#ifdef __linux__                        /* (its test) */
#define SEP '/'
#else
#define SEP '\\'
#endif

static char *slurp(const char *path)
{
	FILE *f = fopen(path, "rb");
	char *b;
	size_t n;
	if (!f) return NULL;
	b = malloc(65537);
	n = b ? fread(b, 1, 65536, f) : 0;
	fclose(f);
	if (b) b[n] = 0;
	return b;
}

static int is(const char *path, int folder)
{
	struct stat st;
	return !stat(path, &st) && (S_ISDIR(st.st_mode) != 0) == folder;
}

/* rel from a folder of the game, both without a \ at the end and "" for the game's own; never above that */
static void go(char *at, size_t size, const char *rel)
{
	char part[200];
	if (*rel == '\\' || *rel == '/') at[0] = 0;
	while (*rel) {
		size_t l = strcspn(rel, "\\/");
		if (l >= sizeof part) l = sizeof part - 1;
		memcpy(part, rel, l); part[l] = 0;
		rel += l;
		while (*rel == '\\' || *rel == '/') rel++;
		if (!strcmp(part, "..")) { char *e = strrchr(at, SEP); if (e) *e = 0; else at[0] = 0; }
		else if (part[0] && strcmp(part, ".")) {
			size_t n = strlen(at);
			snprintf(at + n, size - n, "%s%s", n ? (char[2]){ SEP, 0 } : "", part);
		}
	}
}

static char *word(char **p)             /* the next, perhaps in "" */
{
	char *s = *p + strspn(*p, " \t"), *e;
	if (*s == '"') { s++; e = strchr(s, '"'); } else e = s + strcspn(s, " \t");
	if (!e) e = s + strlen(s);
	*p = *e ? e + 1 : e;
	*e = 0;
	return s;
}

struct where { const char *dir; char at[200]; struct start *s; };

static int batch(struct where *w, char *text, int deep);

static int command(struct where *w, char *cmd, char *rest, int deep)
{
	static const char *const ext[] = { "", ".com", ".exe", ".bat", ".COM", ".EXE", ".BAT" };
	char rel[220], full[300], *e;
	if (cmd[0] && cmd[1] == ':') cmd += 2;
	snprintf(rel, sizeof rel, "%s", w->at);
	go(rel, sizeof rel, cmd);
	for (int i = 0; i < 7; i++) {
		int n = snprintf(full, sizeof full, "%s%s%s", w->dir, rel, ext[i]);
		if (n >= (int)sizeof full || !is(full, 0)) continue;
		e = strrchr(full, '.');
		if (e && !strcasecmp(e, ".bat")) {
			char *t = deep < 4 ? slurp(full) : NULL, *b = strrchr(rel, SEP);
			struct where in = *w;
			int r;
			if (b) { *b = 0; if (strpbrk(cmd, "\\/")) snprintf(in.at, sizeof in.at, "%s", w->at); }
			r = t && batch(&in, t, deep + 1);
			free(t);
			return r;
		}
		if (!e || (strcasecmp(e, ".exe") && strcasecmp(e, ".com"))) return 0;
		strcpy(w->s->prog, full);
		rest += strspn(rest, " \t");
		snprintf(w->s->args, sizeof w->s->args, "%s", rest);
		return 1;
	}
	return 0;
}

static int batch(struct where *w, char *text, int deep)
{
	static const char *const none[] = { "rem", "echo", "cls", "exit", "pause", "set", "if", "goto", "choice", "config", "keyb", "ver", "path", "prompt", "z", 0 };
	for (char *l = text, *next; l; l = next) {
		char *p, *c;
		int i;
		if ((next = strpbrk(l, "\r\n")) != NULL) *next++ = 0;
		p = l + strspn(l, " \t@");
		if (!*p || *p == '#' || *p == ':' || *p == ';') continue;
		if (deep == 0 && *p == '[') return 0;           /* the next part of the settings */
		c = word(&p);
		while (!strcasecmp(c, "call") || !strcasecmp(c, "loadfix") || !strcasecmp(c, "lh") || !strcasecmp(c, "loadhigh")) {
			c = word(&p);
			while (*c == '-') c = word(&p);
		}
		if (!*c || (c[1] == ':' && !c[2])) continue;    /* another drive */
		if (!strncasecmp(c, "cd", 2) && (!c[2] || c[2] == '\\' || c[2] == '.')) {
			char at[200], full[300];
			char *to = c[2] ? c + 2 : word(&p);
			snprintf(at, sizeof at, "%s", w->at);
			go(at, sizeof at, to);
			snprintf(full, sizeof full, "%s%s", w->dir, at);
			if (!at[0] || is(full, 1)) strcpy(w->at, at);
			continue;
		}
		if (!strcasecmp(c, "imgmount") || !strcasecmp(c, "mount")) {
			char *drive = word(&p), *what = word(&p), rel[220] = "", full[300];
			if (!strcasecmp(c, "mount")) {          /* the game's folder, or one in it */
				if (tolower((unsigned char)drive[0]) == 'c' && !strstr(p, "overlay")) {      /* (that is for saved games) */
					strcpy(w->at, "");
					go(w->at, sizeof w->at, !strncmp(what, "..", 2) ? what + 2 + (what[2] != 0) : what);
				}
				continue;
			}
			if (!strncmp(what, "..", 2)) what += 2 + (what[2] != 0);
			go(rel, sizeof rel, what);
			snprintf(full, sizeof full, "%s%s", w->dir, rel);
			if (!w->s->disc[0] && is(full, 0)) strcpy(w->s->disc, full);
			continue;
		}
		for (i = 0; none[i] && strcasecmp(c, none[i]); i++) ;
		if (none[i]) continue;
		if (command(w, c, p, deep)) return 1;
	}
	return 0;
}

static int settings(const char *dir, const char *file, struct start *s)
{
	char full[300], *t, *p;
	struct where w;
	int r = 0;
	snprintf(full, sizeof full, "%s%s", dir, file);
	if (!(t = slurp(full))) return 0;
	for (p = t; p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {        /* how fast the game wants it */
		char *q = p + strspn(p, " \t");
		if (*q == '[' && !strncasecmp(q, "[autoexec]", 10)) break;
		if (strncasecmp(q, "cycles", 6)) continue;
		q += 6; q += strspn(q, " \t");
		if (*q++ != '=') continue;
		if (!s->speed[0] || !strcasecmp(s->speed, "auto")) snprintf(s->speed, sizeof s->speed, "%.*s", (int)strcspn(q, "\r\n"), q + 0);
	}
	for (p = t; p && strncasecmp(p, "[autoexec]", 10); p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) ;
	memset(&w, 0, sizeof w);
	w.dir = dir; w.s = s;
	if (p && p[10 + strspn(p + 10, " \t\r\n")]) strcpy(s->conf, full);
	if (p) r = batch(&w, p + 10 + strcspn(p + 10, "\r\n"), 0);
	free(t);
	return r || s->conf[0];
}

int start_find(const char *dir, struct start *s)
{
	char d[300], file[16][100], *t;
	int n = 0;
	size_t l;
	DIR *o;
	struct dirent *e;
	memset(s, 0, sizeof *s);
	snprintf(d, sizeof d, "%s", dir);
	l = strlen(d);
	if (l > 1 && d[l - 1] == SEP && d[l - 2] != ':') d[l - 1] = 0;
	if (!(o = opendir(d))) return 0;
	while ((e = readdir(o)) != NULL && n < 16) {
		l = strlen(e->d_name);
		if (l < 100 && l > 5 && ((!strncasecmp(e->d_name, "goggame-", 8) && !strcasecmp(e->d_name + l - 5, ".info")) ||
		                         (!strncasecmp(e->d_name, "dosbox", 6) && !strcasecmp(e->d_name + l - 5, ".conf")))) strcpy(file[n++], e->d_name);
	}
	closedir(o);
	for (int i = 0; i < n; i++) {           /* what GOG starts first */
		char a[500], best[500] = "", full[420], work[200] = "", at[300];
		if (strncasecmp(file[i], "goggame", 7)) continue;
		snprintf(full, sizeof full, "%s%s", dir, file[i]);
		if (!(t = slurp(full))) continue;
		for (const char *k = js_first(js_get(js_start(t), "playTasks")); k; k = js_next(k))
			if (js_text(js_get(k, "arguments"), a, sizeof a) && strstr(a, "-conf") && (!best[0] || js_true(js_get(k, "isPrimary")))) {
				strcpy(best, a);
				work[0] = 0;
				js_text(js_get(k, "workingDir"), work, sizeof work);
			}
		free(t);
		int found = 0;
		struct start keep;
		for (size_t i_ = strlen(best) + 1; i_--; ) {            /* the last settings have the commands */
			char *p = best + i_;
			if (!strncmp(p, "-conf", 5)) {
				char *q = p + 5;
				at[0] = 0;
				go(at, sizeof at, work);
				snprintf(s->work, sizeof s->work, "%s%s", work[0] ? dir : "", at);
				go(at, sizeof at, word(&q));
				if (!found) found = settings(dir, at, s); else { struct start x = { .speed = "" }; memcpy(x.speed, s->speed, sizeof x.speed); settings(dir, at, &x); memcpy(s->speed, x.speed, sizeof s->speed); }
				if (found == 1) { keep = *s; found = 2; } else if (found) { char v[40]; strcpy(v, s->speed); *s = keep; strcpy(s->speed, v); }
				*p = 0;
			}
		}
		if (found) return 1;
	}
	s->work[0] = 0;
	for (int i = 0; i < n; i++)
		if (!strncasecmp(file[i], "dosbox", 6) && settings(dir, file[i], s)) return 1;
	return 0;
}

/* Ultima IX comes set to Direct3D, 1600 x 1200 and 32 bits. It has a driver for 3dfx cards of its own. Only where all is still as GOG
 * has it: who changed it knows why. A slow PC is spared the light that flickers and what else its OPTIONS.TXT advises, but not what
 * may hide things that the game needs. */
int start_suit(const char *dir, int slow)
{
	static const char *const line[][2] = {
		{ "Game Rasterizer=2", "Game Rasterizer=3" }, { "GameScreenWidth=1600", "GameScreenWidth=640" }, { "GameScreenHeight=1200", "GameScreenHeight=480" },
		{ "GameScreenDepth=32", "GameScreenDepth=16" },
		{ "Flicker=1", "Flicker=0" }, { "SkipFrames=0", "SkipFrames=3" }, { "MoveDelta=5", "MoveDelta=20" }, { "WaterShading=1", "WaterShading=0" },
		{ "TreeShadows=1", "TreeShadows=0" }, { "PoofOptimize=0", "PoofOptimize=3" } };
	char f[300], tmp[310], *t;
	FILE *o;
	int n = 0, ok;
	snprintf(f, sizeof f, "%su9.exe", dir);
	if (!(o = fopen(f, "r"))) return 0;
	fclose(o);
	snprintf(f, sizeof f, "%sOptions.ini", dir);
	snprintf(tmp, sizeof tmp, "%sOPTIONS.G4X", dir);
	if (!(t = slurp(f))) return 0;
	for (int go = 0; go < 2; go++) {                /* look first */
		if (go && (n != 4 || !(o = fopen(tmp, "wb")))) { free(t); return 0; }
		for (char *p = t; *p; ) {
			size_t l = strcspn(p, "\r\n"), e = l + strspn(p + l, "\r\n");
			const char *put = NULL;
			for (int i = 0; i < (slow ? 10 : 4); i++)
				if (strlen(line[i][0]) == l && !strncmp(p, line[i][0], l)) { put = line[i][1]; n += !go && i < 4; }
			if (go) {
				if (put) fputs(put, o); else fwrite(p, 1, l, o);
				fwrite(p + l, 1, e - l, o);
			}
			p += e;
		}
	}
	free(t);
	ok = !ferror(o);
	ok &= !fclose(o);
	return ok && !remove(f) && !rename(tmp, f);
}

int start_windows(const char *dir, struct start *s)
{
	char d[300], *t;
	size_t l;
	int r = 0;
	DIR *o;
	struct dirent *e;
	memset(s, 0, sizeof *s);
	snprintf(d, sizeof d, "%s", dir);
	l = strlen(d);
	if (l > 1 && d[l - 1] == SEP && d[l - 2] != ':') d[l - 1] = 0;
	if (!(o = opendir(d))) return 0;
	while (!r && (e = readdir(o)) != NULL) {
		char full[420], p[200];
		l = strlen(e->d_name);
		if (l > 100 || l < 6 || strncasecmp(e->d_name, "goggame-", 8) || strcasecmp(e->d_name + l - 5, ".info")) continue;
		snprintf(full, sizeof full, "%s%s", dir, e->d_name);
		if (!(t = slurp(full))) continue;
		for (const char *k = js_first(js_get(js_start(t), "playTasks")); k && !r; k = js_next(k)) {
			FILE *f;
			if (!js_true(js_get(k, "isPrimary")) || !js_text(js_get(k, "path"), p, sizeof p) || (l = strlen(p)) < 5 || strcasecmp(p + l - 4, ".exe")) continue;
			for (char *q = p; *q; q++) if (*q == '\\' || *q == '/') *q = SEP;
			if ((l > 9 && !strcasecmp(p + l - 10, "dosbox.exe")) || (l > 10 && !strcasecmp(p + l - 11, "scummvm.exe"))) continue;
			snprintf(s->prog, sizeof s->prog, "%s%s", dir, p);
			if (!(f = fopen(s->prog, "r"))) continue;
			fclose(f);
			js_text(js_get(k, "arguments"), s->args, sizeof s->args);
			r = 1;
		}
		free(t);
	}
	closedir(o);
	return r;
}

int start_net(struct start *s, int host)        /* GOG has them beside ..._single.conf */
{
	char f[300], *e;
	size_t l = strlen(s->conf);
	FILE *t;
	if (l < 12 || strcasecmp(s->conf + l - 12, "_single.conf")) return 0;
	strcpy(f, s->conf);
	e = f + l - 12;
	strcpy(e, host ? "_server.conf" : "_client.conf");
	if (!(t = fopen(f, "r"))) return 0;
	fclose(t);
	strcpy(s->conf, f);
	return 1;
}

/* Joystick keys for games whose keys we know (dos/pad.c reads them): what a stick's hat and its buttons from 5 on type. They say
 * hat and button, not which stick: the driver makes every stick into that. Written only if the game has no file yet; what
 * the player chooses in the game is kept. The keys are from the games' own reference cards. */
static const struct { long id; const char *keys; } known[] = {
	/* Wing Commander I and II: the hat looks around; target, missile, afterburner, leave, autopilot */
	{ 1207662643, "hat-up f1\r\nhat-left f2\r\nhat-right f3\r\nhat-down f4\r\nbutton-5 t\r\nbutton-6 enter\r\nbutton-7 tab\r\nbutton-8 esc\r\nbutton-9 a\r\n" },
	{ 1207662653, "hat-up f1\r\nhat-left f2\r\nhat-right f3\r\nhat-down f4\r\nbutton-5 t\r\nbutton-6 enter\r\nbutton-7 tab\r\nbutton-8 esc\r\nbutton-9 a\r\n" },
};

int start_keys(const char *dir, const struct start *s)
{
	const char *from = s->conf[0] ? s->conf : s->prog, *a = strrchr(from, '\\'), *b = strrchr(from, '/');
	char f[330];
	long id = 0;
	FILE *h;
	if (b > a) a = b;
	snprintf(f, sizeof f, "%sGOG.VER", dir);
	if (!a || !(h = fopen(f, "r"))) return 0;
	if (fscanf(h, "%ld", &id) != 1) id = 0;
	fclose(h);
	for (unsigned i = 0; i < sizeof known / sizeof *known; i++) {
		if (known[i].id != id) continue;
		snprintf(f, sizeof f, "%.*sGEM4X86.CFG", (int)(a + 1 - from), from);
		if ((h = fopen(f, "r")) != NULL) { fclose(h); return 0; }
		if (!(h = fopen(f, "wb"))) return 0;
		fputs("; gem4x86: the keys that the joystick's hat and buttons type\r\n", h);
		fputs(known[i].keys, h);
		fclose(h);
		return 1;
	}
	return 0;
}
