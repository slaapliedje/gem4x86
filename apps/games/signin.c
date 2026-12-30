/* Signing in on a phone, see signin.h. A web server for one page, on this network only and only while the QR code is shown. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include "signin.h"

/* the way in GOG's own program Galaxy uses; the other open source downloaders use it too */
#define LOGIN "https://auth.gog.com/auth?client_id=46899977096215655&amp;redirect_uri=https%3A%2F%2Fembed.gog.com%2Fon_login_success%3Forigin%3Dclient&amp;response_type=code&amp;layout=client2"

#define NCONN 6                         /* a phone opens some it never uses */
#define PATIENCE 20                     /* seconds */
static struct conn { int fd, n; time_t since; char in[4096]; } cn[NCONN];

#define HEAD "<!DOCTYPE html><html lang=en><meta charset=utf-8><meta name=viewport content=\"width=device-width\"><title>gem4x86</title>" \
	"<style>body{font:18px sans-serif;max-width:32em;margin:auto;padding:1em}a,button{display:block;width:100%;box-sizing:border-box;padding:.8em;" \
	"margin:1em 0;font:inherit;text-align:center;background:#262;color:#fff;border:0;text-decoration:none}textarea{width:100%;box-sizing:border-box;font:inherit}</style>"
static const char top[] = HEAD "<h1>Sign in to GOG</h1>";
static const char page[] = "<ol><li>Sign in on GOG's own page. Your password goes only there."
	"<a href=\"" LOGIN "\" target=_blank rel=noreferrer>Open GOG</a>"
	"<li>The page after that is empty or says little. That is right: <b>copy its address</b>.<li>Come back here and paste it:"
	"<form method=post><textarea name=a rows=4 autocomplete=off autocapitalize=off spellcheck=false required></textarea><button>Send it to my PC</button></form></ol>";
static const char wrong[] = "<p><b>There was no code in that.</b> It must be the address of the page GOG shows after you signed in, with <i>code=</i> in it.";
static const char done[] = HEAD "<h1>That's it</h1><p>Your PC has it. You can close this page, and the one of GOG.";

static int soft(int fd)                 /* never wait on it */
{
	return fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
}

static int secret(char *s, int n)
{
	static const char sign[33] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
	unsigned char b[32];
	int f = open("/dev/urandom", O_RDONLY), r;
	if (f < 0) return 0;
	r = (int)read(f, b, (size_t)n);
	close(f);
	if (r != n) return 0;
	for (int i = 0; i < n; i++) s[i] = sign[b[i] & 31];
	s[n] = 0;
	return 1;
}

int si_open(struct signin *s, unsigned ip, int port)
{
	struct sockaddr_in a;
	const unsigned char *p = (const unsigned char *)&ip;
	int on = 1, e;
	memset(s, 0, sizeof *s);
	s->listener = -1;
	for (int i = 0; i < NCONN; i++) cn[i].fd = -1;
	if (!secret(s->secret, 10)) return EIO;
	if ((s->listener = socket(AF_INET, SOCK_STREAM, 0)) < 0) return errno;
	setsockopt(s->listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)port);
	if (bind(s->listener, (struct sockaddr *)&a, sizeof a) < 0 || listen(s->listener, 4) < 0 || soft(s->listener) < 0) {
		e = errno;
		si_close(s);
		return e ? e : EIO;
	}
	e = sprintf(s->url, "http://%d.%d.%d.%d", p[0], p[1], p[2], p[3]);
	if (port != 80) e += sprintf(s->url + e, ":%d", port);
	sprintf(s->url + e, "/%s", s->secret);
	return 0;
}

static void hang_up(struct conn *c)
{
	if (c->fd >= 0) close(c->fd);
	memset(c, 0, sizeof *c);                /* the code was in it */
	c->fd = -1;
}

void si_close(struct signin *s)
{
	for (int i = 0; i < NCONN; i++) hang_up(&cn[i]);
	if (s->listener >= 0) close(s->listener);
	memset(s, 0, sizeof *s);
	s->listener = -1;
}

