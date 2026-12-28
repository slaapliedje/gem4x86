/* TOOL.PRG: a window with a toolbar (WF_TOOLBAR) that takes files dropped on it; its log is C:\TOOL.LOG */
#include <gem.h>
#include <osbind.h>
#include <mintbind.h>
#include <stdio.h>
#include <string.h>
static OBJECT tb[8]; static FILE *f;
static void ob(int k, int next, int head, int tail, int type, long spec, int x, int y, int w, int h, int fl)
{ OBJECT *o = &tb[k]; o->ob_next = next; o->ob_head = head; o->ob_tail = tail; o->ob_type = type; o->ob_flags = fl; o->ob_state = 0; o->ob_spec.index = spec; o->ob_x = x; o->ob_y = y; o->ob_width = w; o->ob_height = h; }
static void say(int ok, const char *w, long a) { fprintf(f, "%s %s (%ld)\n", ok ? "PASS" : "FAIL", w, a); fflush(f); }
static short vh;
static void redraw(short w, short *m)
{
	GRECT r, d = { m[4], m[5], m[6], m[7] }; short p[4];
	wind_update(BEG_UPDATE); graf_mouse(M_OFF, 0); wind_get_grect(w, WF_FIRSTXYWH, &r); vsf_interior(vh, 1); vsf_color(vh, 6);
	while (r.g_w && r.g_h) { if (rc_intersect(&d, &r)) { p[0] = r.g_x; p[1] = r.g_y; p[2] = r.g_x + r.g_w - 1; p[3] = r.g_y + r.g_h - 1; vs_clip(vh, 1, p); vr_recfl(vh, p); } wind_get_grect(w, WF_NEXTXYWH, &r); }
	graf_mouse(M_ON, 0); wind_update(END_UPDATE);
}
static void dropped(short *m)
{
	char p[] = "U:\\PIPE\\DRAGDROP.AA", c = 0, t[32] = "ARGS", h[200], *d; short n; long l, fd;
	p[17] = m[7] >> 8; p[18] = m[7]; fd = Fopen(p, 2); if (fd < 0) { say(0, "drop: the pipe", fd); return; }
	Fwrite(fd, 1, &c); Fwrite(fd, 32, t); Fread(fd, 2, &n); Fread(fd, n, h); memcpy(&l, h + 4, 4);
	fprintf(f, "DROP type %.4s, %ld bytes, name %s, ", h, l, h + 8); Fwrite(fd, 1, &c); d = (char *)Malloc(l + 1); l = Fread(fd, l, d); d[l] = 0; fprintf(f, "data [%s]\n", d); fflush(f); Mfree(d); Fclose(fd);
	fd = Fcreate("C:\\NEWONE.TXT", 0); Fwrite(fd, 5, "hello"); Fclose(fd);        /* and the desktop is told */
	{ short w[8] = { 72, aes_global[2], 0, 2, 0, 0, 0, 0 }; appl_write(0, 16, w); }
}
int main(void)
{
	short gw, gh, d, m[8], w, i, in[11], out[57], a, b, c, e; GRECT wk, tr; int go = 1;
	f = fopen("C:\\TOOL.LOG", "w"); appl_init(); vh = graf_handle(&gw, &gh, &d, &d); graf_mouse(ARROW, 0); for (i = 0; i < 10; i++) in[i] = 1; in[10] = 2; v_opnvwk(in, &vh, out);
	ob(0, -1, 1, 3, G_BOX, 0x00001178L, 0, 0, 100, gh + 8, OF_FL3DBAK);
	ob(1, 2, -1, -1, G_BUTTON, (long)"Bold", 4, 3, 8 * gw, gh + 2, OF_SELECTABLE | OF_TOUCHEXIT | OF_FL3DACT); ob(2, 3, -1, -1, G_BUTTON, (long)"Italic", 12 + 8 * gw, 3, 8 * gw, gh + 2, OF_SELECTABLE | OF_TOUCHEXIT | OF_FL3DACT); ob(3, 0, -1, -1, G_STRING, (long)"A toolbar", 30 + 16 * gw, 4, 9 * gw, gh, OF_LASTOB);
	w = wind_create(NAME | CLOSER | MOVER | SIZER | SMALLER | INFO, 0, 19, 640, 460); wind_set_str(w, WF_NAME, " Tools "); wind_set_str(w, WF_INFO, " The info line, in the program's colours");
	wind_open(w, 200, 100, 380, 220); wind_get_grect(w, WF_WORKXYWH, &wk);
	say(wind_set(w, 30, (short)((long)tb >> 16), (short)(long)tb, 0, 0) == 1, "WF_TOOLBAR", 0);
	{ GRECT n; wind_get_grect(w, WF_WORKXYWH, &n); say(n.g_y == wk.g_y + gh + 9 && n.g_h == wk.g_h - gh - 9, "the work area below it", n.g_y - wk.g_y); }
	wind_get(w, 30, &a, &b, &c, &e); say(((long)(unsigned short)a << 16 | (unsigned short)b) == (long)tb, "wind_get WF_TOOLBAR", 0);
	wind_get(w, 31, &tr.g_x, &tr.g_y, &tr.g_w, &tr.g_h); say(tr.g_y == wk.g_y && tr.g_w == wk.g_w && tr.g_h == gh + 9, "WF_FTOOLBAR", tr.g_h);
	wind_set(w, WF_COLOR, 5, 0x1271, 0x1271, 0);
	while (go) {
		evnt_mesag(m);
		switch (m[0]) {
		case WM_REDRAW: redraw(w, m); break;
		case WM_MOVED: case WM_SIZED: wind_set(w, WF_CURRXYWH, m[4], m[5], m[6], m[7]); wind_get_grect(w, WF_WORKXYWH, &wk); fprintf(f, "MOVED bar at %d %d work at %d\n", tb[0].ob_x, tb[0].ob_y, wk.g_y); fflush(f); break;
		case WM_ICONIFY: wind_set(w, WF_ICONIFY, m[4], m[5], m[6], m[7]); wind_get_grect(w, WF_WORKXYWH, &wk); fprintf(f, "ICON work %d high\n", wk.g_h); fflush(f); break;
		case WM_UNICONIFY: wind_set(w, WF_UNICONIFY, m[4], m[5], m[6], m[7]); break;
		case WM_TOPPED: wind_set(w, WF_TOP, 0, 0, 0, 0); break;
		case 37: fprintf(f, "TOOLBAR window %s object %d clicks %d\n", m[3] == w ? "ok" : "?", m[4], m[5]); fflush(f);
			tb[m[4]].ob_state ^= 1; wind_update(BEG_UPDATE); wind_get_grect(w, 31, &tr); while (tr.g_w && tr.g_h) { objc_draw(tb, 0, 8, tr.g_x, tr.g_y, tr.g_w, tr.g_h); wind_get_grect(w, 32, &tr); } wind_update(END_UPDATE); break;
		case 63: dropped(m); break;
		case WM_CLOSED: go = 0; break;
		}
	}
	fprintf(f, "END\n"); fclose(f); wind_close(w); wind_delete(w); v_clsvwk(vh); appl_exit(); return 0;
}
