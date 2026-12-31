/*
 * Sound for DOS programs: a Sound Blaster 16 at port 220h, interrupt 7, DMA 1
 * and 5 (what DOSBox has, and so what GOG's games are set up for) with its
 * music chip (opl.c), and the PC's speaker, mixed into a buffer that TOS's
 * own sample playback (XBIOS 128 on) plays round and round, on whatever card
 * the PC has. Everything is worked out in the 200 Hz tick, a little ahead.
 */
#include <string.h>
#include <osbind.h>
#include <mint/cookie.h>
#include "rundos.h"
#include <tos/volume.h>

#define N 8192u                         /* frames in the buffer */

static short buf[2 * N];
static int on;
static u32 rate, wr, lead;

/* ---- the DMA controllers, channels 0 to 3 for bytes, 4 to 7 for words ---------------------------------------- */

static struct dmach dma[8] = {
	{ .masked = 1 }, { .masked = 1 }, { .masked = 1 }, { .masked = 1 }, { .masked = 1 }, { .masked = 1 }, { .masked = 1 }, { .masked = 1 } };
static int flip[2];

static u32 dma_next(int c)              /* the next byte or word to the card; -1: none */
{
	if (dma[c].masked)
		return (u32)-1;
	u32 a = c < 4 ? (u32)dma[c].page << 16 | dma[c].addr : (u32)(dma[c].page & 0xFE) << 16 | (u32)dma[c].addr << 1, b;
	const u8 *p = linear(a);                /* an extender's buffer may be above 1 MB */
	b = c < 4 ? *p : ((const u16p *)p)->v;
	dma[c].addr = (u16)(dma[c].addr + (dma[c].mode & 0x20 ? -1 : 1));
	if (dma[c].count-- == 0) {
		if (dma[c].mode & 0x10) {
			dma[c].addr = dma[c].addr0;
			dma[c].count = dma[c].count0;
		} else
			dma[c].masked = 1;
	}
	return b;
}

/* ---- the Sound Blaster's processor -------------------------------------------------- */

static struct {
	u8 out[64];
	int outn, cmd, need, got, speaker, reset, test;
	u8 arg[4];
	u32 tc;                         /* the time constant */
	u32 block;                      /* 48h: length of an auto-init block, less one */
	int playing, automatic, paused, leaving, silence;
	u32 left;                       /* bytes or words to the interrupt */
	int rate, wide, stereo, sign;   /* the 16's: 41h's rate, 0: by tc; 16 bits; two sides */
	int now2;                       /* the right side */
	u8 mix[256], mi, irqs;          /* the mixer; bit 0: an 8-bit interrupt waits, 1: a 16-bit one */
	u32 phase;
	int now;                        /* the sample that sounds, 16 bits */
	int dac;                        /* command 10h's, until the next */
} sb = { .tc = 128, .block = 0x7FF };

static int sbirq = 7;
void snd_irq(int n) { if (n == 5 || n == 7 || n == 10) sbirq = n; }     /* as the game's settings have it */
static void sb_irq(int wide) { sb.irqs |= (u8)(1 << wide); irq_raise(sbirq); }

static void sb_say(int b) { if (sb.outn < 64) sb.out[sb.outn++] = (u8)b; }

static void sb_start(u32 len, int again)
{
	sb.left = len + 1;
	sb.automatic = again;
	sb.playing = 1;
	sb.paused = sb.leaving = sb.silence = 0;
	sb.wide = 0;
	sb.stereo = sb.mix[0x0E] >> 1 & 1;      /* a Pro's way */
	sb.sign = 0;
}

