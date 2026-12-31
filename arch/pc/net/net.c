/* A small IP for the remote link: finds the card, gets an address by DHCP (or
 * the boot word ip=A.B.C.D), answers ARP and ping, and hands UDP packets for
 * port 4068 to remote.c. What else comes is for programs' connections (inet.c).
 * Only there with the boot word remote=KEY, or net (without the remote link). */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/panic.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/inet.h>
#include <tos/netinfo.h>
#include "net.h"
#include "../usb/usb.h"

struct netcard *net_card;
ULONG net_ip;                           /* in network order, as everything in a packet */
static UBYTE in[NF + 4] __attribute__((aligned(8))), out[NF] __attribute__((aligned(8)));
static UBYTE peer_mac[6];
static ULONG peer_ip;
static UWORD peer_port, ident;
static bool ready, busy, told = true, halted, linked, fixed;
static bool can_link;                   /* there was a key for the remote link */
static ULONG frames, asked;             /* come in; DHCP questions sent */
static ULONG since, tries, xid, offer, server, dns, mask, gate, renew;
static ULONG got;                       /* when the address came */
static ULONG doubt;                     /* the cable was out: is this still our network? Asked then; 0: no doubt */
unsigned long inet_dns(void) { return dns; }

void net_wait(ULONG ticks)
{
	for (ULONG t = sv.hz_200; sv.hz_200 - t <= ticks;)
		arch_idle();
}

static ULONG get32(const UBYTE *p) { ULONG v; memcpy(&v, p, 4); return v; }
static void put32(UBYTE *p, ULONG v) { memcpy(p, &v, 4); }
static UWORD get16(const UBYTE *p) { return (UWORD)(p[0] << 8 | p[1]); }
static void put16(UBYTE *p, UWORD v) { p[0] = (UBYTE)(v >> 8); p[1] = (UBYTE)v; }

static void go(int len)                 /* out, when the card has room */
{
	for (int i = 0; i < 300 && !net_card->send(out, len); i++)
		net_us(10);
}

static UWORD sum(const UBYTE *p, int n, ULONG s)
{
	for (; n > 1; n -= 2, p += 2)
		s += get16(p);
	if (n)
		s += (ULONG)*p << 8;
	while (s >> 16)
		s = (s & 0xFFFF) + (s >> 16);
	return (UWORD)~s;
}

static void ether(const UBYTE *to, UWORD type)
{
	memcpy(out, to, 6);
	memcpy(out + 6, net_card->mac, 6);
	put16(out + 12, type);
}

/* out from byte 42 on holds len bytes for UDP */
static void udp(const UBYTE *mac, ULONG ip, UWORD from, UWORD to, int len)
{
	UBYTE *p = out + 14, *u = p + 20;
	ether(mac, 0x0800);
	memset(p, 0, 20);
	p[0] = 0x45;
	put16(p + 2, (UWORD)(28 + len));
	put16(p + 4, ++ident);
	p[8] = 64;
	p[9] = 17;
	put32(p + 12, net_ip);
	put32(p + 16, ip);
	put16(p + 10, sum(p, 20, 0));
	put16(u, from);
	put16(u + 2, to);
	put16(u + 4, (UWORD)(8 + len));
	put16(u + 6, 0);
	UWORD c = sum(u, 8 + len, 17u + (ULONG)(8 + len) + get16(p + 12) + get16(p + 14) + get16(p + 16) + get16(p + 18));
	put16(u + 6, c ? c : 0xFFFF);
	go(42 + len);
}

void net_reply(const void *data, int len)
{
	memcpy(out + 42, data, (size_t)len);
	udp(peer_mac, peer_ip, REMOTE_PORT, peer_port, len);
}

