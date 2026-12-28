/* ACCTEST.ACC: a desk accessory for the B4 test (tests/desk.py). It adds
 * itself to the Desk menu and shows an alert each time it is chosen,
 * reporting each step on AUX. An accessory never returns from main. */
#include "tos.h"
#include "aes.h"

LONG bios(WORD fn, ...);                /* apps/lib/crt0.S */

static void report(const char *fmt, ...)
{
	char buf[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	for (const char *p = buf; *p; p++)
		bios(3, 1, (WORD)*p);           /* Bconout(AUX) */
}

int main(void)
{
	short msg[8];
	short id = appl_init();
	short menu = menu_register(id, "  ACC test");

	report("ACCTEST app %d id %d menu %d\n", _app, id, menu);
	for (;;) {
		evnt_mesag(msg);
		if (msg[0] == AC_OPEN && msg[4] == menu) {
			short b = form_alert(1, "[1][ACCTEST alert][ OK ]");
			report("ACCTEST open %d\n", b);
		}
	}
}