static void sb_do(void)
{
	u32 len = sb.arg[0] | (u32)sb.arg[1] << 8;
	switch (sb.cmd) {
	case 0x10: sb.dac = sb.arg[0] - 128; sb.now = sb.now2 = sb.dac * 256; break;
	case 0x14: case 0x15: case 0x91: sb_start(sb.cmd == 0x91 ? sb.block : len, 0); break;
	case 0x16: case 0x17: case 0x74: case 0x75: case 0x76: case 0x77: sb_start(len, 0); sb.silence = 1; break;
	case 0x1C: case 0x90: sb_start(sb.block, 1); break;
	case 0x20: sb_say(0x80); break;
	case 0x40: sb.tc = sb.arg[0]; sb.rate = 0; break;
	case 0x41: case 0x42: sb.rate = sb.arg[0] << 8 | sb.arg[1]; break;
	case 0x48: sb.block = len; break;
	case 0x80: sb_start(len, 0); sb.silence = 1; break;
	case 0xD0: case 0xD5: sb.paused = 1; break;
	case 0xD1: sb.speaker = 1; break;
	case 0xD3: sb.speaker = 0; break;
	case 0xD4: case 0xD6: sb.paused = 0; break;
	case 0xD8: sb_say(sb.speaker ? 0xFF : 0); break;
	case 0xDA: case 0xD9: sb.leaving = 1; break;
	case 0xE0: sb_say(~sb.arg[0]); break;
	case 0xE1: sb_say(4); sb_say(5); break;
	case 0xE3: for (const char *t = "COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992."; sb_say(*t), *t; t++) ; break;
	case 0xE4: sb.test = sb.arg[0]; break;
	case 0xE8: sb_say(sb.test); break;
	case 0xF2: sb_irq(0); break;
	case 0xF3: sb_irq(1); break;
	default:
		if (sb.cmd >= 0xB0 && sb.cmd <= 0xCF) { /* the 16's own: mode, length */
			u32 n = sb.arg[1] | (u32)sb.arg[2] << 8;
			if (sb.cmd & 8)                 /* recording: silence is what we hear */
				break;
			sb_start(n, sb.cmd >> 2 & 1);
			sb.block = n;
			sb.wide = sb.cmd < 0xC0;
			sb.stereo = sb.arg[0] >> 5 & 1;
			sb.sign = sb.arg[0] >> 4 & 1;
		}
	}
}

static void sb_write(u32 b)
{
	if (sb.need) {
		sb.arg[sb.got++] = (u8)b;
		if (--sb.need)
			return;
		sb_do();
		return;
	}
	sb.cmd = (int)b;
	sb.got = 0;
	switch (b) {
	case 0x10: case 0x40: case 0xE0: case 0xE4: case 0x38: sb.need = 1; return;
	case 0x41: case 0x42: case 0x14: case 0x15: case 0x16: case 0x17: case 0x24: case 0x48: case 0x74: case 0x75: case 0x76: case 0x77: case 0x80:
		sb.need = 2;
		return;
	}
	if (b >= 0xB0 && b <= 0xCF) {
		sb.need = 3;
		return;
	}
	sb_do();
}

static u32 sb_unit(void)                /* one sample of one side, as 16 bits with a sign; -1: none */
{
	u32 b = dma_next(sb.wide ? 5 : 1);
	if (b == (u32)-1)
		return b;
	if (!sb.wide) b <<= 8;
	return (sb.sign ? b : b ^ 0x8000) & 0xFFFF;
}

static void sb_sample(int *l, int *r)
{
	if (sb.playing && !sb.paused) {
		u32 hz = sb.rate ? (u32)sb.rate : 1000000u / (256 - sb.tc) >> sb.stereo;
		sb.phase += hz;
		while (sb.phase >= rate && sb.playing) {
			sb.phase -= rate;
			for (int side = 0; side <= sb.stereo && sb.playing; side++) {
				if (!sb.silence) {
					u32 b = sb_unit();
					if (b == (u32)-1) {     /* the DMA isn't ready: it waits */
						sb.phase = 0;
						goto out;
					}
					if (!side) sb.now = (short)b;
					if (side || !sb.stereo) sb.now2 = (short)b;
				} else
					sb.now = sb.now2 = 0;
				if (--sb.left == 0) {
					sb_irq(sb.wide);
					if (sb.automatic && !sb.leaving)
						sb.left = sb.block + 1;
					else
						sb.playing = 0;
				}
			}
		}
	}
out:
	if (!sb.playing) {                      /* the last sample dies away */
		sb.now -= sb.now / 64;
		sb.now2 -= sb.now2 / 64;
	}
	*l = sb.now / 2;                        /* the 16 doesn't care about D1h and D3h */
	*r = sb.now2 / 2;
}

