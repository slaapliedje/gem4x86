/* TCP and UDP for programs, by lwIP (third_party/lwip). net.c has the card, the
 * address and the remote link, and hands over the frames that aren't its own.
 *
 * lwIP runs in the timer interrupt (net_poll) and in the calls below, which keep
 * interrupts off: so it never meets itself. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/inet.h>
#include <tos/random.h>
#include <tos/kprintf.h>
#include "net.h"
#include "lwip/init.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/netif.h"
#include "lwip/etharp.h"
#include "lwip/timeouts.h"
#include "lwip/priv/tcp_priv.h"
#include "netif/ethernet.h"

#define NACCEPT 8
#define NDGRAM  16

static struct sk {
	int type;                               /* 0: free */
	struct tcp_pcb *tcp;
	struct udp_pcb *udp;
	struct pbuf *in;                        /* TCP: what came, from off on */
	ULONG off;
	struct { struct pbuf *p; ULONG ip; UWORD port; } dg[NDGRAM];
	int ndg;
	int wait[NACCEPT], nwait, backlog;      /* a listener's: connections not accepted yet */
	bool dns;                               /* asked 127.0.0.1:53, and that's the network's name server */
	bool connecting, connected, listening, end, shut, reuse, queued;
	long err;
} sk[INET_NSOCK];

char *inet_heap;                        /* lwIP's memory: only there with a card */
unsigned short net_window = 28 * 1460;
static struct netif nif;
static bool up, there;

unsigned net_random(void)
{
	unsigned v;
	random_bytes(&v, sizeof v);
	return v;
}

u32_t sys_now(void) { return sv.hz_200 * 5; }

static long error(err_t e)
{
	switch (e) {
	case ERR_OK: return 0;
	case ERR_MEM: case ERR_BUF: return -327;        /* ENOBUFS */
	case ERR_TIMEOUT: return -320;
	case ERR_RTE: return -323;                      /* EHOSTUNREACH */
	case ERR_INPROGRESS: return INET_INPROGRESS;
	case ERR_USE: return -310;                      /* EADDRINUSE */
	case ERR_ALREADY: return -324;
	case ERR_ISCONN: return -317;
	case ERR_CONN: return -318;                     /* ENOTCONN */
	case ERR_ABRT: return -315;
	case ERR_RST: return -316;                      /* ECONNRESET */
	case ERR_CLSD: return -318;
	default: return -25;                            /* EINVAL */
	}
}

/* ---- the card ---------------------------------------------------------------- */

static err_t out(struct netif *n, struct pbuf *p)
{
	static UBYTE frame[NF] __attribute__((aligned(8)));
	(void)n;
	if (p->tot_len > sizeof frame)
		return ERR_BUF;
	u16_t len = pbuf_copy_partial(p, frame, p->tot_len, 0);
	while (len < 60)
		frame[len++] = 0;
	for (int i = 0; i < 300; i++) {
		if (net_card->send(frame, len))
			return ERR_OK;
		net_us(10);
	}
	return ERR_IF;                          /* as good as lost: it is sent again */
}

static err_t nif_init(struct netif *n)
{
	n->name[0] = 'e';
	n->name[1] = 'n';
	n->output = etharp_output;
	n->linkoutput = out;
	n->mtu = 1500;
	n->hwaddr_len = 6;
	for (int i = 0; i < 6; i++)
		n->hwaddr[i] = net_card->mac[i];
	n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_LINK_UP;
	return ERR_OK;
}

void inet_start(void)                   /* lwIP itself; 127.0.0.1 works without a card */
{
	if (!net_memory)                        /* too little */
		return;
	inet_heap = net_memory;
	lwip_init();
	there = true;
}

