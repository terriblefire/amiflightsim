#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/atc.h"

#define MILE   1852
#define RADIO_RANGE (45 * MILE)
#define US     "G-IG"
#define US_ALL "G-AMIG"                 /* on the first call */
#define FEET(z) ((z) / 64 * 105 / 128)
#define DEGREES(a) ((int)(((uint32_t)(a) * 360 + 32768) >> 16))
#define ANGLE(d) ((angle_t)((int32_t)(d) * 65536 / 360))

enum { TAKE_OFF_CIRCUIT, TAKE_OFF_LEAVING, DOWNWIND, FINAL, JOIN, GO_AROUND, TRANSIT, VECTORS, OWN_NAV, HOMING, HANDOVER, CANCEL,
       CHECK_IN, READ_BACK, SAY_AGAIN, FIELD_INFO, RADIO_CHECK, MAYDAY, ORBIT_DONE, REQUEST,
       /* and then one of these */
       ASK_LEAVE, ASK_FULL_STOP, ASK_CIRCUITS, ASK_VECTORS, ASK_ORBIT, ASK_VISUAL, ASK_DIVERT, ASK_CANCEL, DISREGARD,
       OPEN_PLAN, CANCEL_IFR, CALLS };

static const char *const calls[CALLS] = {
	"READY FOR DEPARTURE, CIRCUITS", "READY FOR DEPARTURE, LEAVING", "DOWNWIND TO LAND", "FINAL", "REQUEST JOIN AND LANDING",
	"GOING AROUND", "REQUEST ZONE TRANSIT", "REQUEST VECTORS FOR THE ILS", "REQUEST APPROACH, OWN NAVIGATION",
	"REQUEST HEADING TO THE FIELD", "REQUEST HANDOVER", "CANCEL APPROACH", "CHECK IN", "READ BACK", "SAY AGAIN", "REQUEST AIRFIELD INFORMATION",
	"RADIO CHECK", "MAYDAY, ENGINE TROUBLE", "ORBIT COMPLETE", "CONTACT WITH REQUEST",
	"LEAVE THE CIRCUIT", "FULL STOP LANDING", "CIRCUITS, TOUCH AND GO", "VECTORS FOR THE ILS", "ORBIT HERE", "VISUAL APPROACH",
	"DIVERT TO THE GPS DESTINATION", "CANCEL DEPARTURE", "DISREGARD",
	"OPEN IFR FLIGHT PLAN", "CANCEL IFR, GO VFR",
};

/* ---- talking */

static void queue_text(atc_t *a, int who, const char *format, va_list args)
{
	if (a->text[0] && a->who == ATC_OTHERS)
		a->until = a->now;              /* we are not to wait for others */
	if (a->queued == (int)(sizeof a->queue / sizeof a->queue[0]))
		return;
	vsnprintf(a->queue[a->queued].text, ATC_TEXT, format, args);
	a->queue[a->queued++].who = who;
}

static void we_say(atc_t *a, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	queue_text(a, ATC_WE, format, args);
	va_end(args);
}

static void they_say(atc_t *a, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	queue_text(a, ATC_THEY, format, args);
	va_end(args);
}

static void queue_others(atc_t *a, const char *text)
{
	snprintf(a->queue[0].text, ATC_TEXT, "%s", text);
	a->queue[0].who = ATC_OTHERS;
	a->queued = 1;
}

/* Something that must be read back: "G-IG, " goes in front. */
static void order(atc_t *a, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	vsnprintf(a->order, ATC_TEXT, format, args);
	va_end(args);
	they_say(a, US ", %s", a->order);
	a->read_back = 1;
	a->ifr.given = 0;               /* it was the last order, if it was that */
	a->asked = a->now;
}

/* ---- places */

/* Its runway stays ours, whichever is in use. */
static int on_approach(const atc_t *a)
{
	return a->doing == ATC_VECTORS || a->doing == ATC_OWN_NAV || a->doing == ATC_ILS;
}

static int32_t channel_of(const scene_t *s, const airport_t *a, int kind);

/* The runway in use. */
static void use_runway(atc_t *a, const traffic_t *t, const scene_t *s, const flight_t *f)
{
	if (t && t->airport == a->airport)
		a->runway = t->runway;
	else
		choose_runway(&a->runway, s, a->airport, f, 0);
}

static int kind_of(const scene_t *s, const airport_t *a, const channel_t *c)
{
	if (strstr(c->name, "TOWER"))
		return ATC_TOWER;
	if (strstr(c->name, "APPROACH") || strstr(c->name, "RADAR"))
		return ATC_APPROACH;
	if (strstr(c->name, "GROUND"))
		return ATC_GROUND;
	if (strstr(c->name, "FIRE"))
		return ATC_NOBODY;
	/* where there is a tower, information is a recording */
	return strstr(c->name, "INFO") && channel_of(s, a, ATC_TOWER) ? ATC_ATIS : ATC_RADIO;
}

static int32_t channel_of(const scene_t *s, const airport_t *a, int kind)
{
	int i;

	for (i = 0; i < a->channels; i++) {
		const channel_t *c = &s->channel[a->channel + i];

		if (kind == ATC_TOWER ? strstr(c->name, "TOWER") != NULL : kind_of(s, a, c) == kind)
			return c->khz;
	}
	return 0;
}

static void listen(atc_t *a, const traffic_t *t, const gps_t *g, const scene_t *s, const flight_t *f)
{
	const airport_t *best = NULL;
	int32_t least = INT32_MAX;
	int kind = ATC_NOBODY, k;
	uint32_t i;

	for (i = 0; i < s->airports; i++) {
		const airport_t *p = &s->airport[i];
		vec3 mast = p->pos;

		mast.z += FIX8(20);
		for (k = 0; k < p->channels; k++)
			if (s->channel[p->channel + k].khz == g->com && nav_distance(&f->pos, &mast) < least
			    && nav_receives(&f->pos, &mast, RADIO_RANGE)) {
				least = nav_distance(&f->pos, &mast);
				best = p;
				kind = kind_of(s, p, &s->channel[p->channel + k]);
			}
	}
	if (best == a->airport && kind == a->kind && a->com == g->com)
		return;
	if (best != a->airport)
		a->doing = a->waiting = a->coming = ATC_IDLE;
	if (best != a->airport || kind == ATC_TOWER)
		a->wants_vectors = 0;
	a->requesting = a->wanted = a->orbiting = 0;
	a->airport = best;
	a->kind = best ? kind : ATC_NOBODY;
	a->com = g->com;
	a->met = a->queued = a->atis = a->read_back = a->contact = a->next = a->ifr.given = 0;
	a->order[0] = 0;                /* it was the last one's */
	a->handed_on = 0;
	if (a->kind == ATC_TOWER && a->doing == ATC_LEAVING && !f->on_ground)
		a->doing = ATC_IDLE;    /* back again */
	a->tuned = a->now;
	a->heading = a->feet = -1;
	a->text[0] = 0;
	if (best && !on_approach(a))
		use_runway(a, t, s, f);
}

/* "PRESTWICK TOWER" */
static const char *name_of(const atc_t *a, char *s)
{
	static const char *const kinds[] = { "", "INFORMATION", "TOWER", "APPROACH", "GROUND", "RADIO" };

	snprintf(s, 48, "%.23s %s", a->airport->name, kinds[a->kind]);
	return s;
}

