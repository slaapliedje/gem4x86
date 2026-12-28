/* A long wait behind a short one that the mouse cuts off. One source, two
 * programs: TIMER68K.PRG waits 0.3 seconds or for the pointer to move, again
 * and again; TIMERACC.ACC (-DACC) waits 5 seconds and writes to C:\TIMER.OUT
 * how long that took. Atari's AES gave the long wait the rest of the short
 * one's time when that was cut off and began again, and it was over early. */
#include <stdio.h>
#include <gem.h>
#include <osbind.h>

static long hz(void) { return *(volatile long *)0x4ba; }

int main(void)
{
	short d, m[8], id = appl_init();
#ifdef ACC
	long t;
	menu_register(id, "  Timer");
	for (;;) {
		t = Supexec(hz);
		if (evnt_multi(MU_MESAG | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, m, 5000, &d, &d, &d, &d, &d, &d) & MU_MESAG)
			continue;
		t = Supexec(hz) - t;
		if (appl_find("TIMER68K") >= 0) {       /* (not before the program is there) */
			FILE *f = fopen("C:\\TIMER.OUT", "a");
			fprintf(f, "%s %ld\n", t >= 980 && t < 1100 ? "ok" : "FAIL", t);
			fclose(f);
		}
	}
#else
	short x, y, w, h;
	(void)id; (void)m;
	wind_get(0, WF_WORKXYWH, &x, &y, &w, &h);               /* a window: the pointer is ours in it */
	wind_open(wind_create(0, x, y, w, h), x, y, w, h);
	for (;;) {
		graf_mkstate(&x, &y, &d, &d);
		evnt_multi(MU_TIMER | MU_M1, 0, 0, 0, 1, x, y, 1, 1, 0, 0, 0, 0, 0, m, 300, &d, &d, &d, &d, &d, &d);
	}
#endif
	return 0;
}
