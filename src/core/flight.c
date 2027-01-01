/* Forces are worked out as accelerations, 16.16 m/s2. The coefficients are the published
 * stability derivatives of the Cessna 172 and the drag, thrust and flap figures are set so
 * that it does what its handbook says (tests/test_flight.c). */
#include <stdlib.h>
#include <string.h>

#include "core/flight.h"
#include "core/world.h"
#include "render/render.h"

/* These are worked out by the compiler: there is no floating point at run time. */
#define Q14(x)   ((int32_t)((x) * 16384 + ((x) < 0 ? -0.5 : 0.5)))
#define Q16(x)   ((int32_t)((x) * 65536 + ((x) < 0 ? -0.5 : 0.5)))
#define TIMES(a, k)  fx_mul14((a), Q14(k))

#define EYE_UP     FIX8(0.6)            /* over the centre of gravity */
#define GEAR_H     Q16(1.25)            /* wheels under it */
#define STEADY     0.009                /* pitching coefficient for a gain of 1 m/s2 */
#define GRAVITY    Q16(9.80665)

/* Lift */
#define CL_0       Q14(0.31)
#define CL_ALPHA   5.143
#define STALL      Q14(0.25)            /* radians past which the wing lets go */
#define STALL_NEG  Q14(-0.23)

static int32_t clamp(int32_t v, int32_t limit)
{
	return v > limit ? limit : v < -limit ? -limit : v;
}

static void approach(int32_t *v, int32_t to, int32_t step)
{
	*v += clamp(to - *v, step);
}

static int32_t lift(int32_t alpha, int32_t flaps)
{
	int32_t over = 0, cl;

	if (alpha > STALL)
		over = alpha - STALL;
	else if (alpha < STALL_NEG)
		over = alpha - STALL_NEG;
	cl = CL_0 + fx_mulshift(alpha - over, (int32_t)(CL_ALPHA * 1024), 10) + TIMES(flaps, 0.6);
	if (over) {                     /* a sharp loss, then a slow fall to none at a right angle */
		int32_t lost = labs(over) * 5, floor_at = (Q14(1.571) - labs(alpha)) / 2;

		if (floor_at < 0)
			floor_at = 0;
		if (cl > 0)
			cl = cl - lost > floor_at ? cl - lost : floor_at;
		else
			cl = cl + lost < -floor_at ? cl + lost : -floor_at;
	}
	return cl;
}

/* How much further an angle is than the rounded one in use, in 1/65536 of its units. */
static int32_t beyond(angle_t rounded, uint32_t exact) { return (int32_t)(exact - ((uint32_t)rounded << 16)); }