/* ---- the AdLib's ports ------------------------------------------------------------------ */

static u32 opl_reg, opl_reg2, opl_timer, opl_since;       /* bits 0, 1: timers run */
static u8 opl_status, opl_mask, opl_len[2];

static int fm;                          /* a real one's port: programs reach that by themselves, and here is what the
                                         * Sound Blaster's ports have of it */

static u32 opl_read(void)
{
	if (fm)
		return (u32)fm_ask(103, 0, 0) & 0xFF;
	/* a timer of 80 or 320 microseconds a count; short ones are over by the time we are asked */
	for (int i = 0; i < 2; i++)
		if (opl_timer >> i & 1 && !(opl_mask >> i & 1)) {
			u32 us = (256u - opl_len[i]) * (i ? 320 : 80);
			if (us < 5000 || (hz200() - opl_since) * 5000 >= us)
				opl_status |= (u8)(0x80 | 0x40 >> i);
		}
	return opl_status;                      /* an OPL2 would add 6 */
}

void snd_before(void)                   /* the program runs again: may the kernel do the AdLib's ports? */
{
	u32 st, going = 0;
	cpu.dma1 = 0x10000 | dma[1].count;
	cpu.dmaflip = (u32)flip[0];
	cpu.sb22e = on && !sb.outn && !(sb.irqs & 1) ? 0x17F : 0;
	cpu.oplst = 0;
	if (!on || fm)
		return;
	st = opl_read();
	for (int i = 0; i < 2; i++)
		if (opl_timer >> i & 1 && !(opl_mask >> i & 1) && !(st & (0x40u >> i)))
			going = 1;
	cpu.oplst = going ? 0 : 0x100 | st;
	cpu.oplreg = opl_reg | opl_reg2;
}

void flip_after(void) { flip[0] = (int)cpu.dmaflip; }

void snd_after(void)                    /* what it wrote meanwhile */
{
	u32 v, n = cpu.opln < VM_NOPL ? cpu.opln : VM_NOPL;
	cpu.opln = 0;
	for (u32 i = 0; i < n; i++) {
		v = cpu.oplq[i];
		(void)snd_out(v >> 8, v & 0xFF);
	}
}

static void opl_data(u32 x)
{
	switch (opl_reg | opl_reg2) {
	case 2: opl_len[0] = (u8)x; return;
	case 3: opl_len[1] = (u8)x; return;
	case 4:
		if (x & 0x80) {
			opl_status = 0;
			return;
		}
		opl_mask = (u8)((x >> 6 & 1) | (x >> 4 & 2));
		opl_timer = x & 3;
		opl_since = hz200();
		return;
	}
	opl_write(opl_reg | opl_reg2, x);
}

/* ---- ports ----------------------------------------------------------------------------------- */

/* No MIDI interface at 330h, and a game that is set up for one (GOG's settings are, DOSBox always has it) waits for ever until it
 * takes a byte. After a second of nothing else there is one, which plays nothing. Not before: who looks whether there is one is to
 * find none, and take the AdLib. */
static struct { u32 since, last; int there, ack; } midi;

