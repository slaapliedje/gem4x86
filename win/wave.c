/* WINMM's sound output: the Falcon's sample playback (XBIOS 130 on) goes round in a buffer of ours; a strand keeps filling
 * it from what the program has queued, and says which blocks have been heard. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "user.h"
#define F(n) { #n, n }
#define AHEAD_MS 80
#define RING 65536u                             /* bytes; 16 bits, left and right */

struct hdr { u8 *data; u32 len, rec, user, flags, loops; struct hdr *next; u32 at; };   /* at: where it ends, once it is written */
static struct {
	int open, paused, bits, chans;
	u32 rate, how, fn, inst;
	u8 *ring;
	struct hdr *first, *fill;               /* the oldest not heard yet; the one being written, from `off' on */
	u32 off, last, played, written, base;   /* bytes of the ring's kind: since it was opened */
	u32 volume;
	struct hdr *loop;                       /* where a loop began, and how often it is still to be heard */
	u32 loops;
	struct hdr *direct;                     /* one that is played for ever from where it is: the program writes into it meanwhile */
} wo = { .volume = 0xFFFFFFFF };

static void say(u32 msg, u32 p)                 /* the program wanted to hear of it */
{
	switch (wo.how & 0x70000) {
	case 0x10000: post(wo.fn, msg, 1, p); break;
	case 0x20000: post_thread(wo.fn, msg, 1, p); break;
	case 0x30000: (void)callw(wo.fn, 5, 1u, msg, wo.inst, p, 0u); break;
	case 0x50000: { struct handle *h = handle_get(wo.fn, H_EVENT); if (h) h->a = 1; break; }
	}
}
static void put(u32 at, int l, int r) { short *o = (short *)(void *)(wo.ring + at % RING); o[0] = (short)l, o[1] = (short)r; }
static void play(u8 *at, u32 n)                 /* go round in there */
{
	(void)trap_14_wl(136, 0L);
	(void)trap_14_wlll(131, 0L, (long)at, (long)(at + n));
	(void)trap_14_wl(136, 3L);
	wo.last = 0;
}
static void turn(void)                          /* what is due */
{
	u32 b[4] = { 0 };
	(void)trap_14_wl(141, (long)b);
	if (wo.direct) {
		u32 n = wo.direct->len & ~3u, at = b[0] - (u32)wo.direct->data;
		if (at < n) wo.played += (at + n - wo.last) % n, wo.last = at;
		return;
	}
	u32 now = b[0] - (u32)wo.ring;
	if (now < RING) wo.played += (now - wo.last) % RING, wo.last = now;
	u32 step = (u32)(wo.bits / 8 * wo.chans);
	if ((s32)(wo.written - wo.played) < 0) wo.written = (wo.played + 1024) & ~3u;           /* too late: a gap */
	/* A block to be repeated for ever, alone and in the format we play: from its place */
	if (wo.fill && !wo.paused && (wo.fill->flags & 12) == 12 && wo.fill->loops > 1000 && !wo.off && wo.bits == 16 && wo.chans == 2 && wo.fill == wo.first && wo.fill->len >= 1024 && !((u32)wo.fill->data & 3)) {
		wo.direct = wo.fill;
		play(wo.direct->data, wo.direct->len & ~3u);
		note("win: sound goes round in %u bytes of the program's", (unsigned)wo.direct->len);
		return;
	}
	/* (what is in a loop may change while it is heard: not far ahead then) */
	while (wo.fill && !wo.paused && wo.written - wo.played < (wo.loop || wo.fill->flags & 4 ? wo.rate / 25 * 4 + 1024 : RING - 4096)) {
		struct hdr *h = wo.fill;
		if (!wo.off && h->flags & 4 && h != wo.loop) wo.loop = h, wo.loops = h->loops;
		if (wo.off + step > h->len) {
			if (h->flags & 8 && wo.loop) {
				if (wo.loops > 1) {
					if (wo.loops != INVALID) wo.loops--;
					wo.fill = wo.loop, wo.off = 0;
					continue;
				}
				wo.loop = NULL;
			}
			h->at = wo.written;
			wo.fill = h->next, wo.off = 0;
			continue;
		}
		const u8 *p = h->data + wo.off;
		int l = wo.bits == 8 ? (p[0] - 128) << 8 : *(const short *)(const void *)p, r = wo.chans == 1 ? l : wo.bits == 8 ? (p[1] - 128) << 8 : ((const short *)(const void *)p)[1];
		if (wo.volume != 0xFFFFFFFF) l = l * (int)(wo.volume >> 1 & 0x7FFF) >> 15, r = r * (int)(wo.volume >> 17) >> 15;
		put(wo.written, l, r);
		wo.written += 4, wo.off += step;
	}
	u32 quiet = RING - 4096 - (wo.written - wo.played);     /* silence behind it, for as long as we may be away */
	if (quiet > 16384) quiet = 16384;
	for (u32 i = 0; i < quiet; i += 4) put(wo.written + i, 0, 0);
	while (wo.first && wo.first != wo.fill && (s32)(wo.played - wo.first->at) >= 0) {
		struct hdr *h = wo.first;
		wo.first = h->next;
		h->flags = (h->flags | 1) & ~16u;       /* done, not queued */
		say(0x3BD, (u32)h);
	}
}
/* The same ring for DirectSound, which mixes by itself (dx.c) */
int sound_open(u32 rate, u8 **ring, u32 *size)
{
	if (wo.open) return 0;
	if (!wo.ring) {
		long p = Mxalloc((long)RING, 3);
		if (p <= 0) return 0;
		wo.ring = (u8 *)p;
	}
	if (trap_14_w(128) != 1) return 0;
	memset(wo.ring, 0, RING);
	(void)trap_14_wllll(139, 0L, 8L, 0x100L, (long)rate);
	(void)trap_14_wl(132, 1L);
	play(wo.ring, RING);
	*ring = wo.ring, *size = RING;
	wo.open = -1;
	return 1;
}
u32 sound_at(void) { u32 b[4] = { 0 }; (void)trap_14_wl(141, (long)b); return b[0] - (u32)wo.ring; }
void sound_close(void) { if (wo.open == -1) (void)trap_14_wl(136, 0L), (void)trap_14_w(129), wo.open = 0; }
W static u32 wave_run(u32 n) { while (wo.open == (int)n) { turn(); busy(); u32 t = ticks(); while (ticks() - t < 10) relax(5); } return 0; }

