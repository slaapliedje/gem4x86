/* GAMES.APP: a library of games in a window, those that suit this PC first. What doesn't is only shown on demand,
 * with the reason. The games are those somebody owns at GOG (gog.c). They go to one folder, which GAMES.CNF keeps (folder=E:\\GOG\\). GAMES.TXT beside the program has the games, TRIED.TXT what was tried (see match.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <osbind.h>
#include <mintbind.h>
#include <gem.h>
#include "match.h"
#include "qr.h"
#include "signin.h"
#include "gog.h"
#include "start.h"
#include "router.h"
#include "../../dos/seal.h"
#include "../../include/tos/cdimage.h"
#include "../../include/tos/netinfo.h"
typedef long LONG;
typedef unsigned long ULONG;
#include "../../include/tos/glide.h"

extern long __x86_trap14(long op, ...);

#define KINDS (NAME | INFO | CLOSER | FULLER | MOVER | SIZER | UPARROW | DNARROW | VSLIDE)

static short vh, win = -1, cw, ch, bw, bh;
static struct game *gm;
static int ng, *row, n, top, sel = -1;  /* row[]: a game, or -1 - group for a heading */
static int count[GROUPS], all, by_year, only_here;
static char find[24];                   /* what is typed: only games with it in their name */
static int todo;                        /* games not looked up yet */
static char home[200];                  /* the folder of this program, with a \\ */
static struct pc pc;
static char info[160], folder[200];     /* with a \\ at its end */
static long room;                       /* MB free there; -1: not known */
static const char *const heading[GROUPS] = { "Tried, and works", "Should work", "Worth a try", "Not on this PC" };

/* ---- this PC ------------------------------------------------------------- */
static void cpuid(unsigned op, unsigned *r)
{
	__asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(op), "c"(0));
}

static int flag(unsigned bit)           /* can this flag be changed? */
{
	unsigned a, b;
	__asm__ volatile("pushfl; pushfl; popl %0; movl %0,%1; xorl %2,%0; pushl %0; popfl; pushfl; popl %0; popfl"
	                 : "=&r"(a), "=&r"(b) : "r"(bit));
	return ((a ^ b) & bit) != 0;
}

static unsigned long long tsc(void)
{
	unsigned a, d;
	__asm__ volatile("rdtsc" : "=a"(a), "=d"(d));
	return (unsigned long long)d << 32 | a;
}

static long hz200(void) { return Ssystem(10, 0x4BAL, 0L); }

static void this_pc(void)
{
	unsigned r[4], v[4];
	memset(&pc, 0, sizeof pc);
	pc.family = flag(1u << 18) ? 4 : 3;     /* AC: not on a 386 */
	if (flag(1u << 21)) {
		cpuid(0, v);
		cpuid(1, r);
		pc.family = (int)(r[0] >> 8 & 15);
		if (r[3] & 16) {                /* a counter of cycles */
			long t, e;
			unsigned long long c;
			for (t = hz200(); (e = hz200()) == t; ) ;
			c = tsc();
			while ((t = hz200()) - e < 40) ;
			c = tsc() - c;
			pc.mhz = (int)((unsigned long)(c / (unsigned)(t - e)) / 5000);
		}
		cpuid(0x80000000u, r);
		if (r[0] >= 0x80000004u && r[0] < 0x80010000u) {
			char b[49], *p = b;
			int l;
			for (unsigned i = 0; i < 3; i++) cpuid(0x80000002u + i, (unsigned *)(void *)(b + 16 * i));
			b[48] = 0;
			while (*p == ' ') p++;
			for (l = (int)strlen(p); l && p[l - 1] == ' '; ) p[--l] = 0;
			snprintf(pc.name, sizeof pc.name, "%s", p);
		} else
			snprintf(pc.name, sizeof pc.name, "%.4s%.4s%.4s family %d", (char *)&v[1], (char *)&v[3], (char *)&v[2], pc.family);
	}
	pc.mb = (int)(((unsigned long)Ssystem(10, 0x42EL, 0L) + 0xFFFFF) >> 20);
	{
		long id = __x86_trap14(X_GLIDE, 4L, 0L, 0L);
		pc.fx = (id & 0xFFFF) == 0x121A;
	}
}

/* ---- the folder the games go to ------------------------------------------ */
static long mb_free(int drive)          /* A: is 0 */
{
	long d[4];
	if (!(Drvmap() >> drive & 1) || Dfree(d, drive + 1)) return -1;
	return (long)((unsigned long long)(unsigned long)d[0] * (unsigned long)d[2] * (unsigned long)d[3] >> 20);
}

static void set_folder(const char *s)
{
	int l;
	snprintf(folder, sizeof folder - 1, "%s", s);
	l = (int)strlen(folder);
	if (l && folder[l - 1] != '\\') strcpy(folder + l, "\\");
	if (folder[0] >= 'a' && folder[0] <= 'z') folder[0] -= 32;
	room = folder[1] == ':' ? mb_free(folder[0] - 'A') : -1;
}

static int chosen;                      /* the folder: by the player, not by us */
static void keep_settings(void)
{
	FILE *f = fopen("GAMES.CNF", "w");
	if (!f) return;
	if (chosen) fprintf(f, "folder=%s\n", folder);
	if (all || by_year || only_here) fprintf(f, "show=%s%s%s\n", all ? "all " : "", by_year ? "oldest " : "", only_here ? "installed" : "");
	fclose(f);
}

static void get_folder(void)            /* the one chosen before, or \GOG where there is most room */
{
	char l[220];
	long most = -1, m;
	int at = 2;
	FILE *f = fopen("GAMES.CNF", "r");
	if (f) {
		while (fgets(l, sizeof l, f)) {
			l[strcspn(l, "\r\n")] = 0;
			if (!strncmp(l, "folder=", 7) && l[8] == ':') { set_folder(l + 7); chosen = 1; }
			if (!strncmp(l, "show=", 5)) { all = strstr(l, "=all") != NULL; by_year = strstr(l, "oldest") != NULL; only_here = strstr(l, "installed") != NULL; }
		}
		fclose(f);
	}
	if (folder[0]) return;
	for (int i = 2; i < 26; i++)
		if ((m = mb_free(i)) > most) { most = m; at = i; }
	sprintf(l, "%c:\\GOG", 'A' + at);
	set_folder(l);
}

