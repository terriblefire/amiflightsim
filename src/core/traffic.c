#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/aircraft.h"
#include "core/nav.h"
#include "core/traffic.h"

#define MILE       1852
#define WAKES      (20 * MILE)          /* the airfield, when we come this near */
#define SLEEPS     (25 * MILE)
#define SEEN       12000                /* metres */
#define WIDE       1400                 /* the circuit, to the left */
#define TURN_IN    (-1500)              /* the earliest place to turn base */
#define TOO_FAR    (-8000)              /* go round in a circle instead of flying on */
#define TOUCH      300                  /* where they land */
#define ASIDE      120                  /* taxiing beside the runway */
#define HOLD_AT    40
#define ROOM_TO_CIRCLE 5000             /* on final, before the runway */
#define JET_FROM   (-14 * MILE)
#define JET_LEAVES (13 * MILE)
#define JET_ROOM   1800                 /* metres of runway */
#define PATIENCE   (120 * FLIGHT_HZ)
#define THINK      10                   /* steps between decisions */
#define M(v)       ((v) >> 8)

#define FEWEST     4                    /* airliners an hour, however quiet the real place */
#define FEW        40                   /* tenths an hour: below this there are light ones too */
#define APART      130                  /* seconds, when they come in */

typedef struct {
	int liner;
	int fast, slow, lift;           /* knots: around, on final, to fly */
	int turn, radius;               /* angle a step, metres */
	int up, down;                   /* fix8 a step */
	int gain, brake;                /* knots a step on the runway, 24.8 */
	int high;                       /* metres, in the circuit or before the slope */
	int decide;                     /* metres before the runway, to land or go round */
} type_t;

static const type_t types[LOOKS] = {
	[LOOK_HIGH_WING] = { 0, 90, 65, 58, 22, 380, 18, 24, 15, 15, 305, 700 },
	[LOOK_LOW_WING] = { 0, 95, 70, 60, 22, 400, 18, 24, 15, 15, 305, 700 },
	[LOOK_JET] = { 1, 180, 140, 145, 11, 1300, 45, 30, 25, 20, 914, 1800 },
	[LOOK_PROP] = { 1, 170, 120, 115, 14, 900, 35, 30, 20, 20, 914, 1500 },
	[LOOK_HEAVY] = { 1, 180, 145, 150, 10, 1450, 40, 30, 22, 20, 914, 1900 },
};

mover_t traffic_mover[TRAFFIC];

/* ---- where they are */

static vec3 place(const runway_t *r, const plane_t *p, fix8 base)
{
	const int16_t s = fx_sin(r->course), c = fx_cos(r->course);
	vec3 v;

	v.x = r->at.x + fx_mul14(p->along, s) + fx_mul14(p->side, c);
	v.y = r->at.y + fx_mul14(p->along, c) - fx_mul14(p->side, s);
	v.z = base + p->height;
	return v;
}

int traffic_position(const traffic_t *t, int n, vec3 *pos)
{
	*pos = place(&t->runway, &t->plane[n], t->runway.at.z);
	return t->airport && t->plane[n].leg != FLY_GONE;
}

static int flies(const plane_t *p)
{
	return p->leg != FLY_GONE && (p->leg < FLY_LANDED || p->leg > FLY_TAKE_OFF);
}

static int blocks(const plane_t *p)
{
	return p->leg == FLY_LANDED || p->leg == FLY_LINE_UP || p->leg == FLY_TAKE_OFF
	       || ((p->leg == FLY_VACATE || p->leg == FLY_TAXI) && labs(M(p->side)) < 50);       /* crossing */
}

int traffic_on_runway(const traffic_t *t)
{
	int i;

	for (i = 0; t->airport && i < TRAFFIC; i++)
		if (blocks(&t->plane[i]))
			return i;
	return -1;
}

int traffic_over_runway(const traffic_t *t)
{
	int i = traffic_on_runway(t);

	if (i >= 0 || !t->airport)
		return i;
	for (i = 0; i < TRAFFIC; i++)
		if (t->plane[i].leg == FLY_UPWIND && t->plane[i].round && M(t->plane[i].along) < 1500)
			return i;
	return -1;
}

int traffic_in_way(const traffic_t *t, int seconds)
{
	int i = traffic_on_runway(t);

	if (i >= 0 || !t->airport)
		return i;
	for (i = 0; i < TRAFFIC; i++) {
		const plane_t *p = &t->plane[i];

		if ((p->leg == FLY_FINAL && t->eta[i] < seconds) || (p->leg == FLY_UPWIND && M(p->along) < 2500))
			return i;
	}
	return -1;
}

const char *traffic_text(const traffic_t *t, int n, char s[64])
{
	const plane_t *p = &t->plane[n];
	const long miles = (labs(M(p->along)) + MILE / 2) / MILE;
	static const char *const where[] = {
		[FLY_GONE] = "", [FLY_ROUTE] = "", [FLY_JOIN] = "JOINING", [FLY_DOWNWIND] = "DOWNWIND", [FLY_ORBIT] = "DOWNWIND", [FLY_BASE] = "ON BASE",
		[FLY_FINAL] = "", [FLY_LANDED] = "ON THE RUNWAY", [FLY_VACATE] = "VACATING", [FLY_TAXI] = "TAXIING",
		[FLY_HOLD] = "HOLDING", [FLY_LINE_UP] = "LINING UP", [FLY_TAKE_OFF] = "TAKING OFF", [FLY_UPWIND] = "DEPARTING",
		[FLY_CROSSWIND] = "CROSSWIND", [FLY_OUT] = "DEPARTING",
	};

	if (p->leg == FLY_FINAL && miles)
		snprintf(s, 64, "%s ON %ld MILE FINAL", p->name, miles);
	else if (p->leg == FLY_ROUTE)
		snprintf(s, 64, "%s %ld MILES OUT", p->name, (labs(M(p->along)) + labs(M(p->side)) + MILE / 2) / MILE);
	else
		snprintf(s, 64, "%s %s", p->name, p->leg == FLY_FINAL ? "ON SHORT FINAL" : p->leg == FLY_UPWIND && p->round ? "GOING AROUND" : where[p->leg]);
	return s;
}

