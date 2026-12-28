/* for tests/cpanel.sh: opens the control panel, as a click on it in the Desk menu does */
#include <gem.h>
int main(void) { short id, m[8] = { AC_OPEN, 0, 0, 0, 0, 0, 0, 0 }, i; appl_init(); for (i = 0; i < 40 && (id = appl_find("CPANEL  ")) < 0; i++) evnt_timer(200);
 m[1] = gl_apid; for (i = 0; i < 8; i++) { m[3] = m[4] = i; if (id >= 0) appl_write(id, 16, m); } appl_exit(); return id; }
