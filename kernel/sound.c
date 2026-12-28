/* Sound: Dosound, Giaccess and the Falcon's sound calls (XBIOS 128-141).
 *
 * The sound chip (YM2149) and the sample playback are computed here, at the
 * card's rate, from the 200 Hz timer interrupt: a little ahead of where the
 * card plays. No card interrupt is used.
 *
 * Differences from a Falcon: no DSP, no recording, no external clock.
 * Setmode's bit 8 (ours) says the 16-bit samples are big-endian; without it
 * they are in the CPU's order. Buffptr's first reserved long counts the
 * times the playback reached the buffer's end, for the 68k layer. */
#include <tos/bios.h>
#include <tos/arch.h>
#include <tos/cookie.h>
#include <tos/kprintf.h>
#include <tos/kstring.h>
#include <tos/sound.h>
#include <tos/volume.h>

int x86_curpid(void);                   /* gemdos/proc.c */

static const struct sndcard *card;

static bool readable(ULONG a, ULONG len)        /* RAM: a stray pointer must not stop the kernel */
{
	return a >= 0x1000 && a < sv.phystop && len <= sv.phystop - a;
}

/* ---- the sound chip ---------------------------------------------------------- */

static UBYTE psg[16] = { [7] = 0xC0 };  /* 0-13: sound; 14, 15: its ports */
static int psg_pid = -1;                /* who wrote to it last, by hand */

/* Time is in ticks of 2 MHz / 8, times 256. */
#define TICKS 250000u
static ULONG t_step;                    /* a frame of the card's */
static ULONG t_cnt[3], n_cnt, e_cnt;
static UBYTE t_out[3], e_step, e_hold, e_up;
static ULONG lfsr = 1;
static LONG dc;                         /* times 1024: what the coupling capacitor holds */

/* The chip's 32 levels, 1.5 dB apart; a channel's volume n is level 2n+1. */
static const WORD level[32] = {
	0, 44, 53, 62, 74, 88, 105, 125,
	149, 177, 210, 250, 297, 354, 420, 500,
	595, 707, 841, 1000, 1189, 1414, 1682, 2000,
	2378, 2828, 3364, 4000, 4757, 5657, 6727, 8000
};

static void psg_write(int r, UBYTE v)
{
	ULONG s = arch_irq_save();
	psg[r & 15] = v;
	if ((r & 15) == 13) {
		e_step = 0;
		e_hold = 0;
		e_up = v >> 2 & 1;
		e_cnt = 0;
	}
	arch_irq_restore(s);
}

static int env_level(void)
{
	if (e_hold)
		return e_hold == 2 ? 31 : 0;
	return e_up ? e_step : 31 - e_step;
}

static void env_run(void)
{
	ULONG per = (ULONG)(psg[11] | psg[12] << 8) << 8;
	if (e_hold)
		return;
	if (!per)
		per = 256;
	e_cnt += t_step;
	while (e_cnt >= per) {
		e_cnt -= per;
		if (++e_step < 32)
			continue;
		e_step = 0;
		UBYTE sh = psg[13];
		if (!(sh & 8)) {                /* one ramp, then nothing */
			e_hold = 1;
			return;
		}
		if (sh & 1) {                   /* hold where it ends, or its opposite */
			e_hold = ((sh >> 2 ^ sh >> 1) & 1) ? 2 : 1;
			return;
		}
		if (sh & 2)
			e_up ^= 1;
	}
}

/* How much of this frame, of 256, a square wave is high. */
static ULONG tone(int c)
{
	ULONG per = (ULONG)((psg[2 * c] | psg[2 * c + 1] << 8) & 0xFFF) << 8, rem = t_step, high = 0;
	if (!per)
		per = 256;
	if (t_cnt[c] > per)
		t_cnt[c] = per;
	while (rem) {
		ULONG n = t_cnt[c] < rem ? t_cnt[c] : rem;
		if (t_out[c])
			high += n;
		rem -= n;
		t_cnt[c] -= n;
		if (!t_cnt[c]) {
			t_cnt[c] = per;
			t_out[c] ^= 1;
		}
	}
	return high * 256 / t_step;
}