static const char *wind_text(const flight_t *f, char *s)
{
	const wind_t *w = &f->weather;

	if (w->at[0].knots < 2)
		strcpy(s, "WIND CALM");
	else
		snprintf(s, 48, "WIND %03d DEGREES %d KNOTS%s", w->at[0].from ? w->at[0].from : 360, w->at[0].knots, w->gusts ? " GUSTING" : "");
	return s;
}

/* A burst that was put somewhere is for the pilot to find. */
static const char *shear_text(const flight_t *f)
{
	return f->weather.shear || (f->weather.burst && !f->weather.hidden) ? ", WINDSHEAR REPORTED ON FINAL" : "";
}

/* ---- radar vectors */

/* The heading that makes good a track in this wind. */
static int steer(const flight_t *f, int track)
{
	const angle_t t = ANGLE(track);
	const int32_t across = fx_mul14(f->wind[0], fx_cos(t)) - fx_mul14(f->wind[1], fx_sin(t));
	const int32_t speed = f->airspeed > 40 * 64 / 2 ? f->airspeed : 40 * 64 / 2;    /* 1/64 m/s */

	track -= (int)((across >> 10) * 57 / speed);
	track = (track + 720 + 2) / 5 * 5 % 360;
	return track ? track : 360;
}

/* Feet, by 500, that clear the ground by 1000 for the next miles that way and to both sides. */
static int safe_feet(const scene_t *s, const flight_t *f, int heading)
{
	fix8 top = 0;
	int i, side;

	for (i = 0; i <= 5; i++)
		for (side = -1; side <= 1; side++) {
			const angle_t h = ANGLE(heading);
			const int32_t ahead = i * MILE, across = side * MILE;
			ground_t g;
			fix8 x = f->pos.x + (fx_mul14(ahead, fx_sin(h)) + fx_mul14(across, fx_cos(h))) * 256;
			fix8 y = f->pos.y + (fx_mul14(ahead, fx_cos(h)) - fx_mul14(across, fx_sin(h))) * 256;
			fix8 z;

			if (!ground_find(s, x, y, &g))
				continue;
			z = ground_height(&g, x, y);
			top = z > top ? z : top;
		}
	return (int)(FEET(top) + 1000 + 499) / 500 * 500;
}

/* On the ILS: near its line and going along it, not just turning through it. */
#define SETTLED 5000
static int32_t ils_width(const runway_t *r, int32_t out)
{
	return (out + r->length) / 40 + 30;     /* metres to a side */
}

enum { LEG_NONE, LEG_DOWNWIND, LEG_BASE, LEG_CLOSE };

/* Round to the ILS: out past the final fix, across, and onto it at 30 degrees. */
static void vector(atc_t *a, const traffic_t *t, const scene_t *s, const flight_t *f)
{
	const procedure_t *ils = a->runway.ils;
	const int course = DEGREES(a->runway.course);
	int32_t right, out = out_from(&a->runway, &f->pos, &right), off = labs(right), final;
	const int side = right > 0 ? 1 : -1;            /* +: we are on the right, and turn left onto it */
	int leg, track, heading, feet, low;

	final = level_distance(&ils->at[APP_FINAL].pos, &a->runway.at);
	if (out - off * 7 / 4 >= final + MILE && out < final + 9 * MILE)
		leg = LEG_CLOSE;
	else if (out >= final + 5 * MILE || (a->leg == LEG_BASE && out >= final + 3 * MILE))
		leg = LEG_BASE;
	else
		leg = LEG_DOWNWIND;
	/* further out, for room behind the one ahead */
	if (t && (a->leg == LEG_NONE || a->leg == LEG_DOWNWIND) && leg != LEG_DOWNWIND && traffic_spare(t) < 0 && out < final + 8 * MILE)
		leg = LEG_DOWNWIND;
	if (a->leg == LEG_CLOSE && out > final)
		leg = LEG_CLOSE;                /* no way back from that one */

	if (leg == LEG_CLOSE)
		/* 30 degrees onto it, less when nearly there */
		track = course - side * (off > 2 * ils_width(&a->runway, out) ? 30 : 15);
	else if (leg == LEG_BASE)
		/* far out it also brings us nearer */
		track = course - side * (out < final + 9 * MILE ? 90 : off > 3 * MILE ? 45 : off / (MILE / 10));
	else
	{
		/* along a line 4 miles to the side */
		int in = (4 * MILE - off) / (MILE / 12);

		in = in > 40 ? 40 : in < -30 ? -30 : in;
		track = course + 180 - side * in;
	}
	heading = steer(f, (track + 720) % 360);

	feet = (int)FEET(ils->at[APP_LEFT].pos.z > ils->at[APP_RIGHT].pos.z ? ils->at[APP_LEFT].pos.z : ils->at[APP_RIGHT].pos.z);
	feet = (feet + 50) / 100 * 100;
	if (leg == LEG_CLOSE && off < 3 * MILE)
		feet = (int)(FEET(ils->at[APP_TURN].pos.z) + 50) / 100 * 100;   /* checked with the approach */
	else {
		low = safe_feet(s, f, heading);
		feet = low > feet ? low : feet;
	}

	/* not every little thing, and one at a time */
	if (a->heading >= 0 && a->now - a->told < (feet > a->feet ? 5000u : 20000u))
		return;
	if (a->heading >= 0 && leg == a->leg && abs((int16_t)(ANGLE(heading) - ANGLE(a->heading))) < (leg == LEG_CLOSE ? (int)DEG(9) : (int)DEG(14)) && feet == a->feet)
		return;
	{
		char turn[32] = "", height[40] = "";
		const int by = (int16_t)(ANGLE(heading) - f->cam.heading);

		if (abs(by) > (int)DEG(4))
			snprintf(turn, sizeof turn, "TURN %s HEADING %03d", by < 0 ? "LEFT" : "RIGHT", heading);
		else
			snprintf(turn, sizeof turn, "CONTINUE HEADING %03d", heading);
		if (feet != a->feet)
			snprintf(height, sizeof height, ", %s ALTITUDE %d FEET", FEET(f->pos.z) > feet + 100 ? "DESCEND" :
			         FEET(f->pos.z) < feet - 100 ? "CLIMB" : "MAINTAIN", feet);
		if (leg == LEG_CLOSE && a->leg != LEG_CLOSE)
			order(a, "%s%s, CLEARED ILS APPROACH RUNWAY %s, REPORT ESTABLISHED", turn, height, a->runway.name);
		else
			order(a, "%s%s", turn, height);
	}
	a->leg = leg;
	a->heading = heading;
	a->feet = feet;
	a->told = a->checked = a->now;
}

/* Not where they said? */
static void check_obeyed(atc_t *a, const flight_t *f)
{
	const int32_t more = a->feet - flight_feet(f), climb = flight_climb(f);

	if (a->heading < 0 || a->now - a->told < 45000 || a->now - a->checked < 40000 || a->queued || a->text[0])
		return;
	a->checked = a->now;
	if (abs((int16_t)(ANGLE(a->heading) - f->cam.heading)) > (int)DEG(20))
		they_say(a, US ", CHECK YOUR HEADING, IT SHOULD BE %03d", a->heading);
	else if (labs(more) > 300 && (more > 0 ? climb < 100 : climb > -100))   /* and not on the way there */
		they_say(a, US ", CHECK YOUR ALTITUDE, IT SHOULD BE %d FEET", a->feet);
}