static void say(traffic_t *t, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	vsnprintf(t->said, sizeof t->said, format, args);
	va_end(args);
	t->says = 1;
}

/* ---- who lands when */

static int32_t seconds(int32_t metres, int32_t knots)
{
	return metres <= 0 ? 0 : metres * 35 / (knots * 18);    /* 1 knot is 0.514 m/s */
}

/* Metres to fly if one turns in as soon as one can. */
static int32_t way_in(int32_t along, int32_t side)
{
	const int32_t from = along < TURN_IN ? along : TURN_IN;

	return along - from + labs(side) - from;
}

static int liner(const traffic_t *t, int who)
{
	return who < TRAFFIC && types[t->plane[who].look].liner;
}

/* Seconds one needs behind another: more behind a jet, for its wake. */
static int32_t gap(const traffic_t *t, int ahead, int behind)
{
	return liner(t, ahead) ? (t->plane[ahead].look == LOOK_HEAVY ? 120 : 100) : liner(t, behind) ? 85 : 65;
}

int traffic_heavier(const traffic_t *t, int n)
{
	const plane_t *p = &t->plane[n];

	return liner(t, n) && strcmp(p->name, "TWIN OTTER") && strcmp(p->name, "SAAB");
}

static void leaves_wake(const traffic_t *t, int i, wake_t *w)
{
	if (traffic_heavier(t, i)) {
		memcpy(w->name, t->plane[i].name, sizeof w->name);
		w->at = t->steps;
	}
}

int32_t traffic_since(const traffic_t *t, const wake_t *w)
{
	return w->at ? (int32_t)((t->steps - w->at) / FLIGHT_HZ) : 9999;
}

static int on_final(const traffic_t *t, int who)
{
	return who == TRAFFIC_US ? t->final : t->plane[who].leg == FLY_FINAL;
}

static int comes_in(const traffic_t *t, int who)
{
	if (who == TRAFFIC_US)
		return t->coming || t->first || t->final;
	return t->plane[who].leg == FLY_DOWNWIND || t->plane[who].leg == FLY_ORBIT || t->plane[who].leg == FLY_BASE
	       || t->plane[who].leg == FLY_FINAL || t->plane[who].leg == FLY_ROUTE;
}

static int turned_in(const traffic_t *t, int who)
{
	return on_final(t, who) || (who < TRAFFIC && (t->plane[who].leg == FLY_BASE || t->plane[who].leg == FLY_ROUTE));
}

/* Metres before the runway, of where one is or could turn onto final. */
static int32_t out_of(const traffic_t *t, int who)
{
	const int32_t out = who == TRAFFIC_US ? -t->along : -M(t->plane[who].along);

	return on_final(t, who) || out > -TURN_IN ? out : -TURN_IN;
}

/* A point of a route, as the planes have it. */
static void way_at(const traffic_t *t, int i, int32_t *along, int32_t *side, int32_t *height)
{
	const vec3 *at = &t->scene->way[i].pos;

	*along = -out_from(&t->runway, at, side);
	*height = M(at->z - t->runway.at.z);
}

/* It has points of its way in still to go to. */
static int on_route(const traffic_t *t, const plane_t *p)
{
	return p->route >= 0 && p->way < t->scene->route[p->route].way + t->scene->route[p->route].ways;
}

/* Seconds from where its way in joins the final approach to the runway, and how far out that is. */
static int32_t joins_at(const traffic_t *t, const plane_t *p, int32_t *out)
{
	const route_t *r = &t->scene->route[p->route];
	int32_t along, side, height;

	way_at(t, r->way + r->ways - 1, &along, &side, &height);
	if (out)
		*out = -along;
	return seconds(-along, types[p->look].slow);
}

/* An airliner that is behind us on final, or will be when it gets there. It is faster, but there
 * is no overtaking. */
static int stays_behind(const traffic_t *t, int who)
{
	const plane_t *p = &t->plane[who];
	const int32_t ours = t->eta[TRAFFIC_US];
	int32_t out, joins;

	if (who >= TRAFFIC || !t->final || !liner(t, who))
		return 0;
	if (p->leg != FLY_ROUTE)
		return out_of(t, who) > out_of(t, TRAFFIC_US);
	joins = t->eta[who] - joins_at(t, p, &out);             /* seconds from now */
	return joins >= ours || -t->along * (ours - joins) / (ours + 1) < out + 1000;
}

static int swaps(const traffic_t *t, int a, int b)
{
	if (b == TRAFFIC_US && t->first)
		return 1;
	if (a == TRAFFIC_US && t->first)
		return 0;
	if (t->cleared && (a == TRAFFIC_US || b == TRAFFIC_US))
		return b == TRAFFIC_US;
	if (a == TRAFFIC_US && stays_behind(t, b))
		return 0;
	if (b == TRAFFIC_US && stays_behind(t, a))
		return 1;
	/* somebody in a circuit waits for one who is established, unless there is time */
	if (turned_in(t, b) && !turned_in(t, a))
		return t->eta[a] + gap(t, a, b) > t->eta[b];
	if (turned_in(t, a))
		return t->eta[a] > 60 && t->eta[b] + (turned_in(t, b) ? 15 : gap(t, b, a) + 10) < t->eta[a];
	return t->eta[b] + 15 < t->eta[a];
}

/* ---- the real routes */

static int32_t between(int32_t along, int32_t side, int32_t along2, int32_t side2)
{
	const vec3 a = { side * 256, along * 256, 0 }, b = { side2 * 256, along2 * 256, 0 };

	return nav_distance(&a, &b);
}

