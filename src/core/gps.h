/* A panel-mounted GPS navigator with its two radios, working the way the well-known units of
 * the type with a 240 by 128 screen do: a talking and a navigation radio, each with a
 * frequency in use and a standby one that is being tuned, and pages for the course, a map, the
 * nearest places and the frequencies of the nearest airport. Drawn by render/gpsview.c. */
#ifndef CORE_GPS_H
#define CORE_GPS_H

#include "core/flight.h"
#include "core/nav.h"

enum { GPS_NAV, GPS_MAP, GPS_NEAREST, GPS_RADIO, GPS_PAGES };

/* Its knobs and buttons. */
typedef enum {
	KNOB_MHZ_DOWN, KNOB_MHZ_UP, KNOB_KHZ_DOWN, KNOB_KHZ_UP,         /* the radio being tuned */
	KNOB_RADIO,                     /* tune the other radio */
	KNOB_SWAP,                      /* its standby frequency into use, and back */
	KNOB_PAGE_DOWN, KNOB_PAGE_UP,
	KNOB_LESS, KNOB_MORE,           /* the map's range, or the line in a list */
	KNOB_ENTER,                     /* the line's frequency to standby */
	KNOB_DIRECT,                    /* straight to the line's place */
	KNOB_SOURCE,                    /* the needles show: GPS or the navigation radio */
	KNOB_COURSE                     /* the VOR course straight to the beacon */
} knob;

typedef struct {
	int32_t com, com_next;          /* kHz */
	int32_t vloc, vloc_next;        /* 10 kHz, as the beacons have it */
	int tune_vloc;                  /* which radio the knobs tune */
	int use_gps;                    /* what the needles show */
	angle_t course;                 /* dialled in for a VOR */
	int page, range, line;
	int target;                     /* place flown to, -1 = none */
	vec3 from;                      /* where that course began */
} gps_t;

/* An airport, a VOR or an NDB: places have one numbering, airports first. */
typedef struct {
	int kind;                       /* 0 = airport */
	const char *ident;              /* up to 4 letters */
	vec3 pos;
	int32_t frequency;              /* as station_t; 0 = none */
} place_t;

#define GPS_RANGES 8
extern const int16_t gps_range[GPS_RANGES];     /* tenths of miles from the middle to the edge */

/* A line of the frequencies page. */
typedef struct {
	const char *name;
	int vloc;                       /* an ILS, for the navigation radio */
	int32_t frequency;
} line_t;

void gps_open(gps_t *g, const scene_t *s, const vec3 *pos);
void gps_turn(gps_t *g, knob k, const scene_t *s, const vec3 *pos);
void gps_read(nav_reading *out, const gps_t *g, const scene_t *s, const vec3 *pos, angle_t heading);

int gps_places(const scene_t *s);
int gps_place(const scene_t *s, int n, place_t *out);   /* 0 = that number is not a place */
int gps_nearest(const scene_t *s, const vec3 *pos, int rank);           /* number, or -1 */
const airport_t *gps_airport(const scene_t *s, const vec3 *pos);        /* nearest one to talk to */
int gps_line(const scene_t *s, const airport_t *a, int n, line_t *out); /* 0 = past the last */

#endif
