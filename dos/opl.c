/*
 * The Sound Blaster 16's music chip, a YMF262 (OPL3), which starts as the AdLib's
 * YM3812 (OPL2): 18 voices of two operators, or six of four, or drums. Worked out per sample as the chip does it: a phase counter,
 * a log-sine table, an envelope added in the logarithmic domain, an exponent
 * table. The chip makes 49716 samples a second; at other rates each of ours
 * stands for so many of the chip's.
 */
#include <math.h>
#include <string.h>
#include "rundos.h"

#define CHIP 49716u

enum { ATTACK, DECAY, SUSTAIN, RELEASE };

struct op {
	u32 phase;                      /* 19 bits: a period of 1024 steps, times 512 */
	int env;                        /* attenuation, 0 loud to 511 silent */
	int state, key;
	int out[2];                     /* the last two outputs, for feedback */
	u8 r20, r40, r60, r80, rE0;
};
struct voice { struct op op[2]; u8 a0, b0, c0; };

static struct voice v[18];              /* the second nine: the OPL3's other half */
static u8 regBD, reg01, reg08, four, opl3;
static u16 logsin[256], expo[256];
static u32 ratio, frac;                 /* the chip's samples in one of ours, times 65536 */
static u32 clock_, noise = 1, eg;
static int loud;

void opl_init(u32 rate)
{
	static const double pi = 3.14159265358979;
	for (int i = 0; i < 256; i++) {
		/* sin and 2^x without a maths library: series, good to 1e-9 here */
		double x = (i + 0.5) * pi / 512, t = x, s = x;
		for (int k = 1; k < 9; k++) {
			t *= -x * x / ((2 * k) * (2 * k + 1));
			s += t;
		}
		/* -log2(s) by bisection of the exponent */
		double l = 0, b = 1;
		while (s < 1) { s *= 2; l += 1; }
		for (int k = 0; k < 24; k++) {
			b /= 2;
			s *= s;
			if (s >= 2) { s /= 2; l -= b; }
		}
		logsin[i] = (u16)(l * 256 + 0.5);
		double y = i / 256.0 * 0.69314718056, e = 1;
		t = 1;
		for (int k = 1; k < 12; k++) {
			t *= y / k;
			e += t;
		}
		expo[i] = (u16)((e - 1) * 1024 + 0.5);
	}
	ratio = (CHIP << 14) / rate << 2;
	memset(v, 0, sizeof v);
	for (int c = 0; c < 18; c++)
		for (int o = 0; o < 2; o++) {
			v[c].op[o].env = 511;
			v[c].op[o].state = RELEASE;
		}
}

/* ---- registers -------------------------------------------------------------------- */

