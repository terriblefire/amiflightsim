/* A panel-mounted GPS navigator with its two radios, working the way the well-known units of
 * the type with a 240 by 128 screen do: a talking and a navigation radio, each with a
 * frequency in use and a standby one that is being tuned, and pages for the course, a map, the
 * nearest places and the frequencies of the nearest airport, and
 * procedures (departures, arrivals and approaches), which it goes through point by point. Drawn by render/gpsview.c. */
#ifndef CORE_GPS_H
#define CORE_GPS_H

#include "core/flight.h"
#include "core/nav.h"

enum { GPS_NAV, GPS_MAP, GPS_NEAREST, GPS_RADIO, GPS_PROC, GPS_PAGES,
       GPS_WIND = GPS_PAGES };          /* not one of the unit's own: how the weather is set */
enum { PROC_KINDS, PROC_LIST, PROC_START, PROC_PLAN };      /* what the procedures page shows */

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
	KNOB_COURSE,                    /* the VOR course straight to the beacon */
	KNOB_PROC,                      /* the procedures page; there, between the loaded one and the list */
	KNOB_OBS,                       /* past the final fix: go round */
	KNOB_WIND                       /* the page for the wind; there, between setting it and the runways */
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
	int view, group, pick;          /* of the procedures page; the kind and the one being chosen */
	int proc, start;                /* the procedure loaded, -1 = none, and where to join it */
	int landing;                    /* it is an approach */
	int leg;                        /* the point of it flown to, -1 = none */
	int runways;                    /* the wind page shows what it means for them */
	int captured;                   /* the needles went over to the ILS by themselves */
} gps_t;

/* An airport, a VOR or an NDB: places have one numbering, airports first. */
typedef struct {
	int kind;                       /* 0 = airport, GPS_FIX = a point of the procedure */
	const char *ident;              /* up to 4 letters, of a point 7 */
	vec3 pos;
	int32_t frequency;              /* as station_t; 0 = none */
} place_t;

#define GPS_FIX 5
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
void gps_update(gps_t *g, const scene_t *s, const flight_t *f);         /* every frame */
int gps_goal(const gps_t *g, const scene_t *s, place_t *out);           /* flown to; 0 = nothing */
int gps_next(const procedure_t *p, int leg);    /* -1 after the last */
int gps_plan(const gps_t *g, const scene_t *s, int line);       /* the leg on a line of the plan, -1 = none */
int gps_on_final(const gps_t *g, const scene_t *s);     /* past the last turn of an approach: O goes round */
/* The procedures are chosen by airport and kind, both sorts of approach being one: the first of
 * group n, or the number of all if there are not so many. */
uint32_t gps_group(const scene_t *s, int n);
int32_t gps_feet(fix8 z);                       /* a height, to the nearest ten */

/* The wind page has a line for each height from the top, and then these. MHZ turns the wind of a
 * line or moves the microburst, KHZ sets how strong, and RADIO is the gusts. */
enum { LINE_SURFACE = WIND_LAYERS - 1, LINE_GUSTS, LINE_SHEAR, LINE_BURST, WIND_LINES };
void gps_wind(const gps_t *g, wind_t *w, knob k, const scene_t *s, const vec3 *pos);
void gps_read(nav_reading *out, const gps_t *g, const scene_t *s, const vec3 *pos, angle_t heading);

int gps_places(const scene_t *s);
int gps_place(const scene_t *s, int n, place_t *out);   /* 0 = that number is not a place */
int gps_nearest(const scene_t *s, const vec3 *pos, int rank);           /* number, or -1 */
const airport_t *gps_airport(const scene_t *s, const vec3 *pos);        /* nearest one to talk to */
int gps_line(const scene_t *s, const airport_t *a, int n, line_t *out); /* 0 = past the last */

#endif
