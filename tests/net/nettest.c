/* NETTEST.TOS: the C library's sockets on gem4x86, against tests/net/server.py
 * at 10.0.2.2 (QEMU's name for the computer it runs on). Writes NET.LOG. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <arpa/nameser.h>
#include <resolv.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <osbind.h>

static FILE *lg;
static unsigned char buf[70000];
static void say(int ok, const char *what, long a, long b)
{
	fprintf(lg, "%s %s (%ld, %ld)\n", ok ? "PASS" : "FAIL", what, a, b);
	fflush(lg);
	fsync(fileno(lg));
	printf("%s\r\n", what);
	fflush(stdout);
}
static struct sockaddr_in at(const char *ip, int port)
{
	struct sockaddr_in a;
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = inet_addr(ip);
	return a;
}
static int dial(const char *ip, int port)
{
	struct sockaddr_in a = at(ip, port);
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0)
		return -1;
	if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) {
		int e = errno;
		close(s);
		errno = e;
		return -1;
	}
	return s;
}
static unsigned long ticks(void) { return clock(); }
static unsigned char pat(long i) { return (unsigned char)(i * 7 + (i >> 8) * 13 + (i >> 16)); }

int main(void)
{
	int port = 7070, s, n, l, c;
	long i, all, bad;
	struct sockaddr_in a;
	socklen_t len;
	fd_set r, w;
	struct timeval tv;
	char name[80] = "";
	FILE *f = fopen("NET.CFG", "r");                /* the port, and perhaps a name to look up */
	if (f) {
		fscanf(f, "%d %79s", &port, name);
		fclose(f);
	}
	lg = fopen("C:\\NET.LOG", "w");

	s = dial("10.0.2.2", port);
	say(s >= 0, "connect", s, errno);
	write(s, "echo hello\n", 11);
	n = read(s, buf, sizeof buf);
	say(n == 6 && !memcmp(buf, "hello\n", 6), "a line there and back", n, errno);
	len = sizeof a;
	say(!getpeername(s, (struct sockaddr *)&a, &len) && a.sin_addr.s_addr == inet_addr("10.0.2.2") && ntohs(a.sin_port) == port, "getpeername", ntohs(a.sin_port), len);
	FD_ZERO(&r); FD_SET(s, &r); tv.tv_sec = 0; tv.tv_usec = 300000;
	n = select(s + 1, &r, NULL, NULL, &tv);
	say(n == 0, "select: nothing yet", n, errno);
	write(s, "later\n", 6);
	FD_ZERO(&r); FD_SET(s, &r); tv.tv_sec = 5; tv.tv_usec = 0;
	n = select(s + 1, &r, NULL, NULL, &tv);
	say(n == 1 && read(s, buf, sizeof buf) == 5, "select: wakes when it comes", n, errno);
	close(s);

	s = dial("10.0.2.2", port + 1);
	say(s < 0 && errno == ECONNREFUSED, "refused", s, errno);

	s = dial("10.0.2.2", port);                     /* 8 MB down */
	write(s, "send 8000000\n", 13);
	unsigned long t = ticks();
	for (all = bad = 0; (n = read(s, buf, sizeof buf)) > 0; all += n)
		for (i = 0; i < n; i++)
			bad += buf[i] != pat(all + i);
	t = ticks() - t;
	say(all == 8000000 && !bad, "8 MB from there", all, bad);
	fprintf(lg, "     %ld KB/s\n", all / 1024 * CLOCKS_PER_SEC / (t ? t : 1));
	close(s);

	s = dial("10.0.2.2", port);                     /* 3 MB up */
	write(s, "take 3000000\n", 13);
	for (all = 0; all < 3000000; all += n) {
		long k = 3000000 - all > 50001 ? 50001 : 3000000 - all;
		for (i = 0; i < k; i++)
			buf[i] = pat(all + i);
		n = write(s, buf, k);
		if (n <= 0)
			break;
	}
	n = read(s, buf, 100);
	buf[n > 0 ? n : 0] = 0;
	say(!strncmp((char *)buf, "good", 4), "3 MB to there", all, errno);
	close(s);

	struct hostent *h;                              /* names: the server's own, */
	res_init();
	_res.nsaddr_list[0] = at("10.0.2.2", port + 2);
	_res.nscount = 1;
	h = gethostbyname("localhost.tosx86.test");
	say(h && *(unsigned long *)h->h_addr == inet_addr("10.1.2.3"), "a name", h ? ntohl(*(unsigned long *)h->h_addr) : 0, h_errno);
	h = gethostbyname("nowhere.tosx86.test");
	say(!h, "a name that isn't", 0, h_errno);

	res_init();                                     /* and DHCP's, by 127.0.0.1 */
	if (name[0]) {
		h = gethostbyname(name);
		say(h != NULL, "DHCP's name server", h ? ntohl(*(unsigned long *)h->h_addr) : 0, h_errno);
	}

	s = socket(AF_INET, SOCK_DGRAM, 0);             /* UDP */
	a = at("10.0.2.2", port);
	n = sendto(s, "ping", 4, 0, (struct sockaddr *)&a, sizeof a);
	len = sizeof a;
	i = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&a, &len);
	say(n == 4 && i == 5 && !memcmp(buf, "PING!", 5) && ntohs(a.sin_port) == port, "UDP", i, errno);
	close(s);

	l = socket(AF_INET, SOCK_STREAM, 0);            /* two of ours */
	a = at("127.0.0.1", 2300);
	n = bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 3);
	fcntl(l, F_SETFL, O_NONBLOCK);
	c = accept(l, NULL, NULL);
	say(!n && c < 0 && errno == EAGAIN, "listen, and nobody there", n, errno);
	fcntl(l, F_SETFL, 0);
	s = dial("127.0.0.1", 2300);
	len = sizeof a;
	c = accept(l, (struct sockaddr *)&a, &len);
	say(s >= 0 && c >= 0 && a.sin_addr.s_addr == inet_addr("127.0.0.1"), "accept", c, errno);
	write(s, "over here", 9);
	n = read(c, buf, sizeof buf);
	shutdown(s, 1);
	i = read(c, buf + 100, 100);
	write(c, "still", 5);
	say(n == 9 && i == 0 && read(s, buf + 200, 100) == 5, "half closed", n, i);
	close(c);
	say(read(s, buf, 10) == 0, "the end", 0, errno);
	close(s);
	close(l);

	s = socket(AF_INET, SOCK_STREAM, 0);            /* without waiting */
	fcntl(s, F_SETFL, O_NONBLOCK);
	a = at("10.0.2.2", port);
	n = connect(s, (struct sockaddr *)&a, sizeof a);
	i = errno;
	FD_ZERO(&w); FD_SET(s, &w); tv.tv_sec = 5; tv.tv_usec = 0;
	int k = select(s + 1, NULL, &w, NULL, &tv), e = 1;
	len = sizeof e;
	getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &len);
	say(n < 0 && i == EINPROGRESS && k == 1 && !e, "connect without waiting", i, e);
	n = read(s, buf, 10);
	say(n < 0 && errno == EAGAIN, "read without waiting", n, errno);
	close(s);

	t = ticks();                                    /* nothing leaks; (QEMU needs a second each with some cards) */
	for (i = bad = 0; i < 200 && ticks() - t < 12 * CLOCKS_PER_SEC; i++) {
		s = dial("10.0.2.2", port);
		if (s < 0) { bad++; continue; }
		write(s, "echo x\n", 7);
		if (read(s, buf, 10) != 2)
			bad++;
		close(s);
	}
	say(!bad && i > 8, "many connections, one after another", i, bad);
	n = open("U:\\DEV\\URANDOM", O_RDONLY);          /* what keys are made of */
	i = read(n, buf, 64);
	for (all = bad = 0; all < 256; all++) {
		int seen = 0;
		for (k = 0; k < 64; k++)
			seen += buf[k] == all;
		bad += seen > 5;
	}
	say(i == 64 && !bad && memcmp(buf, buf + 32, 32), "random bytes", i, bad);
	close(n);
	fprintf(lg, "END\n");
	fclose(lg);
	return 0;
}