/* Seconds from a point to the runway. */
static int32_t rest_of(const traffic_t *t, const route_t *r, int way, int slow)
{
	int32_t along, side, height, along2, side2, sum = 0;

	way_at(t, way, &along, &side, &height);
	for (; way + 1 < r->way + r->ways; way++) {
		way_at(t, way + 1, &along2, &side2, &height);
		sum += seconds(between(along, side, along2, side2), t->scene->way[way + 1].knots);
		along = along2;
		side = side2;
	}
	return sum + seconds(-along, slow);
}

/* 0 to n - 1 */
static int32_t chance(traffic_t *t, int32_t n)
{
	t->seed = t->seed * 1103515245u + 12345;
	return (int32_t)((t->seed >> 16) % (uint32_t)n);
}

/* A route of the runway in use, the more flown ones more often; -1 = there is none. */
static int pick_route(traffic_t *t, int leaving)
{
	const scene_t *s = t->scene;
	int32_t all = 0, at = -1;
	uint32_t i;
	int pass;

	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < s->routes; i++) {
			const route_t *r = &s->route[i];

			if (strncmp(r->airport, t->airport->ident, 4) || strcmp(r->runway, t->runway.name) || !r->leaving != !leaving)
				continue;
			if (!pass)
				all += r->flights;
			else if ((at -= r->flights) < 0)
				return (int)i;
		}
		if (!all)
			break;
		at = chance(t, all);
	}
	return -1;
}

static int32_t flights_to(const scene_t *s, const airport_t *a)
{
	int32_t all = 0;
	uint32_t i;

	for (i = 0; i < s->fleets; i++)
		if (!strncmp(s->fleet[i].airport, a->ident, 4))
			all += s->fleet[i].flights;
	return all;
}

/* A type that comes here, by how often it does. */
static void pick_liner(traffic_t *t, plane_t *p)
{
	const scene_t *s = t->scene;
	const int32_t all = flights_to(s, t->airport);
	int32_t at = all ? chance(t, all) : 0;
	uint32_t i;

	p->look = LOOK_JET;
	strcpy(p->name, "BOEING");
	for (i = 0; all && i < s->fleets; i++)
		if (!strncmp(s->fleet[i].airport, t->airport->ident, 4) && (at -= s->fleet[i].flights) < 0) {
			p->look = (int)s->fleet[i].look;
			strcpy(p->name, s->fleet[i].name);
			break;
		}
	snprintf(p->call, sizeof p->call, "%s %d%s", p->look == LOOK_PROP ? "THISTLE" : "AMIJET", (int)chance(t, 89) + 10,
	         p->look == LOOK_HEAVY ? " HEAVY" : "");
}

/* Where we are, for the one place where it matters. */
static void see_us(traffic_t *t, const flight_t *f)
{
	const runway_t *r = t->ours.length ? &t->ours : &t->runway;
	int32_t out;

	t->on_runway = 0;
	out = out_from(&t->runway, &f->pos, &t->side);
	if (f->on_ground)
		t->on_runway = labs(t->side) < 45 && out < 100 && -out < t->runway.length + 100;
	out = out_from(r, &f->pos, &t->side);
	t->along = -out;
	t->knots = flight_ground_knots(f);
	if (t->knots < 50)
		t->knots = 50;
	t->final = !f->on_ground && !f->crashed && out > 0 && out < 12 * MILE && labs(t->side) < 200 + out / 8
	           && abs((int16_t)(flight_track(f) - r->course)) < (int)DEG(30)
	           && M(f->pos.z - r->at.z) < out / 12 + 200;
}

void traffic_sort(traffic_t *t, const flight_t *f)
{
	int i, k, n = 0, who;

	if (!t->airport)
		return;
	wind_on(&f->weather, t->runway.course, &t->headwind, &k);
	see_us(t, f);
	for (i = 0; i < TRAFFIC; i++) {
		const plane_t *p = &t->plane[i];
		const int slow = types[p->look].slow;
		const int32_t knots = slow - (t->headwind < slow / 2 ? t->headwind : slow / 2);
		const int32_t out = -M(p->along), near = out < 9000 ? out : 9000;

		if (p->leg == FLY_ROUTE) {
			int32_t along = M(p->along), side = 0, height;

			if (on_route(t, p)) {
				way_at(t, p->way, &along, &side, &height);
				t->eta[i] = seconds(between(M(p->along), M(p->side), along, side), t->scene->way[p->way].knots) + p->rest;
			} else
				t->eta[i] = seconds(-along, knots);
			continue;
		}
		t->eta[i] = p->leg == FLY_FINAL ? seconds(near, knots) + seconds(out - near, types[p->look].fast)
		                                : seconds(way_in(M(p->along), M(p->side)), knots);
	}
	t->eta[TRAFFIC_US] = seconds(t->final ? -t->along : way_in(t->along, t->side), t->knots);
	/* those who no longer do go, and the new ones come last, until they are sorted */
	for (i = 0; i < t->coming_in; i++)
		if (comes_in(t, t->order[i]))
			t->order[n++] = t->order[i];
	for (who = 0; who <= TRAFFIC; who++) {
		for (i = 0; i < n && t->order[i] != who; i++)
			;
		if (i == n && comes_in(t, who))
			t->order[n++] = who;
	}
	t->coming_in = n;
	for (k = 0; k < n; k++)
		for (i = 0; i + 1 < n; i++)
			if (swaps(t, t->order[i], t->order[i + 1])) {
				who = t->order[i];
				t->order[i] = t->order[i + 1];
				t->order[i + 1] = who;
			}
}

static int number_of(const traffic_t *t, int who)
{
	int i;

	for (i = 0; i < t->coming_in; i++)
		if (t->order[i] == who)
			return i + 1;
	return 0;
}

