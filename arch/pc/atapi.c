/* A CD or DVD drive on an IDE channel: packets of 12 bytes, SCSI's commands, all
 * by PIO and polled. The first such drive found is the system's. */
#include <tos/cdrom.h>
#include <tos/cdimage.h>
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include "io.h"

#define BSY 0x80
#define DRQ 0x08
#define CHK 0x01

static UWORD io, ctl;
static UBYTE sel;                       /* 0xA0 or 0xB0 */
static UBYTE key, asc;                  /* of the last command that failed */
static UBYTE sensed[18];                /* all it said about that */
static ULONG size, from, have;            /* the disc's blocks; those read ahead */
static bool other, none;                /* another disc since cd_changed was asked; no disc */
static int dead;                        /* commands it never finished: after two it is left alone */
static ULONG used;                      /* hz_200 of the last good command */

static void delay400(void) { for (int i = 0; i < 4; i++) (void)inb(ctl); }

static bool idle(ULONG ticks)           /* not busy any more */
{
	ULONG t = sv.hz_200;
	while (inb(io + 7) & BSY) {
		if (sv.hz_200 - t > ticks)
			return false;
		__asm__ volatile("pause");
	}
	return true;
}

/* One command; its data, at most max bytes, to buf. The bytes that came, or < 0. */
static LONG late(const char *where, UBYTE c)
{
	kprintf("cd0: no end to command %02x (%s), status %02x%s\n", c, where, inb(io + 7), ++dead < 2 ? "" : "; left alone from now on");
	outb((UWORD)(io + 7), 0x08);            /* a reset of this drive only */
	delay400();
	(void)idle(400);
	return EDRVNR;
}

static LONG packet(const UBYTE *c, void *buf, ULONG max, ULONG ticks)
{
	if (dead >= 2)
		return EDRVNR;
	ULONG got = 0;
	UWORD *p = buf;
	outb(ctl, 0x02);
	outb(io + 6, sel);
	delay400();
	if (!idle(200))
		return late("before", c[0]);
	outb(io + 1, 0);
	outb(io + 4, 0x00);                     /* up to 32 KB at a time */
	outb(io + 5, 0x80);
	outb(io + 7, 0xA0);
	delay400();
	if (!idle(200) || (inb(io + 7) & (DRQ | CHK)) != DRQ)
		return EDRVNR;
	for (int i = 0; i < 12; i += 2)
		outw(io, (UWORD)(c[i] | c[i + 1] << 8));
	for (int empty = 0;;) {
		delay400();
		if (!idle(ticks))
			return late("busy", c[0]);
		UBYTE st = inb(io + 7);
		if (!(st & DRQ))
			return st & CHK ? ERROR : (LONG)got;
		ULONG n = inb(io + 4) | (ULONG)inb(io + 5) << 8, take = got < max ? max - got : 0;
		if (!n && ++empty > 1000)
			return late("no data", c[0]);
		if (take > n)
			take = n;
		ULONG w = take / 2;
		__asm__ volatile("rep insw" : "+D"(p), "+c"(w) : "d"(io) : "memory");
		for (ULONG i = take / 2; i < (n + 1) / 2; i++)
			(void)inw(io);
		got += take;
	}
}

/* And what was wrong with it. */
static LONG command(const UBYTE *c, void *buf, ULONG max, ULONG ticks)
{
	LONG r = packet(c, buf, max, ticks);
	key = asc = 0;
	if (r >= 0) {
		dead = 0;
		used = sv.hz_200;
		return r;
	}
	if (r == ERROR) {
		static const UBYTE sense[12] = { 0x03, 0, 0, 0, 18 };
		UBYTE s[18] = { 0 };
		if (packet(sense, s, sizeof s, 600) >= 14) {
			memcpy(sensed, s, sizeof sensed);
			key = s[2] & 15;
			asc = s[12];
		}
	}
	if (key == 6)                           /* "unit attention": a new disc, or the drive's start */
		other = true;
	none = key == 2 && asc == 0x3A;
	if (none)
		other = true;
	return EDRVNR;
}