static ULONG noise(void)
{
	ULONG per = (ULONG)(psg[6] & 31) << 9, rem = t_step, high = 0;
	if (!per)
		per = 512;
	if (n_cnt > per)
		n_cnt = per;
	while (rem) {
		ULONG n = n_cnt < rem ? n_cnt : rem;
		if (lfsr & 1)
			high += n;
		rem -= n;
		n_cnt -= n;
		if (!n_cnt) {
			n_cnt = per;
			lfsr = lfsr >> 1 | ((lfsr ^ lfsr >> 3) & 1) << 16;
		}
	}
	return high * 256 / t_step;
}

static bool psg_silent(void)
{
	if (dc > 1023 || dc < -1023)
		return false;
	for (int c = 8; c <= 10; c++)
		if (psg[c] & 0x10 ? !e_hold || env_level() : psg[c] & 15)
			return false;
	return true;
}

static LONG psg_frame(void)
{
	LONG sum = 0;
	ULONG nz = (psg[7] & 0x38) != 0x38 ? noise() : 256;
	env_run();
	for (int c = 0; c < 3; c++) {
		int v = psg[8 + c] & 0x10 ? env_level() : psg[8 + c] & 15 ? (psg[8 + c] & 15) * 2 + 1 : 0;
		ULONG on = psg[7] >> c & 1 ? 256 : tone(c);
		if (!(psg[7] >> (c + 3) & 1))
			on = on * nz >> 8;
		sum += (LONG)(on * (ULONG)level[v] >> 8);
	}
	LONG out = sum - dc / 1024;
	dc += out;
	return out;
}

/* ---- Dosound: the sound chip by a list of commands ------------------------------
 *
 * As the Compendium has it: 0 to 15 and a value write a register; 0x80 and a value keep it; 0x81, a register, a step and an
 * end write the kept value there, once every 50th of a second, a step further each time, until it is the end; 0x82 and
 * above, and a number, wait that many 50ths of a second, 0 of them is the end of the list. */

static struct { ULONG at; int pid; UBYTE wait, kept; } list = { 0, -1, 0, 0 };

/* the bell: a high tone, dying away; the click of a key: a very short one */
static const UBYTE bell[] = { 7, 0x3E, 0, 0x39, 1, 0, 8, 0x10, 9, 0, 10, 0, 11, 0x00, 12, 0x0E, 13, 0, 0xFF, 0 };
static const UBYTE click[] = { 7, 0x3E, 0, 0x48, 1, 0, 8, 0x10, 9, 0, 10, 0, 11, 0x60, 12, 0x01, 13, 0, 0xFF, 0 };

static LONG dosound(ULONG p, int pid)
{
	ULONG f = arch_irq_save(), was = list.at;
	if ((LONG)p >= 0) {
		list.at = p;
		list.pid = pid;
		list.wait = 0;
	}
	arch_irq_restore(f);
	return (LONG)was;
}

static void play(const UBYTE *l) { (void)dosound((ULONG)(uintptr_t)l, -1); }
void snd_bell(void) { if (sv.conterm & 4) play(bell); }
void snd_click(void) { if (sv.conterm & 1) play(click); }

void snd_tick50(void)
{
	if (list.wait) {
		list.wait--;
		return;
	}
	for (int n = 0; list.at && n < 256; n++) {      /* a list without waits must not hang us */
		if (!readable(list.at, 4)) {
			list.at = 0;
			return;
		}
		const UBYTE *c = (const UBYTE *)(uintptr_t)list.at;
		if (c[0] < 0x80) {                      /* the ports' directions, in register 7, stay as they are */
			psg_write(c[0], c[0] == 7 ? (UBYTE)((c[1] & 0x3F) | (psg[7] & 0xC0)) : c[1]);
			list.at += 2;
		} else if (c[0] == 0x80) {
			list.kept = c[1];
			list.at += 2;
		} else if (c[0] == 0x81) {
			list.kept = (UBYTE)(list.kept + c[2]);
			psg_write(c[1], list.kept);
			if (list.kept == c[3])
				list.at += 4;
			return;
		} else {
			list.wait = c[1];
			list.at = c[1] ? list.at + 2 : 0;
			return;
		}
	}
}

/* ---- sample playback ------------------------------------------------------------ */