/* net.c has an address (or another one). From the timer interrupt or at the start. */
void inet_address(ULONG ip, ULONG mask, ULONG gate)
{
	if (!there || (!up && !ip))
		return;
	ip4_addr_t a = { ip }, m = { mask }, g = { gate };
	if (!up) {
		if (net_card->room)
			net_window = (unsigned short)(net_card->room * 1460);
		netif_add(&nif, &a, &m, &g, NULL, nif_init, ethernet_input);
		netif_set_default(&nif);
		netif_set_up(&nif);
		up = true;
	} else
		netif_set_addr(&nif, &a, &m, &g);
}

void inet_frame(const UBYTE *f, int len)        /* one that came; in net_poll */
{
	if (!up)
		return;
	struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)len, PBUF_POOL);
	if (!p)
		return;
	pbuf_take(p, f, (u16_t)len);
	if (nif.input(p, &nif) != ERR_OK)
		pbuf_free(p);
}

void inet_tick(void)
{
	if (!there)
		return;
	netif_poll_all();
	sys_check_timeouts();
	clock_tick();
}

bool inet_there(void) { return there; }

/* ---- what lwIP tells --------------------------------------------------------- */

static err_t on_recv(void *arg, struct tcp_pcb *t, struct pbuf *p, err_t e)
{
	struct sk *s = arg;
	(void)t;
	(void)e;
	if (!s) {
		if (p)
			pbuf_free(p);
		return ERR_OK;
	}
	if (!p)
		s->end = true;
	else if (s->in)
		pbuf_cat(s->in, p);
	else {
		s->in = p;
		s->off = 0;
	}
	inet_wake();
	return ERR_OK;
}

static err_t on_sent(void *arg, struct tcp_pcb *t, u16_t n)
{
	(void)arg; (void)t; (void)n;
	inet_wake();
	return ERR_OK;
}

static void on_err(void *arg, err_t e)          /* the pcb is gone */
{
	struct sk *s = arg;
	if (!s)
		return;
	s->err = s->connecting && e == ERR_RST ? -321 : s->connecting && e == ERR_ABRT ? -320 : error(e);
	s->tcp = NULL;
	s->connecting = s->connected = false;
	s->end = true;
	inet_wake();
}

static err_t on_connected(void *arg, struct tcp_pcb *t, err_t e)
{
	struct sk *s = arg;
	(void)t;
	(void)e;
	s->connecting = false;
	s->connected = true;
	inet_wake();
	return ERR_OK;
}

static void hook(struct sk *s)
{
	tcp_arg(s->tcp, s);
	tcp_recv(s->tcp, on_recv);
	tcp_sent(s->tcp, on_sent);
	tcp_err(s->tcp, on_err);
}

static struct sk *new(int type)
{
	for (struct sk *s = sk; s < &sk[INET_NSOCK]; s++)
		if (!s->type) {
			*s = (struct sk){ .type = type };
			return s;
		}
	return NULL;
}

static err_t on_accept(void *arg, struct tcp_pcb *t, err_t e)
{
	struct sk *l = arg, *s;
	if (e != ERR_OK || !t || !l || l->nwait >= NACCEPT || !(s = new(INET_TCP))) {
		if (t)
			tcp_abort(t);
		return ERR_ABRT;
	}
	s->tcp = t;
	s->connected = s->queued = true;
	hook(s);
	tcp_backlog_delayed(t);
	l->wait[l->nwait++] = (int)(s - sk);
	inet_wake();
	return ERR_OK;
}

static void on_dgram(void *arg, struct udp_pcb *u, struct pbuf *p, const ip_addr_t *ip, u16_t port)
{
	struct sk *s = arg;
	(void)u;
	if (s->ndg == NDGRAM) {
		pbuf_free(p);
		return;
	}
	s->dg[s->ndg].p = p;
	s->dg[s->ndg].ip = ip4_addr_get_u32(ip_2_ip4(ip));
	s->dg[s->ndg++].port = lwip_htons(port);
	inet_wake();
}

/* ---- the calls ------------------------------------------------------------------ */

/* The C library asks 127.0.0.1 for names when nothing tells it better: that goes to
 * the name server DHCP gave, and its answers come from 127.0.0.1. */
