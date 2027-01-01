/* A flight planned on the ground: from where to where, by which rules, how high and which way. The
 * airports and the published routes between them are those of whole countries (tools/make_plans.py). */
#ifndef CORE_PLAN_H
#define CORE_PLAN_H

#include "core/gps.h"

#define PLAN_STOPS   40                 /* the most of a published route, as in tools/make_plans.py */
#define PLAN_CORNERS 40                 /* the most of an airport's lanes, as in tools/visual.py */
#define PLAN_POINTS  GPS_STOPS          /* 2 * PLAN_CORNERS, and both airports */
#define PLAN_CEILING 14000              /* feet: the aircraft goes no higher, */
#define PLAN_KNOTS   110                /* flies at this through the air, */
#define PLAN_LITRES  32                 /* and burns this much an hour */
#define PLAN_LEVELS  6000               /* feet: above it they are flight levels */

/* As in the file. */
typedef struct { char ident[8], name[24]; vec2 pos; int32_t feet; } field_t;
typedef struct { char ident[8]; vec2 pos; } spot_t;
typedef struct {
	int16_t from, to;
	char departure[8], arrival[8];  /* the point it ends at; its name. Or "" */
	int32_t low, high;              /* feet; low 0 = not said */
	int16_t rnav1, spare;           /* 1 = only for those that have it, -1 = for the others */
	int32_t first, stops;
} link_t;
typedef struct { int16_t spot, way; } stop_t;   /* way: the airway to it, -1 = straight */

typedef struct {
	int32_t fields, spots, ways, links, stops;
	field_t *field;
	spot_t *spot;
	char (*way)[8];
	link_t *link;
	stop_t *stop;
} plans_t;

typedef struct { char name[40], way[20]; vec2 pos; } point_t;    /* name: "" = a bend; way: "" = straight to it */

/* It needs neither plans_t nor scene_t to make sense, so that it can be saved. */
typedef struct {
	char from[8], to[8], name[24];  /* name: of the last */
	int ifr;
	int32_t feet;
	int routes, route;              /* how many; which of them it is, -1 = none. IFR: published ones. VFR: by the
	                                 * lanes or reference points of both airports, the last one straight */
	int32_t low, high;              /* feet, of it; VFR: high = the most that is cleared in the zone. 0 = not known */
	int rnav1;
	char departure[8], arrival[8];
	int points;                     /* 0 = not complete */
	point_t point[PLAN_POINTS];     /* from the one airport to the other */
} plan_t;

typedef struct {
	angle_t track, heading;         /* true */
	int32_t metres, knots;          /* over the ground */
	int32_t seconds;
} leg_t;

/* NULL = failed, and *error says why ("" = there is no such file) */
const plans_t *plans_open(const char *path, const char **error);
void plans_close(void);

int plan_field(const plans_t *p, const char *ident);            /* its number, -1 = unknown */
/* The numbers of the airports with that text in their code or name, those with such a code first,
 * and then the nearest; `found` has room for all. Returns how many. */
int plan_find(const plans_t *p, const char *text, const vec2 *near, int16_t *found);

/* After from, to or the rules have changed: count the routes, take the best and a height for it.
 * runway: in use where it begins, or "". */
void plan_suggest(plan_t *plan, const plans_t *p, const scene_t *s, const char *runway);
void plan_choose(plan_t *plan, const plans_t *p, const scene_t *s, const char *runway, int route);
void plan_climb(plan_t *plan, int steps);       /* higher or lower */

int plan_leg(leg_t *leg, const plan_t *plan, int n, const wind_t *w);   /* from point n to the next; 0 = there is none */
void plan_total(leg_t *all, const plan_t *plan, const wind_t *w);
int32_t plan_litres(int32_t seconds);
/* The airspace it goes through that needs a clearance, in order: up to `most` numbers. Returns how many there are. */
int plan_spaces(const plan_t *plan, const scene_t *s, int32_t *space, int most);
void plan_load(const plan_t *plan, gps_t *g, const vec3 *pos);           /* into the GPS, and flown from its first point */
#define PLAN_HEIGHT 16
const char *plan_height(int32_t feet, char s[PLAN_HEIGHT]);

#endif
