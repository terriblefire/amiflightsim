/* Flies the aircraft on the Mac against the Cessna 172N handbook (at 2300 lb, sea level):
 * the test pilot below holds speeds and heights by moving the real controls. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/flight.h"

static int failures;

static void check(const char *what, double got, double low, double high, const char *book)
{
	int ok = got >= low && got <= high;

	printf("  %-34s %8.1f   (allowed %.0f to %.0f; handbook: %s)%s\n", what, got, low, high, book,
	       ok ? "" : "   WRONG");
	failures += !ok;
}

static double knots(const flight_t *f) { return f->airspeed / 64.0 * 1.94384; }
static double degrees(uint32_t a)      { return (int32_t)a / 4294967296.0 * 360; }
static double fpm(const flight_t *f)   { return f->v[2] / 65536.0 * 196.85; }
static double feet(const flight_t *f)  { return f->pos.z / 256.0 * 3.28084; }

static void airborne(flight_t *f, double kt, double ft, double throttle, int flaps)
{
	memset(f, 0, sizeof *f);
	f->pos.z = (fix8)(ft / 3.28084 * 256);
	f->v[1] = (int32_t)(kt / 1.94384 * 65536);
	f->throttle = (int32_t)(throttle * 16384);
	f->flap_lever = flaps;
	f->flaps = flaps * 16384 / 3;
	f->trim = 4000;
}

/* Hold a speed with the elevator (kt > 0), or level flight (kt = 0), wings level. */
static void pilot(flight_t *f, double kt, int seconds)
{
	controls_t none = { 0 };
	int i;

	for (i = 0; i < seconds * FLIGHT_HZ; i++) {
		double want = kt > 0 ? (knots(f) - kt) * 0.9 : -fpm(f) * 0.012 + 1.5;
		double e;

		want = want > 16 ? 16 : want < -12 ? -12 : want;
		e = (want - degrees(f->pitch)) * 0.05 - f->q / 65536.0 * 0.5;
		f->elevator = (int32_t)(fmax(-1, fmin(1, e)) * 16384);
		f->trim += (int32_t)(e * 60);
		f->aileron = (int32_t)(fmax(-1, fmin(1, -degrees(f->roll) * 0.03)) * 16384);
		flight_step(f, &none, NULL);
	}
}

static void performance(void)
{
	flight_t f;
	double start, low = 999, z, y;
	int i, flaps;

	airborne(&f, 110, 0, 1, 0);
	pilot(&f, 0, 120);
	check("level at full power, knots", knots(&f), 116, 130, "125");

	airborne(&f, 73, 0, 1, 0);
	pilot(&f, 73, 40);
	start = feet(&f);
	pilot(&f, 73, 30);
	check("climb at 73 knots, ft/min", (feet(&f) - start) * 2, 650, 850, "770");

	airborne(&f, 65, 3000, 0, 0);
	pilot(&f, 65, 40);
	z = feet(&f);
	y = f.pos.y / 256.0 * 3.28084;
	pilot(&f, 65, 60);
	check("glide at 65 knots, ratio x10", (f.pos.y / 256.0 * 3.28084 - y) / (z - feet(&f)) * 10, 80, 105, "about 90");

	for (flaps = 0; flaps <= 3; flaps += 3) {       /* a knot a second slower until it drops */
		double kt = 65;

		airborne(&f, 65, 3000, 0.1, flaps);
		pilot(&f, 65, 20);
		for (low = 999, i = 0; i < 40; i++, kt -= 1) {
			pilot(&f, kt, 1);
			low = fmin(low, knots(&f));
			if (f.alpha > 0.25 * 16384)
				break;
		}
		check(flaps ? "stall, full flap, knots" : "stall, no flap, knots", low, flaps ? 38 : 45,
		      flaps ? 49 : 56, flaps ? "44" : "50");
	}
}

static void handling(void)
{
	controls_t none = { 0 }, c = { 0 };
	flight_t f;
	double most = -99, least = 99, rate = 0;
	int i;

	/* hands off, trimmed and then upset: it must settle, not diverge */
	airborne(&f, 100, 3000, 0.7, 0);
	pilot(&f, 0, 60);
	f.elevator = 0;
	f.q += 6000;
	f.p += 6000;
	for (i = 0; i < 120 * FLIGHT_HZ; i++) {
		flight_step(&f, &none, NULL);
		if (i > 60 * FLIGHT_HZ) {
			most = fmax(most, degrees(f.pitch));
			least = fmin(least, degrees(f.pitch));
		}
	}
	check("hands off: pitch swing after 1 min", most - least, 0, 10, "settles");
	check("hands off: bank after 2 min", fabs(degrees(f.roll)), 0, 40, "slow drift");

	/* the same for the trim: a tap is worth a knot at most, it is soon level again, and
	 * holding the key still gets somewhere */
	for (rate = 0, i = 0; i < 2; i++) {
		const int steps = i ? FLIGHT_HZ : FLIGHT_HZ / 10;
		double was;
		int n;

		airborne(&f, 100, 3000, 0.7, 0);
		pilot(&f, 0, 120);
		f.elevator = 0;
		for (n = 0; n < 400 * FLIGHT_HZ; n++)
			flight_step(&f, &none, NULL);
		was = knots(&f);
		c = none;
		c.trim = 1;
		most = -9999;
		least = 9999;
		for (n = 0; n < 100 * FLIGHT_HZ; n++) {
			flight_step(&f, n < steps ? &c : &none, NULL);
			if (n > 60 * FLIGHT_HZ) {
				most = fmax(most, fpm(&f));
				least = fmin(least, fpm(&f));
			}
		}
		check(i ? "trim held 1 s, knots slower" : "trim tapped, tenths of a knot slower", (was - knots(&f)) * (i ? 1 : 10),
		      i ? 6 : 1, i ? 18 : 10, i ? "a lot" : "a little");
		check("  climb and sink after 1 min, ft/min", most - least, 0, 30, "settles");
	}
	rate = 0;
	c = none;

	/* a tap on the stick is a nudge, not a leap */
	airborne(&f, 100, 3000, 0.7, 0);
	pilot(&f, 0, 60);
	f.elevator = 0;
	least = degrees(f.pitch);
	c.pull = 1;
	for (i = 0; i < 10; i++)
		flight_step(&f, &c, NULL);
	for (i = 0; i < 25; i++)
		flight_step(&f, &none, NULL);
	check("0.2 s on the stick, degrees of pitch", degrees(f.pitch) - least, 0.3, 6, "a nudge");

	airborne(&f, 110, 3000, 0.7, 0);
	c = none;
	c.right = 1;
	for (i = 0; i < 100; i++) {
		flight_step(&f, &c, NULL);
		rate = fmax(rate, f.p / 65536.0 * 57.3);
	}
	check("roll rate at 110 knots, deg/s", rate, 35, 75, "about 50 to 60");
	check("banked right turns right, deg/s", f.r / 65536.0 * 57.3 * 10, 5, 400, "right");
}

