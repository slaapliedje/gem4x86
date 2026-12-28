/* MiNT's socket calls, Fsocket (0x160) to Fshutdown (0x16E). A socket is a MiNT
 * file with the driver below, so that Fread, Fwrite, Fselect, Fcntl and Fclose
 * work on it (ufs.c). The network itself is arch/pc/net/inet.c. */
#include "../include/tos/inet.h"
#include "fs.h"
#include "proc.h"
#include "ufs.h"

unsigned long arch_irq_save(void);
void arch_irq_restore(unsigned long s);

struct sockaddr_in { unsigned short family, port; unsigned long addr; char zero[8]; };
#define AF_INET      2
#define MSG_PEEK     2
#define MSG_DONTWAIT 0x80
#define SOL_SOCKET   0xFFFF
#define SO_NAMESERVER 0x4E53            /* ours: an address, the name server DHCP gave */

static char waiting;                    /* everyone waits here */
void inet_wake(void) { wakeup(&waiting); ufs_selwake(); }

#define SK(f) ((int)(f)->devinfo)

/* r = call, again and again until it isn't "try later" */
#define WAIT(f, extra, call)                                                    \
	({      long r_;                                                        \
		for (;;) {                                                      \
			unsigned long s_ = arch_irq_save();                     \
			r_ = (call);                                            \
			int w_ = W_WAKE;                                        \
			if (r_ == INET_AGAIN && !((f)->flags & 0x100) && !(extra)) \
				w_ = tsleep(&waiting, 0);                       \
			else {                                                  \
				arch_irq_restore(s_);                           \
				break;                                          \
			}                                                       \
			arch_irq_restore(s_);                                   \
			if (w_ == W_SIG) {                                      \
				r_ = -128;                                      \
				break;                                          \
			}                                                       \
		}                                                               \
		r_; })

static long s_open(FILEPTR *f) { (void)f; return 0; }
static long s_write(FILEPTR *f, char *buf, long n)
{
	long done = 0;
	do {
		long r = WAIT(f, false, inet_send(SK(f), buf + done, n - done, false, 0, 0));
		if (r < 0) {
			if (r == -81 || r == -316)
				(void)pkill(curproc->pid, 13);  /* SIGPIPE */
			return done ? done : r;
		}
		done += r;
	} while (done < n && !(f->flags & 0x100) && inet_type(SK(f)) == INET_TCP);
	return done;
}
static long s_read(FILEPTR *f, char *buf, long n) { return n ? WAIT(f, false, inet_recv(SK(f), buf, n, false, 0, 0)) : 0; }
static long s_lseek(FILEPTR *f, long where, short whence) { (void)f; (void)where; (void)whence; return EACCDN; }
static long s_ioctl(FILEPTR *f, short mode, void *buf)
{
	switch (mode) {
	case ('F' << 8) | 1:                    /* FIONREAD */
		*(long *)buf = inet_ready(SK(f), false) && !inet_avail(SK(f)) ? 1 : inet_avail(SK(f));
		return 0;
	case ('F' << 8) | 2:                    /* FIONWRITE */
		*(long *)buf = inet_ready(SK(f), true) ? 1460 : 0;
		return 0;
	}
	return EINVFN;
}
static long s_datime(FILEPTR *f, short *t, short rw) { (void)f; (void)t; (void)rw; return EACCDN; }
static long s_close(FILEPTR *f, short pid)
{
	(void)pid;
	if (f->links <= 0)
		inet_close(SK(f));
	return 0;
}
static long s_select(FILEPTR *f, long p, short mode) { (void)p; return inet_ready(SK(f), mode != 0); }
static void s_unselect(FILEPTR *f, long p, short mode) { (void)f; (void)p; (void)mode; }

static DEVDRV sock_drv = { s_open, s_write, s_read, s_lseek, s_ioctl, s_datime, s_close, s_select, s_unselect, { 0, 0, 0 } };

static long give(int s)                 /* a handle for it */
{
	long h = ufs_file(&sock_drv, s, 2);
	if (h < 0)
		inet_close(s);
	return h;
}

static void address(void *to, ulong *len, ulong ip, unsigned short port)
{
	struct sockaddr_in a = { AF_INET, port, ip, { 0 } };
	if (!to || !len)
		return;
	__builtin_memcpy(to, &a, *len < sizeof a ? *len : sizeof a);
	*len = sizeof a;
}

