/* IPX, the network of the DOS games, carried in UDP as DOSBox does it (IPXNET), so that both can play together.
 * One PC is the server: it gives everybody a node number (their address and port) and passes the packets on. Without
 * the command IPXNET there is no IPX, as on a PC without a driver. IPXNET CONNECT to 127.0.0.1, which is what GOG's
 * settings say, or to nothing asks everybody on the home network and takes the first server that answers.
 * With an invitation (seal.h; the launcher makes one, or somebody types it in) it goes over the internet instead: the
 * same packets, sealed. The host then knows the others by their random number, wherever their packets come from.
 * Programs hand over "event control blocks" (ECBs) in their first megabyte; they look at a byte in them or are called. */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "rundos.h"
#include "seal.h"

#define HEAD 30                         /* checksum 2, length 2, hops, type; to: net 4, node 6, socket 2; from: the same */
#define LARGEST 1424
#define NPEER 16
#define NECB 64
#define NSOCK 32

static int fd = -1, serving;
static struct sockaddr_in server;
static u8 node[6], net[4];              /* ours */
static struct { struct sockaddr_in a; u32 heard; u8 node[6]; struct opener key; } peer[NPEER];
static int npeer;

static struct invite inv; static int asked;     /* 1 host with it, 2 join; 3 join the address in who */
static char who[64];
static int sealed;                      /* this connection is */
static struct sealer me;
static struct opener host; static int met;
static u32 said;                        /* when we last sent something */

static struct { u32 a; u16 sock; u8 what; u32 when; } ecb[NECB];        /* 1 listens, 2 a timer: oldest first */
static int necb;
static u32 esr[NECB]; static u8 esrl[NECB]; static int nesr, calling;   /* finished, to be called */
static u16 sock[NSOCK]; static int nsock;                               /* open; as they are in memory */
static struct { u16 n; u8 d[LARGEST]; } late[8]; static int nlate;      /* came while nobody listened */
static struct vm86 back;

int ipx_there(void) { return fd >= 0; }

static void put16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static u32 far(u32 a) { return LIN(M16(a + 2), M16(a)); }

static void finished(u32 a, u8 code, int timer)
{
	M8(a + 9) = code;
	M8(a + 8) = 0;
	if (M32(a + 4) && nesr < NECB) {
		esrl[nesr] = timer ? 0 : 0xFF;
		esr[nesr++] = a;
	}
}

static void drop(int i) { necb--; memmove(ecb + i, ecb + i + 1, (size_t)(necb - i) * sizeof *ecb); }

static int is_open(u16 s) { for (int i = 0; i < nsock; i++) if (sock[i] == s) return 1; return 0; }

static int deliver(const u8 *p, u32 n)  /* a packet for a program here: 0 nobody listens just now */
{
	u16 s = ((const u16p *)(p + 16))->v;
	for (int i = 0; i < necb; i++) {
		if (ecb[i].what != 1 || ecb[i].sock != s)
			continue;
		u32 a = ecb[i].a, at = 0, k = M16(a + 0x22);
		drop(i);
		for (u32 f = 0; f < k && f < 16 && at < n; f++) {
			u32 to = far(a + 0x24 + 6 * f), len = M16(a + 0x28 + 6 * f);
			if (len > n - at) len = n - at;
			if (len > 0x100000 - to) len = 0x100000 - to;
			memcpy(mem + to, p + at, len);
			at += len;
		}
		memcpy(mem + a + 0x1C, p + 22, 6);
		finished(a, at < n ? 0xFD : 0, 0);
		return 1;
	}
	return 0;
}

static void arrived(const u8 *p, u32 n)
{
	u32 len = (u32)p[2] << 8 | p[3];
	if (n < HEAD || len < HEAD || len > n || len > LARGEST || !is_open(((const u16p *)(p + 16))->v))
		return;
	if (!deliver(p, len) && nlate < 8) {
		late[nlate].n = (u16)len;
		memcpy(late[nlate++].d, p, len);
	}
}

static void to(const struct sockaddr_in *a, const u8 *p, u32 n)
{
	static u8 b[LARGEST + SEAL_MORE];
	if (sealed && n <= LARGEST) { n = (u32)seal(&me, b, p, n); p = b; }
	said = hz200();
	(void)sendto(fd, p, n, 0, (const struct sockaddr *)a, sizeof *a);
}

