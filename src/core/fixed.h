/* Fixed-point maths. Integer only, and no 64-bit products: the 68060 traps those.
 * Every build must give identical results, so all rounding is spelled out here.
 *
 *   fix8   24.8 metres (positions, camera space)
 *   Q14    2.14 (sines, matrix elements), 16384 = 1.0
 *   angle  65536 = a full turn
 */
#ifndef CORE_FIXED_H
#define CORE_FIXED_H

#include <stdint.h>

typedef int32_t fix8;
typedef uint16_t angle_t;

#define FIX8(m)  ((fix8)((m) * 256))
#define Q14_ONE  16384
#define DEG(d)   ((angle_t)((int32_t)(d) * 65536 / 360))

/* floor(a * b / 2^bits) for |b| <= 2^bits, without needing a 64-bit product */
static inline int32_t fx_mulshift(int32_t a, int32_t b, int bits)
{
	return (a >> bits) * b + (((a & ((1L << bits) - 1)) * b) >> bits);
}

static inline int32_t fx_mul14(int32_t a, int32_t b) { return fx_mulshift(a, b, 14); }

/* n / d without its fraction, for d > 0 and a result that fits: the short division, little
 * more than half the time of the long one */
static inline int16_t fx_div16(int32_t n, int16_t d)
{
#ifdef __m68k__
	__asm("divs.w %1,%0" : "+d"(n) : "dm"(d) : "cc");
	return (int16_t)n;
#else
	return (int16_t)(n / d);
#endif
}

/* num / den as a 0..32768 fraction, for 0 <= num <= den, den > 0 */
static inline int32_t fx_ratio15(uint32_t num, uint32_t den)
{
	if (den >= 0x10000) {
		int shift = 16 - __builtin_clz((unsigned)den);

		den >>= shift;
		num >>= shift;
	}
	return (int32_t)((num << 15) / den);
}

/* a + (b - a) * t, t from fx_ratio15 */
static inline int32_t fx_lerp15(int32_t a, int32_t b, int32_t t)
{
	return a + fx_mulshift(b - a, t, 15);
}

extern const int16_t fx_sintab[1025];

int16_t fx_sin(angle_t a);      /* Q14 */
static inline int16_t fx_cos(angle_t a) { return fx_sin((angle_t)(a + 0x4000)); }

int32_t fx_angle(int32_t y, int32_t x);         /* arctangent, Q14 radians, 0 along x */
uint32_t fx_isqrt(uint32_t v);  /* floor of the square root */

#endif