static struct op *slot(u32 r, int bank)           /* the operator of register 20h + r */
{
	static const signed char where[32] = { 0, 1, 2, 3, 4, 5, -1, -1, 6, 7, 8, 9, 10, 11, -1, -1,
	                                       12, 13, 14, 15, 16, 17, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
	int i = where[r & 31];
	return i < 0 ? NULL : &v[bank + i / 6 * 3 + i % 3].op[i / 3 & 1];
}

static void key(struct op *o, int bit, int on)
{
	int was = o->key;
	o->key = on ? o->key | bit : o->key & ~bit;
	if (!was && o->key) {
		o->phase = 0;
		o->state = ATTACK;
		if (o->r60 >> 4 == 15)
			o->env = 0;
	} else if (was && !o->key)
		o->state = RELEASE;
}

static int paired(int c)                /* the first of a four-operator voice: 1; the second: 2 */
{
	int k = c % 9;
	if (!opl3 || k > 5 || !(four >> (c / 9 * 3 + k % 3) & 1))
		return 0;
	return k < 3 ? 1 : 2;
}

int opl_is3(void) { return opl3; }

void opl_write(u32 r, u32 x)            /* 100h on: the other half */
{
	int bank = r & 0x100 ? 9 : 0;
	if (bank && (r & 0xFF) == 5) {
		opl3 = x & 1;
		return;
	}
	if (bank && !opl3)
		return;
	if (bank && (r & 0xFF) == 4) {
		four = (u8)(x & 63);
		return;
	}
	r &= 0xFF;
	if (bank && r < 0x20)
		return;
	struct op *o = slot(r, bank);
	switch (r >> 4) {
	case 0x0:
		if (r == 1) reg01 = (u8)x;
		if (r == 8) reg08 = (u8)x;
		break;
	case 0x2: case 0x3: if (o) o->r20 = (u8)x; break;
	case 0x4: case 0x5: if (o) o->r40 = (u8)x; break;
	case 0x6: case 0x7: if (o) o->r60 = (u8)x; break;
	case 0x8: case 0x9: if (o) o->r80 = (u8)x; break;
	case 0xE: case 0xF: if (o) o->rE0 = (u8)x; break;
	case 0xA: if ((r & 15) < 9) v[bank + (r & 15)].a0 = (u8)x; break;
	case 0xB:
		if (r == 0xBD) {
			if (bank)
				break;
			regBD = (u8)x;
			loud = 1;
			int on = x & 0x20 ? (int)x : 0;
			key(&v[6].op[0], 2, on & 16);           /* bass drum */
			key(&v[6].op[1], 2, on & 16);
			key(&v[7].op[1], 2, on & 8);            /* snare */
			key(&v[8].op[0], 2, on & 4);            /* tom */
			key(&v[8].op[1], 2, on & 2);            /* cymbal */
			key(&v[7].op[0], 2, on & 1);            /* hi-hat */
		} else if ((r & 15) < 9) {
			int c = bank + (int)(r & 15), p = paired(c);
			v[c].b0 = (u8)x;
			if (p != 2)
				for (int k = c; k <= c + (p ? 3 : 0); k += 3) {
					key(&v[k].op[0], 1, x & 0x20);
					key(&v[k].op[1], 1, x & 0x20);
				}
			loud = 1;
		}
		break;
	case 0xC: if ((r & 15) < 9) v[bank + (r & 15)].c0 = (u8)x; break;
	}
}

/* ---- one sample ----------------------------------------------------------------------- */

static void envelope(struct op *o, int ksv)             /* for one sample of the chip */
{
	static const u8 step[4][4] = { { 0, 0, 0, 0 }, { 1, 0, 0, 0 }, { 1, 0, 1, 0 }, { 1, 1, 1, 0 } };
	int r;
	switch (o->state) {
	case ATTACK: r = o->r60 >> 4; break;
	case DECAY: r = o->r60 & 15; break;
	case SUSTAIN: r = o->r20 & 0x20 ? 0 : o->r80 & 15; break;
	default: r = o->r80 & 15; break;
	}
	if (o->state == DECAY) {
		int sl = o->r80 >> 4;
		if (o->env >> 4 >= (sl == 15 ? 31 : sl))
			o->state = SUSTAIN;
	}
	if (!r)
		return;
	r = r * 4 + (ksv >> (o->r20 & 0x10 ? 0 : 2));
	if (r > 63)
		r = 63;
	int hi = r >> 2, lo = r & 3, shift = 0;
	if (hi < 12) {                          /* moves at every 2^(12 - hi)th sample, or some of them */
		u32 t = eg >> 1;
		if (!(eg & 1)) {
			int n = 0;
			while (n < 12 && !(t >> n & 1))
				n++;
			n = n > 11 && !(t >> 12 & 1) ? 0 : n + 1;
			n += hi;
			shift = n == 12 ? 1 : n == 13 ? lo >> 1 : n == 14 ? lo & 1 : 0;
		}
	} else {
		shift = (hi & 3) + step[lo][eg >> 1 & 3];
		if (shift > 3)
			shift = 3;
		if (!shift)
			shift = (int)(eg & 1);
	}
	if (o->state == ATTACK) {
		if (hi == 15)
			o->env = 0;
		else if (shift && o->env)
			o->env += (~o->env << shift) >> 4;
		if (o->env <= 0) {
			o->env = 0;
			o->state = DECAY;
		}
	} else if (shift) {
		o->env += 1 << (shift - 1);
		if (o->env >= 0x1F8)
			o->env = 511;
	}
}

static int level(const struct voice *c, const struct op *o)     /* the whole attenuation, 0.1875 dB a step */
{
	static const u8 rom[16] = { 0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64 };
	static const u8 shift[4] = { 8, 1, 2, 0 };
	int block = c->b0 >> 2 & 7, f = (c->b0 & 3) << 8 | c->a0;
	int ksl = rom[f >> 6] * 4 - (8 - block) * 32;
	int a = o->env + (o->r40 & 63) * 4 + (ksl > 0 ? ksl >> shift[o->r40 >> 6] : 0);
	if (o->r20 & 0x80) {
		int t = (int)(clock_ / 64 % 210);
		a += (t < 105 ? t : 210 - t) >> (regBD & 0x80 ? 2 : 4);
	}
	return a;
}

static int wave(u32 ph, int att, int w)         /* +-4084 */
{
	u32 i = ph & 1023;
	int neg = i & 512, l;
	if (opl3) w &= 7;
	else w = reg01 & 0x20 ? w & 3 : 0;
	switch (w) {
	case 1: if (neg) return 0; break;               /* half a sine */
	case 2: neg = 0; break;                         /* both halves up */
	case 3: if (i & 256) return 0; neg = 0; break;
	case 4: case 5:                                 /* a whole one in the first half, 5 upright */
		if (neg) return 0;
		i *= 2;
		neg = w == 4 ? (int)(i & 512) : 0;
		break;
	case 6:                                         /* a square */
		l = att * 8;
		goto out;
	case 7:                                         /* a logarithmic saw */
		l = (int)(neg ? 1023 - i : i) * 8 + att * 8;
		goto out;
	}
	l = logsin[i & 256 ? ~i & 255 : i & 255] + att * 8;
out:
	if (l >= 13 * 256)
		return 0;
	l = (expo[~l & 255] + 1024) * 2 >> (l >> 8);
	return neg ? -l : l;
}

static void advance(const struct voice *c, struct op *o)
{
	static const u8 mult[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };
	int f = (c->b0 & 3) << 8 | c->a0;
	if (o->r20 & 0x40) {
		int pos = (int)(clock_ >> 10 & 7), d = f >> 7 & 7;
		if (!(pos & 3)) d = 0;
		else if (pos & 1) d >>= 1;
		if (!(regBD & 0x40)) d >>= 1;
		f += pos & 4 ? -d : d;
	}
	u32 inc = ((u32)f << (c->b0 >> 2 & 7) >> 1) * mult[o->r20 & 15] >> 1;
	o->phase += (u32)((unsigned long long)inc * ratio >> 16);
}

static int modulated(struct voice *c)           /* a pair: the carrier's output, with the other's */
{
	struct op *m = &c->op[0], *k = &c->op[1];
	int fb = c->c0 >> 1 & 7, back = fb ? (m->out[0] + m->out[1]) >> (9 - fb) : 0;
	int a = wave((m->phase >> 9) + (u32)back, level(c, m), m->rE0 & 7), b;
	m->out[1] = m->out[0];
	m->out[0] = a;
	if (c->c0 & 1)
		return a + wave(k->phase >> 9, level(c, k), k->rE0 & 7);
	b = wave((k->phase >> 9) + (u32)a, level(c, k), k->rE0 & 7);
	return b;
}

static int sounding(const struct voice *c) { return c->op[1].env < 511 || c->op[1].key || ((c->c0 & 1) && c->op[0].env < 511); }

static int quad(struct voice *a, struct voice *b)       /* four operators; b's have a's pitch */
{
	struct voice t = *b;
	int out;
	t.a0 = a->a0;
	t.b0 = a->b0;
	struct op *o1 = &a->op[0], *o2 = &a->op[1], *o3 = &b->op[0], *o4 = &b->op[1];
	int fb = a->c0 >> 1 & 7, back = fb ? (o1->out[0] + o1->out[1]) >> (9 - fb) : 0, x, y;
#define W(o, c, m) wave(((o)->phase >> 9) + (u32)(m), level(c, o), (o)->rE0 & 7)
	x = W(o1, a, back);
	o1->out[1] = o1->out[0];
	o1->out[0] = x;
	switch ((a->c0 & 1) << 1 | (b->c0 & 1)) {
	case 0: y = W(o2, a, x); y = W(o3, &t, y); out = W(o4, &t, y); break;           /* 1 > 2 > 3 > 4 */
	case 1: out = W(o2, a, x); y = W(o3, &t, 0); out += W(o4, &t, y); break;        /* 1 > 2, 3 > 4 */
	case 2: y = W(o2, a, 0); y = W(o3, &t, y); out = x + W(o4, &t, y); break;       /* 1, 2 > 3 > 4 */
	default: y = W(o2, a, 0); out = x + W(o3, &t, y) + W(o4, &t, 0); break;         /* 1, 2 > 3, 4 */
	}
	return out;
}

void opl_sample(int *left, int *right)
{
	*left = *right = 0;
	if (!loud)
		return;
	int busy = 0, drums = regBD & 0x20, nv = opl3 ? 18 : 9;
	for (int c = 0; c < nv; c++) {
		int p = paired(c), x = 0;
		if (p == 2 || (drums && c >= 6 && c < 9))
			continue;
		if (p) {
			if (sounding(&v[c]) || sounding(&v[c + 3]))
				x = quad(&v[c], &v[c + 3]);
		} else if (sounding(&v[c]))
			x = modulated(&v[c]);
		int to = p ? v[c + 3].c0 : v[c].c0;
		if (!opl3 || to & 0x10) *left += x;
		if (!opl3 || to & 0x20) *right += x;
	}
	if (drums) {
		struct voice *a = &v[7], *b = &v[8];
		int bass = 0, sum;
		if (v[6].op[1].env < 511) {
			int add = v[6].c0;
			bass = modulated(&v[6]);
			if (add & 1)                    /* only the carrier is heard */
				bass -= v[6].op[0].out[0];
		}
		u32 h = a->op[0].phase >> 9, y = b->op[1].phase >> 9;
		u32 x = ((h >> 2 ^ h >> 7) | (h >> 3 ^ y >> 5) | (y >> 3 ^ y >> 5)) & 1, nz = noise & 1;
		sum = 2 * bass;
		sum += 2 * wave(x << 9 | (x ^ nz ? 0xD0 : 0x34), level(a, &a->op[0]), a->op[0].rE0 & 7);
		sum += 2 * wave((h >> 8 & 1) << 9 | ((h >> 8 ^ nz) & 1) << 8, level(a, &a->op[1]), a->op[1].rE0 & 7);
		sum += 2 * wave(b->op[0].phase >> 9, level(b, &b->op[0]), b->op[0].rE0 & 7);
		sum += 2 * wave(x << 9 | 0x80, level(b, &b->op[1]), b->op[1].rE0 & 7);
		*left += sum;
		*right += sum;
	}
	for (int c = 0; c < nv; c++) {
		struct voice t = v[c];
		if (paired(c) == 2) {                   /* the pitch of its first half */
			t.a0 = v[c - 3].a0;
			t.b0 = v[c - 3].b0;
		}
		advance(&t, &v[c].op[0]);
		advance(&t, &v[c].op[1]);
	}
	for (frac += ratio; frac >= 65536; frac -= 65536) {
		clock_++;
		eg++;
		noise = noise >> 1 | ((noise ^ noise >> 14) & 1) << 22;
		for (int c = 0; c < nv; c++) {
			const struct voice *k = paired(c) == 2 ? &v[c - 3] : &v[c];
			int f = (k->b0 & 3) << 8 | k->a0;
			int ksv = (k->b0 >> 2 & 7) << 1 | (reg08 & 0x40 ? f >> 8 & 1 : f >> 9);
			for (int o = 0; o < 2; o++) {
				envelope(&v[c].op[o], ksv);
				busy |= v[c].op[o].env < 511 || v[c].op[o].key;
			}
		}
		loud = busy || drums;
	}
}
