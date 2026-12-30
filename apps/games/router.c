/* The two ways home routers know: NAT-PMP (RFC 6886), a few bytes by UDP, and UPnP, which has web pages for it.
 * Only the router itself is asked, never what else may answer on the network. */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include "router.h"
#define HOURS2 7200

static unsigned char gate[4], me[4];
static unsigned short open_port;        /* 0: nothing to shut */
static int by_pmp;
static char control[300], service[80];  /* UPnP: where on the router, and which of its services */
static unsigned short web;

static void addr(struct sockaddr_in *a, const unsigned char *ip, unsigned short port)
{
	memset(a, 0, sizeof *a);
	a->sin_family = AF_INET;
	a->sin_port = htons(port);
	memcpy(&a->sin_addr.s_addr, ip, 4);
}

static int wait_for(int fd, int ms, int out)
{
	fd_set f;
	struct timeval t = { ms / 1000, ms % 1000 * 1000 };
	FD_ZERO(&f);
	FD_SET(fd, &f);
	return select(fd + 1, out ? NULL : &f, out ? &f : NULL, NULL, &t) > 0;
}

static int ask(unsigned short port, const void *q, int nq, unsigned char *r, int size, int tries)       /* one packet there and one back */
{
	struct sockaddr_in a, from;
	socklen_t l;
	int fd = socket(AF_INET, SOCK_DGRAM, 0), n = 0;
	if (fd < 0) return 0;
	addr(&a, gate, port);
	for (int k = 0; k < tries && n <= 0; k++) {
		if (sendto(fd, q, (size_t)nq, 0, (struct sockaddr *)&a, sizeof a) != nq) break;
		while (wait_for(fd, 300 << k, 0)) {
			l = sizeof from;
			n = (int)recvfrom(fd, r, (size_t)size, 0, (struct sockaddr *)&from, &l);
			if (n > 0 && !memcmp(&from.sin_addr.s_addr, gate, 4)) break;
			if (n <= 0) break;
			n = 0;
		}
	}
	close(fd);
	return n > 0 ? n : 0;
}

/* ---- NAT-PMP */

static int pmp(unsigned short port, long life, unsigned char *outside)
{
	unsigned char q[12] = { 0 }, r[32];
	int n;
	if (outside) {
		if ((n = ask(5351, q, 2, r, sizeof r, 3)) < 12 || r[1] != 128) return ROUTER_SILENT;
		if (r[2] || r[3]) return ROUTER_REFUSES;
		memcpy(outside, r + 8, 4);
	}
	q[1] = 1;
	q[4] = (unsigned char)(port >> 8); q[5] = (unsigned char)port;
	if (life) memcpy(q + 6, q + 4, 2);
	q[8] = (unsigned char)(life >> 24); q[9] = (unsigned char)(life >> 16); q[10] = (unsigned char)(life >> 8); q[11] = (unsigned char)life;
	if ((n = ask(5351, q, 12, r, sizeof r, 3)) < 16 || r[1] != 129) return ROUTER_SILENT;
	if (r[2] || r[3]) return ROUTER_REFUSES;
	if (life && memcmp(r + 10, q + 4, 2)) { (void)pmp(port, 0, NULL); return ROUTER_REFUSES; }      /* another port than ours: no use */
	return ROUTER_OPEN;
}

/* ---- UPnP */

static char *http(const char *head, const char *body)   /* the whole answer, to be freed */
{
	struct sockaddr_in a;
	int fd = socket(AF_INET, SOCK_STREAM, 0), size = 0, n;
	char *b = NULL, *m;
	if (fd < 0) return NULL;
	addr(&a, gate, web);
	if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0 && write(fd, head, strlen(head)) == (long)strlen(head) &&
	    (!*body || write(fd, body, strlen(body)) == (long)strlen(body)))
		while (size < 60000 && (m = realloc(b, (size_t)size + 2049)) != NULL) {
			b = m;
			b[size] = 0;
			if (!wait_for(fd, 4000, 0) || (n = (int)read(fd, b + size, 2048)) <= 0) break;
			size += n;
			b[size] = 0;
			char *h = strstr(b, "\r\n\r\n"), *l = NULL;     /* some leave the line open */
			for (char *p = b; h && p < h; p++) if (!strncasecmp(p, "\r\nContent-Length:", 17)) l = p + 17;
			if (l && size - (h + 4 - b) >= atoi(l)) break;
		}
	close(fd);
	return b;
}

static char *between(const char *s, const char *tag, char *to, size_t n)        /* <tag>this</tag> */
{
	char o[40];
	const char *p, *e;
	snprintf(o, sizeof o, "<%s>", tag);
	if (!s || !(p = strstr(s, o))) return NULL;
	p += strlen(o);
	if (!(e = strchr(p, '<')) || (size_t)(e - p) >= n) return NULL;
	memcpy(to, p, (size_t)(e - p));
	to[e - p] = 0;
	return (char *)e;
}