static int32_t spare(const traffic_t *t, int who)
{
	const int n = number_of(t, who);

	/* an airliner on its way in is let past */
	if (n >= 2 && !on_final(t, who) && !(who < TRAFFIC && t->plane[who].leg == FLY_ROUTE)
	    && t->order[n - 2] != TRAFFIC_US && t->plane[t->order[n - 2]].leg == FLY_ROUTE)
		return -1;
	/* and the one ahead must have gone past, or it would come from behind on final */
	if (n >= 2 && on_final(t, t->order[n - 2]) && !on_final(t, who) && out_of(t, t->order[n - 2]) + 500 > out_of(t, who))
		return -1;
	return n < 2 ? 9999 : t->eta[who] - t->eta[t->order[n - 2]] - gap(t, t->order[n - 2], who);
}

int traffic_number(const traffic_t *t) { return t->airport ? number_of(t, TRAFFIC_US) : 0; }
int32_t traffic_spare(const traffic_t *t) { return t->airport ? spare(t, TRAFFIC_US) : 9999; }

int traffic_ahead(const traffic_t *t)
{
	const int n = traffic_number(t);

	return n < 2 ? -1 : t->order[n - 2];
}

static int32_t soonest(const traffic_t *t)
{
	int32_t least = 9999;
	int i;

	for (i = 0; i < t->coming_in; i++)
		if (t->eta[t->order[i]] < least)
			least = t->eta[t->order[i]];
	return least;
}

int32_t traffic_next(const traffic_t *t, int but, int *who)
{
	int32_t least = 9999;
	int i;

	*who = -1;
	for (i = 0; t->airport && i < TRAFFIC; i++)
		if (i != but && turned_in(t, i) && t->eta[i] < least) {
			least = t->eta[i];
			*who = i;
		}
	return least;
}

/* ---- flying */

static void begin(plane_t *p, int leg, int32_t along, int32_t side, int32_t height, int track, int knots)
{
	const plane_t was = *p;

	memset(p, 0, sizeof *p);
	p->look = was.look;
	memcpy(p->name, was.name, sizeof p->name);
	memcpy(p->call, was.call, sizeof p->call);
	p->leg = leg;
	p->along = along * 256;
	p->side = side * 256;
	p->height = height * 256;
	p->track = (angle_t)(track * 65536 / 360);
	p->knots = knots * 256;
}

static angle_t towards(const plane_t *p, int32_t along, int32_t side)
{
	const vec3 from = { p->side, p->along, 0 }, to = { side * 256, along * 256, 0 };

	return nav_bearing(&from, &to);
}

static int near_to(const plane_t *p, int32_t along, int32_t side, int32_t metres)
{
	return labs(M(p->along) - along) < metres && labs(M(p->side) - side) < metres;
}

/* The track that leads to a line beside the runway, and along it one way or the other. */
static angle_t line(const plane_t *p, int32_t side, int back, int steep)
{
	int32_t by = (side * 256 - p->side) / 256 * steep;

	by = by > (int)DEG(30) ? (int)DEG(30) : by < -(int)DEG(30) ? -(int)DEG(30) : by;
	return back ? (angle_t)(0x8000 - by) : (angle_t)by;
}

static void go_round(traffic_t *t, int i)
{
	const plane_t *p = &t->plane[i];

	t->plane[i].leg = FLY_UPWIND;
	t->plane[i].route = -1;
	t->plane[i].cleared = 0;
	t->plane[i].round = 1;
	say(t, "%s, GOING AROUND", p->call);
}

/* The way there from the point before, or from where it is. */
static void aim_at(traffic_t *t, plane_t *p)
{
	const route_t *r = &t->scene->route[p->route];
	int32_t along, side, height, metres, steps;

	way_at(t, p->way, &along, &side, &height);
	metres = between(M(p->along), M(p->side), along, side);
	/* go on to the next in time for the turn, or when it is behind */
	while (p->way + 1 < r->way + r->ways
	       && (metres < types[p->look].radius || (metres < 5000 && abs((int16_t)(towards(p, along, side) - p->track)) > (int)DEG(80)))) {
		p->way++;
		p->rest = r->leaving ? 0 : rest_of(t, r, p->way, types[p->look].slow);
		way_at(t, p->way, &along, &side, &height);
		metres = between(M(p->along), M(p->side), along, side);
	}
	p->aim = towards(p, along, side);
	p->want = t->scene->way[p->way].knots;
	steps = seconds(metres, p->knots > 100 * 256 ? p->knots / 256 : 100) * FLIGHT_HZ + 1;
	p->rise = (height * 256 - p->height) / steps;
	if (metres < types[p->look].radius && p->way + 1 == r->way + r->ways)
		p->way++;                       /* the last */
}

/* Put an airliner on a way in, so many seconds from the runway, or where the route begins if that
 * is nearer. 0 = there is no route or no room among the others. */
static int bring_in(traffic_t *t, int i, int32_t eta)
{
	plane_t *p = &t->plane[i];
	const int route = pick_route(t, 0);
	int32_t along, side, height, along2, side2, height2, whole, part, leg;
	int k, way = 0;

	pick_liner(t, p);
	if (route < 0) {        /* straight in, if there is an ILS */
		if (!t->runway.ils || t->runway.length < JET_ROOM)
			return 0;
		whole = seconds(9000, types[p->look].slow) + seconds(-JET_FROM - 9000, types[p->look].fast);
	} else {
		way = t->scene->route[route].way;
		whole = rest_of(t, &t->scene->route[route], way, types[p->look].slow);
	}
	if (eta > whole)
		eta = whole;
	for (k = 0; k < t->coming_in; k++)
		if (labs(t->eta[t->order[k]] - eta) < APART)
			return 0;
	t->eta[i] = eta;
	if (route < 0) {
		begin(p, FLY_FINAL, JET_FROM, 0, types[p->look].high, 0, types[p->look].fast);
		p->route = -1;
		return 1;
	}
	/* between which points is that? */
	while (way + 2 < t->scene->route[route].way + t->scene->route[route].ways
	       && rest_of(t, &t->scene->route[route], way + 1, types[p->look].slow) > eta)
		way++;
	way_at(t, way, &along, &side, &height);
	way_at(t, way + 1, &along2, &side2, &height2);
	whole = rest_of(t, &t->scene->route[route], way, types[p->look].slow);
	leg = whole - rest_of(t, &t->scene->route[route], way + 1, types[p->look].slow);
	part = leg > 0 ? (whole - eta) * 256 / leg : 0;
	part = part > 255 ? 255 : part;
	begin(p, FLY_ROUTE, along + (along2 - along) * part / 256, side + (side2 - side) * part / 256, height + (height2 - height) * part / 256,
	      0, (int)t->scene->way[way + 1].knots);
	p->track = towards(p, along2, side2);
	p->route = route;
	p->way = way + 1;
	p->rest = rest_of(t, &t->scene->route[route], way + 1, types[p->look].slow);
	aim_at(t, p);
	return 1;
}