static int midi_in(u32 p, u32 *v)
{
	u32 t = hz200();
	if (!midi.there && p == 0x331) {
		if (t - midi.last > 4)
			midi.since = t;
		midi.last = t;
		if (t - midi.since < 200)
			return 0;
		midi.there = 1;
		(void)__x86_trap14(0x5612L, (long)"DOS program: it waits for a MIDI interface at 330h; its music goes nowhere");
	}
	if (!midi.there)
		return 0;
	*v = p == 0x330 ? 0xFE : midi.ack ? 0 : 0x80;
	if (p == 0x330)
		midi.ack = 0;
	return 1;
}

int snd_in(u32 p, u32 *v)               /* is it one of ours? */
{
	if ((p == 0x330 || p == 0x331) && midi_in(p, v))
		return 1;
	*v = 0xFF;
	if (p < 8 || (p >= 0xC0 && p < 0xD0)) {
		int w = p >= 0xC0;
		u32 k = w ? (p - 0xC0) / 2 : p;
		if (w && !flip[1] && gus_channel() == (int)(4 + (k >> 1))) {      /* the real one knows */
			struct dmach *g = &dma[4 + (k >> 1)];
			long left = gus_left();
			if (left >= 0) {
				g->count = (u16)left;
				g->addr = (u16)(g->addr0 + g->count0 - g->count);
			}
		}
		u16 x = k & 1 ? dma[4 * w + (int)(k >> 1)].count : dma[4 * w + (int)(k >> 1)].addr;
		*v = flip[w] ? x >> 8 : x & 0xFF;
		flip[w] ^= 1;
		return 1;
	}
	if (p == 0xD0) {
		long left = gus_left();
		*v = left >= 0 && left & 0x10000 ? 1u << (gus_channel() - 4) : 0;
		return 1;
	}
	if (p == 8) {
		*v = 0;
		for (int c = 0; c < 4; c++)
			if (dma[c].masked && !(dma[c].mode & 0x10))
				*v |= 1u << c;
		return 1;
	}
	if (p >= 0x81 && p <= 0x8B) {           /* the page registers: Apogee's sound library reads them back */
		static const signed char ch[11] = { 2, 3, 1, -1, -1, -1, 0, -1, 6, 7, 5 };
		int c = ch[p - 0x81];
		if (c < 0)
			return 0;
		*v = dma[c].page;
		return 1;
	}
	if (!on)
		return 0;
	switch (p) {
	case 0x388: case 0x228: case 0x220: case 0x38A: case 0x222: *v = opl_read(); return 1;
	case 0x389: case 0x229: case 0x221: case 0x38B: case 0x223: *v = 0; return 1;
	case 0x224: *v = sb.mi; return 1;
	case 0x225:
		*v = sb.mi == 0x80 ? sbirq == 5 ? 2 : sbirq == 10 ? 8 : 4 : sb.mi == 0x81 ? 0x22 : sb.mi == 0x82 ? sb.irqs : sb.mix[sb.mi];
		return 1;
	case 0x22A:
		if (sb.outn) {
			*v = sb.out[0];
			memmove(sb.out, sb.out + 1, (size_t)--sb.outn);
		}
		return 1;
	case 0x22C: *v = 0x7F; return 1;        /* ready for a command */
	case 0x22E: *v = sb.outn ? 0xFF : 0x7F; sb.irqs &= 2; return 1; /* and this takes the interrupt back */
	case 0x22F: sb.irqs &= 1; return 1;
	}
	return 0;
}