static const UBYTE all[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

/* ---- DHCP ---------------------------------------------------------------------------- */

static void dhcp_send(int type)
{
	UBYTE *d = out + 42, *o = d + 240;
	memset(d, 0, 300);
	d[0] = d[1] = 1;
	d[2] = 6;
	put32(d + 4, xid);
	put16(d + 10, 0x8000);                  /* answer by broadcast */
	memcpy(d + 28, net_card->mac, 6);
	put32(d + 236, 0x63538263);             /* the magic cookie, in memory order */
	*o++ = 53; *o++ = 1; *o++ = (UBYTE)type;
	if (net_ip)                             /* once more the same */
		put32(d + 12, net_ip);
	else if (type == 3) {
		*o++ = 50; *o++ = 4; put32(o, offer); o += 4;
		*o++ = 54; *o++ = 4; put32(o, server); o += 4;
	}
	*o++ = 12; *o++ = 6; memcpy(o, "tosx86", 6); o += 6;
	*o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51;
	*o = 255;
	udp(all, 0xFFFFFFFFu, 68, 67, 300);
}

static void start_over(void)            /* without an address, and asking */
{
	net_ip = mask = gate = dns = 0;
	inet_address(0, 0, 0);
	offer = tries = renew = doubt = 0;
	xid = xid * 2654435761u + sv.hz_200;
	since = sv.hz_200 - 401;                /* the question goes out with the next tick */
	told = false;
}

static void dhcp_in(const UBYTE *d, int len)
{
	int type = 0;
	ULONG srv = 0, m = 0, g = 0, n_ = 0, l = 0;
	if ((net_ip && !renew && !doubt) || len < 244 || d[0] != 2 || get32(d + 4) != xid || memcmp(d + 28, net_card->mac, 6))
		return;
	for (int i = 240; i + 1 < len && d[i] != 255; ) {
		if (!d[i]) {
			i++;
			continue;
		}
		int n = d[i + 1];
		if (i + 2 + n > len)
			break;
		if (d[i] == 53 && n == 1) type = d[i + 2];
		if (d[i] == 54 && n == 4) srv = get32(d + i + 2);
		if (d[i] == 1 && n == 4) m = get32(d + i + 2);
		if (d[i] == 3 && n >= 4) g = get32(d + i + 2);
		if (d[i] == 6 && n >= 4) n_ = get32(d + i + 2);
		if (d[i] == 51 && n == 4) l = swap32(get32(d + i + 2));
		i += 2 + n;
	}
	if (type == 2 && !offer && !net_ip) {
		offer = get32(d + 16);
		server = srv;
		dhcp_send(3);
	} else if (type == 5 && get32(d + 16)) {
		net_ip = get32(d + 16);
		mask = m ? m : 0x00FFFFFF;
		gate = g;
		dns = n_ ? n_ : g;
		got = sv.hz_200;
		doubt = 0;
		renew = l && l < 4000000 ? l * 100 : 0;         /* half the lease, in ticks */
		inet_address(net_ip, mask, gate);
	} else if (type == 6) {
		offer = 0;
		if (net_ip)                             /* not (any more) ours: from the beginning */
			start_over();
	}
}

/* The cable went out and in: perhaps into another network. The same address is asked for first, so that connections go on
 * if it is the old one; without a yes in five seconds, or with a no, a new one. Looked at once a second. */
static void cable(void)
{
	static ULONG at;
	static bool out_;
	if (fixed || !net_ip || !net_card->link || sv.hz_200 - at < 200)
		return;
	at = sv.hz_200;
	bool in_ = net_card->link();
	if (in_ && out_) {
		xid = xid * 2654435761u + sv.hz_200;
		doubt = sv.hz_200 | 1;
		dhcp_send(3);
	} else if (in_ && doubt && sv.hz_200 - doubt > 1000)
		start_over();
	else if (in_ && doubt)
		dhcp_send(3);
	out_ = !in_;
}

/* ---- packets ------------------------------------------------------------------------- */

static void arp(const UBYTE *p)
{
	UBYTE *a = out + 14;
	if (!net_ip || get16(p + 6) != 1 || get32(p + 24) != net_ip)
		return;
	UBYTE to[6];
	memcpy(to, p + 8, 6);
	ether(to, 0x0806);
	memcpy(a, p, 6);
	put16(a + 6, 2);
	memcpy(a + 8, net_card->mac, 6);
	put32(a + 14, net_ip);
	memcpy(a + 18, to, 6);
	memcpy(a + 24, p + 14, 4);
	memset(a + 28, 0, 18);
	go(60);
}

/* false: not ours, for inet.c */
static bool ip(UBYTE *p, int len, const UBYTE *mac)
{
	int h = (p[0] & 15) * 4, all_ = get16(p + 2);
	ULONG to = get32(p + 16);
	if (p[0] >> 4 != 4 || h < 20 || all_ < h || all_ > len || sum(p, h, 0))
		return true;
	if (to != net_ip && to != 0xFFFFFFFFu && (to >> 24) != 255)
		return true;
	if (get16(p + 6) & 0x3FFF)              /* a fragment */
		return false;
	UBYTE *u = p + h;
	int n = all_ - h;
	if (p[9] == 1 && n >= 8 && u[0] == 8 && to == net_ip && net_ip) {       /* ping */
		ether(mac, 0x0800);
		memcpy(out + 14, p, (size_t)all_);
		UBYTE *q = out + 14;
		memcpy(q + 12, p + 16, 4);
		memcpy(q + 16, p + 12, 4);
		q[8] = 64;
		put16(q + 10, 0);
		put16(q + 10, sum(q, h, 0));
		q[h] = 0;
		put16(q + h + 2, 0);
		put16(q + h + 2, sum(q + h, n, 0));
		go(14 + all_);
		return true;
	}
	if (p[9] != 17 || n < 8 || get16(u + 4) < 8 || get16(u + 4) > n)
		return false;
	UWORD port = get16(u + 2);
	n = get16(u + 4) - 8;
	if (port == 68)
		dhcp_in(u + 8, n);
	else if (port == REMOTE_PORT && net_ip && linked) {
		memcpy(peer_mac, mac, 6);
		peer_ip = get32(p + 12);
		peer_port = get16(u);
		remote_packet(u + 8, n);
	} else
		return false;
	return true;
}

void net_poll(void)
{
	if (!ready || busy)
		return;
	busy = true;
	for (int k = 0; k < 24; k++) {
		int n = net_card->recv(in, NF);
		if (!n)
			break;
		frames++;
		if (n < 34)
			continue;
		UWORD type = get16(in + 12);
		if (type == 0x0806 && n >= 42) {
			if (get16(in + 20) == 1)        /* a question: answered here, */
				arp(in + 14);
			else if (!halted)               /* and the answers are to inet.c's */
				inet_frame(in, n);
		} else if (type == 0x0800 && !ip(in + 14, n - 14, in + 6) && !halted)
			inet_frame(in, n);
	}
	if (!net_ip && sv.hz_200 - since > 400) {       /* every two seconds */
		since = sv.hz_200;
		offer = 0;
		static bool down;
		if (net_card->link && !net_card->link()) {
			if (!down)                      /* no cable yet, or the two ends still talk about the speed: */
				tries = 10;             /* only now and then, if the card is wrong about that */
			down = true;
		} else if (down) {
			down = false;
			tries = 0;
		}
		if (tries++ < 10 || tries % 8 == 0) {
			asked++;
			dhcp_send(1);
		}
	}
	if (!halted)
		cable();
	if (net_ip && renew && !halted && sv.hz_200 - got > renew && sv.hz_200 - since > 6000) {
		since = sv.hz_200;                      /* half the lease is over: every 30 seconds */
		dhcp_send(3);
	}
	if (!halted)
		inet_tick();
	if (net_ip && !told) {                  /* late: only to the log, the screen is somebody else's by now */
		static const char late[] = "net: there is an address\n";
		told = true;
		for (const char *c = late; *c; c++)
			arch_logc(*c);
	}
	busy = false;
}

void net_watch(void)
{
	if (!net_card)
		return;
	kprintf("net: link %s, %lu frames in, %lu DHCP questions, %s\n", !net_card->link ? "?" : net_card->link() ? "up" : "down",
	        frames, asked, net_ip ? "has an address" : offer ? "was offered an address" : "no answer");
	if (net_card->tell)
		net_card->tell();
}

/* X_NET: what there is, and other addresses. With interrupts off: net_poll and the card's registers are the timer's. */
static LONG net_set(const struct netset *s)
{
	ULONG host = swap32(s->ip), m = swap32(s->mask);
	if (s->ip) {
		if (host >> 24 == 0 || host >> 24 == 127 || host >> 24 > 223)
			return NET_BADIP;
		if (!m || (~m & (~m + 1)) || !(~m & ~1u))                /* ones, then zeros, and room for two */
			return NET_BADMASK;
		if (!(host & ~m) || (host & ~m) == ~m)
			return NET_BADIP;
		if (s->gate && ((s->gate ^ s->ip) & s->mask))
			return NET_BADGATE;
	}
	fixed = s->ip != 0;
	net_ip = s->ip;
	mask = s->mask;
	gate = s->gate;
	dns = s->dns;
	offer = tries = renew = doubt = 0;
	if (fixed)
		inet_address(net_ip, mask, gate);
	else
		start_over();
	return 0;
}

LONG net_xbios(LONG op, void *p)
{
	LONG r = 0;
	if (!ready)
		return NET_NOCARD;
	ULONG f = arch_irq_save();
	if (op == 0) {
		struct netinfo *i = p;
		int v = net_card->speed ? net_card->speed() : 0;
		memset(i, 0, sizeof *i);
		i->now = (struct netset){ net_ip, mask, gate, dns };
		i->cable = !net_card->link ? NET_UNKNOWN : net_card->link() ? NET_UP : NET_DOWN;
		if (i->cable != NET_DOWN) {
			i->speed = (unsigned)v & 0xFFFF;
			i->full = (v & NET_FULL) != 0;
		}
		i->fixed = fixed;
		memcpy(i->mac, net_card->mac, 6);
		for (unsigned k = 0; k < sizeof i->name - 1 && net_card->name[k]; k++)
			i->name[k] = net_card->name[k];
	} else if (op == 1)
		r = net_set(p);
	else if (op == 2) {
		struct netserv *s = p;
		clock_get(s);
		s->on |= linked ? SERV_REMOTE : 0;
		s->can = (inet_there() ? SERV_CLOCK : 0) | (can_link ? SERV_REMOTE : 0);
	} else if (op == 3) {
		const struct netserv *s = p;
		linked = can_link && (s->on & SERV_REMOTE);
		clock_put(s);
	} else if (op == 4)
		clock_now();
	else
		r = -32;
	arch_irq_restore(f);
	return r;
}

bool remote_start(const char *key);     /* remote.c */

void net_halted(void);                  /* the kernel has stopped (a panic): the link goes on, without interrupts */
void net_halted(void)
{
	halted = true;
	for (busy = false; ready; net_us(200))
		net_poll();
}

extern char remote_key[];               /* pc.c takes it off the command line */

void net_init(void)
{
	static struct netcard *(*const probes[])(const struct pcidev *) = {
		e1000_probe, e100_probe, rtl8139_probe, rtl8169_probe, nforce_probe, pcnet_probe, tulip_probe, el3_probe, ne2k_probe };
	char adr[20];
	const char *addr = cmdline_value("ip", adr, sizeof adr);
	if (!remote_key[0] && !cmdline_has("net"))
		return;
	if (remote_key[0] && !(can_link = linked = remote_start(remote_key))) {
		kprintf("net: remote= needs a key of 32 hex digits\n");
		return;
	}
	inet_start();
#if defined(__i386__) || defined(__x86_64__)
	struct pcidev *p;
	for (int i = 0; !net_card && (p = pci_class(0x020000, 0xFF0000, i)) != NULL; i++)
		for (unsigned k = 0; !net_card && k < sizeof probes / sizeof *probes; k++)
			net_card = probes[k](p);
	if (!net_card)
		net_card = el3_isa();
	if (!net_card)
		net_card = ne2k_probe(NULL);
#else
	(void)probes;
	net_card = arch_netcard();
#endif
	if (!net_card)
		net_card = usbnet_card();       /* usb/usbnet.c: found by usb_init, which comes first */
	if (!net_card) {
		kprintf("net: no card I know\n");
		return;
	}
	const UBYTE *m = net_card->mac;
	kprintf("net: %s, %02x:%02x:%02x:%02x:%02x:%02x\n", net_card->name, m[0], m[1], m[2], m[3], m[4], m[5]);
	if (addr) {
		ULONG v = 0, b = 0;
		int n = 0;
		for (; n < 4; addr++) {
			if (*addr >= '0' && *addr <= '9')
				b = b * 10 + (ULONG)(*addr - '0');
			else {
				v |= (b & 255) << (8 * n++);
				b = 0;
				if (*addr != '.')
					break;
			}
		}
		if (n == 4) {                   /* without DHCP: x.x.x.1 for the rest */
			fixed = true;
			net_ip = v;
			mask = 0x00FFFFFF;
			gate = dns = (v & 0xFFFFFF) | 1u << 24;
			inet_address(v, 0x00FFFFFF, gate);
		}
	}
	xid = sv.hz_200 * 2654435761u ^ (ULONG)m[5] << 16 ^ m[4] ^ arch_gettime();
	since = sv.hz_200 - 300;                /* half a second for the link */
	ready = true;
	for (ULONG t = sv.hz_200; !net_ip && sv.hz_200 - t < (net_card->link && net_card->link() ? 3400u : net_card->tell ? 2400u : 1400u);)     /* an address, before the screen is the desktop's */
		arch_idle();
	if (net_ip)
		kprintf("net: %lu.%lu.%lu.%lu%s\n", net_ip & 255, net_ip >> 8 & 255, net_ip >> 16 & 255, net_ip >> 24, linked ? ", the remote link is open" : "");
	else {
		kprintf("net: no address yet (no cable, or no DHCP server)\n");
		net_watch();
		told = false;
	}
}
