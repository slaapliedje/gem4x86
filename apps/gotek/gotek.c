/* GOTEK.APP: the images on the USB stick of a Gotek (FlashFloppy) in drive A:,
 * in a window. A double click opens a folder, or puts the image into the drive. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include <gem.h>
#include "stick.h"

#define KINDS (NAME | INFO | CLOSER | FULLER | MOVER | SIZER | UPARROW | DNARROW | VSLIDE)
#define MAXITEM 1000
#define MAXDEPTH 16

static short vh, win = -1, cw, ch, bw, bh;
static struct item *it;
static int n, top, sel = -1, depth;
static struct { u32 clus; int top, sel; char name[64]; } path[MAXDEPTH];       /* [0]: the root */
static int recent;                      /* the list shows the slots */
static char title[80], info[200], inside[60];

/* ---- the folders read before, in GOTEK.DIR beside the program ------------- */
static struct folder { u32 clus; int n; struct item *it; } seen[200];
static int nseen;
#define MAGIC 0x474B4432                /* and the size of an entry: another version's file is no use */

static void seen_load(void)
{
	u32 h[2];
	FILE *f = fopen("GOTEK.DIR", "rb");
	if (!f) return;
	if (fread(h, 4, 2, f) == 2 && h[0] == MAGIC && h[1] == sizeof(struct item))
		while (nseen < 200 && fread(h, 4, 2, f) == 2 && h[1] <= MAXITEM) {
			struct item *p = malloc((h[1] + 1) * sizeof *p);
			if (!p || fread(p, sizeof *p, h[1], f) != h[1]) { free(p); break; }
			seen[nseen++] = (struct folder){ h[0], (int)h[1], p };
		}
	fclose(f);
}

static void seen_save(void)
{
	u32 h[2] = { MAGIC, sizeof(struct item) };
	FILE *f = fopen("GOTEK.DIR", "wb");
	if (!f) return;
	fwrite(h, 4, 2, f);
	for (int i = 0; i < nseen; i++) {
		h[0] = seen[i].clus; h[1] = (u32)seen[i].n;
		fwrite(h, 4, 2, f);
		fwrite(seen[i].it, sizeof(struct item), (size_t)seen[i].n, f);
	}
	fclose(f);
}

static void seen_forget(void)
{
	while (nseen) free(seen[--nseen].it);
}

static int folder(u32 clus)             /* into it[] */
{
	int r;
	for (int i = 0; i < nseen; i++)
		if (seen[i].clus == clus) {
			memcpy(it, seen[i].it, (size_t)seen[i].n * sizeof *it);
			return seen[i].n;
		}
	r = fs_dir(clus, it, MAXITEM);
	if (r >= 0 && nseen < 200) {
		struct item *p = malloc(((size_t)r + 1) * sizeof *p);
		if (p) {
			memcpy(p, it, (size_t)r * sizeof *p);
			seen[nseen++] = (struct folder){ clus, r, p };
			seen_save();
		}
	}
	return r;
}

static int rowh(void) { return ch + 2; }

static void work(GRECT *r) { wind_get(win, WF_WORKXYWH, &r->g_x, &r->g_y, &r->g_w, &r->g_h); }
static int rows(void) { GRECT r; work(&r); return r.g_h / rowh(); }

static void alert(const char *a, int e)
{
	char b[200];
	static const char *const why[] = { "", "The Gotek could not be read.", "Writing to the stick failed.",
		"No Gotek with FlashFloppy|answers in drive A:.|Is a stick in it?", "Its stick has no FAT|file system I know.",
		"The stick has no slot file,|HXCSDFE.CFG version 2, so|no image can be chosen.", "There is not enough memory." };
	sprintf(b, "[1][%s%s][  OK  ]", a, e ? why[-e] : "");
	graf_mouse(ARROW, NULL);
	form_alert(1, b);
}