static void next_liner(traffic_t *t)
{
	int i;

	if ((int32_t)(t->steps - t->next) < 0 || t->changing)
		return;
	t->next = t->steps + 10 * FLIGHT_HZ;    /* if there is no room now */
	for (i = t->lights; i < TRAFFIC; i++)
		if (t->plane[i].leg == FLY_GONE) {
			if (bring_in(t, i, INT32_MAX))
				t->next = t->steps + (uint32_t)(t->every / 2 + chance(t, t->every)) * FLIGHT_HZ;
			return;
		}
}

/* Somebody is on final between it and the runway. */
static int32_t next_on_final(const traffic_t *t, int i)
{
	const int32_t out = out_of(t, i);
	int32_t least = INT32_MAX;
	int k;

	for (k = 0; k <= TRAFFIC; k++)
		if (k != i && on_final(t, k) && out_of(t, k) > 0 && out_of(t, k) < out && out - out_of(t, k) < least)
			least = out - out_of(t, k);
	return least;
}

static int behind_on_final(const traffic_t *t, int i) { return next_on_final(t, i) != INT32_MAX; }
static int closing_up(const traffic_t *t, int i) { return next_on_final(t, i) < 2000; }

/* Somebody taxiing just ahead. */
static int queue_ahead(const traffic_t *t, int i)
{
	int k;

	for (k = 0; k < TRAFFIC; k++) {
		const int32_t by = M(t->plane[i].along - t->plane[k].along);

		if (k != i && (t->plane[k].leg == FLY_TAXI || t->plane[k].leg == FLY_HOLD) && by >= 0 && by < 80
		    && labs(M(t->plane[i].side - t->plane[k].side)) < 60)
			return 1;
	}
	return 0;
}

/* Nobody else in the circuit near it. */
static int room_to_join(const traffic_t *t, int i)
{
	int k;

	for (k = 0; k < TRAFFIC; k++) {
		const plane_t *q = &t->plane[k];

		if (k != i && flies(q) && q->leg != FLY_JOIN && q->leg != FLY_FINAL
		    && near_to(q, M(t->plane[i].along), M(t->plane[i].side), 2500))
			return 0;
	}
	return 1;
}

/* The height that is free over the airliners that circle, or 0. */
static fix8 over_stack(const traffic_t *t, int i)
{
	fix8 top = 0;
	int k;

	for (k = 0; k < TRAFFIC; k++)
		if (k != i && t->plane[k].leg == FLY_ORBIT && liner(t, k) && number_of(t, k) < number_of(t, i) && t->plane[k].height + FIX8(300) > top)
			top = t->plane[k].height + FIX8(300);
	return top;
}