static int is_folder(const char *s)     /* a drive's root always is one */
{
	char b[200];
	int l = snprintf(b, sizeof b, "%s", s);
	long a;
	if (l <= 3) return 1;
	b[l - 1] = 0;
	a = Fattrib(b, 0, 0);
	return a >= 0 && (a & 16);
}

static int choose_folder(void)          /* 1: another one */
{
	static char path[256], name[64];
	char full[320], *p;
	short ok;
	snprintf(path, sizeof path, "%s*.*", folder);
	if (!is_folder(folder)) {      /* not made yet: the one above */
		char *e = strrchr(folder, '\\'), *q;
		*e = 0;
		q = strrchr(folder, '\\');
		snprintf(name, sizeof name, "%s", q + 1);
		snprintf(path, sizeof path, "%.*s*.*", (int)(q + 1 - folder), folder);
		*e = '\\';
	} else
		name[0] = 0;
	if (!fsel_exinput(path, name, &ok, "Folder for the games:") || !ok) return 0;
	snprintf(full, sizeof full, "%s", path);
	p = strrchr(full, '\\');
	if (!p || full[1] != ':') return 0;
	snprintf(p + 1, sizeof full - (size_t)(p + 1 - full), "%s", name);      /* a name typed or chosen is a folder in it */
	set_folder(full);
	chosen = 1;
	keep_settings();
	return 1;
}

/* ---- signing in: a window with the QR code of a page on this PC (signin.c) */
static short qwin = -1;
static struct signin si;
static struct qr qr;
static int qsize, qstate;               /* a square of the code; what the window says */

static void q_place(GRECT *r)           /* its inside */
{
	r->g_w = (short)(48 * cw);
	r->g_h = (short)((qr.size + 8) * qsize + 9 * ch);
}