long sock_call(uint fn, long *a)
{
	ulong ip;
	unsigned short port;
	long r;
	if (fn < 0x160 || fn > 0x16E)
		return EINVFN;
	if (fn == 0x160) {
		if ((a[1] & 0xFFFF) != AF_INET)
			return -309;                    /* EAFNOSUPPORT */
		if (a[2] != INET_TCP && a[2] != INET_UDP)
			return -306;
		r = inet_socket((int)a[2]);
		return r < 0 ? r : give((int)r);
	}
	if (fn == 0x161 || fn == 0x166 || fn == 0x167)  /* Fsocketpair, Frecvmsg, Fsendmsg */
		return -307;
	FILEPTR *f = ufs_handle((short)a[1]);
	if (!f)
		return EIHNDL;
	if (f->dev != &sock_drv)
		return -300;                            /* ENOTSOCK */
	int s = SK(f);
	const struct sockaddr_in *sa = (const struct sockaddr_in *)a[2];
	switch (fn) {
	case 0x162:                             /* Faccept(h, addr, &len) */
		r = WAIT(f, false, inet_accept(s));
		if (r < 0)
			return r;
		(void)inet_name((int)r, true, &ip, &port);
		address((void *)a[2], (ulong *)a[3], ip, port);
		return give((int)r);
	case 0x163:                             /* Fconnect(h, addr, len) */
		if (!sa || a[3] < 8 || sa->family != AF_INET)
			return -309;
		r = inet_connect(s, sa->addr, sa->port);
		if (r != INET_INPROGRESS || (f->flags & 0x100))
			return r;
		for (;;) {
			unsigned long q = arch_irq_save();
			r = inet_connected(s);
			int w = r == INET_INPROGRESS ? tsleep(&waiting, 0) : W_WAKE;
			arch_irq_restore(q);
			if (r != INET_INPROGRESS) {
				if (r)
					(void)inet_error(s);
				return r;
			}
			if (w == W_SIG)
				return -128;
		}
	case 0x164:                             /* Fbind(h, addr, len) */
		if (!sa || a[3] < 8 || sa->family != AF_INET)
			return -309;
		return inet_bind(s, sa->addr, sa->port);
	case 0x165:                             /* Flisten(h, backlog) */
		return inet_listen(s, (int)a[2]);
	case 0x168: {                           /* Frecvfrom(h, buf, len, flags, from, &fromlen) */
		if (a[3] <= 0)
			return a[3] ? -25 : 0;
		ip = 0;
		port = 0;
		r = WAIT(f, a[4] & MSG_DONTWAIT, inet_recv(s, (void *)a[2], a[3], a[4] & MSG_PEEK, &ip, &port));
		if (r >= 0 && a[5]) {
			if (inet_type(s) == INET_TCP)
				(void)inet_name(s, true, &ip, &port);
			address((void *)a[5], (ulong *)a[6], ip, port);
		}
		return r;
	}
	case 0x169: {                           /* Fsendto(h, buf, len, flags, to, tolen) */
		const struct sockaddr_in *to = (const struct sockaddr_in *)a[5];
		if (a[3] < 0)
			return -25;
		if (inet_type(s) == INET_TCP && !(a[4] & MSG_DONTWAIT))
			return s_write(f, (char *)a[2], a[3]);
		return WAIT(f, a[4] & MSG_DONTWAIT, inet_send(s, (void *)a[2], a[3], to && a[6] >= 8, to ? to->addr : 0, to ? to->port : 0));
	}
	case 0x16A: {                           /* Fsetsockopt(h, level, name, val, size) */
		bool on = a[4] && a[5] >= 4 && *(long *)a[4];
		if (a[2] == 6 && a[3] == 1)
			return inet_option(s, INET_NODELAY, on);
		if (a[2] != SOL_SOCKET)
			return -304;
		return a[3] == 2 ? inet_option(s, INET_REUSE, on) : a[3] == 6 ? inet_option(s, INET_BROADCAST, on) :
		       a[3] == 9 ? inet_option(s, INET_KEEPALIVE, on) : 0;      /* the others: accepted, and nothing done */
	}
	case 0x16B: {                           /* Fgetsockopt(h, level, name, val, &size) */
		long v = 0;
		ulong *n = (ulong *)a[5];
		if (!a[4] || !n)
			return -25;
		if (a[2] == SOL_SOCKET && a[3] == 4)
			v = -inet_error(s);
		else if (a[2] == SOL_SOCKET && a[3] == 3)
			v = inet_type(s);
		else if (a[2] == SOL_SOCKET && (a[3] == 7 || a[3] == 8))
			v = 32768;
		else if (a[2] == SOL_SOCKET && a[3] == SO_NAMESERVER)
			v = (long)inet_dns();
		if (*n > 4)
			*n = 4;
		__builtin_memcpy((void *)a[4], &v, *n);
		return 0;
	}
	case 0x16C: case 0x16D:                 /* Fgetpeername, Fgetsockname(h, addr, &len) */
		r = inet_name(s, fn == 0x16C, &ip, &port);
		if (!r)
			address((void *)a[2], (ulong *)a[3], ip, port);
		return r;
	case 0x16E:                             /* Fshutdown(h, how) */
		return inet_shutdown(s, (int)a[2]);
	}
	return EINVFN;
}
