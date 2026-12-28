/* Checks of the maths, the clipper and the polygon filler, run on the Mac. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/flight.h"
#include "core/palette.h"
#include "core/testframes.h"
#include "core/testscene.h"
#include "core/gps.h"
#include "core/world.h"
#include "render/panel.h"
#include "render/render.h"

int test_flight(void);                  /* test_flight.c */

static int failures;
#define CHECK(c, ...) \
	do { if (!(c)) { failures++; printf("%s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)

static int32_t rnd(int32_t lo, int32_t hi)
{
	return lo + (int32_t)(((uint64_t)(uint32_t)random() * (uint64_t)((int64_t)hi - lo + 1)) >> 31);
}

static void test_maths(void)
{
	int i;

	for (i = 0; i < 200000; i++) {
		int32_t a = rnd(-(1 << 28), 1 << 28), b = rnd(-16384, 16384), t = rnd(0, 32768);
		uint32_t v = (uint32_t)random() * 2u + (uint32_t)(i & 1);
		uint64_t r = fx_isqrt(v);

		CHECK(fx_mul14(a, b) == (int32_t)(((int64_t)a * b) >> 14), "mul14 %d %d", a, b);
		CHECK(fx_mulshift(a, t, 15) == (int32_t)(((int64_t)a * t) >> 15), "mul15 %d %d", a, t);
		CHECK(r * r <= v && (r + 1) * (r + 1) > v, "isqrt %u", v);
	}
	for (i = 0; i < 65536; i++) {
		double s = sin(i * M_PI / 32768) * 16384;

		CHECK(fabs(fx_sin((angle_t)i) - s) <= 1.5, "sin %d: %d, not %f", i, fx_sin((angle_t)i), s);
	}
}

static void test_matrix(void)
{
	int i, a, b, k;

	for (i = 0; i < 20000; i++) {
		camera_t c = { { 0, 0, 0 }, (angle_t)random(), (angle_t)random(), (angle_t)random() };
		matrix_t m;

		camera_matrix(&m, &c);
		for (a = 0; a < 3; a++)
			for (b = a; b < 3; b++) {
				double dot = 0;

				for (k = 0; k < 3; k++)
					dot += (double)m.m[a][k] * m.m[b][k] / (16384.0 * 16384.0);
				CHECK(fabs(dot - (a == b)) < 0.0005, "matrix rows %d.%d = %f", a, b, dot);
			}
	}
}

/* Clip random triangles; every corner left must be in view, but for rounding. */
static void test_clip(void)
{
	int i, k;

	for (i = 0; i < 200000; i++) {
		cvec a[3 + CLIP_PLANES], b[3 + CLIP_PLANES];
		const cvec *out;
		int32_t size = 1 << rnd(9, 24);
		int n;

		for (k = 0; k < 3; k++) {
			a[k].x = rnd(-size, size);
			a[k].y = rnd(-size, size);
			a[k].z = rnd(-size, size);
		}
		n = clip_face(a, b, 3, 31, &out);
		CHECK(n <= 3 + CLIP_PLANES, "clip made %d corners", n);
		for (k = 0; n >= 3 && k < n; k++) {
			double slack = 4 + size / 8192.0;

			CHECK(out[k].z >= NEAR_Z - slack && abs(out[k].x) <= out[k].z * 0.625 + slack
			      && abs(out[k].y) <= out[k].z * 0.265625 + slack,
			      "corner outside the view: %d %d %d", out[k].x, out[k].y, out[k].z);
		}
	}
}

/* Cut the window into a fan around a random point and fill it: every pixel must be
 * written exactly once, and nothing outside the window at all. */
#define GUARD (4 * SCREEN_W)
static void test_fill(void)
{
	static uint8_t mem[GUARD + SCREEN_W * VIEW_H + GUARD], one[sizeof mem], count[sizeof mem];
	int i, k, s;
	size_t p;

	for (i = 0; i < 400; i++) {
		spt rim[24], mid = { (int16_t)rnd(0, SCREEN_W * 16), (int16_t)rnd(0, VIEW_H * 16) };
		int n = 0;

		for (s = 0; s < 4; s++) {       /* anticlockwise on the screen, from top left */
			int len = s & 1 ? SCREEN_W * 16 : VIEW_H * 16, at = 0;

			for (k = 0; k < 5 && at < len; k++) {
				spt c = { 0, 0 };

				if (s == 0) { c.y = (int16_t)at; }
				if (s == 1) { c.x = (int16_t)at; c.y = VIEW_H * 16; }
				if (s == 2) { c.x = SCREEN_W * 16; c.y = (int16_t)(VIEW_H * 16 - at); }
				if (s == 3) { c.x = (int16_t)(SCREEN_W * 16 - at); }
				rim[n++] = c;
				at += rnd(1, len / 2);
			}
		}
		memset(count, 0, sizeof count);
		for (k = 0; k < n; k++) {
			spt tri[3];

			tri[0] = mid;
			tri[1] = rim[k];
			tri[2] = rim[(k + 1) % n];
			memset(one, 0, sizeof one);
			fill_poly(one + GUARD, tri, 3, 1);
			for (p = 0; p < sizeof one; p++)
				count[p] = (uint8_t)(count[p] + one[p]);
		}
		for (p = 0; p < sizeof count; p++) {
			int want = p >= GUARD && p < sizeof count - GUARD;

			if (count[p] != want) {
				CHECK(0, "fan %d: pixel %ld,%ld filled %d times", i,
				      ((long)p - GUARD) % SCREEN_W, ((long)p - GUARD) / SCREEN_W, count[p]);
				break;
			}
		}
	}
}

/* Whole frames: they stay inside their buffer, cover the window, and repeat exactly. */
static void check_frames(const scene_t *scene, const views_t *views)
{
	static uint8_t mem[2][GUARD + SCREEN_W * SCREEN_H + GUARD];
	int n, i;

	CHECK(scene && render_open(scene), "no memory for the scene");
	for (n = 0; n < views->count; n++) {
		int unwritten = 0, spilled = 0;

		for (i = 0; i < 2; i++) {
			memset(mem[i], i ? 0xff : 0xfe, sizeof mem[i]);
			testframe_draw(mem[i] + GUARD, views, n, scene);
		}
		for (i = 0; i < SCREEN_W * SCREEN_H; i++)
			unwritten += mem[0][GUARD + i] != mem[1][GUARD + i];
		for (i = 0; i < GUARD; i++)
			spilled += mem[0][i] != 0xfe || mem[0][GUARD + SCREEN_W * SCREEN_H + i] != 0xfe;
		CHECK(!unwritten && !spilled, "view %d: %d pixels unwritten, %d outside", n, unwritten, spilled);
	}
	render_close();
}

static void test_frames(void)
{
	check_frames(testscene_open(), &test_views);
	testscene_close();
}

/* A PAPI seen from 2 km out, at angles from too low to too high: red lights turn white one
 * by one. From behind there is nothing. */
static void test_papi(void)
{
	static const struct { int hundredths, reds; } from[5] = { { 220, 4 }, { 265, 3 }, { 300, 2 }, { 333, 1 }, { 380, 0 } };
	static uint8_t frame[SCREEN_W * SCREEN_H];
	static object_t o;
	static scene_t s = { .objects = 1, .object = &o, .range = { FIX8(9000), FIX8(9000), FIX8(9000), FIX8(9000) } };
	vtx16 v = { 0, 0, 0 };
	face_t f = { 0, 1, COLOR(RAMP_GREY, 15) | FACE_ONE_WAY | FACE_PAPI, DEG(180), 0, 859 };
	uint16_t index = 0;
	int n, i;

	o.radius = FIX8(1);
	o.lod[0].verts = o.lod[0].faces = o.lod[0].indices = o.lod[0].ground_verts = 1;
	o.lod[0].vert = &v;
	o.lod[0].face = &f;
	o.lod[0].index = &index;
	CHECK(render_open(&s), "no memory");
	for (n = 0; n < 6; n++) {
		camera_t cam = { { 0, -FIX8(2000), FIX8(105) }, 0, 0, 0 };
		int reds = 0, whites = 0;

		if (n < 5)      /* small angles: tan(a) = a, nearly */
			cam.pos.z = (fix8)(2000 * 256 * (from[n].hundredths * 0.000174533 * 1.0009));
		else {
			cam.pos.y = FIX8(2000);
			cam.heading = DEG(180);
		}
		render_prepare(&cam);
		render_draw(frame);
		for (i = 0; i < SCREEN_W * VIEW_H; i++) {
			reds += frame[i] == COLOR(RAMP_SIGNAL, 0);
			whites += frame[i] == COLOR(RAMP_GREY, 15);
		}
		if (n < 5)
			CHECK(reds == from[n].reds * 4 && whites == 16 - reds, "PAPI at %d/100 degrees: %d red, %d white pixels",
			      from[n].hundredths, reds, whites);
		else
			CHECK(!reds && !whites, "PAPI seen from behind");
	}
	render_close();
}

/* Updated bit by bit, the panel must look the same as when drawn afresh. */
static void test_panel(void)
{
	static uint8_t kept[SCREEN_W * SCREEN_H + GUARD], fresh[SCREEN_W * SCREEN_H + GUARD];
	nav_reading nav = { 0 }, nav_before;
	flight_t f;
	uint32_t fps = 0;
	int n, i, touched = 0;

	memset(&f, 0, sizeof f);
	memset(kept, 0xfe, sizeof kept);
	memset(fresh, 0xfe, sizeof fresh);
	panel_background(kept);
	for (n = 0; n < 3000; n++) {
		uint32_t what = (uint32_t)random();     /* which of them change */
		static flight_t before;
		uint32_t fps_before = fps;

		before = f;
		nav_before = nav;
		if (what & 16384) {
			nav.kind = (int[]){ 0, NAV_VOR, NAV_ILS, NAV_GPS }[rnd(0, 3)];
			nav.received = rnd(0, 3) != 0;
			nav.bearing = (angle_t)rnd(0, 65535);
			nav.course = (angle_t)rnd(0, 65535);
			nav.needle = rnd(-NAV_FULL, NAV_FULL);
			nav.glide = rnd(-NAV_FULL, NAV_FULL);
			nav.has_glide = rnd(0, 1);
		}
		if (what & 1) f.airspeed = rnd(0, 150 * 64);
		if (what & 2) f.cam.pitch = (angle_t)rnd(-0x4000, 0x4000);
		if (what & 4) f.cam.roll = (angle_t)rnd(0, 65535);
		if (what & 8) f.pos.z = rnd(-FIX8(100), FIX8(6000));
		if (what & 16) f.r = rnd(-60000, 60000);
		if (what & 32) f.slip = rnd(-200000, 200000);
		if (what & 64) f.cam.heading = (angle_t)rnd(0, 65535);
		if (what & 128) f.v[2] = rnd(-50 * 65536, 50 * 65536);
		if (what & 256) f.throttle = rnd(0, 16384);
		if (what & 512) f.trim = rnd(-16384, 16384);
		if (what & 1024) f.flap_lever = rnd(0, 3);
		if (what & 2048) f.stalled = rnd(0, 1);
		if (what & 4096) f.crashed = rnd(0, 1);
		if (what & 8192) fps = (uint32_t)rnd(0, 9999);
		panel_background(fresh);
		panel_update(fresh, &f, &nav, fps);
		/* its memory of what it shows must be of `kept` again */
		panel_background(kept);
		panel_update(kept, &before, &nav_before, fps_before);
		panel_update(kept, &f, &nav, fps);
		CHECK(!memcmp(kept, fresh, sizeof kept), "panel %d differs from a fresh one", n);
	}
	/* 104.2 frames a second must not lose its first digit */
	memset(&f, 0, sizeof f);
	panel_background(fresh);
	panel_update(fresh, &f, &nav, 2042);
	panel_background(kept);
	panel_update(kept, &f, &nav, 1042);
	CHECK(memcmp(kept, fresh, sizeof kept), "the frame rate loses its hundreds");
	for (i = 0; i < SCREEN_W * VIEW_H; i++)
		touched += kept[i] != 0xfe;
	for (i = SCREEN_W * SCREEN_H; i < (int)sizeof kept; i++)
		touched += kept[i] != 0xfe;
	CHECK(!touched, "the panel wrote %d pixels outside its strip", touched);
}

/* The scenery pack: whole, and with a byte missing or changed it must be refused or at
 * least do no harm (the guard allocator sees to that). */
/* the runway under the wheels, and off it */
static void check_airfield(const scene_t *scene)
{
	static int32_t trace[TRACE_SECONDS][TRACE_VALUES];
	camera_t start;
	flight_t f;
	controls_t c = { 0 };
	ground_t g;
	double best = 0;
	int i, up = 0;

	world_start(&start);
	CHECK(ground_find(scene, start.pos.x, start.pos.y, &g) && !g.water, "no ground at the start");
	CHECK(abs(ground_height(&g, start.pos.x, start.pos.y) - FIX8(11.6)) < FIX8(1.5), "ground at %.1f m",
	      ground_height(&g, start.pos.x, start.pos.y) / 256.0);
	CHECK(!ground_find(scene, FIX8(200000), 0, &g) && g.water, "ground off the map");
	for (i = 0; i < 3000; i++) {            /* there are no holes to fall into */
		fix8 x = rnd(-FIX8(51000), FIX8(51000)), y = rnd(-FIX8(51000), FIX8(51000));

		CHECK(ground_find(scene, x, y, &g), "no ground at %d %d", x >> 8, y >> 8);
		CHECK(ground_height(&g, x, y) > -FIX8(20) && ground_height(&g, x, y) < FIX8(900), "height %d m at %d %d",
		      ground_height(&g, x, y) >> 8, x >> 8, y >> 8);
	}
	flight_start(&f, &start, scene);
	flight_run(&f, &c, scene, 10 * FLIGHT_HZ);
	CHECK(f.on_ground && !f.crashed && abs(f.pos.x - start.pos.x) < FIX8(0.5) && abs(f.pos.y - start.pos.y) < FIX8(0.5),
	      "does not stay parked: moved %d %d, crashed %d", f.pos.x - start.pos.x, f.pos.y - start.pos.y, f.crashed);
	testflight(scene, &start, trace);
	for (i = 0; i < TRACE_SECONDS; i++) {
		int32_t *t = trace[i];

		if (!(t[9] & 1) && !up)
			up = i;
		best = t[2] / 256.0 > best ? t[2] / 256.0 : best;
		CHECK(!(t[9] & 2), "crashed at %d s", i);
	}
	printf("  EGPK: off the ground after %d s, up to %.0f m\n", up, best);
	CHECK(up > 8 && up < 30 && best > 100, "bad take-off");
}

static void test_world(void)
{
	static const char *path = "build/world/egpk.world", *bad = "build/world/damaged.world";
	const char *error = "not set";
	const scene_t *scene = world_open(path, &error);
	FILE *f = fopen(path, "rb");
	char *data;
	long size;
	int i;

	CHECK(scene && f && !error, "cannot load %s: %s", path, error);
	if (!scene || !f)
		return;
	check_frames(scene, &world_views);
	check_airfield(scene);
	world_close();
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	data = malloc((size_t)size);
	CHECK(data && fread(data, (size_t)size, 1, f) == 1, "cannot read %s", path);
	fclose(f);
	for (i = 0; i < 6; i++) {
		static const long at[6] = { 0, 4, 60, 300, 100000, 0 };
		char old = data[at[i]];
		FILE *out = fopen(bad, "wb");

		data[at[i]] = (char)~old;
		if (i == 5)
			data[at[i]] = old;
		fwrite(data, (size_t)(i == 5 ? size - 1 : size), 1, out);
		fclose(out);
		data[at[i]] = old;
		scene = world_open(bad, &error);
		CHECK(!scene || (i > 1 && i < 5), "damaged file %d was accepted", i);
		world_close();
	}
	remove(bad);
	free(data);
}

static int find_station(const scene_t *s, const char *name)
{
	uint32_t i;

	for (i = 0; i < s->stations; i++)
		if (!strncmp(s->station[i].ident, name, 4))
			return (int)i;
	CHECK(0, "there is no beacon %s", name);
	return 0;
}

/* a place so far out from an ILS's glide antenna, so many degrees off its two beams */
static vec3 on_ils(const station_t *b, double metres, double right, double up)
{
	double course = b->course / 65536.0 * 2 * M_PI, off = right * M_PI / 180;
	double from_loc = metres + hypot(b->pos.x - b->glide_pos.x, b->pos.y - b->glide_pos.y) / 256;
	vec3 p;

	/* angles are from the localizer, at the far end of the runway */
	p.x = b->pos.x - (fix8)(256 * from_loc * sin(course - off));
	p.y = b->pos.y - (fix8)(256 * from_loc * cos(course - off));
	metres = hypot(p.x - b->glide_pos.x, p.y - b->glide_pos.y) / 256;
	p.z = b->glide_pos.z + (fix8)(256 * metres * tan(atan(b->glide / 16384.0) + up * M_PI / 180));
	return p;
}

/* A pilot who sees only the needles and the dials. */
typedef struct { double turn, trim, knots; } pilot_t;

static double within(double v, double limit)
{
	return fmax(-limit, fmin(limit, v));
}

static void by_needles(pilot_t *p, flight_t *f, const nav_reading *r)
{
	const controls_t none = { 0 };
	const double needle = r->needle / 128.0, knots = f->airspeed / 64.0 * 1.944;
	double want, e;

	/* bank to a heading that closes on the course */
	if (r->kind == NAV_ILS) {
		p->turn += needle * 0.002;
		want = 30 * needle + p->turn;
	} else
		want = within(120 * needle, 45);
	want -= (int16_t)(f->cam.heading - r->course) / 182.04;
	e = (within(1.2 * want, 25) - (int16_t)f->cam.roll / 182.04) * 0.03 - f->p / 65536.0 * 0.3;
	f->aileron = (int32_t)(within(e, 1) * 16384);
	/* pitch for the slope, or for the height the GPS gives */
	e = r->kind == NAV_ILS && r->has_glide ? r->glide / 128.0
	  : r->feet ? within((r->feet - flight_feet(f)) / 150.0 - flight_climb(f) / 1500.0, 1) : 0;
	p->trim = within(p->trim + e * 0.004, 8);
	want = -1 + 4 * e + p->trim;
	e = (want - (int16_t)f->cam.pitch / 182.04) * 0.05 - f->q / 65536.0 * 0.5;
	f->elevator = (int32_t)(within(e, 1) * 16384);
	/* power for 75 knots */
	f->throttle += (int32_t)(within((75 - knots) * 0.1 - (knots - p->knots) * 8, 1) * 60);
	f->throttle = f->throttle < 0 ? 0 : f->throttle > 16384 ? 16384 : f->throttle;
	p->knots = knots;
	flight_step(f, &none, NULL);
}

/* metres right of the centre line */
static double off_line(const station_t *b, const vec3 *pos)
{
	double course = b->course / 65536.0 * 2 * M_PI;

	return ((pos->x - b->pos.x) * cos(course) - (pos->y - b->pos.y) * sin(course)) / 256;
}

/* Fly an ILS by the needles alone, from 9 km out and to one side, down to 60 m. */
static void fly_ils(const scene_t *s, const char *name)
{
	const station_t *b = &s->station[find_station(s, name)];
	const vec3 out = on_ils(b, 9000, 1.5, -0.3);
	nav_reading r;
	pilot_t p = { 0 };
	flight_t f;
	double off;
	int i;

	flight_aloft(&f, &out, (angle_t)b->course);
	for (i = 0; i < 400 * FLIGHT_HZ && f.pos.z - b->glide_pos.z > FIX8(60) && !f.crashed; i++) {
		nav_read(&r, s, b->frequency, 0, &f.pos, f.cam.heading);
		if (!r.received || !r.has_glide)
			break;
		by_needles(&p, &f, &r);
	}
	off = off_line(b, &f.pos);
	nav_read(&r, s, b->frequency, 0, &f.pos, f.cam.heading);
	printf("  ILS %.4s on needles: at %.0f m after %d s, %.0f m off the centre line, glide needle %d of 128, %d knots\n",
	       b->runway, (f.pos.z - b->glide_pos.z) / 256.0, i / FLIGHT_HZ, off, r.glide, (int)flight_knots(&f));
	CHECK(f.pos.z - b->glide_pos.z <= FIX8(60) && fabs(off) < 20 && abs(r.glide) < 64 && !f.crashed, "bad approach on %s", name);
}

/* The needles for a VOR, with the course so many degrees to the right of straight there. */
static nav_reading vor(const scene_t *s, const station_t *b, const vec3 *pos, int degrees)
{
	nav_reading r;

	nav_read(&r, s, b->frequency, (angle_t)(nav_bearing(pos, &b->pos) + degrees * 65536 / 360), pos, 0);
	return r;
}

static void test_nav(void)
{
	const char *error;
	const scene_t *s = world_open("build/world/egpk.world", &error);
	static const char *const ils[2] = { "IPP", "IKK" };
	/* from the middle of the runway: worked out from the latitudes and longitudes */
	static const struct { const char *name; int kind; double miles, bearing; } known[] = {
		{ "TRN", NAV_VOR, 13.4, 208.8 }, { "GOW", NAV_VOR, 22.3, 13.0 }, { "PW", NAV_NDB, 3.6, 305.2 },
	};
	nav_reading r;
	vec3 high = { 0, 0, FIX8(1000) }, low = { 0, 0, FIX8(12) };
	int k;

	CHECK(s && s->stations > 5, "no beacons: %s", error);
	if (!s)
		return;
	nav_read(&r, s, 10805, 0, &high, 0);
	CHECK(!r.kind && !r.received && r.miles10 < 0, "something on an empty frequency");
	for (k = 0; k < 3; k++) {
		const station_t *b = &s->station[find_station(s, known[k].name)];
		double bearing = nav_bearing(&high, &b->pos) / 182.04, miles = nav_distance(&high, &b->pos) / 1852.0;

		CHECK(b->kind == known[k].kind && fabs(bearing - known[k].bearing) < 1 && fabs(miles - known[k].miles) < 0.3,
		      "%s: %.1f miles, bearing %.1f", known[k].name, miles, bearing);
		if (b->kind != NAV_VOR)
			continue;
		r = vor(s, b, &high, 0);
		CHECK(r.kind == NAV_VOR && r.received && !strcmp(r.name, known[k].name) && fabs(r.miles10 / 10.0 - known[k].miles) < 0.3,
		      "%s: got %s, %.1f miles", known[k].name, r.name, r.miles10 / 10.0);
		CHECK(abs(r.needle) <= 1 && !r.from, "%s: not centred when going straight there: %d", known[k].name, r.needle);
		r = vor(s, b, &high, 5);        /* now it is to our left */
		CHECK(abs(r.needle + 64) < 3 && !r.from, "%s: 5 degrees off is %d", known[k].name, r.needle);
		r = vor(s, b, &high, 185);
		CHECK(abs(r.needle - 64) < 3 && r.from, "%s: outbound, 5 degrees off is %d", known[k].name, r.needle);
	}
	r = vor(s, &s->station[find_station(s, "TLA")], &low, 0);
	CHECK(r.miles10 < 0 || r.miles10 > 400, "Talla is at %d", r.miles10);
	for (k = 0; k < 2; k++) {
		const station_t *b = &s->station[find_station(s, ils[k])];
		vec3 p = on_ils(b, 9000, 0, 0);

		/* both ends share a frequency: the one in front is received, whatever the heading */
		nav_read(&r, s, b->frequency, 0, &p, (angle_t)(b->course + 0x8000));
		CHECK(!strncmp(r.name, b->runway, 4), "%s: received runway %s", ils[k], r.name);
		CHECK(r.received && r.has_glide && abs(r.needle) < 6 && abs(r.glide) < 12, "%s, on it: %d %d", ils[k], r.needle, r.glide);
		p = on_ils(b, 9000, 1.25, 0.35);
		nav_read(&r, s, b->frequency, 0, &p, (angle_t)b->course);
		CHECK(abs(r.needle + 64) < 6 && abs(r.glide + 64) < 12, "%s, right and high: %d %d", ils[k], r.needle, r.glide);
		p = on_ils(b, 9000, 180, 0);
		nav_read(&r, s, b->frequency, 0, &p, (angle_t)b->course);
		CHECK(strncmp(r.name, b->runway, 4), "%s is received behind it", ils[k]);
		fly_ils(s, ils[k]);
	}
	world_close();
}

static void turn(gps_t *g, knob k, int times, const scene_t *s, const vec3 *pos)
{
	while (times--)
		gps_turn(g, k, s, pos);
}

static void test_gps(void)
{
	const char *error;
	const scene_t *s = world_open("build/world/egpk.world", &error);
	vec3 pos = { 0, 0, FIX8(1000) }, p2;
	const airport_t *a;
	nav_reading r;
	place_t p;
	line_t l;
	gps_t g;
	int32_t last = 0;
	int i, n, ilss = 0;

	CHECK(s && s->airports > 3, "no airports: %s", error);
	if (!s)
		return;
	gps_open(&g, s, &pos);
	CHECK(g.vloc == 11030 && g.com == 118150 && g.com_next == 121125 && g.tune_vloc,
	      "starts with com %ld and %ld, vloc %ld", (long)g.com, (long)g.com_next, (long)g.vloc);

	/* tuning by hand reaches any frequency, and changes only the standby one */
	g.vloc_next = 11030;
	turn(&g, KNOB_MHZ_UP, 7, s, &pos);
	turn(&g, KNOB_KHZ_UP, 4, s, &pos);
	CHECK(g.vloc_next == 11750 && g.vloc == 11030, "tuned to %ld", (long)g.vloc_next);
	turn(&g, KNOB_KHZ_UP, 10, s, &pos);
	CHECK(g.vloc_next == 11700, "the kHz do not go round: %ld", (long)g.vloc_next);
	turn(&g, KNOB_KHZ_DOWN, 1, s, &pos);
	CHECK(g.vloc_next == 11795, "nor down: %ld", (long)g.vloc_next);
	turn(&g, KNOB_MHZ_UP, 1, s, &pos);
	CHECK(g.vloc_next == 10895, "nor the MHz: %ld", (long)g.vloc_next);
	turn(&g, KNOB_MHZ_DOWN, 1, s, &pos);
	turn(&g, KNOB_KHZ_DOWN, 9, s, &pos);
	turn(&g, KNOB_SWAP, 1, s, &pos);
	CHECK(g.vloc == 11750 && g.vloc_next == 11030, "swapped to %ld, %ld", (long)g.vloc, (long)g.vloc_next);
	gps_read(&r, &g, s, &pos, 0);
	CHECK(r.kind == NAV_VOR && !strcmp(r.name, "TRN"), "117.50 is %s", r.name);
	turn(&g, KNOB_COURSE, 1, s, &pos);
	gps_read(&r, &g, s, &pos, 0);
	CHECK(abs(r.needle) <= 1 && !r.from, "course knob: needle %d", r.needle);
	turn(&g, KNOB_RADIO, 1, s, &pos);
	g.com_next = 118000;
	turn(&g, KNOB_KHZ_DOWN, 1, s, &pos);
	CHECK(g.com_next == 118975, "com went to %ld", (long)g.com_next);
	turn(&g, KNOB_MHZ_DOWN, 1, s, &pos);
	CHECK(g.com_next == 136975, "com went round to %ld", (long)g.com_next);

	/* the nearest places, in order, each once */
	for (n = 0; (i = gps_nearest(s, &pos, n)) >= 0; n++) {
		CHECK(gps_place(s, i, &p), "place %d is none", i);
		p2 = pos;
		p2.z = p.pos.z;
		CHECK(nav_distance(&p2, &p.pos) >= last, "place %d is out of order", n);
		last = nav_distance(&p2, &p.pos);
	}
	for (i = 0; i < gps_places(s); i++)
		n -= gps_place(s, i, &p);
	CHECK(n == 0, "%d too many in the list", n);

	/* the frequencies of the airport, one of them entered */
	a = gps_airport(s, &pos);
	CHECK(a && !strncmp(a->ident, "EGPK", 4), "the airport is not Prestwick");
	for (n = 0; gps_line(s, a, n, &l); n++)
		ilss += l.vloc;
	CHECK(n == 5 && ilss == 2, "%d frequencies, %d ILS", n, ilss);
	g.page = GPS_RADIO;
	g.line = 0;
	turn(&g, KNOB_MORE, 50, s, &pos);
	CHECK(g.line == n - 1, "the list ends at %d", g.line);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	CHECK(g.tune_vloc && g.vloc_next == 11030, "entered %ld", (long)g.vloc_next);

	/* straight to the second nearest: on course now, off it to one side */
	g.page = GPS_MAP;
	turn(&g, KNOB_DIRECT, 1, s, &pos);
	CHECK(g.page == GPS_NEAREST && g.target < 0, "it does not ask where");
	turn(&g, KNOB_MORE, 1, s, &pos);
	turn(&g, KNOB_DIRECT, 1, s, &pos);
	gps_read(&r, &g, s, &pos, 0);
	CHECK(g.target == gps_nearest(s, &pos, 1) && r.kind == NAV_GPS && abs(r.needle) <= 1 && !r.from, "direct: needle %d", r.needle);
	p2 = pos;
	p2.x += fx_cos(r.course) * 926 / 64;    /* half a mile right */
	p2.y -= fx_sin(r.course) * 926 / 64;
	gps_read(&r, &g, s, &p2, 0);
	CHECK(abs(r.needle + 64) < 3, "half a mile right of course: %d", r.needle);
	world_close();
}

/* Load an approach with the GPS's keys and fly all of it as the GPS says: from a few miles
 * before the point where it is joined to 60 m over the runway, and then round to the hold. */
static void fly_approach(const scene_t *s, int n, int start)
{
	const approach_t *a = &s->approach[n];
	const waypoint_t *at = a->at;
	const station_t *b = NULL;
	nav_reading r;
	pilot_t p = { 0 };
	flight_t f;
	vec3 pos = at[start].pos;
	gps_t g;
	uint32_t i;
	int step, legs = 0, was, low = 0;
	double off, lost = 0, least = 1e9;
	/* come from outside, a little to one side */
	angle_t in = nav_bearing(&pos, start == APP_TURN ? &at[APP_FINAL].pos : &at[APP_TURN].pos);

	for (i = 0; i < s->stations; i++)
		if (s->station[i].kind == NAV_ILS && !strncmp(s->station[i].airport, a->airport, 4) && !strncmp(s->station[i].runway, a->runway, 4))
			b = &s->station[i];
	CHECK(b && b->frequency == a->frequency, "no ILS for %.4s %.4s", a->airport, a->runway);
	if (!b)
		return;
	pos.x -= 3000 / 64 * fx_sin((angle_t)(in + DEG(20)));
	pos.y -= 3000 / 64 * fx_cos((angle_t)(in + DEG(20)));
	flight_aloft(&f, &pos, in);
	gps_open(&g, s, &pos);
	g.vloc = 11750;
	turn(&g, KNOB_PROC, 1, s, &pos);
	turn(&g, KNOB_MORE, n, s, &pos);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	turn(&g, KNOB_MORE, start, s, &pos);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	CHECK(g.proc == n && g.leg == start && g.use_gps && g.vloc_next == a->frequency, "not loaded: %d, leg %d", g.proc, g.leg);
	turn(&g, KNOB_SWAP, 1, s, &pos);
	for (was = g.leg, step = 0; step < 1500 * FLIGHT_HZ && f.pos.z - b->glide_pos.z > FIX8(60) && !f.crashed; step++) {
		ground_t ground;

		gps_update(&g, s, &f);
		legs += g.leg != was;
		was = g.leg;
		gps_read(&r, &g, s, &f.pos, f.cam.heading);
		by_needles(&p, &f, &r);
		if (r.kind == NAV_GPS && legs)
			lost = fmax(lost, abs(r.needle));
		if (g.leg <= APP_FINAL && step % FLIGHT_HZ == 0) {
			ground_find(s, f.pos.x, f.pos.y, &ground);
			least = fmin(least, (f.pos.z - ground_height(&ground, f.pos.x, f.pos.y)) / 256.0 * 3.28);
		}
	}
	off = off_line(b, &f.pos);
	low = (f.pos.z - b->glide_pos.z) / 256;
	CHECK(low <= 60 && g.leg == APP_RUNWAY && !g.use_gps && legs == (start == APP_TURN ? 2 : 3) && fabs(off) < 25 && r.missed,
	      "%.4s %.4s from %s: %d m up, leg %d, %d legs, %.0f m off", a->airport, a->runway, at[start].name, low, g.leg, legs, off);
	CHECK(lost < NAV_FULL, "%.4s %.4s from %s: the needle went to the end", a->airport, a->runway, at[start].name);
	CHECK(least > 450, "%.4s %.4s from %s: %.0f feet over the ground", a->airport, a->runway, at[start].name, least);
	turn(&g, KNOB_OBS, 1, s, &f.pos);
	CHECK(g.leg == APP_AWAY && g.use_gps, "going round: leg %d", g.leg);
	for (i = 0; i < 1200 * FLIGHT_HZ && !f.crashed; i++) {
		vec3 level = f.pos;

		gps_update(&g, s, &f);
		gps_read(&r, &g, s, &f.pos, f.cam.heading);
		by_needles(&p, &f, &r);
		level.z = at[APP_HOLD].pos.z;
		if (g.leg == APP_HOLD && nav_distance(&level, &at[APP_HOLD].pos) < 500)
			break;
	}
	printf("  %.4s %.4s from %-5s: %4d s, %3.0f m off the centre line at %d m, needle up to %3.0f, %5.0f ft clear; round to %s in %d s at %d ft\n",
	       a->airport, a->runway, at[start].name, step / FLIGHT_HZ, off, low, lost, least, at[APP_HOLD].name, (int)i / FLIGHT_HZ, (int)flight_feet(&f));
	CHECK(i < 1200 * FLIGHT_HZ && !f.crashed && abs((int)flight_feet(&f) - (int)r.feet) < 200, "did not get to the hold: leg %d, %d feet", g.leg, (int)flight_feet(&f));
}

static void test_approach(void)
{
	const char *error;
	const scene_t *s = world_open("build/world/egpk.world", &error);
	vec3 pos = { 0, 0, FIX8(1000) };
	gps_t g;
	uint32_t i;
	int start;

	CHECK(s && s->approaches >= 2, "no approaches: %s", error);
	if (!s)
		return;
	for (i = 0; i < s->approaches; i++)
		for (start = 0; start <= APP_TURN; start++)
			fly_approach(s, (int)i, start);
	/* a loaded one: choosing a leg, going straight to one, leaving it for another place */
	gps_open(&g, s, &pos);
	turn(&g, KNOB_OBS, 1, s, &pos);
	CHECK(g.leg < 0, "went round without an approach");
	turn(&g, KNOB_PROC, 1, s, &pos);
	turn(&g, KNOB_ENTER, 2, s, &pos);
	turn(&g, KNOB_MORE, 2, s, &pos);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	CHECK(g.leg == APP_FINAL && g.from.x == s->approach[0].at[APP_TURN].pos.x, "leg %d chosen", g.leg);
	turn(&g, KNOB_DIRECT, 1, s, &pos);
	CHECK(g.leg == APP_FINAL && g.from.x == pos.x && g.page == GPS_PROC, "leg %d straight", g.leg);
	turn(&g, KNOB_MORE, 50, s, &pos);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	CHECK(g.view == PROC_LIST && g.leg == APP_FINAL, "the last line is not to choose another");
	turn(&g, KNOB_DIRECT, 2, s, &pos);
	CHECK(g.leg < 0 && g.target >= 0, "still on the approach");
	world_close();
}

static void test_flying(void)
{
	failures += test_flight();
}

int main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } parts[] = {
		{ "maths", test_maths }, { "matrix", test_matrix }, { "clip", test_clip },
		{ "fill", test_fill }, { "frames", test_frames }, { "panel", test_panel }, { "papi", test_papi }, { "nav", test_nav }, { "gps", test_gps }, { "approach", test_approach }, { "world", test_world }, { "flight", test_flying },
	};
	size_t i;

	alarm(60);
	for (i = 0; i < sizeof parts / sizeof parts[0]; i++)
		if (argc == 2 && !strcmp(argv[1], parts[i].name)) {
			parts[i].run();
			if (failures)
				printf("%s: %d checks FAILED\n", argv[1], failures);
			else
				printf("%s: passed\n", argv[1]);
			return failures != 0;
		}
	printf("usage: test_core maths|matrix|clip|fill|frames|panel|papi|nav|gps|approach|world|flight\n");
	return 2;
}
