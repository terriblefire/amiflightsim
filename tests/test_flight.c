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

/* A turn at rate one by the dial alone, `side` 1 = right: two minutes for all the way round. And
 * rolling into it the dial comes up to the mark without swinging far past it. */
static void rate_one(int side, double throttle)
{
	flight_t f;
	double turned = 0, most = 0, said = 0;
	int i;

	airborne(&f, 90, 3000, throttle, 0);
	for (i = 0; i < 90 * FLIGHT_HZ; i++) {
		controls_t c = { 0 };
		const uint32_t before = f.heading;
		const double dial = f.turning / 65536.0 * 180 / M_PI * side, roll = f.p / 65536.0 * 180 / M_PI * side;
		const double off = (3 - dial) * 4 - roll;       /* the stick is all or nothing */

		c.right = off > 0.3 ? side : off < -0.3 ? -side : 0;
		flight_step(&f, &c, NULL);
		if (i >= 30 * FLIGHT_HZ) {
			turned += (int32_t)(f.heading - before) / 65536.0 / 65536 * 360 * side;
			said += dial / FLIGHT_HZ;
		}
		most = fmax(most, dial);
	}
	check(side > 0 ? "rate one to the right, a minute" : "rate one to the left, a minute", turned, 170, 190, "180 degrees");
	check("  that less what the dial said", turned - said, -1, 1, "none");
	check("  the dial at most while rolling in", most, 3, 4, "3 a second");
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

/* the same at every height */
static void even_wind(wind_t *w, int from, int knots)
{
	int i;

	for (i = 0; i < WIND_LAYERS; i++)
		wind_set(w, i, from, knots);
}

static double air_at(wind_t w, double x, double feet, int axis)         /* knots */
{
	const vec3 pos = { (fix8)(x * 256), 0, (fix8)(feet / 3.28084 * 256) };
	int32_t air[3];

	wind_step(&w, &pos, 0, air);
	return air[axis] / 65536.0 * 1.944;
}

static void wind_by_height(void)
{
	wind_t w = { 0 };
	double most = 0, sink = 0, x, a, b;

	wind_set(&w, 0, 270, 10);
	check("10 kt at the surface: there", air_at(w, 0, 0, 0), 9.8, 10.2, "10");
	check("  at 2000 ft, by itself", hypot(air_at(w, 0, 2000, 0), air_at(w, 0, 2000, 1)), 17, 19, "18");
	wind_set(&w, 1, 270, 20);
	wind_set(&w, 2, 90, 30);
	wind_set(&w, 0, 270, 10);
	check("  half way to 20 kt at 1000 ft", air_at(w, 0, 500, 0), 14, 16, "15");
	check("  1500 ft, half way to 30 kt against", air_at(w, 0, 1500, 0), -6, -4, "-5");
	check("  2000 ft", air_at(w, 0, 2000, 0), -31, -29, "-30");
	w.shear = 500;
	check("shear at 500 ft: at 420 ft", air_at(w, 0, 420, 0), 9.8, 10.2, "10");
	check("  at 580 ft", air_at(w, 0, 580, 0), 19.8, 20.2, "20");

	memset(&w, 0, sizeof w);
	w.burst = 30;
	for (x = -6000; x <= 6000; x += 50) {
		most = fmax(most, air_at(w, x, 330, 0));
		sink = fmin(sink, air_at(w, x, 1000, 2));
	}
	check("30 kt microburst: outflow", most, 25, 31, "30");
	check("  sinking at 1000 ft, kt", -sink, 15, 35, "about 25");
	check("  the same both ways", fabs(air_at(w, 1000, 330, 0) + air_at(w, -1000, 330, 0)), 0, 0.1, "0");
	check("  nothing sinks into the ground", fabs(air_at(w, 0, 0, 2)), 0, 0, "0");
	/* what comes down inside a ring must go out through it */
	for (a = b = 0, x = 5; x < 900; x += 10)
		a += -air_at(w, x, 492, 2) * 2 * M_PI * x * 10;
	for (x = 2.5; x < 150; x += 5)
		b += air_at(w, 900, x * 3.28084, 0) * 2 * M_PI * 900 * 5;
	check("  air down over air out, %", a / b * 100, 90, 110, "100");
}

/* Down a 3 degree slope through a microburst; or round again at once when warned. */
static void through_burst(int strength, int heed)
{
	const controls_t none = { 0 };
	ground_t g = { 0 };
	flight_t f;
	double height = 1e9, low = 1e9, slow = 1e9, warned = -1, trim = 0;
	char what[64];
	int i, away = 0;

	airborne(&f, 75, 5000 * 0.0524 * 3.28084, 0.4, 0);
	f.pos.y = FIX8(-5000);
	f.weather.burst = strength;
	f.weather.where.y = FIX8(-1852);
	for (i = 0; i < 200 * FLIGHT_HZ && !f.crashed && f.pos.y < FIX8(away ? 4000 : -400); i++) {
		double kt = knots(&f), low_by = -f.pos.y / 256.0 * 0.0524 - f.pos.z / 256.0, want, e;

		if (f.shear && warned < 0) {
			warned = -f.pos.y / 256.0;
			away = heed;
		}
		if (away)
			want = kt < 60 ? -2 : 7;
		else {
			trim = fmax(-8, fmin(8, trim + low_by * 0.0006));
			want = fmax(-8, fmin(10, trim + low_by * 0.25));
			if (kt < 58)
				want = fmin(want, 0);
		}
		e = (want - degrees(f.pitch)) * 0.05 - f.q / 65536.0 * 0.5;
		f.elevator = (int32_t)(fmax(-1, fmin(1, e)) * 16384);
		f.aileron = (int32_t)(fmax(-1, fmin(1, -degrees(f.roll) * 0.03)) * 16384);
		f.throttle += away ? 220 : (int32_t)(fmax(-1, fmin(1, (75 - kt) * 0.1)) * 80);
		f.throttle = f.throttle < 0 ? 0 : f.throttle > 16384 ? 16384 : f.throttle;
		flight_step(&f, &none, &g);
		if (i) {
			low = fmin(low, -low_by * 3.28084);
			slow = fmin(slow, kt);
			height = away ? fmin(height, f.pos.z / 256.0 * 3.28084) : 1e9;
		}
	}
	snprintf(what, sizeof what, "%d kt burst, %s", strength, heed ? "going round" : "pressing on");
	printf("  %-34s warned %5.0f m out, slowest %3.0f kt, %5.0f ft off the slope, lowest going round %4.0f ft, %s\n", what, warned, slow, low,
	       height < 1e8 ? height : 0, f.crashed ? "CRASHED" : "flew out");
	if (strength == 0)
		check("  no warning without one", warned >= 0, 0, 0, "none");
	if (strength >= 20)
		check("  warned", warned > 0, 1, 1, "yes");
	if (strength <= 20 && heed)
		check("  flew out of it", f.crashed, 0, 0, "yes");
}

static void in_wind(void)
{
	ground_t g = { 0 };
	controls_t c = { 0 };
	camera_t cam = { { 0, 0, 0 }, 0, 0, 0 };
	scene_t nowhere = { 0 };
	flight_t f, calm;
	double most = -99, least = 99, sum = 0, x;
	int32_t air[3];
	wind_t w = { 0 };
	const vec3 high = { 0, 0, FIX8(1000) };
	int i, ahead, right, alarms = 0;

	even_wind(&w, 270, 20);
	w.gusts = 1;

	wind_on(&w, DEG(300), &ahead, &right);
	check("20 kt from 270 on 300: ahead", ahead, 17, 17, "17");
	check("  and from the left", -right, 10, 10, "10");
	for (i = 0; i < 600 * FLIGHT_HZ; i++) {
		wind_step(&w, &high, 0, air);
		x = air[0] / 65536.0 * 1.944;           /* a west wind goes east */
		most = fmax(most, x);
		least = fmin(least, x);
		sum += x;
	}
	check("gusts of 20 kt: strongest", most, 23, 27, "a third more");
	check("  weakest", least, 13, 17, "a third less");
	check("  on average", sum / (600 * FLIGHT_HZ), 19, 21, "20");

	/* in the air it is carried along, and otherwise flies as if it were calm */
	airborne(&calm, 100, 3000, 0.7, 0);
	f = calm;
	even_wind(&f.weather, 270, 20);
	f.v[0] = (int32_t)(20 / 1.94384 * 65536);
	for (i = 0; i < 60 * FLIGHT_HZ; i++) {
		flight_step(&f, &c, NULL);
		flight_step(&calm, &c, NULL);
	}
	x = fabs(knots(&f) - knots(&calm));
	check("a minute in 20 kt: carried, metres", (f.pos.x - calm.pos.x) / 256.0, 600, 635, "617");
	for (f.weather.gusts = 1, i = 0; i < 300 * FLIGHT_HZ; i++) {
		flight_step(&f, &c, NULL);
		alarms += f.shear;
	}
	check("  shear warnings in its gusts", alarms, 0, 0, "none");
	check("  speed is as in calm air", x, 0, 1, "the same");

	/* on the ground: it stays put, takes off across the wind and off sooner into it */
	for (i = 0; i < 2; i++) {
		double run[2];
		int k;

		if (!i) {
			flight_start(&f, &cam, &nowhere);
			even_wind(&f.weather, 90, 20);
			for (k = 0; k < 60 * FLIGHT_HZ; k++)
				flight_step(&f, &c, &g);
			check("parked a minute across 20 kt: moved, cm", hypot(f.pos.x, f.pos.y) / 2.56, 0, 100, "hardly");
			check("  turned, degrees", fabs(degrees(f.heading)), 0, 5, "hardly");
		}
		for (k = 0; k < 2 && i; k++) {
			flight_start(&f, &cam, &nowhere);
			even_wind(&f.weather, 0, k ? 15 : 0);
			c.throttle = 1;
			while (f.on_ground && f.pos.y < FIX8(2000)) {
				c.pull = knots(&f) > 55 && degrees(f.pitch) < 7;
				flight_step(&f, &c, &g);
			}
			run[k] = f.pos.y / 256.0;
		}
		if (i)
			check("take-off run into 15 kt, % of calm", run[1] / run[0] * 100, 55, 85, "about 70");
	}
	/* with the pedal keys, which are only up or down, by somebody who looks 5 times a second */
	for (i = 0; i < 3; i++) {
		static const char *const what[] = { "keys, across 10 kt: off the middle, m", "keys, across 15 kt: off the middle, m", "  with gusts" };
		int k;

		flight_start(&f, &cam, &nowhere);
		even_wind(&f.weather, 90, i ? 15 : 10);
		f.weather.gusts = i == 2;
		memset(&c, 0, sizeof c);
		c.throttle = 1;
		for (most = 0, k = 0; f.on_ground && f.pos.y < FIX8(2000); k++) {
			const double e = -degrees(f.heading) - f.pos.x / 256.0 * 0.4 - f.r / 65536.0 * 57.3 * 0.6;

			if (k % 10 == 0)
				c.rudder = e > 1.5 ? 1 : e < -1.5 ? -1 : 0;
			c.pull = knots(&f) > 58 && degrees(f.pitch) < 7;
			flight_step(&f, &c, &g);
			most = fmax(most, fabs(f.pos.x / 256.0));
		}
		check(what[i], most, 0, 15, "stays on");
	}
	check("  not crashed", f.crashed, 0, 0, "no");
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
		for (i = 0; i < WIND_LAYERS; i++)
			wind_set(&f.weather, i, (int)(random() % 360), (int)(random() % (WIND_MOST_UP + 1)));
		f.weather.gusts = 1;
		f.weather.burst = (int)(random() % (BURST_MOST + 1));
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
	int i, heed;

	performance();
	handling();
	rate_one(1, 0.6);
	rate_one(-1, 1);
	on_the_runway();
	in_wind();
	wind_by_height();
	for (i = 0; i <= 50; i += 10)
		for (heed = 0; heed < 2; heed++)
			through_burst(i, heed);
	abuse();
	return failures;
}
