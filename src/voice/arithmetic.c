/* The arithmetic of Flite in whole numbers: it runs without an FPU and without the maths libraries of Workbench, which take
 * thousands of cycles for a sum. It rounds to nearest, like an FPU; what is too small for a normal number becomes 0, and
 * there are no NaNs. No 64-bit multiply or divide, which the 68060 has not got. tests/test_voice.c tries it against an FPU. */
#include <stdint.h>

#ifdef FP_TEST
#define NAME(n) fp_##n
#else
#define NAME(n) __##n
#endif
typedef union { float f; uint32_t u; } single;
typedef union { double d; uint64_t u; } dbl;

/* ---- single: 1 sign, 8 exponent, 23 */
/* m: the number with its first bit at 30, so that 7 bits are to be rounded off */
static inline float pack(uint32_t sign, int e, uint32_t m)
{
	single r;

	m = (m + 0x40) & ~(uint32_t)((m & 0x7f) == 0x40 ? 0xff : 0x7f);
	if (m >> 31) {
		m >>= 1;
		e++;
	}
	r.u = e <= 0 ? sign : e >= 255 ? sign | 0x7f800000 : sign | ((uint32_t)e << 23) | ((m >> 7) & 0x7fffff);
	return r.f;
}

static inline float add(uint32_t a, uint32_t b)
{
	single r;
	uint32_t m, n, t;
	int e, d;

	if ((a & 0x7fffffff) < (b & 0x7fffffff)) {
		t = a;
		a = b;
		b = t;
	}
	e = a >> 23 & 255;
	d = e - (int)(b >> 23 & 255);
	if (!(b >> 23 & 255) || d > 26) {
		r.u = a >> 23 & 255 ? a : a & b & 0x80000000;
		return r.f;
	}
	m = ((a & 0x7fffff) | 0x800000) << 7;
	n = ((b & 0x7fffff) | 0x800000) << 7;
	if (d) {
		t = n & (((uint32_t)1 << d) - 1);
		n = n >> d | (t != 0);
	}
	if ((int32_t)(a ^ b) >= 0) {
		m += n;
		if (m >> 31) {
			m = m >> 1 | (m & 1);
			e++;
		}
	} else {
		m -= n;
		if (!m)
			return 0;
		while (!(m >> 30)) {
			m <<= 1;
			e--;
		}
	}
	return pack(a & 0x80000000, e, m);
}

float NAME(addsf3)(float x, float y)
{
	const single a = { x }, b = { y };

	return add(a.u, b.u);
}

float NAME(subsf3)(float x, float y)
{
	const single a = { x }, b = { y };

	return add(a.u, b.u ^ 0x80000000);
}

float NAME(mulsf3)(float x, float y)
{
	const single a = { x }, b = { y };
	const uint32_t sign = (a.u ^ b.u) & 0x80000000;
	int e = (int)(a.u >> 23 & 255) + (int)(b.u >> 23 & 255) - 127;
	uint32_t m, n, ah, al, bh, bl, mid, low, high;
	single zero;

	zero.u = sign;
	if (!(a.u >> 23 & 255) || !(b.u >> 23 & 255))
		return zero.f;
	m = ((a.u & 0x7fffff) | 0x800000) << 8;
	n = ((b.u & 0x7fffff) | 0x800000) << 7;
	ah = m >> 16;
	al = m & 0xffff;
	bh = n >> 16;
	bl = n & 0xffff;
	low = al * bl;
	mid = ah * bl + (low >> 16);
	high = ah * bh + (mid >> 16);
	mid = (mid & 0xffff) + al * bh;
	high += mid >> 16;
	high |= ((mid & 0xffff) | (low & 0xffff)) != 0;
	/* the first bit is at 30 or 29 */
	if (high >> 30)
		e++;
	else
		high <<= 1;
	return pack(sign, e, high);
}

float NAME(divsf3)(float x, float y)
{
	const single a = { x }, b = { y };
	const uint32_t sign = (a.u ^ b.u) & 0x80000000;
	int e = (int)(a.u >> 23 & 255) - (int)(b.u >> 23 & 255) + 127, i;
	uint32_t m = (a.u & 0x7fffff) | 0x800000, n = (b.u & 0x7fffff) | 0x800000, q = 0;
	single r;

	r.u = sign;
	if (!(a.u >> 23 & 255))
		return r.f;
	if (!(b.u >> 23 & 255)) {
		r.u |= 0x7f800000;
		return r.f;
	}
	if (m < n) {
		m <<= 1;
		e--;
	}
	for (i = 0; i < 26; i++) {
		q <<= 1;
		if (m >= n) {
			m -= n;
			q |= 1;
		}
		m <<= 1;
	}
	return pack(sign, e, q << 5 | (m != 0));
}