static int hex(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

static void decode(char *s)             /* a form's %3D and + */
{
	char *d = s;
	for (; *s; s++)
		if (*s == '%' && s[1] && hex(s[1]) >= 0 && hex(s[2]) >= 0) { *d++ = (char)(hex(s[1]) << 4 | hex(s[2])); s += 2; }
		else *d++ = *s == '+' ? ' ' : *s;
	*d = 0;
}

static int sign_ok(int c) { return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '-' || c == '_' || c == '.' || c == '~'; }

int si_code(const char *p, char *code, int size)
{
	const char *q = p, *found = NULL;
	int n = 0;
	while ((q = strstr(q, "code=")) != NULL) {      /* not some other_code= */
		if (q == p || q[-1] == '?' || q[-1] == '&' || q[-1] == '#' || q[-1] == ' ') { found = q + 5; break; }
		q++;
	}
	if (!found) {
		if (strpbrk(p, ":/=?")) return 0;       /* an address without one */
		found = p + strspn(p, " \r\n\t");
	}
	while (sign_ok((unsigned char)found[n])) n++;
	if (n < 20 || n >= size) return 0;
	if (found == p + strspn(p, " \r\n\t") && found[n + strspn(found + n, " \r\n\t")]) return 0;     /* words */
	memcpy(code, found, (size_t)n);
	code[n] = 0;
	return 1;
}

static void answer(struct conn *c, const char *status, const char *body)
{
	char h[300];
	int l = (int)strlen(body), n = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\n"
	                                        "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n", status, l);
	if (write(c->fd, h, (size_t)n) == n)    /* less than a socket holds: at once */
		(void)!write(c->fd, body, (size_t)l);
	hang_up(c);
}

static void show_page(struct conn *c, const char *say)
{
	char b[sizeof top + sizeof wrong + sizeof page];
	strcpy(b, top); strcat(b, say); strcat(b, page);
	answer(c, "200 OK", b);
}

static void request(struct signin *s, struct conn *c)   /* what came so far */
{
	char *end = strstr(c->in, "\r\n\r\n"), *p = c->in, *l;
	int post, want = 0, n = (int)strlen(s->secret);
	if (!end) {
		if (c->n >= (int)sizeof c->in - 1) answer(c, "431 Too Large", "");
		return;
	}
	post = !strncmp(p, "POST /", 6);
	if (!post && strncmp(p, "GET /", 5)) { answer(c, "405 Not Allowed", ""); return; }
	p += post ? 6 : 5;
	if (strncmp(p, s->secret, (size_t)n) || (p[n] != ' ' && p[n] != '?')) { answer(c, "404 Not Found", "Nothing here."); return; }
	if (!post) {
		show_page(c, "");
		if (s->state == SI_WAIT) s->state = SI_SEEN;
		return;
	}
	for (l = strstr(c->in, "\r\n"); l && l < end; l = strstr(l + 2, "\r\n"))
		if (!strncasecmp(l + 2, "Content-Length:", 15)) want = atoi(l + 17);
	end += 4;
	if (want < 0 || want >= (int)sizeof c->in - (int)(end - c->in)) { answer(c, "413 Too Large", ""); return; }
	if (c->n - (int)(end - c->in) < want) return;   /* the rest is on its way */
	end[want] = 0;
	if (!strncmp(end, "a=", 2)) {
		decode(end + 2);
		if (si_code(end + 2, s->code, sizeof s->code)) {
			s->state = SI_DONE;
			answer(c, "200 OK", done);
			return;
		}
	}
	s->state = SI_WRONG;
	show_page(c, wrong);
}

void si_poll(struct signin *s)
{
	int fd, i;
	if (s->listener < 0) return;
	while ((fd = accept(s->listener, NULL, NULL)) >= 0) {
		int old = 0;
		for (i = 0; i < NCONN && cn[i].fd >= 0; i++)
			if (cn[i].since < cn[old].since) old = i;
		if (i == NCONN) hang_up(&cn[i = old]);  /* the one that says nothing the longest */
		soft(fd);
		cn[i].fd = fd;
		cn[i].since = time(NULL);
	}
	for (i = 0; i < NCONN && s->state != SI_DONE; i++) {
		struct conn *c = &cn[i];
		int n;
		if (c->fd < 0) continue;
		n = (int)read(c->fd, c->in + c->n, sizeof c->in - 1 - (size_t)c->n);
		if (n > 0) {
			c->n += n;
			c->in[c->n] = 0;
			request(s, c);
		} else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK) || time(NULL) - c->since > PATIENCE)
			hang_up(c);
	}
}
