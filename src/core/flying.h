/* All of a flight that is under way, to begin, save and load it. */
#ifndef CORE_FLYING_H
#define CORE_FLYING_H

#include "core/atc.h"
#include "core/plan.h"

typedef struct {
	camera_t start;                 /* where to be put back to: the holding point near it */
	flight_t f;
	gps_t gps;
	atc_t atc;
	traffic_t traffic;
	plan_t plan;
} flying_t;

void flying_begin(flying_t *y, const scene_t *s, const camera_t *start);        /* in calm air, without a plan */
void flying_again(flying_t *y, const scene_t *s);       /* back to the start; the weather and the radios stay */
int flying_can_begin(const scene_t *s, const char *airport);    /* it has scenery */
void flying_planned(flying_t *y, const scene_t *s, const plan_t *plan);         /* from its first airport, which can be begun from */
/* The runway in use at an airport in this weather, or "". */
void flying_runway(const flying_t *y, const scene_t *s, const char *airport, char name[4]);

/* A saved flight fits the program and the navigation data that it was saved with. NULL = done, or
 * what went wrong, and then *y is as it was. */
const char *flying_save(const flying_t *y, const scene_t *s, const char *path);
const char *flying_load(flying_t *y, const scene_t *s, const char *path);

#endif
