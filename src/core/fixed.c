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
