#include <stdlib.h>

#include "core/wind.h"

#define KNOT WIND_KNOT
#define METRES(feet) ((feet) * 39 / 128)

const int16_t wind_feet[WIND_LAYERS] = { 0, 1000, 2000, 5000, 10000 };

/* A microburst, after Oseguera and Bowles: air comes down in the middle and spreads out at the
 * ground. By distance in quarters of its radius, and by height in steps of 50 m; Q14 of the
 * strongest outflow. */
#define BURST_RADIUS 900
static const int16_t out_by_radius[25] = {
	0, 6222, 11358, 14727, 16229, 16234, 15312, 13984, 12602,
	11338, 10250, 9331, 8557, 7765, 6844, 5844, 4814, 3802,
	2853, 2003, 1284, 716, 313, 76, 0
};
static const int16_t down_by_radius[25] = {
	16384, 15391, 12760, 9335, 6027, 3434, 1727, 766, 300,
	104, 32, 9, 2, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0
};
static const int16_t out_by_height[41] = {
	0, 14433, 16353, 15027, 13059, 11152, 9468, 8022, 6793,
	5751, 4868, 4121, 3488, 2953, 2499, 2116, 1791, 1516,
	1283, 1086, 919, 778, 659, 558, 472, 400, 338,
	286, 242, 205, 174, 147, 124, 105, 89, 75,
	64, 54, 46, 39, 33
};
static const int16_t down_by_height[41] = {
	0, 1572, 4337, 7089, 9536, 11641, 13432, 14951, 16238,
	17328, 18250, 19031, 19691, 20251, 20724, 21125, 21465, 21752,
	21995, 22201, 22375, 21396, 20382, 19340, 18274, 17188, 16087,
	14974, 13849, 12717, 11577, 10432, 9282, 8129, 6973, 5814,
	4654, 3492, 2329, 1165, 0
};

/* v in steps of `step`; past the end it is the last one, 0 */
static int32_t look_up(const int16_t *table, int n, int32_t v, int32_t step)
{
	const int32_t i = v / step;

	if (i >= n - 1)
		return 0;
	return table[i] + (table[i + 1] - table[i]) * (v - i * step) / step;
}

/* -16384..16384, different for each n and series */
static int32_t chance(uint32_t n, uint32_t series)
{
	n = (n + series * 7919) * 0x9e3779b1u;
	n = (n ^ n >> 15) * 0x85ebca77u;
	return (int32_t)((n ^ n >> 13) & 0x7fff) - 16384;
}

/* From one chance value to the next in 2^slow steps, smoothly. */
static int32_t wander(uint32_t steps, int slow, uint32_t series)
{
	const int32_t t = (int32_t)(steps & ((1u << slow) - 1)) << (14 - slow);
	const int32_t s = fx_mul14(fx_mul14(t, t), 3 * 16384 - 2 * t);
	const int32_t a = chance(steps >> slow, series), b = chance((steps >> slow) + 1, series);

	return a + fx_mul14(b - a, s);
}

static angle_t degrees(int d)
{
	return (angle_t)((int32_t)d * 65536 / 360);
}

void wind_set(wind_t *w, int layer, int from, int knots)
{
	static const uint8_t veer[WIND_LAYERS] = { 0, 20, 30, 35, 40 };
	static const uint8_t tenths[WIND_LAYERS] = { 10, 15, 18, 20, 25 };
	int i;

	w->at[layer].from = from;
	w->at[layer].knots = knots;
	w->at[layer].own = 1;
	for (i = 1; i < WIND_LAYERS && !layer; i++)
		if (!w->at[i].own) {
			w->at[i].from = (from + veer[i]) % 360;
			w->at[i].knots = (knots * tenths[i] + 5) / 10;
		}
}

static void layer_wind(const wind_t *w, int i, int32_t v[2])
{
	const angle_t a = degrees(w->at[i].from);

	v[0] = -fx_mul14(w->at[i].knots * KNOT, fx_sin(a));
	v[1] = -fx_mul14(w->at[i].knots * KNOT, fx_cos(a));
}

