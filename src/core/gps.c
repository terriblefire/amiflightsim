#include <stdlib.h>
#include <string.h>

#include "core/gps.h"

#define COM_LOW   118000                /* kHz */
#define COM_HIGH  136975
#define COM_STEP  5                     /* the names of channels 8.33 kHz apart */
#define VLOC_LOW  10800                 /* 10 kHz */
#define VLOC_HIGH 11795
#define VLOC_STEP 5

const int16_t gps_range[GPS_RANGES] = { 5, 10, 20, 50, 100, 200, 350, 600 };

int gps_under(const airspace_t *a, const vec3 *pos)
{
	const int32_t x = pos->x >> 13, y = pos->y >> 13;       /* 32 m: products of these fit for 1000 km */
	int32_t i, k;
	int in = 0;

	if (labs(pos->x - a->centre.x) > a->reach || labs(pos->y - a->centre.y) > a->reach)
		return 0;
	for (i = 0, k = a->corners - 1; i < a->corners; k = i++) {
		const int32_t x0 = (a->at[k].x >> 13) - x, y0 = (a->at[k].y >> 13) - y;
		const int32_t x1 = (a->at[i].x >> 13) - x, y1 = (a->at[i].y >> 13) - y;

		/* does this side cross the line from us to the east? */
		if ((y0 > 0) != (y1 > 0) && (x0 * (y1 - y0) - y0 * (x1 - x0) > 0) == (y1 > y0))
			in = !in;
	}
	return in;
}

int gps_drawn(const gps_t *g, const airspace_t *a)
{
	if (a->kind >= AIR_RESTRICTED)
		return g->less < 3;
	return g->less < 2 && (a->kind != AIR_ATZ || g->range <= 4) && (a->kind > AIR_RMZ || !g->less);
}

int gps_visuals_drawn(const gps_t *g)
{
	return g->range <= 4 && g->less < 2;
}

int gps_lanes_drawn(const gps_t *g)
{
	return g->range <= 3 && !g->less;
}

/* A step of the pointer. */
static fix8 pointer_step(const gps_t *g)
{
	return gps_range[g->range] * 1852L * 256 / 240;
}

vec3 gps_pointer(const gps_t *g, const vec3 *pos)
{
	const int32_t step = pointer_step(g);
	const int32_t right = g->right * step, ahead = g->ahead * step;
	vec3 p = *pos;

	p.x += fx_mul14(right, fx_cos(g->track)) + fx_mul14(ahead, fx_sin(g->track));
	p.y += fx_mul14(ahead, fx_cos(g->track)) - fx_mul14(right, fx_sin(g->track));
	return p;
}

int32_t gps_pointed(const gps_t *g, const scene_t *s, const vec3 *pos, int n)
{
	const vec3 p = gps_pointer(g, pos);
	uint32_t i;

	for (i = s->airspaces; i-- > 0; )       /* those on top first */
		if (gps_drawn(g, &s->airspace[i]) && gps_under(&s->airspace[i], &p) && !n--)
			return (int32_t)i;
	return -1;
}

int gps_pointed_visual(const gps_t *g, const scene_t *s, const vec3 *pos)
{
	const vec3 p = gps_pointer(g, pos);
	int32_t least = pointer_step(g) >> 8;   /* so near that one can always be pointed at */
	uint32_t i;
	int best = -1;

	for (i = 0; gps_visuals_drawn(g) && i < s->visuals; i++) {
		const vec3 at = { s->visual[i].at.x, s->visual[i].at.y, p.z };
		const int32_t d = nav_distance(&p, &at);

		if (d < least) {
			least = d;
			best = (int)i;
		}
	}
	return best;
}

#define MARGIN 200                      /* feet over and under it */
#define NEAR   (2 * 1852 / 32)