static LONG ready(void)                 /* wait for a disc that is being looked at */
{
	static const UBYTE test[12] = { 0 };
	ULONG t = sv.hz_200;
	for (;;) {
		if (command(test, NULL, 0, 2000) >= 0)
			return E_OK;
		if (none || (key != 6 && key != 2) || sv.hz_200 - t > 20 * 200)
			return EDRVNR;
		ULONG w = sv.hz_200;
		while (sv.hz_200 - w < 40)
			__asm__ volatile("pause");
	}
}

static ULONG msb32(const UBYTE *p) { return (ULONG)p[0] << 24 | (ULONG)p[1] << 16 | (ULONG)p[2] << 8 | p[3]; }

static LONG cd_open(struct cdrom *c, ULONG *session, ULONG *blocks)
{
	static const UBYTE capacity[12] = { 0x25 }, toc[12] = { 0x43, 0, 1, 0, 0, 0, 0, 0, 12 };
	UBYTE b[12];
	(void)c;
	LONG r = ready();
	if (r != E_OK)
		return r;
	*session = *blocks = 0;
	if (command(capacity, b, 8, 2000) == 8)
		*blocks = msb32(b) + 1;
	size = *blocks, have = 0;
	if (command(toc, b, 12, 2000) == 12 && b[2] != b[3] && !(b[8] & 0x80))
		*session = msb32(b + 8);                 /* the first track of the last one */
	return E_OK;
}

static LONG blocks_in(ULONG at, ULONG n, void *buf)
{
	LONG r = EREADF;
	for (int i = 0; i < 4; i++) {
		const UBYTE p[12] = { 0x28, 0, (UBYTE)(at >> 24), (UBYTE)(at >> 16), (UBYTE)(at >> 8), (UBYTE)at, 0, (UBYTE)(n >> 8), (UBYTE)n };
		if (command(p, buf, n * 2048, 4000) == (LONG)(n * 2048))
			return E_OK;
		if (other)
			return E_CHNG;
		if (key == 2 && (r = ready()) != E_OK)
			return r;
		r = EREADF;
	}
	return r;
}

/* Read on ahead: a program that copies a file asks for 4 KB at a time, and each command to the drive costs a while. */
#define AHEAD 32
static LONG cd_read(struct cdrom *c, ULONG at, ULONG n, void *buf)
{
	static UBYTE ahead[AHEAD * 2048] __attribute__((aligned(4)));
	static ULONG next;                      /* where the last read ended */
	(void)c;
	if (other)
		have = 0;
	while (n && have && at >= from && at < from + have) {
		memcpy(buf, ahead + (at - from) * 2048, 2048);
		buf = (UBYTE *)buf + 2048;
		at++, n--;
		next = at;
	}
	if (!n)
		return E_OK;
	if (at == next && n < AHEAD && at + AHEAD <= size) {
		have = 0;
		if (blocks_in(at, AHEAD, ahead) == E_OK) {
			from = at, have = AHEAD;
			memcpy(buf, ahead, n * 2048);
			next = at + n;
			return E_OK;
		}
	}
	next = at + n;
	return blocks_in(at, n, buf);
}

static bool cd_changed(struct cdrom *c)
{
	static const UBYTE test[12] = { 0 };
	(void)c;
	if (sv.hz_200 - used > 100 || none)     /* read just now: it is still there */
		(void)command(test, NULL, 0, 600);
	bool o = other;
	other = false;
	return o;
}

static LONG cd_toc(struct cdrom *c, struct cdtoc *t)
{
	static const UBYTE toc[12] = { 0x43, 0, 0, 0, 0, 0, 0, 804 >> 8, 804 & 255 };
	static UBYTE b[804];
	(void)c;
	LONG r = ready();
	if (r != E_OK)
		return r;
	r = command(toc, b, sizeof b, 2000);
	if (r < 12 || b[3] < b[2] || b[3] > 99)
		return EREADF;
	t->first = b[2];
	t->tracks = 0;
	for (int i = 4; i + 8 <= r && t->tracks < 99 && b[i + 2] <= 99; i += 8) {
		t->t[t->tracks].start = msb32(b + i + 4);
		t->t[t->tracks++].control = b[i + 1] & 15;
	}
	t->end = 4 + 8 * (LONG)t->tracks + 8 <= r ? msb32(b + 8 + 8 * t->tracks) : 0;
	return (LONG)t->tracks;
}