static int established(const atc_t *a, const flight_t *f)
{
	int32_t right, out = out_from(&a->runway, &f->pos, &right);

	return out > 0 && out < 15 * MILE && labs(right) < ils_width(&a->runway, out)
	       && abs((int16_t)(flight_track(f) - a->runway.course)) < (int)DEG(20);
}

/* The controllers there: the first of them that it has. */
static int first_call(const scene_t *s, const airport_t *p)
{
	return channel_of(s, p, ATC_APPROACH) ? ATC_APPROACH : channel_of(s, p, ATC_TOWER) ? ATC_TOWER : ATC_NOBODY;
}

static void hand_on(atc_t *a, const scene_t *s, const airport_t *p, int kind)
{
	const int32_t khz = channel_of(s, p, kind);

	if (!khz)
		return;
	order(a, "CONTACT %.23s %s %ld.%03ld", p->name, kind == ATC_TOWER ? "TOWER" : "APPROACH", (long)khz / 1000, (long)khz % 1000);
	a->contact = khz;
	a->heading = a->feet = -1;
	a->handed_on = 1;
}

/* Whose we are next: where the GPS leads, or else the nearest that lies ahead rather than behind.
 * They must be able to hear us. */
static const airport_t *next_airport(const atc_t *a, const gps_t *g, const scene_t *s, const flight_t *f)
{
	const airport_t *best = NULL;
	int32_t least = INT32_MAX;
	uint32_t i;

	for (i = 0; i < s->airports; i++) {
		const airport_t *p = &s->airport[i];
		int32_t far;
		vec3 mast = p->pos;

		mast.z += FIX8(20);
		if (p == a->airport || !first_call(s, p) || !nav_receives(&f->pos, &mast, RADIO_RANGE))
			continue;
		if (gps_destination(g, s) == (int)i)
			return p;
		far = level_distance(&f->pos, &p->pos);
		if (abs((int16_t)(nav_bearing(&f->pos, &p->pos) - flight_track(f))) > (int)DEG(90))
			far *= 3;
		if (far < least) {
			least = far;
			best = p;
		}
	}
	return best;
}

/* We are flying away from this one, and have come nearer to somebody else. */
static void leave_area(atc_t *a, const gps_t *g, const scene_t *s, const flight_t *f)
{
	const airport_t *p;

	if (a->handed_on || a->read_back || a->queued || a->text[0] || (a->doing != ATC_IDLE && a->doing != ATC_LEAVING) || !a->met)
		return;
	if (abs((int16_t)(nav_bearing(&f->pos, &a->airport->pos) - flight_track(f))) < (int)DEG(90))
		return;
	p = next_airport(a, g, s, f);
	if (p && level_distance(&f->pos, &p->pos) < level_distance(&f->pos, &a->airport->pos))
		hand_on(a, s, p, first_call(s, p));
}

/* ---- every frame */

/* Out of the order to land. */
static void stand_down(atc_t *a)
{
	a->may_land = a->waiting = a->coming = a->orbiting = a->down = 0;
}

/* Round again: to land as was meant before. */
static void into_circuit(atc_t *a)
{
	stand_down(a);
	a->full_stop |= a->doing != ATC_CIRCUIT;
	a->doing = ATC_CIRCUIT;
}

static int touch_and_go(const atc_t *a)
{
	return a->doing == ATC_CIRCUIT && !a->full_stop;
}

static void clear_to_land(atc_t *a, const flight_t *f)
{
	char wind[48];

	a->may_land = 1;
	a->waiting = 0;
	order(a, "RUNWAY %s, CLEARED %s, %s%s", a->runway.name, touch_and_go(a) ? "TOUCH AND GO" : "TO LAND", wind_text(f, wind), shear_text(f));
}

/* "NUMBER 2, FOLLOW THE CESSNA ON BASE, 2 O CLOCK, 1 MILE" */
static const char *number_text(const traffic_t *t, const flight_t *f, char s[120])
{
	const int n = t ? traffic_number(t) : 0, ahead = t ? traffic_ahead(t) : -1;
	char what[64];
	vec3 at;

	if (ahead < 0 || ahead == TRAFFIC_US || !traffic_position(t, ahead, &at))
		snprintf(s, 120, "NUMBER 1");
	else {
		const int clock = (int)(((uint32_t)(angle_t)(nav_bearing(&f->pos, &at) - f->cam.heading) * 12 + 32768) >> 16) % 12;
		const long miles = (level_distance(&f->pos, &at) + MILE / 2) / MILE;

		snprintf(s, 120, "NUMBER %d, FOLLOW THE %s, %d O CLOCK, %ld MILE%s", n, traffic_text(t, ahead, what), clock ? clock : 12,
		         miles ? miles : 1, miles > 1 ? "S" : "");
	}
	return s;
}

/* Seconds until we could be off the ground: from the runway, or from beside its beginning, where
 * the holding points are. -1 = we are somewhere else. */
static int time_to_go(const atc_t *a, const flight_t *f)
{
	int32_t right, out = out_from(&a->runway, &f->pos, &right);

	if (labs(right) <= 60)
		return out <= 100 && -out <= a->runway.length ? 60 : -1;
	return labs(right) < 250 && out < 200 && -out < 400 ? 120 : -1;
}

static void clear_to_go(atc_t *a, const traffic_t *t, const flight_t *f)
{
	char wind[48], what[64], close[90] = "";
	int ahead, across, i;

	wind_on(&f->weather, a->runway.course, &ahead, &across);
	for (i = 0; t && t->airport && i < TRAFFIC; i++)
		if (t->plane[i].leg == FLY_FINAL && t->eta[i] < 120)
			snprintf(close, sizeof close, ", NO DELAY, %s", traffic_text(t, i, what));
	a->may_take_off = 1;
	a->waiting = 0;
	order(a, "RUNWAY %s, CLEARED FOR TAKE-OFF, %s%s%s, %s", a->runway.name, wind_text(f, wind),
	      ahead <= -5 ? ", CAUTION TAILWIND" : "", close, a->doing == ATC_CIRCUIT ? "REPORT DOWNWIND" : "NO TURNS BELOW 500 FEET");
}

static int may_land_now(const traffic_t *t)
{
	/* not from far out, where others may still come in between */
	return !t || !t->airport || (traffic_number(t) < 2 && traffic_on_runway(t) < 0 && t->eta[TRAFFIC_US] < 150);
}

static void send_round(atc_t *a, const char *why)
{
	they_say(a, US ", GO AROUND, I SAY AGAIN, GO AROUND%s", why);
	into_circuit(a);
	a->checked = a->now;
}