/* How it is with one airspace. Everything is in units of 32 m, seen along our track. */
static alert_t judge(const airspace_t *a, const flight_t *f)
{
	const int32_t feet = gps_feet(f->pos.z);
	const int32_t reach = flight_ground_knots(f) * 1852L / 6 / 32;  /* in 10 minutes */
	const angle_t track = flight_track(f);
	const int16_t s = fx_sin(track), c = fx_cos(track);
	const int32_t far = ((reach > NEAR ? reach : NEAR) + 2) << 13;
	alert_t out = { 0, AIR_CLEAR, 0 };
	int32_t r0 = 0, a0 = 0, first = reach + 1, i;
	int near = 0;

	if (feet > a->high + MARGIN || (feet < a->low - MARGIN && a->low_above != ABOVE_GROUND)
	    || labs(f->pos.x - a->centre.x) - far > a->reach || labs(f->pos.y - a->centre.y) - far > a->reach)
		return out;
	if (gps_under(a, &f->pos)) {
		out.status = feet <= a->high && (feet >= a->low || a->low_above == ABOVE_GROUND) ? AIR_INSIDE : AIR_NEAR;
		return out;
	}
	for (i = -1; i < a->corners; i++) {
		const vec2 *p = &a->at[i < 0 ? a->corners - 1 : i];
		const int32_t x = (p->x - f->pos.x) >> 13, y = (p->y - f->pos.y) >> 13;
		const int32_t r1 = fx_mul14(x, c) - fx_mul14(y, s), a1 = fx_mul14(x, s) + fx_mul14(y, c);

		if (i >= 0) {
			const int32_t dr = r1 - r0, da = a1 - a0;

			if ((r0 > 0) != (r1 > 0)) {     /* it crosses our track */
				const int32_t at = a0 - r0 * da / dr;

				if (at >= 0 && at < first)
					first = at;
			}
			if (!near && !((r0 > NEAR && r1 > NEAR) || (r0 < -NEAR && r1 < -NEAR) || (a0 > NEAR && a1 > NEAR) || (a0 < -NEAR && a1 < -NEAR))) {
				const int32_t length2 = dr * dr + da * da, along = -(r0 * dr + a0 * da);

				if (along <= 0)
					near = r0 * r0 + a0 * a0 < NEAR * NEAR;
				else if (along >= length2)
					near = r1 * r1 + a1 * a1 < NEAR * NEAR;
				else
					near = labs(r0 * a1 - r1 * a0) < NEAR * (int32_t)fx_isqrt((uint32_t)length2);
			}
		}
		r0 = r1;
		a0 = a1;
	}
	if (first <= reach && reach > 0) {
		out.status = near ? AIR_NEAR_AHEAD : AIR_AHEAD;
		out.seconds = first * 600 / reach;
	} else if (near)
		out.status = AIR_NEAR;
	return out;
}

static void watch_airspace(gps_t *g, const scene_t *s, const flight_t *f)
{
	const int32_t space = (int32_t)(g->checked % s->airspaces);
	alert_t now = judge(&s->airspace[space], f);
	int i, was = AIR_CLEAR;

	now.space = space;
	for (i = 0; i < g->alerts; i++)         /* take it out, and put it where it belongs now */
		if (g->alert[i].space == space) {
			was = g->alert[i].status;
			g->alerts--;
			memmove(&g->alert[i], &g->alert[i + 1], (size_t)(g->alerts - i) * sizeof *g->alert);
			break;
		}
	if (now.status) {
		for (i = g->alerts; i > 0 && (g->alert[i - 1].status > now.status
		                              || (g->alert[i - 1].status == now.status && g->alert[i - 1].seconds > now.seconds)); i--)
			;
		if (i < GPS_ALERTS) {
			if (g->alerts < GPS_ALERTS)
				g->alerts++;
			memmove(&g->alert[i + 1], &g->alert[i], (size_t)(g->alerts - 1 - i) * sizeof *g->alert);
			g->alert[i] = now;
			/* not for where we begin, nor on the ground */
			if (g->checked >= s->airspaces && !f->on_ground && (!was || (now.status == AIR_INSIDE && was != AIR_INSIDE)))
				g->message = 1;
		}
	}
	g->checked++;
}

int gps_places(const scene_t *s)
{
	return (int)(s->airports + s->stations);
}

