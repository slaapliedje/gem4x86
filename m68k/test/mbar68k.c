/* A window for a few seconds, no menu. With the pointer on the empty menu bar
 * the program must still end, and the desktop come back (tests/m68k.sh). */
#include <gem.h>
int main(void)
{
	short x, y, w, h, win;
	appl_init();
	wind_get(0, WF_WORKXYWH, &x, &y, &w, &h);
	win = wind_create(NAME, x, y, w, h);
	wind_set_str(win, WF_NAME, "MBAR68K");
	wind_open(win, x + 40, y + 40, w - 200, h - 200);
	evnt_timer(7000);
	wind_close(win);
	wind_delete(win);
	appl_exit();
	return 0;
}