/* What we were promised, when the others let us. */
static void sequence(atc_t *a, const traffic_t *t, const flight_t *f, int32_t out)
{
	char number[120];

	if (a->waiting == ATC_WAIT_OFF && f->on_ground && traffic_in_way(t, time_to_go(a, f)) < 0)
		clear_to_go(a, t, f);
	else if (a->waiting == ATC_WAIT_BASE && !f->on_ground && traffic_spare(t) >= 0) {
		a->waiting = 0;
		order(a, "TURN BASE NOW, %s, REPORT FINAL", number_text(t, f, number));
	} else if (a->waiting == ATC_WAIT_LAND && !f->on_ground && may_land_now(t))
		clear_to_land(a, f);
	/* too late for those ahead to be gone */
	if (!f->on_ground && a->coming && a->doing != ATC_MAYDAY && out > 0 && out < 600 && t->final && !may_land_now(t))
		send_round(a, ", TRAFFIC ON THE RUNWAY");
	if (t->says && !a->queued && !a->text[0] && !a->read_back)
		queue_others(a, t->said);
	if ((a->doing == ATC_CIRCUIT || a->doing == ATC_JOINING) && !f->on_ground && strcmp(a->runway.name, t->runway.name)) {
		a->runway = t->runway;
		stand_down(a);
		order(a, "THE RUNWAY IN USE IS NOW %s, JOIN DOWNWIND, REPORT DOWNWIND", a->runway.name);
	}
}

static void tower(atc_t *a, traffic_t *t, const scene_t *s, const flight_t *f)
{
	int32_t right, out = out_from(&a->runway, &f->pos, &right);
	const int near = level_distance(&f->pos, &a->airport->pos) < 3 * MILE;

	if (t && t->airport == a->airport)
		sequence(a, t, f, out);

	if (a->was_on_ground && !f->on_ground && near) {
		if (!a->may_take_off && !a->may_land)
			they_say(a, US ", YOU HAVE TAKEN OFF WITHOUT CLEARANCE, REPORT YOUR INTENTIONS");
		a->may_take_off = a->waiting = 0;
	} else if (!a->was_on_ground && f->on_ground && near) {
		if (!a->may_land && !a->may_take_off && a->doing != ATC_MAYDAY)
			they_say(a, US ", YOU HAVE LANDED WITHOUT CLEARANCE, HOLD POSITION");
	}
	if (f->on_ground) {
		a->down = a->may_land;
		if (a->may_land && flight_ground_knots(f) < 20) {
			they_say(a, US ", WELCOME TO %.23s, VACATE WHEN ABLE, REPORT READY FOR DEPARTURE", a->airport->name);
			stand_down(a);
			a->doing = ATC_IDLE;
			a->ifr.filed = 0;
		}
		return;
	}
	if (a->down && a->doing != ATC_MAYDAY && f->pos.z - a->airport->pos.z > FIX8(60)) {     /* and not just bounced */
		into_circuit(a);
		they_say(a, US ", REPORT DOWNWIND");
	}
	if (a->doing == ATC_LEAVING && !a->handed_on && !a->read_back && level_distance(&f->pos, &a->airport->pos) > 5 * MILE / 2)
		hand_on(a, s, a->airport, ATC_APPROACH);
	/* nearly there, not cleared, and gear for landing: no */
	if (a->doing != ATC_IDLE && a->doing != ATC_LEAVING && a->doing != ATC_MAYDAY && !a->may_land && out > 0 && out < MILE * 3 / 4
	    && labs(right) < 200 && flight_feet(f) < 600 && a->now - a->checked > 30000
	    && abs((int16_t)(flight_track(f) - a->runway.course)) < (int)DEG(30) && a->waiting != ATC_WAIT_LAND)
		send_round(a, "");
}

static void recording(atc_t *a, const traffic_t *t, const scene_t *s, const flight_t *f)
{
	const runway_t ours = a->runway;
	char wind[48];

	use_runway(a, t, s, f);
	if (a->atis == 0)
		they_say(a, "THIS IS %.23s INFORMATION ALFA. RUNWAY IN USE %s. SURFACE %s", a->airport->name, a->runway.name, wind_text(f, wind));
	else if (a->atis == 1)
		they_say(a, "VISIBILITY 10 KILOMETRES OR MORE. QNH 1013%s", shear_text(f));
	else if (f->weather.at[2].knots)
		they_say(a, "WIND AT 2000 FEET %03d DEGREES %d KNOTS. ACKNOWLEDGE INFORMATION ALFA ON FIRST CONTACT",
		         f->weather.at[2].from, f->weather.at[2].knots);
	else
		they_say(a, "ACKNOWLEDGE INFORMATION ALFA ON FIRST CONTACT");
	a->atis = (a->atis + 1) % 3;
	if (on_approach(a))
		a->runway = ours;
}

void atc_open(atc_t *a, const flight_t *f)
{
	memset(a, 0, sizeof *a);
	a->heading = a->feet = -1;
	a->was_on_ground = f->on_ground;
}

void atc_file(atc_t *a, const plan_t *plan)
{
	memset(&a->ifr, 0, sizeof a->ifr);
	if (!plan->ifr || !plan->points)
		return;
	a->ifr.filed = 1;
	snprintf(a->ifr.to, sizeof a->ifr.to, "%s", plan->to);
	snprintf(a->ifr.name, sizeof a->ifr.name, "%s", plan->name);
	if (plan->points > 2)
		snprintf(a->ifr.first, sizeof a->ifr.first, "%s", plan->point[1].name);
	if (plan->rnav1 <= 0)           /* those that need RNAV1 we cannot fly */
		snprintf(a->ifr.departure, sizeof a->ifr.departure, "%s", plan->departure);
	a->ifr.feet = plan->feet;
	if (plan->high && a->ifr.feet > plan->high)
		a->ifr.feet = plan->high;
	if (a->ifr.feet < plan->low)
		a->ifr.feet = plan->low;
}

/* What the others must know of us. */
static void tell_traffic(const atc_t *a, traffic_t *t, const flight_t *f)
{
	const int here = t->airport && t->airport == a->airport && !f->on_ground;

	t->first = here && a->doing == ATC_MAYDAY;
	t->cleared = here && a->may_land;
	t->coming = here && !a->orbiting && (a->coming || a->doing == ATC_VECTORS || a->doing == ATC_OWN_NAV || a->doing == ATC_ILS);
	t->departing = t->airport && t->airport == a->airport && f->on_ground && (a->waiting == ATC_WAIT_OFF || a->may_take_off);
	if (t->coming)
		t->ours = a->runway;
	else
		t->ours.length = 0;
}

static void grant(atc_t *a, const gps_t *g, const scene_t *s, const flight_t *f, int item);