static void name_of(char *d, const char *s, int max)    /* fits in max characters */
{
	int l = (int)strlen(s);
	if (max < 8) max = 8;
	if (max > 126) max = 126;
	if (l <= max) { strcpy(d, s); return; }
	int a = (max - 3) * 2 / 3, b = max - 3 - a;             /* its end tells the disks of a set apart */
	memcpy(d, s, (size_t)a);
	strcpy(d + a, "...");
	strcpy(d + a + 3, s + l - b);
}

static void size_of(char *d, u32 s) { sprintf(d, "%lu KB", (unsigned long)(s + 512) / 1024); }

static void draw(const GRECT *clip)
{
	GRECT w, r;
	short p[8], d;
	char b[140];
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
			v_bar(vh, p);
			vswr_mode(vh, MD_TRANS);
			vst_alignment(vh, 0, 5, &d, &d);
			vst_color(vh, G_BLACK);
			for (int i = top; i < n; i++) {
				short y = (short)(w.g_y + (i - top) * rowh());
				if (y >= w.g_y + w.g_h) break;
				if (y + rowh() <= r.g_y || y >= r.g_y + r.g_h) continue;
				int chars = w.g_w / cw - 14;
				if (it[i].dir) {                /* a small folder */
					short f[10] = { (short)(w.g_x + cw / 2), (short)(y + 4), (short)(w.g_x + cw / 2 + 5), (short)(y + 4),
					                (short)(w.g_x + cw / 2 + 7), (short)(y + 6), (short)(w.g_x + cw / 2 + 14), (short)(y + 6),
					                (short)(w.g_x + cw / 2 + 14), (short)(y + ch - 2) };
					short g[8] = { f[8], f[9], f[0], f[9], f[0], f[1], f[0], f[1] };
					v_pline(vh, 5, f);
					v_pline(vh, 3, g);
				}
				name_of(b, it[i].name, chars);
				v_gtext(vh, (short)(w.g_x + 3 * cw), (short)(y + 1), b);
				if (!it[i].dir && it[i].size) {
					size_of(b, it[i].size);
					v_gtext(vh, (short)(w.g_x + w.g_w - ((int)strlen(b) + 1) * cw), (short)(y + 1), b);
				}
				if (i == sel) {
					p[0] = w.g_x; p[1] = y; p[2] = (short)(w.g_x + w.g_w - 1); p[3] = (short)(y + rowh() - 1);
					vswr_mode(vh, MD_XOR);
					vsf_color(vh, G_BLACK);
					v_bar(vh, p);
					vswr_mode(vh, MD_TRANS);
				}
			}
			if (!n) v_gtext(vh, (short)(w.g_x + 2 * cw), (short)(w.g_y + ch), recent ? "No image has been used yet." : "No disk images here.");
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

static void scroll(int t)
{
	int v = rows();
	if (t > n - v) t = n - v;
	if (t < 0) t = 0;
	if (t == top) return;
	top = t;
	slider();
	redraw();
}

static void names(void)
{
	int l;
	strcpy(title, " Gotek: ");
	if (recent) strcat(title, "used before");
	else for (int i = 0; i <= depth; i++) {
		l = (int)strlen(title);
		if (l + strlen(path[i].name) < 70) { strcat(title, path[i].name); if (i && i < depth) strcat(title, "\\"); }
	}
	strcat(title, " ");
	wind_set_str(win, WF_NAME, title);
	sprintf(info, " In the drive: %s", inside[0] ? inside : "no image");
	wind_set_str(win, WF_INFO, info);
}

static void show_inside(void)
{
	struct slot s;
	inside[0] = 0;
	if (cfg_current() > 0 && !cfg_slot(cfg_current(), &s)) strcpy(inside, s.name);
}

static int load(void)                   /* the folder path[depth], or the slots */
{
	int r;
	graf_mouse(HOURGLASS, NULL);
	if (recent) {
		struct slot s;
		n = 0;
		for (int i = 1; i <= NRECENT; i++) {
			if ((r = cfg_slot(i, &s))) { n = 0; break; }
			if (!s.name[0]) continue;
			memset(&it[n], 0, sizeof it[n]);
			sprintf(it[n].name, "%s.%.3s", s.name, s.raw);
			memcpy(it[n].ext, s.raw, 3);
			it[n].attr = s.raw[3];
			it[n].clus = le32(s.raw + 4);
			it[n].size = le32(s.raw + 8);
			n++;
		}
		r = n;
	} else {
		r = folder(path[depth].clus);
		n = r < 0 ? 0 : r;
	}
	graf_mouse(ARROW, NULL);
	if (r < 0) alert("", r);
	return r;
}

static void show(int t, int s)
{
	top = 0;
	sel = s < n ? s : -1;
	names();
	{ int v = rows(); if (t > n - v) t = n - v; if (t > 0) top = t; }
	slider();
	redraw();
}

static void up(void)
{
	if (recent) { recent = 0; load(); show(path[depth].top, path[depth].sel); return; }
	if (!depth) return;
	depth--;
	load();
	show(path[depth].top, path[depth].sel);
}

static void insert(int i)               /* the image into the drive */
{
	char b[200], m[40];
	int r;
	graf_mouse(HOURGLASS, NULL);
	if (!recent) {                          /* the list may be from another day */
		r = fs_same(&it[i]);
		if (r == 0) {
			graf_mouse(ARROW, NULL);
			form_alert(1, "[1][The files on the stick have|changed. I read them again.][  OK  ]");
			seen_forget();
			depth = 0;
			load();
			show(0, -1);
			return;
		}
		if (r < 0) { alert("", r); return; }
	}
	r = cfg_choose(&it[i]);
	if (!r) gk_leave();
	graf_mouse(ARROW, NULL);
	if (r) { alert("", r); return; }
	show_inside();
	names();
	if (recent) { load(); show(0, 0); }
	name_of(m, it[recent ? 0 : i].name, 28);
	sprintf(b, "[0][%s|is now in drive A:.][  OK  ]", m);
	form_alert(1, b);
}

static void open_item(int i)
{
	if (i < 0 || i >= n) return;
	if (!it[i].dir) { insert(i); return; }
	if (depth + 1 >= MAXDEPTH) return;
	path[depth].top = top;
	path[depth].sel = i;
	depth++;
	path[depth].clus = it[i].clus;
	name_of(path[depth].name, it[i].name, 30);
	load();
	show(0, -1);
}

static void select_item(int i)
{
	int v = rows();
	if (i < 0) i = 0;
	if (i >= n) i = n - 1;
	if (i < 0) return;
	sel = i;
	if (i < top) top = i;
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
	i = top + (y - r.g_y) / rowh();
	if (x < r.g_x || x >= r.g_x + r.g_w || y < r.g_y || i >= n) return;
	if (i != sel) { sel = i; redraw(); }
	if (clicks == 2) open_item(i);
}

static int key(short k)                 /* 1: quit */
{
	int a = k & 0xFF, s = k >> 8 & 0xFF;
	if (a == 17) return 1;                  /* Ctrl-Q */
	if (a == 13) open_item(sel);
	else if (a == 8 || a == 27) up();       /* Backspace, Esc: the folder above */
	else if (s == 0x3F) {                   /* F5: read the stick again */
		seen_forget();
		if (recent) recent = 0;
		depth = 0;
		load();
		show(0, -1);
	}
	else if (s == 0x48) select_item(sel < 0 ? 0 : sel - 1);
	else if (s == 0x50) select_item(sel + 1);
	else if (a == 9) {                      /* Tab: the images used before, and back */
		if (recent) up();
		else { path[depth].top = top; path[depth].sel = sel; recent = 1; load(); show(0, n ? 0 : -1); }
	} else if (a > 32 && a < 127) {         /* a letter: the first name with it, after this one */
		for (int j = 1; j <= n; j++) {
			int i = (sel + j + n) % n, c = it[i].name[0];
			if ((c | 32) == (a | 32)) { select_item(i); break; }
		}
	}
	return 0;
}

int main(void)
{
	short in[11], out[57], msg[8], d, x, y, b, k, kr, br, ev;
	GRECT r;
	int e, quit = 0;
	if (appl_init() < 0) return 1;
	vh = graf_handle(&cw, &ch, &bw, &bh);
	for (d = 0; d < 10; d++) in[d] = 1;
	in[10] = 2;
	v_opnvwk(in, &vh, out);
	it = malloc(MAXITEM * sizeof *it);
	graf_mouse(HOURGLASS, NULL);
	e = !it ? GK_NOMEM : gk_open(0);
	if (!e) e = fs_mount();
	if (!e && (e = cfg_open()) == GK_NOCFG) { alert("", e); e = 0; }
	graf_mouse(ARROW, NULL);
	if (e) {
		alert("", e);
		gk_leave();
		v_clsvwk(vh);
		appl_exit();
		return 1;
	}
	strcpy(path[0].name, "\\");
	seen_load();
	show_inside();
	wind_get(0, WF_WORKXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	win = wind_create(KINDS, r.g_x, r.g_y, r.g_w, r.g_h);
	if (win < 0) return 1;
	{
		short W = (short)(56 * cw), H = (short)(r.g_h * 3 / 4);
		if (W > r.g_w) W = r.g_w;
		names();
		wind_open(win, (short)(r.g_x + (r.g_w - W) / 2), (short)(r.g_y + (r.g_h - H) / 3), W, H);
	}
	load();
	show(0, -1);
	while (!quit) {
		ev = evnt_multi(MU_MESAG | MU_BUTTON | MU_KEYBD, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, 0, &x, &y, &b, &k, &kr, &br);
		if (ev & MU_BUTTON) click(x, y, br);
		if (ev & MU_KEYBD) quit = key(kr);
		if (ev & MU_MESAG) switch (msg[0]) {
		case WM_REDRAW:
			wind_update(BEG_UPDATE);
			r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
			draw(&r);
			wind_update(END_UPDATE);
			break;
		case WM_TOPPED: wind_set(win, WF_TOP, 0, 0, 0, 0); break;
		case WM_CLOSED:                         /* the folder above; in the root the end */
			if (depth || recent) up(); else quit = 1;
			break;
		case AP_TERM: quit = 1; break;
		case WM_FULLED: {
			GRECT c, f, p;
			wind_get(win, WF_CURRXYWH, &c.g_x, &c.g_y, &c.g_w, &c.g_h);
			wind_get(win, WF_FULLXYWH, &f.g_x, &f.g_y, &f.g_w, &f.g_h);
			wind_get(win, WF_PREVXYWH, &p.g_x, &p.g_y, &p.g_w, &p.g_h);
			if (c.g_w == f.g_w && c.g_h == f.g_h) f = p;
			wind_set(win, WF_CURRXYWH, f.g_x, f.g_y, f.g_w, f.g_h);
			slider();
			break;
		}
		case WM_SIZED: case WM_MOVED:
			if (msg[6] < 30 * cw) msg[6] = (short)(30 * cw);
			if (msg[7] < 8 * ch) msg[7] = (short)(8 * ch);
			wind_set(win, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
			if (top > n - rows()) { top = n - rows() < 0 ? 0 : n - rows(); redraw(); }
			slider();
			break;
		case WM_ARROWED:
			scroll(msg[4] == WA_UPPAGE ? top - rows() : msg[4] == WA_DNPAGE ? top + rows() : msg[4] == WA_UPLINE ? top - 1 :
			       msg[4] == WA_DNLINE ? top + 1 : top);
			break;
		case WM_VSLID: scroll((int)((long)msg[4] * (n - rows()) / 1000)); break;
		}
	}
	wind_close(win);
	wind_delete(win);
	gk_leave();
	v_clsvwk(vh);
	appl_exit();
	return 0;
}
