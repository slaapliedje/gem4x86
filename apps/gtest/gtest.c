/* GTEST.PRG: a GEM program for the B4 test (tests/desk.py starts it from
 * the desktop). It opens a window, shows an alert and the file selector, and
 * reports each step on AUX, which gem4x86 copies to the log.
 * B6: built with the SDK (gemlib and mintlib) rather than apps/lib. It also
 * reads the window's title back with wind_get_ptr: wind_set_str and
 * wind_get_ptr pass the title's address in an int_in/int_out word pair,
 * high word first (gemlib's aes_intin_setptr/aes_intout_getptr on x86). */
#include <stdio.h>
#include <stdarg.h>
#include <gem.h>
#include <mint/osbind.h>

static void report(const char *fmt, ...)
{
	char buf[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	for (const char *p = buf; *p; p++)
		Bconout(1, *p);                 /* AUX */
}

int main(void)
{
	short id = appl_init(), wc, hc, wb, hb, x, y, w, h, button;
	char path[128] = "C:\\*.*", file[16] = "HELLO.TXT";
	void *title = NULL;

	report("GTEST appl_init %d version %04x\n", id, (unsigned short)aes_global[0]);
	if (id < 0)
		return 1;
	graf_handle(&wc, &hc, &wb, &hb);
	graf_mouse(ARROW, NULL);
	wind_get(0, WF_WORKXYWH, &x, &y, &w, &h);
	short win = wind_create(NAME | MOVER | CLOSER, x, y, w, h);
	wind_set_str(win, WF_NAME, " GTEST WINDOW ");
	wind_open(win, x + w / 4, y + h / 8, w / 2, h / 2);
	report("GTEST window %d desk %d %d %d %d char %d %d\n", win, x, y, w, h, wc, hc);
	wind_get_ptr(win, WF_NAME, &title);
	char name[32] = "(none)";
	if (title) {                    /* the AES's own memory: read it in supervisor mode */
		long ssp = Super(0L);
		snprintf(name, sizeof name, "%s", (const char *)title);
		SuperToUser(ssp);
	}
	report("GTEST title [%s]\n", name);
	evnt_timer(300);
	short b = form_alert(2, "[1][GTEST alert|second line][ One | Two ]");
	report("GTEST alert %d\n", b);
	fsel_exinput(path, file, &button, "GTEST selector");
	report("GTEST fsel %d %s %s\n", button, path, file);
	wind_close(win);
	wind_delete(win);
	appl_exit();
	report("GTEST done\n");
	return 0;
}