/* Setmode: 0 8-bit stereo, 1 16-bit stereo, 2 8-bit mono */
static struct {
	ULONG start, end;               /* as set; taken over when a pass begins */
	ULONG cur, stop;                /* this pass */
	UWORD mode, tracks, mon, clock, prescale, oldrate, intr;
	bool bigend, on, repeat;
	ULONG passes, frac, hz;
	WORD l0, r0, l1, r1;            /* the frames on either side of now */
} dma = { .oldrate = 1 };
static UWORD atten[2], gain[2], adder = 3, adcin = 3, dacsrc;
static int dma_pid = -1, lock_pid = -1;
static bool locked;

static const UWORD volume[16] = {       /* 1.5 dB steps */
	32768, 27571, 23198, 19519, 16423, 13818, 11627, 9783,
	8231, 6925, 5827, 4903, 4125, 3471, 2920, 2457
};

/* ---- how loud (tos/volume.h) ---- */
static UBYTE vols[NVOL] = { 100, 100, 100, 100, 100 };
static UWORD fac[NVOL] = { 32768, 32768, 32768, 32768, 32768 };
static int own_mix = -1;                /* this process does effects, music and CD itself */

LONG vol_xbios(LONG op, LONG which, LONG v)
{
	if (op == 2) {
		own_mix = x86_curpid();
		return 0;
	}
	if (which < 0 || which >= NVOL || op < 0 || op > 2)
		return -1;
	if (op == 1) {
		if (v < 0 || v > 100)
			return -1;
		vols[which] = (UBYTE)v;
		fac[which] = (UWORD)(v * v * 32768 / 10000);    /* half way is a quarter as strong: that sounds even */
		if (card && card->music && (which == VOL_MUSIC || which == VOL_MASTER))
			card->music((UWORD)((ULONG)fac[VOL_MUSIC] * fac[VOL_MASTER] >> 15));
	}
	return vols[which];
}

static ULONG dma_rate(void)
{
	static const UWORD old[4] = { 6258, 12517, 25033, 50066 };
	if (dma.hz)
		return dma.hz;
	return dma.prescale ? 98340u / (dma.prescale + 1u) : old[dma.oldrate & 3];
}

static void dma_fetch(void)
{
	ULONG one = dma.mode == 1 ? 4 : dma.mode == 2 ? 1 : 2, all = one * (dma.tracks + 1u);
	dma.l0 = dma.l1;
	dma.r0 = dma.r1;
	dma.l1 = dma.r1 = 0;
	if (!dma.on)
		return;
	if (dma.stop - dma.cur < all) {
		dma.passes++;
		dma.cur = dma.start;
		dma.stop = dma.end;
		if (!dma.repeat || dma.stop - dma.cur < all) {
			dma.on = false;
			return;
		}
	}
	ULONG a = dma.cur + one * (dma.mon <= dma.tracks ? dma.mon : 0u);
	const UBYTE *b = (const UBYTE *)(uintptr_t)a;
	dma.cur += all;
	switch (dma.mode) {
	case 1:
		if (dma.bigend) {
			dma.l1 = (WORD)(b[0] << 8 | b[1]);
			dma.r1 = (WORD)(b[2] << 8 | b[3]);
		} else {
			dma.l1 = (WORD)(b[1] << 8 | b[0]);
			dma.r1 = (WORD)(b[3] << 8 | b[2]);
		}
		break;
	case 2:
		dma.l1 = dma.r1 = (WORD)(b[0] << 8);
		break;
	default:
		dma.l1 = (WORD)(b[0] << 8);
		dma.r1 = (WORD)(b[1] << 8);
		break;
	}
}

static WORD between(WORD a, WORD b, ULONG frac)
{
	return (WORD)(a + (((LONG)b - a) * (LONG)(frac >> 2) >> 14));
}

/* ---- the mix --------------------------------------------------------------------- */