static int find_upnp(void)
{
	static const char q[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
	static const unsigned char all[4] = { 239, 255, 255, 250 };
	struct sockaddr_in a, from;
	char b[1500], url[300] = "", head[600], *p, *t;
	int fd = socket(AF_INET, SOCK_DGRAM, 0), n;
	if (fd < 0) return 0;
	for (int k = 0; k < 4 && !url[0]; k++) {
		addr(&a, k & 1 ? gate : all, 1900);
		(void)sendto(fd, q, sizeof q - 1, 0, (struct sockaddr *)&a, sizeof a);
		while (!url[0] && wait_for(fd, 1100, 0)) {
			socklen_t l = sizeof from;
			if ((n = (int)recvfrom(fd, b, sizeof b - 1, 0, (struct sockaddr *)&from, &l)) <= 0) break;
			b[n] = 0;
			if (memcmp(&from.sin_addr.s_addr, gate, 4)) continue;
			for (p = b; (p = strchr(p, '\n')) != NULL; )
				if (!strncasecmp(++p, "location:", 9)) { p += 9; p += strspn(p, " \t"); n = (int)strcspn(p, "\r\n"); if (n < (int)sizeof url) sprintf(url, "%.*s", n, p); break; }
		}
	}
	close(fd);
	unsigned i[4], port = 80;
	if (sscanf(url, "http://%u.%u.%u.%u", i, i + 1, i + 2, i + 3) != 4 || i[0] != gate[0] || i[1] != gate[1] || i[2] != gate[2] || i[3] != gate[3]) return 0;
	p = url + 7;
	p += strcspn(p, ":/");
	if (*p == ':') port = (unsigned)strtoul(p + 1, &p, 10);
	if (!port || port > 65535) return 0;
	web = (unsigned short)port;
	snprintf(head, sizeof head, "GET %s HTTP/1.0\r\nHost: %u.%u.%u.%u:%u\r\nConnection: close\r\n\r\n", *p ? p : "/", i[0], i[1], i[2], i[3], port);
	if (!(t = http(head, ""))) return 0;
	control[0] = 0;
	for (p = t; (p = between(p, "serviceType", service, sizeof service)) != NULL; )
		if (strstr(service, ":WANIPConnection:") || strstr(service, ":WANPPPConnection:")) {
			char c[250], *e = strstr(p, "</service>"), *at = between(p, "controlURL", c, sizeof c);
			if (!at || (e && at > e)) continue;
			if (!strncmp(c, "http://", 7)) { char *s = strchr(c + 7, '/'); snprintf(control, sizeof control, "%s", s ? s : "/"); }
			else snprintf(control, sizeof control, "%s%s", c[0] == '/' ? "" : "/", c);
			break;
		}
	free(t);
	return control[0] != 0;
}

static char *soap(const char *what, const char *args)
{
	char head[900], body[1500];
	snprintf(body, sizeof body, "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
	         "<s:Body><u:%s xmlns:u=\"%s\">%s</u:%s></s:Body></s:Envelope>\r\n", what, service, args, what);
	snprintf(head, sizeof head, "POST %s HTTP/1.0\r\nHost: %u.%u.%u.%u:%u\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nContent-Length: %u\r\nSOAPAction: \"%s#%s\"\r\nConnection: close\r\n\r\n",
	         control, gate[0], gate[1], gate[2], gate[3], web, (unsigned)strlen(body), service, what);
	return http(head, body);
}

static int fine(const char *t) { const char *p = t ? strchr(t, ' ') : NULL; return p && !strncmp(p, " 200", 4); }

static int upnp(unsigned short port, unsigned char *outside)
{
	char args[700], ip[40] = "", *t;
	unsigned i[4];
	int ok = 0;
	if (!find_upnp()) return ROUTER_SILENT;
	t = soap("GetExternalIPAddress", "");
	between(t, "NewExternalIPAddress", ip, sizeof ip);
	free(t);
	if (sscanf(ip, "%u.%u.%u.%u", i, i + 1, i + 2, i + 3) != 4) return ROUTER_REFUSES;
	for (int k = 0; k < 4; k++) outside[k] = (unsigned char)i[k];
	for (int k = 0; k < 2 && !ok; k++) {    /* some only do it for ever: then router_close is the end */
		snprintf(args, sizeof args, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>%u</NewInternalPort>"
		         "<NewInternalClient>%u.%u.%u.%u</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>game</NewPortMappingDescription><NewLeaseDuration>%d</NewLeaseDuration>",
		         port, port, me[0], me[1], me[2], me[3], k ? 0 : HOURS2);
		t = soap("AddPortMapping", args);
		ok = fine(t);
		if (!ok && !(t && strstr(t, "<errorCode>725<"))) k = 2;
		free(t);
	}
	return ok ? ROUTER_OPEN : ROUTER_REFUSES;
}

static int of_the_internet(const unsigned char *a)
{
	return !(a[0] == 0 || a[0] == 10 || a[0] == 127 || a[0] >= 224 || (a[0] == 172 && (a[1] & 0xF0) == 16) || (a[0] == 192 && a[1] == 168) ||
	         (a[0] == 169 && a[1] == 254) || (a[0] == 100 && (a[1] & 0xC0) == 64));         /* the last: a provider's own network */
}

int router_open(const unsigned char mine[4], const unsigned char g[4], unsigned short port, unsigned char outside[4])
{
	int r;
	router_close();
	memcpy(gate, g, 4);
	memcpy(me, mine, 4);
	by_pmp = 1;
	r = pmp(port, HOURS2, outside);
	if (r != ROUTER_OPEN) { int u; by_pmp = 0; u = upnp(port, outside); if (u != ROUTER_SILENT) r = u; }
	if (r != ROUTER_OPEN) return r;
	open_port = port;
	return of_the_internet(outside) ? ROUTER_OPEN : ROUTER_INSIDE;
}

void router_close(void)
{
	char args[200];
	if (!open_port) return;
	if (by_pmp) (void)pmp(open_port, 0, NULL);
	else {
		snprintf(args, sizeof args, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>", open_port);
		free(soap("DeletePortMapping", args));
	}
	open_port = 0;
}