int gps_place(const scene_t *s, int n, place_t *out)
{
	const station_t *b;

	if (n >= gps_places(s) && (uint32_t)(n - gps_places(s)) < s->visuals) {
		const visual_t *v = &s->visual[n - gps_places(s)];

		out->kind = GPS_VISUAL;
		out->ident = v->name;
		out->pos.x = v->at.x;
		out->pos.y = v->at.y;
		out->pos.z = 0;
		out->frequency = 0;
		return 1;
	}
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

const info_t *gps_information(const scene_t *s, const vec3 *pos)
{
	const int32_t feet = pos->z / 64 * 105 / 128;
	const info_t *under = NULL;
	uint32_t i;

	for (i = 0; i < s->infos; i++) {
		const info_t *p = &s->info[i];

		if (!gps_under(&p->area, pos))
			continue;
		if (feet >= p->area.low && feet < p->area.high)
			return p;
		if (!under)
			under = p;
	}
	return under;           /* there is none at that height: whoever is above or below */
}

int gps_line(const scene_t *s, const airport_t *a, const vec3 *pos, int n, line_t *out)
{
	const info_t *info;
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
	info = gps_information(s, pos);
	if (info && !n--) {
		out->name = info->area.control;
		out->frequency = info->area.khz;
		out->vloc = 0;
		return 1;
	}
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

/* Whom an aircraft on the ground calls first; NULL = there is nobody. Information is a recording where there is a tower. */
static const channel_t *first_call(const scene_t *s, const airport_t *a)
{
	static const char *const order[] = { "GROUND", "TOWER", "RADIO", "INFO", "APPROACH", "RADAR", "" };
	size_t k;
	int n;

	for (k = 0; a && k < sizeof order / sizeof *order; k++)
		for (n = 0; n < a->channels; n++)
			if (strstr(s->channel[a->channel + n].name, order[k]))
				return &s->channel[a->channel + n];
	return NULL;
}

void gps_open(gps_t *g, const scene_t *s, const vec3 *pos)
{
	const airport_t *a = gps_airport(s, pos);
	const channel_t *call = first_call(s, a);
	line_t l;
	int n;

	memset(g, 0, sizeof *g);
	g->com = g->com_next = COM_LOW;
	g->vloc = g->vloc_next = VLOC_LOW;
	g->target = g->proc = g->leg = g->stop = g->review = g->back.page = -1;
	g->page = GPS_MAP;
	g->range = 3;
	g->tune_vloc = 1;
	/* the airport's own frequencies to begin with; the first other one, usually its information, stands by */
	if (call)
		g->com = call->khz;
	for (n = 0; gps_line(s, a, pos, n, &l); n++)
		if (l.vloc)
			g->vloc = l.frequency;
		else if (l.frequency != g->com && g->com_next == COM_LOW)
			g->com_next = l.frequency;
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

int gps_next(const procedure_t *p, int leg)
{
	return leg < p->turn ? p->turn : leg + 1 < p->points ? leg + 1 : -1;
}

int gps_plan(const gps_t *g, const scene_t *s, int line)
{
	int leg = g->start;

	while (line-- > 0 && leg >= 0)
		leg = gps_next(&s->procedure[g->proc], leg);
	return leg;
}

int gps_on_final(const gps_t *g, const scene_t *s)
{
	const int land = g->leg >= 0 ? (int)s->procedure[g->proc].land : -1;

	return land > 0 && (g->leg == land || g->leg == land - 1);
}

uint32_t gps_group(const scene_t *s, int n)
{
	uint32_t i;

	for (i = 0; i < s->procedures; i++) {
		const procedure_t *p = &s->procedure[i];

		if ((!i || strncmp(p->airport, p[-1].airport, 4) || (p->kind != p[-1].kind && p->kind > PROC_GPS)) && !n--)
			break;
	}
	return i;
}

int32_t gps_feet(fix8 z)
{
	return (z / 64 * 105 / 128 + 5) / 10 * 10;
}

int gps_goal(const gps_t *g, const scene_t *s, place_t *out)
{
	const waypoint_t *w;

	if (g->leg < 0 && g->stop >= 0) {
		out->kind = GPS_FIX;
		out->ident = g->fix[g->stop].name;
		out->pos.x = g->fix[g->stop].at.x;
		out->pos.y = g->fix[g->stop].at.y;
		out->pos.z = 0;
		out->frequency = 0;
		return 1;
	}
	if (g->leg < 0 || g->proc < 0)
		return gps_place(s, g->target, out);
	w = &s->procedure[g->proc].at[g->leg];
	out->kind = GPS_FIX;
	out->ident = w->name;
	out->pos = w->pos;
	out->frequency = 0;
	return 1;
}

/* Begin the leg to a point, from the one before if there is one: along the published course if it
 * has that, and otherwise straight from there or from here. On the way to the final fix the ILS
 * goes into use, whatever the radio was left on. */
static void begin_leg(gps_t *g, const scene_t *s, int leg, const vec3 *before, const vec3 *pos)
{
	const procedure_t *p = &s->procedure[g->proc];
	const waypoint_t *w = &p->at[leg];

	if (p->frequency && leg == p->land - 1 && g->vloc != p->frequency) {
		g->vloc_next = g->vloc;
		g->vloc = p->frequency;
	}
	g->from = before && w->path != PATH_DIRECT ? *before : *pos;
	if (w->path == PATH_COURSE) {
		const int32_t metres = away(&g->from, &w->pos);

		g->from.x = w->pos.x - fx_mul14(metres, fx_sin((angle_t)w->course)) * 256;
		g->from.y = w->pos.y - fx_mul14(metres, fx_cos((angle_t)w->course)) * 256;
	}
	g->leg = leg;
}

/* Fly to a point of the procedure: straight from here, or along its leg. */
static void fly_leg(gps_t *g, const scene_t *s, int leg, const vec3 *pos, int straight)
{
	const procedure_t *a = &s->procedure[g->proc];
	int before = g->start;

	while (before >= 0 && gps_next(a, before) != leg)
		before = gps_next(a, before);
	begin_leg(g, s, leg, before < 0 ? NULL : &a->at[before].pos, pos);
	if (straight)
		g->from = *pos;
	g->target = g->stop = -1;
	g->use_gps = 1;
	g->captured = 0;
}

static vec3 level_with(const vec2 *at, const vec3 *pos)
{
	const vec3 p = { at->x, at->y, pos->z };

	return p;
}

void gps_fly_plan(gps_t *g, int stop, const vec3 *pos, int straight)
{
	if (stop < 0 || stop >= g->stops)
		return;
	g->from = straight || !stop ? *pos : level_with(&g->fix[stop - 1].at, pos);
	g->stop = stop;
	g->leg = g->target = -1;
	g->use_gps = 1;
	g->captured = 0;
}

void gps_fly_departure(gps_t *g, const scene_t *s, int procedure, const vec3 *pos)
{
	g->proc = procedure;
	g->start = g->landing = 0;
	fly_leg(g, s, 0, pos, 0);
}

int gps_destination(const gps_t *g, const scene_t *s)
{
	uint32_t i;

	if (g->target >= 0)
		return (uint32_t)g->target < s->airports ? g->target : -1;
	for (i = 0; g->stops && i < s->airports; i++)
		if (!strncmp(s->airport[i].ident, g->fix[g->stops - 1].name, 4))
			return (int)i;
	return -1;
}

static void open_proc(gps_t *g)
{
	g->page = GPS_PROC;
	g->view = g->proc >= 0 ? PROC_PLAN : PROC_KINDS;
	g->line = 0;
}

static int proc_lines(const gps_t *g, const scene_t *s)
{
	int n = 0;

	if (g->view == PROC_KINDS) {
		while (gps_group(s, n) < s->procedures)
			n++;
		return n;
	}
	if (g->view == PROC_LIST)
		return (int)(gps_group(s, g->group + 1) - gps_group(s, g->group));
	if (g->view == PROC_START)
		return (int)s->procedure[g->pick].joins;
	while (gps_plan(g, s, n) >= 0)
		n++;
	return n + 1;                   /* and the one to choose another */
}

static void proc_enter(gps_t *g, const scene_t *s, const vec3 *pos)
{
	const procedure_t *a;

	if (g->view == PROC_KINDS) {
		if (!s->procedures)
			return;
		g->group = g->line;
		g->view = PROC_LIST;
		g->line = 0;
		return;
	}
	if (g->view == PROC_PLAN) {
		if (gps_plan(g, s, g->line) >= 0)
			fly_leg(g, s, gps_plan(g, s, g->line), pos, 0);
		else {
			g->view = PROC_KINDS;
			g->line = 0;
		}
		return;
	}
	if (g->view == PROC_LIST) {
		g->pick = (int)gps_group(s, g->group) + g->line;
		g->view = PROC_START;
		g->line = 0;
		if (s->procedure[g->pick].joins > 1)
			return;
	}
	g->proc = g->pick;
	g->start = g->line;
	g->landing = s->procedure[g->proc].land > 0;
	g->view = PROC_PLAN;
	g->line = 0;
	a = &s->procedure[g->proc];
	if (a->frequency && g->vloc != a->frequency)
		standby(g, 1, a->frequency);
	/* to where it is joined from wherever we are; but a departure has a course from the runway */
	fly_leg(g, s, g->start, pos, a->kind != PROC_DEPARTURE);
}

int gps_messages(gps_t *g, int open)
{
	g->message = 0;
	if (open && g->page == GPS_AIRSPACE && g->back.page >= 0) {
		g->page = g->back.page;
		g->line = g->back.line;
		g->pointing = g->back.pointing;
		g->review = g->back.review;
		g->back.page = -1;
		return !g->back.closed;
	}
	if (g->back.page < 0 && (g->page != GPS_AIRSPACE || !open)) {
		g->back.page = g->page;
		g->back.line = g->line;
		g->back.pointing = g->pointing;
		g->back.review = g->review;
	}
	g->back.closed = !open;
	g->page = GPS_AIRSPACE;
	g->line = g->pointing = 0;
	g->review = -1;
	return 1;
}

static void fly_to(gps_t *g, int place, const vec3 *pos)
{
	g->target = place;
	g->leg = g->stop = -1;
	g->from = *pos;
	g->use_gps = 1;
	g->page = GPS_NAV;
}

void gps_to_visual(gps_t *g, const scene_t *s, int i, const vec3 *pos)
{
	fly_to(g, gps_places(s) + i, pos);
}

/* The page of an airspace, and the map's pointer, have the knobs first: 0 = they have no use for this one. */
static int turn_airspace(gps_t *g, knob k, const scene_t *s, const vec3 *pos)
{
	const int n = k == KNOB_MORE || k == KNOB_PAGE_UP ? 1 : -1;

	if (k == KNOB_CLEAR && (g->review >= 0 || g->pointing)) {
		if (g->review < 0)
			g->pointing = 0;
		g->review = -1;
	} else if (g->review >= 0 && k == KNOB_ENTER) {
		if (s->airspace[g->review].khz)
			standby(g, 0, s->airspace[g->review].khz);
	} else if (g->review >= 0 && (k == KNOB_LESS || k == KNOB_MORE)) {
		int32_t space = -1;

		if (g->line + n >= 0)
			space = g->pointing ? gps_pointed(g, s, pos, g->line + n) : g->line + n < g->alerts ? g->alert[g->line + n].space : -1;
		if (space >= 0) {
			g->review = space;
			g->line += n;
		}
	} else if (g->pointing && g->review < 0 && (k == KNOB_LESS || k == KNOB_MORE)) {
		if (g->ahead + n >= -12 && g->ahead + n <= 23)
			g->ahead += n;
	} else if (g->pointing && g->review < 0 && (k == KNOB_PAGE_DOWN || k == KNOB_PAGE_UP)) {
		if (g->right + n >= -19 && g->right + n <= 19)
			g->right += n;
	} else if (g->pointing && k == KNOB_ENTER) {
		g->line = 0;
		g->review = gps_pointed(g, s, pos, 0);
	} else if (g->pointing && g->review < 0 && k == KNOB_DIRECT && gps_pointed_visual(g, s, pos) >= 0) {
		fly_to(g, gps_places(s) + gps_pointed_visual(g, s, pos), pos);
		g->pointing = 0;
		g->back.page = -1;
	} else {
		if (k == KNOB_PAGE_DOWN || k == KNOB_PAGE_UP || (k >= KNOB_DIRECT && k != KNOB_SOURCE && k != KNOB_COURSE)) {
			g->review = g->back.page = -1;          /* to another page */
			g->pointing = 0;
		}
		return 0;
	}
	return 1;
}

void gps_turn(gps_t *g, knob k, const scene_t *s, const vec3 *pos)
{
	const station_t *b;
	place_t p;
	line_t l;
	int n;

	if (turn_airspace(g, k, s, pos))
		return;
	switch (k) {
	case KNOB_MHZ_DOWN: case KNOB_MHZ_UP: case KNOB_KHZ_DOWN: case KNOB_KHZ_UP:
		if (g->tune_vloc)
			tune(&g->vloc_next, 100, VLOC_LOW, VLOC_HIGH, VLOC_STEP, k <= KNOB_MHZ_UP, k & 1);
		else
			do {
				tune(&g->com_next, 1000, COM_LOW, COM_HIGH, COM_STEP, k <= KNOB_MHZ_UP, k & 1);
			} while (g->com_next % 25 == 20);       /* no channel is called that */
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
		if (g->page == GPS_WIND)        /* back to the map */
			g->page = GPS_MAP;
		else
			g->page = (g->page + (k == KNOB_PAGE_UP ? 1 : GPS_PAGES - 1)) % GPS_PAGES;
		g->line = 0;
		if (g->page == GPS_PROC)
			open_proc(g);
		break;
	case KNOB_PLAN:
		g->page = GPS_PLAN;
		g->line = g->stop < 0 ? 0 : g->stop;
		break;
	case KNOB_WIND:
		g->runways = g->page == GPS_WIND && !g->runways;
		g->page = GPS_WIND;
		g->line = LINE_SURFACE;
		break;
	case KNOB_PROC:
		if (g->page == GPS_PROC && g->view == PROC_PLAN) {
			g->view = PROC_KINDS;
			g->line = 0;
		} else
			open_proc(g);
		break;
	case KNOB_OBS:
		if (gps_on_final(g, s))
			fly_leg(g, s, (int)s->procedure[g->proc].land + 1, pos, 0);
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
			if (gps_line(s, gps_airport(s, pos), pos, g->line + n, &l))
				g->line += n;
		} else if (g->page == GPS_WIND) {
			if (g->line + n >= 0 && g->line + n < WIND_LINES)
				g->line += n;
		} else if (g->page == GPS_PROC) {
			if (g->line + n >= 0 && g->line + n < proc_lines(g, s))
				g->line += n;
		} else if (g->page == GPS_PLAN) {
			if (g->line + n >= 0 && g->line + n < g->stops)
				g->line += n;
		} else if (g->line + n >= 0 && g->line + n < g->alerts)
			g->line += n;
		break;
	case KNOB_ENTER:
		if (g->page == GPS_PROC)
			proc_enter(g, s, pos);
		else if (g->page == GPS_PLAN)
			gps_fly_plan(g, g->line, pos, 0);
		else if (g->page == GPS_MAP) {
			g->pointing = 1;
			g->right = 0;
			g->ahead = 4;
		} else if (g->page == GPS_AIRSPACE && g->line < g->alerts)
			g->review = g->alert[g->line].space;
		else if (g->page == GPS_NEAREST) {
			if (gps_place(s, gps_nearest(s, pos, g->line), &p) && p.kind == NAV_VOR)
				standby(g, 1, p.frequency);
		} else if (g->page == GPS_RADIO && gps_line(s, gps_airport(s, pos), pos, g->line, &l))
			standby(g, l.vloc, l.frequency);
		break;
	case KNOB_CLEAR:
		if (g->page == GPS_MAP)
			g->less = (g->less + 1) % 4;
		break;
	case KNOB_MESSAGE:
		gps_messages(g, 1);
		break;
	case KNOB_DIRECT:
		if (g->page == GPS_PROC && g->view == PROC_PLAN && gps_plan(g, s, g->line) >= 0) {
			fly_leg(g, s, gps_plan(g, s, g->line), pos, 1);
			break;
		}
		if (g->page == GPS_PLAN && g->stops) {
			gps_fly_plan(g, g->line, pos, 1);
			break;
		}
		if (g->page != GPS_NEAREST) {   /* first choose where */
			g->page = GPS_NEAREST;
			g->line = 0;
			break;
		}
		n = gps_nearest(s, pos, g->line);
		if (n >= 0)
			fly_to(g, n, pos);
		break;
	case KNOB_SOURCE:
		g->use_gps = !g->use_gps;
		break;
	case KNOB_COURSE:
		b = nav_tuned(s, g->vloc, pos, 0);
		if (b)
			g->course = nav_true(nav_bearing(pos, &b->pos), &b->pos);
		break;
	}
}

/* The course from where it began to the target. */
static void read_course(nav_reading *out, const gps_t *g, const scene_t *s, const vec3 *pos)
{
	place_t p;
	int32_t dx, dy, right, metres, full;
	int i;

	memset(out, 0, sizeof *out);
	out->miles10 = -1;
	if (!gps_goal(g, s, &p))
		return;
	out->kind = NAV_GPS;
	out->received = 1;
	for (i = 0; i < (p.kind >= GPS_FIX ? 7 : 4) && p.ident[i]; i++)
		out->name[i] = p.ident[i];
	out->course = nav_bearing(&g->from, &p.pos);
	out->shown = nav_true(out->course, pos);
	out->bearing = nav_bearing(pos, &p.pos);
	metres = away(pos, &p.pos);
	out->miles10 = nav_miles10(metres);
	out->from = labs((int16_t)(out->bearing - out->course)) > 0x4000;
	dx = (pos->x - p.pos.x) >> 8;
	dy = (pos->y - p.pos.y) >> 8;
	right = fx_mul14(dx, fx_cos(out->course)) - fx_mul14(dy, fx_sin(out->course));
	/* the needle's travel is 5 miles, 1 within 30 of the target, and 0.3 to a runway */
	full = g->leg >= 0 && g->leg == s->procedure[g->proc].land ? 556 : metres > 30 * 1852 ? 5 * 1852 : 1852;
	right = right > full ? full : right < -full ? -full : right;
	out->needle = (int)(-right * NAV_FULL / full);
}

void gps_read(nav_reading *out, const gps_t *g, const scene_t *s, const vec3 *pos, angle_t heading)
{
	if (g->use_gps)
		read_course(out, g, s, pos);
	else
		nav_read(out, s, g->vloc, g->course, pos, heading);
	if (g->leg >= 0) {
		const procedure_t *a = &s->procedure[g->proc];
		const waypoint_t *w = &a->at[g->leg];

		out->missed = g->leg == a->land;
		if (w->rule || out->missed)
			out->feet = gps_feet(w->pos.z);
		if (out->missed && a->kind == PROC_GPS) {       /* there is no beam: how high to be here */
			const int32_t all = away(&w[-1].pos, &w->pos), left = away(pos, &w->pos);

			out->feet = gps_feet(w->pos.z + fx_mul14(w[-1].pos.z - w->pos.z, left < all ? fx_ratio15((uint32_t)left, (uint32_t)all) / 2 : Q14_ONE));
		}
	}
}

/* A mile before the runway of the approach that is loaded, or else of the nearest airport's
 * approach most into the wind; or anywhere within some miles of here. */
static void place_burst(const gps_t *g, wind_t *w, const scene_t *s, const vec3 *pos)
{
	const procedure_t *a = NULL;
	const vec3 *runway, *final;
	int32_t metres, best = INT32_MIN;
	uint32_t i;

	w->where = *pos;
	if (w->hidden) {
		static uint32_t seed;

		/* where we are and how long we took is chance enough */
		seed = (seed + w->steps + (uint32_t)pos->x) * 0x9e3779b1u + 0x3c6ef35fu;
		w->where.x += ((int32_t)(seed >> 8 & 0x3fff) - 0x2000) * 256;
		w->where.y += ((int32_t)(seed >> 18) - 0x2000) * 256;
		return;
	}
	for (i = 0; i < s->procedures; i++) {
		const vec3 *at;
		int ahead, right;

		if (s->procedure[i].kind != PROC_ILS)
			continue;
		at = &s->procedure[i].at[APP_RUNWAY].pos;
		wind_on(w, nav_bearing(&s->procedure[i].at[APP_FINAL].pos, at), &ahead, &right);
		if (ahead - away(pos, at) / 100 > best) {
			best = ahead - away(pos, at) / 100;
			a = &s->procedure[i];
		}
	}
	if (g->proc >= 0 && s->procedure[g->proc].land > 0)
		a = &s->procedure[g->proc];
	if (!a)
		return;
	runway = &a->at[a->land].pos;
	final = &a->at[a->land - 1].pos;
	metres = away(runway, final);
	w->where.x = runway->x + (final->x - runway->x) / metres * 1852;
	w->where.y = runway->y + (final->y - runway->y) / metres * 1852;
}

static int change(int v, int by, int most)
{
	v += by;
	return v < 0 ? 0 : v > most ? most : v;
}

void gps_wind(const gps_t *g, wind_t *w, knob k, const scene_t *s, const vec3 *pos)
{
	const int by = k & 1 ? 1 : -1, layer = LINE_SURFACE - g->line;

	if (k == KNOB_RADIO)
		w->gusts = !w->gusts;
	else if (g->runways)
		return;
	else if (k <= KNOB_MHZ_UP) {
		if (layer >= 0)
			wind_set(w, layer, (w->at[layer].from + 360 + by * 10) % 360, w->at[layer].knots);
		else if (g->line == LINE_BURST) {
			w->hidden = !w->hidden;
			place_burst(g, w, s, pos);
		}
	} else if (k <= KNOB_KHZ_UP) {
		if (layer >= 0)
			wind_set(w, layer, w->at[layer].from, change(w->at[layer].knots, by, layer ? WIND_MOST_UP : WIND_MOST));
		else if (g->line == LINE_GUSTS)
			w->gusts = by > 0;
		else if (g->line == LINE_SHEAR)
			w->shear = change(w->shear, by * SHEAR_STEP, SHEAR_MOST);
		else {
			if (!w->burst)
				place_burst(g, w, s, pos);
			w->burst = change(w->burst, by * BURST_STEP, BURST_MOST);
		}
	}
}

/* The leg to `to` is flown, early enough for a gentle turn to the course `then`, or not before the point if it is `over` it. */
static int flown(const gps_t *g, const flight_t *f, const vec3 *to, angle_t then, int over)
{
	const angle_t course = nav_bearing(&g->from, to);
	int32_t left, lead = 0;

	if (!over) {
		int32_t turn = labs((int16_t)(then - course)) / 2;

		if (turn > (int32_t)DEG(55))
			turn = DEG(55);
		/* the radius at 3 degrees a second is 19 seconds' flight, and a knot half a metre a second */
		lead = flight_ground_knots(f) * 10 * fx_sin((angle_t)turn) / fx_cos((angle_t)turn);
	}
	left = fx_mul14((to->x - f->pos.x) >> 8, fx_sin(course)) + fx_mul14((to->y - f->pos.y) >> 8, fx_cos(course));
	return left <= lead && away(&f->pos, to) < 2 * 1852 + lead;
}

/* From the end of a departure on along the plan, if that goes through it: the stop after it, -1 = none. */
static int after_departure(const gps_t *g, const procedure_t *a)
{
	int i;

	for (i = 0; a->kind == PROC_DEPARTURE && i < g->stops - 1; i++)
		if (!strcmp(g->fix[i].name, a->at[a->points - 1].name))
			return i + 1;
	return -1;
}

void gps_update(gps_t *g, const scene_t *s, const flight_t *f)
{
	const procedure_t *a;
	const waypoint_t *w;
	const vec3 *to;
	int next, on;

	g->track = flight_track(f);
	/* some at a time: a round takes a second or two. Far from here most need no more than a look. */
	for (next = on = 0; next < 4 && on < 64 && s->airspaces; on++) {
		const airspace_t *z = &s->airspace[g->checked % s->airspaces];

		next += labs(f->pos.x - z->centre.x) - FIX8(60000) < z->reach && labs(f->pos.y - z->centre.y) - FIX8(60000) < z->reach;
		watch_airspace(g, s, f);
	}
	if (g->leg < 0) {
		if (g->stop >= 0 && g->stop + 1 < g->stops) {
			const vec3 here = level_with(&g->fix[g->stop].at, &f->pos), there = level_with(&g->fix[g->stop + 1].at, &f->pos);

			if (flown(g, f, &here, nav_bearing(&here, &there), 0)) {
				g->from = here;
				g->stop++;
			}
		}
		return;
	}
	a = &s->procedure[g->proc];
	to = &a->at[g->leg].pos;
	if (a->kind == PROC_ILS && gps_on_final(g, s) && g->use_gps && !g->captured && g->vloc == a->frequency) {
		nav_reading r;

		nav_read(&r, s, g->vloc, 0, &f->pos, f->cam.heading);
		if (r.received && r.kind == NAV_ILS && !strncmp(r.name, a->runway, 4) && abs(r.needle) < NAV_FULL / 2) {
			g->use_gps = 0;
			g->captured = 1;        /* once: the pilot may change it back */
		}
	}
	next = gps_next(a, g->leg);
	if (next < 0 && (on = after_departure(g, a)) >= 0) {
		const vec3 there = level_with(&g->fix[on].at, &f->pos);

		if (flown(g, f, to, nav_bearing(to, &there), 0)) {
			g->from = *to;
			g->stop = on;
			g->leg = -1;
		}
	}
	if (next < 0 || g->leg == a->land)   /* going round is for the pilot to say */
		return;
	w = &a->at[next];
	if (flown(g, f, to, w->path == PATH_COURSE ? (angle_t)w->course : nav_bearing(to, &w->pos), (int)a->at[g->leg].over))
		begin_leg(g, s, next, to, &f->pos);
}
