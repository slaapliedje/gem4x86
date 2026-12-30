/* The softfloat.h functions in plain C, for hosts without the PC's 80-bit floating-point unit (gem4pi's ARM): the
 * 68882's extended numbers, a 64-bit significand with its integer bit and a 15-bit exponent, rounded as
 * float_rounding_mode and floatx80_rounding_precision say, with the flags the PC's unit would raise. Written for
 * gem4x86 like softfloat.c, whose results it gives bit for bit (gem4pi: make softfloat-check, on a PC).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "softfloat.h"

int8_t float_rounding_mode, float_exception_flags, floatx80_rounding_precision = 80;

#define BIAS 16383
#define TOP (1ull << 63)

/* A number taken apart: (hi + lo / 2^64) * 2^(e - 63), hi's top bit set unless it is zero. */
typedef struct { int s; int32_t e; bits64 hi, lo; } un;
enum { NUM, ZERO, INF, NAN_ };

static void raise(int f) { float_exception_flags |= (int8_t)f; }

static int nlz(bits64 x)
{
	int n = 0;
	if (!x)
		return 64;
	while (!(x & TOP))
		x <<= 1, n++;
	return n;
}

/* The 68882 takes a number whose integer bit is clear (an unnormal or denormal) as it is: normalise it. */
static int unpack(floatx80 a, un *u)
{
	int e = a.high & 0x7FFF;
	u->s = a.high >> 15;
	u->lo = 0;
	u->hi = a.low;
	if (e == 0x7FFF)
		return a.low << 1 ? NAN_ : INF;
	if (!a.low) {
		u->e = 0;
		return ZERO;
	}
	if (!e)
		e = 1;                                  /* a denormal: the smallest exponent, no integer bit */
	int n = nlz(u->hi);
	u->hi <<= n;
	u->e = e - BIAS - n;
	return NUM;
}

static floatx80 make(int s, int e, bits64 m)
{
	floatx80 r;
	r.high = (bits16)((s ? 0x8000 : 0) | e);
	r.low = m;
	return r;
}
static floatx80 default_nan(void)
{
	raise(float_flag_invalid);
	return make(0, 0x7FFF, ~0ull);                  /* the 68882's */
}
static floatx80 quiet(floatx80 a)
{
	if (!(a.low & (1ull << 62)))
		raise(float_flag_invalid);              /* a signalling NaN */
	a.low |= 3ull << 62;
	return a;
}
static floatx80 pick_nan(floatx80 a, floatx80 b)
{
	un t;
	int na = unpack(a, &t) == NAN_, nb = unpack(b, &t) == NAN_;
	if (na && nb)
		quiet(b);                               /* for its flag */
	return na ? quiet(a) : quiet(b);
}

/* a as the PC's unit loads it: an unnormal normalised, a zero with no exponent */
static floatx80 canon(floatx80 a)
{
	un x;
	switch (unpack(a, &x)) {
	case ZERO:
		return make(x.s, 0, 0);
	case INF:
		return make(x.s, 0x7FFF, TOP);
	case NUM:
		if (x.e < 1 - BIAS)
			return make(x.s, 0, x.hi >> (1 - BIAS - x.e));
		return make(x.s, x.e + BIAS, x.hi);
	}
	return a;
}

/* (hi, lo) shifted right by n, what falls off kept in lo's lowest bit */
static void shr(bits64 *hi, bits64 *lo, int n)
{
	if (n <= 0)
		return;
	if (n >= 128) {
		*lo = (*hi | *lo) != 0;
		*hi = 0;
	} else if (n >= 64) {
		bits64 st = *lo != 0 || (n > 64 && *hi << (128 - n));
		*lo = (n == 64 ? *hi : *hi >> (n - 64)) | st;
		*hi = 0;
	} else {
		bits64 st = (*lo << (64 - n)) != 0;
		*lo = *lo >> n | *hi << (64 - n) | st;
		*hi >>= n;
	}
}

/* u rounded to p bits of significand, its exponent at least emin (below: a denormal) and at most emax; returns
 * 0, or INF for an overflow (u then the largest number or infinity, as the rounding asks). */
