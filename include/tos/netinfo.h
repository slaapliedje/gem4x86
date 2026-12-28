/* XBIOS X_NET: the network card and its addresses, for a control panel (arch/pc/net/net.c). Addresses are in
 * network order, as in a packet. */
#ifndef TOS_NETINFO_H
#define TOS_NETINFO_H
#define X_NET 0x5610                    /* (op, struct *) */
/* op 0: fill a struct netinfo; -15 without a card
 *    1: set a struct netset; ip 0: by DHCP again. NET_BAD...: which one can't be, and nothing was changed *    2: fill a struct netserv
 *    3: set the first part of one, down to server; a clock that is switched on is set at once
 *    4: set the clock now */
enum { NET_NOCARD = -15, NET_BADIP = -101, NET_BADMASK = -102, NET_BADGATE = -103 };
enum { NET_DOWN, NET_UP, NET_UNKNOWN }; /* the cable; some cards can't tell */
struct netset { unsigned int ip, mask, gate, dns; };
struct netinfo {
	struct netset now;              /* ip 0: none yet */
	unsigned int speed;             /* megabits a second, 0: the card doesn't tell */
	unsigned char full;             /* both ways at once */
	unsigned char cable;            /* NET_... */
	unsigned char fixed;            /* not by DHCP */
	unsigned char mac[6];
	char name[23];
};
enum { SERV_REMOTE = 1, SERV_CLOCK = 2 };               /* the remote link; the clock from a time server */
enum { SUMMER_NONE, SUMMER_USA, SUMMER_EUROPE };
enum { CLOCK_OFF, CLOCK_WAIT, CLOCK_ASKS, CLOCK_SET, CLOCK_NONAME, CLOCK_SILENT };
struct netserv {
	unsigned char on;               /* SERV_... */
	unsigned char summer;           /* when the clocks go forward an hour: SUMMER_... */
	short zone;                     /* minutes east of Greenwich, in winter */
	char server[40];
	/* and how it goes */
	unsigned char can;              /* SERV_... there is */
	unsigned char state;            /* CLOCK_... */
	int off;                        /* so many seconds the clock was wrong, the last time */
	unsigned int when;              /* when that was, as the XBIOS's Gettime */
};
#endif