/* What each does next: a few times a second. */
static void decide(traffic_t *t, int i)
{
	const type_t *y = &types[t->plane[i].look];
	plane_t *p = &t->plane[i];
	const int32_t along = M(p->along), side = M(p->side);
	const int number = number_of(t, i);

	switch (p->leg) {
	case FLY_ROUTE:
		if (on_route(t, p)) {
			aim_at(t, p);
			if (p->height + p->rise * 1500 < over_stack(t, i))      /* over those who wait */
				p->rise = p->height < over_stack(t, i) ? y->up : 0;
			if (spare(t, i) < -25 && t->eta[i] - joins_at(t, p, NULL) < 40) {
				p->leg = FLY_ORBIT;     /* before it joins, not beside somebody */
				p->turned = 0;
			} else if (spare(t, i) < 0)     /* slower, for room */
				p->want = p->want * 4 / 5 > y->slow ? p->want * 4 / 5 : y->slow;
		} else if (spare(t, i) < -25 && -along > 7000) {
			p->leg = FLY_ORBIT;
			p->turned = 0;
		} else
			p->leg = FLY_FINAL;
		break;
	case FLY_OUT:
		aim_at(t, p);
		if (p->way == t->scene->route[p->route].way + t->scene->route[p->route].ways)
			p->leg = FLY_GONE;
		break;
	case FLY_JOIN:
		if (near_to(p, t->runway.length / 2, -WIDE, 500) && room_to_join(t, i))
			p->leg = FLY_DOWNWIND;
		break;
	case FLY_DOWNWIND:
		if (along < TURN_IN && !t->changing && (!t->promised || t->patience > PATIENCE) && spare(t, i) >= 0
		    && (number < 2 || turned_in(t, t->order[number - 2])))
			p->leg = FLY_BASE;
		else if (along < TOO_FAR) {
			p->leg = FLY_ORBIT;
			p->turned = 0;
		}
		break;
	case FLY_ORBIT:
		if (p->turned >= 65536 - (int)DEG(20))
			p->leg = !y->liner ? FLY_DOWNWIND : on_route(t, p) ? FLY_ROUTE : FLY_FINAL;
		break;
	case FLY_BASE:
		if (-side < y->radius)
			p->leg = FLY_FINAL;
		break;
	case FLY_FINAL:
		if (y->liner && behind_on_final(t, i) && spare(t, i) < -25 && -along > ROOM_TO_CIRCLE) {
			p->leg = FLY_ORBIT;     /* there is no overtaking */
			p->turned = 0;
		} else if (y->liner && along < 0 && behind_on_final(t, i) && closing_up(t, i))
			go_round(t, i);
		else if (along > -y->decide && along < 0 && p->height > p->floor
		    && (traffic_on_runway(t) >= 0 || t->on_runway || number != 1 || p->height > (TOUCH - along) * 53 / 4 + FIX8(60)))
			go_round(t, i);
		else if (!p->cleared && number == 1 && (!t->promised || t->behind == i) && t->eta[i] < 70 && traffic_on_runway(t) < 0 && !t->on_runway) {
			p->cleared = 1;
			say(t, "%s, RUNWAY %s, CLEARED TO LAND", p->call, t->runway.name);
		}
		break;
	case FLY_LANDED:
		if (p->knots <= 20 * 256)
			p->leg = FLY_VACATE;
		break;
	case FLY_VACATE:
		if (labs(side) > ASIDE - 20)
			p->leg = FLY_TAXI;
		break;
	case FLY_TAXI:
		if (near_to(p, HOLD_AT, t->aside, 25)) {
			p->leg = FLY_HOLD;
			p->wait = (uint32_t)(30 + t->steps / 64 % 60) * FLIGHT_HZ;
		}
		break;
	case FLY_HOLD:
		if (p->wait > THINK)
			p->wait -= THINK;
		else if (!t->changing && !t->departing && !t->on_runway && traffic_in_way(t, 60) < 0 && soonest(t) > (y->liner ? 110 : 80)) {
			p->leg = FLY_LINE_UP;
			p->route = -1;          /* chosen when it is up */
			say(t, "%s, RUNWAY %s, CLEARED FOR TAKE-OFF", p->call, t->runway.name);
		}
		break;
	case FLY_LINE_UP:
		if (labs(side) < 4 && abs((int16_t)p->track) < (int)DEG(4))
			p->leg = FLY_TAKE_OFF;
		break;
	case FLY_UPWIND:
		if (y->liner) {
			if (along > t->runway.length + 300 && M(p->height) > 250 && p->route < 0)
				p->route = pick_route(t, 1);
			if (p->route >= 0 && along > t->runway.length + 300 && M(p->height) > 250) {
				p->leg = FLY_OUT;
				p->way = t->scene->route[p->route].way;
				aim_at(t, p);
			} else if (along > JET_LEAVES)
				p->leg = FLY_GONE;
		} else if (along > t->runway.length + 300 && M(p->height) > 180)
			p->leg = FLY_CROSSWIND;
		break;
	case FLY_CROSSWIND:
		if (-side > WIDE - y->radius)
			p->leg = FLY_DOWNWIND;
		break;
	}
}

static void step(traffic_t *t, int i)
{
	const type_t *y = &types[t->plane[i].look];
	plane_t *p = &t->plane[i];
	const int air = flies(p);
	const int32_t out = TOUCH - M(p->along), slope = (p->along < TOUCH * 256 ? out : 0) + labs(M(p->side));
	int32_t want_knots = y->fast, most = air ? y->turn : 73, want, by, ground;
	fix8 want_height = y->high * 256;
	angle_t track = p->track;

	if (p->leg == FLY_GONE)
		return;
	switch (p->leg) {
	case FLY_ROUTE:
	case FLY_OUT:
		track = p->aim;
		want_knots = p->want;
		break;
	case FLY_JOIN:
		track = towards(p, t->runway.length / 2, -WIDE);
		break;
	case FLY_DOWNWIND:
		track = line(p, -WIDE, 1, DEG(1) / 8);
		break;
	case FLY_ORBIT:
		if (y->liner)
			want_height = p->height;
		/* round and round: away from the runway, or from the way in to it */
		track = (angle_t)(p->track + (y->liner && p->side < 0 ? -0x3000 : 0x3000));
		p->turned += abs(p->turning);
		break;
	case FLY_BASE:
		track = DEG(90);
		want_knots = (y->fast + y->slow) / 2;
		break;
	case FLY_FINAL:
		track = line(p, 0, 0, DEG(1) / 8);
		want_knots = out > 9000 && !p->slower ? y->fast : y->slow;
		break;
	case FLY_LANDED:
		track = line(p, 0, 0, DEG(1));
		want_knots = 15;
		break;
	case FLY_VACATE:
		track = t->aside > 0 ? DEG(90) : DEG(270);
		want_knots = 15;
		break;
	case FLY_TAXI:
		track = towards(p, HOLD_AT, t->aside);
		want_knots = queue_ahead(t, i) ? 0 : 20;
		break;
	case FLY_HOLD:
		want_knots = 0;
		break;
	case FLY_LINE_UP:
		track = M(p->side) > 25 ? DEG(270) : M(p->side) < -25 ? DEG(90) : line(p, 0, 0, DEG(3));
		want_knots = 12;
		break;
	case FLY_TAKE_OFF:
	case FLY_UPWIND:
		track = line(p, 0, 0, DEG(1) / 4);
		break;
	case FLY_CROSSWIND:
		track = DEG(270);
		break;
	}
	/* turn that way, and bank for it */
	want = (int16_t)(track - p->track) / 25;
	want = want > most ? most : want < -most ? -most : want;
	p->turning += want > p->turning ? 1 : want < p->turning ? -1 : 0;
	if (!air)
		p->turning = p->knots > 256 ? want : 0;
	p->track = (angle_t)(p->track + p->turning);

	/* speed */
	by = want_knots * 256 - p->knots;
	most = air ? 10 : by > 0 ? y->gain : y->brake;
	p->knots += by > most ? most : by < -most ? -most : by;
	ground = p->knots - (air ? p->ahead * 256 : 0);
	ground = (air && ground < 20 * 256 ? 20 * 256 : ground) * 674 / 65536;          /* fix8 a step */
	p->along += fx_mul14(ground, fx_cos(p->track));
	p->side += fx_mul14(ground, fx_sin(p->track));

	/* height */
	if (!air) {
		p->height = p->floor;
		if (p->leg == FLY_TAKE_OFF && p->knots + p->ahead * 256 > y->lift * 256) {
			p->leg = FLY_UPWIND;
			p->knots += p->ahead * 256;
			p->round = 0;
			leaves_wake(t, i, &t->gone);
		}
		return;
	}
	if ((p->leg == FLY_BASE || p->leg == FLY_FINAL) && slope * 53 / 4 < want_height)
		want_height = slope * 53 / 4;                   /* 3 degrees */
	if (p->leg == FLY_JOIN)
		want_height += FIX8(150 * (i + 1));             /* one above another, until there is room */
	if (y->liner && p->leg == FLY_FINAL && want_height > p->height)
		want_height = p->height;                        /* it meets the slope from below */
	if (p->leg == FLY_ROUTE || p->leg == FLY_OUT)
		want_height = p->height + (p->rise > 80 ? 80 : p->rise < -60 ? -60 : p->rise);
	if (p->leg == FLY_UPWIND && y->liner)
		want_height = FIX8(2400);
	if (p->leg == FLY_FINAL && out < 400)
		want_height = p->floor - 256;                   /* down */
	else if (p->leg != FLY_FINAL && want_height < p->floor + FIX8(150))
		want_height = p->floor + FIX8(150);             /* over the hills */
	by = want_height - p->height;
	p->height += p->leg == FLY_ROUTE || p->leg == FLY_OUT ? by : by > y->up ? y->up : by < -y->down ? -y->down : by;
	if (p->leg == FLY_FINAL && p->height <= p->floor) {
		p->leg = FLY_LANDED;
		leaves_wake(t, i, &t->landed);
		p->cleared = 0;
		p->knots -= p->ahead * 256;
	}
}

