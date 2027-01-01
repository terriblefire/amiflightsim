/* A flat four of 180 hp on a fixed propeller with two blades. Four times in two turns of the crank a cylinder fires, and the
 * propeller's blades pass as often: both are heard at twice the revolutions. No two cylinders are alike, which gives the
 * slower throb. Everything is integers: it sounds the same on the Mac. */
#include "core/engine.h"

#define WARNER ((int32_t)(0.15 * 16384))       /* radians; it stalls at 0.21 */
#define STEP 32                         /* samples between two looks at what is wanted */

/* One cylinder's push and the blade that follows it, 64 steps from one firing to the next. */
static const int8_t push[65] = {
	0, 34, 70, 98, 116, 124, 122, 112, 97, 80, 62, 45, 30, 17, 6, -3, -10, -16, -20, -22, -22, -20, -16, -11, -6, -1, 4, 8, 11, 12, 12, 10,
	6, 1, -5, -11, -17, -22, -26, -28, -29, -29, -28, -27, -26, -25, -25, -25, -26, -27, -28, -29, -30, -30, -30, -29, -28, -26, -24, -21, -18, -14, -10, -5, 0
};
static const int16_t cylinder[4] = { 256, 214, 240, 198 };

static int32_t less(int32_t v, int32_t most) { return v < 0 ? 0 : v > most ? most : v; }

/* A fixed propeller: how fast it turns depends on the throttle and on the air that meets it. */
void engine_hear(engine_t *e, const flight_t *f)
{
	const int32_t knots = flight_knots(f), ground = f->on_ground ? flight_ground_knots(f) : 0;

	e->rpm = f->crashed ? 0 : less(700 + (f->throttle * 1560 >> 14) + knots * 4, 2750);
	e->load = f->crashed ? 0 : less(50 + (f->throttle * 206 >> 14), 256);
	e->air = f->crashed ? 0 : less(knots * knots / 64, 256);
	e->wheels = f->crashed ? 0 : less(ground * 5, 256);
	e->warner = !f->on_ground && !f->crashed && f->alpha > WARNER;
}

static void follow(int32_t *v, int32_t to, int shift) { *v += ((to << 4) - *v) / (1 << shift); }

void engine_make(engine_sound_t *s, const engine_t *e, int8_t *out, int samples)
{
	int32_t step = 0, load = 0, loud = 0, air = 0, wheels = 0, warner = 0;
	int i;

	for (i = 0; i < samples; i++) {
		const uint32_t at = s->turn;
		int32_t v, a, n;

		if (!(i % STEP)) {
			follow(&s->rpm, e->rpm, 5);     /* it takes a moment to run up */
			follow(&s->load, e->load, 4);
			follow(&s->air, e->air, 5);
			follow(&s->wheels, e->wheels, 4);
			follow(&s->warner, e->warner ? 256 : 0, 2);
			/* two turns are all 32 bits: 2^32 / 120 / rate = 3246.4 for each rpm, of which we have 16 */
			step = s->rpm * (int32_t)(4294967296.0 / 120 / ENGINE_RATE / 16);
			load = s->load >> 4;
			loud = s->rpm < 200 * 16 ? 0 : 70 + load * 3 / 4;       /* it stands still */
			air = s->air >> 4;
			wheels = s->wheels >> 4;
			warner = s->warner >> 4;
		}
		s->turn += (uint32_t)step;
		a = push[at >> 24 & 63];
		a += ((push[(at >> 24 & 63) + 1] - a) * (int32_t)(at >> 16 & 0xff)) >> 8;
		a = a * cylinder[at >> 30] >> 8;
		s->noise = s->noise * 1664525 + 1013904223;
		n = (int32_t)s->noise >> 24;
		/* more rasp with more power: the exhaust's noise comes with each push */
		s->low += (a * 16 - s->low) * (40 + load) >> 9;
		v = (s->low >> 4) * loud >> 8;
		if (loud && a > 0)
			v += a * n * load >> 18;
		s->rumble += (n * 16 - s->rumble) >> 2;         /* air: a soft hiss */
		v += (s->rumble >> 4) * air >> 9;
		s->slow += (n * 64 - s->slow) >> 5;             /* wheels: deeper */
		v += (s->slow >> 5) * wheels >> 8;
		if (warner) {
			s->horn += (uint32_t)(4294967296.0 / ENGINE_RATE * 640);
			v += ((s->horn >> 31 ? 30 : -30) + (s->horn >> 30 & 1 ? 10 : -10)) * warner >> 8;
		}
		out[i] = (int8_t)(v < -127 ? -127 : v > 127 ? 127 : v);
	}
}
