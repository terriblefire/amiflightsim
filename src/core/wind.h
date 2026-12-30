/* The wind from the surface up: set at some heights and blended between them, with gusts, a
 * sudden shear and a microburst if asked for. */
#ifndef CORE_WIND_H
#define CORE_WIND_H

#include "core/scene.h"

#define WIND_LAYERS 5                   /* the surface, and the heights in wind_feet */
#define WIND_KNOT 33715                 /* 16.16 m/s */
#define WIND_MOST 40                    /* knots that can be set at the surface */
#define WIND_MOST_UP 100                /* and higher up */
#define SHEAR_STEP 100                  /* feet */
#define SHEAR_MOST 1000
#define BURST_STEP 5                    /* knots */
#define BURST_MOST 50

typedef struct {
	struct { int from, knots, own; } at[WIND_LAYERS];       /* degrees, true. own = set by hand */
	int gusts;
	int shear;                      /* feet over the ground where the surface wind ends, 0 = blended */
	int burst;                      /* knots of a microburst's outflow, 0 = none */
	int hidden;                     /* it is somewhere, not on the approach */
	vec3 where;                     /* it comes down */
	uint32_t steps;                 /* time, for the gusts */
} wind_t;

extern const int16_t wind_feet[WIND_LAYERS];    /* over the sea; the first is the surface */

/* Set one height. Those above the surface that are not set by hand follow it: they
 * are stronger and from further right, as is usual. */
void wind_set(wind_t *w, int layer, int from, int knots);

/* Where the air goes, 16.16 m/s east, north and up; and a flight step later the next time. */
void wind_step(wind_t *w, const vec3 *pos, fix8 ground, int32_t air[3]);

/* The steady wind so high over the sea, 16.16 m/s east and north. */
void wind_aloft(const wind_t *w, int32_t feet, int32_t v[2]);

/* Knots from ahead (below 0 from behind) and from the right for a heading, at the surface. */
void wind_on(const wind_t *w, angle_t heading, int *ahead, int *right);

#endif
