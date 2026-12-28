/* TCP and UDP for programs: arch/pc/net/inet.c, over lwIP, for gemdos/sockets.c.
 * A socket is a number from 0. Nothing here waits: what can't be done now is
 * INET_AGAIN, and inet_wake is called (from an interrupt) when that may have
 * changed. Addresses and ports are in network order. Errors are MiNT's. */
#ifndef TOS_INET_H
#define TOS_INET_H
#include <stdbool.h>

#define INET_NSOCK 48
enum { INET_TCP = 1, INET_UDP = 2 };
enum { INET_AGAIN = -326, INET_INPROGRESS = -325 };
enum { INET_NODELAY = 1, INET_KEEPALIVE, INET_REUSE, INET_BROADCAST };

bool inet_there(void);                                          /* a network card */
long inet_socket(int type);
void inet_close(int s);
long inet_bind(int s, unsigned long ip, unsigned short port);
long inet_connect(int s, unsigned long ip, unsigned short port);        /* INET_INPROGRESS: under way */
long inet_connected(int s);                                     /* 0, INET_INPROGRESS or what went wrong */
long inet_listen(int s, int backlog);
long inet_accept(int s);                                        /* a new socket */
long inet_send(int s, const void *p, long n, bool to, unsigned long ip, unsigned short port);
long inet_recv(int s, void *p, long n, bool peek, unsigned long *ip, unsigned short *port);     /* 0: the end */
long inet_avail(int s);                                         /* bytes to read */
bool inet_ready(int s, bool write);
long inet_error(int s);                                         /* and forgotten */
long inet_name(int s, bool peer, unsigned long *ip, unsigned short *port);
long inet_shutdown(int s, int how);
long inet_option(int s, int opt, bool on);
int inet_type(int s);
unsigned long inet_dns(void);                                   /* the name server DHCP gave, 0: none */
void inet_wake(void);                                           /* gemdos/sockets.c */
#endif