static int everybody(const u8 *n) { return !memcmp(n, "\377\377\377\377\377\377", 6); }

static void node_of(u8 *n, const struct sockaddr_in *a) { memcpy(n, &a->sin_addr.s_addr, 4); memcpy(n + 4, &a->sin_port, 2); }

static void pass_on(const u8 *p, u32 n, const u8 *from) /* the server: to whom it is for */
{
	for (int i = 0; i < npeer; i++)
		if (memcmp(peer[i].node, from, 6) && (everybody(p + 10) || !memcmp(peer[i].node, p + 10, 6)))
			to(&peer[i].a, p, n);
	if (memcmp(node, from, 6) && (everybody(p + 10) || !memcmp(node, p + 10, 6)))
		arrived(p, n);
}

static void registration(u8 *p)         /* the packet that asks for a number */
{
	memset(p, 0, HEAD);
	put16(p, 0xFFFF);
	put16(p + 2, HEAD);
	put16(p + 16, 2);
	put16(p + 28, 2);
}

static int same(const struct sockaddr_in *a, const struct sockaddr_in *b) { return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port; }

static void joins(const struct sockaddr_in *a, const struct opener *key)
{
	u8 p[HEAD];
	int i;
	for (i = 0; i < npeer && !(key ? !memcmp(peer[i].key.id, key->id, 8) : same(&peer[i].a, a)); i++) ;
	if (i == NPEER) {                       /* full: whoever has been silent for five minutes goes */
		for (i = 0; i < NPEER && hz200() - peer[i].heard < 60000; i++) ;
		if (i == NPEER) return;
	}
	if (i == npeer) npeer++;
	peer[i].a = *a;
	peer[i].heard = hz200();
	if (key) { peer[i].key = *key; memcpy(peer[i].node, key->id, 6); }      /* (nobody needs to know the others' addresses) */
	else node_of(peer[i].node, a);
	registration(p);
	memcpy(p + 10, peer[i].node, 6);
	p[21] = 1;                              /* from network 1, the server */
	memcpy(p + 22, node, 6);
	to(a, p, HEAD);
}

static int asks(const u8 *p) { return p[16] == 0 && p[17] == 2 && !memcmp(p + 10, "\0\0\0\0\0\0", 6); }

static void read_sealed(const struct sockaddr_in *a, const u8 *p, u32 n)
{
	static u8 q[2048];
	struct opener o;
	u8 id[8];
	long k;
	int i;
	if (!seal_id(p, n, id) || !memcmp(id, me.id, 8)) return;
	if (!serving) {
		if (met && (k = seal_open(&host, q, p, n)) >= HEAD) arrived(q, (u32)k);
		return;
	}
	for (i = 0; i < npeer && memcmp(peer[i].key.id, id, 8); i++) ;
	if (i < npeer) o = peer[i].key; else open_start(&o, inv.secret, id);
	if ((k = seal_open(&o, q, p, n)) < HEAD) return;
	if (asks(q)) { joins(a, &o); return; }
	if (i == npeer) return;
	peer[i].key = o;
	peer[i].a = *a;                         /* a router may give them another port on the way */
	peer[i].heard = hz200();
	memcpy(q + 22, peer[i].node, 6);
	pass_on(q, (u32)k, peer[i].node);
}

static void read_all(void)              /* what has come over the network */
{
	static u8 p[2048];
	struct sockaddr_in a;
	for (int k = 0; k < 40; k++) {
		socklen_t al = sizeof a;
		long n = recvfrom(fd, p, sizeof p, 0, (struct sockaddr *)&a, &al);
		if (n <= 0) return;
		if (n < HEAD) continue;
		if (sealed) { read_sealed(&a, p, (u32)n); continue; }
		if (!serving) {
			if (a.sin_addr.s_addr == server.sin_addr.s_addr && a.sin_port == server.sin_port)
				arrived(p, (u32)n);
			continue;
		}
		if (asks(p)) {
			joins(&a, NULL);
			continue;
		}
		for (int i = 0; i < npeer; i++)         /* only from those who have joined, and under their own number */
			if (same(&peer[i].a, &a)) {
				peer[i].heard = hz200();
				memcpy(p + 22, peer[i].node, 6);
				pass_on(p, (u32)n, p + 22);
				break;
			}
	}
}

