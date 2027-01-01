/* Other aircraft, at the nearest airfield that has a tower: airliners that
 * come and go by the routes and as often as real ones do, and where they are few, two light ones
 * that fly circuits. All that come in to land,
 * we among them, are in one order. They fly along lines, not by the forces on them. */
#ifndef CORE_TRAFFIC_H
#define CORE_TRAFFIC_H

#include "core/runway.h"

#define TRAFFIC 8
#define TRAFFIC_US TRAFFIC              /* our number in the order */

enum { FLY_GONE, FLY_ROUTE, FLY_JOIN, FLY_DOWNWIND, FLY_ORBIT, FLY_BASE, FLY_FINAL, FLY_LANDED, FLY_VACATE, FLY_TAXI, FLY_HOLD,
       FLY_LINE_UP, FLY_TAKE_OFF, FLY_UPWIND, FLY_CROSSWIND, FLY_OUT };

typedef struct {
	int leg;
	int look;                       /* as in aircraft.h */
	char name[12], call[20];
	/* as seen on the way in to land: past the beginning of the runway, to its right, above it */
	fix8 along, side, height;
	angle_t track;                  /* 0 = as the runway */
	int turning;                    /* angle a step */
	int32_t knots;                  /* 24.8; through the air, or on the ground */
	int ahead, across;              /* the wind it has */
	fix8 floor;                     /* the height at which its wheels touch */
	uint32_t wait;                  /* steps */
	int32_t turned;                 /* in an orbit */
	int round;                      /* it did not land: it goes round again */
	int cleared, slower;            /* slower: for room on final */
	int route, way;                 /* the point it is flying to */
	int32_t rest;                   /* seconds from there to the runway */
	angle_t aim;
	int32_t want;                   /* knots */
	fix8 rise;                      /* a step, to be as high as the point there */
} plane_t;

/* One over 17 tonnes, whose wake a light one behind it must mind. */
typedef struct {
	char name[12];
	uint32_t at;                    /* the step in which it left the ground, or touched it; 0 = there was none */
} wake_t;

typedef struct {
	const airport_t *airport;       /* where they are, or NULL */
	runway_t runway;                /* in use */
	int32_t aside;                  /* where they taxi: to its right, or left (below 0) */
	int changing;                   /* to another: nobody new comes in */
	plane_t plane[TRAFFIC];
	uint32_t steps, due;
	const scene_t *scene;
	int lights;                     /* the first so many planes fly circuits */
	int32_t every;                  /* seconds between airliners */
	uint32_t next;                  /* one, by steps */
	uint32_t seed;

	/* us; ATC says the first six numbers, if it knows */
	int coming, departing, first;   /* to land; to take off; an emergency */
	int promised, behind;           /* the runway is ours next, but after this plane if it is not -1 */
	uint32_t patience;              /* steps that those downwind have waited for us to use it */
	int cleared;                    /* to land */
	runway_t ours;                  /* the runway we want, if it has a length */
	int final, on_runway;
	int headwind;                   /* knots, on the way in */
	int32_t along, side, knots;     /* metres, over the ground */

	wake_t gone, landed;            /* the last ones */

	int order[TRAFFIC + 1], coming_in;      /* the next to land first */
	int32_t eta[TRAFFIC + 1];       /* seconds to the runway, if they turn in now */

	char said[100];                 /* the last on the radio */
	int says;                       /* it is new */
} traffic_t;

extern mover_t traffic_mover[TRAFFIC];  /* for the renderer */

void traffic_open(traffic_t *t);        /* also gives the movers their meshes */
void traffic_update(traffic_t *t, const scene_t *s, const flight_t *f, uint32_t ms);
void traffic_show(const traffic_t *t, const vec3 *eye);
void traffic_pose(int n, int look, const camera_t *at); /* put one somewhere; NULL = nowhere */

void traffic_sort(traffic_t *t, const flight_t *f);     /* after changing what we are doing */
int traffic_number(const traffic_t *t);                 /* our place in the order, 1 = next; 0 = none */
int32_t traffic_spare(const traffic_t *t);              /* seconds more than needed behind the one ahead */
int traffic_ahead(const traffic_t *t);                  /* which plane that is, -1 = none */
int traffic_on_runway(const traffic_t *t);              /* one that is on it, or -1 */
int traffic_over_runway(const traffic_t *t);            /* the same, or one that goes round low over it */
/* One that stops a take-off with so many seconds until it is off the ground, or -1. */
int traffic_in_way(const traffic_t *t, int seconds);
/* The first to land of those on their way in who have turned towards the runway, but not this one: seconds, and which (-1). */
int32_t traffic_next(const traffic_t *t, int but, int *who);
int32_t traffic_since(const traffic_t *t, const wake_t *w);     /* seconds; many if there was none */
int traffic_heavier(const traffic_t *t, int n);                 /* over 17 tonnes */
int traffic_near(const traffic_t *t, const flight_t *f);        /* one in the air within a mile and 500 feet of us, or -1 */
/* "CESSNA ON 2 MILE FINAL" */
const char *traffic_text(const traffic_t *t, int n, char s[64]);
int traffic_position(const traffic_t *t, int n, vec3 *pos);     /* 0 = it is nowhere */

#endif
