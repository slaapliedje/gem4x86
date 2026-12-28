/* for tests/cpanel.sh: what the clock and the network's settings are, some seconds after the start */
#include <stdio.h>
#include <gem.h>
#include <osbind.h>
#include "../../include/tos/netinfo.h"
extern long __x86_trap14(long op, ...);
int main(void)
{
	struct netinfo n; struct netserv s; int i;
	appl_init();
	for (i = 0; i < 100; i++) { evnt_timer(100); __x86_trap14((long)X_NET, 2L, &s); if (s.state == CLOCK_SET) break; }
	__x86_trap14((long)X_NET, 0L, &n);
	FILE *f = fopen("C:\\CLOCK.LOG", "w");
	unsigned long t = Gettime(), a = n.now.ip, g = (unsigned long)Tgetdate() << 16 | (unsigned short)Tgettime();
	fprintf(f, "%ld.%ld.%ld.%ld fixed %d state %d %ld-%02ld-%02ld %02ld:%02ld gemdos %s\n", a & 255, a >> 8 & 255, a >> 16 & 255, a >> 24, n.fixed, s.state,
	        (t >> 25) + 1980, t >> 21 & 15, t >> 16 & 31, t >> 11 & 31, t >> 5 & 63, (g ^ t) >> 5 ? "differs" : "same");
	fclose(f); appl_exit(); return 0;
}
