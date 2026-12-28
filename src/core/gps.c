#include <stdlib.h>
#include <string.h>

#include "core/gps.h"

#define COM_LOW   118000                /* kHz */
#define COM_HIGH  136975
#define COM_STEP  25
#define VLOC_LOW  10800                 /* 10 kHz */
#define VLOC_HIGH 11795
#define VLOC_STEP 5

const int16_t gps_range[GPS_RANGES] = { 5, 10, 20, 50, 100, 200, 350, 600 };

int gps_places(const scene_t *s)
{
	return (int)(s->airports + s->stations);
}

int gps_place(const scene_t *s, int n, place_t *out)
{
	const station_t *b;

	if (n < 0 || n >= gps_places(s))
		return 0;
	if ((uint32_t)n < s->airports) {
		const airport_t *a = &s->airport[n];

		out->kind = 0;
		out->ident = a->ident;
		out->pos = a->pos;
		out->frequency = 0;
		return 1;
	}
	b = &s->station[(uint32_t)n - s->airports];
	out->kind = (int)b->kind;
	out->ident = b->ident;
	out->pos = b->pos;
	out->frequency = b->frequency;
	return b->kind != NAV_ILS;
}

/* Straight down on the map: heights do not count. */
static int32_t away(const vec3 *a, const vec3 *b)
{
	vec3 level = *a;

	level.z = b->z;
	return nav_distance(&level, b);
}

int gps_nearest(const scene_t *s, const vec3 *pos, int rank)
{
	int32_t last = -1;
	int last_n = -1, all = gps_places(s);

	for (;;) {                      /* each time the next one after the last */
		int32_t least = INT32_MAX;
		int n, best = -1;

		for (n = 0; n < all; n++) {
			place_t p;
			int32_t d;

			if (!gps_place(s, n, &p))
				continue;
			d = away(pos, &p.pos);
			if ((d > last || (d == last && n > last_n)) && d < least) {
				least = d;
				best = n;
			}
		}
		if (best < 0 || !rank--)
			return best;
		last = least;
		last_n = best;
	}
}

const airport_t *gps_airport(const scene_t *s, const vec3 *pos)
{
	const airport_t *best = NULL;
	int32_t least = INT32_MAX;
	uint32_t i;

	for (i = 0; i < s->airports; i++) {
		int32_t d = away(pos, &s->airport[i].pos);

		if (s->airport[i].channels && d < least) {
			least = d;
			best = &s->airport[i];
		}
	}
	return best;
}

int gps_line(const scene_t *s, const airport_t *a, int n, line_t *out)
{
	uint32_t i;

	if (!a || n < 0)
		return 0;
	if (n < a->channels) {
		out->name = s->channel[a->channel + n].name;
		out->frequency = s->channel[a->channel + n].khz;
		out->vloc = 0;
		return 1;
	}
	n -= (int)a->channels;
	for (i = 0; i < s->stations; i++) {
		const station_t *b = &s->station[i];

		if (b->kind == NAV_ILS && !strncmp(b->airport, a->ident, 4) && !n--) {
			out->name = b->runway;
			out->frequency = b->frequency;
			out->vloc = 1;
			return 1;
		}
	}
	return 0;
}

void gps_open(gps_t *g, const scene_t *s, const vec3 *pos)
{
	const airport_t *a = gps_airport(s, pos);
	line_t l;
	int n;

	memset(g, 0, sizeof *g);
	g->com = g->com_next = COM_LOW;
	g->vloc = g->vloc_next = VLOC_LOW;
	g->target = -1;
	g->page = GPS_MAP;
	g->range = 3;
	g->tune_vloc = 1;
	/* the airport's own frequencies to begin with */
	for (n = 0; gps_line(s, a, n, &l); n++)
		if (l.vloc)
			g->vloc = l.frequency;
		else if (n == 0)
			g->com_next = l.frequency;
		else if (n == 1)
			g->com = l.frequency;
	for (n = 0; n < (int)s->stations; n++)
		if (s->station[n].kind == NAV_VOR) {
			g->vloc_next = s->station[n].frequency;
			break;
		}
}

/* Round and round, as on the real thing: the fine part never carries into the MHz. */
static void tune(int32_t *f, int32_t mhz, int32_t low, int32_t high, int32_t step, int coarse, int up)
{
	int32_t whole = *f / mhz, part = *f % mhz;

	if (coarse) {
		whole += up ? 1 : -1;
		if (whole > high / mhz)
			whole = low / mhz;
		else if (whole < low / mhz)
			whole = high / mhz;
	} else {
		part += up ? step : -step;
		if (part >= mhz)
			part = 0;
		else if (part < 0)
			part = mhz - step;
	}
	*f = whole * mhz + part;
}