/* -1, 0 or 1 */
static inline int order(uint32_t a, uint32_t b)
{
	if (!((a | b) & 0x7fffffff))
		return 0;
	if ((int32_t)a < 0 && (int32_t)b < 0)
		return a == b ? 0 : a > b ? -1 : 1;
	return (int32_t)a == (int32_t)b ? 0 : (int32_t)a < (int32_t)b ? -1 : 1;
}
#define COMPARE(n) int NAME(n##sf2)(float x, float y) { const single a = { x }, b = { y }; return order(a.u, b.u); } \
	int NAME(n##df2)(double x, double y) { const dbl a = { x }, b = { y }; return order64(a.u, b.u); }
static inline int order64(uint64_t a, uint64_t b)
{
	if (!((a | b) << 1))
		return 0;
	if ((int64_t)a < 0 && (int64_t)b < 0)
		return a == b ? 0 : a > b ? -1 : 1;
	return a == b ? 0 : (int64_t)a < (int64_t)b ? -1 : 1;
}
COMPARE(eq) COMPARE(ne) COMPARE(lt) COMPARE(le) COMPARE(gt) COMPARE(ge) COMPARE(cmp)

/* ---- double: 1, 11, 52. m has its first bit at 62: 10 to be rounded off */
#define TOP ((uint64_t)1 << 63)
#define ONE ((uint64_t)1 << 52)
static double pack64(uint64_t sign, int e, uint64_t m)
{
	dbl r;

	m = (m + 0x200) & ~(uint64_t)(((uint32_t)m & 0x3ff) == 0x200 ? 0x7ff : 0x3ff);
	if (m >> 63) {
		m >>= 1;
		e++;
	}
	r.u = e <= 0 ? sign : e >= 2047 ? sign | (uint64_t)2047 << 52 : sign | (uint64_t)e << 52 | (m >> 10 & (ONE - 1));
	return r.d;
}

static double add64(uint64_t a, uint64_t b)
{
	dbl r;
	uint64_t m, n, t;
	int e, d;

	if (a << 1 < b << 1) {
		t = a;
		a = b;
		b = t;
	}
	e = (int)(a >> 52) & 2047;
	d = e - ((int)(b >> 52) & 2047);
	if (!((int)(b >> 52) & 2047) || d > 55) {
		r.u = e ? a : a & b & TOP;
		return r.d;
	}
	m = ((a & (ONE - 1)) | ONE) << 10;
	n = ((b & (ONE - 1)) | ONE) << 10;
	if (d) {
		t = n & (((uint64_t)1 << d) - 1);
		n = n >> d | (t != 0);
	}
	if ((int64_t)(a ^ b) >= 0) {
		m += n;
		if (m >> 63) {
			m = m >> 1 | (m & 1);
			e++;
		}
	} else {
		m -= n;
		if (!m)
			return 0;
		while (!(m >> 62)) {
			m <<= 1;
			e--;
		}
	}
	return pack64(a & TOP, e, m);
}

double NAME(adddf3)(double x, double y)
{
	const dbl a = { x }, b = { y };

	return add64(a.u, b.u);
}

double NAME(subdf3)(double x, double y)
{
	const dbl a = { x }, b = { y };

	return add64(a.u, b.u ^ TOP);
}

static uint64_t mul32(uint32_t a, uint32_t b)
{
	const uint32_t ah = a >> 16, al = a & 0xffff, bh = b >> 16, bl = b & 0xffff, low = al * bl;
	uint32_t mid = ah * bl + (low >> 16), high = ah * bh + (mid >> 16);

	mid = (mid & 0xffff) + al * bh;
	high += mid >> 16;
	return (uint64_t)high << 32 | (mid << 16 | (low & 0xffff));
}

double NAME(muldf3)(double x, double y)
{
	const dbl a = { x }, b = { y };
	const uint64_t sign = (a.u ^ b.u) & TOP;
	int e = ((int)(a.u >> 52) & 2047) + ((int)(b.u >> 52) & 2047) - 1023;
	uint64_t m, n, low, mid, high;
	dbl zero;

	zero.u = sign;
	if (!((int)(a.u >> 52) & 2047) || !((int)(b.u >> 52) & 2047))
		return zero.d;
	m = ((a.u & (ONE - 1)) | ONE) << 11;
	n = ((b.u & (ONE - 1)) | ONE) << 10;
	low = mul32((uint32_t)m, (uint32_t)n);
	mid = mul32((uint32_t)(m >> 32), (uint32_t)n) + (low >> 32);
	high = mul32((uint32_t)(m >> 32), (uint32_t)(n >> 32)) + (mid >> 32);
	mid = (mid & 0xffffffff) + mul32((uint32_t)m, (uint32_t)(n >> 32));
	high += mid >> 32;
	high |= ((uint32_t)mid | (uint32_t)low) != 0;
	if (high >> 62)
		e++;
	else
		high <<= 1;
	return pack64(sign, e, high);
}

double NAME(divdf3)(double x, double y)
{
	const dbl a = { x }, b = { y };
	const uint64_t sign = (a.u ^ b.u) & TOP;
	int e = ((int)(a.u >> 52) & 2047) - ((int)(b.u >> 52) & 2047) + 1023, i;
	uint64_t m = (a.u & (ONE - 1)) | ONE, n = (b.u & (ONE - 1)) | ONE, q = 0;
	dbl r;

	r.u = sign;
	if (!((int)(a.u >> 52) & 2047))
		return r.d;
	if (!((int)(b.u >> 52) & 2047)) {
		r.u |= (uint64_t)2047 << 52;
		return r.d;
	}
	if (m < n) {
		m <<= 1;
		e--;
	}
	for (i = 0; i < 55; i++) {
		q <<= 1;
		if (m >= n) {
			m -= n;
			q |= 1;
		}
		m <<= 1;
	}
	return pack64(sign, e, q << 8 | (m != 0));
}

double NAME(extendsfdf2)(float x)
{
	const single a = { x };
	dbl r;

	r.u = (uint64_t)(a.u & 0x80000000) << 32;
	if (a.u >> 23 & 255)
		r.u |= (uint64_t)((a.u >> 23 & 255) - 127 + 1023) << 52 | (uint64_t)(a.u & 0x7fffff) << 29;
	return r.d;
}

float NAME(truncdfsf2)(double x)
{
	const dbl a = { x };
	const uint64_t m = (a.u & (ONE - 1)) | ONE;
	const uint32_t sign = (uint32_t)(a.u >> 32) & 0x80000000;

	if (!((int)(a.u >> 52) & 2047)) {
		single z;

		z.u = sign;
		return z.f;
	}
	return pack(sign, ((int)(a.u >> 52) & 2047) - 1023 + 127, (uint32_t)(m >> 22) | ((uint32_t)m << 10 != 0));
}

double NAME(floatsidf)(int32_t i)
{
	uint32_t m = i < 0 ? -(uint32_t)i : (uint32_t)i;
	int e = 1023 + 31;
	dbl r;

	if (!m)
		return 0;
	while (!(m >> 31)) {
		m <<= 1;
		e--;
	}
	r.u = (i < 0 ? TOP : 0) | (uint64_t)e << 52 | (uint64_t)(m & 0x7fffffff) << 21;
	return r.d;
}

float NAME(floatsisf)(int32_t i)
{
	uint32_t m = i < 0 ? -(uint32_t)i : (uint32_t)i;
	int e = 127 + 30;

	if (!m)
		return 0;
	if (m >> 31) {
		m = m >> 1 | (m & 1);
		e++;
	}
	while (!(m >> 30)) {
		m <<= 1;
		e--;
	}
	return pack(i < 0 ? 0x80000000 : 0, e, m);
}

int32_t NAME(fixsfsi)(float x)
{
	const single a = { x };
	const int e = (int)(a.u >> 23 & 255) - 127;
	const uint32_t m = ((a.u & 0x7fffff) | 0x800000) << 8;

	if (e < 0)
		return 0;
	if (e > 30)
		return (int32_t)a.u < 0 ? INT32_MIN : INT32_MAX;
	return (int32_t)a.u < 0 ? -(int32_t)(m >> (31 - e)) : (int32_t)(m >> (31 - e));
}

int32_t NAME(fixdfsi)(double x)
{
	const dbl a = { x };
	const int e = ((int)(a.u >> 52) & 2047) - 1023;
	const uint32_t m = (uint32_t)(((a.u & (ONE - 1)) | ONE) >> 21);

	if (e < 0)
		return 0;
	if (e > 30)
		return (int64_t)a.u < 0 ? INT32_MIN : INT32_MAX;
	return (int64_t)a.u < 0 ? -(int32_t)(m >> (31 - e)) : (int32_t)(m >> (31 - e));
}
