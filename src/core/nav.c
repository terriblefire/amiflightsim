#include <stdlib.h>
#include <string.h>

#include "core/nav.h"

/* half the needle's travel, in units of angle: 2.5, 10 and 0.7 degrees */
#define LOCALIZER 455
#define VOR       1820
#define GLIDE     127

static int32_t map_turn, map_change;

void nav_set_map(int32_t turn, int32_t change)
{
	map_turn = turn;
	map_change = change;
}

angle_t nav_true(angle_t map, const vec3 *at)
{
	/* 8ths of a kilometre east: under 2^12 in any country, and the rest under 2^18 */
	return (angle_t)(map + ((at->x >> 8) / 125 * (map_turn + (at->y >> 8) / 1000 * map_change) >> 19));
}

int32_t nav_distance(const vec3 *a, const vec3 *b)
{
	int32_t x = (a->x - b->x) >> 8, y = (a->y - b->y) >> 8, z = (a->z - b->z) >> 8;
	int shift = 0;

	while (labs(x) > 0x7fff || labs(y) > 0x7fff || labs(z) > 0x7fff) {
		x /= 2;
		y /= 2;
		z /= 2;
		shift++;
	}
	return (int32_t)fx_isqrt((uint32_t)(x * x) + (uint32_t)(y * y) + (uint32_t)(z * z)) << shift;
}

static angle_t angle(int32_t y, int32_t x)
{
	return (angle_t)fx_mul14(fx_angle(y, x), 10430);        /* from Q14 radians */
}

angle_t nav_bearing(const vec3 *from, const vec3 *to)
{
	return angle(to->x - from->x, to->y - from->y);
}

/* Over the horizon there is no reception: 4.12 km times the roots of both heights. */
static int receives(const vec3 *pos, const vec3 *beacon, int32_t away, int32_t range)
{
	int32_t a = pos->z > 0 ? pos->z : 0, b = beacon->z > 0 ? beacon->z : 0;

	/* the root of 24.8 metres is 16 times that of metres */
	return away <= range && away <= (int32_t)(fx_isqrt((uint32_t)a) + fx_isqrt((uint32_t)b)) * 258 + 5000;
}

static int deflect(int32_t off, int32_t full)
{
	off = off * NAV_FULL / full;
	return (int)(off > NAV_FULL ? NAV_FULL : off < -NAV_FULL ? -NAV_FULL : off);
}

int32_t nav_miles10(int32_t metres)
{
	return (metres * 5 + 463) / 926;
}

int nav_receives(const vec3 *pos, const vec3 *beacon, int32_t range)
{
	return receives(pos, beacon, nav_distance(pos, beacon), range);
}

static int heard(const station_t *b, const vec3 *pos)
{
	if (!nav_receives(pos, &b->pos, b->range))
		return 0;
	/* an ILS has a beam */
	return b->kind != NAV_ILS || labs((int16_t)(nav_bearing(pos, &b->pos) - (angle_t)b->course)) <= (int32_t)DEG(35);
}

const station_t *nav_tuned(const scene_t *s, int32_t frequency, const vec3 *pos, angle_t heading)
{
	const station_t *best = NULL;
	int32_t least = INT32_MAX;
	uint32_t i;

	for (i = 0; i < s->stations; i++) {
		const station_t *b = &s->station[i];
		int32_t worse;

		if (b->kind == NAV_NDB || b->frequency != frequency)
			continue;
		worse = heard(b, pos) ? 0 : 0x8000 + nav_distance(pos, &b->pos);
		if (b->kind == NAV_ILS && !worse)
			worse = labs((int16_t)(heading - (angle_t)b->course));
		if (worse < least) {
			least = worse;
			best = b;
		}
	}
	return best;
}

void nav_read(nav_reading *out, const scene_t *s, int32_t frequency, angle_t course,
              const vec3 *pos, angle_t heading)
{
	const station_t *b = nav_tuned(s, frequency, pos, heading);
	int32_t off;

	memset(out, 0, sizeof *out);
	out->miles10 = -1;
	out->frequency = frequency;
	if (!b)
		return;
	out->kind = (int)b->kind;
	memcpy(out->name, b->kind == NAV_ILS ? b->runway : b->ident, 4);
	out->course = b->kind == NAV_ILS ? (angle_t)b->course : (angle_t)(course - nav_true(0, &b->pos));
	out->shown = nav_true(out->course, &b->pos);
	out->bearing = nav_bearing(pos, &b->pos);
	out->received = heard(b, pos);
	if (b->has_dme) {
		int32_t to_dme = nav_distance(pos, &b->dme_pos);

		if (receives(pos, &b->dme_pos, to_dme, b->range))
			out->miles10 = nav_miles10(to_dme);
	}
	off = (int16_t)(out->bearing - out->course);
	if (b->kind == NAV_VOR) {
		out->from = labs(off) > 0x4000;
		if (out->from)
			off = (int16_t)(0x8000 - off);
		out->needle = deflect(off, VOR);
	} else if (b->kind == NAV_ILS) {
		out->needle = deflect(off, LOCALIZER);
		if (out->received && b->glide) {
			vec3 level = *pos;
			int32_t ground;

			level.z = b->glide_pos.z;
			ground = nav_distance(&level, &b->glide_pos);
			/* it is there within 10 miles, 8 degrees either side of the centre line,
			 * until its antenna is behind */
			if (ground > 0 && ground < 18520 && labs(off) < (int32_t)DEG(8)
			    && abs((int16_t)(nav_bearing(pos, &b->glide_pos) - out->course)) < 0x4000) {
				out->has_glide = 1;
				out->glide = deflect(angle(b->glide, Q14_ONE)
				                     - (int16_t)angle(pos->z - b->glide_pos.z, ground * 256), GLIDE);
			}
		}
	}
}