/* Wheels: a sprung nose wheel ahead of the centre of gravity and two mains behind it. */
static void wheels(flight_t *f, const controls_t *c, const ground_t *g, const matrix_t *m,
                   int32_t accel[3], int32_t turn[3])
{
	static const struct { int32_t ahead, right; } wheel[3] = {
		{ Q14(1.2), 0 }, { Q14(-0.4), Q14(-1.3) }, { Q14(-0.4), Q14(1.3) }
	};
	int32_t height = ((f->pos.z - ground_height(g, f->pos.x, f->pos.y)) * 256) + f->pos_low[2];
	int16_t sh = fx_sin((angle_t)(f->heading >> 16)), ch = fx_cos((angle_t)(f->heading >> 16));
	int32_t ahead = fx_mul14(f->v[0], sh) + fx_mul14(f->v[1], ch);
	int32_t aside = fx_mul14(f->v[0], ch) - fx_mul14(f->v[1], sh);
	int32_t load = 0, nose = 0, slow, slip, side = 0, grip;
	int i, touching = 0;

	if (height > Q16(6)) {
		f->on_ground = 0;
		return;
	}
	for (i = 0; i < 3; i++) {
		int32_t a = wheel[i].ahead, r = wheel[i].right, push;
		int32_t z = height + ((a * m->m[2][2] + r * m->m[0][2]) >> 12) - fx_mul14(GEAR_H, m->m[1][2]);

		if (z >= 0)
			continue;
		touching++;
		/* and what the angles are beyond those of m: 2 pi * 41 / 2^32, for the springs would else push for ever between two */
		push = -z * 41 - ((a * (beyond(f->cam.pitch, f->pitch) >> 4) - r * (beyond(f->cam.roll, f->roll) >> 4)) >> 18)
		     - (f->v[2] + fx_mul14(f->q, a) - fx_mul14(f->p, r)) / 2 * 9;
		if (push <= 0)
			continue;
		if (push > Q16(60))
			push = Q16(60);
		load += push;
		if (!i)
			nose = push;
		turn[1] += TIMES(fx_mul14(push, a), 0.5715);
		turn[0] -= TIMES(fx_mul14(push, r), 0.8117);
	}
	if (touching && !f->on_ground) {        /* the moment of touching down */
		int16_t pitch = (int16_t)(f->pitch >> 16), roll = (int16_t)(f->roll >> 16);

		if (g->water || f->v[2] < Q16(-4.5) || abs(roll) > (int)DEG(30)
		    || pitch > (int)DEG(30) || pitch < -(int)DEG(10))
			f->crashed = 1;
	}
	if (height < Q16(0.5) || (height < Q16(3) && abs((int16_t)(f->roll >> 16)) > (int)DEG(50)))
		f->crashed = 1;                 /* on its belly or a wing */
	f->on_ground = touching != 0;
	accel[2] += load;

	/* rolling friction and brakes, but never enough to go backwards */
	slow = TIMES(load, 0.02) + (c->brake ? TIMES(load, 0.35) : 0);
	slow = clamp(ahead * FLIGHT_HZ / 2, slow);
	/* the tyres resist going sideways; the pedals steer the nose wheel */
	grip = TIMES(nose, 0.6);
	slip = aside + TIMES(f->r, 1.0) + TIMES(f->r, 0.2) - TIMES(fx_mul14(ahead, f->rudder), 0.12);
	slip = clamp(slip * 8, grip);
	side -= slip;
	turn[2] -= TIMES(slip, 0.469);          /* 1.2 m ahead, over the yaw inertia */
	if (labs(ahead) < Q16(1)) {     /* standing, they hold against the wind altogether */
		side -= clamp(fx_mul14(accel[0], ch) - fx_mul14(accel[1], sh), TIMES(load, 0.4));
		turn[2] -= clamp(turn[2], TIMES(load, 0.2));
	}
	grip = TIMES(load - nose, 0.6);
	slip = clamp((aside - TIMES(f->r, 0.4)) * 8, grip);
	side -= slip;
	turn[2] += TIMES(slip, 0.156);
	accel[0] += fx_mul14(side, ch) - fx_mul14(slow, sh);
	accel[1] -= fx_mul14(side, sh) + fx_mul14(slow, ch);
}