void atc_update(atc_t *a, traffic_t *t, const gps_t *g, const scene_t *s, const flight_t *f, uint32_t ms)
{
	a->now += ms;
	listen(a, t, g, s, f);
	if (t)
		tell_traffic(a, t, f);
	if (f->on_ground || !on_approach(a) || !established(a, f))
		a->strayed = a->now;
	if (a->text[0] && (int32_t)(a->now - a->until) >= 0)
		a->text[0] = 0;
	if (!a->text[0] && a->queued && (int32_t)(a->now - a->until) >= 700) {  /* a breath between them */
		memcpy(a->text, a->queue[0].text, ATC_TEXT);
		a->who = a->queue[0].who;
		a->queued--;
		memmove(&a->queue[0], &a->queue[1], sizeof a->queue[0] * (size_t)a->queued);
		a->until = a->now + 2000 + (uint32_t)strlen(a->text) * (a->who == ATC_WE ? 25 : a->who == ATC_THEY ? 60 : 35);
	}
	if (a->kind == ATC_NOBODY || f->crashed) {
		a->was_on_ground = f->on_ground;
		return;
	}
	if (a->read_back && !a->queued && !a->text[0] && a->now - a->asked > 20000) {
		they_say(a, US ", READ BACK: %s", a->order);
		a->asked = a->now;
	}
	if (f->on_ground)
		a->wanted = a->orbiting = 0;
	if (a->wanted && !a->read_back && !a->queued && !a->text[0] && (!t || traffic_near(t, f) < 0))
		grant(a, g, s, f, a->wanted);
	if (a->kind == ATC_ATIS) {
		if (!a->text[0] && !a->queued)
			recording(a, t, s, f);
	} else if (a->kind == ATC_TOWER)
		tower(a, t, s, f);
	else if (a->kind == ATC_APPROACH && !f->on_ground && !a->orbiting) {
		if ((a->doing == ATC_VECTORS || a->doing == ATC_OWN_NAV) && a->now - a->strayed >= SETTLED
		    && (a->doing == ATC_OWN_NAV || a->leg == LEG_CLOSE)) {
			a->doing = ATC_ILS;
			hand_on(a, s, a->airport, ATC_TOWER);
		} else if (a->doing == ATC_VECTORS) {
			vector(a, t, s, f);
			check_obeyed(a, f);
		} else
			leave_area(a, g, s, f);
	}
	if (t)
		t->says = 0;                    /* heard, or missed */
	a->was_on_ground = f->on_ground;
}

/* ---- our side */

/* The order has been on the air: it does not wait behind something else. */
static int order_heard(const atc_t *a)
{
	int i;

	for (i = 0; i < a->queued; i++)
		if (a->queue[i].who == ATC_THEY && strstr(a->queue[i].text, a->order))
			return 0;
	return a->order[0] != 0;
}

/* What can be asked of a tower or approach. */
static int requests(const atc_t *a, const flight_t *f, int *out)
{
	const int landing = a->doing == ATC_CIRCUIT || a->doing == ATC_JOINING || on_approach(a);
	int n = 0;

	if (a->doing == ATC_MAYDAY || (a->kind != ATC_TOWER && a->kind != ATC_APPROACH))
		return 0;
	if (f->on_ground) {
		if (a->kind == ATC_TOWER && (a->waiting == ATC_WAIT_OFF || a->may_take_off))
			out[n++] = ASK_CANCEL;
		return n;
	}
	if (a->kind == ATC_TOWER) {
		if (landing)
			out[n++] = ASK_LEAVE;
		out[n++] = touch_and_go(a) ? ASK_FULL_STOP : ASK_CIRCUITS;
		out[n++] = ASK_VECTORS;
	} else {
		out[n++] = ASK_VISUAL;
		out[n++] = ASK_DIVERT;
	}
	if ((a->kind == ATC_TOWER ? landing : on_approach(a)) && !a->orbiting)
		out[n++] = ASK_ORBIT;
	return n;
}

/* Our flight plan is with them, and we have not asked for its clearance. */
static int to_open(const atc_t *a)
{
	return a->ifr.filed && !a->ifr.given && !a->ifr.cleared && (a->kind == ATC_TOWER || a->kind == ATC_GROUND);
}

static int choices(const atc_t *a, const gps_t *g, const flight_t *f, int out[ATC_ITEMS])
{
	const int ground = f->on_ground, heard = order_heard(a);
	int n = 0, ask[ATC_ITEMS];

	if (a->kind == ATC_NOBODY || a->kind == ATC_ATIS || f->crashed)
		return 0;
	if (a->requesting) {
		n = requests(a, f, out);
		out[n++] = DISREGARD;
		if (a->read_back && heard)
			out[n++] = READ_BACK;
		if (!ground && a->doing != ATC_MAYDAY)
			out[n++] = MAYDAY;
		return n;
	}
	if (to_open(a) && ground)
		out[n++] = OPEN_PLAN;
	if (!a->met && (!ground || a->kind != ATC_APPROACH))
		out[n++] = CHECK_IN;
	if (a->read_back && heard)
		out[n++] = READ_BACK;
	if (heard)
		out[n++] = SAY_AGAIN;
	if (a->kind == ATC_TOWER && ground) {
		if (!a->ifr.filed)
			out[n++] = TAKE_OFF_CIRCUIT;
		out[n++] = TAKE_OFF_LEAVING;
	} else if (a->kind == ATC_TOWER) {
		if (a->doing == ATC_ILS || a->doing == ATC_JOINING || a->doing == ATC_CIRCUIT)
			out[n++] = FINAL;
		if (a->doing == ATC_CIRCUIT || a->doing == ATC_JOINING)
			out[n++] = DOWNWIND;
		if (a->doing == ATC_IDLE || a->doing == ATC_LEAVING) {
			out[n++] = JOIN;
			out[n++] = TRANSIT;
		} else
			out[n++] = GO_AROUND;
	} else if (a->kind == ATC_APPROACH && !ground) {
		if (on_approach(a))
			out[n++] = CANCEL;
		else {
			out[n++] = VECTORS;
			if (g->proc >= 0 && g->landing)
				out[n++] = OWN_NAV;
			out[n++] = HOMING;
			out[n++] = HANDOVER;
			out[n++] = TRANSIT;
		}
	} else if (a->kind == ATC_RADIO)
		out[n++] = FIELD_INFO;
	if (a->ifr.filed && ground && (a->kind == ATC_TOWER || a->kind == ATC_GROUND))
		out[n++] = CANCEL_IFR;
	if (a->orbiting)
		out[n++] = ORBIT_DONE;
	if (requests(a, f, ask))
		out[n++] = REQUEST;
	if (n < ATC_ITEMS - 1 && !a->read_back)
		out[n++] = RADIO_CHECK;
	if (!ground && a->doing != ATC_MAYDAY && n < ATC_ITEMS)
		out[n++] = MAYDAY;
	return n;
}

int atc_menu(const atc_t *a, const gps_t *g, const flight_t *f, const char *item[ATC_ITEMS])
{
	int which[ATC_ITEMS], n = choices(a, g, f, which), i;

	for (i = 0; i < n; i++)
		item[i] = calls[which[i]];
	return n;
}

/* 0 = we are where one can take off from. */
static int must_taxi(atc_t *a, const flight_t *f)
{
	char wind[48];

	if (time_to_go(a, f) >= 0)
		return 0;
	order(a, "TAXI TO HOLDING POINT RUNWAY %s, %s, REPORT READY", a->runway.name, wind_text(f, wind));
	return 1;
}

static void take_off(atc_t *a, const traffic_t *t, const scene_t *s, const flight_t *f, int circuit)
{
	char what[64];
	int other;

	use_runway(a, t, s, f);
	if (a->ifr.filed && !a->ifr.cleared) {
		they_say(a, US ", HOLD POSITION, YOU HAVE NO IFR CLEARANCE, OPEN YOUR FLIGHT PLAN FIRST");
		return;
	}
	if (must_taxi(a, f))
		return;
	a->doing = circuit ? ATC_CIRCUIT : ATC_LEAVING;
	stand_down(a);
	a->handed_on = a->full_stop = 0;
	other = t && t->airport == a->airport ? traffic_in_way(t, time_to_go(a, f)) : -1;
	if (other >= 0) {
		a->waiting = ATC_WAIT_OFF;
		order(a, "HOLD POSITION, %s", traffic_text(t, other, what));
	} else
		clear_to_go(a, t, f);
}

