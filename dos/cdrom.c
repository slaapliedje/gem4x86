/*
 * MSCDEX for DOS programs (INT 2Fh, AX = 15xxh): which drive is the CD's, the disc's tracks, and playing its
 * sound. The kernel gives tracks and sound as numbers (X_CDAUDIO, tos/cdimage.h), from a real disc or an image's
 * files; we read a second and a half ahead and mix it in with the Sound Blaster (sound.c).
 */
#include <string.h>
#include <osbind.h>
#include "rundos.h"
#include "drives.h"
#include <tos/cdimage.h>

#define FRAMES 588u                     /* in a block; 75 blocks a second */
#define BLOCKS 112u                     /* read ahead */
#define PIECE  4u

static short ring[BLOCKS * FRAMES * 2];
static u32 rd, wr;                      /* frames, counted on and on */
static struct cdtoc toc;
static int have;                        /* toc is this disc's */
static enum { STOPPED, PLAYING, PAUSED } state;
static u32 from, to, next;              /* blocks: what is played; to be read next */
static u32 phase, inc;
static u8 chan[8] = { 0, 255, 1, 255, 2, 0, 3, 0 };     /* for each output its input and volume */

static int drive(void) { return drv_dos((int)(__x86_trap14((long)X_CDIMAGE, 0L, 0L) & 0xFF)); }

static int look(void)                   /* the disc's tracks; 0: none */
{
	toc.size = (int)sizeof toc;
	have = __x86_trap14((long)X_CDAUDIO, 0L, (long)&toc) > 0;
	return have;
}

static u32 now(void) { return from + rd / FRAMES; }

static u32 red(u32 b) { b += 150; return b % 75 | (b / 75 % 60) << 8 | (b / 4500) << 16; }
static u32 block(u32 v, int mode)       /* mode 0: a block; 1: minute, second, frame */
{
	return mode ? ((v >> 16 & 255) * 60 + (v >> 8 & 255)) * 75 + (v & 255) - 150 : v;
}

static void play(u32 b, u32 n)
{
	from = next = b;
	to = b + n;
	if (to > toc.end)
		to = toc.end;
	rd = wr = phase = 0;
	state = PLAYING;
}

void cd_tick(u32 rate)
{
	if (state != PLAYING)
		return;
	inc = (u32)(((unsigned long long)44100 << 16) / rate);
	static int turn;
	if (wr - rd > 16 * FRAMES && ++turn & 3)        /* no hurry: every fourth time, and so the buffer still fills */
		return;
	if (next < to && wr - rd <= (BLOCKS - PIECE) * FRAMES) {
		u32 n = to - next < PIECE ? to - next : PIECE, at = wr % (BLOCKS * FRAMES);
		if (n > BLOCKS - at / FRAMES)
			n = BLOCKS - at / FRAMES;
		if (__x86_trap14((long)X_CDAUDIO, 1L, (long)next, (long)n, (long)(ring + 2 * at)) != 0)
			memset(ring + 2 * at, 0, n * FRAMES * 4);       /* a data track, or a scratch */
		next += n;
		wr += n * FRAMES;
	}
}

void cd_sample(int *left, int *right)
{
	if (state != PLAYING)
		return;
	if (rd == wr) {
		if (next >= to)
			state = STOPPED;
		return;
	}
	int s[2] = { 0, 0 }, twice = inc > 80000;       /* our rate is much lower: the mean of two places */
	for (int k = 0; k <= twice; k++) {
		u32 at = phase + (k ? inc / 2 : 0), i = rd + (at >> 16);
		int f = (int)((at & 0xFFFF) >> 2);
		if (i >= wr) i = wr - 1;
		const short *a = ring + 2 * (i % (BLOCKS * FRAMES)), *b = i + 1 == wr ? a : ring + 2 * ((i + 1) % (BLOCKS * FRAMES));
		s[0] += a[0] + ((b[0] - a[0]) * f >> 14);
		s[1] += a[1] + ((b[1] - a[1]) * f >> 14);
	}
	*left += (s[chan[0] & 1] >> twice) * chan[1] / 255;
	*right += (s[chan[2] & 1] >> twice) * chan[3] / 255;
	phase += inc;
	while (phase >= 65536) {
		phase -= 65536;
		if (rd != wr)
			rd++;
	}
}

static u8 *far_ptr(u32 at) { return mem + (((M16(at + 2) << 4) + M16(at)) & 0xFFFFF); }
static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { put16(p, v); put16(p + 2, v >> 16); }