static void swap(int32_t *a, int32_t *b)
{
	int32_t t = *a;

	*a = *b;
	*b = t;
}

static void standby(gps_t *g, int vloc, int32_t frequency)
{
	g->tune_vloc = vloc;
	*(vloc ? &g->vloc_next : &g->com_next) = frequency;
}

void gps_turn(gps_t *g, knob k, const scene_t *s, const vec3 *pos)
{
	const station_t *b;
	place_t p;
	line_t l;
	int n;

	switch (k) {
	case KNOB_MHZ_DOWN: case KNOB_MHZ_UP: case KNOB_KHZ_DOWN: case KNOB_KHZ_UP:
		if (g->tune_vloc)
			tune(&g->vloc_next, 100, VLOC_LOW, VLOC_HIGH, VLOC_STEP, k <= KNOB_MHZ_UP, k & 1);
		else
			tune(&g->com_next, 1000, COM_LOW, COM_HIGH, COM_STEP, k <= KNOB_MHZ_UP, k & 1);
		break;
	case KNOB_RADIO:
		g->tune_vloc = !g->tune_vloc;
		break;
	case KNOB_SWAP:
		if (g->tune_vloc)
			swap(&g->vloc, &g->vloc_next);
		else
			swap(&g->com, &g->com_next);
		break;
	case KNOB_PAGE_DOWN: case KNOB_PAGE_UP:
		g->page = (g->page + (k == KNOB_PAGE_UP ? 1 : GPS_PAGES - 1)) % GPS_PAGES;
		g->line = 0;
		break;
	case KNOB_LESS: case KNOB_MORE:
		n = k == KNOB_MORE ? 1 : -1;
		if (g->page == GPS_MAP) {
			if (g->range + n >= 0 && g->range + n < GPS_RANGES)
				g->range += n;
		} else if (g->page == GPS_NEAREST) {
			if (g->line + n >= 0 && gps_nearest(s, pos, g->line + n) >= 0)
				g->line += n;
		} else if (g->page == GPS_RADIO) {
			if (gps_line(s, gps_airport(s, pos), g->line + n, &l))
				g->line += n;
		}
		break;
	case KNOB_ENTER:
		if (g->page == GPS_NEAREST) {
			if (gps_place(s, gps_nearest(s, pos, g->line), &p) && p.kind == NAV_VOR)
				standby(g, 1, p.frequency);
		} else if (g->page == GPS_RADIO && gps_line(s, gps_airport(s, pos), g->line, &l))
			standby(g, l.vloc, l.frequency);
		break;
	case KNOB_DIRECT:
		if (g->page != GPS_NEAREST) {   /* first choose where */
			g->page = GPS_NEAREST;
			g->line = 0;
			break;
		}
		n = gps_nearest(s, pos, g->line);
		if (n >= 0) {
			g->target = n;
			g->from = *pos;
			g->use_gps = 1;
			g->page = GPS_NAV;
		}
		break;
	case KNOB_SOURCE:
		g->use_gps = !g->use_gps;
		break;
	case KNOB_COURSE:
		b = nav_tuned(s, g->vloc, pos, 0);
		if (b)
			g->course = nav_bearing(pos, &b->pos);
		break;
	}
}

/* The course from where it began to the target. */
static void read_course(nav_reading *out, const gps_t *g, const scene_t *s, const vec3 *pos)
{
	place_t p;
	int32_t dx, dy, right, metres, full;

	memset(out, 0, sizeof *out);
	out->miles10 = -1;
	if (!gps_place(s, g->target, &p))
		return;
	out->kind = NAV_GPS;
	out->received = 1;
	memcpy(out->name, p.ident, 4);
	out->course = nav_bearing(&g->from, &p.pos);
	out->bearing = nav_bearing(pos, &p.pos);
	metres = away(pos, &p.pos);
	out->miles10 = nav_miles10(metres);
	out->from = labs((int16_t)(out->bearing - out->course)) > 0x4000;
	dx = (pos->x - p.pos.x) >> 8;
	dy = (pos->y - p.pos.y) >> 8;
	right = fx_mul14(dx, fx_cos(out->course)) - fx_mul14(dy, fx_sin(out->course));
	/* the needle's travel is 5 miles, and 1 within 30 of the target */
	full = metres > 30 * 1852 ? 5 * 1852 : 1852;
	right = right > full ? full : right < -full ? -full : right;
	out->needle = (int)(-right * NAV_FULL / full);
}

void gps_read(nav_reading *out, const gps_t *g, const scene_t *s, const vec3 *pos, angle_t heading)
{
	if (g->use_gps)
		read_course(out, g, s, pos);
	else
		nav_read(out, s, g->vloc, g->course, pos, heading);
}