static void start_approach(atc_t *a, traffic_t *t, const gps_t *g, const scene_t *s, const flight_t *f, int own)
{
	char number[120];
	runway_t r;
	int i;

	if (own) {
		const procedure_t *p = &s->procedure[g->proc];
		int ahead, across;

		for (i = 0; i < a->airport->strips * 2; i++) {
			get_runway(&r, s, a->airport, &s->strip[a->airport->strip + i / 2], i & 1);
			if (p->land > 0 && !strncmp(p->airport, a->airport->ident, 4) && !strncmp(p->runway, r.name, 4))
				break;
		}
		if (i == a->airport->strips * 2) {
			they_say(a, US ", YOUR APPROACH IS NOT FOR THIS AIRFIELD");
			return;
		}
		wind_on(&f->weather, r.course, &ahead, &across);
		a->runway = r;
		a->doing = ATC_OWN_NAV;
		order(a, "CLEARED %s APPROACH RUNWAY %s VIA %s%s, REPORT ESTABLISHED", p->kind == PROC_ILS ? "ILS" : "RNP", r.name, p->at[g->start].name,
		      ahead <= -5 ? ", CAUTION TAILWIND" : "");
		return;
	}
	if (!choose_runway(&r, s, a->airport, f, 1)) {
		they_say(a, US ", THERE IS NO ILS HERE");
		return;
	}
	a->runway = r;
	a->wants_vectors = 0;
	a->doing = ATC_VECTORS;
	a->leg = LEG_NONE;
	a->heading = a->feet = -1;
	if (t) {
		tell_traffic(a, t, f);
		traffic_sort(t, f);
	}
	they_say(a, US ", IDENTIFIED %ld MILES FROM %.23s, VECTORS FOR ILS RUNWAY %s, QNH 1013, %s",
	         (long)(level_distance(&f->pos, &a->airport->pos) + MILE / 2) / MILE, a->airport->name, r.name, number_text(t, f, number));
}

/* Coming in to land: cleared, or told whom to wait for. */
static void on_final(atc_t *a, const traffic_t *t, const flight_t *f)
{
	char number[120];

	if (may_land_now(t))
		clear_to_land(a, f);
	else {
		a->waiting = ATC_WAIT_LAND;
		order(a, "CONTINUE APPROACH, %s", number_text(t, f, number));
	}
}

/* To land from wherever we are, or to go round and round. */
static void join(atc_t *a, traffic_t *t, const scene_t *s, const flight_t *f, int doing)
{
	char wind[48], number[120];

	use_runway(a, t, s, f);
	a->doing = doing;
	a->full_stop = 0;
	a->coming = 1;
	if (t) {
		tell_traffic(a, t, f);
		traffic_sort(t, f);
	}
	order(a, "JOIN DOWNWIND FOR RUNWAY %s, %s, QNH 1013, %s, REPORT DOWNWIND OR FINAL", a->runway.name, wind_text(f, wind),
	      number_text(t, f, number));
}

static void field_info(atc_t *a, const traffic_t *t, const scene_t *s, const flight_t *f)
{
	char wind[48];

	use_runway(a, t, s, f);
	they_say(a, US ", RUNWAY %s, %s, QNH 1013, TRAFFIC NOT KNOWN", a->runway.name, wind_text(f, wind));
}

/* The published departure to that point from the runway in use, -1 = none. */
static int departure_of(const atc_t *a, const scene_t *s)
{
	const size_t n = strlen(a->ifr.departure);
	uint32_t i;

	for (i = 0; n && i < s->procedures; i++) {
		const procedure_t *p = &s->procedure[i];

		if (p->kind == PROC_DEPARTURE && !strncmp(p->airport, a->airport->ident, 4) && !strncmp(p->name, a->ifr.departure, n)
		    && !strncmp(p->runway, a->runway.name, 2))
			return (int)i;
	}
	return -1;
}

/* The IFR clearance: where to, which way, how high, and the code for the transponder. */
static void clear_plan(atc_t *a, const traffic_t *t, const scene_t *s, const flight_t *f)
{
	char way[72] = "DIRECT", height[12];
	int departure;

	use_runway(a, t, s, f);
	departure = departure_of(a, s);
	if (departure >= 0)
		snprintf(way, sizeof way, "%s DEPARTURE, THEN AS FILED", s->procedure[departure].name);
	else if (a->ifr.first[0])
		snprintf(way, sizeof way, "DIRECT %s, THEN AS FILED", a->ifr.first);
	if (!a->ifr.squawk)
		a->ifr.squawk = 04000 + (int)((a->now >> 4) * 37 % 01000);      /* made up; none of those is a special one */
	order(a, "CLEARED TO %s, RUNWAY %s, %s, CLIMB %s, SQUAWK %04o", a->ifr.name, a->runway.name, way, plan_height(a->ifr.feet, height), a->ifr.squawk);
	a->ifr.given = 1;
}

/* We have it right: the GPS gets the departure, and Ground sends us to the tower. */
static void plan_open(atc_t *a, gps_t *g, const scene_t *s, const flight_t *f)
{
	const int departure = departure_of(a, s), ground = a->kind == ATC_GROUND && channel_of(s, a->airport, ATC_TOWER);

	a->ifr.given = 0;
	a->ifr.cleared = 1;
	if (departure >= 0)
		gps_fly_departure(g, s, departure, &f->pos);
	they_say(a, US ", READBACK CORRECT%s", ground ? "" : ", REPORT READY FOR DEPARTURE");
	if (ground)
		hand_on(a, s, a->airport, ATC_TOWER);
}