/* The ground under one, and the wind. */
static void feel(traffic_t *t, const scene_t *s, const flight_t *f, int i)
{
	plane_t *p = &t->plane[i];
	const vec3 at = place(&t->runway, p, 0);
	ground_t g;

	if (p->leg == FLY_GONE)
		return;
	if (ground_find(s, at.x, at.y, &g))
		p->floor = ground_height(&g, at.x, at.y) - t->runway.at.z + aircraft_wheels(p->look);
	wind_on(&f->weather, (angle_t)(t->runway.course + p->track), &p->ahead, &p->across);
}

/* ---- the airfield */

static void use_runway(traffic_t *t, const scene_t *s, const runway_t *r)
{
	const int16_t sn = fx_sin(r->course), c = fx_cos(r->course);
	ground_t g;

	t->runway = *r;
	/* where they land */
	if (ground_find(s, r->at.x + TOUCH * sn / 64, r->at.y + TOUCH * c / 64, &g))
		t->runway.at.z = ground_height(&g, r->at.x + TOUCH * sn / 64, r->at.y + TOUCH * c / 64);
}

/* Those in the air join again and those on the ground taxi to the new beginning. */
static void change_runway(traffic_t *t, const scene_t *s, const runway_t *r)
{
	const runway_t old = t->runway;
	int i;

	use_runway(t, s, r);
	/* the same runway the other way: its other side is where they are */
	if (abs((int16_t)(r->course - old.course)) > 0x4000)
		t->aside = -t->aside;
	for (i = 0; i < TRAFFIC; i++) {
		plane_t *p = &t->plane[i];
		const vec3 at = place(&old, p, old.at.z);
		const int air = flies(p);
		int32_t side;

		if (p->leg == FLY_GONE)
			continue;
		p->along = -out_from(&t->runway, &at, &side) * 256;
		p->side = side * 256;
		p->height = at.z - t->runway.at.z;
		p->track = (angle_t)(p->track + old.course - t->runway.course);
		p->leg = !air ? FLY_TAXI : p->leg == FLY_OUT ? FLY_OUT : types[p->look].liner ? FLY_GONE : FLY_JOIN;
	}
	t->changing = 0;
}

static int settled(const traffic_t *t)
{
	int i;

	for (i = 0; i < TRAFFIC; i++) {
		const plane_t *p = &t->plane[i];

		if (blocks(p) || p->leg == FLY_VACATE || p->leg == FLY_BASE || p->leg == FLY_FINAL
		    || (p->leg == FLY_ROUTE && t->eta[i] < 300) || (p->leg == FLY_UPWIND && types[p->look].liner && M(p->along) < 9000))
			return 0;
	}
	return !t->final && !t->promised && !t->on_runway;
}

static void watch_wind(traffic_t *t, const scene_t *s, const flight_t *f)
{
	runway_t best;
	int now, then, across;

	if (!choose_runway(&best, s, t->airport, f, 0))
		return;
	wind_on(&f->weather, t->runway.course, &now, &across);
	wind_on(&f->weather, best.course, &then, &across);
	t->changing = strcmp(best.name, t->runway.name) && then >= now + 5;
	if (t->changing && settled(t))
		change_runway(t, s, &best);
}