#define LOCALHOST 0x0100007Fu
static ULONG name_server(struct sk *s, ULONG ip, UWORD port)
{
	if (port != lwip_htons(53) || (ip != LOCALHOST && ip) || !inet_dns())
		return ip;
	s->dns = true;
	return inet_dns();
}

#define IN  ULONG flags_ = arch_irq_save(); long r = 0; struct sk *s = &sk[n_]; (void)s
#define OUT arch_irq_restore(flags_); return r

long inet_socket(int type)
{
	int n_ = 0;
	IN;
	s = there ? new(type) : NULL;
	if (!there)
		r = -312;                               /* ENETDOWN: no card, or no net at the start */
	else if (!s)
		r = -327;
	else if (type == INET_TCP) {
		if ((s->tcp = tcp_new()))
			hook(s);
	} else if ((s->udp = udp_new()))
		udp_recv(s->udp, on_dgram, s);
	if (s && !s->tcp && !s->udp) {
		s->type = 0;
		r = -327;
	}
	if (!r)
		r = s - sk;
	OUT;
}

static void drop(struct sk *s)          /* interrupts are off */
{
	for (int i = 0; i < s->nwait; i++)
		drop(&sk[s->wait[i]]);
	if (s->in) {
		if (s->tcp && !s->listening)    /* read or not: the window opens, and no reset for it */
			for (ULONG n = s->in->tot_len - s->off; n; ) {
				u16_t k = n > 0xFFFF ? 0xFFFF : (u16_t)n;
				tcp_recved(s->tcp, k);
				n -= k;
			}
		pbuf_free(s->in);
	}
	for (int i = 0; i < s->ndg; i++)
		pbuf_free(s->dg[i].p);
	if (s->tcp) {
		struct tcp_pcb *t = s->tcp;
		tcp_arg(t, NULL);
		if (!s->listening) {
			tcp_recv(t, NULL);
			tcp_sent(t, NULL);
			tcp_err(t, NULL);
			if (s->queued)
				tcp_backlog_accepted(t);
		} else
			tcp_accept(t, NULL);
		if (tcp_close(t) != ERR_OK)
			tcp_abort(t);
	}
	if (s->udp)
		udp_remove(s->udp);
	s->type = 0;
	s->tcp = NULL;
	s->udp = NULL;
	s->in = NULL;
}

void inet_close(int n)
{
	ULONG f = arch_irq_save();
	if (sk[n].type)
		drop(&sk[n]);
	arch_irq_restore(f);
}

long inet_bind(int n_, unsigned long ip, unsigned short port)
{
	IN;
	ip_addr_t a = IPADDR4_INIT(ip);
	if (s->tcp) {
		if (s->reuse)
			ip_set_option(s->tcp, SOF_REUSEADDR);
		r = error(tcp_bind(s->tcp, &a, lwip_ntohs(port)));
	} else if (s->udp) {
		if (s->reuse)
			ip_set_option(s->udp, SOF_REUSEADDR);
		r = error(udp_bind(s->udp, &a, lwip_ntohs(port)));
	} else
		r = -25;
	OUT;
}

long inet_connect(int n_, unsigned long ip, unsigned short port)
{
	IN;
	ip = name_server(s, ip, port);
	ip_addr_t a = IPADDR4_INIT(ip);
	if (s->udp) {
		r = error(udp_connect(s->udp, &a, lwip_ntohs(port)));
		s->connected = !r;
	} else if (s->connected)
		r = -317;
	else if (s->connecting)
		r = -324;
	else if (s->listening || !s->tcp)
		r = -25;
	else {
		s->err = 0;
		r = error(tcp_connect(s->tcp, &a, lwip_ntohs(port), on_connected));
		if (!r) {
			s->connecting = true;
			r = INET_INPROGRESS;
		}
	}
	OUT;
}

long inet_connected(int n_)
{
	IN;
	r = s->connected ? 0 : s->connecting ? INET_INPROGRESS : s->err ? s->err : -318;
	OUT;
}