/* The first call on a frequency: who and where we are, and what we are doing. They answer to that. */
static void check_in(atc_t *a, traffic_t *t, const gps_t *g, const scene_t *s, const flight_t *f)
{
	static const char *const points[] = { "NORTH", "NORTH EAST", "EAST", "SOUTH EAST", "SOUTH", "SOUTH WEST", "WEST", "NORTH WEST" };
	const long miles = (level_distance(&f->pos, &a->airport->pos) + MILE / 2) / MILE;
	const char *way = points[(uint16_t)(nav_bearing(&a->airport->pos, &f->pos) + 0x1000) >> 13];
	const int ils = a->kind == ATC_TOWER && a->doing == ATC_ILS;
	char name[48], wind[48];
	int32_t right;

	name_of(a, name);
	if (f->on_ground) {
		a->doing = ATC_IDLE;
		use_runway(a, t, s, f);
		out_from(&a->runway, &f->pos, &right);
		if (time_to_go(a, f) < 0)
			we_say(a, "%s, " US_ALL ", ON THE GROUND", name);
		else
			we_say(a, "%s, " US_ALL ", %s RUNWAY %s", name, labs(right) > 60 ? "HOLDING POINT" : "ON", a->runway.name);
	} else if (ils)
		we_say(a, "%s, " US_ALL ", ESTABLISHED %sRUNWAY %s, %ld MILES", name, a->runway.ils ? "ILS " : "", a->runway.name, miles);
	else
		we_say(a, "%s, " US_ALL ", %ld MILES %s, %ld FEET%s", name, miles, way, (long)(flight_feet(f) + 50) / 100 * 100,
		       a->doing == ATC_LEAVING ? ", OUTBOUND" : "");

	if (a->kind == ATC_GROUND && f->on_ground) {
		they_say(a, US ", %s, RUNWAY IN USE %s, %s, QNH 1013%s", name, a->runway.name, wind_text(f, wind),
		         to_open(a) ? ", I HAVE YOUR FLIGHT PLAN, CALL TO OPEN IT" : "");
		if (!to_open(a))
			hand_on(a, s, a->airport, ATC_TOWER);
	} else if (a->kind == ATC_RADIO || a->kind == ATC_GROUND)
		field_info(a, t, s, f);
	else if (f->on_ground) {
		if (!must_taxi(a, f))
			they_say(a, US ", %s, RUNWAY IN USE %s, %s, QNH 1013, %s", name, a->runway.name, wind_text(f, wind),
			         to_open(a) ? "I HAVE YOUR FLIGHT PLAN, CALL TO OPEN IT" : "REPORT READY FOR DEPARTURE");
	} else if (ils)
		on_final(a, t, f);
	else if (a->kind == ATC_TOWER && a->doing == ATC_JOINING)
		join(a, t, s, f, ATC_JOINING);
	else if (a->kind == ATC_APPROACH && a->wants_vectors)
		start_approach(a, t, g, s, f, 0);
	else if (a->kind == ATC_TOWER)
		they_say(a, US ", %s, RUNWAY IN USE %s, %s, QNH 1013, PASS YOUR MESSAGE", name, a->runway.name, wind_text(f, wind));
	else if (a->ifr.cleared && !on_approach(a)) {
		char height[12];

		they_say(a, US ", %s, IDENTIFIED %ld MILES %s, QNH 1013", name, miles, way);
		if (!strncmp(a->airport->ident, a->ifr.to, 4))
			order(a, "CONTINUE AS CLEARED, REQUEST VECTORS FOR THE ILS WHEN READY");
		else
			order(a, "CLIMB %s, CONTINUE AS CLEARED", plan_height(a->ifr.feet, height));
	} else if (a->doing == ATC_ILS || a->doing == ATC_OWN_NAV)
		they_say(a, US ", %s, IDENTIFIED, CONTINUE APPROACH RUNWAY %s", name, a->runway.name);
	else
		they_say(a, US ", %s, IDENTIFIED %ld MILES %s, QNH 1013, %s", name, miles, way,
		         a->doing == ATC_LEAVING ? "OWN NAVIGATION, REPORT ANY REQUEST" : "PASS YOUR MESSAGE");
}

/* ---- a change of plan */

static void grant(atc_t *a, const gps_t *g, const scene_t *s, const flight_t *f, int item)
{
	a->wanted = 0;
	switch (item) {
	case ASK_LEAVE:
		stand_down(a);
		a->doing = ATC_LEAVING;
		a->handed_on = 0;
		order(a, "LEAVE THE CIRCUIT APPROVED, OWN NAVIGATION, QNH 1013");
		break;
	case ASK_VECTORS: case ASK_VISUAL: {
		const int kind = item == ASK_VECTORS ? ATC_APPROACH : ATC_TOWER;

		if (!channel_of(s, a->airport, kind)) {
			they_say(a, US ", UNABLE, THERE IS NO %s HERE", kind == ATC_TOWER ? "TOWER" : "APPROACH");
			break;
		}
		stand_down(a);
		a->doing = item == ASK_VECTORS ? ATC_LEAVING : ATC_JOINING;
		a->wants_vectors = item == ASK_VECTORS;
		hand_on(a, s, a->airport, kind);
		break;
	}
	case ASK_ORBIT: {
		/* away from the runway */
		const int right = (int16_t)(nav_bearing(&f->pos, &a->runway.at) - f->cam.heading) < 0;

		stand_down(a);
		a->orbiting = 1;
		a->heading = a->feet = -1;
		order(a, "ORBIT %s, REPORT ORBIT COMPLETE", right ? "RIGHT" : "LEFT");
		break;
	}
	case ASK_DIVERT: {
		const airport_t *p = gps_destination(g, s) >= 0 ? &s->airport[gps_destination(g, s)] : NULL;

		if (!p || p == a->airport || !first_call(s, p)) {
			they_say(a, US ", UNABLE, YOUR GPS LEADS TO NO OTHER CONTROLLED AIRPORT, SET IT AND CALL AGAIN");
			break;
		}
		stand_down(a);
		a->doing = ATC_LEAVING;
		a->heading = a->feet = -1;
		if (next_airport(a, g, s, f) == p)
			hand_on(a, s, p, first_call(s, p));
		else {
			a->handed_on = 0;
			order(a, "DIVERSION TO %.23s APPROVED, OWN NAVIGATION, QNH 1013", p->name);
		}
		break;
	}
	}
}

static void ask(atc_t *a, traffic_t *t, const gps_t *g, const scene_t *s, const flight_t *f, int item)
{
	const int near = t && item != ASK_DIVERT ? traffic_near(t, f) : -1;
	char what[64];

	if (item == ASK_CANCEL) {
		a->may_take_off = a->waiting = 0;
		a->doing = ATC_IDLE;
		order(a, "TAKE-OFF CLEARANCE CANCELLED, HOLD POSITION, REPORT READY FOR DEPARTURE");
	} else if (item == ASK_CIRCUITS && (a->doing == ATC_IDLE || a->doing == ATC_LEAVING))
		join(a, t, s, f, ATC_CIRCUIT);
	else if (item == ASK_CIRCUITS || item == ASK_FULL_STOP) {
		a->doing = ATC_CIRCUIT;
		a->full_stop = item == ASK_FULL_STOP;
		if (a->may_land)
			clear_to_land(a, f);
		else
			order(a, "ROGER, %s, RUNWAY %s, REPORT %s", a->full_stop ? "FULL STOP" : "TOUCH AND GO", a->runway.name, a->coming ? "FINAL" : "DOWNWIND");
	} else if (near >= 0) {
		a->wanted = item;
		they_say(a, US ", WAIT, TRAFFIC IS A %s, I WILL CALL YOU", traffic_text(t, near, what));
	} else
		grant(a, g, s, f, item);
}

int atc_hint(const atc_t *a, const gps_t *g, char s[ATC_TEXT])
{
	if (a->requesting) {
		snprintf(s, ATC_TEXT, "SPACE: PASS YOUR MESSAGE");
		return 1;
	}
	if (a->next && a->next != g->com) {
		if (g->com_next == a->next && !g->tune_vloc)
			snprintf(s, ATC_TEXT, "F6: CHANGE TO %ld.%03ld", (long)a->next / 1000, (long)a->next % 1000);
		else
			snprintf(s, ATC_TEXT, "TUNE %ld.%03ld", (long)a->next / 1000, (long)a->next % 1000);
		return 1;
	}
	if (a->doing == ATC_VECTORS && !a->read_back && a->runway.ils && g->vloc != a->runway.ils->frequency) {
		const long f = a->runway.ils->frequency;

		if (g->vloc_next == f)
			snprintf(s, ATC_TEXT, "%s: CHANGE TO ILS %ld.%02ld", g->tune_vloc ? "F6" : "F5, F6", f / 100, f % 100);
		else
			snprintf(s, ATC_TEXT, "TUNE ILS %ld.%02ld", f / 100, f % 100);
		return 1;
	}
	if (a->was_on_ground && (to_open(a) || a->ifr.given)) {
		snprintf(s, ATC_TEXT, "SPACE: %s", a->ifr.given ? "READ BACK YOUR CLEARANCE" : "OPEN YOUR IFR FLIGHT PLAN");
		return 1;
	}
	if (a->met || a->kind == ATC_NOBODY || a->kind == ATC_ATIS || a->now - a->tuned > 20000)
		return 0;
	snprintf(s, ATC_TEXT, "SPACE: CHECK IN WITH ");
	name_of(a, s + strlen(s));
	return 1;
}