static int round_to(un *u, int p, int emin, int emax, int mode)
{
	int tiny = u->e < emin;
	if (tiny) {
		shr(&u->hi, &u->lo, emin - u->e);
		u->e = emin;
	}
	bits64 rem, half, unit, sticky;
	if (p == 64) {
		rem = u->lo;
		half = TOP;
		unit = 1;
		sticky = 0;
	} else {
		int d = 64 - p;
		rem = u->hi & ((1ull << d) - 1);
		half = 1ull << (d - 1);
		unit = 1ull << d;
		sticky = u->lo != 0;
		u->hi &= ~(unit - 1);
	}
	int inexact = rem || sticky, up = 0;
	switch (mode) {
	case float_round_nearest_even:
		up = rem > half || (rem == half && (sticky || (u->hi & unit)));
		break;
	case float_round_up:
		up = inexact && !u->s;
		break;
	case float_round_down:
		up = inexact && u->s;
		break;
	}
	u->lo = 0;
	if (up) {
		u->hi += unit;
		if (!u->hi) {                           /* carried out of the top */
			u->hi = TOP;
			u->e++;
		}
	}
	if (inexact) {
		raise(float_flag_inexact);
		if (tiny && !(u->hi & TOP))     /* tiny after the rounding, as the PC's unit has it */
			raise(float_flag_underflow);
	}
	if (u->e > emax) {
		raise(float_flag_overflow | float_flag_inexact);
		if (mode == float_round_nearest_even || (mode == float_round_up && !u->s) || (mode == float_round_down && u->s))
			return INF;
		u->e = emax;
		u->hi = p == 64 ? ~0ull : ~((1ull << (64 - p)) - 1);
	}
	return 0;
}

static floatx80 pack(un u)
{
	int p = floatx80_rounding_precision == 32 ? 24 : floatx80_rounding_precision == 64 ? 53 : 64;
	if (!u.hi)
		return make(u.s, 0, 0);
	if (round_to(&u, p, 1 - BIAS, BIAS, float_rounding_mode) == INF)
		return make(u.s, 0x7FFF, TOP);
	return make(u.s, u.hi & TOP ? u.e + BIAS : 0, u.hi);
}

/* (hi, lo) shifted left until hi's top bit is set */
static void norm(un *u)
{
	if (!u->hi) {
		u->hi = u->lo;
		u->lo = 0;
		u->e -= 64;
	}
	int n = nlz(u->hi);
	if (n && n < 64) {
		u->hi = u->hi << n | u->lo >> (64 - n);
		u->lo <<= n;
		u->e -= n;
	}
}

static floatx80 addsub(floatx80 a, floatx80 b, int neg)
{
	un x, y;
	int ka = unpack(a, &x), kb = unpack(b, &y);
	if (ka == NAN_ || kb == NAN_)
		return pick_nan(a, b);
	y.s ^= neg;
	if (ka == INF || kb == INF) {
		if (ka == INF && kb == INF && x.s != y.s)
			return default_nan();
		return ka == INF ? make(x.s, 0x7FFF, TOP) : make(y.s, 0x7FFF, TOP);
	}
	if (ka == ZERO && kb == ZERO)
		return make(x.s == y.s ? x.s : float_rounding_mode == float_round_down, 0, 0);
	if (ka == ZERO)
		return pack(y);
	if (kb == ZERO)
		return pack(x);
	if (x.e < y.e || (x.e == y.e && x.hi < y.hi)) {
		un t = x;
		x = y;
		y = t;
	}
	shr(&y.hi, &y.lo, x.e - y.e);
	if (x.s == y.s) {
		bits64 lo = x.lo + y.lo, hi = x.hi + y.hi + (lo < x.lo);
		int carry = hi < x.hi || (hi == x.hi && lo < x.lo);
		x.lo = lo;
		x.hi = hi;
		if (carry) {
			shr(&x.hi, &x.lo, 1);
			x.hi |= TOP;
			x.e++;
		}
	} else {
		bits64 lo = x.lo - y.lo, hi = x.hi - y.hi - (x.lo < y.lo);
		x.lo = lo;
		x.hi = hi;
		if (!hi && !lo)
			return make(float_rounding_mode == float_round_down, 0, 0);
		norm(&x);
	}
	return pack(x);
}
floatx80 floatx80_add(floatx80 a, floatx80 b) { return addsub(a, b, 0); }
floatx80 floatx80_sub(floatx80 a, floatx80 b) { return addsub(a, b, 1); }

