/* The hosted kernel has no network: every socket call says so. */
#include <tos/inet.h>
#include <tos/arch.h>
#include <tos/random.h>
ULONG arch_random(int i) { return arch_gettime() + (ULONG)i; }  /* (nothing secret here) */
#define NO { return -312; }                     /* ENETDOWN */
bool inet_there(void) { return false; }
long inet_socket(int t) { (void)t; NO }
void inet_close(int s) { (void)s; }
long inet_bind(int s, unsigned long ip, unsigned short p) { (void)s; (void)ip; (void)p; NO }
long inet_connect(int s, unsigned long ip, unsigned short p) { (void)s; (void)ip; (void)p; NO }
long inet_connected(int s) { (void)s; NO }
long inet_listen(int s, int b) { (void)s; (void)b; NO }
long inet_accept(int s) { (void)s; NO }
long inet_send(int s, const void *p, long n, bool to, unsigned long ip, unsigned short port) { (void)s; (void)p; (void)n; (void)to; (void)ip; (void)port; NO }
long inet_recv(int s, void *p, long n, bool peek, unsigned long *ip, unsigned short *port) { (void)s; (void)p; (void)n; (void)peek; (void)ip; (void)port; NO }
long inet_avail(int s) { (void)s; return 0; }
bool inet_ready(int s, bool w) { (void)s; (void)w; return true; }
long inet_error(int s) { (void)s; return 0; }
long inet_name(int s, bool peer, unsigned long *ip, unsigned short *port) { (void)s; (void)peer; (void)ip; (void)port; NO }
long inet_shutdown(int s, int how) { (void)s; (void)how; NO }
long inet_option(int s, int o, bool on) { (void)s; (void)o; (void)on; NO }
int inet_type(int s) { (void)s; return 0; }
unsigned long inet_dns(void) { return 0; }