/* The nearest with a tower. */
static void find_airport(traffic_t *t, const scene_t *s, const flight_t *f)
{
	const airport_t *best = NULL;
	int32_t least = WAKES;
	runway_t r;
	int32_t right;
	uint32_t i;
	int k;

	if (t->airport && level_distance(&f->pos, &t->airport->pos) < SLEEPS)
		least = level_distance(&f->pos, &t->airport->pos) - 3 * MILE;   /* it stays, unless another is much nearer */
	for (i = 0; i < s->airports; i++) {
		const airport_t *a = &s->airport[i];

		for (k = 0; k < a->channels; k++)
			if (strstr(s->channel[a->channel + k].name, "TOWER") && a != t->airport
			    && level_distance(&f->pos, &a->pos) < least) {
				least = level_distance(&f->pos, &a->pos);
				best = a;
			}
	}
	if (!best && t->airport && level_distance(&f->pos, &t->airport->pos) >= SLEEPS)
		t->airport = NULL;
	if (!best || !choose_runway(&r, s, best, f, 0))
		return;
	t->airport = best;
	t->coming_in = t->changing = 0;
	t->gone.at = t->landed.at = 0;
	/* across the runway from us, if we are waiting beside it */
	out_from(&r, &f->pos, &right);
	t->aside = f->on_ground && right > 0 ? -ASIDE : ASIDE;
	use_runway(t, s, &r);
	k = (int)(flights_to(s, best) * 10 / (s->hours ? s->hours : 1));        /* tenths an hour */
	t->lights = k < FEW ? 2 : 0;
	t->every = 36000 / (k > FEWEST * 10 ? k : FEWEST * 10);
	memset(t->plane, 0, sizeof t->plane);
	if (t->lights) {
		static const char *const names[][2] = { { "CESSNA", "G-BOAT" }, { "PIPER", "G-TREE" } };

		for (k = 0; k < 2; k++) {
			t->plane[k].look = k ? LOOK_LOW_WING : LOOK_HIGH_WING;
			strcpy(t->plane[k].name, names[k][0]);
			strcpy(t->plane[k].call, names[k][1]);
		}
		begin(&t->plane[0], FLY_DOWNWIND, r.length, -WIDE, types[LOOK_HIGH_WING].high, 180, types[LOOK_HIGH_WING].fast);
		begin(&t->plane[1], FLY_HOLD, HOLD_AT, t->aside, 0, t->aside > 0 ? 270 : 90, 0);
		t->plane[1].wait = 60 * FLIGHT_HZ;
	} else {
		pick_liner(t, &t->plane[0]);
		begin(&t->plane[0], FLY_HOLD, HOLD_AT, t->aside, 0, t->aside > 0 ? 270 : 90, 0);
		t->plane[0].wait = 60 * FLIGHT_HZ;
		/* some are on their way in already */
		for (k = 1; k < 4; k++)
			if (!bring_in(t, k, k * t->every))
				t->plane[k].leg = FLY_GONE;
	}
	t->next = t->steps + (uint32_t)(t->lights ? 30 : t->every / 2) * FLIGHT_HZ;
	for (k = 0; k < TRAFFIC; k++)
		feel(t, s, f, k);
}

void traffic_open(traffic_t *t)
{
	int i;

	memset(t, 0, sizeof *t);
	for (i = 0; i < TRAFFIC; i++)
		traffic_pose(i, LOOK_JET, NULL);        /* it has the most corners */
}

void traffic_update(traffic_t *t, const scene_t *s, const flight_t *f, uint32_t ms)
{
	int i;

	t->scene = s;
	for (t->due += ms; t->due >= 1000 / FLIGHT_HZ; t->due -= 1000 / FLIGHT_HZ) {
		if (t->steps++ % (5 * FLIGHT_HZ) == 0) {
			find_airport(t, s, f);
			if (t->airport)
				watch_wind(t, s, f);
		}
		if (!t->airport)
			continue;
		t->patience = t->promised ? t->patience + 1 : 0;
		if (t->steps % THINK == 0) {
			traffic_sort(t, f);
			next_liner(t);
			for (i = 0; i < TRAFFIC; i++) {
				/* near the ground often */
				if (t->plane[i].height < t->plane[i].floor + FIX8(60) || t->steps % 100 == 0)
					feel(t, s, f, i);
				t->plane[i].slower = t->plane[i].leg == FLY_FINAL && spare(t, i) < 0;
				decide(t, i);
			}
		}
		for (i = 0; i < TRAFFIC; i++)
			step(t, i);
	}
}

/* ---- for the eye */

void traffic_pose(int n, int look, const camera_t *at)
{
	mover_t *m = &traffic_mover[n];
	int l;

	m->shown = at != NULL;
	if (at)
		m->at = *at;
	m->object.radius = aircraft_radius(look);
	for (l = 0; l < LODS; l++)
		m->object.lod[l] = *aircraft_mesh(look);
}

void traffic_show(const traffic_t *t, const vec3 *eye)
{
	int i;

	for (i = 0; i < TRAFFIC; i++) {
		const plane_t *p = &t->plane[i];
		camera_t c;

		if (!traffic_position(t, i, &c.pos) || level_distance(eye, &c.pos) > SEEN) {
			traffic_mover[i].shown = 0;
			continue;
		}
		c.heading = (angle_t)(t->runway.course + p->track);
		c.pitch = c.roll = 0;
		if (flies(p)) {
			/* into the wind, and the wings as the turn needs them */
			c.heading = (angle_t)(c.heading + p->across * 256 * (int)DEG(57) / (p->knots + 256));
			c.roll = (angle_t)(p->turning * (int)DEG(25) / types[p->look].turn);
			c.pitch = p->leg == FLY_UPWIND || (p->leg == FLY_OUT && p->rise > 8) ? DEG(7) : p->leg == FLY_FINAL ? DEG(1) : 0;
		}
		traffic_pose(i, p->look, &c);
	}
}

int traffic_near(const traffic_t *t, const flight_t *f)
{
	int i;

	for (i = 0; i < TRAFFIC; i++) {
		const int leg = t->plane[i].leg;
		vec3 at;

		if ((leg < FLY_LANDED || leg >= FLY_TAKE_OFF) && traffic_position(t, i, &at) && level_distance(&f->pos, &at) < 1852
		    && labs(f->pos.z - at.z) < FIX8(152))
			return i;
	}
	return -1;
}