static void q_draw(const GRECT *clip)
{
	static const char *const what[] = {
		"Waiting for your phone...", "Your phone has the page. Follow its steps.", "That was not the right address. Once more:", "" };
	static const char *const text[] = {
		"Scan this with your phone. It has to be in", "the same network as this PC (Wi-Fi).", "", "Or open this address on another computer:" };
	GRECT w, r;
	short p[4];
	wind_get(qwin, WF_WORKXYWH, &w.g_x, &w.g_y, &w.g_w, &w.g_h);
	graf_mouse(M_OFF, NULL);
	wind_get(qwin, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	while (r.g_w && r.g_h) {
		if (rc_intersect(clip, &r)) {
			int x0 = w.g_x + (w.g_w - qr.size * qsize) / 2, y0 = w.g_y + 4 * qsize, y = y0 + (qr.size + 4) * qsize + ch;
			p[0] = r.g_x; p[1] = r.g_y; p[2] = (short)(r.g_x + r.g_w - 1); p[3] = (short)(r.g_y + r.g_h - 1);
			vs_clip(vh, 1, p);
			vswr_mode(vh, MD_REPLACE);
			vsf_interior(vh, FIS_SOLID);
			vsf_perimeter(vh, 0);
			vsf_color(vh, G_WHITE);
			v_bar(vh, p);
			vsf_color(vh, G_BLACK);
			for (int j = 0; j < qr.size; j++)
				for (int i = 0, e; i < qr.size; i = e + 1) {
					for (e = i; e < qr.size && qr.dark[j][e]; e++) ;
					if (e == i) continue;
					p[0] = (short)(x0 + i * qsize); p[2] = (short)(x0 + e * qsize - 1);
					p[1] = (short)(y0 + j * qsize); p[3] = (short)(p[1] + qsize - 1);
					v_bar(vh, p);
				}
			vswr_mode(vh, MD_TRANS);
			vst_color(vh, G_BLACK);
			for (int i = 0; i < 4; i++, y += ch) v_gtext(vh, (short)(w.g_x + 2 * cw), (short)y, (char *)text[i]);
			v_gtext(vh, (short)(w.g_x + 2 * cw), (short)y, si.url);
			vst_effects(vh, 1);
			v_gtext(vh, (short)(w.g_x + 2 * cw), (short)(y + 2 * ch), (char *)what[qstate]);
			vst_effects(vh, 0);
			vs_clip(vh, 0, p);
		}
		wind_get(qwin, WF_NEXTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	}
	graf_mouse(M_ON, NULL);
}

static void q_redraw(void)
{
	GRECT r;
	wind_update(BEG_UPDATE);
	wind_get(qwin, WF_WORKXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	q_draw(&r);
	wind_update(END_UPDATE);
}

static void q_close(void)
{
	if (qwin < 0) return;
	si_close(&si);
	wind_close(qwin);
	wind_delete(qwin);
	qwin = -1;
}

static void sign_in(void)
{
	struct netinfo ni;
	GRECT d, o;
	int e;
	if (qwin >= 0) { wind_set(qwin, WF_TOP, 0, 0, 0, 0); return; }
	memset(&ni, 0, sizeof ni);
	if (__x86_trap14(X_NET, 0L, &ni) < 0 || !ni.now.ip) {
		form_alert(1, "[1][This PC has no network now.|Is the cable in, and the word|net among the boot words?][  OK  ]");
		return;
	}
	if ((e = si_open(&si, ni.now.ip, 80)) != 0 && (e = si_open(&si, ni.now.ip, 8080)) != 0) {
		char b[120];
		sprintf(b, "[3][The page for your phone can't|be shown (error %d).][  OK  ]", e);
		form_alert(1, b);
		return;
	}
	qstate = si.state;
	qr_make(&qr, si.url);
	wind_get(0, WF_WORKXYWH, &d.g_x, &d.g_y, &d.g_w, &d.g_h);
	for (qsize = 8; qsize > 2; qsize--) {
		q_place(&o);
		wind_calc(WC_BORDER, NAME | CLOSER | MOVER, 0, 0, o.g_w, o.g_h, &o.g_x, &o.g_y, &o.g_w, &o.g_h);
		if (o.g_h <= d.g_h && qr.size * qsize <= 44 * cw) break;
	}
	qwin = wind_create(NAME | CLOSER | MOVER, d.g_x, d.g_y, d.g_w, d.g_h);
	if (qwin < 0) { si_close(&si); return; }
	wind_set_str(qwin, WF_NAME, " Sign in to GOG ");
	wind_open(qwin, (short)(d.g_x + (d.g_w - o.g_w) / 2), (short)(d.g_y + (d.g_h - o.g_h) / 2), o.g_w, o.g_h);
}

static void update(const char *code);

static void q_poll(void)
{
	si_poll(&si);
	if (si.state == SI_DONE) {
		static char code[sizeof si.code];
		strcpy(code, si.code);
		q_close();
		update(code);
		memset(code, 0, sizeof code);
	} else if (si.state != qstate) {
		qstate = si.state;
		q_redraw();
	}
}

/* ---- the games ----------------------------------------------------------- */
static int cmp(const void *a, const void *b)
{
	const struct game *g = a, *h = b;
	if (g->group != h->group) return g->group - h->group;
	if (by_year && g->year != h->year) return g->year - h->year;
	return stricmp(g->title, h->title);
}

static int has(const char *t, const char *w)    /* w in t, small or capital */
{
	size_t l = strlen(w);
	for (; *t; t++) if (!strnicmp(t, w, l)) return 1;
	return 0;
}

static void look(void)                  /* which games are in the folder */
{
	_DTA d, *old = Fgetdta();
	char p[260], v[60];
	for (int i = 0; i < ng; i++) gm[i].here = 0;
	Fsetdta(&d);
	snprintf(p, sizeof p, "%s*.*", folder);
	for (long e = Fsfirst(p, 16); e == 0; e = Fsnext()) {
		FILE *f;
		if (!(d.dta_attribute & 16) || d.dta_name[0] == '.') continue;
		snprintf(p, sizeof p, "%s%s\\GOG.VER", folder, d.dta_name);
		if (!(f = fopen(p, "r"))) continue;
		if (fgets(v, sizeof v, f)) {
			int ok = strstr(v, " ok") != NULL;
			v[strcspn(v, " ")] = 0;
			for (int i = 0; i < ng; i++) if (!strcmp(gm[i].id, v)) gm[i].here = (char)(1 + ok);
		}
		fclose(f);
	}
	Fsetdta(old);
}

static void list(void)                  /* gm[] in order, and the rows */
{
	char keep[16] = "", s[100];
	int i, last = -1;
	if (sel >= 0 && row[sel] >= 0) strcpy(keep, gm[row[sel]].id);
	qsort(gm, (size_t)ng, sizeof *gm, cmp);
	n = 0; sel = -1;
	memset(count, 0, sizeof count);
	for (i = 0; i < ng; i++) {
		if ((only_here && !gm[i].here) || (find[0] && !has(gm[i].title, find))) continue;
		count[gm[i].group]++;
		if (gm[i].group == G_NOT && !all && !find[0] && !only_here) continue;
		if (gm[i].group != last) row[n++] = -1 - (last = gm[i].group);
		if (keep[0] && !strcmp(keep, gm[i].id)) sel = n;
		row[n++] = i;
	}
	match_pc(&pc, s, sizeof s);
	if (todo) snprintf(info, sizeof info, " Looking up your games: %d of %d...", ng - todo, ng);
	else snprintf(info, sizeof info, " %d game%s for this PC, %d worth a try: %s", count[G_TESTED] + count[G_LIKELY], count[G_TESTED] + count[G_LIKELY] == 1 ? "" : "s", count[G_TRY], s);
}

static void tried(void)                 /* TRIED.TXT, and the judgements */
{
	char l[256];
	FILE *f = fopen("TRIED.TXT", "r");
	if (f) {
		while (fgets(l, sizeof l, f)) match_tried(gm, ng, l);
		fclose(f);
	}
	look();
	todo = 0;
	for (int i = 0; i < ng; i++) {
		match_judge(&pc, &gm[i]);
		todo += gm[i].kind == '-';
	}
}

static void save(void)
{
	FILE *f = fopen("GAMES.NEW", "w");
	int bad = 0;
	if (!f) return;
	for (int i = 0; i < ng; i++)
		bad |= fprintf(f, "%s\t%d\t%c\t%ld\t%s\n", gm[i].id, gm[i].year, gm[i].kind ? gm[i].kind : '?', gm[i].mb, gm[i].title) < 0;
	if (fclose(f) || bad) { remove("GAMES.NEW"); return; }
	remove("GAMES.TXT");
	rename("GAMES.NEW", "GAMES.TXT");
}

static int load(void)
{
	char l[256];
	int have = 0;
	FILE *f = fopen("GAMES.TXT", "r");
	if (!f) return 0;
	while (fgets(l, sizeof l, f)) {
		if (ng == have) {
			struct game *p = realloc(gm, (size_t)(have += 256) * sizeof *gm);
			if (!p) break;
			gm = p;
		}
		ng += match_line(&gm[ng], l);
	}
	fclose(f);
	tried();
	row = malloc((size_t)(ng + GROUPS) * sizeof *row);
	return ng && row;
}

/* ---- the window ---------------------------------------------------------- */
static void work(GRECT *r) { wind_get(win, WF_WORKXYWH, &r->g_x, &r->g_y, &r->g_w, &r->g_h); }
static int rowh(void) { return ch + 2; }
static int strip(void) { return 2 * ch + 12; }  /* the switches on top, and the folder below them */
static int rows(void) { GRECT w; work(&w); return (w.g_h - strip()) / rowh(); }

static void size_of(const struct game *g, char *s)
{
	if (g->mb >= 1000) sprintf(s, "%ld.%ld GB", g->mb / 1000, g->mb / 100 % 10);
	else if (g->mb) sprintf(s, "%ld MB", g->mb);
	else s[0] = 0;
}

static void text(int x, int y, int max, const char *s)  /* at most max wide */
{
	char b[100];
	if (max < cw) return;
	snprintf(b, sizeof b, "%s", s);
	if ((int)strlen(b) > max / cw) b[max / cw] = 0;
	v_gtext(vh, (short)x, (short)y, b);
}

static void line(int i, const GRECT *w, int y)
{
	static const char *const kind[] = { "DOS", "DOS*", "Windows", "" };
	int base = y + ch - 2, x = w->g_x + cw, right = w->g_x + w->g_w - cw, cy = right - 10 * cw, ck = cy - 9 * cw, cj = ck - 6 * cw;
	char s[20];
	if (row[i] < 0) {
		int g = -1 - row[i];
		char b[60];
		short e, p[4];
		sprintf(b, "%s (%d)", heading[g], count[g]);
		vst_effects(vh, 1);
		text(x, base, right - x, b);
		vst_effects(vh, 0);
		p[0] = (short)(x + ((int)strlen(b) + 1) * cw); p[1] = p[3] = (short)(y + rowh() / 2); p[2] = (short)right;
		e = p[2] > p[0];
		if (e) v_pline(vh, 2, p);
		return;
	}
	const struct game *g = &gm[row[i]];
	if (g->here) v_gtext(vh, (short)x, (short)base, g->here == 2 ? "\010" : "-");   /* a tick: it is on the disk; a part of it */
	text(x + 2 * cw, base, (g->why[0] ? (cj - x) * 6 / 10 : cj - x) - 3 * cw, g->title);
	if (g->why[0]) {
		int at = x + (cj - x) * 6 / 10;
		if (g->group == G_NOT) vst_effects(vh, 4);
		text(at, base, cj - at - cw, g->why);
		vst_effects(vh, 0);
	}
	if (g->year) { sprintf(s, "%d", g->year); text(cj, base, 5 * cw, s); }
	text(ck, base, 8 * cw, kind[g->kind == 'D' ? 0 : g->kind == 'S' ? 1 : (g->kind && strchr("WGPN", g->kind)) ? 2 : 3]);
	size_of(g, s);
	text(right - (int)(strlen(s) + 2) * cw, base, 8 * cw, s);
	if (room >= 0 && g->mb > room) text(right - cw, base, cw, "!");        /* doesn't fit */
}

static void box(int x, int y, int on, const char *s)
{
	short p[10];
	int h = ch - 4;
	p[0] = p[6] = p[8] = (short)x; p[1] = p[3] = p[9] = (short)y; p[2] = p[4] = (short)(x + h); p[5] = p[7] = (short)(y + h);
	v_pline(vh, 5, p);
	if (on) {
		short c[4] = { p[0], p[1], p[4], p[5] };
		v_pline(vh, 2, c);
		c[0] = p[2]; c[2] = p[0];
		v_pline(vh, 2, c);
	}
	v_gtext(vh, (short)(x + ch + 2), (short)(y + ch - 5), s);
}

#define YEAR_X (20 * cw)                /* where the second switch is */
#define HERE_X (36 * cw)                /* and the third, and the search */
#define FIND_X (49 * cw)
#define IN_W   (11 * cw)                /* and at the right the button to sign in */

static void where(char *s, int size)
{
	int l = snprintf(s, (size_t)size, "To %s", folder);
	if (l > 4 && l < size) s[--l] = 0;      /* without the last \ */
	if (room >= 1000) snprintf(s + l, (size_t)(size - l), ", %ld.%ld GB free", room / 1000, room / 100 % 10);
	else if (room >= 0) snprintf(s + l, (size_t)(size - l), ", %ld MB free", room);
}

static void draw(const GRECT *clip)
{
	GRECT w, r;
	short p[4];
	char s[240];
	work(&w);
	graf_mouse(M_OFF, NULL);
	wind_get(win, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	while (r.g_w && r.g_h) {
		if (rc_intersect(clip, &r)) {
			p[0] = r.g_x; p[1] = r.g_y; p[2] = (short)(r.g_x + r.g_w - 1); p[3] = (short)(r.g_y + r.g_h - 1);
			vs_clip(vh, 1, p);
			vswr_mode(vh, MD_REPLACE);
			vsf_interior(vh, FIS_SOLID);
			vsf_color(vh, G_WHITE);
			vsf_perimeter(vh, 0);
			v_bar(vh, p);
			vswr_mode(vh, MD_TRANS);
			vst_color(vh, G_BLACK);
			vsl_color(vh, G_BLACK);
			if (r.g_y < w.g_y + strip()) {
				short l[4] = { w.g_x, (short)(w.g_y + strip() - 2), (short)(w.g_x + w.g_w - 1), (short)(w.g_y + strip() - 2) };
				box(w.g_x + cw, w.g_y + 5, all, "Show all games");
				box(w.g_x + YEAR_X, w.g_y + 5, by_year, "Oldest first");
				box(w.g_x + HERE_X, w.g_y + 5, only_here, "Installed");
				snprintf(s, sizeof s, "Find: %s_", find);
				text(w.g_x + FIND_X, w.g_y + ch, w.g_w - FIND_X - cw, s);
				where(s, sizeof s);
				text(w.g_x + cw, w.g_y + 2 * ch + 4, w.g_w - IN_W - 2 * cw, s);
				{
					short x = (short)(w.g_x + w.g_w - IN_W), y = (short)(w.g_y + ch + 6), z = (short)(y + ch + 1), b[10] = { x, y, (short)(x + 9 * cw), y,
						(short)(x + 9 * cw), z, x, z, x, y };
					v_pline(vh, 5, b);
					v_gtext(vh, (short)(x + cw), (short)(w.g_y + 2 * ch + 4), "  GOG");
				}
				v_pline(vh, 2, l);
			}
			for (int i = top; i < n; i++) {
				int y = w.g_y + strip() + (i - top) * rowh();
				if (y >= r.g_y + r.g_h) break;
				if (y + rowh() <= r.g_y) continue;
				line(i, &w, y);
				if (i == sel) {
					short b[4] = { w.g_x, (short)y, (short)(w.g_x + w.g_w - 1), (short)(y + rowh() - 1) };
					vswr_mode(vh, MD_XOR);
					vsf_color(vh, G_BLACK);
					v_bar(vh, b);
					vswr_mode(vh, MD_TRANS);
				}
			}
			vs_clip(vh, 0, p);
		}
		wind_get(win, WF_NEXTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	}
	graf_mouse(M_ON, NULL);
}

static void redraw(void)
{
	GRECT r;
	wind_update(BEG_UPDATE);
	work(&r);
	draw(&r);
	wind_update(END_UPDATE);
}

static void slider(void)
{
	int v = rows();
	wind_set(win, WF_VSLSIZE, (short)(n <= v ? 1000 : v * 1000L / n), 0, 0, 0);
	wind_set(win, WF_VSLIDE, (short)(n <= v ? 0 : top * 1000L / (n - v)), 0, 0, 0);
}

static void fit(void)                   /* top where it can be */
{
	int v = rows();
	if (top > n - v) top = n - v;
	if (top < 0) top = 0;
}

static void scroll(int t)
{
	int old = top;
	top = t;
	fit();
	if (top == old) return;
	slider();
	redraw();
}

static void again(void)                 /* a switch was changed */
{
	list();
	wind_set_str(win, WF_INFO, info);       /* (its text is another now: the whole line at once) */
	top = sel < 0 ? 0 : sel - rows() / 2;
	fit();
	slider();
	redraw();
}

/* ---- the library ---------------------------------------------------------- */
static void trouble(const char *what)
{
	char b[300], *p;
	int l = 0;
	const char *s = gog_error();
	sprintf(b, "[1][%s||", what);
	for (p = b + strlen(b); *s && p < b + sizeof b - 20; s++) {     /* in lines of its own */
		if (l > 26 && *s == ' ') { *p++ = '|'; l = 0; continue; }
		*p++ = *s == '[' ? '(' : *s == ']' ? ')' : *s == '|' ? '/' : *s;
		l++;
	}
	strcpy(p, "][  OK  ]");
	form_alert(1, b);
}

static void show_info(const char *s)
{
	snprintf(info, sizeof info, " %s", s);
	wind_set_str(win, WF_INFO, info);
}

static void update(const char *code)    /* the games somebody owns, from GOG; code: who just signed in */
{
	struct game *g = NULL;
	int n = 0, pages = 1, *r, bad = 0;
	graf_mouse(HOURGLASS, NULL);
	show_info("Connecting to GOG...");
	if (gog_init(home) || (code && gog_code(code))) bad = 1;
	for (int p = 1; !bad && p <= pages && p <= 200; p++) {
		char s[60];
		if (p > 1) { sprintf(s, "Your library: page %d of %d...", p, pages); show_info(s); }
		bad = gog_page(p, &g, &n, &pages);
	}
	graf_mouse(ARROW, NULL);
	if (!bad && n && !(r = malloc((size_t)(n + GROUPS) * sizeof *r))) bad = 1;
	if (bad || !n) {
		free(g);
		list();
		wind_set_str(win, WF_INFO, info);
		redraw();
		if (bad) trouble("Your games could not be fetched:"); else form_alert(1, "[1][There are no games in this|library at GOG.][  OK  ]");
		return;
	}
	for (int i = 0; i < n; i++)             /* what was looked up before */
		for (int j = 0; j < ng; j++)
			if (!strcmp(g[i].id, gm[j].id)) {
				g[i].kind = gm[j].kind; g[i].year = gm[j].year; g[i].mb = gm[j].mb;
				break;
			}
	free(gm); free(row);
	gm = g; ng = n; row = r;
	n = top = 0;
	sel = -1;
	tried();
	save();
	list();
	wind_set_str(win, WF_INFO, info);
	fit();
	slider();
	redraw();
}

static void look_up(void)               /* one more game */
{
	static int fails, since;
	int i;
	for (i = 0; i < ng && gm[i].kind != '-'; i++) ;
	if (i == ng) { todo = 0; return; }
	if (gog_init(home) || gog_about(&gm[i])) {
		if (++fails < 3) return;
		fails = todo = 0;               /* until the next update */
		save();
		list();
		wind_set_str(win, WF_INFO, info);
		trouble("Not every game was looked up:");
		return;
	}
	fails = 0;
	match_judge(&pc, &gm[i]);
	todo--;
	if (++since < 10 && todo) {
		char s[60];
		sprintf(s, "Looking up your games: %d of %d...", ng - todo, ng);
		show_info(s);
		return;
	}
	since = 0;                              /* now and then the list is put in order */
	save();
	list();
	wind_set_str(win, WF_INFO, info);
	fit();
	slider();
	redraw();
}

static void sign_or_update(void)        /* the button */
{
	graf_mouse(HOURGLASS, NULL);
	int bad = gog_init(home);
	graf_mouse(ARROW, NULL);
	if (bad) { trouble("GOG can't be reached:"); return; }
	if (!gog_known()) { sign_in(); return; }
	switch (form_alert(1, "[2][Fetch the list of your games|from GOG again?][ Fetch |Sign out|Cancel]")) {
	case 1:
		update(NULL);
		if (!gog_known()) sign_in();
		break;
	case 2:
		gog_forget();
		form_alert(1, "[1][This PC has forgotten the key.|The list of games stays.][  OK  ]");
	}
}

static void words(char *b, const char *s)       /* into an alert, without its own signs */
{
	b += strlen(b);
	for (; *s; s++) *b++ = *s == '[' ? '(' : *s == ']' ? ')' : *s == '|' ? '/' : *s;
	*b = 0;
}

/* ---- fetching and playing ------------------------------------------------ */
static int folder_of(const struct game *g, char *dir, int size) /* where it is or goes: 2 it is there, 1 a part of it, 0 not yet */
{
	char n[9] = "", f[260], v[120];
	int l = 0;
	const char *t = g->title;
	if (!strncmp(t, "The ", 4)) t += 4;
	for (; *t && l < 8; t++)                /* eight signs: DOS programs see no more */
		if ((*t >= '0' && *t <= '9') || ((*t | 32) >= 'a' && (*t | 32) <= 'z')) n[l++] = (char)(*t >= 'a' ? *t - 32 : *t);
	if (!l) snprintf(n, sizeof n, "%.8s", g->id);
	for (int k = 1; k < 100; k++) {
		if (k > 1) { l = (int)strlen(n); l = l > 6 ? 6 : l; sprintf(n + (k == 2 ? l : (int)strcspn(n, "~")), "~%d", k); }
		snprintf(dir, (size_t)size, "%s%s\\", folder, n);
		snprintf(f, sizeof f, "%sGOG.VER", dir);
		FILE *h = fopen(f, "r");
		if (!h) {
			if (is_folder(dir)) continue;   /* somebody else's */
			return 0;
		}
		v[0] = 0;
		if (!fgets(v, sizeof v, h)) v[0] = 0;
		fclose(h);
		l = (int)strlen(g->id);
		if (!strncmp(v, g->id, (size_t)l) && v[l] == ' ') return strstr(v, " ok") ? 2 : 1;
	}
	return 0;
}

static int redraws(short *msg)          /* a message while something else goes on: 1: it was about the picture */
{
	GRECT r;
	if (msg[0] == WM_REDRAW) {
		wind_update(BEG_UPDATE);
		r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
		if (msg[3] == win) draw(&r);
		wind_update(END_UPDATE);
	} else if (msg[0] == WM_TOPPED) wind_set(msg[3], WF_TOP, 0, 0, 0, 0);
	else if (msg[0] == WM_MOVED) wind_set(msg[3], WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
	else return 0;
	return 1;
}

static const char *fetching;
static int progress(long done, long total, const char *what)    /* 1: stop */
{
	static long last;
	short msg[8], x, y, b, k, kr = 0, br, ev;
	char s[150];
	long now = hz200();
	if (now - last < 40 && done != total) return 0;
	last = now;
	snprintf(s, sizeof s, "%.30s: %ld%% of %ld.%ld MB  (Esc: stop)  %.40s", fetching, total ? (long)((long long)done * 100 / total) : 100L,
	         total / 1024, total % 1024 * 10 / 1024, what);
	show_info(s);
	do {
		ev = evnt_multi(MU_MESAG | MU_KEYBD | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, 0, &x, &y, &b, &k, &kr, &br);
		if ((ev & MU_KEYBD) && (kr & 0xFF) == 27) return form_alert(2, "[2][Stop fetching this game?|What is here already is kept.][ Stop |Go on]") == 1;
		if ((ev & MU_MESAG) && !redraws(msg) && (msg[0] == WM_CLOSED || msg[0] == AP_TERM)) return 1;
	} while (ev & (MU_KEYBD | MU_MESAG));
	return 0;
}

/* ---- over the network: dos/ipx.c does it; here is only asked who with */

static int ask_text(const char *head, const char *line, char *text)     /* INVITE_LEN letters: 1 ok, 0 cancel */
{
	static char tmpl[] = "_____________________________", valid[] = "XXXXXXXXXXXXXXXXXXXXXXXXXXXXX", none[] = "";
	TEDINFO te = { text, tmpl, valid, IBM, 0, TE_LEFT, 0x1180, 0, -1, INVITE_LEN + 1, INVITE_LEN + 1 };
	OBJECT o[6];
	short x, y, w, h, b;
	memset(o, 0, sizeof o);
	for (int i = 0; i < 6; i++) { o[i].ob_next = (short)(i == 5 ? 0 : i + 1); o[i].ob_head = o[i].ob_tail = -1; }
	o[0].ob_next = -1; o[0].ob_head = 1; o[0].ob_tail = 5;
	o[0].ob_type = G_BOX; o[0].ob_state = OS_OUTLINED; o[0].ob_spec.index = 0x00021100L;
	o[0].ob_width = (short)(40 * cw); o[0].ob_height = (short)(9 * ch);
	o[1].ob_type = o[2].ob_type = G_STRING; o[1].ob_spec.free_string = (char *)head; o[2].ob_spec.free_string = (char *)line;
	o[3].ob_type = G_FBOXTEXT; o[3].ob_flags = OF_EDITABLE; o[3].ob_spec.tedinfo = &te;
	o[4].ob_type = o[5].ob_type = G_BUTTON; o[4].ob_spec.free_string = "Join"; o[5].ob_spec.free_string = "Cancel";
	o[4].ob_flags = OF_SELECTABLE | OF_EXIT | OF_DEFAULT; o[5].ob_flags = OF_SELECTABLE | OF_EXIT | OF_LASTOB;
	for (int i = 1; i < 6; i++) {
		o[i].ob_x = (short)(i == 4 ? 18 * cw : i == 5 ? 29 * cw : 2 * cw);
		o[i].ob_y = (short)((i == 1 ? 1 : i == 2 ? 2 : i == 3 ? 4 : 6) * ch + (i > 3 ? ch / 2 : 0));
		o[i].ob_width = (short)(i < 3 ? 36 * cw : i == 3 ? 31 * cw : 9 * cw);
		o[i].ob_height = (short)(i == 3 ? ch + 4 : i > 3 ? ch + ch / 4 : ch);
	}
	(void)none;
	form_center(o, &x, &y, &w, &h);
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
	objc_draw(o, 0, 8, x, y, w, h);
	b = form_do(o, 3) & 0x7FFF;
	form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
	return b == 4;
}

static int invite(char *code)           /* the port is open and the invitation shown: 1, or 0 */
{
	struct netinfo ni;
	struct invite v;
	unsigned char r[10], out[4];
	char b[300];
	int f, e;
	memset(&ni, 0, sizeof ni);
	if (__x86_trap14(X_NET, 0L, &ni) < 0 || !ni.now.ip) { form_alert(1, "[1][This PC has no network now.][  OK  ]"); return 0; }
	if ((f = open("/dev/urandom", O_RDONLY)) < 0) return 0;
	e = (int)read(f, r, sizeof r);
	close(f);
	if (e != sizeof r) return 0;
	redraw();
	unsigned port = 20000 + (r[8] << 8 | r[9]) % 40000;
	graf_mouse(HOURGLASS, NULL);
	e = router_open((unsigned char *)&ni.now.ip, (unsigned char *)&ni.now.gate, (unsigned short)port, out);
	graf_mouse(ARROW, NULL);
	if (e == ROUTER_INSIDE) form_alert(1, "[1][Your provider shares one address|between several homes. Others can|probably not reach this PC: let|somebody else be the host.][  OK  ]");
	if (e == ROUTER_INSIDE) { router_close(); return 0; }
	if (e != ROUTER_OPEN) {
		sprintf(b, "[1][Your router %s|to let others in. The invitation|only works in your home, or over|a VPN.][Go on|Cancel]", e == ROUTER_REFUSES ? "refuses" : "can't be asked");
		if (form_alert(1, b) != 1) return 0;
		memcpy(out, &ni.now.ip, 4);
	}
	memcpy(v.ip, out, 4);
	v.port[0] = (unsigned char)(port >> 8); v.port[1] = (unsigned char)port;
	memcpy(v.secret, r, 8);
	invite_write(code, &v);
	redraw();
	sprintf(b, "[0][The invitation for this game:||%s||Friends choose Join and type it.][Start|Cancel]", code);
	if (form_alert(1, b) == 1) return 1;
	router_close();
	return 0;
}

static int network(struct start *s, char *how)  /* how: what to tell dos/ipx.c. 0: rather not */
{
	static char typed[INVITE_LEN + 1];
	struct start net = *s;
	struct invite v;
	unsigned a[4];
	char c;
	how[0] = 0;
	if (!start_net(&net, 0)) return 1;
	redraw();                               /* (the box before is still there) */
	switch (form_alert(1, "[2][Play alone, or with others over|the network?][Alone|Host|Join]")) {
	case 2:
		redraw();
		switch (form_alert(1, "[2][Where are the others?||At home they find this PC by|themselves. Over the internet they|need an invitation.][Home|Internet|Cancel]")) {
		case 1: break;
		case 2: strcpy(how, "host "); if (!invite(how + 5)) return 0; break;
		default: return 0;
		}
		return start_net(s, 1);
	case 3:
		for (;;) {
			redraw();
			if (!ask_text("Your invitation, or an address.", "Empty: the host is in this home.", typed)) return 0;
			if (!typed[strspn(typed, " ")]) break;
			if (!invite_read(&v, typed) && sscanf(typed, "%u.%u.%u.%u%c", a, a + 1, a + 2, a + 3, &c) != 4) {
				form_alert(1, "[1][That isn't an invitation, or a|letter in it is wrong.][  OK  ]");
				continue;
			}
			sprintf(how, "join %s", typed);
			break;
		}
		return start_net(s, 0);
	}
	return 1;
}

static void play(const char *dir)
{
	char how[INVITE_LEN + 8];
	struct start s;
	char d[300], *p;
	static char tail[130];
	static struct start win;
	int dos = start_find(dir, &s);
	if (pc.fx) (void)start_suit(dir, pc.mhz < 1000);
	/* Quake has both: GOG starts the one for a 3dfx card, and has the other in DOSBox */
	if (start_windows(dir, &win) && (!dos || (pc.fx && form_alert(1, "[2][This game is there twice:|for your 3dfx card, and for|DOS, without it.][3dfx|DOS]") == 1))) {
		redraw();
		if (dos && s.disc[0]) strcpy(win.disc, s.disc);         /* its music */
		s = win;
		dos = 1;
		s.conf[0] = 0;
	}
	if (!dos) {
		form_alert(1, "[1][It isn't clear which program|starts this game. Please look|into its folder.][  OK  ]");
		return;
	}
	how[0] = 0;
	if (s.conf[0] && !network(&s, how)) return;
	if (s.conf[0]) start_keys(dir, &s);
	if (s.conf[0]) { strcpy(s.prog, s.conf); snprintf(s.args, sizeof s.args, "%s%s%s%s%s", s.work, s.speed[0] || how[0] ? "|" : "", s.speed, how[0] ? "|" : "", how); }       /* (it mounts the disc as well) */
	else if (s.disc[0]) {
		long r = __x86_trap14(X_CDIMAGE, 1L, s.disc);
		if (r <= 0) form_alert(1, "[1][This game's CD can't be put|into the CD drive. It may not|run without.][  OK  ]");
		else {
			short m[8] = { SH_WDRAW, gl_apid, 0, (short)r, 0, 0, 0, 0 };
			shel_write(7, 0, 0, (char *)m, NULL);
		}
	}
	snprintf(d, sizeof d, "%s", s.prog);
	p = strrchr(d, '\\');
	if (p) p[p == d + 2] = 0;
	Dsetdrv(d[0] - 'A');
	Dsetpath(d + 2);
	snprintf(tail + 1, sizeof tail - 1, "%s", s.args);
	tail[0] = (char)strlen(tail + 1);
	if (!shel_write(1, 0, 0, s.prog, tail)) form_alert(1, "[1][The game can't be started.][  OK  ]");
	evnt_timer(500);                        /* it takes this folder over */
	Dsetdrv(home[0] - 'A');
	snprintf(d, sizeof d, "%s", home);
	if (strlen(d) > 3) d[strlen(d) - 1] = 0;
	Dsetpath(d + 2);
}

static void fetch_game(const struct game *g, const char *dir)
{
	int bad;
	char b[200], t[40];
	fetching = g->title;
	graf_mouse(HOURGLASS, NULL);
	show_info("Connecting to GOG...");
	bad = gog_init(home) || gog_fetch(g, dir, progress);
	graf_mouse(ARROW, NULL);
	set_folder((snprintf(b, sizeof b, "%s", folder), b));   /* the room that is left */
	look();
	list();
	wind_set_str(win, WF_INFO, info);
	redraw();
	if (bad) {
		if (strcmp(gog_error(), "Stopped")) trouble("The game isn't complete:");
		if (!gog_known()) sign_in();
		return;
	}
	strcpy(b, "[0][");
	snprintf(t, sizeof t, "%.36s", g->title); words(b, t);
	strcat(b, "|is here now, complete and checked.][ Play |Later]");
	if (form_alert(1, b) == 1) play(dir);
}

static void open_game(int i)
{
	char b[400], t[40], s[20], dir[260];
	struct game g;
	int there, a;
	if (i < 0 || i >= n || row[i] < 0) return;
	g = gm[row[i]];
	there = folder_of(&g, dir, sizeof dir);
	strcpy(b, "[0][");
	snprintf(t, sizeof t, "%.36s", g.title); words(b, t);
	strcat(b, "|");
	size_of(&g, s);
	sprintf(b + strlen(b), "%s", g.kind == 'D' ? "A DOS game" : g.kind == 'S' ? "A DOS game, played by ScummVM" : (g.kind && strchr("WGPN", g.kind)) ? "A Windows game" : "A game");
	if (g.year) sprintf(b + strlen(b), " of %d", g.year);
	if (there == 2) snprintf(t, sizeof t, "|In %.34s", dir), strcat(b, t);
	else if (s[0]) sprintf(b + strlen(b), "|About %s%s", s, room >= 0 && g.mb > room ? ": too large|for the free space on the drive" : "");
	strcat(b, there == 2 ? "][ Play |Cancel]" : there ? "|A part of it is here.][Fetch the rest|Cancel]" : "| |");
	if (!there) {
		snprintf(t, sizeof t, "%.36s", g.why[0] ? g.why : g.group == G_TESTED ? "It was tried, and works." : g.group == G_TRY ? "Nobody has tried it yet." : "It should work; nobody has tried yet.");
		words(b, t);
		strcat(b, "][ Fetch |Cancel]");
	}
	a = form_alert(there == 2 || g.group != G_NOT ? 1 : 2, b);
	if (a != 1) return;
	if (there == 2) play(dir);
	else if (todo) form_alert(1, "[1][Please wait until all games|were looked up.][  OK  ]");
	else fetch_game(&g, dir);
}

static void select_row(int i, int step) /* the next game from there */
{
	int v = rows();
	while (i >= 0 && i < n && row[i] < 0) i += step;
	if (i < 0 || i >= n) return;
	sel = i;
	if (i < top) top = i == 1 ? 0 : i;
	if (i >= top + v) top = i - v + 1;
	slider();
	redraw();
}

static void click(short x, short y, short clicks)
{
	GRECT r;
	int i;
	if (wind_find(x, y) != win) return;
	work(&r);
	if (x < r.g_x || x >= r.g_x + r.g_w || y < r.g_y) return;
	if (y < r.g_y + strip()) {
		if (y >= r.g_y + ch + 5) {
			if (x >= r.g_x + r.g_w - IN_W) { sign_or_update(); return; }
			if (!choose_folder()) return;
			look();
		} else if (x < r.g_x + YEAR_X - cw) all = !all;
		else if (x < r.g_x + HERE_X - cw) by_year = !by_year;
		else if (x < r.g_x + FIND_X - cw) only_here = !only_here;
		else if (find[0]) find[0] = 0;
		else return;
		keep_settings();
		again();
		return;
	}
	i = top + (y - r.g_y - strip()) / rowh();
	if (i >= n || row[i] < 0) return;
	if (i != sel) { sel = i; redraw(); }
	if (clicks == 2) open_game(i);
}

static int key(short k)                 /* 1: quit */
{
	int a = k & 0xFF, s = k >> 8 & 0xFF;
	if (a == 17) return 1;                  /* Ctrl-Q */
	if (a == 27 && qwin >= 0) { q_close(); return 0; }
	if (a == 1) { all = !all; keep_settings(); again(); }    /* Ctrl-A */
	else if (a == 15) { by_year = !by_year; keep_settings(); again(); }      /* Ctrl-O */
	else if (a == 9) sign_or_update();             /* Tab, Ctrl-I */
	else if (a == 6) { if (choose_folder()) { look(); again(); } }     /* Ctrl-F */
	else if (a == 13) open_game(sel);
	else if (s == 0x48) select_row(sel < 0 ? 0 : sel - 1, -1);
	else if (s == 0x50) select_row(sel < 0 ? 0 : sel + 1, 1);
	else if (a == 4) { only_here = !only_here; keep_settings(); again(); }   /* Ctrl-D */
	else if (a == 27 || a == 8 || (a >= 32 && a < 127)) {   /* typing searches; Esc: all of them again */
		size_t l = strlen(find);
		if (a == 27) find[0] = 0;
		else if (a == 8) { if (l) find[l - 1] = 0; }
		else if (l < sizeof find - 1 && (l || a != ' ')) { find[l] = (char)a; find[l + 1] = 0; }
		sel = -1;
		again();
		if (find[0]) select_row(0, 1);
	}
	return 0;
}

int main(void)
{
	short in[11], out[57], msg[8], d, x, y, b, k, kr, br, ev;
	GRECT r;
	int quit = 0;
	if (appl_init() < 0) return 1;
	vh = graf_handle(&cw, &ch, &bw, &bh);
	for (d = 0; d < 10; d++) in[d] = 1;
	in[10] = 2;
	v_opnvwk(in, &vh, out);
	graf_mouse(HOURGLASS, NULL);
	this_pc();
	home[0] = (char)('A' + Dgetdrv()); home[1] = ':';
	Dgetpath(home + 2, 0);
	if (home[strlen(home) - 1] != '\\') strcat(home, "\\");
	get_folder();
	d = (short)load();
	graf_mouse(ARROW, NULL);
	if (!d && !(row = malloc(GROUPS * sizeof *row))) return 1;      /* nobody signed in yet */
	list();
	wind_get(0, WF_WORKXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	win = wind_create(KINDS, r.g_x, r.g_y, r.g_w, r.g_h);
	if (win < 0) return 1;
	{
		short W = (short)(90 * cw), H = (short)(r.g_h * 4 / 5);
		if (W > r.g_w - 2 * cw) W = (short)(r.g_w - 2 * cw);
		wind_set_str(win, WF_NAME, " Games ");
		wind_set_str(win, WF_INFO, info);
		wind_open(win, (short)(r.g_x + (r.g_w - W) / 2), (short)(r.g_y + (r.g_h - H) / 3), W, H);
	}
	slider();
	if (!d) sign_or_update();
	while (!quit) {
		ev = evnt_multi((short)(MU_MESAG | MU_BUTTON | MU_KEYBD | (qwin >= 0 || todo ? MU_TIMER : 0)), 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, qwin >= 0 ? 50 : 5, &x, &y, &b, &k, &kr, &br);
		if (qwin >= 0) q_poll();
		else if (todo && (ev & ~MU_TIMER) == 0) look_up();
		if (ev & MU_BUTTON) click(x, y, br);
		if (ev & MU_KEYBD) quit = key(kr);
		if (ev & MU_MESAG) switch (msg[0]) {
		case WM_REDRAW:
			wind_update(BEG_UPDATE);
			r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
			if (msg[3] == qwin) q_draw(&r); else draw(&r);
			wind_update(END_UPDATE);
			break;
		case WM_TOPPED: wind_set(msg[3], WF_TOP, 0, 0, 0, 0); break;
		case WM_CLOSED:
			if (msg[3] == qwin) { q_close(); break; }
			quit = 1;
			break;
		case AP_TERM: quit = 1; break;
		case WM_FULLED: {
			GRECT c, f, p;
			wind_get(win, WF_CURRXYWH, &c.g_x, &c.g_y, &c.g_w, &c.g_h);
			wind_get(win, WF_FULLXYWH, &f.g_x, &f.g_y, &f.g_w, &f.g_h);
			wind_get(win, WF_PREVXYWH, &p.g_x, &p.g_y, &p.g_w, &p.g_h);
			if (c.g_w == f.g_w && c.g_h == f.g_h) f = p;
			wind_set(win, WF_CURRXYWH, f.g_x, f.g_y, f.g_w, f.g_h);
			fit();
			slider();
			redraw();
			break;
		}
		case WM_SIZED: case WM_MOVED:
			if (msg[3] == qwin) { wind_set(qwin, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]); break; }
			if (msg[6] < 50 * cw) msg[6] = (short)(50 * cw);
			if (msg[7] < 10 * ch) msg[7] = (short)(10 * ch);
			wind_get(win, WF_CURRXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
			wind_set(win, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
			fit();
			slider();
			if (msg[6] != r.g_w || msg[7] != r.g_h) redraw();       /* the columns move with the width */
			break;
		case WM_ARROWED:
			scroll(msg[4] == WA_UPPAGE ? top - rows() : msg[4] == WA_DNPAGE ? top + rows() : msg[4] == WA_UPLINE ? top - 1 :
			       msg[4] == WA_DNLINE ? top + 1 : top);
			break;
		case WM_VSLID: scroll((int)((long)msg[4] * (n - rows()) / 1000)); break;
		}
	}
	q_close();
	gog_end();
	wind_close(win);
	wind_delete(win);
	v_clsvwk(vh);
	router_close();
	appl_exit();
	return 0;
}