static void air(flight_t *f, const matrix_t *m, int32_t accel[3], int32_t turn[3])
{
	int32_t body[3], speed, force, alpha, beta, cl, cd, cy, cm, croll, cyaw, sigma, power;
	int32_t p, q, r, out, up, side, ca, sa, metres = f->pos.z >> 8, before = f->airspeed;
	int i;

	for (i = 0; i < 3; i++)                 /* right, up, ahead, through the air */
		body[i] = fx_mul14(f->v[0] - f->wind[0], m->m[i][0]) + fx_mul14(f->v[1] - f->wind[1], m->m[i][1])
		        + fx_mul14(f->v[2] - f->wind[2], m->m[i][2]);
	speed = (int32_t)fx_isqrt((uint32_t)((body[0] >> 10) * (body[0] >> 10)
	        + (body[1] >> 10) * (body[1] >> 10) + (body[2] >> 10) * (body[2] >> 10)));     /* 1/64 m/s */
	/* air density over that at sea level */
	sigma = Q14(1) - metres * 1573 / 1000 + metres / 8 * (metres / 8) / 257000;
	f->airspeed = fx_mul14(speed, (int32_t)fx_isqrt((uint32_t)sigma << 14));

	f->gaining += (clamp((f->airspeed - before) * (65536 / 64) * FLIGHT_HZ, Q16(5)) - f->gaining) / 16;

	/* full power gives less the faster it goes */
	power = Q16(2.301) - speed * 9 - (speed * speed >> 6) * 8 / 67;
	accel[0] += fx_mul14(fx_mul14(fx_mul14(power, sigma), f->throttle), m->m[2][0]);
	accel[1] += fx_mul14(fx_mul14(fx_mul14(power, sigma), f->throttle), m->m[2][1]);
	accel[2] += fx_mul14(fx_mul14(fx_mul14(power, sigma), f->throttle), m->m[2][2]);
	f->stalled = 0;
	f->alpha = 0;
	f->slip = 0;
	if (speed < 2 * 64)
		return;

	/* acceleration for a coefficient of one: half rho v2 S / m */
	force = fx_mul14((speed * speed >> 6) * 311 >> 5, sigma);
	alpha = fx_angle(-body[1], body[2]);
	beta = fx_angle(body[0], labs(body[2]));
	f->alpha = alpha;
	f->stalled = alpha > Q14(0.21) && !f->on_ground;

	/* turning rates as the angles they give the airflow at the wing tips and the tail */
	p = clamp(f->p, Q16(6)) * 87 / speed;
	q = (clamp(f->q, Q16(6)) * 191 >> 4) / speed;
	r = clamp(f->r, Q16(6)) * 87 / speed;

	cl = lift(alpha, f->flaps);
	cd = Q14(0.031) + TIMES(fx_mul14(cl, cl), 0.054) + TIMES(f->flaps, 0.06)
	   + TIMES(Q14(1) - f->throttle, 0.016) + TIMES(labs(beta), 0.17);
	if (labs(alpha) > STALL)
		cd += clamp(labs(alpha) - STALL, Q14(1)) * 5 / 4;
	cy = clamp(beta, Q14(0.5));
	cm = clamp(alpha, Q14(0.6));
	croll = TIMES(cy, -0.089) - TIMES(p, 0.47) + TIMES(r, 0.096)
	      + TIMES(f->aileron, 0.045) + TIMES(f->rudder, 0.003);
	cyaw = TIMES(cy, 0.065) - TIMES(p, 0.03) - TIMES(r, 0.099)
	     - TIMES(f->aileron, 0.004) + TIMES(f->rudder, 0.018);
	cm = Q14(-0.015) - TIMES(cm, 0.89) - q * 17 + TIMES(f->elevator, 0.38) + TIMES(f->trim, 0.25)
	   - TIMES(f->flaps, 0.03);
	/* Left alone, a light aircraft climbs and sinks in slow waves for minutes. Without the
	 * feel of a real stick that is hard to stop, so the nose rises a little as speed is
	 * gained and drops as it is lost. At a steady speed this does nothing. */
	if (!f->on_ground)
		cm += TIMES(f->gaining >> 2, STEADY);
	cy = TIMES(cy, -0.31) - TIMES(f->rudder, 0.05);

	turn[0] += (fx_mul14(force, croll) * 283) >> 5;
	turn[1] += TIMES(fx_mul14(force, cm), 0.8515);
	turn[2] += (fx_mul14(force, cyaw) * 273) >> 6;

	/* lift and drag are across and along the airflow: turn them to the aircraft's axes */
	ca = Q14(1) - fx_mul14(alpha, alpha) / 2;
	sa = alpha - fx_mul14(fx_mul14(alpha, alpha), alpha) / 6;
	ca = clamp(ca, Q14(1));
	sa = clamp(sa, Q14(1));
	if (labs(alpha) > Q14(1.2)) {           /* falling flat or backwards: only the drag matters */
		ca = body[2] < 0 ? -Q14(0.3) : Q14(0.3);
		sa = alpha < 0 ? -Q14(1) : Q14(1);
	}
	cl = fx_mul14(force, cl);
	cd = fx_mul14(force, cd);
	side = fx_mul14(force, cy);
	f->slip = side;
	out = fx_mul14(cl, sa) - fx_mul14(cd, ca);
	up = fx_mul14(cl, ca) + fx_mul14(cd, sa);
	for (i = 0; i < 3; i++)
		accel[i] += fx_mul14(clamp(out, Q16(100)), m->m[2][i]) + fx_mul14(clamp(up, Q16(100)), m->m[1][i])
		          + fx_mul14(clamp(side, Q16(100)), m->m[0][i]);
}

