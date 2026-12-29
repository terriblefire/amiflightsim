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
	g->target = g->proc = g->leg = -1;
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
	g->target = -1;
	g->use_gps = 1;
	g->captured = 0;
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
			if (gps_line(s, gps_airport(s, pos), g->line + n, &l))
				g->line += n;
		} else if (g->page == GPS_WIND) {
			if (g->line + n >= 0 && g->line + n < WIND_LINES)
				g->line += n;
		} else if (g->page == GPS_PROC) {
			if (g->line + n >= 0 && g->line + n < proc_lines(g, s))
				g->line += n;
		}
		break;
	case KNOB_ENTER:
		if (g->page == GPS_PROC)
			proc_enter(g, s, pos);
		else if (g->page == GPS_NEAREST) {
			if (gps_place(s, gps_nearest(s, pos, g->line), &p) && p.kind == NAV_VOR)
				standby(g, 1, p.frequency);
		} else if (g->page == GPS_RADIO && gps_line(s, gps_airport(s, pos), g->line, &l))
			standby(g, l.vloc, l.frequency);
		break;
	case KNOB_DIRECT:
		if (g->page == GPS_PROC && g->view == PROC_PLAN && gps_plan(g, s, g->line) >= 0) {
			fly_leg(g, s, gps_plan(g, s, g->line), pos, 1);
			break;
		}
		if (g->page != GPS_NEAREST) {   /* first choose where */
			g->page = GPS_NEAREST;
			g->line = 0;
			break;
		}
		n = gps_nearest(s, pos, g->line);
		if (n >= 0) {
			g->target = n;
			g->leg = -1;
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
	int i;

	memset(out, 0, sizeof *out);
	out->miles10 = -1;
	if (!gps_goal(g, s, &p))
		return;
	out->kind = NAV_GPS;
	out->received = 1;
	for (i = 0; i < (p.kind == GPS_FIX ? 7 : 4) && p.ident[i]; i++)
		out->name[i] = p.ident[i];
	out->course = nav_bearing(&g->from, &p.pos);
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

/* On to the next leg when one is flown, early enough for a gentle turn onto it. */
void gps_update(gps_t *g, const scene_t *s, const flight_t *f)
{
	const procedure_t *a;
	const vec3 *to;
	angle_t course;
	int32_t left, lead = 0;
	int next;

	if (g->leg < 0)
		return;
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
	if (next < 0 || g->leg == a->land)   /* going round is for the pilot to say */
		return;
	course = nav_bearing(&g->from, to);
	if (!a->at[g->leg].over) {
		const waypoint_t *w = &a->at[next];
		int32_t turn = labs((int16_t)((w->path == PATH_COURSE ? (angle_t)w->course : nav_bearing(to, &w->pos)) - course)) / 2;

		if (turn > (int32_t)DEG(55))
			turn = DEG(55);
		/* the radius at 3 degrees a second is 19 seconds' flight, and a knot half a metre a second */
		lead = flight_ground_knots(f) * 10 * fx_sin((angle_t)turn) / fx_cos((angle_t)turn);
	}
	left = fx_mul14((to->x - f->pos.x) >> 8, fx_sin(course)) + fx_mul14((to->y - f->pos.y) >> 8, fx_cos(course));
	if (left <= lead && away(&f->pos, to) < 2 * 1852 + lead)
		begin_leg(g, s, next, to, &f->pos);
}
