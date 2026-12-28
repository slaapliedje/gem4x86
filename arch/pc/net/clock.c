/* The computer's clock from a time server (SNTP, RFC 4330): its name by DNS, one question, and the answer in the
 * time zone that is set. Off until somebody switches it on (X_NET, tos/netinfo.h). The questions and answers are
 * the timer interrupt's, as all of the network; the clock itself is set outside of it, by clock_work. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kstring.h>
#include <tos/inet.h>
#include <tos/netinfo.h>
#include "net.h"
#include "lwip/udp.h"
#include "lwip/pbuf.h"

#define SEC 200u
#define AGAIN (4 * 3600 * SEC)          /* this long after it went well, */
#define LATER (300 * SEC)               /* or didn't */

static struct netserv set = { .server = "pool.ntp.org", .state = CLOCK_OFF };
static enum { IDLE, NAME, TIME } step;
static struct udp_pcb *pcb;
static ULONG next, sent, id, addr, tries;
static volatile bool there;             /* an answer: */
static ULONG secs, secs_at;             /* seconds since 1970 in Greenwich, and hz_200 then */

/* ---- dates ----------------------------------------------------------------------------- */

static int days_to(int y, int m, int d)         /* from 1.1.1970 */
{
	y -= m <= 2;
	int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static int sunday(int y, int m, int d) { int n = days_to(y, m, d); return n + (10 - n % 7) % 7; }       /* the first from then on; 1.1.1970 was a Thursday */

static ULONG local(ULONG t)             /* as the XBIOS's Gettime has it */
{
	int z = set.zone * 60, y, m, d;
	t += (ULONG)z;
	int n = (int)(t / 86400);
	for (y = 1970; days_to(y + 1, 1, 1) <= n; y++)
		;
	ULONG from = 0, to = 0;
	if (set.summer == SUMMER_USA) {         /* 2 o'clock, by the clock on the wall */
		from = (ULONG)sunday(y, 3, 8) * 86400 + 7200;
		to = (ULONG)sunday(y, 11, 1) * 86400 + 3600;
	} else if (set.summer == SUMMER_EUROPE) {       /* 1 o'clock in Greenwich */
		from = (ULONG)sunday(y, 3, 25) * 86400 + 3600 + (ULONG)z;
		to = (ULONG)sunday(y, 10, 25) * 86400 + 3600 + (ULONG)z;
	}
	if (t >= from && t < to) {
		t += 3600;
		n = (int)(t / 86400);
	}
	for (m = 1; m < 12 && days_to(y, m + 1, 1) <= n; m++)
		;
	d = n - days_to(y, m, 1) + 1;
	t %= 86400;
	return (ULONG)(y - 1980) << 25 | (ULONG)m << 21 | (ULONG)d << 16 | t / 3600 << 11 | t / 60 % 60 << 5 | t % 60 / 2;
}

static int seconds(ULONG g)             /* a Gettime, to compare two */
{
	return days_to((int)(g >> 25) + 1980, (int)(g >> 21 & 15), (int)(g >> 16 & 31)) * 86400 +
	       (int)(g >> 11 & 31) * 3600 + (int)(g >> 5 & 63) * 60 + (int)(g & 31) * 2;
}

/* ---- the network ----------------------------------------------------------------------- */

static ULONG rnd(void) { return id = (id + sv.hz_200) * 2654435761u + 12345 + (ULONG)arch_gettime(); }

static void stop(UBYTE state, ULONG wait)
{
	if (pcb)
		udp_remove(pcb);
	pcb = NULL;
	step = IDLE;
	set.state = state;
	next = sv.hz_200 + wait;
}

static bool numbers(const char *s, ULONG *a)    /* 192.168.1.1 */
{
	ULONG v = 0;
	for (int i = 0; i < 4; i++) {
		ULONG b = 0;
		int n = 0;
		if (i && *s++ != '.')
			return false;
		for (; *s >= '0' && *s <= '9' && n < 3; n++)
			b = b * 10 + (ULONG)(*s++ - '0');
		if (!n || b > 255)
			return false;
		v |= b << 8 * i;
	}
	*a = v;
	return !*s;
}

static void got(void *arg, struct udp_pcb *u, struct pbuf *p, const ip_addr_t *from, u16_t port);

static void ask(void)                   /* what this step wants to know */
{
	UBYTE b[80];
	int n = 0;
	ULONG to = step == NAME ? inet_dns() : addr;
	if (!pcb) {
		if (!(pcb = udp_new()))
			return;
		ip_addr_t a = IPADDR4_INIT(to);
		if (udp_connect(pcb, &a, step == NAME ? 53 : 123) != ERR_OK) {
			udp_remove(pcb);
			pcb = NULL;
			return;
		}
		udp_recv(pcb, got, NULL);
	}
	memset(b, 0, sizeof b);
	rnd();
	if (step == NAME) {
		b[0] = (UBYTE)(id >> 8);
		b[1] = (UBYTE)id;
		b[2] = 1;                       /* please look it up */
		b[5] = 1;                       /* one question */
		n = 12;
		for (const char *s = set.server; *s;) {
			int l = 0;
			while (s[l] && s[l] != '.')
				l++;
			if (!l || l > 63) {
				stop(CLOCK_NONAME, LATER);
				return;
			}
			b[n++] = (UBYTE)l;
			memcpy(b + n, s, (size_t)l);
			n += l;
			s += l + (s[l] != 0);
		}
		n++;                            /* the end of the name */
		b[n + 1] = 1;                   /* its address, */
		b[n + 3] = 1;                   /* in the Internet */
		n += 4;
	} else {
		b[0] = 0x23;                    /* version 4, a client */
		memcpy(b + 40, &id, 4);         /* comes back in the answer */
		n = 48;
	}
	struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)n, PBUF_RAM);
	if (!p)
		return;
	pbuf_take(p, b, (u16_t)n);
	udp_send(pcb, p);
	pbuf_free(p);
	sent = sv.hz_200;
	tries++;
}

