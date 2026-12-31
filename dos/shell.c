/* What COMMAND.COM would do with a batch file, and DOSBox with the part [autoexec] of its settings: line by line until a
 * program is to be run; shell_more() goes on when that has ended. Of DOSBox's own commands mount and imgmount are known:
 * paths there are as seen from the game's folder, or from one below it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <osbind.h>
#include <mintbind.h>
#include "rundos.h"
#include "drives.h"
#include <tos/cdimage.h>

#define DEEP 8
static struct { char *text, *at, *args; } file[DEEP];
static int nfile, echo_on = 1, conf;
static char base[200];                  /* the folder their paths start from, GEMDOS's */
static int exact;                       /* it was said; else it is the settings' own, or one below it */
u32 shell_level;                        /* ERRORLEVEL */
int shell_on, shell_quiet;              /* it is in charge; it said "exit": nothing more to read on the screen */

static void say(const char *s)          /* with ANSI.SYS's colours: ESC [ 1;33m */
{
	static u32 colour = 7;
	for (; *s; s++) {
		if (*s == 27 && s[1] == '[') {
			static const u8 pc[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
			u32 v = 0;
			for (s += 2; *s && (strchr("0123456789;?", *s)); s++) {
				if (*s >= '0' && *s <= '9') v = v * 10 + (u32)(*s - '0');
				if (s[1] != ';' && s[1] != 'm') continue;
				if (*s == ';') { v = 0; continue; }
				if (v == 0) colour = 7;
				else if (v == 1) colour |= 8;
				else if (v == 7) colour = 0x70;
				else if (v >= 30 && v < 38) colour = (colour & 0xF8) | pc[v - 30];
				else if (v >= 40 && v < 48) colour = (colour & 0x0F) | (u32)pc[v - 40] << 4;
				v = 0;
			}
			if (*s == 'm' && s[-1] == '[') colour = 7;
			if (*s == 'J') call_bios(3, 0, 0, 0);
			if (!*s) return;
			continue;
		}
		if (*s == '\n') tty('\r');
		else if (colour != 7 && (u8)*s >= ' ') call_bios(0x0900u | (u8)*s, colour, 1, 0);        /* the place gets the colour, then the letter */
		tty((u8)*s);
	}
}

/* ---- the environment: in the shell's own block, so that programs get it ---- */
static char *env_find(const char *name, size_t l)
{
	for (char *e = dos_env(); *e; e += strlen(e) + 1)
		if (!strncasecmp(e, name, l) && e[l] == '=') return e;
	return NULL;
}

static void env_set(const char *name, const char *v)
{
	char *e = env_find(name, strlen(name)), *z;
	if (e) {
		size_t l = strlen(e) + 1;
		for (z = e; *z || z[1]; z++) ;
		memmove(e, e + l, (size_t)(z + 2 - (e + l)));
	}
	if (!*v) return;
	for (z = dos_env(); *z; z += strlen(z) + 1) ;
	if ((size_t)(z - dos_env()) + strlen(name) + strlen(v) + 4 > dos_env_size()) { say("Out of environment space\n"); return; }
	for (; *name; name++) *z++ = (char)toupper((unsigned char)*name);
	z += sprintf(z, "=%s", v);
	z[1] = 0;
}

/* ---- waiting for a key: no program is there to take the interrupt ---- */
static int key(u32 ticks)               /* its sign, 0 for others; -1: the time is over */
{
	static const char row[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
	u32 t0 = hz200();
	for (;;) {
		long k = __x86_trap14((long)X_VMINPUT, 2L, 0L);
		if (k >= 0 && bios_ends((int)k)) {
			shell_quiet = 1;
			quit(255);
		}
		if (k > 0 && k < 0x80) return k < (long)sizeof row ? row[k] : 0;
		if (ticks && hz200() - t0 > ticks) return -1;
		screen_draw();
		nap();
	}
}

/* ---- a line's words ---- */
static char *word(char **p)
{
	char *s = *p + strspn(*p, " \t,;="), *e;
	if (*s == '"') { s++; e = strchr(s, '"'); } else e = s + strcspn(s, " \t,;=");
	if (!e) e = s + strlen(s);
	*p = *e ? e + 1 : e;
	*e = 0;
	return s;
}

static void expand(char *o, size_t size, const char *s) /* %1 and %NAME% */
{
	size_t n = 0;
	const char *a = nfile ? file[nfile - 1].args : "";
	while (*s && n < size - 1) {
		const char *e;
		if (*s != '%' || conf == nfile) { o[n++] = *s++; continue; }
		if (s[1] == '%') { o[n++] = '%'; s += 2; continue; }
		if (s[1] >= '0' && s[1] <= '9') {
			const char *q = a;
			for (int i = '0'; ; i++) {
				size_t l;
				q += strspn(q, " \t");
				l = strcspn(q, " \t");
				if (i == s[1] || !l) { if (i == s[1]) while (l-- && n < size - 1) o[n++] = *q++; break; }
				q += l;
			}
			s += 2;
			continue;
		}
		if ((e = strchr(s + 1, '%')) != NULL) {
			const char *v = env_find(s + 1, (size_t)(e - s - 1));
			if (v) for (v += e - s; *v && n < size - 1; v++) o[n++] = *v;
			s = e + 1;
		} else
			s++;
	}
	o[n] = 0;
}

static char *slurp(const char *name)
{
	long h = Fopen(name, 0), l;
	char *b;
	if (h < 0) return NULL;
	l = Fseek(0, (short)h, 2);
	(void)Fseek(0, (short)h, 0);
	if (l > 65535) l = 65535;
	b = malloc((size_t)l + 1);
	if (b) { l = Fread((short)h, l, b); b[l > 0 ? l : 0] = 0; if (strchr(b, 26)) *strchr(b, 26) = 0; }
	(void)Fclose((short)h);
	return b;
}

static void leave(void) { nfile--; free(file[nfile].text); free(file[nfile].args); }

static int enter(const char *name, const char *args)    /* a batch file */
{
	char *t = nfile < DEEP ? slurp(name) : NULL;
	size_t l = strlen(name) + strlen(args) + 2;
	if (!t) return 0;
	file[nfile].text = file[nfile].at = t;
	if ((file[nfile].args = malloc(l)) != NULL) snprintf(file[nfile].args, l, "%s %s", name, args);
	else { free(t); return 0; }
	nfile++;
	return 1;
}

/* ---- files ---- */
static int there(const char *p)         /* 1 a file, 2 a folder; with * any */
{
	_DTA d, *old = Fgetdta();
	long r;
	size_t l = strlen(p);
	if (l > 4 && !strcasecmp(p + l - 4, "\\nul")) { char b[200]; snprintf(b, sizeof b, "%.*s", (int)(l - 4), p); return there(b) == 2 ? 1 : 0; }
	if (!strpbrk(p, "*?")) { r = Fattrib(p, 0, 0); return r < 0 ? 0 : r & 16 ? 2 : 1; }
	Fsetdta(&d);
	r = Fsfirst(p, 0);
	Fsetdta(old);
	return r == 0;
}

static int copy1(const char *a, const char *b)
{
	static char buf[8192];
	long h = Fopen(a, 0), o, n;
	if (h < 0) return 0;
	if ((o = Fcreate(b, 0)) < 0) { (void)Fclose((short)h); return 0; }
	while ((n = Fread((short)h, sizeof buf, buf)) > 0)
		if (Fwrite((short)o, n, buf) != n) { n = -1; break; }
	(void)Fclose((short)h);
	return Fclose((short)o) >= 0 && n >= 0;
}

static void each(char *what, const char *to)    /* copy (to) or delete what may have * in it */
{
	_DTA d, *old = Fgetdta();
	char a[200], b[400], *s;
	int dir = to && there(to) == 2, n = 0;
	static char names[200][14];
	if (there(what) == 2) { size_t l = strlen(what); if (l < 190) strcpy(what + l, what[l - 1] == '\\' ? "*.*" : "\\*.*"); }
	snprintf(a, sizeof a, "%s", what);
	s = strrchr(a, '\\');
	if (!s && a[0] && a[1] == ':') s = a + 1;
	Fsetdta(&d);
	for (long r = Fsfirst(what, 0); r == 0 && n < 200; r = Fsnext()) snprintf(names[n++], 14, "%s", d.dta_name);
	Fsetdta(old);
	for (int i = 0; i < n; i++) {
		snprintf(s ? s + 1 : a, (size_t)(a + sizeof a - (s ? s + 1 : a)), "%s", names[i]);
		if (!to) { (void)Fdelete(a); continue; }
		if (dir) snprintf(b, sizeof b, "%s%s%s", to, to[strlen(to) - 1] == '\\' ? "" : "\\", names[i]);
		else snprintf(b, sizeof b, "%s", to);
		if (!copy1(a, b)) say("Can't copy\n");
	}
	if (to && !n) say("File not found\n");
}

/* ---- DOSBox's ---- */
static void seen_from(char *o, size_t size, const char *p)      /* a path in the settings: GEMDOS's */
{
	size_t l;
	if (p[0] && p[1] == ':') { snprintf(o, size, "%s", p); return; }
	if (exact) {
		snprintf(o, size, "%s", base);
		while (*p) {
			size_t n = strcspn(p, "\\/"), k = strlen(o);
			if (n == 2 && p[0] == '.' && p[1] == '.') { if (k > 2 && strrchr(o, '\\')) *strrchr(o, '\\') = 0; }
			else if (n && !(n == 1 && *p == '.')) snprintf(o + k, size - k, "\\%.*s", (int)n, p);
			p += n;
			while (*p == '\\' || *p == '/') p++;
		}
		return;
	}
	while (p[0] == '.' && (p[1] == '\\' || p[1] == '/' || !p[1] || (p[1] == '.' && (p[2] == '\\' || p[2] == '/' || !p[2])))) {
		p += p[1] == '.' ? 2 : 1;
		while (*p == '\\' || *p == '/') p++;
	}
	snprintf(o, size, "%s%s%s", base, *p ? "\\" : "", p);
	for (char *q = o; *q; q++) if (*q == '/') *q = '\\';
	for (l = strlen(o); l && o[l - 1] == '\\'; ) o[--l] = 0;
}

static int is(const char *s, const char *list);
static void mount(char *p, int image)
{
	char full[300], *d = (char *)"", *what = (char *)"", *type = (char *)"", *w;
	int n;
	while (*(w = word(&p))) {               /* the options can stand anywhere */
		if (*w == '-') {
			char *v;
			if (!strcasecmp(w, "-u")) return;
			if (is(w, "-t -fs -ide -size -freesize -label -usecd -o")) { v = word(&p); if (!strcasecmp(w, "-t")) type = v; }
		} else if (!*d) d = w;
		else if (!*what) what = w;              /* (further images: other discs) */
	}
	n = (d[0] & 0xDF) - 'A';
	if (n < 0 || n > 25 || !*what || !strcasecmp(type, "overlay")) return;
	seen_from(full, sizeof full, what);
	if (!image) {
		long a = __x86_trap1(0x43L, full, 0L, 0L);
		if ((full[0] && full[1] == ':' && !full[2]) || (a >= 0 && (a & 16))) (void)drv_map(n, full);
		return;
	}
	if (!strcasecmp(type, "floppy") || !strcasecmp(type, "hdd")) { say("This image can't be used yet.\n"); return; }
	{
		long r = __x86_trap14((long)X_CDIMAGE, 1L, full);
		char f[3] = { (char)('A' + (r & 0xFF)), ':', 0 };
		if (r > 0) (void)drv_map(n, f); else say("The CD's image can't be read.\n");
	}
}

/* ---- the commands ---- */
static int program(char *name, char *rest, int call)    /* 1: it runs, or a batch file was entered; 0: there is none */
{
	static const char *const ext[] = { ".COM", ".EXE", ".BAT" };
	char full[300], *path = env_find("PATH", 4);
	const char *dot = strrchr(name, '.');
	int own = dot && !strchr(dot, '\\') && strlen(dot) == 4;
	if (strpbrk(name, "*?")) return 0;
	for (path = path ? path + 5 : (char *)""; ; ) {
		static char dir[130];           /* (first the current one) */
		for (int i = 0; i < 3; i++) {
			const char *e;
			snprintf(full, sizeof full, "%s%s%s", dir, name, own ? "" : ext[i]);
			if (there(full) == 1) {
				e = strrchr(full, '.');
				dir[0] = 0;
				if (!strcasecmp(e, ".BAT")) {
					if (!call && nfile > 1 && conf != nfile) leave();       /* it doesn't come back */
					return enter(full, rest);
				}
				if (strcasecmp(e, ".COM") && strcasecmp(e, ".EXE")) return 0;
				int r = dos_run(full, rest);
				if (r) { say(r == 8 ? "Not enough memory: " : "Can't be started: "); say(full); say("\n"); shell_level = 1; return 0; }
				return 2;
			}
			if (own) break;
		}
		dir[0] = 0;
		if (strpbrk(name, "\\:") || !*path) break;
		{
			size_t l = strcspn(path, ";");
			snprintf(dir, sizeof dir, "%.*s%s", (int)l, path, l && path[l - 1] != '\\' ? "\\" : "");
			path += l + (path[l] == ';');
		}
	}
	say("Bad command or file name: "); say(name); say("\n");
	return 0;
}

static void jump(const char *label)
{
	size_t l;
	label += *label == ':';
	l = strcspn(label, " \t");
	for (char *p = file[nfile - 1].text; p; p = strpbrk(p, "\r\n")) {
		p += strspn(p, " \t\r\n");
		if (*p == ':') {
			char *q = p + 1 + strspn(p + 1, " \t");
			if (strcspn(q, " \t\r\n") == l && !strncasecmp(q, label, l)) { file[nfile - 1].at = p; return; }
		}
		if (!*p) break;
	}
	say("Label not found\n");
	leave();
}

static void choice(char *p)
{
	char keys[40] = "yn", *q;
	int quiet = 0, dflt = -1, k;
	u32 time_ = 0;
	while ((q = strchr(p, '/')) != NULL && strchr("cnst", q[1] | 32) && (q == p || q[-1] == ' ' || q[-1] == '\t')) {  /* before the text or behind it */
		char opt[60], *w = opt, *e = q + strcspn(q, " \t");
		char o;
		snprintf(opt, sizeof opt, "%.*s", (int)(e - q), q);
		e += strspn(e, " \t");
		memmove(q, e, strlen(e) + 1);
		o = (char)tolower((unsigned char)w[1]);
		w += 2; w += *w == ':';
		if (o == 'c') snprintf(keys, sizeof keys, "%s", w);
		if (o == 'n') quiet = 1;
		if (o == 't') { dflt = tolower((unsigned char)w[0]); time_ = 200u * (u32)atoi(w[1] ? w + 2 : w + 1); }
	}
	for (q = keys; *q; q++) *q = (char)tolower((unsigned char)*q);
	p += strspn(p, " \t");
	if (*p == '"') { p++; if (strrchr(p, '"')) *strrchr(p, '"') = 0; }
	say(p);
	if (!quiet) { say("["); for (q = keys; *q; q++) { tty((u8)toupper((unsigned char)*q)); if (q[1]) say(","); } say("]?"); }
	for (;;) {
		k = key(time_);
		if (k < 0) k = dflt;
		if (k == 27 || !k) continue;
		if ((q = strchr(keys, k)) != NULL) break;
	}
	tty((u8)toupper(k)); say("\n");
	shell_level = (u32)(q - keys) + 1;
}

static int line(char *l, int call);

static int condition(char *p)
{
	int no = 0, yes;
	char *w = word(&p);
	if (!strcasecmp(w, "not")) { no = 1; w = word(&p); }
	if (!strcasecmp(w, "exist")) yes = there(word(&p)) == 1;
	else if (!strcasecmp(w, "errorlevel")) yes = shell_level >= (u32)atoi(word(&p));
	else {                                  /* a==b: word() has taken the signs for spaces */
		char *b = word(&p);
		yes = !strcmp(w, b);
	}
	return yes != no ? line(p, 0) : 0;
}

static int is(const char *s, const char *list)          /* one of the words in it */
{
	size_t l = strlen(s);
	for (const char *p = list; *p; p += strcspn(p, " "), p += *p == ' ')
		if (strcspn(p, " ") == l && !strncasecmp(p, s, l)) return 1;
	return 0;
}

static int line(char *l, int call)      /* 2: a program runs now */
{
	char cmd[130], *p, *q;
	size_t n;
	int nul = 0;
	l += strspn(l, " \t@");
	if (!*l || *l == ':' || *l == '#' || *l == ';') return 0;
	for (q = l + strlen(l); q > l && (q[-1] == ' ' || q[-1] == '\t'); ) *--q = 0;
	if (strncasecmp(l, "rem", 3) && strncasecmp(l, "if ", 3)) {
		if ((q = strchr(l, '|')) != NULL) { char *a = q + 1; if (!strncasecmp(l, "echo", 4) || !strncasecmp(l, "type", 4)) l = a + strspn(a, " \t"); else *q = 0; }
		if ((q = strchr(l, '>')) != NULL) { nul = 1; *q = 0; }          /* what is said goes nowhere, not into a file */
		if ((q = strchr(l, '<')) != NULL) *q = 0;
	}
	n = strcspn(l, " \t/=,;");
	if (!strncasecmp(l, "cd", 2) && strchr("\\.", l[2]) && l[2]) n = 2;
	if (!strncasecmp(l, "echo", 4) && l[4] && strchr(".:[\\", l[4])) n = 4;
	for (q = l; (size_t)(q - l) < n && *q != '\\'; q++) ;
	if (l[0] == '"') { q = strchr(l + 1, '"'); if (!q) return 0; n = (size_t)(q - l) - 1; l++; }
	if (n >= sizeof cmd) return 0;
	memcpy(cmd, l, n); cmd[n] = 0;
	p = l + n + (l[n] == '"');
	if (n == 2 && cmd[1] == ':') {
		int d = (cmd[0] & 0xDF) - 'A';
		if (d < 0 || d > 25 || !(Drvmap() >> d & 1)) say("Invalid drive\n"); else dos_drive(d);
		return 0;
	}
	if (!strcasecmp(cmd, "echo")) {
		int dot = *p && strchr(".:[\\", *p) != NULL;
		q = p + dot + (!dot && *p == ' ');
		if (!dot && !strcasecmp(q + strspn(q, " "), "off")) echo_on = 0;
		else if (!dot && !strcasecmp(q + strspn(q, " "), "on")) echo_on = 1;
		else if (!nul) { if (!dot && !*q) say(echo_on ? "ECHO is on" : "ECHO is off"); say(q); say("\n"); }
		return 0;
	}
	p += strspn(p, " \t");
	if (is(cmd, "if")) return condition(p);
	if (is(cmd, "goto")) { jump(word(&p)); return 0; }
	if (is(cmd, "call")) return line(p, 1);
	if (is(cmd, "lh loadhigh loadfix")) {
		if (is(cmd, "loadfix")) dos_low(*p == '-' && p[1] >= '0' && p[1] <= '9' ? (u32)atoi(p + 1) : 64);
		while (*p == '/' || *p == '-') { p += strcspn(p, " \t"); p += strspn(p, " \t"); }
		return line(p, call);
	}
	if (is(cmd, "cls")) { if (conf != nfile) call_bios(3, 0, 0, 0); return 0; }     /* (the settings' own only hide DOSBox's greeting) */
	if (is(cmd, "pause")) { if (!nul) say("Press any key to continue . . ."); (void)key(0); if (!nul) say("\n"); return 0; }
	if (is(cmd, "choice")) { choice(p); return 0; }
	if (is(cmd, "cd chdir")) { q = word(&p); if (*q && Dsetpath(q) < 0) say("Invalid directory\n"); return 0; }
	if (is(cmd, "md mkdir")) { (void)Dcreate(word(&p)); return 0; }
	if (is(cmd, "rd rmdir")) { (void)Ddelete(word(&p)); return 0; }
	if (is(cmd, "del erase")) { char w[200]; snprintf(w, sizeof w, "%s", word(&p)); if (*w && *w != '/') each(w, NULL); return 0; }
	if (is(cmd, "ren rename")) { char *a = word(&p); (void)Frename(0, a, word(&p)); return 0; }
	if (is(cmd, "copy xcopy")) {
		char a[200] = "", b[200] = ".";
		int k = 0;
		while (*(q = word(&p))) if (*q != '/') { snprintf(k ? b : a, 200, "%s", q); k++; }
		if (k) each(a, b);
		return 0;
	}
	if (is(cmd, "type")) { char *t = slurp(word(&p)); if (t && !nul) { for (q = t; *q; q++) tty((u8)*q); } free(t); return 0; }
	if (is(cmd, "set path prompt")) {
		if (is(cmd, "set")) { q = strchr(p, '='); if (!q) return 0; *q++ = 0; env_set(p, q); }
		else env_set(cmd, p + strspn(p, "= "));
		return 0;
	}
	if (is(cmd, "shift")) { char *a = file[nfile - 1].args; a += strspn(a, " "); q = a + strcspn(a, " "); memmove(file[nfile - 1].args, q, strlen(q) + 1); return 0; }
	if (is(cmd, "exit")) { while (nfile) leave(); shell_quiet = 1; return 0; }
	if (is(cmd, "mount")) { mount(p, 0); return 0; }
	if (is(cmd, "imgmount")) { mount(p, 1); return 0; }
	if (is(cmd, "rem ver break verify vol date time for")) return 0;
	if (is(cmd, "ipxnet")) { M16(4 * 0x7A) = STUBS + 4 * 0x7A; M16(4 * 0x7A + 2) = ROM; ipx_command(p); if (!ipx_there()) M32(4 * 0x7A) = 0; return 0; }
	if (is(cmd, "cycles") || (is(cmd, "config") && (q = strstr(p, "cycles")) != NULL && (p = q + 6))) { speed_set(p); return 0; }
	if (is(cmd, "config keyb mode mixer core intro mem smartdrv doskey autotype boot start mscdex mouse")) {
		static const char *const ext[] = { ".COM", ".EXE", ".BAT" };
		char full[140];                 /* not ours, but a game's own program can have that name: START.EXE is quite usual */
		int i;
		for (i = 0; i < 3; i++) {
			snprintf(full, sizeof full, "%s%s", cmd, ext[i]);
			if (there(full) == 1) break;
		}
		if (i == 3) return 0;
	}
	return program(cmd, p, call);
}

int shell_more(void)                    /* 1: a program is there to be run */
{
	dos_low(0);
	while (nfile) {
		char *l = file[nfile - 1].at, *e, b[300];
		static char raw[300];
		size_t n;
		if (!*l) { if (conf == nfile) conf = -1; leave(); continue; }
		e = l + strcspn(l, "\r\n");
		n = (size_t)(e - l);
		if (n >= sizeof raw) n = sizeof raw - 1;
		memcpy(raw, l, n); raw[n] = 0;
		if (*e == '\r') e++;
		if (*e == '\n') e++;
		file[nfile - 1].at = e;
		if (conf == nfile && raw[strspn(raw, " \t")] == '[') { while (nfile) leave(); break; }   /* the next part */
		expand(b, sizeof b, raw);
		if (echo_on && conf != nfile && b[strspn(b, " ")] && !strchr("@:", b[strspn(b, " ")])) { say(b); say("\n"); }
		if (line(b, 0) == 2) return 1;
	}
	return 0;
}

/* The sound card's interrupt as DOSBox's settings have it, for games that are set up for it: here, or in the file beside it that
 * GOG has them in (NAME_single.conf says how the game starts, NAME.conf the rest). BLASTER= is told, too. */
static void sound_as(const char *name)
{
	char f[128], *u = NULL;
	static char t[24576];
	snprintf(f, sizeof f, "%s", name);
	for (char *p = f; *p; p++)
		if (!strncasecmp(p, "_single", 7)) u = p;
	for (int i = 0; i < 2; i++) {
		long h, n;
		if (i && !u) break;
		if (i) memmove(u, u + 7, strlen(u + 7) + 1);
		if ((h = Fopen(f, 0)) < 0) continue;
		n = Fread((short)h, sizeof t - 1, t);
		(void)Fclose((short)h);
		t[n > 0 ? n : 0] = 0;
		for (char *p = t; p && strncasecmp(p + strspn(p, " \t"), "[autoexec]", 10); p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
			char *q = p + strspn(p, " \t");
			if (strncasecmp(q, "irq", 3) || q[3 + strspn(q + 3, " \t")] != '=') continue;
			int irq = atoi(strchr(q, '=') + 1);
			if (irq != 5 && irq != 7) continue;     /* (BLASTER= has one digit for it) */
			snd_irq(irq);
			char *e = dos_env();
			for (int k = 0; k < 1000; k++)
				if (!memcmp(e + k, "BLASTER=A220 I", 14)) e[k + 14] = (char)('0' + irq);
		}
	}
}

int shell_start(const char *name, const char *args)     /* a batch file, or DOSBox's settings: 1 as above, 0 the end, -1 neither */
{
	size_t l = strlen(name);
	char *s;
	int set = l > 5 && !strcasecmp(name + l - 5, ".conf");
	if (!set && (l < 5 || strcasecmp(name + l - 4, ".bat"))) return -1;
	shell_on = 1;
	if (!enter(name, args)) return 0;
	if (set) {
		char *p = file[0].text;
		snprintf(base, sizeof base, "%s", name);
		if ((s = strrchr(base, '\\')) != NULL) *s = 0;
		while (*args == ' ') args++;
		if ((s = strchr(args, '|')) != NULL) {                          /* the launcher has read all the settings: the speed, | an invitation */
			char *q = strchr(++s, '|');
			if (q) { *q = 0; ipx_invited(q + 1); }
			if (*s) speed_set(s);
		}
		if (args[0] && args[1] == ':') { snprintf(base, sizeof base, "%.*s", (int)strcspn(args, "|"), args); exact = 1; }
		while (p && strncasecmp(p, "[autoexec]", 10)) if ((p = strchr(p, '\n')) != NULL) p++;
		if (!p) { leave(); return 0; }
		file[0].at = p + strcspn(p, "\r\n");
		conf = 1;
		echo_on = 0;
		sound_as(name);
	}
	return shell_more();
}