W static u32 waveOutOpen(u32 *h, u32 dev, const u8 *fmt, u32 fn, u32 inst, u32 how)
{
	static int n;
	u32 tag = *(const u16 *)(const void *)fmt, ch = *(const u16 *)(const void *)(fmt + 2), rate = *(const u32 *)(const void *)(fmt + 4), bits = *(const u16 *)(const void *)(fmt + 14);
	(void)dev;
	if (tag != 1 || !ch || ch > 2 || (bits != 8 && bits != 16)) return 32;  /* WAVERR_BADFORMAT */
	if (wo.open) return 4;                                          /* in use */
	if (how & 1) return 0;                                          /* only a question */
	if (!wo.ring) {
		long p = Mxalloc((long)RING, 3);
		if (p <= 0) return 7;
		wo.ring = (u8 *)p;
	}
	if (trap_14_w(128) != 1) return 4;                              /* Locksnd */
	memset(wo.ring, 0, RING);
	wo.rate = rate, wo.chans = (int)ch, wo.bits = (int)bits, wo.how = how, wo.fn = fn, wo.inst = inst;
	wo.first = wo.fill = NULL, wo.off = wo.last = wo.played = wo.base = 0, wo.written = 4096, wo.paused = 0, wo.loop = wo.direct = NULL;
	(void)trap_14_wllll(139, 0L, 8L, 0x100L, (long)rate);           /* Devconnect: playback to the speaker, at this rate */
	(void)trap_14_wl(132, 1L);                                      /* 16 bits, stereo */
	(void)trap_14_wlll(131, 0L, (long)wo.ring, (long)(wo.ring + RING));
	(void)trap_14_wl(136, 3L);                                      /* play, again and again */
	wo.open = ++n;
	if (h) *h = 1;
	HANDLE t = CreateThread(NULL, 0, (u32)wave_run, (u32)n, 0, NULL);
	if (t) handle_get(t, 0)->kind = H_FREE;
	note("win: sound at %u Hz, %u bits, %u channel(s)", (unsigned)rate, (unsigned)bits, (unsigned)ch);
	say(0x3BB, 0);
	return 0;
}
W static u32 waveOutReset(u32 h)
{
	(void)h;
	struct hdr *p = wo.first;
	wo.first = wo.fill = wo.loop = NULL, wo.off = 0;
	if (wo.ring) memset(wo.ring, 0, RING);
	if (wo.direct && wo.open) wo.played = 0, play(wo.ring, RING);
	wo.direct = NULL;
	wo.written = wo.played + 1024, wo.base = wo.played, wo.paused = 0;
	while (p) {
		struct hdr *q = p->next;
		p->flags = (p->flags | 1) & ~16u;
		say(0x3BD, (u32)p);
		p = q;
	}
	return 0;
}
W static u32 waveOutClose(u32 h)
{
	(void)h;
	if (!wo.open) return 5;
	if (wo.first) return 33;                                        /* WAVERR_STILLPLAYING */
	(void)trap_14_wl(136, 0L);
	(void)trap_14_w(129);
	wo.open = 0;
	say(0x3BC, 0);
	return 0;
}
W static u32 waveOutPrepareHeader(u32 h, struct hdr *p, u32 n) { (void)h, (void)n; p->flags |= 2; return 0; }
W static u32 waveOutUnprepareHeader(u32 h, struct hdr *p, u32 n) { (void)h, (void)n; if (p->flags & 16) return 33; p->flags &= ~2u; return 0; }
W static u32 waveOutWrite(u32 h, struct hdr *p, u32 n)
{
	(void)h, (void)n;
	if (!wo.open) return 5;
	p->flags = (p->flags & ~1u) | 16;
	p->next = NULL;
	struct hdr **e = &wo.first;
	while (*e) e = &(*e)->next;
	*e = p;
	if (!wo.fill) wo.fill = p, wo.off = 0;
	return 0;
}
W static u32 waveOutBreakLoop(u32 h) { (void)h; wo.loops = 1; if (wo.direct) (void)waveOutReset(h); return 0; }
W static u32 waveOutPause(u32 h) { (void)h; wo.paused = 1; return 0; }
W static u32 waveOutRestart(u32 h) { (void)h; wo.paused = 0; return 0; }
W static u32 waveOutGetPosition(u32 h, u32 *t, u32 n)
{
	(void)h, (void)n;
	if (wo.open) turn();
	u32 frames = (wo.played - wo.base) / 4;
	/* A program that writes just ahead of this into a block that goes round: it is told a little more, so that being
	 * late by less than that is not heard. */
	if (wo.direct) frames += wo.rate * AHEAD_MS / 1000;
	if (t[0] == 1 && wo.rate) t[1] = (u32)((u64)frames * 1000 / wo.rate);
	else if (t[0] == 2) t[1] = frames;
	else t[0] = 4, t[1] = frames * (u32)(wo.bits / 8 * wo.chans);
	return 0;
}
W static u32 waveOutGetNumDevs(void) { return 1; }
W static u32 waveOutGetDevCapsA(u32 dev, u8 *c, u32 n)
{
	u8 t[52] = { 1, 0, 100, 0, 0, 4 };
	(void)dev;
	strcpy((char *)t + 8, "gem4x86 sound");
	*(u32 *)(void *)(t + 40) = 0xFFF, t[44] = 2, t[48] = 4 | 8 | 32;        /* all the usual formats; volume, left and right, exact position */
	memcpy(c, t, n < sizeof t ? n : sizeof t);
	return 0;
}
W static u32 waveOutSetVolume(u32 h, u32 v) { (void)h; wo.volume = v; return 0; }
W static u32 waveOutGetVolume(u32 h, u32 *v) { (void)h; *v = wo.volume; return 0; }
W static u32 waveOutGetErrorTextA(u32 e, char *to, u32 n) { snprintf(to, n, "Sound error %u", (unsigned)e); return 0; }

