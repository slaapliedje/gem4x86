/* SUBM.PRG: submenus and what else XGEM has of AES 4.1; its log is C:\SUBM.LOG */
#include <gem.h>
#include <stdio.h>
#include <string.h>
static OBJECT m[40], s1[8], s2[8];
static char t1[] = "  Size          ", t2[] = "  Plain         ", t3[] = "  More          ", u1[] = "  Small         ", u2[] = "  Medium        ", u3[] = "  Other...      ", v1[] = "  Tiny          ", v2[] = "  Huge          ";
static int n; static FILE *f;
static void ob(OBJECT *t, int k, int next, int head, int tail, int type, long spec, int x, int y, int w, int h, int fl)
{ OBJECT *o = &t[k]; o->ob_next = next; o->ob_head = head; o->ob_tail = tail; o->ob_type = type; o->ob_flags = fl; o->ob_state = 0; o->ob_spec.index = spec; o->ob_x = x; o->ob_y = y; o->ob_width = w; o->ob_height = h; }
static void say(int ok, const char *w, long a) { fprintf(f, "%s %s (%ld)\n", ok ? "PASS" : "FAIL", w, a); fflush(f); }
int main(void)
{
	short gw, gh, d, msg[8], o[4], hidx; int i; MENU a, b, q;
	f = fopen("C:\\SUBM.LOG", "w"); appl_init(); graf_handle(&gw, &gh, &d, &d); graf_mouse(ARROW, 0);
	appl_getinfo(9, &o[0], &o[1], &o[2], &o[3]); say(o[0] == 1 && o[1] == 1 && o[3] == 1, "getinfo: menus", o[0]);
	appl_getinfo(13, &o[0], &o[1], &o[2], &o[3]); say(o[0] == 1 && o[1] == 1, "getinfo: objects", o[0]);
	say(objc_sysvar(0, 5, 0, 0, &o[0], &o[1]) && o[0] == 8, "objc_sysvar: the background", o[0]);
	msg[0] = 99; say(appl_read(-1, 16, msg) == 0, "appl_read(-1) does not wait", msg[0]);
	/* root, bar, active, 2 titles, screen, 2 boxes */
	ob(m, 0, -1, 1, 5, G_IBOX, 0, 0, 0, 640, 480, 0); ob(m, 1, 5, 2, 2, G_BOX, 0x1100, 0, 0, 640, gh + 2, 0); ob(m, 2, 1, 3, 4, G_IBOX, 0, 2 * gw, 0, 13 * gw, gh + 3, 0);
	ob(m, 3, 4, -1, -1, G_TITLE, (long)" Subm ", 0, 0, 6 * gw, gh + 3, 0); ob(m, 4, 2, -1, -1, G_TITLE, (long)" Style ", 6 * gw, 0, 7 * gw, gh + 3, 0);
	ob(m, 5, 0, 6, 15, G_IBOX, 0, 0, gh + 3, 640, 300, 0); ob(m, 6, 15, 7, 14, G_BOX, 0xFF1100L, 2 * gw, 0, 20 * gw, 8 * gh, 0);
	ob(m, 7, 8, -1, -1, G_STRING, (long)"  About...", 0, 0, 20 * gw, gh, 0); ob(m, 8, 9, -1, -1, G_STRING, (long)"--------------------", 0, gh, 20 * gw, gh, 0); m[8].ob_state = 8;
	for (i = 9; i < 15; i++) ob(m, i, i == 14 ? 6 : i + 1, -1, -1, G_STRING, (long)"  1", 0, (i - 7) * gh, 20 * gw, gh, 0);
	ob(m, 15, 5, 16, 18, G_BOX, 0xFF1100L, 8 * gw, 0, 16 * gw, 3 * gh, 0); ob(m, 16, 17, -1, -1, G_STRING, (long)t1, 0, 0, 16 * gw, gh, 0); ob(m, 17, 18, -1, -1, G_STRING, (long)t2, 0, gh, 16 * gw, gh, 0); ob(m, 18, 15, -1, -1, G_STRING, (long)t3, 0, 2 * gh, 16 * gw, gh, OF_LASTOB);
	ob(s1, 0, -1, 1, 1, G_IBOX, 0, 0, 0, 200, 200, 0); ob(s1, 1, 0, 2, 4, G_BOX, 0xFF1100L, 0, 0, 16 * gw, 3 * gh, 0);
	ob(s1, 2, 3, -1, -1, G_STRING, (long)u1, 0, 0, 16 * gw, gh, 0); ob(s1, 3, 4, -1, -1, G_STRING, (long)u2, 0, gh, 16 * gw, gh, 0); ob(s1, 4, 1, -1, -1, G_STRING, (long)u3, 0, 2 * gh, 16 * gw, gh, OF_LASTOB);
	ob(s2, 0, -1, 1, 2, G_BOX, 0xFF1100L, 0, 0, 16 * gw, 2 * gh, 0); ob(s2, 1, 2, -1, -1, G_STRING, (long)v1, 0, 0, 16 * gw, gh, 0); ob(s2, 2, 0, -1, -1, G_STRING, (long)v2, 0, gh, 16 * gw, gh, OF_LASTOB);
	menu_bar(m, 1);
	memset(&a, 0, sizeof a); a.mn_tree = s1; a.mn_menu = 1; a.mn_item = 2; memset(&b, 0, sizeof b); b.mn_tree = s2; b.mn_item = 1;
	say(menu_attach(1, m, 16, &a) == 1, "attach", 0); say(menu_attach(1, s1, 4, &b) == 1, "attach to that", 0);
	say(menu_attach(1, m, 18, &a) == 1 && t3[14] == 3, "attach, with its arrow", t3[14]);
	memset(&q, 0, sizeof q); say(menu_attach(0, m, 16, &q) == 1 && q.mn_tree == s1 && q.mn_menu == 1, "inquire", q.mn_menu);
	say(menu_attach(2, m, 18, 0) == 1 && t3[14] == ' ' && menu_attach(0, m, 18, &q) == 0, "remove", t3[14]);
	say(menu_istart(1, s1, 1, 3) == 3 && menu_istart(0, s1, 1, 0) == 3, "istart", 0); menu_istart(1, s1, 1, 2);
	for (n = 0; n < 3; n++) {
		OBJECT *t;
		evnt_mesag(msg);
		if (msg[0] != MN_SELECTED) { n--; if (msg[0] == 50) break; continue; }
		t = *(OBJECT **)&msg[5]; t = (OBJECT *)((unsigned long)(unsigned short)msg[5] << 16 | (unsigned short)msg[6]);
		fprintf(f, "MENU title %d item %d tree %s box %d\n", msg[3], msg[4], t == m ? "menu" : t == s1 ? "sub1" : t == s2 ? "sub2" : "?", msg[7]); fflush(f);
		menu_tnormal(m, msg[3], 1);
	}
	fprintf(f, "END\n"); fclose(f); menu_bar(m, 0); appl_exit(); return 0;
}
