/* The arithmetic of the voice against an FPU, and the words that it is given. */
#define FP_TEST
#include "voice/arithmetic.c"
#define atof own_atof
double own_atof(const char *s);
#include "voice/number.c"
#undef atof
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/atc.h"
#include "core/speech.h"

static long bad;
static uint64_t seed = 88172645463325252ull;

static uint64_t rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return seed;
}

/* Of all sizes but the tiniest, more often near 1; sometimes 0, or with few bits. */
static float some_float(void)
{
	const uint64_t r = rnd();
	single a;

	a.u = ((uint32_t)rnd() & 0x807fffff) | (uint32_t)(r >> 60 & 1 ? 120 + r % 14 : 70 + r % 110) << 23;
	if (!(r >> 50 & 63))
		a.u &= 0x80000000;
	if (r >> 40 & 1)
		a.u &= 0xffff0000;
	return a.f;
}

static double some_double(void)
{
	const uint64_t r = rnd();
	dbl a;

	a.u = (rnd() & 0x800fffffffffffffull) | (r >> 60 & 1 ? 1016 + r % 14 : 800 + r % 440) << 52;
	if (!(r >> 50 & 63))
		a.u &= TOP;
	if (r >> 40 & 1)
		a.u &= 0xffffffff00000000ull;
	return a.d;
}

#define SAME(what, type, x, y) do { \
	const type p = (x), q = (y); \
	if (memcmp(&p, &q, sizeof p) && bad++ < 10) \
		printf("voice: %s gives %.17g, not %.17g, for %.17g and %.17g\n", what, (double)p, (double)q, (double)a, (double)b); \
} while (0)
#define SIGN(a, b) ((a) > (b) ? 1 : (a) < (b) ? -1 : 0)

static void arithmetic(void)
{
	long i;

	for (i = 0; i < 3000000; i++) {
		{
			const float a = some_float(), c = some_float(), b = i & 15 || a == 0 ? c : nextafterf(a, 0);

			SAME("addsf3", float, fp_addsf3(a, b), a + b);
			SAME("subsf3", float, fp_subsf3(a, b), a - b);
			SAME("mulsf3", float, fp_mulsf3(a, b), a * b);
			if (b != 0)
				SAME("divsf3", float, fp_divsf3(a, b), a / b);
			SAME("cmpsf2", int, fp_cmpsf2(a, b), SIGN(a, b));
			SAME("extendsfdf2", double, fp_extendsfdf2(a), (double)a);
			if (fabsf(a) < 2e9f)
				SAME("fixsfsi", int, fp_fixsfsi(a), (int)a);
		}
		{
			const double a = some_double(), c = some_double(), b = i & 15 || a == 0 ? c : nextafter(a, 0);
			const int32_t n = (int32_t)rnd() >> (rnd() & 31);

			SAME("adddf3", double, fp_adddf3(a, b), a + b);
			SAME("subdf3", double, fp_subdf3(a, b), a - b);
			SAME("muldf3", double, fp_muldf3(a, b), a * b);
			if (b != 0)
				SAME("divdf3", double, fp_divdf3(a, b), a / b);
			SAME("cmpdf2", int, fp_cmpdf2(a, b), SIGN(a, b));
			if (a == 0 || (fabs(a) < 1e37 && fabs(a) > 1e-37))
				SAME("truncdfsf2", float, fp_truncdfsf2(a), (float)a);
			if (fabs(a) < 2e9)
				SAME("fixdfsi", int, fp_fixdfsi(a), (int)a);
			SAME("floatsisf", float, fp_floatsisf(n), (float)n);
			SAME("floatsidf", double, fp_floatsidf(n), (double)n);
		}
	}
	for (i = 0; i < 300000; i++) {
		static const char *const how[] = { "%.6f", "%g", "%.9e" };
		const double v = (double)((int64_t)(rnd() % 2000001) - 1000000) / 1000 * (double)(rnd() % 1000), b = 0;
		char s[40];
		double a;

		snprintf(s, sizeof s, how[i % 3], v);
		a = strtod(s, NULL);
		SAME("atof", double, own_atof(s), a);
	}
}

static void words(void)
{
	static const char *const pairs[][2] = {
		{ "G-IG, RUNWAY 12, CLEARED TO LAND, WIND 140 DEGREES 8 KNOTS",
		  "golf india golf, runway one two, cleared to land, wind one four zero degrees eight knots" },
		{ "CONTACT PRESTWICK TOWER 118.155, SQUAWK 4520", "contact press twick tower one one eight decimal one five five, squawk four five two zero" },
		{ "NOT ABOVE 2000 FEET, QNH 1013", "not above two thousand feet, Q N H one zero one three" },
		{ "12500 FEET, 800 FEET, 3450 FEET", "one two thousand five hundred feet, eight hundred feet, three thousand four five zero feet" },
		{ "DIRECT TRN", "direct tango romeo november" },
		{ "RUNWAY 27L, G-AMIG", "runway two seven left, golf alpha mike india golf" },
		{ "12 O CLOCK, 1 MILE", "twelve oh clock, one mile" },
		{ "M25 JUNCTION 4", "mike two five junction four" },
		{ "TAKE-OFF CLEARANCE CANCELLED", "take off clearance cancelled" },
		{ "THIS IS GLASGOW INFORMATION ALFA. RUNWAY IN USE 05. SURFACE WIND CALM", "this is glaz go information alpha. runway in use zero five. surface wind calm" },
		{ "", "" },
	};
	char s[SPEECH_TEXT], line[ATC_TEXT];
	speech_t a, b;
	size_t i;

	for (i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
		speech_words(pairs[i][0], s, sizeof s);
		if (strcmp(s, pairs[i][1]) && ++bad)
			printf("voice: \"%s\" is read as \"%s\"\n", pairs[i][0], s);
	}
	/* there is room for the longest that can be said, and no harm if not */
	memset(line, '7', sizeof line - 1);
	line[sizeof line - 1] = 0;
	speech_words(line, s, sizeof s);
	if (strlen(s) != (sizeof line - 1) * 6 - 1 && ++bad)
		printf("voice: %zu letters for all sevens\n", strlen(s));
	speech_words(line, s, 20);
	if (strlen(s) >= 20 && ++bad)
		printf("voice: out of its room\n");
	speech_voice("PRESTWICK TOWER", 7, &a);
	speech_voice("PRESTWICK TOWER", 7, &b);
	if (memcmp(&a, &b, sizeof a) && ++bad)
		printf("voice: the same person has two voices\n");
	speech_voice("PRESTWICK TOWER", 8, &b);
	if (!memcmp(&a, &b, sizeof a) && ++bad)
		printf("voice: the same voice in another session\n");
}

int main(void)
{
	arithmetic();
	words();
	printf("voice: %s\n", bad ? "FAILED" : "passed");
	return bad != 0;
}