static WORD clip(LONG v)
{
	return (WORD)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static bool render(WORD *o, ULONG n)            /* false: silence, nothing written */
{
	bool play = dma.on || dma.l0 || dma.r0 || dma.l1 || dma.r1, chip = !psg_silent();
	if (!play && !chip)
		return false;
	ULONG step = play ? ((dma_rate() << 12) / card->rate) << 4 : 0;
	bool hear_dma = (adder & 2) && dacsrc == 0;
	LONG vl = (LONG)((ULONG)volume[atten[0]] * fac[VOL_MASTER] >> 15), vr = (LONG)((ULONG)volume[atten[1]] * fac[VOL_MASTER] >> 15);
	LONG vs = fac[VOL_SYSTEM], ve = own_mix >= 0 && own_mix == dma_pid ? 32768 : fac[VOL_EFFECTS];
	for (ULONG i = 0; i < n; i++) {
		LONG l = 0, r = 0;
		if (chip) {
			LONG p = psg_frame() * vs >> 15;
			if (adder & 1) {
				if (adcin & 2)
					l = p;
				if (adcin & 1)
					r = p;
			}
		}
		if (play) {
			if (hear_dma) {
				l += between(dma.l0, dma.l1, dma.frac) * ve >> 15;
				r += between(dma.r0, dma.r1, dma.frac) * ve >> 15;
			}
			dma.frac += step;
			while (dma.frac >= 0x10000) {
				dma.frac -= 0x10000;
				dma_fetch();
			}
		}
		o[2 * i] = clip(clip(l) * vl >> 15);
		o[2 * i + 1] = clip(clip(r) * vr >> 15);
	}
	return true;
}

#define BATCH 128
#define BEHIND 256                      /* frames the card may still be fetching */
static ULONG lead, ahead, wr, last;

void snd_start(const struct sndcard *c)
{
	kprintf("sound: %s, %lu Hz\n", c->name, c->rate);
	t_step = TICKS * 256 / c->rate;
	lead = c->rate / 25;                    /* 40 ms */
	last = wr = c->pos();
	list.at = 0;                             /* what the start-up tests clicked */
	psg[8] = psg[9] = psg[10] = 0;
	cookie_add(COOKIE('_', 'S', 'N', 'D'), 0x17);   /* chip, samples, 16-bit, matrix; no DSP */
	card = c;
}

static void put(ULONG at, const WORD *lr, ULONG n)
{
	at &= card->frames - 1;
	ULONG k = card->frames - at;
	if (k > n)
		k = n;
	card->put(at, lr, k);
	if (n > k)
		card->put(0, lr ? lr + 2 * k : NULL, n - k);
}

void snd_tick(void)
{
	static WORD buf[2 * BATCH];
	if (!card)
		return;
	ULONG pos = card->pos(), went = (pos - last) & (card->frames - 1);
	/* behind it: silence, so that a late tick repeats nothing */
	put(last - BEHIND, NULL, went);
	last = pos;
	if (went > ahead) {
		ahead = 0;
		wr = pos;
	} else
		ahead -= went;
	while (ahead < lead) {
		ULONG n = lead - ahead < BATCH ? lead - ahead : BATCH;
		put(wr, render(buf, n) ? buf : NULL, n);
		wr += n;
		ahead += n;
	}
}

/* ---- the calls --------------------------------------------------------------------- */

static LONG soundcmd(WORD op, WORD v)
{
	switch (op) {
	case 0: case 1:
		if (v >= 0)
			atten[op] = (UWORD)(v >> 4 & 15);
		return atten[op] << 4;
	case 2: case 3:
		if (v >= 0)
			gain[op - 2] = (UWORD)(v >> 4 & 15);
		return gain[op - 2] << 4;
	case 4:
		if (v >= 0)
			adder = v & 3;
		return adder;
	case 5:
		if (v >= 0)
			adcin = v & 3;
		return adcin;
	case 6:
		if (v >= 0)
			dma.oldrate = v & 3;
		return dma.oldrate;
	}
	return 0;
}

static LONG buffoper(WORD v)
{
	if (v < 0)
		return (dma.on ? 1 : 0) | (dma.repeat ? 2 : 0);
	ULONG s = arch_irq_save();
	dma.repeat = v >> 1 & 1;
	if (!(v & 1))
		dma.on = false;
	else if (!dma.on && dma.end > dma.start) {
		dma.cur = dma.start;
		dma.stop = dma.end;
		dma.on = true;
		dma_pid = x86_curpid();
	}
	arch_irq_restore(s);
	return 0;
}

bool snd_xbios(const LONG *a, LONG *r)
{
	WORD fn = (WORD)a[0], w1 = (WORD)a[1];
	*r = 0;
	switch (fn) {
	case 28:                                /* Giaccess(data, reg) */
		if (a[2] & 0x80) {
			psg_write((int)a[2] & 15, (UBYTE)a[1]);
			if ((a[2] & 15) < 14)
				psg_pid = x86_curpid();
		}
		*r = psg[a[2] & 15];
		return true;
	case 29:                                /* Offgibit, Ongibit */
		psg_write(14, (UBYTE)(psg[14] & a[1]));
		return true;
	case 30:
		psg_write(14, (UBYTE)(psg[14] | a[1]));
		return true;
	case 32:
		*r = dosound((ULONG)a[1], x86_curpid());
		return true;
	}
	if (!card || fn < 128 || fn > 141)
		return false;
	switch (fn) {
	case 128:                               /* Locksnd */
		*r = locked ? -129 : 1;
		if (!locked) {
			locked = true;
			lock_pid = x86_curpid();
		}
		break;
	case 129:                               /* Unlocksnd */
		*r = locked ? 0 : -128;
		locked = false;
		break;
	case 130:
		*r = soundcmd(w1, (WORD)a[2]);
		break;
	case 131: {                             /* Setbuffer(which, start, end) */
		ULONG st = (ULONG)a[2], en = (ULONG)a[3];
		if (w1)
			break;                  /* recording */
		if (en < st || !readable(st, en - st)) {
			*r = -1;
			break;
		}
		ULONG s = arch_irq_save();
		dma.start = st;
		dma.end = en;
		arch_irq_restore(s);
		break;
	}
	case 132:                               /* Setmode */
		dma.mode = w1 & 3;
		dma.bigend = w1 >> 8 & 1;
		break;
	case 133:                               /* Settracks */
		dma.tracks = w1 & 3;
		break;
	case 134:                               /* Setmontracks */
		dma.mon = w1 & 3;
		break;
	case 135: {                             /* Setinterrupt(source, cause): Buffptr tells, see above */
		int sh = w1 ? 0 : 2;
		dma.intr = (UWORD)((dma.intr & ~(3 << sh)) | (a[2] & 3) << sh);
		break;
	}
	case 136:
		*r = buffoper(w1);
		break;
	case 137:                               /* Dsptristate, Gpio: nothing there */
	case 138:
		break;
	case 139:                               /* Devconnect(source, destinations, clock, prescale, protocol) */
		if (w1 < 0 || w1 > 3)
			break;
		if (a[2] & 8)
			dacsrc = (UWORD)w1;
		dma.hz = a[3] & 0x100 ? (ULONG)a[4] : 0;        /* ours: any rate, said in Hz */
		if (dma.hz && (dma.hz < 4000 || dma.hz > 96000))
			dma.hz = 0;
		dma.clock = (UWORD)a[3] & 0xFF;
		dma.prescale = (UWORD)a[4] & 15;
		break;
	case 140:                               /* Sndstatus(reset) */
		if (w1 == 1) {
			(void)buffoper(0);
			dma.mode = dma.tracks = dma.mon = dma.intr = 0;
			dma.bigend = false;
		}
		break;
	case 141:                               /* Buffptr */
		if (!readable((ULONG)a[1], 16)) {
			*r = -1;
			break;
		}
		{
			ULONG *p = (ULONG *)(uintptr_t)a[1], s = arch_irq_save();
			p[0] = dma.cur;
			p[1] = 0;
			p[2] = dma.passes;
			p[3] = dma.intr;
			arch_irq_restore(s);
		}
		break;
	}
	return true;
}

/* On the Atari a program's sound goes on after it, reading memory that is
 * somebody else's by then. */
void snd_ended(int pid)
{
	ULONG s = arch_irq_save();
	bool was = list.at && list.pid == pid;
	if (was)
		list.at = 0;
	if (was || psg_pid == pid) {
		psg[8] = psg[9] = psg[10] = 0;
		psg_pid = -1;
	}
	if (dma_pid == pid) {
		dma.on = false;
		dma_pid = -1;
		dma.hz = 0;
	}
	if (locked && lock_pid == pid)
		locked = false;
	arch_irq_restore(s);
}
