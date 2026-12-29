/* The aircraft: a light four-seater of the Cessna 172 class, in six degrees of freedom. */
#ifndef CORE_FLIGHT_H
#define CORE_FLIGHT_H

#include "core/ground.h"
#include "core/wind.h"

#define FLIGHT_HZ 50                    /* steps a second, whatever the frame rate */

/* What the pilot is doing, each -1, 0 or 1. */
typedef struct {
	int pull, right, rudder;        /* stick back, stick right, right pedal */
	int throttle, trim;             /* more power, nose up */
	int brake;
} controls_t;

typedef struct {
	camera_t cam;                   /* the pilot's eyes, and the attitude */
	vec3 pos;                       /* of the centre of gravity */
	uint8_t pos_low[3];             /* its next 8 bits */
	int32_t v[3];                   /* over the ground: east, north, up. 16.16 m/s */
	int32_t p, q, r;                /* roll right, nose up, yaw right. 16.16 rad/s */
	uint32_t heading, pitch, roll;  /* angles, with 16 more bits */
	int32_t elevator, aileron, rudder, throttle, trim, flaps;       /* where they are, Q14 */
	int32_t trim_rate;              /* of the trim wheel, faster the longer it turns */
	int32_t turning;                /* heading gained as the turn dial has it, 16.16 rad/s */
	int32_t skid;                   /* how much of that is not from the bank, 16 times */
	int32_t gaining;                /* airspeed gained, 16.16 m/s2, smoothed */
	int flap_lever;                 /* 0..3 */
	wind_t weather;                 /* calm after flight_start and flight_aloft */
	int32_t wind[3];                /* the air's own way here, as v */
	int32_t loss;                   /* height it costs: 1 is falling as fast as flying, Q14, over 4 s */
	int shear;                      /* warning: more than full power can make good */
	int on_ground, stalled, crashed;
	int32_t airspeed;               /* indicated, 1/64 m/s */
	int32_t slip;                   /* push of the air from the left, 16.16 m/s2 */
	int32_t alpha;                  /* angle of attack, Q14 radians */
} flight_t;

void flight_start(flight_t *f, const camera_t *where, const scene_t *scene);   /* on the ground */
void flight_aloft(flight_t *f, const vec3 *pos, angle_t heading);       /* level at 74 knots */
void flight_step(flight_t *f, const controls_t *c, const ground_t *g);         /* g NULL = no ground */
void flight_run(flight_t *f, const controls_t *c, const scene_t *scene, int steps);

int32_t flight_ground_knots(const flight_t *f);
angle_t flight_track(const flight_t *f);        /* where it is going, not pointing */
int32_t flight_knots(const flight_t *f);
int32_t flight_feet(const flight_t *f);
int32_t flight_climb(const flight_t *f);        /* feet a minute */

#endif