long inet_listen(int n_, int backlog)
{
	IN;
	if (!s->tcp || s->connected || s->connecting)
		r = s->type == INET_UDP ? -307 : -25;
	else if (!s->listening) {
		err_t e = ERR_OK;
		if (backlog < 1)
			backlog = 1;
		struct tcp_pcb *l = tcp_listen_with_backlog_and_err(s->tcp, (u8_t)(backlog > NACCEPT ? NACCEPT : backlog), &e);
		if (!l)
			r = error(e);
		else {
			s->tcp = l;
			s->listening = true;
			tcp_arg(l, s);
			tcp_accept(l, on_accept);
		}
	}
	OUT;
}

long inet_accept(int n_)
{
	IN;
	if (!s->listening)
		r = -25;
	else if (!s->nwait)
		r = INET_AGAIN;
	else {
		r = s->wait[0];
		s->nwait--;
		for (int i = 0; i < s->nwait; i++)
			s->wait[i] = s->wait[i + 1];
		sk[r].queued = false;
		if (sk[r].tcp)
			tcp_backlog_accepted(sk[r].tcp);
	}
	OUT;
}

long inet_send(int n_, const void *p, long n, bool to, unsigned long ip, unsigned short port)
{
	IN;
	if (s->type == INET_UDP) {
		if (!to && !s->connected)
			r = -301;                       /* EDESTADDRREQ */
		else if (n > 65000)
			r = -302;                       /* EMSGSIZE */
		else {
			if (to)
				ip = name_server(s, ip, port);
			ip_addr_t a = IPADDR4_INIT(ip);
			struct pbuf *b = pbuf_alloc(PBUF_TRANSPORT, (u16_t)n, PBUF_RAM);
			if (!b)
				r = -327;
			else {
				pbuf_take(b, p, (u16_t)n);
				r = error(to ? udp_sendto(s->udp, b, &a, lwip_ntohs(port)) : udp_send(s->udp, b));
				pbuf_free(b);
				if (!r)
					r = n;
			}
		}
	} else if (s->shut)
		r = -81;                                /* EPIPE */
	else if (s->connecting)
		r = INET_AGAIN;
	else if (!s->connected || !s->tcp) {
		r = s->err ? s->err : -318;
		s->err = 0;
	} else {
		long done = 0;
		while (done < n) {
			ULONG k = (ULONG)(n - done), room = tcp_sndbuf(s->tcp);
			if (k > room)
				k = room;
			if (k > 0xFFFF)
				k = 0xFFFF;
			if (!k || tcp_write(s->tcp, (const char *)p + done, (u16_t)k,
			                    (u8_t)(TCP_WRITE_FLAG_COPY | (done + (long)k < n ? TCP_WRITE_FLAG_MORE : 0))) != ERR_OK)
				break;
			done += (long)k;
		}
		(void)tcp_output(s->tcp);
		r = done || !n ? done : INET_AGAIN;
	}
	OUT;
}

long inet_recv(int n_, void *p, long n, bool peek, unsigned long *ip, unsigned short *port)
{
	IN;
	if (s->type == INET_UDP) {
		if (!s->ndg)
			r = s->end ? 0 : INET_AGAIN;
		else {
			struct pbuf *b = s->dg[0].p;
			r = pbuf_copy_partial(b, p, (u16_t)(n > 0xFFFF ? 0xFFFF : n), 0);
			if (ip)
				*ip = s->dns && s->dg[0].ip == inet_dns() ? LOCALHOST : s->dg[0].ip;
			if (port)
				*port = s->dg[0].port;
			if (!peek) {
				pbuf_free(b);
				s->ndg--;
				for (int i = 0; i < s->ndg; i++)
					s->dg[i] = s->dg[i + 1];
			}
		}
	} else if (!s->in)
		net_poll();                             /* don't wait for the next tick */
	if (s->type == INET_UDP)
		;
	else if (s->in) {
		long done = 0;
		ULONG off = s->off;
		struct pbuf *b = s->in;
		while (b && done < n) {
			ULONG k = b->len - off;
			if (k > (ULONG)(n - done))
				k = (ULONG)(n - done);
			__builtin_memcpy((char *)p + done, (char *)b->payload + off, k);
			done += (long)k;
			off += k;
			if (off == b->len) {
				off = 0;
				if (peek)
					b = b->next;
				else {
					struct pbuf *x = b->next;
					if (x)
						pbuf_ref(x);
					pbuf_free(b);
					b = s->in = x;
				}
			}
		}
		if (!peek) {
			s->off = off;
			for (long k = done; s->tcp && k > 0; k -= 0xFFFF)
				tcp_recved(s->tcp, (u16_t)(k > 0xFFFF ? 0xFFFF : k));
		}
		r = done;
	} else if (s->err) {
		r = s->err;
		s->err = 0;
	} else if (s->end)
		r = 0;
	else
		r = s->connected || s->connecting ? INET_AGAIN : -318;
	OUT;
}