void ipx_tick(void)
{
	if (fd < 0) return;
	read_all();
	if (sealed && !serving && hz200() - said > 3000) {      /* the routers on the way forget silent ones */
		u8 p[HEAD];
		registration(p);
		to(&server, p, HEAD);
	}
	for (int i = 0; i < necb; i++)
		if (ecb[i].what == 2 && (int)(hz200() - ecb[i].when) >= 0) {
			u32 a = ecb[i].a;
			drop(i--);
			finished(a, 0, 1);
		}
}

static void send_ecb(u32 a)
{
	static u8 p[LARGEST];
	u32 n = 0, k = M16(a + 0x22);
	for (u32 f = 0; f < k && f < 16; f++) {
		u32 from = far(a + 0x24 + 6 * f), len = M16(a + 0x28 + 6 * f);
		if (len > LARGEST - n || len > 0x100000 - from) { finished(a, 0xFD, 0); return; }
		memcpy(p + n, mem + from, len);
		n += len;
	}
	if (n < HEAD) { finished(a, 0xFD, 0); return; }
	put16(p, 0xFFFF);
	put16(p + 2, n);
	p[4] = 0;
	memcpy(p + 18, net, 4);
	memcpy(p + 22, node, 6);
	memcpy(p + 28, mem + a + 0x0A, 2);
	if (M16(a + 0x22)) {                    /* the program finds the finished header in its own copy, too */
		u32 h = far(a + 0x24), len = M16(a + 0x28);
		if (len >= HEAD && h <= 0x100000 - HEAD) memcpy(mem + h, p, HEAD);
	}
	int own = !memcmp(p + 10, node, 6);
	if (!own) {
		if (serving) pass_on(p, n, node);
		else to(&server, p, n);
	}
	finished(a, 0, 0);
	if (own || everybody(p + 10))           /* a card hears itself */
		arrived(p, n);
}

static int cancel(u32 a)
{
	for (int i = 0; i < necb; i++)
		if (ecb[i].a == a) { drop(i); M8(a + 9) = 0xFC; M8(a + 8) = 0; return 0; }
	return 0xFF;
}

static void wait_for(u32 a, u8 what, u32 ticks)
{
	(void)cancel(a);
	if (necb == NECB) { M8(a + 9) = 0xFF; M8(a + 8) = 0; return; }
	ecb[necb].a = a; ecb[necb].what = what; ecb[necb].sock = M16(a + 0x0A);
	ecb[necb++].when = hz200() + ticks * 11;        /* of 18.2 a second */
	M8(a + 8) = what == 1 ? 0xFE : 0xFD;
}

/* INT 7Ah, or the far call INT 2Fh, 7A00h gives out */
void ipx_service(void)
{
	u32 a = LIN(cpu.es, SI);
	if (fd < 0) return;
	switch (BX) {
	case 0: {                               /* open */
		u16 s = (u16)DX;
		if (!s) for (u32 k = 0x4002; ; k++) { s = (u16)(k >> 8 | k << 8); if (!is_open(s)) break; }
		if (is_open(s)) { SETAL(0xFF); break; }
		if (nsock == NSOCK) { SETAL(0xFE); break; }
		sock[nsock++] = s;
		SETAL(0);
		SET16(cpu.edx, s);
		break;
	}
	case 1:                                 /* close */
		for (int i = 0; i < nsock; i++) if (sock[i] == DX) { sock[i] = sock[--nsock]; break; }
		for (int i = 0; i < necb; i++) if (ecb[i].sock == DX && ecb[i].what == 1) { M8(ecb[i].a + 9) = 0xFC; M8(ecb[i].a + 8) = 0; drop(i--); }
		break;
	case 2:                                 /* the way to an address: always direct */
		memcpy(PTR(cpu.es, DI), PTR(cpu.es, SI + 4), 6);
		SET16(cpu.ecx, 1);
		SETAL(0);
		break;
	case 3: send_ecb(a); SETAL(0); break;
	case 4:
		if (!is_open(M16(a + 0x0A))) { M8(a + 9) = 0xFF; M8(a + 8) = 0; SETAL(0xFF); break; }
		wait_for(a, 1, 0);
		SETAL(0);
		for (int i = 0; i < nlate; i++)
			if (deliver(late[i].d, late[i].n)) { nlate--; memmove(late + i, late + i + 1, (size_t)(nlate - i) * sizeof *late); break; }
		break;
	case 5: case 7: wait_for(a, 2, AX); SETAL(0); break;
	case 6: SETAL((u32)cancel(a)); break;
	case 8: SETAX(M32(0x46C)); break;
	case 9: memcpy(PTR(cpu.es, SI), net, 4); memcpy(PTR(cpu.es, SI + 4), node, 6); break;
	case 0x0A: nap(); ipx_tick(); break;    /* "I have nothing to do" */
	case 0x0B: break;
	case 0x0D: case 0x1A: SETAX(1024); SET16(cpu.ecx, 0); break;
	case 0x10: SETAL(0); break;             /* SPX: no */
	default: break;
	}
}

