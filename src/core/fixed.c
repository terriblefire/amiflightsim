#include <stdlib.h>

#include "core/fixed.h"

int16_t fx_sin(angle_t a)
{
	uint16_t q = a & 0x7fff;        /* half a turn; the other half is its negative */
	int32_t i, v;

	if (q > 0x4000)
		q = 0x8000 - q;
	i = q >> 4;
	v = fx_sintab[i];
	if (q & 15)
		v += ((fx_sintab[i + 1] - v) * (q & 15) + 8) >> 4;
	return (int16_t)(a & 0x8000 ? -v : v);
}

uint32_t fx_isqrt(uint32_t v)
{
	uint32_t root = 0, bit = 1UL << 30;

	while (bit > v)
		bit >>= 2;
	while (bit) {
		if (v >= root + bit) {
			v -= root + bit;
			root = (root >> 1) + bit;
		} else
			root >>= 1;
		bit >>= 2;
	}
	return root;
}

/* Angle of (x, y) from the x axis, Q14 radians. Within 0.001. */
int32_t fx_angle(int32_t y, int32_t x)
{
	int32_t ax = labs(x), ay = labs(y), t, t2, a;

	if (!ax && !ay)
		return 0;
	t = fx_ratio15((uint32_t)(ax < ay ? ax : ay), (uint32_t)(ax < ay ? ay : ax)) >> 1;
	t2 = t * t >> 14;
	a = t * (16308 - (t2 * (4730 - (t2 * 1300 >> 14)) >> 14)) >> 14;
	if (ay > ax)
		a = 25736 - a;
	if (x < 0)
		a = 51472 - a;
	return y < 0 ? -a : a;
}