static int skip(const UBYTE *b, int n, int i)   /* past a name; n: there is no end */
{
	while (i < n && b[i]) {
		if (b[i] >= 0xC0)
			return i + 2;
		i += b[i] + 1;
	}
	return i + 1;
}

static void got(void *arg, struct udp_pcb *u, struct pbuf *p, const ip_addr_t *from, u16_t port)
{
	static UBYTE b[512];
	int n = pbuf_copy_partial(p, b, sizeof b, 0);
	(void)arg; (void)u; (void)from; (void)port;
	pbuf_free(p);
	if (step == NAME) {
		if (n < 12 || b[0] != (UBYTE)(id >> 8) || b[1] != (UBYTE)id || !(b[2] & 0x80))
			return;
		int k = b[6] << 8 | b[7], i = skip(b, n, 12) + 4;
		for (; k > 0 && i < n; k--) {
			i = skip(b, n, i);
			if (i + 10 > n)
				break;
			int type = b[i] << 8 | b[i + 1], l = b[i + 8] << 8 | b[i + 9];
			if (type == 1 && l == 4 && i + 14 <= n) {
				memcpy(&addr, b + i + 10, 4);
				udp_remove(pcb);
				pcb = NULL;
				step = TIME;
				tries = 0;
				ask();
				return;
			}
			i += 10 + l;
		}
		stop(CLOCK_NONAME, LATER);
	} else if (step == TIME) {
		if (n < 48 || (b[0] & 7) != 4 || b[0] >> 6 == 3 || !b[1] || b[1] > 15 || memcmp(b + 24, &id, 4))
			return;                 /* not an answer, not to us, or its own clock isn't right */
		ULONG v = (ULONG)b[40] << 24 | (ULONG)b[41] << 16 | (ULONG)b[42] << 8 | b[43];
		secs = v - 2208988800u + (b[44] >> 7);  /* from 1900 to 1970; past 2036 it runs over, and that fits */
		secs_at = sv.hz_200;
		stop(CLOCK_ASKS, AGAIN);
		there = true;
	}
}

void clock_tick(void)
{
	if (!(set.on & SERV_CLOCK) || there)
		return;
	if (!net_ip) {
		if (step != IDLE)
			stop(CLOCK_WAIT, 0);
		return;
	}
	if (step == IDLE) {
		if ((LONG)(sv.hz_200 - next) < 0)
			return;
		set.state = CLOCK_ASKS;
		tries = 0;
		step = numbers(set.server, &addr) ? TIME : NAME;
		if (step == NAME && !inet_dns())
			stop(CLOCK_NONAME, LATER);
		else
			ask();
	} else if (sv.hz_200 - sent > 2 * SEC) {
		if (tries >= 4)
			stop(step == NAME ? CLOCK_NONAME : CLOCK_SILENT, LATER);
		else
			ask();
	}
}

void clksync(void);                     /* gemdos/glue.c: GEMDOS's own time from the clock */

void clock_work(void)
{
	if (!there)
		return;
	ULONG f = arch_irq_save();
	ULONG t = local(secs + (sv.hz_200 - secs_at) / SEC), old = arch_gettime();
	int off = seconds(old) - seconds(t);
	if (off < -2 || off > 2)                /* the clock has only even seconds */
		arch_settime(t);
	else
		off = 0;
	set.off = off;
	set.when = t;
	set.state = CLOCK_SET;
	there = false;
	arch_irq_restore(f);
	clksync();
}

/* ---- the settings; with interrupts off --------------------------------------------------- */

void clock_get(struct netserv *s) { *s = set; }

void clock_now(void)
{
	if (set.on & SERV_CLOCK)
		stop(net_ip ? CLOCK_ASKS : CLOCK_WAIT, 0);
}

void clock_put(const struct netserv *s)
{
	set.on = s->on & SERV_CLOCK;
	set.summer = s->summer <= SUMMER_EUROPE ? s->summer : 0;
	set.zone = s->zone >= -720 && s->zone <= 840 ? s->zone : 0;
	memcpy(set.server, s->server, sizeof set.server);
	set.server[sizeof set.server - 1] = 0;
	there = false;
	if (set.on)
		clock_now();
	else
		stop(CLOCK_OFF, 0);
}
