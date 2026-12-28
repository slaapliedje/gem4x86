/* See softfloat.h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "softfloat.h"

int8_t float_rounding_mode, float_exception_flags, floatx80_rounding_precision = 80;

typedef long double ld;
union reg { ld x; struct { bits64 low; bits16 high; } f; };

/* The 68882 takes a number whose top bit is clear, and an infinity whatever that bit is; the PC refuses both. */
static ld in(floatx80 a)
{
	union reg r;
	int e = a.high & 0x7FFF;
	if (e == 0x7FFF)
		a.low |= 1ull << 63;
	else if (!a.low)
		e = 0;
	else
		while (e > 0 && !(a.low >> 63)) {
			if (--e)
				a.low <<= 1;
		}
	r.f.low = a.low;
	r.f.high = (bits16)((a.high & 0x8000) | e);
	return r.x;
}
static floatx80 out(ld x)
{
	union reg r;
	floatx80 a;
	r.x = x;
	a.low = r.f.low;
	a.high = r.f.high;
	return a;
}

/* Around each operation: the rounding asked for, no traps; and what happened. */
static bits16 start(int mode)
{
	static const bits16 rc[4] = { 0, 0xC00, 0x400, 0x800 };
	bits16 old, cw;
	__asm__ volatile("fnstcw %0" : "=m"(old));
	cw = (bits16)(0x7F | rc[mode & 3] | (floatx80_rounding_precision == 32 ? 0 : floatx80_rounding_precision == 64 ? 0x200 : 0x300));
	__asm__ volatile("fnclex; fldcw %0" : : "m"(cw));
	return old;
}
static void stop(bits16 old)
{
	bits16 sw;
	__asm__ volatile("fnstsw %0; fnclex; fldcw %1" : "=m"(sw) : "m"(old));
	float_exception_flags |= (int8_t)(sw & 0x3D);           /* a small operand (2) is nothing to report */
}

#define TWO(name, insn) \
floatx80 name(floatx80 a, floatx80 b) \
{ \
	ld x = in(a), y = in(b); \
	bits16 old = start(float_rounding_mode); \
	__asm__ volatile(insn : "+t"(x) : "u"(y)); \
	stop(old); \
	return out(x); \
}
TWO(floatx80_add, "fadd %%st(1), %%st")
TWO(floatx80_sub, "fsub %%st(1), %%st")
TWO(floatx80_mul, "fmul %%st(1), %%st")
TWO(floatx80_div, "fdiv %%st(1), %%st")

/* The remainder of the nearest quotient, in as many steps as it takes */
floatx80 floatx80_rem(floatx80 a, floatx80 b)
{
	ld x = in(a), y = in(b);
	bits16 old = start(float_rounding_mode), sw;
	do
		__asm__ volatile("fprem1; fnstsw %1" : "+t"(x), "=a"(sw) : "u"(y));
	while (sw & 0x400);
	stop(old);
	return out(x);
}

#define ONE(name, insn) \
floatx80 name(floatx80 a) \
{ \
	ld x = in(a); \
	bits16 old = start(float_rounding_mode); \
	__asm__ volatile(insn : "+t"(x)); \
	stop(old); \
	return out(x); \
}
ONE(floatx80_sqrt, "fsqrt")
ONE(floatx80_round_to_int, "frndint")

floatx80 int32_to_floatx80(int32_t i)
{
	return out((ld)i);
}
floatx80 float32_to_floatx80(float32 f)
{
	ld x;
	bits16 old = start(0);
	__asm__ volatile("flds %1" : "=t"(x) : "m"(f));
	stop(old);
	return out(x);
}
floatx80 float64_to_floatx80(float64 f)
{
	ld x;
	bits16 old = start(0);
	__asm__ volatile("fldl %1" : "=t"(x) : "m"(f));
	stop(old);
	return out(x);
}
float32 floatx80_to_float32(floatx80 a)
{
	float32 f;
	ld x = in(a);
	bits16 old = start(float_rounding_mode);
	__asm__ volatile("fstps %0" : "=m"(f) : "t"(x) : "st");
	stop(old);
	return f;
}
float64 floatx80_to_float64(floatx80 a)
{
	float64 f;
	ld x = in(a);
	bits16 old = start(float_rounding_mode);
	__asm__ volatile("fstpl %0" : "=m"(f) : "t"(x) : "st");
	stop(old);
	return f;
}

static int32_t whole(floatx80 a, int mode)
{
	int64_t i;
	bits16 old, sw;
	ld x = in(a);
	if (floatx80_is_nan(a)) {
		float_exception_flags |= float_flag_invalid;
		return INT32_MAX;
	}
	old = start(mode);
	__asm__ volatile("fistpll %0; fnstsw %1" : "=m"(i), "=a"(sw) : "t"(x) : "st");
	if (sw & 1 || i != (int32_t)i) {                        /* too large: the largest there is */
		__asm__ volatile("fnclex; fldcw %0" : : "m"(old));
		float_exception_flags |= float_flag_invalid;
		return a.high & 0x8000 ? INT32_MIN : INT32_MAX;
	}
	stop(old);
	return (int32_t)i;
}
int32_t floatx80_to_int32(floatx80 a)
{
	return whole(a, float_rounding_mode);
}
int32_t floatx80_to_int32_round_to_zero(floatx80 a)
{
	return whole(a, float_round_to_zero);
}
