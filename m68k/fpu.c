/*
 * The 68882's functions that Musashi lacks or does in less than the 68882's
 * precision, on the x87 (M68K_FPU_EXTRA, called for every FPU operation).
 * Both chips have the same 80-bit format, so results keep all their bits.
 */
#include <string.h>
#include "m68kcpu.h"

typedef long double ld;

static ld get(const floatx80 *f)
{
	ld x = 0;
	memcpy(&x, &f->low, 8);
	memcpy((char *)&x + 8, &f->high, 2);
	return x;
}
static void put(floatx80 *f, ld x)
{
	memcpy(&f->low, &x, 8);
	memcpy(&f->high, (char *)&x + 8, 2);
}

/* mode: the 68k's rounding, FPCR bits 5-4: nearest, zero, down, up */
static ld rint_mode(ld x, unsigned mode)
{
	static const unsigned short rc[4] = { 0x0000, 0x0C00, 0x0400, 0x0800 };
	unsigned short old, new;
	__asm__ volatile("fnstcw %0" : "=m"(old));
	new = (unsigned short)((old & ~0x0C00) | rc[mode & 3]);
	__asm__ volatile("fldcw %0" : : "m"(new));
	__asm__ volatile("frndint" : "+t"(x));
	__asm__ volatile("fldcw %0" : : "m"(old));
	return x;
}

static ld ylog2(ld y, ld x)     /* y * log2(x) */
{
	ld r;
	__asm__("fyl2x" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
	return r;
}
static ld ylog2p1(ld y, ld x)   /* y * log2(1 + x), |x| < 0.29 */
{
	ld r;
	__asm__("fyl2xp1" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
	return r;
}
static ld scale(ld x, ld n)     /* x * 2^n */
{
	__asm__("fscale" : "+t"(x) : "u"(n));
	return x;
}
static ld patan(ld y, ld x)     /* atan2(y, x) */
{
	ld r;
	__asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
	return r;
}
static ld root(ld x) { __asm__("fsqrt" : "+t"(x)); return x; }

static ld exp2m1(ld x)          /* 2^x - 1 */
{
	if (x > 16500) return x * 1e4000L * 1e4000L;            /* infinity (or NaN) */
	if (x < -16500) return -1;
	ld n = rint_mode(x, 0), f = x - n;
	__asm__("f2xm1" : "+t"(f));
	if (n == 0)
		return f;
	return scale(f + 1, n) - 1;
}
static ld exp2l_(ld x)
{
	if (x > 16500) return x * 1e4000L * 1e4000L;
	if (x < -16500) return 0;
	ld n = rint_mode(x, 0), f = x - n;
	__asm__("f2xm1" : "+t"(f));
	return scale(f + 1, n);
}

#define LOG2E  1.44269504088896340735992468100189214L
#define LOG210 3.32192809488736234787031942948939018L
#define LN2    0.693147180559945309417232121458176568L
#define LOG102 0.301029995663981195213738894724493027L

static ld lnp1(ld x) { return x > -0.29L && x < 0.29L ? ylog2p1(LN2, x) : ylog2(LN2, 1 + x); }

int m68k_fpu_extra(unsigned op, floatx80 *dst, const floatx80 *src, unsigned fpcr);
int m68k_fpu_extra(unsigned op, floatx80 *dst, const floatx80 *src, unsigned fpcr)
{
	ld x = get(src), r;
	int special = (src->high & 0x7FFF) == 0x7FFF;   /* infinity or NaN */

	switch (op) {
	case 0x01: r = rint_mode(x, fpcr >> 4); break;                  /* FINT */
	case 0x03: r = rint_mode(x, 1); break;                          /* FINTRZ */
	case 0x02: r = exp2m1(x * LOG2E); r = special ? x : (r + r / (r + 1)) / 2; break;       /* FSINH */
	case 0x06: r = lnp1(x); break;                                  /* FLOGNP1 */
	case 0x08: r = exp2m1(x * LOG2E); break;                        /* FETOXM1 */
	case 0x09:                                                      /* FTANH */
		if (x > 40) r = 1;
		else if (x < -40) r = -1;
		else { r = exp2m1(2 * x * LOG2E); r = r / (r + 2); }
		break;
	case 0x0A: r = patan(x, 1); break;                              /* FATAN */
	case 0x0C: r = patan(x, root((1 - x) * (1 + x))); break;        /* FASIN */
	case 0x1C: r = patan(root((1 - x) * (1 + x)), x); break;        /* FACOS */
	case 0x0D: r = lnp1(2 * x / (1 - x)) / 2; break;                /* FATANH */
	case 0x0E: r = x; __asm__("fsin" : "+t"(r)); break;             /* FSIN */
	case 0x1D: r = x; __asm__("fcos" : "+t"(r)); break;             /* FCOS */
	case 0x0F: {                                                    /* FTAN */
		ld one;
		__asm__("fptan" : "=t"(one), "=u"(r) : "0"(x));
		break;
	}
	case 0x10: r = exp2l_(x * LOG2E); break;                        /* FETOX */
	case 0x11: r = exp2l_(x); break;                                /* FTWOTOX */
	case 0x12: r = exp2l_(x * LOG210); break;                       /* FTENTOX */
	case 0x14: r = ylog2(LN2, x); break;                            /* FLOGN */
	case 0x15: r = ylog2(LOG102, x); break;                         /* FLOG10 */
	case 0x16: r = ylog2(1, x); break;                              /* FLOG2 */
	case 0x19: r = exp2l_((x < 0 ? -x : x) * LOG2E); r = (r + 1 / r) / 2; break;            /* FCOSH */
	case 0x1E:                                                      /* FGETEXP */
	case 0x1F: {                                                    /* FGETMAN */
		ld e, m;
		if (special || x == 0) { r = x; break; }
		__asm__("fxtract" : "=t"(m), "=u"(e) : "0"(x));
		r = op == 0x1E ? e : m;
		break;
	}
	case 0x21:                                                      /* FMOD: quotient cut */
	case 0x25: {                                                    /* FREM: to nearest */
		unsigned short sw;
		r = get(dst);
		do {
			if (op == 0x21)
				__asm__ volatile("fprem; fnstsw %1" : "+t"(r), "=a"(sw) : "u"(x));
			else
				__asm__ volatile("fprem1; fnstsw %1" : "+t"(r), "=a"(sw) : "u"(x));
		} while (sw & 0x0400);
		break;
	}
	case 0x26: r = scale(get(dst), rint_mode(x, 1)); break;         /* FSCALE */
	default:
		return 0;
	}
	put(dst, r);
	return 1;
}