int ipx_waits(void) { return nesr && !calling; }

void ipx_tell(void)                     /* the program's routine for a finished ECB, as pcbios.c's mouse_tell */
{
	u32 a = esr[0], l = esrl[0], f = M32(a + 4);
	nesr--;
	memmove(esr, esr + 1, (size_t)nesr * sizeof *esr);
	memmove(esrl, esrl + 1, (size_t)nesr);
	calling = 1;
	if (cpu.pm) {
		dpmi_call(f >> 16, f & 0xFFFF, l, a >> 4, a & 15);
		calling = 0;
		return;
	}
	back = cpu;
	SET16(cpu.esp, SP - 4);
	M16(LIN(cpu.ss, SP)) = STUBS + 4 * 0xF7;
	M16(LIN(cpu.ss, SP + 2)) = ROM;
	SETAX(l);
	cpu.es = a >> 4;
	SET16(cpu.esi, a & 15);
	cpu.eflags &= ~FL_I;
	cpu.cs = f >> 16;
	cpu.eip = f & 0xFFFF;
}

void ipx_told(void) { if (calling) { cpu = back; calling = 0; } }

/* ---- the command ----------------------------------------------------------------------------------- */

static int say(const char *s, const char *t)
{
	char b[160];
	snprintf(b, sizeof b, s, t);
	for (const char *p = b; *p; p++) tty((u8)*p);
	tty('\r'); tty('\n');
	return 0;
}

void ipx_close(void)
{
	if (fd >= 0) close(fd);
	fd = -1;
	sealed = met = 0;
	serving = npeer = necb = nesr = nsock = nlate = calling = 0;
}

static int open_port(u32 port)
{
	struct sockaddr_in a;
	int on = 1;
	ipx_close();
	if ((fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) return 0;
	(void)setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((u16)port);
	if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0) { ipx_close(); return 0; }
	return 1;
}

static int random8(u8 *p)
{
	int f = open("/dev/urandom", O_RDONLY);
	long n = f < 0 ? -1 : read(f, p, 8);
	if (f >= 0) close(f);
	return n == 8;
}

static int seal_begin(void)
{
	u8 id[8];
	if (!random8(id)) { ipx_close(); return 0; }
	if (id[0] == 0xFF) id[0] = 1;           /* (not everybody's number) */
	id[1] |= 1;                             /* (nor nobody's) */
	seal_start(&me, inv.secret, id);
	return sealed = 1;
}

static int join_sealed(void)
{
	struct sockaddr_in r;
	u8 p[HEAD], q[2048], id[8];
	if (!open_port(0) || !seal_begin()) return say("IPX: no network", "");
	memset(&server, 0, sizeof server);
	server.sin_family = AF_INET;
	memcpy(&server.sin_addr.s_addr, inv.ip, 4);
	memcpy(&server.sin_port, inv.port, 2);
	say("IPX: asking the host of the invitation. A key gives up ...", "");
	screen_draw();
	for (int k = 0; k < 180; k++) {         /* three minutes for the host to begin */
		registration(p);
		to(&server, p, HEAD);
		for (u32 t = hz200(); hz200() - t < 200; ) {
			socklen_t l = sizeof r;
			long n = recvfrom(fd, q, sizeof q, 0, (struct sockaddr *)&r, &l);
			if (n > 0 && seal_id(q, (size_t)n, id) && memcmp(id, me.id, 8)) {
				u8 b[2048];
				open_start(&host, inv.secret, id);
				if (seal_open(&host, b, q, (size_t)n) >= HEAD && b[16] == 0 && b[17] == 2) {
					met = 1;
					memcpy(net, b + 6, 4);
					memcpy(node, b + 10, 6);
					return say("IPX: connected, and nobody else can listen", "");
				}
			}
			(void)usleep(10000);
			if (key_get(0) >= 0) { (void)key_get(1); ipx_close(); return say("IPX: given up", ""); }
		}
	}
	ipx_close();
	return say("IPX: the host does not answer", "");
}