long inet_avail(int n_)
{
	IN;
	r = s->type == INET_UDP ? (s->ndg ? s->dg[0].p->tot_len : 0) : s->listening ? s->nwait : s->in ? (long)(s->in->tot_len - s->off) : 0;
	OUT;
}

bool inet_ready(int n_, bool write)
{
	IN;
	if (s->type == INET_UDP)
		r = write || s->ndg;
	else if (write)
		r = !s->connecting && (s->err || !s->tcp || (s->connected && tcp_sndbuf(s->tcp) > TCP_MSS && tcp_sndqueuelen(s->tcp) < TCP_SND_QUEUELEN - 8));
	else
		r = s->listening ? s->nwait > 0 : s->in || s->end || s->err;
	arch_irq_restore(flags_);
	return r;
}

long inet_error(int n_)
{
	IN;
	r = s->err;
	s->err = 0;
	OUT;
}

long inet_name(int n_, bool peer, unsigned long *ip, unsigned short *port)
{
	IN;
	*ip = 0;
	*port = 0;
	if (peer && !s->connected)
		r = -318;
	else if (s->udp) {
		*ip = ip4_addr_get_u32(ip_2_ip4(peer ? &s->udp->remote_ip : &s->udp->local_ip));
		*port = lwip_htons(peer ? s->udp->remote_port : s->udp->local_port);
	} else if (s->tcp) {
		*ip = ip4_addr_get_u32(ip_2_ip4(peer && !s->listening ? &s->tcp->remote_ip : &s->tcp->local_ip));
		*port = lwip_htons(peer && !s->listening ? s->tcp->remote_port : s->tcp->local_port);
	}
	OUT;
}

long inet_shutdown(int n_, int how)
{
	IN;
	if (!s->connected)
		r = -318;
	else {
		if (how != 1)
			s->end = true;
		if (how && !s->shut) {
			s->shut = true;
			if (s->tcp)
				r = error(tcp_shutdown(s->tcp, 0, 1));
		}
		inet_wake();
	}
	OUT;
}

long inet_option(int n_, int opt, bool on)
{
	IN;
	switch (opt) {
	case INET_NODELAY:
		if (s->tcp && !s->listening) {
			if (on)
				tcp_nagle_disable(s->tcp);
			else
				tcp_nagle_enable(s->tcp);
		}
		break;
	case INET_KEEPALIVE:
		if (s->tcp && !s->listening) {
			if (on)
				ip_set_option(s->tcp, SOF_KEEPALIVE);
			else
				ip_reset_option(s->tcp, SOF_KEEPALIVE);
		}
		break;
	case INET_REUSE:
		s->reuse = on;
		break;
	case INET_BROADCAST:
		if (s->udp) {
			if (on)
				ip_set_option(s->udp, SOF_BROADCAST);
			else
				ip_reset_option(s->udp, SOF_BROADCAST);
		}
		break;
	}
	OUT;
}

int inet_type(int s) { return sk[s].type; }
