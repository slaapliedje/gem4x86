/* Asks the home's router to let the others in: a UDP port from outside to this PC (router.c). Addresses as in a packet. */
#ifndef ROUTER_H
#define ROUTER_H
enum { ROUTER_OPEN = 1, ROUTER_SILENT = 0, ROUTER_REFUSES = -1, ROUTER_INSIDE = -2 };   /* INSIDE: open, but its own address isn't one of the internet either */
int router_open(const unsigned char me[4], const unsigned char gate[4], unsigned short port, unsigned char outside[4]);
void router_close(void);                /* shut it again; otherwise the router does after two hours */
#endif
