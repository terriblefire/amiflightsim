/* The frame test: the same views on every machine must come out byte for byte the same. */
#ifndef CORE_TESTFRAMES_H
#define CORE_TESTFRAMES_H

#include "core/flight.h"
#include "core/nav.h"

typedef struct {
	int count;
	void (*get)(int n, camera_t *cam);
	void (*start)(camera_t *cam);   /* on the runway */
} views_t;

extern const views_t test_views, world_views;   /* of the test scene, of a scenery pack */

/* A flight off the runway with set moves of the controls, a state for every second. */
#define TEST_GPS 10                      /* the last so many views of a scenery pack */

#define TRACE_SECONDS 120
#define TRACE_VALUES  10
void testflight(const scene_t *scene, const camera_t *start, int32_t out[TRACE_SECONDS][TRACE_VALUES]);

/* sitting at view n, with the instruments showing something different in each */
void testframe_flight(flight_t *f, nav_reading *nav, const views_t *views, int n, const scene_t *scene);
void testframe_draw(uint8_t *frame, const views_t *views, int n, const scene_t *scene);       /* with its panel */
/* the views and then the flight; 0 = failed */
int testframes_write(const char *path, uint8_t *frame, const views_t *views, const scene_t *scene);

#endif