void ipx_invited(const char *s)         /* from the launcher: "host CODE", "join CODE" or "join ADDRESS" */
{
	asked = 0;
	while (*s == ' ') s++;
	if (strncasecmp(s, "host ", 5) && strncasecmp(s, "join ", 5)) return;
	if (invite_read(&inv, s + 5)) asked = (*s | 32) == 'h' ? 1 : 2;
	else if ((*s | 32) == 'j') { asked = 3; snprintf(who, sizeof who, "%s", s + 5); }
}

static int join(const char *host, u32 port)
{
	struct sockaddr_in a, r;
	int all = !*host || !strcasecmp(host, "localhost") || !strncmp(host, "127.", 4);
	u8 p[HEAD], q[2048];
	if (!open_port(0)) return say("IPX: no network", "");
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((u16)port);
	if (all) a.sin_addr.s_addr = 0xFFFFFFFFu;
	else if ((a.sin_addr.s_addr = inet_addr(host)) == 0xFFFFFFFFu) {
		struct hostent *h = gethostbyname(host);
		if (!h) { ipx_close(); return say("IPX: %s is not known", host); }
		memcpy(&a.sin_addr.s_addr, h->h_addr_list[0], 4);
	}
	say(all ? "IPX: looking for the host on this network ..." : "IPX: asking %s ...", host);
	screen_draw();
	registration(p);
	for (int k = 0; k < (all ? 60 : 10); k++) {     /* a minute for the other one to get ready */
		to(&a, p, HEAD);
		for (u32 t = hz200(); hz200() - t < 200; ) {
			socklen_t l = sizeof r;
			long n = recvfrom(fd, q, sizeof q, 0, (struct sockaddr *)&r, &l);
			if (n >= HEAD && q[16] == 0 && q[17] == 2 && (all || r.sin_addr.s_addr == a.sin_addr.s_addr)) {
				server = r;
				memcpy(net, q + 6, 4);
				memcpy(node, q + 10, 6);
				return say("IPX: connected to %s", inet_ntoa(r.sin_addr));
			}
			(void)usleep(10000);
			if (key_get(0) >= 0) { (void)key_get(1); ipx_close(); return say("IPX: given up", ""); }
		}
	}
	ipx_close();
	return say("IPX: nobody answers", "");
}

int ipx_command(const char *s)
{
	char w[3][64] = { "", "", "" };
	(void)sscanf(s, " %63s %63s %63s", w[0], w[1], w[2]);
	if (!strcasecmp(w[0], "startserver")) {
		u32 port = atoi(w[1]) > 0 ? (u32)atoi(w[1]) : 213;
		if (asked == 1) port = (u32)inv.port[0] << 8 | inv.port[1];
		if (!open_port(port) || (asked == 1 && !seal_begin())) return say("IPX: no network, or its port is in use", "");
		serving = 1;
		memset(net, 0, 4);
		memcpy(node, "\177\0\0\1", 4);
		put16(node + 4, port);
		if (sealed) { memcpy(node, me.id, 6); return say("IPX: this PC is the host of the invitation", ""); }
		return say("IPX: this PC is the host. Others: IPXNET CONNECT and its address", "");
	}
	if (!strcasecmp(w[0], "connect") && asked == 2) return join_sealed();
	if (!strcasecmp(w[0], "connect") && asked == 3) return join(who, 213);
	if (!strcasecmp(w[0], "connect")) return join(w[1], atoi(w[2]) > 0 ? (u32)atoi(w[2]) : 213);
	if (!strcasecmp(w[0], "disconnect") || !strcasecmp(w[0], "stopserver")) { ipx_close(); return 0; }
	return say(fd < 0 ? "IPX: not connected. IPXNET STARTSERVER, or IPXNET CONNECT address" : serving ? "IPX: this PC is the host" : "IPX: connected to %s", inet_ntoa(server.sin_addr));
}