static void move_controls(flight_t *f, const controls_t *c)
{
	/* a key held down moves the stick over, and it comes back when let go */
	approach(&f->elevator, c->pull * Q14(1), c->pull ? 165 : 660);
	approach(&f->aileron, c->right * Q14(1), c->right ? 500 : 900);
	approach(&f->rudder, c->rudder * Q14(1), c->rudder ? 500 : 900);
	f->throttle = clamp(f->throttle + c->throttle * 110, Q14(1));
	if (f->throttle < 0)
		f->throttle = 0;
	/* a tap is a fine adjustment, and held down it speeds up */
	f->trim_rate = c->trim ? f->trim_rate + (f->trim_rate < 50) : 7;
	f->trim = clamp(f->trim + c->trim * f->trim_rate, Q14(1));
	approach(&f->flaps, f->flap_lever * Q14(1) / 3, 70);
}

/* The wind here, and what airliners call the F-factor: the wind changing to come from behind,
 * over gravity, and the air sinking, over the airspeed. */
static void feel_wind(flight_t *f, const ground_t *g)
{
	int32_t was[2], change, loss;

	was[0] = f->wind[0];
	was[1] = f->wind[1];
	wind_step(&f->weather, &f->pos, g ? ground_height(g, f->pos.x, f->pos.y) : 0, f->wind);
	change = fx_mul14(f->wind[0] - was[0], fx_sin(f->cam.heading)) + fx_mul14(f->wind[1] - was[1], fx_cos(f->cam.heading));
	if (f->on_ground || f->airspeed < 20 * 64) {
		f->loss = f->shear = 0;
		return;
	}
	loss = clamp(change, Q16(1)) * FLIGHT_HZ / 39 - (f->wind[2] >> 4) * 4 / (f->airspeed >> 4) * 16;
	f->loss += (clamp(loss, Q14(1)) - f->loss) / 200;
	f->shear = f->loss > (f->shear ? Q14(0.05) : Q14(0.1));
}

/* The turn dial. The nose swings to and fro for some seconds after every roll, which is damped away:
 * what the bank gives at this speed comes at once, and the rest of the true rate with a lag. */
static void feel_turn(flight_t *f, int32_t rate, int16_t sr, int16_t cr)
{
	int32_t banked = 0;

	if (!f->on_ground && f->airspeed > 20 * 64)     /* g times the tangent, over the speed */
		banked = sr * 16384 / (cr > Q14(0.26) ? cr : Q14(0.26)) * 2511 / f->airspeed;
	f->skid += ((rate - banked) * 16 - f->skid) / (4 * FLIGHT_HZ);
	f->turning = banked + f->skid / 16;
}

/* On its wheels the aircraft never quite comes to rest: the springs work in whole numbers. Where that is on the edge between
 * two angles the view would jump to and fro, so it takes more than that to move it. In the air it follows at once. */
#define REST 0x2000                     /* an eighth of the smallest angle */

static void look(angle_t *shown, uint32_t exact, int resting)
{
	const int32_t off = beyond(*shown, exact);

	if (!resting || off < -REST || off >= 0x10000 + REST)
		*shown = (angle_t)(exact >> 16);
}