static void on_the_runway(void)
{
	ground_t g = { 0 };
	controls_t c = { 0 };
	camera_t cam = { { 0, 0, 0 }, 0, 0, 0 };
	scene_t nowhere = { 0 };
	flight_t f;
	int i;

	flight_start(&f, &cam, &nowhere);
	for (i = 0; i < 10 * FLIGHT_HZ; i++)
		flight_step(&f, &c, &g);
	check("parked: drift in 10 s, cm", hypot(f.pos.x, f.pos.y) / 2.56, 0, 5, "none");
	check("parked: height of c.g., cm", f.pos.z / 2.56, 110, 125, "on its wheels");
	check("parked: pitch, degrees", degrees(f.pitch), -2, 4, "level");
	check("parked: not crashed", f.crashed, 0, 0, "no");

	c.throttle = 1;
	while (f.on_ground && f.pos.y < FIX8(2000)) {
		c.pull = knots(&f) > 55 && degrees(f.pitch) < 7;
		flight_step(&f, &c, &g);
	}
	check("take-off run, metres", f.pos.y / 256.0, 180, 380, "245, by an expert");
	check("off centre by then, cm", fabs(f.pos.x / 2.56), 0, 300, "straight");
	c.pull = 0;
	for (i = 0; i < 20 * FLIGHT_HZ; i++)
		flight_step(&f, &c, &g);
	check("20 s later, hands off, feet", feet(&f), 60, 500, "climbing away");

	/* land: down at 65 knots, round out, hold off, brake */
	airborne(&f, 65, 200, 0, 3);
	f.on_ground = 0;
	memset(&c, 0, sizeof c);
	for (i = 0; i < 120 * FLIGHT_HZ && !f.on_ground && !f.crashed; i++) {
		double h = f.pos.z / 256.0 - 1.2, sink = h > 8 ? 65 : 0, e;
		double want = sink > 0 ? (knots(&f) - 65) * 0.9 - 2 : 1 + (-1.0 - h * 0.45 - f.v[2] / 65536.0) * 6;

		want = fmax(-9, fmin(9, want));
		e = (want - degrees(f.pitch)) * 0.07 - f.q / 65536.0 * 0.5;
		f.elevator = (int32_t)(fmax(-1, fmin(1, e)) * 16384);
		f.aileron = 0;
		flight_step(&f, &c, &g);
	}
	check("landing: not crashed", f.crashed, 0, 0, "no");
	c.brake = 1;
	for (i = 0; i < 30 * FLIGHT_HZ; i++)
		flight_step(&f, &c, &g);
	check("landing: stopped, cm/s", hypot(f.v[0], f.v[1]) / 655.36, 0, 5, "stopped");
	check("landing: still not crashed", f.crashed, 0, 0, "no");

	airborne(&f, 90, 300, 0, 0);
	f.pitch = 0u - DEG(20) * 65536u;
	for (i = 0; i < 30 * FLIGHT_HZ && !f.crashed; i++)
		flight_step(&f, &c, &g);
	check("dived into the ground: crashed", f.crashed, 1, 1, "yes");
}

/* Anything the controls can do from any attitude must stay within bounds. */
static void abuse(void)
{
	flight_t f;
	controls_t c;
	int n, i;

	for (n = 0; n < 60; n++) {
		airborne(&f, 20 + (double)(random() % 160), 10000, 1, (int)(random() % 4));
		f.pitch = (uint32_t)random() * 2u;
		f.roll = (uint32_t)random() * 2u;
		for (i = 0; i < 40 * FLIGHT_HZ; i++) {
			if (i % 40 == 0) {
				c.pull = (int)(random() % 3) - 1;
				c.right = (int)(random() % 3) - 1;
				c.rudder = (int)(random() % 3) - 1;
				c.throttle = (int)(random() % 3) - 1;
				c.trim = (int)(random() % 3) - 1;
				c.brake = 0;
			}
			flight_step(&f, &c, NULL);
			if (knots(&f) > 300 || labs((long)f.p) > 6 * 65536) {
				printf("  run %d went out of bounds at step %d, %f knots   WRONG\n", n, i, knots(&f));
				failures++;
				break;
			}
		}
	}
}

int test_flight(void)
{
	performance();
	handling();
	on_the_runway();
	abuse();
	return failures;
}
