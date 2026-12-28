/* What Musashi's 68882 asks of a floating-point package, done by the PC's own floating-point unit, whose 80-bit numbers
 * are the 68882's. Written for gem4x86 in the place of SoftFloat 2b, whose terms do not go with the GPL; the names are
 * those Musashi calls.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SOFTFLOAT_H
#define SOFTFLOAT_H
#include <stdint.h>

typedef int8_t int8;               /* (Musashi uses these three too) */
typedef int16_t int16;
typedef int32_t int32;
typedef int8_t flag;
typedef uint16_t bits16;
typedef uint32_t bits32;
typedef uint64_t bits64;
typedef int64_t sbits64;
typedef uint32_t float32;
typedef uint64_t float64;
typedef struct { bits16 high; bits64 low; } floatx80;

enum { float_round_nearest_even, float_round_to_zero, float_round_down, float_round_up };
enum { float_flag_invalid = 1, float_flag_denormal = 2, float_flag_divbyzero = 4, float_flag_overflow = 8,
       float_flag_underflow = 16, float_flag_inexact = 32 };              /* as the PC's status word has them */
extern int8_t float_rounding_mode, float_exception_flags, floatx80_rounding_precision;

floatx80 int32_to_floatx80(int32_t);
floatx80 float32_to_floatx80(float32);
floatx80 float64_to_floatx80(float64);
int32_t floatx80_to_int32(floatx80);
int32_t floatx80_to_int32_round_to_zero(floatx80);
float32 floatx80_to_float32(floatx80);
float64 floatx80_to_float64(floatx80);
floatx80 floatx80_round_to_int(floatx80);
floatx80 floatx80_add(floatx80, floatx80);
floatx80 floatx80_sub(floatx80, floatx80);
floatx80 floatx80_mul(floatx80, floatx80);
floatx80 floatx80_div(floatx80, floatx80);
floatx80 floatx80_rem(floatx80, floatx80);
floatx80 floatx80_sqrt(floatx80);

static inline flag floatx80_is_nan(floatx80 a)
{
	return (a.high & 0x7FFF) == 0x7FFF && a.low << 1;
}
#endif
