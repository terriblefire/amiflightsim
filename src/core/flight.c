/* Forces are worked out as accelerations, 16.16 m/s2. The coefficients are the published
 * stability derivatives of the Cessna 172 and the drag, thrust and flap figures are set so
 * that it does what its handbook says (tests/test_flight.c). */
#include <stdlib.h>
#include <string.h>

#include "core/flight.h"
#include "render/render.h"

/* These are worked out by the compiler: there is no floating point at run time. */
#define Q14(x)   ((int32_t)((x) * 16384 + ((x) < 0 ? -0.5 : 0.5)))
#define Q16(x)   ((int32_t)((x) * 65536 + ((x) < 0 ? -0.5 : 0.5)))
#define TIMES(a, k)  fx_mul14((a), Q14(k))

#define EYE_UP     FIX8(0.6)            /* over the centre of gravity */
#define GEAR_H     Q16(1.25)            /* wheels under it */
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

/* Angle of (x, y) from the x axis, Q14 radians. Within 0.001. */
static int32_t angle_of(int32_t y, int32_t x)
{
	int32_t ax = labs(x), ay = labs(y), t, t2, a;

	if (!ax && !ay)
		return 0;
	t = fx_ratio15((uint32_t)(ax < ay ? ax : ay), (uint32_t)(ax < ay ? ay : ax)) >> 1;
	t2 = t * t >> 14;
	a = t * (Q14(0.9953545) - (t2 * (Q14(0.288679) - (t2 * Q14(0.079331) >> 14)) >> 14)) >> 14;
	if (ay > ax)
		a = Q14(1.570796) - a;
	if (x < 0)
		a = Q14(3.141593) - a;
	return y < 0 ? -a : a;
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

/* Wheels: a sprung nose wheel ahead of the centre of gravity and two mains behind it. */
static void wheels(flight_t *f, const controls_t *c, const ground_t *g, const matrix_t *m,
                   int32_t accel[3], int32_t turn[3])
{
	static const struct { int32_t ahead, right; } wheel[3] = {
		{ Q14(1.2), 0 }, { Q14(-0.4), Q14(-1.3) }, { Q14(-0.4), Q14(1.3) }
	};
	int32_t height = ((f->pos.z - ground_height(g, f->pos.x, f->pos.y)) << 8) + f->pos_low[2];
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
		push = -z * 41 - (f->v[2] + fx_mul14(f->q, a) - fx_mul14(f->p, r)) / 2 * 9;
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
	int32_t p, q, r, out, up, side, ca, sa, metres = f->pos.z >> 8;
	int i;

	for (i = 0; i < 3; i++)                 /* right, up, ahead; the air stands still */
		body[i] = fx_mul14(f->v[0], m->m[i][0]) + fx_mul14(f->v[1], m->m[i][1])
		        + fx_mul14(f->v[2], m->m[i][2]);
	speed = (int32_t)fx_isqrt((uint32_t)((body[0] >> 10) * (body[0] >> 10)
	        + (body[1] >> 10) * (body[1] >> 10) + (body[2] >> 10) * (body[2] >> 10)));     /* 1/64 m/s */
	/* air density over that at sea level */
	sigma = Q14(1) - metres * 1573 / 1000 + metres / 8 * (metres / 8) / 257000;
	f->airspeed = fx_mul14(speed, (int32_t)fx_isqrt((uint32_t)sigma << 14));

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
	alpha = angle_of(-body[1], body[2]);
	beta = angle_of(body[0], labs(body[2]));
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
	f->trim = clamp(f->trim + c->trim * 50, Q14(1));
	approach(&f->flaps, f->flap_lever * Q14(1) / 3, 70);
}

void flight_step(flight_t *f, const controls_t *c, const ground_t *g)
{
	int32_t accel[3] = { 0, 0, -GRAVITY }, turn[3] = { 0, 0, 0 };
	fix8 *pos[3];
	matrix_t m;
	int32_t cp, lean;
	int16_t sr, cr;
	int i;

	if (f->crashed)
		return;
	move_controls(f, c);
	camera_matrix(&m, &f->cam);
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
	f->heading += (uint32_t)(lean * 1669 >> 3);
	f->pitch += (uint32_t)((fx_mul14(f->q, cr) - fx_mul14(f->r, sr)) * 1669 >> 3);
	f->roll += (uint32_t)(clamp(f->p + fx_mul14(lean, fx_sin(f->cam.pitch)), Q16(15)) * 1669 >> 3);
	if ((int32_t)f->pitch > 0x40000000 || (int32_t)f->pitch < -0x40000000) {
		f->pitch = 0x80000000u - f->pitch;      /* over the top */
		f->heading += 0x80000000u;
		f->roll += 0x80000000u;
	}
	f->cam.heading = (angle_t)(f->heading >> 16);
	f->cam.pitch = (angle_t)(f->pitch >> 16);
	f->cam.roll = (angle_t)(f->roll >> 16);
	f->cam.pos = f->pos;
	f->cam.pos.z += EYE_UP;
}

void flight_run(flight_t *f, const controls_t *c, const scene_t *scene, int steps)
{
	ground_t g;

	ground_find(scene, f->pos.x, f->pos.y, &g);
	while (steps-- > 0)
		flight_step(f, c, &g);
}

void flight_start(flight_t *f, const camera_t *where, const scene_t *scene)
{
	ground_t g;

	memset(f, 0, sizeof *f);
	f->cam = *where;
	f->pos = where->pos;
	ground_find(scene, f->pos.x, f->pos.y, &g);
	f->pos.z = ground_height(&g, f->pos.x, f->pos.y) + FIX8(1.17);
	f->cam.pos.z = f->pos.z + EYE_UP;
	f->heading = (uint32_t)where->heading << 16;
	f->trim = Q14(0.45);            /* for climbing away at about 70 knots */
	f->on_ground = 1;
}

int32_t flight_knots(const flight_t *f) { return f->airspeed * 311 / 10240; }
int32_t flight_feet(const flight_t *f)  { return f->pos.z / 64 * 105 / 128; }
int32_t flight_climb(const flight_t *f) { return (f->v[2] >> 8) * 197 / 256; }
