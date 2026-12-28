/* GOOD.PRG and BAD.PRG (tests/xgem.sh): is one program's memory safe from
 * another's while the AES runs inside both of them (XGEM)? GOOD keeps a private
 * block and has a window; BAD makes AES calls, then writes into GOOD's block.
 * BAD must be ended by the kernel, and GOOD must find its block as it was. */
#include <stdio.h>
#include <string.h>
#include <gem.h>
#include <mint/osbind.h>
#include <mint/mintbind.h>

#define N 4096

static void say(const char *s)
{
	long f = Fopen("C:\\PAIR.TXT", 1);
	if (f < 0)
		f = Fcreate("C:\\PAIR.TXT", 0);
	if (f < 0)
		return;
	(void)Fseek(0, (short)f, 2);
	(void)Fwrite((short)f, (long)strlen(s), s);
	(void)Fclose((short)f);
}

#ifdef GOOD
int main(void)
{
	static char *block;
	char line[80];
	short win, i, bad = 0, k;
	GRECT r;
	long f;
	appl_init();
	block = (char *)Mxalloc(N, 0x13);               /* private, whatever the header says */
	memset(block, 0x5A, N);
	wind_get_grect(0, WF_WORKXYWH, &r);
	win = wind_create_grect(NAME | MOVER, &r);
	wind_set_str(win, WF_NAME, "GOOD");             /* a title the AES reads in this program's memory */
	r.g_x += 300; r.g_y += 200; r.g_w = 200; r.g_h = 100;
	wind_open_grect(win, &r);
	f = Fcreate("C:\\ADDR.BIN", 0);
	(void)Fwrite((short)f, 4, &block);
	(void)Fclose((short)f);
	for (i = 0; i < 60; i++)
		evnt_timer(100);
	for (k = 0; k < N; k++)
		bad |= block[k] != 0x5A;
	sprintf(line, "GOOD: my block is %s\r\n", bad ? "DAMAGED" : "as it was");
	say(line);
	wind_close(win);
	wind_delete(win);
	appl_exit();
	return 0;
}
#else
int main(void)
{
	char *victim = 0;
	short i, d, x, y;
	GRECT r;
	long f, n = 0;
	appl_init();
	for (i = 0; i < 50 && n != 4; i++) {
		evnt_timer(100);
		f = Fopen("C:\\ADDR.BIN", 0);
		if (f >= 0) {
			n = Fread((short)f, 4, &victim);
			(void)Fclose((short)f);
		}
	}
	for (i = 0; i < 2000; i++) {                    /* in and out of the AES */
		wind_get_grect(0, WF_WORKXYWH, &r);
		graf_mkstate(&x, &y, &d, &d);
	}
	say(n == 4 ? "BAD: writing\r\n" : "BAD: no address\r\n");
	memset(victim, 0, N);
	say("BAD: it let me\r\n");
	appl_exit();
	return 0;
}
#endif