int snd_out(u32 p, u32 v)
{
	if (midi.there && (p == 0x330 || p == 0x331)) {
		midi.ack |= p == 0x331;
		return 1;
	}
	if (p < 8 || (p >= 0xC0 && p < 0xD0)) {
		int w = p >= 0xC0;
		u32 k = w ? (p - 0xC0) / 2 : p;
		if (w && p & 1)
			return 1;
		u32 c = 4u * (u32)w + (k >> 1);
		u16 *x = k & 1 ? &dma[c].count0 : &dma[c].addr0;
		*x = (u16)(flip[w] ? (*x & 0xFF) | v << 8 : (*x & 0xFF00) | v);
		flip[w] ^= 1;
		if (k & 1) dma[c].count = *x;
		else dma[c].addr = *x;
		return 1;
	}
	switch (p) {
	case 0x0A: dma[v & 3].masked = v >> 2 & 1; return 1;
	case 0x0B: dma[v & 3].mode = (u8)v; return 1;
	case 0x0C: flip[0] = 0; return 1;
	case 0xD4:
		dma[4 + (v & 3)].masked = v >> 2 & 1;
		if (gus_channel() == (int)(4 + (v & 3)))
			gus_dma(&dma[4 + (v & 3)], !(v >> 2 & 1));
		return 1;
	case 0xD6: dma[4 + (v & 3)].mode = (u8)v; return 1;
	case 0xD8: flip[1] = 0; return 1;
	case 0xDE:
		for (int c = 0; c < 4; c++) {
			int was = dma[4 + c].masked;
			dma[4 + c].masked = v >> c & 1;
			if (gus_channel() == 4 + c && was != dma[4 + c].masked)
				gus_dma(&dma[4 + c], was);
		}
		return 1;
	case 0x8B: dma[5].page = (u8)v; return 1;
	case 0x89: dma[6].page = (u8)v; return 1;
	case 0x8A: dma[7].page = (u8)v; return 1;
	case 0x0D: for (int c = 0; c < 4; c++) dma[c].masked = 1; flip[0] = 0; return 1;
	case 0x0E: for (int c = 0; c < 4; c++) dma[c].masked = 0; return 1;
	case 0x0F: for (int c = 0; c < 4; c++) dma[c].masked = v >> c & 1; return 1;
	case 0x87: dma[0].page = (u8)v; return 1;
	case 0x83: dma[1].page = (u8)v; return 1;
	case 0x81: dma[2].page = (u8)v; return 1;
	case 0x82: dma[3].page = (u8)v; return 1;
	}
	if (!on)
		return 0;
	switch (p) {
	case 0x388: case 0x228: case 0x220: case 0x38A: case 0x222: case 0x389: case 0x229: case 0x221: case 0x38B: case 0x223:
		if (!fm)
			break;
		(void)fm_ask(102, (long)(p & 3), (long)v);
		return 1;
	}
	switch (p) {
	case 0x388: case 0x228: case 0x220: opl_reg = v; opl_reg2 = 0; return 1;
	case 0x38A: case 0x222: opl_reg = v; opl_reg2 = 0x100; return 1;
	case 0x389: case 0x229: case 0x221: case 0x38B: case 0x223: opl_data(v); return 1;
	case 0x224: sb.mi = (u8)v; return 1;
	case 0x225: if (!sb.mi) memset(sb.mix, 0, sizeof sb.mix); else sb.mix[sb.mi] = (u8)v; return 1;
	case 0x226:
		if (sb.reset && !(v & 1)) {
			sb.outn = sb.need = sb.playing = sb.now = sb.now2 = sb.irqs = 0;
			sb_say(0xAA);
		}
		sb.reset = v & 1;
		return 1;
	case 0x22C: sb_write(v); return 1;
	}
	return 0;
}

/* ---- the speaker ------------------------------------------------------------------------------- */

static int spk_on, spk_level;
static u32 spk_div = 65536, spk_phase;

void snd_speaker(int port61, u32 divisor)
{
	spk_div = divisor ? divisor : 65536;
	spk_on = (port61 & 3) == 3;
	spk_level = (port61 & 3) == 2;
}

static int beep_left, beep_hz;
void snd_beep(int hz) { beep_hz = hz; beep_left = (int)rate / 8; }     /* ours, to the player: an eighth of a second */

