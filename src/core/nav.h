/* What a navigation receiver makes of the scene's beacons. Headings are not magnetic; they are the map's, but
 * for the course chosen for a VOR, which is true. */
#ifndef CORE_NAV_H
#define CORE_NAV_H

#include "core/scene.h"

#define NAV_FULL 128                    /* a needle at the end of its travel */

typedef struct {
	int kind;                       /* of the beacon (NAV_VOR...), NAV_GPS, or 0 = nothing there */
	char name[8];                   /* its ident, or an ILS's runway */
	int32_t frequency;              /* tuned, 10 kHz */
	int received;                   /* near and high enough. If not, only the DME may be */
	int from;                       /* flying the course leads away from it */
	angle_t bearing;                /* to the beacon */
	angle_t course;
	angle_t shown;                  /* the same as the pilot reads it */
	int needle;                     /* -NAV_FULL..NAV_FULL: the course is to the right */
	int has_glide, glide;           /* the same: the glide slope is above */
	int32_t feet;                   /* height for the GPS's next point, 0 = none */
	int missed;                     /* on the last part of an approach: O goes round */
	int32_t miles10;                /* tenths of nautical miles by DME, -1 = none */
} nav_reading;

#define NAV_GPS 4                       /* a course worked out, not received */

/* The map's north is only true along its middle. How far true north is turned there, for a kilometre east (a turn is
 * 65536 squared), and how much that changes for a kilometre north. */
void nav_set_map(int32_t turn, int32_t change);
angle_t nav_true(angle_t map, const vec3 *at);          /* what a course on the map really is: for all we show and say */

int32_t nav_distance(const vec3 *a, const vec3 *b);     /* metres, along the slope */
angle_t nav_bearing(const vec3 *from, const vec3 *to);
int32_t nav_miles10(int32_t metres);
int nav_receives(const vec3 *pos, const vec3 *beacon, int32_t range);  /* near enough, and over the horizon */

/* The beacon heard on a VHF frequency (10 kHz), NULL if none. The ILSs of both ends of a
 * runway may share one: it is then the one being flown towards. */
const station_t *nav_tuned(const scene_t *s, int32_t frequency, const vec3 *pos, angle_t heading);
void nav_read(nav_reading *out, const scene_t *s, int32_t frequency, angle_t course,
              const vec3 *pos, angle_t heading);

#endif