void flight_step(flight_t *f, const controls_t *c, const ground_t *g)
{
	int32_t accel[3] = { 0, 0, -GRAVITY }, turn[3] = { 0, 0, 0 };
	fix8 *pos[3];
	matrix_t m;
	int32_t cp, lean;
	int16_t sr, cr;
	fix8 eyes;
	int i;

	if (f->crashed)
		return;
	move_controls(f, c);
	camera_matrix(&m, &f->cam);
	feel_wind(f, g);
	air(f, &m, accel, turn);
	if (g)
		wheels(f, c, g, &m, accel, turn);
	else
		f->on_ground = 0;

	pos[0] = &f->pos.x;
	pos[1] = &f->pos.y;
	pos[2] = &f->pos.z;
	for (i = 0; i < 3; i++) {
		int32_t step;

		f->v[i] = clamp(f->v[i] + accel[i] / FLIGHT_HZ, Q16(150));
		step = f->v[i] / FLIGHT_HZ + f->pos_low[i];
		*pos[i] += step >> 8;
		f->pos_low[i] = (uint8_t)step;
	}
	f->p = clamp(f->p + clamp(turn[0], Q16(200)) / FLIGHT_HZ, Q16(6));
	f->q = clamp(f->q + clamp(turn[1], Q16(200)) / FLIGHT_HZ, Q16(6));
	f->r = clamp(f->r + clamp(turn[2], Q16(200)) / FLIGHT_HZ, Q16(6));

	/* body rates to the rates of the three angles; 1669 / 8 is a step in units of angle */
	sr = fx_sin(f->cam.roll);
	cr = fx_cos(f->cam.roll);
	cp = fx_cos(f->cam.pitch);
	if (cp < Q14(0.05))
		cp = Q14(0.05);
	lean = (fx_mul14(f->q, sr) + fx_mul14(f->r, cr)) * 1024 / (cp >> 4);
	lean = clamp(lean, Q16(15));
	feel_turn(f, lean, sr, cr);
	f->heading += (uint32_t)(lean * 1669 >> 3);
	f->pitch += (uint32_t)((fx_mul14(f->q, cr) - fx_mul14(f->r, sr)) * 1669 >> 3);
	f->roll += (uint32_t)(clamp(f->p + fx_mul14(lean, fx_sin(f->cam.pitch)), Q16(15)) * 1669 >> 3);
	if ((int32_t)f->pitch > 0x40000000 || (int32_t)f->pitch < -0x40000000) {
		f->pitch = 0x80000000u - f->pitch;      /* over the top */
		f->heading += 0x80000000u;
		f->roll += 0x80000000u;
	}
	look(&f->cam.heading, f->heading, f->on_ground);
	look(&f->cam.pitch, f->pitch, f->on_ground);
	look(&f->cam.roll, f->roll, f->on_ground);
	eyes = f->cam.pos.z;
	f->cam.pos = f->pos;
	f->cam.pos.z += EYE_UP;
	if (f->on_ground && labs(f->cam.pos.z - eyes) < 2)      /* the same for the height: 4 mm */
		f->cam.pos.z = eyes;
}

void flight_run(flight_t *f, const controls_t *c, const scene_t *scene, int steps)
{
	ground_t g;

	ground_find(scene, f->pos.x, f->pos.y, &g);
	while (steps-- > 0)
		flight_step(f, c, &g);
	world_near(&f->pos);
}

void flight_start(flight_t *f, const camera_t *where, const scene_t *scene)
{
	ground_t g;

	memset(f, 0, sizeof *f);
	f->cam = *where;
	f->pos = where->pos;
	world_near(&f->pos);
	ground_find(scene, f->pos.x, f->pos.y, &g);
	f->pos.z = ground_height(&g, f->pos.x, f->pos.y) + FIX8(1.17);
	f->cam.pos.z = f->pos.z + EYE_UP;
	f->heading = (uint32_t)where->heading << 16;
	f->trim = Q14(0.45);            /* for climbing away at about 70 knots */
	f->on_ground = 1;
}

void flight_aloft(flight_t *f, const vec3 *pos, angle_t heading)
{
	memset(f, 0, sizeof *f);
	f->pos = f->cam.pos = *pos;
	world_near(pos);
	f->heading = (uint32_t)heading << 16;
	f->cam.heading = heading;
	f->v[0] = 38 * 4 * fx_sin(heading);
	f->v[1] = 38 * 4 * fx_cos(heading);
	f->throttle = Q14(0.5);
	f->trim = Q14(0.37);
}

int32_t flight_knots(const flight_t *f) { return f->airspeed * 311 / 10240; }
int32_t flight_feet(const flight_t *f)  { return f->pos.z / 64 * 105 / 128; }
int32_t flight_climb(const flight_t *f) { return (f->v[2] >> 8) * 197 / 256; }

int32_t flight_ground_knots(const flight_t *f)
{
	int32_t x = f->v[0] >> 10, y = f->v[1] >> 10;           /* 1/64 m/s */

	return (int32_t)fx_isqrt((uint32_t)(x * x + y * y)) * 311 / 10240;
}

angle_t flight_track(const flight_t *f)
{
	if (labs(f->v[0]) + labs(f->v[1]) < Q16(2))
		return f->cam.heading;          /* too slow to tell */
	return (angle_t)fx_mul14(fx_angle(f->v[0], f->v[1]), 10430);
}