/* 64 x 64 bits */
static void mul64(bits64 a, bits64 b, bits64 *hi, bits64 *lo)
{
	bits64 a0 = (bits32)a, a1 = a >> 32, b0 = (bits32)b, b1 = b >> 32;
	bits64 p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
	bits64 mid = (p00 >> 32) + (bits32)p01 + (bits32)p10;
	*lo = (mid << 32) | (bits32)p00;
	*hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

floatx80 floatx80_mul(floatx80 a, floatx80 b)
{
	un x, y;
	int ka = unpack(a, &x), kb = unpack(b, &y), s = x.s ^ y.s;
	if (ka == NAN_ || kb == NAN_)
		return pick_nan(a, b);
	if (ka == INF || kb == INF) {
		if (ka == ZERO || kb == ZERO)
			return default_nan();
		return make(s, 0x7FFF, TOP);
	}
	if (ka == ZERO || kb == ZERO)
		return make(s, 0, 0);
	un r = { s, x.e + y.e + 1, 0, 0 };
	mul64(x.hi, y.hi, &r.hi, &r.lo);
	norm(&r);
	return pack(r);
}

floatx80 floatx80_div(floatx80 a, floatx80 b)
{
	un x, y;
	int ka = unpack(a, &x), kb = unpack(b, &y), s = x.s ^ y.s;
	if (ka == NAN_ || kb == NAN_)
		return pick_nan(a, b);
	if (ka == INF)
		return kb == INF ? default_nan() : make(s, 0x7FFF, TOP);
	if (kb == INF)
		return make(s, 0, 0);
	if (kb == ZERO) {
		if (ka == ZERO)
			return default_nan();
		raise(float_flag_divbyzero);
		return make(s, 0x7FFF, TOP);
	}
	if (ka == ZERO)
		return make(s, 0, 0);
	/* 128 bits of x / y, the first worth 1 */
	bits64 rem = x.hi, q[2] = { 0, 0 };
	int carry = 0;
	for (int i = 0; i < 128; i++) {
		q[0] = q[0] << 1 | q[1] >> 63;
		q[1] <<= 1;
		if (carry || rem >= y.hi) {
			rem -= y.hi;
			q[1] |= 1;
		}
		carry = (int)(rem >> 63);
		rem <<= 1;
	}
	un r = { s, x.e - y.e, q[0], q[1] | (rem != 0 || carry) };
	norm(&r);
	return pack(r);
}

floatx80 floatx80_sqrt(floatx80 a)
{
	un x;
	int k = unpack(a, &x);
	if (k == NAN_)
		return quiet(a);
	if (k == ZERO)
		return canon(a);
	if (x.s)
		return default_nan();
	if (k == INF)
		return canon(a);
	/* the root of m * 2^e with e even, m in [1, 4) as 2 + 126 bits (r3 r2 r1 r0, 32 each, from the top),
	 * digit by digit: 66 bits of root, the 66th and what is left for the rounding */
	bits64 m = x.hi;
	int e = x.e, odd = e & 1;
	bits32 n[4] = { 0, 0, 0, 0 };                   /* the radicand, 128 bits, two integer bits on top */
	if (odd) {
		n[0] = (bits32)(m >> 32);
		n[1] = (bits32)m;
		e--;
	} else {
		n[0] = (bits32)(m >> 33);
		n[1] = (bits32)(m >> 1);
		n[2] = (bits32)(m << 31);
	}
	/* r: root so far, c: the remainder, both 3 x 64 bits wide enough */
	bits64 rh = 0, rl = 0, ch = 0, cl = 0, cx = 0;
	for (int i = 0; i < 66; i++) {
		/* bring down two bits */
		int w = i * 2;
		unsigned d = w < 128 ? (n[w / 32] >> (30 - w % 32)) & 3 : 0;
		cx = cx << 2 | ch >> 62;
		ch = ch << 2 | cl >> 62;
		cl = cl << 2 | d;
		/* t = 4r + 1 */
		bits64 tx = rh >> 62, th = rh << 2 | rl >> 62, tl = rl << 2 | 1;
		int ge = cx > tx || (cx == tx && (ch > th || (ch == th && cl >= tl)));
		rh = rh << 1 | rl >> 63;
		rl <<= 1;
		if (ge) {
			bits64 nl = cl - tl, nh = ch - th - (cl < tl), nx = cx - tx - (ch < th || (ch == th && cl < tl));
			cl = nl;
			ch = nh;
			cx = nx;
			rl |= 1;
		}
	}
	/* rh:rl holds 66 bits: the integer bit at bit 65 */
	un r = { 0, e / 2, rh << 62 | rl >> 2, rl << 62 | ((cl | ch | cx) != 0) };
	norm(&r);
	return pack(r);
}

/* The remainder of the nearest quotient (IEEE: FREM) or, with trunc, of the quotient cut toward zero (FMOD); exact */
static floatx80 remainder_(floatx80 a, floatx80 b, int trunc)
{
	un x, y;
	int ka = unpack(a, &x), kb = unpack(b, &y);
	if (ka == NAN_ || kb == NAN_)
		return pick_nan(a, b);
	if (ka == INF || kb == ZERO)
		return default_nan();
	if (ka == ZERO || kb == INF)
		return canon(a);
	int d = x.e - y.e;
	if (d < -1)
		return canon(a);
	if (d == -1) {                                  /* |x| / |y| in [1/4, 1): the quotient 0 or 1 */
		if (trunc || x.hi <= y.hi)
			return canon(a);
		/* |x| - |y|, with x's sign turned */
		un r = { !x.s, y.e, 0, 0 };
		bits64 xl = x.hi << 63, xh = x.hi >> 1;   /* x at y's exponent */
		r.hi = y.hi - xh - (xl != 0);
		r.lo = -xl;
		norm(&r);
		int8_t p = floatx80_rounding_precision;
		floatx80_rounding_precision = 80;
		floatx80 v = pack(r);
		floatx80_rounding_precision = p;
		return v;
	}
	bits64 r = x.hi;
	unsigned q = 0;
	int carry = 0;
	for (int i = 0; i <= d; i++) {
		q <<= 1;
		if (carry || r >= y.hi) {
			r -= y.hi;
			q |= 1;
		}
		if (i < d) {
			carry = (int)(r >> 63);
			r <<= 1;
		}
	}
	/* r < y now; nearest: r > y/2, or r == y/2 with q odd, takes one more y */
	int s = x.s;
	if (!trunc && ((r >> 63) || r << 1 > y.hi || (r << 1 == y.hi && (q & 1)))) {
		r = y.hi - r;
		s = !s;
	}
	if (!r)
		return make(x.s, 0, 0);
	un u = { s, y.e, r, 0 };
	norm(&u);
	int8_t p = floatx80_rounding_precision;
	floatx80_rounding_precision = 80;
	floatx80 v = pack(u);
	floatx80_rounding_precision = p;
	return v;
}

floatx80 floatx80_rem(floatx80 a, floatx80 b) { return remainder_(a, b, 0); }
floatx80 floatx80_mod(floatx80 a, floatx80 b) { return remainder_(a, b, 1); }

/* Whole, as float_rounding_mode says: the bits below the point rounded away */
floatx80 floatx80_round_to_int(floatx80 a)
{
	un x;
	int k = unpack(a, &x);
	if (k == NAN_)
		return quiet(a);
	if (k != NUM || x.e >= 63)
		return canon(a);
	if (x.e < 0) {                                  /* below 1 */
		int up = 0;
		switch (float_rounding_mode) {
		case float_round_nearest_even: up = x.e == -1 && x.hi > TOP; break;
		case float_round_up: up = !x.s; break;
		case float_round_down: up = x.s; break;
		}
		raise(float_flag_inexact);
		return up ? make(x.s, BIAS, TOP) : make(x.s, 0, 0);
	}
	un r = x;
	round_to(&r, x.e + 1, 1 - BIAS, BIAS, float_rounding_mode);
	return make(r.s, r.e + BIAS, r.hi);
}

floatx80 int32_to_floatx80(int32_t i)
{
	if (!i)
		return make(0, 0, 0);
	un u = { i < 0, 63, i < 0 ? -(bits64)(int64_t)i : (bits64)i, 0 };
	norm(&u);
	return make(u.s, u.e + BIAS, u.hi);
}

/* An IEEE single or double: s, its exponent field (w bits), its fraction (f bits) */
static floatx80 from_ieee(int s, int ex, bits64 frac, int w, int f)
{
	int max = (1 << w) - 1, bias = max >> 1;
	if (ex == max) {
		if (!frac)
			return make(s, 0x7FFF, TOP);
		floatx80 n = make(s, 0x7FFF, TOP | frac << (63 - f));
		return quiet(n);
	}
	if (!ex && !frac)
		return make(s, 0, 0);
	un u = { s, ex ? ex - bias : 1 - bias, (ex ? TOP : 0) | frac << (63 - f), 0 };
	norm(&u);
	return make(s, u.e + BIAS, u.hi);
}
floatx80 float32_to_floatx80(float32 v)
{
	return from_ieee(v >> 31, (v >> 23) & 0xFF, v & 0x7FFFFF, 8, 23);
}
floatx80 float64_to_floatx80(float64 v)
{
	return from_ieee((int)(v >> 63), (int)(v >> 52) & 0x7FF, v & ((1ull << 52) - 1), 11, 52);
}

/* To an IEEE single or double, rounded as float_rounding_mode says */
static bits64 to_ieee(floatx80 a, int w, int f)
{
	un x;
	int k = unpack(a, &x), max = (1 << w) - 1, bias = max >> 1;
	bits64 s = (bits64)x.s << (w + f);
	if (k == NAN_) {
		a = quiet(a);
		return s | (bits64)max << f | (a.low << 1 >> (64 - f)) | 1ull << (f - 1);
	}
	if (k == INF)
		return s | (bits64)max << f;
	if (k == ZERO)
		return s;
	if (round_to(&x, f + 1, 1 - bias, bias, float_rounding_mode) == INF)
		return s | (bits64)max << f;
	if (!(x.hi & TOP))                              /* a denormal */
		return s | x.hi >> (63 - f);
	return s | (bits64)(x.e + bias) << f | (x.hi << 1 >> (64 - f));
}
float32 floatx80_to_float32(floatx80 a) { return (float32)to_ieee(a, 8, 23); }
float64 floatx80_to_float64(floatx80 a) { return to_ieee(a, 11, 52); }

static int32_t whole(floatx80 a, int mode)
{
	un x;
	int k = unpack(a, &x);
	if (k == NAN_ || k == INF) {
		raise(float_flag_invalid);
		return k == NAN_ || !x.s ? INT32_MAX : INT32_MIN;
	}
	if (k == ZERO)
		return 0;
	int8_t m = float_rounding_mode, f = float_exception_flags;
	float_rounding_mode = (int8_t)mode;
	floatx80 r = floatx80_round_to_int(a);
	float_rounding_mode = m;
	if (unpack(r, &x) == ZERO)
		return 0;
	if (x.e > 31 || (x.e == 31 && (!x.s || x.hi != TOP))) {
		float_exception_flags = f;              /* invalid alone */
		raise(float_flag_invalid);
		return x.s ? INT32_MIN : INT32_MAX;
	}
	bits64 v = x.hi >> (63 - x.e);
	return x.s ? (int32_t)-(int64_t)v : (int32_t)v;
}
int32_t floatx80_to_int32(floatx80 a) { return whole(a, float_rounding_mode); }
int32_t floatx80_to_int32_round_to_zero(floatx80 a) { return whole(a, float_round_to_zero); }