void atc_say(atc_t *a, traffic_t *t, gps_t *g, const scene_t *s, const flight_t *f, int item)
{
	int which[ATC_ITEMS];
	char name[48], wind[48], number[120];
	int32_t miles;

	if (item < 0 || item >= choices(a, g, f, which))
		return;
	item = which[item];
	if (item == READ_BACK) {
		we_say(a, "%s, " US, a->order);
		a->read_back = 0;
		if (a->ifr.given)
			plan_open(a, g, s, f);
		else if (a->contact) {          /* ready to swap in */
			if (g->com != a->contact)
				g->com_next = a->contact;
			g->tune_vloc = 0;
			a->next = a->contact;
			a->contact = 0;
		} else if (a->doing == ATC_VECTORS && a->runway.ils && g->vloc != a->runway.ils->frequency)
		{
			g->vloc_next = a->runway.ils->frequency;
			g->tune_vloc = 1;
		}
		return;
	}
	if (item == CHECK_IN)
		;                       /* says more, below */
	else if (item == OPEN_PLAN)
		we_say(a, "%s, %s, REQUEST TO OPEN IFR FLIGHT PLAN TO %s", name_of(a, name), a->met ? US : US_ALL, a->ifr.name);
	else if (item == REQUEST)
		we_say(a, "%s, %s, REQUEST", name_of(a, name), a->met ? US : US_ALL);
	else if (item > REQUEST && item < DISREGARD)
		we_say(a, US ", REQUEST %s", calls[item]);
	else if (a->met)
		we_say(a, US ", %s", calls[item]);
	else
		we_say(a, "%s, " US_ALL ", %s", name_of(a, name), calls[item]);
	a->met = 1;
	a->requesting = item == REQUEST;
	miles = (level_distance(&f->pos, &a->airport->pos) + MILE / 2) / MILE;
	if (item == DOWNWIND || item == FINAL || item == ORBIT_DONE) {
		a->coming = a->kind == ATC_TOWER;
		a->orbiting = 0;
	}
	if (t) {
		tell_traffic(a, t, f);
		traffic_sort(t, f);
	}
	switch (item) {
	case CHECK_IN:
		check_in(a, t, g, s, f);
		break;
	case OPEN_PLAN:
		clear_plan(a, t, s, f);
		break;
	case CANCEL_IFR:
		a->ifr.filed = a->ifr.given = a->ifr.cleared = a->read_back = 0;
		they_say(a, US ", IFR FLIGHT PLAN CANCELLED, VFR, %s", a->kind == ATC_TOWER ? "REPORT READY FOR DEPARTURE" : "ROGER");
		if (a->kind == ATC_GROUND)
			hand_on(a, s, a->airport, ATC_TOWER);
		break;
	case SAY_AGAIN:
		they_say(a, US ", %s", a->order);
		break;
	case TAKE_OFF_CIRCUIT: case TAKE_OFF_LEAVING:
		take_off(a, t, s, f, item == TAKE_OFF_CIRCUIT);
		break;
	case DOWNWIND:
		if (t && traffic_spare(t) < 0) {
			a->waiting = ATC_WAIT_BASE;
			order(a, "EXTEND DOWNWIND, I WILL CALL YOUR BASE, %s", number_text(t, f, number));
		} else
			order(a, "RUNWAY %s, %s, REPORT FINAL", a->runway.name, number_text(t, f, number));
		break;
	case FINAL: {
		int32_t right, out = out_from(&a->runway, &f->pos, &right);

		if (out < 0 || labs(right) > out + 300)
			they_say(a, US ", YOU ARE NOT ON FINAL FOR RUNWAY %s, REPORT FINAL", a->runway.name);
		else
			on_final(a, t, f);
		break;
	}
	case JOIN:
		join(a, t, s, f, ATC_JOINING);
		break;
	case GO_AROUND:
		into_circuit(a);
		a->wanted = 0;
		they_say(a, US ", ROGER, CLIMB STRAIGHT AHEAD, JOIN THE CIRCUIT FOR RUNWAY %s, REPORT DOWNWIND", a->runway.name);
		break;
	case TRANSIT:
		order(a, "ZONE TRANSIT APPROVED, NOT BELOW %d FEET, QNH 1013", safe_feet(s, f, DEGREES(flight_track(f))));
		break;
	case VECTORS: case OWN_NAV:
		start_approach(a, t, g, s, f, item == OWN_NAV);
		break;
	case HOMING:
		they_say(a, US ", STEER HEADING %03d, %ld MILES TO RUN", steer(f, DEGREES(nav_bearing(&f->pos, &a->airport->pos)) % 360), (long)miles);
		break;
	case HANDOVER: {
		const airport_t *p = next_airport(a, g, s, f);

		if (p)
			hand_on(a, s, p, first_call(s, p));
		else
			they_say(a, US ", NOBODY ELSE CAN HEAR YOU YET, REMAIN THIS FREQUENCY");
		break;
	}
	case REQUEST:
		they_say(a, US ", PASS YOUR MESSAGE");
		break;
	case DISREGARD:
		a->wanted = 0;
		they_say(a, US ", ROGER");
		break;
	case ORBIT_DONE:
		if (a->kind == ATC_TOWER)
			order(a, "CONTINUE, RUNWAY %s, %s, REPORT FINAL", a->runway.name, number_text(t, f, number));
		else if (a->doing == ATC_VECTORS) {
			a->leg = LEG_NONE;      /* the next heading follows */
			they_say(a, US ", ROGER, VECTORS FOLLOW");
		} else
			order(a, "CONTINUE APPROACH RUNWAY %s", a->runway.name);
		break;
	case CANCEL:
		stand_down(a);
		a->wanted = 0;
		a->doing = ATC_IDLE;
		a->heading = a->feet = -1;
		they_say(a, US ", ROGER, APPROACH CANCELLED, OWN NAVIGATION");
		break;
	case FIELD_INFO:
		field_info(a, t, s, f);
		break;
	case RADIO_CHECK:
		they_say(a, US ", READABILITY FIVE");
		break;
	case ASK_LEAVE: case ASK_FULL_STOP: case ASK_CIRCUITS: case ASK_VECTORS: case ASK_ORBIT: case ASK_VISUAL: case ASK_DIVERT: case ASK_CANCEL:
		ask(a, t, g, s, f, item);
		break;
	case MAYDAY:
		stand_down(a);
		a->wanted = 0;
		a->doing = ATC_MAYDAY;
		a->may_land = 1;
		a->heading = a->feet = -1;
		a->read_back = 0;
		use_runway(a, t, s, f);
		they_say(a, US ", ROGER MAYDAY, STEER HEADING %03d, %ld MILES TO RUN, RUNWAY %s, %s, ANY RUNWAY IS YOURS",
		         steer(f, DEGREES(nav_bearing(&f->pos, &a->airport->pos)) % 360), (long)miles, a->runway.name, wind_text(f, wind));
		break;
	}
}