static u32 ioctl_in(u8 *p)              /* 0, or an error: 0x80xx */
{
	int disc = have || look();
	switch (p[0]) {
	case 0: put32(p + 1, 0); return 0;
	case 1: put32(p + 2, p[1] ? red(now()) : now()); return 0;
	case 4: memcpy(p + 1, chan, 8); return 0;
	case 5: p[1] = 0; return 0;
	case 6: put32(p + 1, 0x312u | (disc ? 0 : 0x800)); return 0;   /* unlocked, plays sound, volume, both ways to count */
	case 7: put16(p + 2, p[1] ? 2352 : 2048); return 0;
	case 9: p[1] = 1; return 0;             /* the same disc */
	}
	if (!disc)
		return 0x8002;                  /* not ready */
	switch (p[0]) {
	case 8: put32(p + 1, toc.end); return 0;
	case 10:
		p[1] = (u8)toc.first;
		p[2] = (u8)(toc.first + toc.tracks - 1);
		put32(p + 3, red(toc.end));
		return 0;
	case 11: {
		u32 i = p[1] - toc.first;
		if (i >= toc.tracks)
			return 0x8008;          /* sector not found */
		put32(p + 2, red(toc.t[i].start));
		p[6] = (u8)(toc.t[i].control << 4);
		return 0;
	}
	case 12: {
		u32 b = now(), i = toc.tracks - 1;
		while (i && toc.t[i].start > b)
			i--;
		u32 n = toc.first + i, a = red(b), r = red(b - toc.t[i].start - 150);
		p[1] = (u8)(toc.t[i].control << 4 | 1);
		p[2] = (u8)(n / 10 << 4 | n % 10);
		p[3] = 1;
		p[4] = (u8)(r >> 16); p[5] = (u8)(r >> 8); p[6] = (u8)r; p[7] = 0;
		p[8] = (u8)(a >> 16); p[9] = (u8)(a >> 8); p[10] = (u8)a;
		return 0;
	}
	case 14: memset(p + 1, 0, 10); return 0;
	case 15:
		put16(p + 1, state == PAUSED);
		put32(p + 3, red(state == PAUSED ? now() : from));
		put32(p + 7, red(to));
		return 0;
	}
	return 0x8003;                          /* not known */
}

static void request(u32 r)              /* at this address: a device driver's request */
{
	u32 e = 0, mode = M8(r + 0x0D);
	switch (M8(r + 2)) {
	case 3: e = ioctl_in(far_ptr(r + 0x0E)); break;
	case 12: {
		u8 *p = far_ptr(r + 0x0E);
		if (p[0] == 3)
			memcpy(chan, p + 1, 8);
		else if (p[0] == 2) {
			state = STOPPED;
			have = 0;
		} else if (p[0] != 0 && p[0] != 1 && p[0] != 5)
			e = 0x8003;
		break;
	}
	case 7: case 11: case 13: case 14: break;       /* flush, open, close */
	case 0x82: break;                               /* read ahead, if you like */
	case 0x83: state = STOPPED; from = block(M32(r + 0x14), (int)mode); rd = wr = 0; break;
	case 0x84: {
		u32 b = block(M32(r + 0x0E), (int)mode);
		if (!have && !look())
			e = 0x8002;
		else if (b >= toc.end || !M32(r + 0x12))
			e = 0x8008;
		else
			play(b, M32(r + 0x12));
		break;
	}
	case 0x85:                                      /* stop: once to pause, twice for good */
		state = state == PLAYING ? PAUSED : STOPPED;
		if (state == STOPPED)
			from = to = next = rd = wr = 0;
		break;
	case 0x88:
		if (state == PAUSED)
			state = PLAYING;
		else if (state != PLAYING)
			e = 0x800C;
		break;
	default: e = 0x8003;
	}
	M16(r + 3) = (u16)(e | 0x100 | (state == PLAYING ? 0x200 : 0));
}

int cd_service(void)
{
	int d = drive();
	u32 at = (cpu.es << 4) + BX;
	if (!d)
		return 0;
	switch (AL) {
	case 0x00: SET16(cpu.ebx, 1); SET16(cpu.ecx, (u32)d); break;
	case 0x01: M8(at) = 0; M16(at + 1) = 0; M16(at + 3) = ROM; break;       /* one unit; no driver to be called */
	case 0x02: case 0x03: case 0x04: M8(at) = 0; break;                     /* names of files on the disc: none */
	case 0x0B: SETAX(CX == (u32)d ? 0x5AD8 : 0); SET16(cpu.ebx, 0xADAD); break;
	case 0x0C: SET16(cpu.ebx, 0x020A); break;                               /* 2.10 */
	case 0x0D: M8(at) = (u8)d; break;
	case 0x10:
		if (CX != (u32)d) {
			SETAX(0x000F);
			set_carry(1);
			return 1;
		}
		request(at);
		break;
	default:
		SETAX(1);
		set_carry(1);
		return 1;
	}
	set_carry(0);
	return 1;
}