static LONG cd_sound(struct cdrom *c, ULONG at, ULONG n, void *buf)
{
	(void)c;
	const UBYTE p[12] = { 0xBE, 0x04, (UBYTE)(at >> 24), (UBYTE)(at >> 16), (UBYTE)(at >> 8), (UBYTE)at, 0, 0, (UBYTE)n, 0x10 };
	for (int i = 0; i < 2; i++)
		if (command(p, buf, n * 2352, 2000) == (LONG)(n * 2352))
			return E_OK;
	return EREADF;
}

/* A Windows program's own command. What reads and asks goes to the drive, nothing that writes, formats or updates it. */
static bool may(UBYTE c)
{
	static const UBYTE fine[] = { 0x00, 0x03, 0x12, 0x1A, 0x1B, 0x1E, 0x25, 0x28, 0x2B, 0x42, 0x43, 0x44, 0x46, 0x4A, 0x51, 0x52, 0x5A, 0xA8, 0xAC, 0xB9, 0xBB, 0xBD, 0xBE };
	for (unsigned i = 0; i < sizeof fine; i++)
		if (fine[i] == c)
			return true;
	return false;
}
static LONG cd_packet(struct cdrom *c, struct cdpacket *p)
{
	(void)c;
	p->got = 0;
	memset(p->sense, 0, sizeof p->sense);
	if (!may(p->c[0]) || (p->c[0] == 0x1B && (p->c[4] & 2))) {        /* nor open the tray */
		p->status = 2;
		p->sense[0] = 0x70, p->sense[2] = 5, p->sense[7] = 10, p->sense[12] = 0x20;     /* no such command */
		return E_OK;
	}
	memset(sensed, 0, sizeof sensed);
	LONG r = command(p->c, p->data, p->max, 6000);
	p->status = r < 0 ? 2 : 0;
	p->got = r < 0 ? 0 : (ULONG)r;
	if (r < 0) {
		if (!key)
			return EDRVNR;                  /* it didn't answer at all */
		memcpy(p->sense, sensed, sizeof sensed);
		if (key != 6)
			dead = 0;
	}
	return E_OK;
}

static struct cdrom drive = { cd_open, cd_read, cd_changed, cd_toc, cd_sound, cd_packet };

/* Is there one at this place? ata.c asks where no disk answered. */
bool atapi_probe(UWORD i, UWORD k, int slave)
{
	UWORD id[256];
	char name[41];
	if (io)
		return false;
	outb(k, 0x02);
	outb(i + 6, (UBYTE)(0xA0 | slave << 4));
	io = i;
	ctl = k;
	sel = (UBYTE)(0xA0 | slave << 4);
	delay400();
	UBYTE st = inb(i + 7);
	if (st == 0xFF || !st || !idle(200))
		goto no;
	outb(i + 7, 0xA1);                      /* IDENTIFY PACKET DEVICE */
	delay400();
	if (!idle(400) || (inb(i + 7) & (DRQ | CHK)) != DRQ)
		goto no;
	for (int n = 0; n < 256; n++)
		id[n] = inw(i);
	if ((id[0] >> 14) != 2 || (id[0] >> 8 & 31) != 5 || (id[0] & 3))
		goto no;
	for (int n = 0; n < 20; n++) {
		name[2 * n] = (char)(id[27 + n] >> 8);
		name[2 * n + 1] = (char)id[27 + n];
	}
	int l = 40;
	while (l && name[l - 1] == ' ')
		l--;
	name[l] = 0;
	kprintf("cd0: %s\n", name);
	cd_register(&drive);
	return true;
no:
	io = 0;
	return false;
}