static int spk_sample(void)
{
	if (beep_left > 0) {
		beep_left--;
		return (u32)beep_left * (u32)beep_hz * 2 / rate & 1 ? 4000 : -4000;
	}
	if (!spk_on || spk_div < 60)            /* beyond hearing: some use that for off */
		return spk_level ? 2500 : 0;
	spk_phase += (1193182u << 8) / rate;
	while (spk_phase >= spk_div << 8)
		spk_phase -= spk_div << 8;
	return spk_phase < spk_div << 7 ? 5000 : -5000;
}

/* ---- the mix --------------------------------------------------------------------------------------- */

static int vol(long which)              /* of 32768, as the kernel has it */
{
	long v = __x86_trap14((long)X_VOLUME, 0L, which, 0L);
	return v < 0 || v > 100 ? 32768 : (int)(v * v * 32768 / 10000);
}

void snd_tick(void)
{
	long p[4];
	if (!on)
		return;
	(void)__x86_trap14(141L, (long)p);              /* Buffptr */
	u32 pos = ((u32)p[0] - (u32)buf) / 4 % N, ahead = (wr - pos) % N;
	if (ahead > N / 2) {                            /* we were late */
		wr = pos;
		ahead = 0;
		if (lead < rate / 10)                   /* a slow disk, for one: more is kept ready from now on */
			lead += rate / 50;
	}
	cd_tick(rate);
	static int ve = 32768, vm = 32768, vc = 32768, turn;
	if (!(turn++ & 15)) {                           /* the control panel's volumes */
		ve = vol(VOL_EFFECTS);
		vm = vol(VOL_MUSIC);
		vc = vol(VOL_CD);
	}
	while (ahead < lead) {
		int l, r2, ol, or, k = spk_sample();
		sb_sample(&l, &r2);
		ol = or = 0;
		if (!fm)
			opl_sample(&ol, &or);
		l = (l * ve >> 15) + (ol * vm >> 15) + (k * ve >> 15);
		r2 = (r2 * ve >> 15) + (or * vm >> 15) + (k * ve >> 15);
		{
			int cl = 0, cr = 0;
			cd_sample(&cl, &cr);
			l += cl * vc >> 15;
			r2 += cr * vc >> 15;
		}
		buf[2 * wr] = (short)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
		buf[2 * wr + 1] = (short)(r2 > 32767 ? 32767 : r2 < -32768 ? -32768 : r2);
		wr = (wr + 1) % N;
		ahead++;
	}
}

void snd_open(void)
{
	long have = 0, x86 = 0;
	fm = (int)fm_ask(101, 0, 0);
	if (fm != 0x388)                                /* (a TOS that doesn't know the call) */
		fm = 0;
	if (Getcookie(0x5F534E44L, &have) || !(have & 4) || __x86_trap14(128L) != 1)
		return;                                 /* no card, or somebody has it */
	(void)Getcookie(0x5F583836L, &x86);             /* _X86: the processor's family */
	/* (its music chip costs the most). No _X86: not a PC (gem4pi), where this runs as the host's own code, fast */
	int fam = (int)(x86 & 0xFF), pre = !x86 ? 1 : fam <= 4 ? 7 : fam == 5 && !fm ? 3 : 1;
	rate = 98340u / (u32)(pre + 1);
	lead = rate / 40;
	opl_init(rate);
	memset(buf, 0, sizeof buf);
	(void)__x86_trap14(132L, 1L);                   /* 16-bit stereo */
	(void)__x86_trap14(133L, 0L, 0L);
	(void)__x86_trap14(130L, 4L, 3L);
	(void)__x86_trap14(139L, 0L, 8L, 0L, (long)pre, 1L);
	(void)__x86_trap14(131L, 0L, (long)buf, (long)(buf + 2 * N));
	(void)__x86_trap14(136L, 3L);
	(void)__x86_trap14((long)X_VOLUME, 2L, 0L, 0L);
	on = 1;
}

int snd_there(void) { return on; }

void snd_close(void)
{
	if (!on)
		return;
	on = 0;
	(void)__x86_trap14(136L, 0L);
	(void)__x86_trap14(129L);
}
