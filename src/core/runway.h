/* Runways as a pilot sees them: from the end one lands at. */
#ifndef CORE_RUNWAY_H
#define CORE_RUNWAY_H

#include "core/flight.h"

typedef struct {
	char name[4];
	vec3 at;                        /* where it begins */
	angle_t course;
	int32_t length;                 /* metres */
	const procedure_t *ils;          /* or NULL */
} runway_t;

int32_t level_distance(const vec3 *p, const vec3 *q);
int32_t out_from(const runway_t *r, const vec3 *p, int32_t *right);
void get_runway(runway_t *r, const scene_t *s, const airport_t *a, const strip_t *t, int far);
int choose_runway(runway_t *best, const scene_t *s, const airport_t *a, const flight_t *f, int need_ils);
/* Move it from where it stands to the holding point for the runway in use, facing along the taxiway.
 * The weather stays. 0 = there is none, and it has not moved. */
int start_at_hold(flight_t *f, const scene_t *s);

#endif