/* v towards `to` by part / whole */
static void blend(int32_t v[2], const int32_t to[2], int32_t part, int32_t whole)
{
	const int32_t t = part <= 0 ? 0 : part >= whole ? 16384 : part * 16384 / whole;

	v[0] += fx_mul14(to[0] - v[0], t);
	v[1] += fx_mul14(to[1] - v[1], t);
}

/* The steady wind. Its layers are over the sea, but the surface goes up with the hills. */
static void profile(const wind_t *w, int32_t metres, int32_t height, int32_t v[2])
{
	int32_t up[2], next[2];
	int i;

	layer_wind(w, 1, up);
	for (i = 2; i < WIND_LAYERS && metres > METRES((int32_t)wind_feet[i - 1]); i++) {
		layer_wind(w, i, next);
		blend(up, next, metres - METRES((int32_t)wind_feet[i - 1]), METRES((int32_t)wind_feet[i] - wind_feet[i - 1]));
	}
	layer_wind(w, 0, v);
	if (w->shear)                   /* all of the change in 30 m */
		blend(v, up, height - METRES((int32_t)w->shear) + 15, 30);
	else
		blend(v, up, height, METRES((int32_t)wind_feet[1]));
}

void wind_aloft(const wind_t *w, int32_t feet, int32_t v[2])
{
	profile(w, METRES(feet), METRES(feet), v);
}

static void microburst(const wind_t *w, const vec3 *pos, int32_t height, int32_t air[3])
{
	const int32_t x = (pos->x - w->where.x) >> 8, y = (pos->y - w->where.y) >> 8;
	int32_t away, out;

	if (labs(x) > 6 * BURST_RADIUS || labs(y) > 6 * BURST_RADIUS)
		return;
	away = (int32_t)fx_isqrt((uint32_t)(x * x + y * y));
	if (away) {
		out = fx_mul14(w->burst * KNOT, look_up(out_by_radius, 25, away, BURST_RADIUS / 4));
		out = fx_mul14(out, look_up(out_by_height, 41, height, 50));
		air[0] += fx_mul14(out, x * 16384 / away);
		air[1] += fx_mul14(out, y * 16384 / away);
	}
	air[2] -= fx_mul14(fx_mul14(w->burst * KNOT, look_up(down_by_radius, 25, away, BURST_RADIUS / 4)),
	                   look_up(down_by_height, 41, height, 50));
}

void wind_step(wind_t *w, const vec3 *pos, fix8 ground, int32_t air[3])
{
	int32_t height = (pos->z - ground) >> 8, v[2];

	w->steps++;
	if (height < 0)
		height = 0;
	profile(w, pos->z >> 8, height, v);
	air[0] = v[0];
	air[1] = v[1];
	air[2] = 0;
	if (w->gusts) {
		/* lulls and gusts of up to a third, swinging to the sides, and up and down off the ground */
		const int32_t along = (wander(w->steps, 8, 4) * 2 + wander(w->steps, 6, 5)) / 9;
		const int32_t across = (wander(w->steps, 8, 1) * 2 + wander(w->steps, 6, 2)) / 12;
		const int32_t most = (labs(v[0]) + labs(v[1])) / 9;

		air[0] += fx_mul14(v[0], along) + fx_mul14(v[1], across);
		air[1] += fx_mul14(v[1], along) - fx_mul14(v[0], across);
		air[2] = fx_mul14(most, wander(w->steps, 7, 3)) / 64 * (height > 64 ? 64 : height);
	}
	if (w->burst)
		microburst(w, pos, height, air);
}

void wind_on(const wind_t *w, angle_t heading, int *ahead, int *right)
{
	const angle_t off = (angle_t)(degrees(w->at[0].from) - heading);
	const int32_t knots = w->at[0].knots;

	*ahead = (int)((knots * fx_cos(off) + (fx_cos(off) < 0 ? -8192 : 8192)) / 16384);
	*right = (int)((knots * fx_sin(off) + (fx_sin(off) < 0 ? -8192 : 8192)) / 16384);
}