W static u32 no_in6(u32 *h, u32 d, void *f, u32 a, u32 b, u32 c) { (void)h, (void)d, (void)f, (void)a, (void)b, (void)c; return 6; }
W static u32 no_in3(u32 a, u32 b, u32 c) { (void)a, (void)b, (void)c; return 5; }
W static u32 no_in1(u32 a) { (void)a; return 5; }
W static u32 none(void) { return 0; }
struct fn wave_fns[] = {
	F(waveOutOpen), F(waveOutReset), F(waveOutClose), F(waveOutPrepareHeader), F(waveOutUnprepareHeader), F(waveOutWrite), F(waveOutPause), F(waveOutBreakLoop), F(waveOutRestart), F(waveOutGetPosition),
	F(waveOutGetNumDevs), F(waveOutGetDevCapsA), F(waveOutSetVolume), F(waveOutGetVolume), F(waveOutGetErrorTextA), { "waveInOpen", no_in6 }, { "waveInClose", no_in1 },
	{ "waveInPrepareHeader", no_in3 }, { "waveInUnprepareHeader", no_in3 }, { "waveInAddBuffer", no_in3 }, { "waveInStart", no_in1 }, { "waveInStop", no_in1 }, { "waveInReset", no_in1 },
	{ "waveInGetNumDevs", none },
};
const int wave_n = sizeof wave_fns / sizeof *wave_fns;
