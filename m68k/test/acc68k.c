/*
 * ACC68K.ACC: a 68000 desk accessory. Reports to C:\ACC68K.OUT what it finds
 * when it is loaded and each time it is opened from the menu. It draws with
 * Line-A and keeps a timer hook across the programs that come and go.
 */
#include <stdio.h>
#include <string.h>
#include <gem.h>
#include <osbind.h>
#include <mint/basepage.h>

extern short _app;
static volatile long ticks;
__asm__("	.text\n_h_etv:	addq.l	#1,_ticks\n	move.l	_old_etv,-(%sp)\n	rts\n");
extern void h_etv(void);
long old_etv;

static void report(const char *s)
{
	int h = Fopen("C:\\ACC68K.OUT", 1);
	if (h < 0)
		h = Fcreate("C:\\ACC68K.OUT", 0);
	Fseek(0L, h, 2);
	Fwrite(h, strlen(s), s);
	Fclose(h);
}

int main(void)
{
	short msg[8], ev, d, id = appl_init(), menu = menu_register(id, "  68000 accessory");
	char b[80];
	long last = 0;
	int opens = 0;

	Fdelete("C:\\ACC68K.OUT");
	old_etv = (long)Setexc(0x100, h_etv);
	report(!_app && _base->p_parent == 0 && id > 0 && menu >= 0 ? "loaded ok\r\n" : "loaded FAIL\r\n");
	for (;;) {
		ev = evnt_multi(MU_MESAG | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, msg, 1000, &d, &d, &d, &d, &d, &d);
		if ((ev & MU_MESAG) && msg[0] == AC_OPEN && msg[4] == menu) {
			void *p = (void *)Malloc(20000L);
			long t = ticks;
			memset(p, 0x55, 20000);
			sprintf(b, "open %d: %s\r\n", ++opens, p && t > last ? "ok" : "FAIL");
			last = t;
			report(b);
			form_alert(1, "[1][68000 accessory][ OK ]");
			Mfree(p);
		}
	}
}
