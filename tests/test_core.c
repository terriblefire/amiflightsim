/* Checks of the maths, the clipper and the polygon filler, run on the Mac. */
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/engine.h"
#include "core/menu.h"
#include "core/flight.h"
#include "core/palette.h"
#include "core/testframes.h"
#include "core/testscene.h"
#include "core/atc.h"
#include "core/gps.h"
#include "core/world.h"
#include "core/file.h"
#include "render/panel.h"
#include "render/fill.h"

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
/* How much there is of a tone, of 1000. */
static int tone(const int8_t *at, int n, double hz)
{
	double c = 0, s = 0, all = 1;
	int i;

	for (i = 0; i < n; i++) {
		c += at[i] * cos(2 * M_PI * hz * i / ENGINE_RATE);
		s += at[i] * sin(2 * M_PI * hz * i / ENGINE_RATE);
		all += at[i] * at[i];
	}
	return (int)(1000 * sqrt((c * c + s * s) * 2 / n / all));
}

static int loudness(const int8_t *at, int n)
{
	double all = 0;
	int i;

	for (i = 0; i < n; i++)
		all += at[i] * at[i];
	return (int)sqrt(all / n);
}

/* The cabin's sound: heard at twice the revolutions, louder with power; the stall warner before the stall; and then silence. */
static void test_engine(void)
{
	static int8_t heard[ENGINE_RATE * 4], *const late = heard + ENGINE_RATE * 3;
	engine_sound_t sound = { 0 };
	engine_t e = { 0 };
	flight_t f;
	const vec3 up = { 0, 0, FIX8(1000) };
	int i, n, idle, full, cruise, clipped = 0;

	flight_aloft(&f, &up, 0);
	f.throttle = 0;
	f.airspeed = 0;
	f.on_ground = 1;
	f.v[0] = f.v[1] = 0;
	engine_hear(&e, &f);
	CHECK(e.rpm == 700 && !e.warner && !e.wheels, "idle: %ld rpm", (long)e.rpm);
	engine_make(&sound, &e, heard, sizeof heard);
	idle = loudness(late, ENGINE_RATE);
	CHECK(tone(late, ENGINE_RATE, e.rpm / 30.0) > 200, "idle has no tone: %d", tone(late, ENGINE_RATE, e.rpm / 30.0));
	f.throttle = 16384;
	engine_hear(&e, &f);
	CHECK(e.rpm > 2200 && e.rpm < 2400, "full power standing: %ld rpm", (long)e.rpm);
	engine_make(&sound, &e, heard, sizeof heard);
	full = loudness(late, ENGINE_RATE);
	CHECK(tone(late, ENGINE_RATE, e.rpm / 30.0) > 300, "full power has no tone: %d", tone(late, ENGINE_RATE, e.rpm / 30.0));
	for (i = 0; i < ENGINE_RATE; i++)
		clipped += abs(late[i]) == 127;
	CHECK(full > idle * 2 && clipped < ENGINE_RATE / 50, "idle %d, full %d, %d clipped", idle, full, clipped);
	flight_aloft(&f, &up, 0);
	for (i = 0; i < 500; i++)
		flight_step(&f, &(controls_t){ 0 }, NULL);
	engine_hear(&e, &f);
	cruise = (int)e.rpm;
	CHECK(e.rpm > 1500 && e.rpm < 2700 && !e.warner && e.air, "flying: %ld rpm", (long)e.rpm);
	/* slower and slower: the warner first, and then the stall */
	f.throttle = 0;
	for (i = n = 0; i < 90 * FLIGHT_HZ && !f.stalled; i++) {       /* level as long as it can be */
		flight_step(&f, &(controls_t){ .pull = flight_climb(&f) < 0 && f.q < 1300, .throttle = -1 }, NULL);
		engine_hear(&e, &f);
		if (e.warner && !n)
			n = (int)flight_knots(&f);
	}
	n -= (int)flight_knots(&f);
	CHECK(f.stalled && n >= 5 && n <= 10, "warned %d knots before the stall at %ld", n, (long)flight_knots(&f));
	engine_make(&sound, &e, heard, sizeof heard);
	CHECK(tone(late, ENGINE_RATE, 640) > 300, "no warner: %d", tone(late, ENGINE_RATE, 640));
	f.crashed = 1;
	engine_hear(&e, &f);
	engine_make(&sound, &e, heard, sizeof heard);
	CHECK(loudness(late, ENGINE_RATE) <= 1, "it goes on after a crash: %d", loudness(late, ENGINE_RATE));
	printf("engine: loud %d idle, %d at full power; %d rpm flying; warned %d knots before the stall\n", idle, full, cruise, n);
}

/* Level, a glance is the view of who has turned; banked, the wing tips stay where they are. */
static void test_glance(void)
{
	camera_t cam = { { 0, 0, 0 }, DEG(37), 0, 0 };
	matrix_t m, want;
	int i, j, to;

	for (to = 0; to < 8; to++) {
		camera_t turned = cam;

		turned.heading = (angle_t)(cam.heading + to * 8192);
		camera_matrix(&m, &cam);
		glance_matrix(&m, to);
		camera_matrix(&want, &turned);
		for (i = 0; i < 3; i++)
			for (j = 0; j < 3; j++)
				CHECK(abs(m.m[i][j] - want.m[i][j]) <= 4, "glance %d: %d %d is %d, not %d", to, i, j, m.m[i][j], want.m[i][j]);
	}
	/* banked 30 degrees to the right, one sees the sky on the left and the ground on the right */
	cam.roll = DEG(30);
	cam.pitch = DEG(5);
	camera_matrix(&want, &cam);
	m = want;
	glance_matrix(&m, GLANCE_AHEAD);
	CHECK(!memcmp(&m, &want, sizeof m), "ahead is not as it was");
	glance_matrix(&m, GLANCE_LEFT);
	CHECK(m.m[2][2] > 8000, "to the left it is not up: %d", m.m[2][2]);
	m = want;
	glance_matrix(&m, GLANCE_RIGHT);
	CHECK(m.m[2][2] < -8000, "to the right it is not down: %d", m.m[2][2]);
}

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
			      && abs(out[k].y) <= out[k].z * (VIEW_H / 2) / 256.0 + slack,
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

	traffic_open(&(traffic_t){ 0 });        /* it makes room for the aircraft */
	CHECK(scene && render_open(scene, traffic_mover, TRAFFIC), "no memory for the scene");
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
	CHECK(render_open(&s, NULL, 0), "no memory");
	for (n = 0; n < 6; n++) {
		camera_t cam = { { 0, -FIX8(2000), FIX8(105) }, 0, 0, 0 };
		int reds = 0, whites = 0;

		if (n < 5)      /* small angles: tan(a) = a, nearly */
			cam.pos.z = (fix8)(2000 * 256 * (from[n].hundredths * 0.000174533 * 1.0009));
		else {
			cam.pos.y = FIX8(2000);
			cam.heading = DEG(180);
		}
		render_prepare(&cam, GLANCE_AHEAD);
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
	/* the row leans as the ground does when we bank, and only then */
	for (n = -2; n <= 2; n++) {
		camera_t cam = { { 0, -FIX8(600), FIX8(60) }, 0, 0, DEG(n * 20) };
		int x0 = SCREEN_W, x1 = 0, y0 = 0, y1 = 0;
		double lean;

		render_prepare(&cam, GLANCE_AHEAD);
		render_draw(frame);
		for (i = 0; i < SCREEN_W * VIEW_H; i++)
			if (frame[i] == COLOR(RAMP_GREY, 15)) {
				const int x = i % SCREEN_W, y = i / SCREEN_W;

				if (x < x0) {
					x0 = x;
					y0 = y;
				}
				if (x > x1) {
					x1 = x;
					y1 = y;
				}
			}
		lean = atan2(y0 - y1, x1 - x0 - 1) * 180 / M_PI;
		CHECK(x1 > x0 && fabs(lean - n * 20) < 9, "banked %d degrees, the PAPI leans %.0f", n * 20, lean);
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
	CHECK(!ground_find(scene, FIX8(2000000), 0, &g) && g.water, "ground off the map");
	for (i = 0; i < 3000; i++) {            /* there are no holes to fall into */
		fix8 x = rnd(-FIX8(51000), FIX8(51000)), y = rnd(-FIX8(51000), FIX8(51000));

		CHECK(ground_find(scene, x, y, &g) || (!world_tile(x, y) && g.water), "no ground at %d %d", x >> 8, y >> 8);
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

static char *read_all(const char *path, long *size)
{
	FILE *f = fopen(path, "rb");
	char *data = NULL;

	if (f) {
		fseek(f, 0, SEEK_END);
		*size = ftell(f);
		rewind(f);
		data = malloc((size_t)*size);
		if (data && fread(data, (size_t)*size, 1, f) != 1) {
			free(data);
			data = NULL;
		}
		fclose(f);
	}
	CHECK(data, "cannot read %s", path);
	return data;
}

static void write_all(const char *path, const char *data, long size)
{
	FILE *f = fopen(path, "wb");

	CHECK(f && fwrite(data, (size_t)size, 1, f) == 1, "cannot write %s", path);
	if (f)
		fclose(f);
}

static void copy_file(const char *to, const char *from)
{
	static char part[1 << 16];
	FILE *in = fopen(from, "rb"), *out = fopen(to, "wb");
	size_t n;

	CHECK(in && out, "cannot copy %s", from);
	while (in && out && (n = fread(part, 1, sizeof part, in)) > 0)
		fwrite(part, 1, n, out);
	if (in)
		fclose(in);
	if (out)
		fclose(out);
}

/* Turn all the bits of a byte round. */
static void spoil(const char *path, long at)
{
	FILE *f = fopen(path, "r+b");
	int c;

	fseek(f, at, SEEK_SET);
	c = fgetc(f);
	fseek(f, at, SEEK_SET);
	fputc(~c, f);
	fclose(f);
}

static void cut_short(const char *path)
{
	FILE *f = fopen(path, "rb");

	fseek(f, 0, SEEK_END);
	CHECK(!truncate(path, ftell(f) - 1), "cannot cut %s", path);
	fclose(f);
}

static const airport_t *airport_called(const scene_t *s, const char *ident)
{
	uint32_t i;

	for (i = 0; i < s->airports; i++)
		if (!strncmp(s->airport[i].ident, ident, 4))
			return &s->airport[i];
	return NULL;
}

/* The parts of the country: any of them does by itself, and the others add to it. */
static void check_parts(void)
{
	static const struct { const char *name, *airport, *other; int both; } part[] = {     /* Kintyre can be seen from Belfast */
		{ "scotland", "EGPK", "EGLL", 0 }, { "england-wales", "EGLL", "EGPK", 0 }, { "ireland", "EGAA", "EGLL", 1 },
	};
	static uint8_t alone[SCREEN_W * SCREEN_H], whole[SCREEN_W * SCREEN_H];
	char to[80], from[80];
	const char *error;
	const scene_t *s;
	ground_t g;
	int k, i, lists = 0;

	mkdir("build/parts", 0777);
	copy_file("build/parts/uk.nav", "build/world/uk.nav");
	CHECK(!world_open("build/parts", &error) && !*error, "a drawer with no scenery: %s", error);
	for (k = 0; k < 3; k++) {
		const airport_t *a = NULL, *b = NULL;
		camera_t cam;

		snprintf(from, sizeof from, "../world/%s", part[k].name);
		snprintf(to, sizeof to, "build/parts/%s", part[k].name);
		remove(to);
		CHECK(!symlink(from, to), "cannot make %s", to);
		for (i = 0; i < 2; i++) {               /* by itself, and with all the others */
			s = world_open(i ? "build/world" : "build/parts", &error);
			CHECK(s, "%s: %s", part[k].name, error);
			if (!s)
				break;
			a = airport_called(s, part[k].airport);
			b = airport_called(s, part[k].other);
			CHECK(a && b && flying_can_begin(s, part[k].airport) && flying_can_begin(s, part[k].other) == i, "%s: where it can be flown from", part[k].name);
			memset(&cam, 0, sizeof cam);
			cam.pos = a->pos;
			cam.pos.z += FIX8(400);
			cam.pitch = DEG(-20);
			world_near(&cam.pos);
			if (!i)
				lists = world_lists();
			/* the scenery that is there but far away makes no difference */
			CHECK(world_lists() <= 9 && (i && part[k].both ? world_lists() > lists : world_lists() == lists), "%s: %d packs in memory at %s, %d by itself",
			      part[k].name, world_lists(), part[k].airport, lists);
			CHECK(ground_find(s, a->pos.x, a->pos.y, &g) && !g.water, "no ground at %s", part[k].airport);
			CHECK(ground_find(s, b->pos.x, b->pos.y, &g) == i, "%s: ground at %s", part[k].name, part[k].other);
			render_open(s, NULL, 0);
			render_prepare(&cam, GLANCE_AHEAD);
			render_draw(i ? whole : alone);
			render_close();
			world_close();
		}
		CHECK(part[k].both || !memcmp(alone, whole, SCREEN_W * VIEW_H), "%s looks different by itself", part[k].name);
		remove(to);
	}
	remove("build/parts/uk.nav");
	rmdir("build/parts");
	/* down over the border: no holes. There are 9 squares in reach, and one on the border is in both parts */
	s = world_open("build/world", &error);
	for (i = 0; s && i <= 300; i++) {
		const vec3 at = { FIX8(100000), FIX8(20000 - i * 1000), FIX8(500) };

		world_near(&at);
		CHECK(ground_find(s, at.x, at.y, &g) || (!world_tile(at.x, at.y) && g.water), "a hole at %d %d", at.x >> 8, at.y >> 8);
		CHECK(world_lists() >= 1 && world_lists() <= 18, "%d packs in memory after %d km", world_lists(), i);
	}
	world_close();
}

/* The one that flights start in: its place, which is after the levels' ranges and the grid, is 0. */
static const char *first_pack(void)
{
	static char path[300];
	DIR *dir = opendir("build/world/scotland");
	const struct dirent *e;
	int32_t place[1] = { 1 };

	while (dir && place[0] && (e = readdir(dir))) {
		FILE *f;

		if (!strstr(e->d_name, ".world"))
			continue;
		snprintf(path, sizeof path, "build/world/scotland/%s", e->d_name);
		if ((f = fopen(path, "rb"))) {
			fseek(f, (15 + LODS) * 4, SEEK_SET);
			file_longs(f, place, 1);
			fclose(f);
		}
	}
	if (dir)
		closedir(dir);
	return path;
}

static void test_world(void)
{
	const char *const good[2] = { first_pack(), "build/world/uk.nav" };
	static const char *bad[2] = { "build/damaged/first.world", "build/damaged/uk.nav" };
	/* a byte to spoil, and whether that has to be noticed; the last is a file cut short */
	static const struct { long at; int must; } harm[2][6] = {
		{ { 0, 1 }, { 4, 1 }, { 60, 0 }, { 300, 0 }, { 100000, 0 }, { -1, 1 } },
		{ { 0, 1 }, { 4, 1 }, { 8, 1 }, { 12, 1 }, { 300, 0 }, { -1, 1 } },
	};
	const char *error = "not set";
	const scene_t *scene = world_open("build/world", &error);
	int i, k;

	CHECK(scene && !error, "cannot load the scenery: %s", error);
	if (!scene)
		return;
	check_frames(scene, &world_views);
	check_airfield(scene);
	world_close();
	check_parts();
	mkdir("build/damaged", 0777);
	copy_file(bad[0], good[0]);
	remove(bad[1]);
	CHECK(!world_open("build/damaged", &error) && strstr(error, "missing"), "a missing .nav: %s", error);
	copy_file(bad[1], good[1]);
	for (k = 0; k < 2; k++) {
		for (i = 0; i < 6; i++) {
			const long at = harm[k][i].at;

			if (at < 0)
				cut_short(bad[k]);
			else
				spoil(bad[k], at);
			scene = world_open("build/damaged", &error);
			CHECK(!scene || !harm[k][i].must, "damage %d to %s was accepted", i, good[k]);
			world_close();
			if (at >= 0)
				spoil(bad[k], at);      /* as it was */
			else
				copy_file(bad[k], good[k]);
		}
	}
	/* scenery that is damaged where it is only read in flight: it is not drawn, and nothing worse */
	for (i = 1; i < 2000; i++)
		spoil(bad[0], 400000 + i * 997L);
	scene = world_open("build/damaged", &error);
	CHECK(scene != NULL, "damage to the tiles is not for world_open() to find: %s", error);
	if (scene)
		check_frames(scene, &world_views);
	world_close();
	for (k = 0; k < 2; k++)
		remove(bad[k]);
	rmdir("build/damaged");
}

static void turn(gps_t *g, knob k, int times, const scene_t *s, const vec3 *pos)
{
	while (times--)
		gps_turn(g, k, s, pos);
}

static const airspace_t *find_airspace(const scene_t *s, const char *name)
{
	uint32_t i;

	for (i = 0; i < s->airspaces; i++)
		if (!strcmp(s->airspace[i].name, name))
			return &s->airspace[i];
	return NULL;
}

static const alert_t *find_alert(const gps_t *g, const scene_t *s, const char *name)
{
	int i;

	for (i = 0; i < g->alerts; i++)
		if (!strcmp(s->airspace[g->alert[i].space].name, name))
			return &g->alert[i];
	return NULL;
}

/* All airspaces once. */
static void look_round(gps_t *g, const scene_t *s, const flight_t *f)
{
	uint32_t i;

	for (i = 0; i < s->airspaces; i += 4)
		gps_update(g, s, f);
}

/* Flying to the traffic zone from the west at 100 knots: what is said, and when. */
static void test_alerts(const scene_t *s)
{
	const double knot = 1852.0 / 3600;
	const alert_t *a;
	flight_t f;
	gps_t g;
	int metres, last = 0, i;

	memset(&f, 0, sizeof f);
	f.pos.z = (fix8)(1000 * 0.3048 * 256);
	f.v[0] = (int32_t)(100 * knot * 65536);
	f.heading = f.cam.heading = DEG(90);
	f.pos.x = FIX8(-40000);
	gps_open(&g, s, &f.pos);
	look_round(&g, s, &f);
	look_round(&g, s, &f);
	CHECK(!find_alert(&g, s, "PRESTWICK ATZ") && !g.message, "a message from 40 km");
	for (metres = -40000; metres < 8000; metres += 200) {
		const double edge = -4630 - metres;     /* to its edge; the zone is about round the runway's middle */
		int is;

		f.pos.x = FIX8(metres);
		look_round(&g, s, &f);
		a = find_alert(&g, s, "PRESTWICK ATZ");
		is = a ? a->status : AIR_CLEAR;
		if (fabs(edge) > 500 && metres < 4000) {
			const double seconds = edge / (100 * knot);
			const int want = edge < 0 ? AIR_INSIDE : edge < 3704 ? AIR_NEAR_AHEAD : seconds < 600 ? AIR_AHEAD : AIR_CLEAR;

			if (fabs(edge - 3704) > 300 && fabs(seconds - 600) > 15)
				CHECK(is == want, "%d m from the zone: %d, not %d", (int)edge, is, want);
			if (is == AIR_AHEAD)
				CHECK(fabs(a->seconds - seconds) < 15, "%d s to go, not %.0f", (int)a->seconds, seconds);
		}
		if (is && !last)
			CHECK(g.message, "no message");
		last = is;
		for (i = 1; i < g.alerts; i++)
			CHECK(g.alert[i].status >= g.alert[i - 1].status, "they are not in order");
	}
	CHECK(last == AIR_NEAR, "just past it: %d", last);
	gps_turn(&g, KNOB_MESSAGE, s, &f.pos);
	CHECK(g.page == GPS_AIRSPACE && !g.message, "the message is not read");
	gps_turn(&g, KNOB_ENTER, s, &f.pos);
	CHECK(g.review == g.alert[0].space, "the first is not shown");
	gps_turn(&g, KNOB_MESSAGE, s, &f.pos);
	CHECK(g.page == GPS_MAP && g.review < 0, "N does not go back from there: page %d", g.page);
	/* from the pointer and an airspace's page, and with the GPS closed */
	turn(&g, KNOB_ENTER, 1, s, &f.pos);
	turn(&g, KNOB_PAGE_UP, 3, s, &f.pos);
	turn(&g, KNOB_ENTER, 1, s, &f.pos);
	i = g.review;
	turn(&g, KNOB_MESSAGE, 1, s, &f.pos);
	CHECK(g.page == GPS_AIRSPACE && !g.pointing && g.review < 0, "N shows page %d", g.page);
	turn(&g, KNOB_MESSAGE, 1, s, &f.pos);
	CHECK(g.page == GPS_MAP && g.pointing && g.right == 3 && g.review == i && i >= 0, "N does not go back to the pointer");
	turn(&g, KNOB_CLEAR, 2, s, &f.pos);
	turn(&g, KNOB_PAGE_UP, 2, s, &f.pos);
	turn(&g, KNOB_MORE, 1, s, &f.pos);
	i = g.line;
	CHECK(gps_messages(&g, 0) && g.page == GPS_AIRSPACE, "N does not open the GPS");
	CHECK(!gps_messages(&g, 1) && g.page == GPS_RADIO && g.line == i, "N does not close it again");
	CHECK(gps_messages(&g, 0) && gps_messages(&g, 0) && !gps_messages(&g, 1) && g.page == GPS_RADIO, "closed with M, and N twice");
	turn(&g, KNOB_MESSAGE, 1, s, &f.pos);
	turn(&g, KNOB_PAGE_DOWN, 1, s, &f.pos);
	turn(&g, KNOB_MESSAGE, 2, s, &f.pos);
	CHECK(g.page == GPS_PROC, "back to page %d, not to the one after N", g.page);
	f.pos.z = (fix8)(2400 * 0.3048 * 256);          /* over the top of it, with the margin */
	f.pos.x = 0;
	look_round(&g, s, &f);
	CHECK(!find_alert(&g, s, "PRESTWICK ATZ") && find_alert(&g, s, "PRESTWICK CTR"), "over the zone");
}

/* Where things are said to be in the AIP, about the middle of runway 12/30 at Prestwick. */
static void test_airspace(void)
{
	static const struct { const char *name; int east, north, under; } want[] = {
		{ "PRESTWICK CTR", 0, 0, 1 }, { "PRESTWICK CTR", 0, 38000, 0 }, { "GLASGOW CTR", 5000, 38000, 1 },
		{ "PRESTWICK ATZ", 4000, 0, 1 }, { "PRESTWICK ATZ", 5200, 0, 0 },       /* 2.5 miles */
		{ "PRESTWICK ATZ", -3000, -3000, 1 }, { "PRESTWICK ATZ", -3600, -3600, 0 },
		{ "SCOTTISH TMA 2", 0, 0, 1 },
	};
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	uint32_t i;
	int named = 0;

	CHECK(s, "no scenery");
	if (!s)
		return;
	for (i = 0; i < sizeof want / sizeof *want; i++) {
		const airspace_t *a = find_airspace(s, want[i].name);
		const vec3 pos = { FIX8(want[i].east), FIX8(want[i].north), 0 };

		CHECK(a, "there is no %s", want[i].name);
		if (a)
			CHECK(gps_under(a, &pos) == want[i].under, "%s at %d, %d: %d", a->name, want[i].east, want[i].north, !want[i].under);
	}
	for (i = 0; i < s->airspaces; i++) {
		const airspace_t *a = &s->airspace[i];

		CHECK(a->low < 19500 && a->low < a->high, "%s from %d to %d", a->name, a->low, a->high);
	}
	for (i = 0; i < s->airways; i++)
		named += strstr(s->airway[i].name, "P600") != NULL;
	CHECK(named > 2, "airway P600 has %d pieces", named);
	{
		gps_t g;
		const vec3 pos = { 0, 0, 0 };

		gps_open(&g, s, &pos);
		CHECK(g.page == GPS_MAP && !g.less && !g.pointing && g.review < 0, "the map begins with -%d", g.less);
		turn(&g, KNOB_CLEAR, 3, s, &pos);
		CHECK(g.less == 3 && !gps_drawn(&g, find_airspace(s, "PRESTWICK CTR")), "CLR three times: -%d", g.less);
		turn(&g, KNOB_CLEAR, 1, s, &pos);
		CHECK(!g.less && gps_drawn(&g, find_airspace(s, "PRESTWICK CTR")), "CLR four times: -%d", g.less);

		/* pointing at Prestwick from the runway, and at what is over it */
		turn(&g, KNOB_ENTER, 2, s, &pos);
		CHECK(g.review >= 0 && !strcmp(s->airspace[g.review].name, "PRESTWICK ATZ"), "pointing shows %ld", (long)g.review);
		CHECK(!strcmp(s->airspace[g.review].control, "PRESTWICK APPROACH") && s->airspace[g.review].khz == 129455,
		      "it is with %s on %ld", s->airspace[g.review].control, (long)s->airspace[g.review].khz);
		turn(&g, KNOB_MORE, 1, s, &pos);
		CHECK(!strcmp(s->airspace[g.review].name, "PRESTWICK CTR"), "under that is %s", s->airspace[g.review].name);
		turn(&g, KNOB_ENTER, 1, s, &pos);
		CHECK(g.com_next == 129455 && !g.tune_vloc, "standby %ld", (long)g.com_next);
		turn(&g, KNOB_CLEAR, 1, s, &pos);
		CHECK(g.review < 0 && g.pointing, "back to the pointer");
		turn(&g, KNOB_PAGE_UP, 50, s, &pos);
		CHECK(g.page == GPS_MAP && g.right == 19, "the pointer stops at %d", g.right);
		turn(&g, KNOB_CLEAR, 1, s, &pos);
		CHECK(!g.pointing && !g.less, "the pointer is gone");
	}
	test_alerts(s);
	world_close();
}

static int find_visual(const scene_t *s, const char *name)
{
	uint32_t i;

	for (i = 0; i < s->visuals; i++)
		if (!strcmp(s->visual[i].name, name))
			return (int)i;
	CHECK(0, "there is no %s", name);
	return 0;
}

typedef struct { long at; int32_t value; } harm_t;

/* A .nav with each of these numbers spoilt in turn; at counts from so many bytes before its end. */
static void damage_nav(const char *what, long before_end, const harm_t *harm, int harms)
{
	const char *error;
	long size;
	char *nav = read_all("build/world/uk.nav", &size);
	int i, k;

	if (nav) {
		mkdir("build/lanes", 0777);
		CHECK(!symlink("../world/ireland", "build/lanes/ireland"), "cannot link to the scenery");
		for (i = 0; i < harms; i++) {
			char *p = nav + size - before_end + harm[i].at, kept[4];

			memcpy(kept, p, 4);
			for (k = 0; k < 4; k++)
				p[k] = (char)((uint32_t)harm[i].value >> (24 - k * 8));
			write_all("build/lanes/uk.nav", nav, size);
			memcpy(p, kept, 4);
			CHECK(!world_open("build/lanes", &error), "damage %d to the %s was accepted", i, what);
			world_close();
		}
		remove("build/lanes/ireland");
		remove("build/lanes/uk.nav");
		rmdir("build/lanes");
	}
	free(nav);
}

/* The lanes and the information areas, which are the last in it: their counts, and the first of each. */
static void damage_ends(int32_t points, int32_t lanes, int32_t corners, int32_t infos, int32_t info_corners, int32_t codes)
{
	const long lane = 12 + points * 60, code = 12 + infos * 96 + info_corners * 8;
	const long information = code + codes * 8;
	const harm_t to_lanes[] = {
		{ 0, -1 }, { 4, 0x7fffff }, { 8, 1 },
		{ lane + 16, 0 },               /* width */
		{ lane + 24, 30000 },           /* cleared above the ceiling */
		{ lane + 28, 2 },               /* which side */
		{ lane + 32, -1 }, { lane + 32, 0x7fffffff }, { lane + 36, 1 },
	};
	const harm_t to_information[] = {
		{ 0, -1 }, { 0, 0x7fffff }, { 4, 1 }, { 8, -1 }, { 8, codes + 1 },
		{ 12 + 60, -1 }, { 12 + 80, -1 }, { 12 + 80, 0x7fffffff }, { 12 + 84, 2 },      /* kind, first corner, corners */
		{ code, 0 }, { code, 010000 }, { code + 4, 0 }, { code + 4, 010000 },
	};

	damage_nav("lanes", information + lane + lanes * 40 + corners * 8, to_lanes, sizeof to_lanes / sizeof *to_lanes);
	damage_nav("information", information, to_information, sizeof to_information / sizeof *to_information);
}

/* Reference points and lanes: where they are by the AIP, about the middle of runway 12/30 at Prestwick. */
static void test_visual(void)
{
	static const struct { const char *name; int east, north; } want[] = {
		{ "IRVINE HARBOUR", -6553, 11298 }, { "DOONFOOT (MILLENNIUM BRIDGE)", -3558, -7694 },
		{ "HEADS OF AYR", -7497, -8524 }, { "ERSKINE BRIDGE", 8243, 45753 },
	};
	static const struct { const char *airport; int points, lanes, cleared, east, north; } fields[] = {
		{ "EGPK", 11, 2, 2000, 0, 0 }, { "EGPF", 13, 3, 0, 10062, 40350 },
	};
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	vec3 pos = { 0, 0, FIX8(300) };
	nav_reading r;
	place_t p;
	gps_t g;
	uint32_t i;
	size_t k;
	int n;

	CHECK(s, "no scenery");
	if (!s)
		return;
	for (k = 0; k < sizeof want / sizeof *want; k++) {
		const visual_t *v = &s->visual[find_visual(s, want[k].name)];

		CHECK(labs(v->at.x - FIX8(want[k].east)) < FIX8(20) && labs(v->at.y - FIX8(want[k].north)) < FIX8(20), "%s is at %d, %d", v->name,
		      v->at.x >> 8, v->at.y >> 8);
	}
	for (k = 0; k < sizeof fields / sizeof *fields; k++) {
		int points = 0, lanes = 0;

		for (i = 0; i < s->visuals; i++)
			for (n = 0; n < 3; n++)
				points += !strncmp(s->visual[i].airport[n], fields[k].airport, 4);
		CHECK(points == fields[k].points, "%s has %d reference points", fields[k].airport, points);
		for (i = 0; i < s->lanes; i++) {
			const lane_t *l = &s->lane[i];
			const vec2 *end = &l->at[l->corners - 1];

			if (strncmp(l->airport, fields[k].airport, 4))
				continue;
			lanes++;
			CHECK(l->width == 3 * 1852 && l->ceiling == 3000 && l->cleared == fields[k].cleared && l->left, "%s: %d m, %d and %d ft", l->name,
			      l->width, l->ceiling, l->cleared);
			if (strcmp(l->name, "BRANCH"))  /* that one ends at another lane */
				CHECK(fabs(hypot(end->x / 256.0 - fields[k].east, end->y / 256.0 - fields[k].north) - 2.5 * 1852) < 100,
				      "%s ends at %d, %d", l->name, end->x >> 8, end->y >> 8);
		}
		CHECK(lanes == fields[k].lanes, "%s has %d lanes", fields[k].airport, lanes);
	}

	/* on the map: the points up to 10 miles, the lanes to 5, and DEL takes first the lanes away */
	gps_open(&g, s, &pos);
	CHECK(gps_visuals_drawn(&g) && gps_lanes_drawn(&g), "not on the map at 5 miles");
	turn(&g, KNOB_CLEAR, 1, s, &pos);
	CHECK(gps_visuals_drawn(&g) && !gps_lanes_drawn(&g), "after CLR");
	turn(&g, KNOB_CLEAR, 1, s, &pos);
	CHECK(!gps_visuals_drawn(&g) && !gps_lanes_drawn(&g), "after CLR twice");
	turn(&g, KNOB_CLEAR, 2, s, &pos);
	turn(&g, KNOB_MORE, 1, s, &pos);
	CHECK(gps_visuals_drawn(&g) && !gps_lanes_drawn(&g), "at 10 miles");
	turn(&g, KNOB_MORE, 1, s, &pos);
	CHECK(!gps_visuals_drawn(&g), "at 20 miles");

	/* every one can be pointed at: from 4 miles south of it, looking north, at 10 miles */
	turn(&g, KNOB_LESS, 1, s, &pos);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	turn(&g, KNOB_MORE, 6, s, &pos);        /* 10 of 24 parts ahead */
	for (i = 0; i < s->visuals; i++) {
		pos.x = s->visual[i].at.x + FIX8(rnd(-380, 380));
		pos.y = s->visual[i].at.y - FIX8(7717) + FIX8(rnd(-380, 380));
		n = gps_pointed_visual(&g, s, &pos);
		CHECK(n >= 0 && hypot(s->visual[n].at.x - s->visual[i].at.x, s->visual[n].at.y - s->visual[i].at.y) < FIX8(1100), "%s: pointing at %d",
		      s->visual[i].name, n);
	}
	/* and D flies there */
	i = (uint32_t)find_visual(s, "IRVINE HARBOUR");
	pos.x = s->visual[i].at.x;
	pos.y = s->visual[i].at.y - FIX8(7717);
	turn(&g, KNOB_DIRECT, 1, s, &pos);
	gps_read(&r, &g, s, &pos, 0);
	CHECK(g.page == GPS_NAV && !g.pointing && g.use_gps && gps_goal(&g, s, &p) && p.kind == GPS_VISUAL && !strcmp(p.ident, "IRVINE HARBOUR"),
	      "D goes to page %d", g.page);
	CHECK(r.kind == NAV_GPS && !strcmp(r.name, "IRVINE ") && abs(r.miles10 - 42) <= 1 && labs((int16_t)r.course) < 100 && !r.needle,
	      "to %s, %d tenths, course %d", r.name, (int)r.miles10, r.course);
	/* with nothing under the pointer it asks, as ever; and the list of the nearest is without them */
	pos.y = FIX8(-50000);
	pos.x = FIX8(-50000);
	g.page = GPS_MAP;
	turn(&g, KNOB_ENTER, 1, s, &pos);
	CHECK(gps_pointed_visual(&g, s, &pos) < 0, "pointing at one in the sea");
	turn(&g, KNOB_DIRECT, 1, s, &pos);
	CHECK(g.page == GPS_NEAREST && !g.pointing, "D goes to page %d, not to the list", g.page);
	for (n = 0; gps_nearest(s, &pos, n) >= 0; n++)
		CHECK(gps_nearest(s, &pos, n) < gps_places(s), "%d is in the list of the nearest", n);
	{
		const int32_t points = (int32_t)s->visuals, lanes = (int32_t)s->lanes, corners = (int32_t)s->lane_corners;
		const int32_t infos = (int32_t)s->infos, info_corners = (int32_t)s->info_corners, codes = (int32_t)s->codes;

		world_close();
		damage_ends(points, lanes, corners, infos, info_corners, codes);
	}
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
	static const controls_t none = { 0 };
	const double needle = r->needle / 128.0, knots = f->airspeed / 64.0 * 1.944;
	double want, e;

	/* bank to a heading that closes on the course */
	if (r->kind == NAV_ILS) {
		p->turn += needle * 0.002;
		want = 30 * needle + p->turn;
	} else
		want = within(120 * needle, 45);
	/* the GPS shows the track, which allows for the wind */
	want -= (int16_t)(flight_track(f) - r->course) / 182.04;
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

	nav_read(&r, s, b->frequency, (angle_t)(nav_true(nav_bearing(pos, &b->pos), &b->pos) + degrees * 65536 / 360), pos, 0);
	return r;
}

static void test_nav(void)
{
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	static const char *const ils[2] = { "IPP", "IKK" };
	/* from the middle of the runway: worked out from the latitudes and longitudes */
	static const struct { const char *name; int kind; double miles, bearing; } known[] = {
		{ "TRN", NAV_VOR, 13.4, 208.8 }, { "GOW", NAV_VOR, 22.3, 13.0 }, { "PIK", NAV_NDB, 0.6, 109.0 },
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

static void test_gps(void)
{
	const char *error;
	const scene_t *s = world_open("build/world", &error);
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
	CHECK(g.vloc == 11030 && g.com == 118155 && g.com_next == 121130 && g.tune_vloc,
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
	g.com_next = 118015;
	turn(&g, KNOB_KHZ_UP, 1, s, &pos);
	CHECK(g.com_next == 118025, "there is no channel %ld", (long)g.com_next);
	g.com_next = 118000;
	turn(&g, KNOB_KHZ_DOWN, 1, s, &pos);
	CHECK(g.com_next == 118990, "com went to %ld", (long)g.com_next);
	turn(&g, KNOB_MHZ_DOWN, 1, s, &pos);
	CHECK(g.com_next == 136990, "com went round to %ld", (long)g.com_next);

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
	for (n = 0; gps_line(s, a, &pos, n, &l); n++)
		ilss += l.vloc;
	CHECK(n == 9 && ilss == 2, "%d frequencies, %d ILS", n, ilss);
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

/* Load procedure n with the GPS's keys. */
static void load(gps_t *g, const scene_t *s, int n, int start, const vec3 *pos)
{
	const procedure_t *a = &s->procedure[n];
	int group = 0;

	while (gps_group(s, group + 1) <= (uint32_t)n)
		group++;
	gps_open(g, s, pos);
	g->vloc = 11750;
	turn(g, KNOB_PROC, 1, s, pos);
	CHECK(g->view == PROC_KINDS, "it begins with view %d", g->view);
	turn(g, KNOB_MORE, group, s, pos);
	turn(g, KNOB_ENTER, 1, s, pos);
	turn(g, KNOB_MORE, n - (int)gps_group(s, group), s, pos);
	turn(g, KNOB_ENTER, 1, s, pos);
	if (a->joins > 1) {
		turn(g, KNOB_MORE, start, s, pos);
		turn(g, KNOB_ENTER, 1, s, pos);
	}
	CHECK(g->proc == n && g->leg == start && g->use_gps && g->landing == (a->land > 0) && (!a->frequency || g->vloc_next == a->frequency),
	      "%s not loaded: %d, leg %d", a->name, g->proc, g->leg);
}

/* Fly all of an approach as the GPS says: from a few miles before the point where it is joined
 * to 60 m over the runway, and then round to the hold. */
static void fly_approach(const scene_t *s, int n, int start, const wind_t *weather)
{
	const procedure_t *a = &s->procedure[n];
	const waypoint_t *at = a->at, *runway = &at[a->land], *last = &at[a->points - 1];
	const int ils = a->kind == PROC_ILS;
	station_t beam = { 0 };         /* or what would be one */
	nav_reading r;
	pilot_t p = { 0 };
	flight_t f;
	vec3 pos = at[start].pos;
	gps_t g;
	uint32_t i;
	int step, legs = 0, was, low = 0, k;
	double off, lost = 0, least = 1e9, round = 1e9;
	int32_t missed = 0;             /* the height to climb to when going round, which is on the chart: feet */
	/* come from outside, a little to one side */
	angle_t in = nav_bearing(&pos, &at[start == a->turn ? a->turn + 1 : a->turn].pos);

	for (i = 0; ils && i < s->stations; i++)
		if (s->station[i].kind == NAV_ILS && !strncmp(s->station[i].airport, a->airport, 4) && !strncmp(s->station[i].runway, a->runway, 4))
			beam = s->station[i];
	CHECK(!ils || beam.frequency == a->frequency, "no ILS for %.4s %.4s", a->airport, a->runway);
	if (!ils) {
		beam.pos = beam.glide_pos = runway->pos;
		beam.course = nav_bearing(&runway[-1].pos, &runway->pos);
	}
	pos.x -= 3000 / 64 * fx_sin((angle_t)(in + DEG(20)));
	pos.y -= 3000 / 64 * fx_cos((angle_t)(in + DEG(20)));
	flight_aloft(&f, &pos, in);
	f.weather = *weather;
	load(&g, s, n, start, &pos);
	if (ils && weather->gusts)      /* or it does that itself */
		turn(&g, KNOB_SWAP, 1, s, &pos);
	for (was = g.leg, step = 0; step < 1800 * FLIGHT_HZ && f.pos.z - beam.glide_pos.z > FIX8(60) && !f.crashed; step++) {
		ground_t ground;

		gps_update(&g, s, &f);
		legs += g.leg != was;
		was = g.leg;
		gps_read(&r, &g, s, &f.pos, f.cam.heading);
		by_needles(&p, &f, &r);
		if (r.kind == NAV_GPS && legs)
			lost = fmax(lost, abs(r.needle));
		if (g.leg < a->land && step % FLIGHT_HZ == 0) {
			if (ground_find(s, f.pos.x, f.pos.y, &ground))
				least = fmin(least, (f.pos.z - ground_height(&ground, f.pos.x, f.pos.y)) / 256.0 * 3.28);
		}
	}
	off = off_line(&beam, &f.pos);
	low = (f.pos.z - beam.glide_pos.z) / 256;
	CHECK(low <= 60 && g.leg == a->land && g.use_gps == !ils && legs == a->land - (start < a->turn ? a->turn - 1 : a->turn)
	      && fabs(off) < (ils ? 25 : 60) && r.missed && gps_on_final(&g, s),
	      "%.4s %s from %s: %d m up, leg %d, %d legs, %.0f m off", a->airport, a->name, at[start].name, low, g.leg, legs, off);
	CHECK(lost < NAV_FULL, "%.4s %s from %s: the needle went to the end", a->airport, a->name, at[start].name);
	CHECK(least > 450, "%.4s %s from %s: %.0f feet over the ground", a->airport, a->name, at[start].name, least);
	if (!ils) {                     /* on the slope at the runway, or far too low or high before it */
		const double to_go = hypot(f.pos.x - runway->pos.x, f.pos.y - runway->pos.y) / 256 * 3.28;

		CHECK(to_go < 5000, "%.4s %s: at 60 m %.0f feet before the runway", a->airport, a->name, to_go);
	}
	turn(&g, KNOB_OBS, 1, s, &f.pos);
	CHECK(g.leg == a->land + 1 && g.use_gps, "going round: leg %d", g.leg);
	for (k = a->land + 1; k < a->points; k++)
		if (at[k].rule)
			missed = gps_feet(at[k].pos.z);
	if (!missed)                    /* not published as a rule: as high as it began */
		missed = gps_feet(at[start].pos.z);
	p = (pilot_t){ .knots = p.knots };
	for (i = 0; i < 2400 * FLIGHT_HZ && !f.crashed; i++) {
		vec3 level = f.pos;

		gps_update(&g, s, &f);
		gps_read(&r, &g, s, &f.pos, f.cam.heading);
		if (!r.feet)
			r.feet = missed;
		by_needles(&p, &f, &r);
		if (i % FLIGHT_HZ == 0) {
			ground_t ground;

			if (ground_find(s, f.pos.x, f.pos.y, &ground))
				round = fmin(round, (f.pos.z - ground_height(&ground, f.pos.x, f.pos.y)) / 256.0 * 3.28);
		}
		level.z = last->pos.z;
		if (g.leg == a->points - 1 && r.from)   /* went past: D again */
			g.from = f.pos;
		if (g.leg == a->points - 1 && nav_distance(&level, &last->pos) < 500)
			break;
	}
	printf("  %.4s %-6s from %-5s, wind %03d/%02d: %4d s, %3.0f m off the centre line at %d m, needle up to %3.0f, %5.0f ft clear; round to %s in %d s at %d ft of %d, %.0f ft clear\n",
	       a->airport, a->name, at[start].name, weather->at[0].from, weather->at[0].knots, step / FLIGHT_HZ, off, low, lost, least, last->name, (int)i / FLIGHT_HZ, (int)flight_feet(&f), (int)missed, round);
	CHECK(i < 2400 * FLIGHT_HZ, "%.4s %s: did not get to the hold: leg %d", a->airport, a->name, g.leg);
	/* there at its height, or on the way up to it */
	CHECK(abs((int)flight_feet(&f) - (int)missed) < 200 || (flight_feet(&f) < missed && flight_climb(&f) > 200),
	      "%.4s %s: at the hold at %d feet, not %d", a->airport, a->name, (int)flight_feet(&f), (int)missed);
	/* it begins at 200, lower than the minimum where there are hills */
	CHECK(round > 30, "%.4s %s: going round %.0f feet over the ground", a->airport, a->name, round);
}

/* Fly a departure from over its runway, or an arrival from its beginning, near every point. No
 * higher than a light aircraft gets. */
static void fly_route(const scene_t *s, int n)
{
	const procedure_t *a = &s->procedure[n];
	nav_reading r;
	pilot_t p = { 0 };
	flight_t f;
	gps_t g;
	vec3 pos = a->at[0].pos;
	angle_t in = nav_bearing(&pos, &a->at[1].pos);
	double worst = 0, near = 1e9, passed = 0, length = 0;
	int was, step, i, most;

	if (a->kind == PROC_DEPARTURE) {
		runway_t from;
		uint32_t i;
		int k;

		for (i = 0; strncmp(s->airport[i].ident, a->airport, 4); i++)
			;
		for (k = 0; k < s->airport[i].strips * 2; k++) {
			get_runway(&from, s, &s->airport[i], &s->strip[s->airport[i].strip + k / 2], k & 1);
			if (!strncmp(from.name, a->runway, 4))
				break;
		}
		CHECK(k < s->airport[i].strips * 2, "%s leaves from no runway", a->name);
		pos = from.at;
		in = from.course;
	} else {
		pos.x -= 3000 / 64 * fx_sin(in);
		pos.y -= 3000 / 64 * fx_cos(in);
	}
	pos.z = FIX8(300);
	flight_aloft(&f, &pos, in);
	load(&g, s, n, 0, &pos);
	for (i = 1; i < a->points; i++)
		length += hypot(a->at[i].pos.x - a->at[i - 1].pos.x, a->at[i].pos.y - a->at[i - 1].pos.y) / 256;
	most = (int)(1800 + length / 30) * FLIGHT_HZ;   /* 75 knots is 38 m a second */
	for (was = 0, step = 0; step < most && !f.crashed; step++) {
		vec3 level = f.pos;
		double d;

		gps_update(&g, s, &f);
		if (g.leg != was) {     /* turned early, but not far from it: it is nearest during the turn */
			worst = fmax(worst, passed);
			passed = near;
			near = 1e9;
			was = g.leg;
		}
		gps_read(&r, &g, s, &f.pos, f.cam.heading);
		if (r.feet > 5000)
			r.feet = 5000;
		by_needles(&p, &f, &r);
		level.z = a->at[was].pos.z;
		d = nav_distance(&level, &a->at[was].pos);
		near = fmin(near, d);
		if (was) {
			level.z = a->at[was - 1].pos.z;
			passed = fmin(passed, nav_distance(&level, &a->at[was - 1].pos));
		}
		if (was == a->points - 1 && (r.from || d < 100))
			break;
	}
	worst = fmax(worst, near);
	if (was)
		worst = fmax(worst, passed);
	printf("  %.4s %-8s %.4s: %4d s, %2d points, at most %4.0f m from one\n", a->airport, a->name, a->runway, step / FLIGHT_HZ, (int)a->points, worst);
	CHECK(step < most && !f.crashed && worst < 1000, "%s: leg %d, %.0f m from a point", a->name, was, worst);
}

static int share, share_of = 1;         /* for a test that takes long: which part of it to do */

static void test_approach(void)
{
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	vec3 pos = { 0, 0, FIX8(1000) };
	gps_t g;
	uint32_t i;
	int start, k, kinds[4] = { 0 };

	CHECK(s && s->procedures >= 2, "no procedures: %s", error);
	if (!s)
		return;
	for (i = 0; i < s->procedures; i++) {
		const procedure_t *a = &s->procedure[i];

		if (!strncmp(a->airport, "EGPK", 4))
			kinds[a->kind]++;
		if (i % (uint32_t)share_of != (uint32_t)share)
			continue;
		if (a->land < 0) {
			fly_route(s, (int)i);
			continue;
		}
		for (start = 0; start < a->joins; start++)
			for (k = 0; k < 3; k++) {
				/* calm, a steady wind across the runway, and gusts from ahead and one side */
				wind_t w = { 0 };

				wind_set(&w, 0, (atoi(a->runway) * 10 + (k == 1 ? 90 : 320)) % 360, k == 1 ? 15 : k * 8);
				w.gusts = k == 2;
				fly_approach(s, (int)i, start, &w);
			}
	}
	CHECK(kinds[PROC_ILS] == 2 && kinds[PROC_GPS] == 3 && kinds[PROC_DEPARTURE] == 7 && kinds[PROC_ARRIVAL] == 7, "Prestwick has %d, %d, %d, %d",
	      kinds[0], kinds[1], kinds[2], kinds[3]);
	/* the ILS is in use on final even if a new frequency to talk on has taken F6 since */
	for (i = 0; i < s->procedures; i++)
		if (!strncmp(s->procedure[i].airport, "EGPF", 4) && !strcmp(s->procedure[i].name, "ILS 05")) {
			const waypoint_t *at = s->procedure[i].at;
			nav_reading r;
			flight_t f;

			load(&g, s, (int)i, APP_LEFT, &pos);
			g.vloc = 11030;                 /* still Prestwick's */
			g.com_next = 118805;
			g.tune_vloc = 0;
			turn(&g, KNOB_SWAP, 1, s, &pos);
			for (k = APP_LEFT; k <= APP_FINAL; k++) {
				flight_aloft(&f, &at[k].pos, nav_bearing(&at[k == APP_LEFT ? k : k - 1].pos, &at[k == APP_LEFT ? APP_TURN : k].pos));
				gps_update(&g, s, &f);
				k = k == APP_LEFT ? APP_RIGHT : k;
			}
			gps_update(&g, s, &f);
			gps_read(&r, &g, s, &f.pos, f.cam.heading);
			CHECK(g.vloc == 11010 && g.vloc_next == 11030 && r.kind == NAV_ILS && r.received && r.has_glide && !strcmp(r.name, "05"),
			      "at the final fix: vloc %ld, leg %d, kind %d, received %d", (long)g.vloc, g.leg, r.kind, r.received);
		}
	/* a loaded one: choosing a leg, going straight to one, leaving it for another place */
	gps_open(&g, s, &pos);
	turn(&g, KNOB_OBS, 1, s, &pos);
	CHECK(g.leg < 0, "went round without an approach");
	load(&g, s, 0, 0, &pos);
	turn(&g, KNOB_MORE, 2, s, &pos);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	CHECK(g.leg == APP_FINAL && g.from.x == s->procedure[0].at[APP_TURN].pos.x, "leg %d chosen", g.leg);
	turn(&g, KNOB_DIRECT, 1, s, &pos);
	CHECK(g.leg == APP_FINAL && g.from.x == pos.x && g.page == GPS_PROC, "leg %d straight", g.leg);
	turn(&g, KNOB_MORE, 50, s, &pos);
	turn(&g, KNOB_ENTER, 1, s, &pos);
	CHECK(g.view == PROC_KINDS && g.leg == APP_FINAL, "the last line is not to choose another");
	turn(&g, KNOB_DIRECT, 2, s, &pos);
	CHECK(g.leg < 0 && g.target >= 0, "still on the approach");
	world_close();
}

/* Metres, a foot of height counting as much as three on the level. */
static double from_other(const vec3 *p, const vec3 *q)
{
	const double x = (p->x - q->x) / 256.0, y = (p->y - q->y) / 256.0, z = (p->z - q->z) / 256.0 * 3;

	return sqrt(x * x + y * y + z * z);
}

static double nearest_other(const traffic_t *t, const vec3 *p)
{
	double least = 1e9;
	vec3 q;
	int i;

	for (i = 0; i < TRAFFIC; i++)
		if (traffic_position(t, i, &q))
			least = fmin(least, from_other(p, &q));
	return least;
}

/* Hours of the others by themselves: they land, take off, and keep apart. */
static void watch_traffic(const scene_t *s, const char *where, int from, int knots, int change, int least)
{
	static const char *const names[] = { "gone", "route", "join", "down", "orbit", "base", "final", "landed", "vacate", "taxi", "hold",
		"line", "off", "up", "cross", "out" };
	traffic_t t;
	flight_t f;
	vec3 p, q, over = { 0, 0, 0 };
	int i, k, m, landings[TRAFFIC] = { 0 }, rounds = 0, legs[TRAFFIC], since[TRAFFIC] = { 0 }, longest = 0, stuck = 0, both = 0, light = 0, heavy = 0;
	double apart = 1e9, low = 1e9;
	char pair[32] = "";

	for (i = 0; i < (int)s->airports; i++)
		if (!strncmp(s->airport[i].ident, where, 4))
			over = s->airport[i].pos;
	over.x += FIX8(9000);
	over.y -= FIX8(9000);
	over.z += FIX8(3000);
	flight_aloft(&f, &over, 0);
	wind_set(&f.weather, 0, from, knots);
	traffic_open(&t);
	traffic_update(&t, s, &f, 20);
	CHECK(t.airport && !strncmp(t.airport->ident, where, 4), "traffic at %.4s", t.airport ? t.airport->ident : "none");
	for (k = 0; k < TRAFFIC; k++)
		legs[k] = t.plane[k].leg;
	for (i = 0; i < 3 * 3600 * 10; i++) {
		int on = 0;

		if (change && i == 3600 * 10)
			wind_set(&f.weather, 0, from + 180, knots);
		traffic_update(&t, s, &f, 100);
		for (k = 0; k < TRAFFIC; k++) {
			const plane_t *a = &t.plane[k];
			ground_t g;

			if (a->leg != legs[k]) {
				landings[k] += a->leg == FLY_LANDED;
				rounds += legs[k] == FLY_FINAL && a->leg == FLY_UPWIND;
				legs[k] = a->leg;
				since[k] = i;
			}
			if (i - since[k] > longest && a->leg != FLY_GONE) {
				longest = i - since[k];
				stuck = k * 100 + a->leg;
			}
			on += a->leg == FLY_LANDED || a->leg == FLY_LINE_UP || a->leg == FLY_TAKE_OFF;
			if (!traffic_position(&t, k, &p))
				continue;
			if (a->leg == FLY_DOWNWIND || a->leg == FLY_CROSSWIND || a->leg == FLY_BASE || a->leg == FLY_JOIN || a->leg == FLY_ROUTE
			    || a->leg == FLY_OUT)
				if (ground_find(s, p.x, p.y, &g))
					low = fmin(low, (p.z - ground_height(&g, p.x, p.y)) / 256.0);
			for (m = 0; m < k; m++)
				if (traffic_position(&t, m, &q) && a->height > a->floor + 2560 && t.plane[m].height > t.plane[m].floor + 2560)
					if (from_other(&p, &q) < apart) {
						apart = from_other(&p, &q);
						snprintf(pair, sizeof pair, "%s and %s", names[a->leg], names[t.plane[m].leg]);
					}
		}
		both += on > 1;
	}
	for (k = 0; k < TRAFFIC; k++)
		*(k < t.lights ? &light : &heavy) += landings[k];
	printf("  %s 3 hours, wind %03d/%02d%s: runway %s, landings %d light %d airliners, %d went round, nearest %.0f m (%s), lowest %.0f m, longest %d s (%s)\n",
	       where, from, knots, change ? " turning round" : "", t.runway.name, light, heavy, rounds, apart, pair, low, longest / 10, names[stuck % 100]);
	CHECK((!t.lights || light > 20) && heavy >= least, "too few landings");
	CHECK(!both, "two on the runway for %d s", both / 10);
	CHECK(apart > 300, "two %.0f m apart", apart);
	CHECK(rounds < 5, "%d went round", rounds);
	CHECK(low > 80, "%.0f m over the ground", low);
	CHECK(longest < 15 * 600, "number %d on leg %s for %d s", stuck / 100, names[stuck % 100], longest / 10);
}

/* We fly slowly down a long final where it is busy: nobody comes near, and all still land. */
static void hold_them_up(const scene_t *s, const char *where, int from, int miles)
{
	traffic_t t;
	flight_t f;
	vec3 at = { 0, 0, 0 };
	double apart = 1e9, m;
	int i, k, circles = 0, landings = 0, was[TRAFFIC] = { 0 }, both = 0, rounds = 0;

	for (i = 0; i < (int)s->airports; i++)
		if (!strncmp(s->airport[i].ident, where, 4))
			at = s->airport[i].pos;
	at.z += FIX8(3000);
	flight_aloft(&f, &at, 0);
	wind_set(&f.weather, 0, from, 10);
	traffic_open(&t);
	for (i = 0; i < 600 * 10; i++)
		traffic_update(&t, s, &f, 100);
	/* nobody appears beside another: they would have seen us come */
	for (k = 1, m = miles * 1852; k && i < 1200 * 10; i++) {
		const double c = t.runway.course / 65536.0 * 2 * M_PI;

		at.x = t.runway.at.x - (fix8)(m * 256 * sin(c));
		at.y = t.runway.at.y - (fix8)(m * 256 * cos(c));
		at.z = t.runway.at.z + (fix8)(fmin(m * 0.0524, 760) * 256);
		k = nearest_other(&t, &at) < 7000;
		if (k)
			traffic_update(&t, s, &f, 100);
	}
	CHECK(!k, "no room to begin");
	/* 75 knots are 38.6 m/s */
	for (m = miles * 1852; m > -5000; m -= 3.86, i++) {
		const double c = t.runway.course / 65536.0 * 2 * M_PI;
		int on = 0;

		if (m > 0) {
			at.x = t.runway.at.x - (fix8)(m * 256 * sin(c));
			at.y = t.runway.at.y - (fix8)(m * 256 * cos(c));
			at.z = t.runway.at.z + (fix8)(fmin(m * 0.0524, 760) * 256);
		} else
			at.x = at.y = 0;        /* landed and gone */
		flight_aloft(&f, &at, t.runway.course);
		wind_set(&f.weather, 0, from, 10);
		t.coming = m > 0;
		t.ours = t.runway;
		traffic_update(&t, s, &f, 100);
		for (k = 0; k < TRAFFIC; k++) {
			vec3 q;

			if (m > 0 && t.plane[k].height > t.plane[k].floor + FIX8(8) && traffic_position(&t, k, &q))
				apart = fmin(apart, from_other(&at, &q));
		}
		rounds += m > 0 && m < 3.86 && traffic_on_runway(&t) >= 0;
		for (k = 0; k < TRAFFIC; k++) {
			circles += was[k] != FLY_ORBIT && t.plane[k].leg == FLY_ORBIT;
			landings += was[k] != FLY_LANDED && t.plane[k].leg == FLY_LANDED;
			on += t.plane[k].leg == FLY_LANDED || t.plane[k].leg == FLY_TAKE_OFF;
			was[k] = t.plane[k].leg;
		}
		both += on > 1;
	}
	printf("  %s, wind %03d, we come in from %d miles at 75 knots: nearest %.0f m, %d circled, %d landed\n", where, from, miles, apart,
	       circles, landings);
	CHECK(apart > 1000, "%.0f m from another aircraft", apart);
	CHECK(!both, "two on the runway");
	CHECK(!rounds, "another is on the runway when we get there");
}

/* Ask for vectors and do as told, from anywhere: onto the ILS, over to the tower and down. */
static void fly_vectors(const scene_t *s, traffic_t *t, int miles, int from, int feet, const wind_t *w)
{
	const angle_t b = (angle_t)(from * 65536 / 360);
	vec3 pos = { miles * 1852 / 64 * fx_sin(b), miles * 1852 / 64 * fx_cos(b), feet * 78 };
	const char *item[ATC_ITEMS];
	pilot_t p = { 0 };
	flight_t f;
	gps_t g;
	atc_t a;
	nav_reading r;
	ground_t ground;
	double least = 1e9, off = 0, apart = 1e9;
	int32_t held = 0;
	int i, n, orders = 0, was = 0, handed = 0, low = 0, nags = 0, low_calls = 0;
	char last[ATC_TEXT] = "";

	if (ground_find(s, pos.x, pos.y, &ground) && pos.z < ground_height(&ground, pos.x, pos.y) + FIX8(300))
		pos.z = ground_height(&ground, pos.x, pos.y) + FIX8(300);
	flight_aloft(&f, &pos, (angle_t)(b * 3));
	f.weather = *w;
	gps_open(&g, s, &pos);
	g.vloc = 11750;
	g.com = 129455;
	atc_open(&a, &f);
	for (i = 0; i < 3600 * FLIGHT_HZ && !f.crashed; i++) {
		if (t && i % 5 == 0) {
			traffic_update(t, s, &f, 100);
			apart = fmin(apart, nearest_other(t, &f.pos));
		}
		if (i % 5 == 0)
			atc_update(&a, t, &g, s, &f, 100);
		if (strcmp(a.text, last)) {
			strcpy(last, a.text);
			nags += strstr(last, "CHECK YOUR HEADING") != NULL || strstr(last, "GO AROUND") != NULL;
			low_calls += strstr(last, "CHECK YOUR ALTITUDE") != NULL;
		}
		if (i % 50 == 0) {              /* the pilot looks at the radio once a second */
			orders += a.read_back && !was;
			was = a.read_back;
			n = atc_menu(&a, &g, &f, item);
			if (i == 100)
				CHECK(n > 1 && !strcmp(item[0], "CHECK IN") && !strcmp(item[1], "REQUEST VECTORS FOR THE ILS"), "approach offers %s",
				      n ? item[0] : "nothing");
			if (i == 100)
				atc_say(&a, t, &g, s, &f, 1);
			else if (a.kind == ATC_TOWER && n && !strcmp(item[0], "CHECK IN"))
				atc_say(&a, t, &g, s, &f, 0);   /* cleared, or told to wait, without another call */
			else if ( a.now - a.asked > 4000 && n && !strcmp(item[0], "READ BACK"))
				atc_say(&a, t, &g, s, &f, 0);
			else if (a.kind == ATC_TOWER && !a.may_land && !a.waiting && a.doing == ATC_ILS)
				for (n--; n >= 0; n--)
					if (!strcmp(item[n], "FINAL"))
						atc_say(&a, t, &g, s, &f, n);
			if (g.vloc != 11030 && g.vloc_next == 11030)
				gps_turn(&g, KNOB_SWAP, s, &f.pos), g.vloc = 11030;
			if (g.com_next == 118155 && a.doing == ATC_ILS && g.com != 118155) {
				g.com = 118155;
				handed = 1;
			}
			if (ground_find(s, f.pos.x, f.pos.y, &ground) && a.doing == ATC_VECTORS && a.now > 60000)
				least = fmin(least, (f.pos.z - ground_height(&ground, f.pos.x, f.pos.y)) / 256.0 * 3.28);
		}
		if (a.doing == ATC_ILS) {
			nav_read(&r, s, 11030, 0, &f.pos, a.runway.course);
			r.feet = held;          /* until the slope comes */
			low = (f.pos.z - a.runway.at.z) / 256;
			if (low < 60)
				break;
		} else {
			/* a needle that turns us to the heading */
			memset(&r, 0, sizeof r);
			r.kind = NAV_GPS;
			r.course = (angle_t)(flight_track(&f) + (a.heading < 0 ? 0 : (angle_t)(a.heading * 65536 / 360) - f.cam.heading));
			held = r.feet = a.feet < 0 ? flight_feet(&f) : a.feet;
		}
		by_needles(&p, &f, &r);
	}
	if (a.runway.ils) {
		double c = a.runway.course / 65536.0 * 2 * M_PI;

		off = ((f.pos.x - a.runway.at.x) * cos(c) - (f.pos.y - a.runway.at.y) * sin(c)) / 256;
	}
	printf("  vectors from %2d miles %03d, wind %03d/%02d: runway %s, %2d orders, %4d s, %4.0f ft clear, %3.0f m off at %d m%s\n",
	       miles, from, w->at[0].from, w->at[0].knots, a.runway.name, orders, i / FLIGHT_HZ, least, off, low, a.may_land ? ", cleared to land" : "");
	CHECK(low < 60 && low > 40 && handed && a.may_land && fabs(off) < 40 && !f.crashed && !nags,
	      "vectors failed: doing %d leg %d kind %d, %d nags, last: %s", a.doing, a.leg, a.kind, nags, last);
	CHECK(least > 700, "vectored to %.0f feet over the ground", least);
	CHECK(orders < 16, "%d orders", orders);
	if (t) {
		printf("    nearest to another aircraft %.0f m\n", apart);
		CHECK(apart > 300, "%.0f m from another aircraft", apart);
		CHECK(traffic_on_runway(t) < 0, "cleared onto a runway with another on it");
	}
	/* this pilot can sink a little too far after a long descent, and is told */
	CHECK(low_calls < 2, "told %d times to check the altitude", low_calls);
}

static void run_others(atc_t *a, traffic_t *t, const gps_t *g, const scene_t *s, const flight_t *f, int seconds, const char *want)
{
	int i, heard = 0;

	for (i = 0; i < seconds * 10 && !heard; i++) {
		traffic_update(t, s, f, 100);
		atc_update(a, t, g, s, f, 100);
		heard = strstr(a->text, want) != NULL;
	}
	CHECK(heard, "did not hear \"%s\", but \"%s\" / \"%s\"", want, a->text, a->order);
}

static void run_radio(atc_t *a, const gps_t *g, const scene_t *s, const flight_t *f, int seconds, const char *want)
{
	int i, heard = !want;

	for (i = 0; i < seconds * 10; i++) {
		atc_update(a, NULL, g, s, f, 100);
		heard |= want && strstr(a->text, want) != NULL;
	}
	CHECK(heard, "did not hear \"%s\", but \"%s\" / \"%s\"", want, a->text, a->order);
}

static void say_it(atc_t *a, traffic_t *t, gps_t *g, const scene_t *s, const flight_t *f, const char *what)
{
	const char *item[ATC_ITEMS];
	int n = atc_menu(a, g, f, item);

	while (n-- > 0)
		if (!strncmp(item[n], what, strlen(what))) {
			atc_say(a, t, g, s, f, n);
			return;
		}
	CHECK(0, "\"%s\" is not on the menu", what);
}

static int offered(const atc_t *a, const gps_t *g, const flight_t *f, const char *what)
{
	const char *item[ATC_ITEMS];
	int n = atc_menu(a, g, f, item);

	while (n-- > 0)
		if (!strcmp(item[n], what))
			return 1;
	return 0;
}

/* Before one is ready in a control zone one gets the clearance, by the first way on the list or for circuits. How long that took, in
 * tenths of a second. */
static int get_clearance(atc_t *a, traffic_t *t, gps_t *g, const scene_t *s, const flight_t *f, int circuits)
{
	const char *item[ATC_ITEMS];
	int i;

	CHECK(!offered(a, g, f, "READY FOR DEPARTURE"), "ready before they know where to");
	if (!a->choosing)
		say_it(a, t, g, s, f, a->met ? "REQUEST VFR CLEARANCE" : "CHECK IN");
	CHECK(a->choosing && atc_menu(a, g, f, item) > 1 && !strcmp(item[0], "VISUAL CIRCUITS"), "not asked which way");
	atc_say(a, t, g, s, f, !circuits);
	for (i = 0; i < 600 && (a->route != ROUTE_CLEARED || a->queued || a->text[0]); i++) {
		if (t)
			traffic_update(t, s, f, 100);
		atc_update(a, t, g, s, f, 100);
		if (a->read_back && !a->queued && !a->text[0])
			say_it(a, t, g, s, f, "READ BACK");
	}
	CHECK(a->route == ROUTE_CLEARED && a->circuits == circuits, "no clearance for the zone: %s", a->order);
	return i;
}

/* As above; but READY, wherever it is and with a flight plan or not. */
static void call(atc_t *a, traffic_t *t, gps_t *g, const scene_t *s, const flight_t *f, const char *what)
{
	if (!strncmp(what, "READY", 5) && (a->zone || a->ifr.filed)) {
		if (!a->ifr.filed && a->route != ROUTE_CLEARED)
			get_clearance(a, t, g, s, f, strstr(what, "CIRCUITS") != NULL);
		what = "READY FOR DEPARTURE";
	}
	say_it(a, t, g, s, f, what);
}

/* A GPS approach to the runway without an ILS, cleared by approach and handed to the tower, among
 * the others if there are any. */
static void fly_cleared(const scene_t *s, int others)
{
	static traffic_t t;
	const procedure_t *a;
	const char *item[ATC_ITEMS];
	pilot_t p = { 0 };
	nav_reading r;
	flight_t f;
	vec3 pos;
	gps_t g;
	atc_t radio;
	int n, i, low = 0;

	for (n = 0; (uint32_t)n < s->procedures && (strncmp(s->procedure[n].airport, "EGPK", 4) || strcmp(s->procedure[n].name, "GPS 20")); n++)
		;
	a = &s->procedure[n];
	pos = a->at[0].pos;
	pos.y += FIX8(4000);
	flight_aloft(&f, &pos, DEG(180));
	wind_set(&f.weather, 0, 210, 14);
	load(&g, s, n, 0, &pos);
	g.com = 129455;
	atc_open(&radio, &f);
	traffic_open(&t);
	for (i = 0; i < 1800 * FLIGHT_HZ && !f.crashed; i++) {
		if (i % 5 == 0) {
			if (others)
				traffic_update(&t, s, &f, 100);
			atc_update(&radio, others ? &t : NULL, &g, s, &f, 100);
		}
		if (i == 100) {
			call(&radio, others ? &t : NULL, &g, s, &f, "REQUEST APPROACH, OWN NAVIGATION");
			CHECK(!strncmp(radio.order, "CLEARED RNP APPROACH RUNWAY 20 VIA ESAUL", 40), "cleared for: %s", radio.order);
		} else if (i % 50 == 0 && atc_menu(&radio, &g, &f, item)) {
			if (!strcmp(item[0], "CHECK IN") || (!strcmp(item[0], "READ BACK") && radio.now - radio.asked > 4000))
				atc_say(&radio, others ? &t : NULL, &g, s, &f, 0);
			if (radio.kind == ATC_APPROACH && g.com_next == 118155 && !g.tune_vloc)
				turn(&g, KNOB_SWAP, 1, s, &f.pos);
		}
		gps_update(&g, s, &f);
		gps_read(&r, &g, s, &f.pos, f.cam.heading);
		by_needles(&p, &f, &r);
		low = (f.pos.z - radio.runway.at.z) / 256;
		if (g.leg == a->land && low < 60)
			break;
	}
	printf("  %s %s: runway %s, %s at %d m\n", a->name, others ? "among others" : "alone", radio.runway.name, radio.may_land ? "cleared to land" : "not cleared", low);
	CHECK(low < 60 && radio.kind == ATC_TOWER && !strcmp(radio.runway.name, "20") && radio.may_land && !f.crashed,
	      "GPS approach: kind %d, doing %d, %s", radio.kind, radio.doing, radio.order);
}

/* North from Prestwick at 110 knots: handed to Glasgow when that is nearer, or before if we ask. */
static void go_north(const scene_t *s, int ask)
{
	flight_t f;
	gps_t g;
	atc_t a;
	vec3 from = { 0, FIX8(6000), FIX8(900) };
	const char *item[ATC_ITEMS];
	int i, asked = 0;

	flight_aloft(&f, &from, 0);
	gps_open(&g, s, &from);
	g.com = 129455;
	atc_open(&a, &f);
	run_radio(&a, &g, s, &f, 2, NULL);
	call(&a, NULL, &g, s, &f, "CHECK IN");
	run_radio(&a, &g, s, &f, 15, "IDENTIFIED");
	call(&a, NULL, &g, s, &f, "READ BACK");
	CHECK(a.squawk == 04520, "Prestwick gave us %04o", (unsigned)a.squawk);
	for (i = 0; i < 900 && !a.contact; i++) {
		f.pos.y += FIX8(56);
		if (ask && i == 60) {
			call(&a, NULL, &g, s, &f, "REQUEST HANDOVER");
			asked = 1;
		}
		run_radio(&a, &g, s, &f, 1, NULL);
	}
	printf("  handed to %ld after %d s, %d km north%s\n", (long)a.contact, i, f.pos.y / 256000, asked ? ", by asking" : "");
	CHECK(a.contact == 119105 && strstr(a.order, "CONTACT GLASGOW APPROACH 119.105"), "not handed to Glasgow: %s", a.order);
	run_radio(&a, &g, s, &f, 8, NULL);
	call(&a, NULL, &g, s, &f, "READ BACK");
	run_radio(&a, &g, s, &f, 5, NULL);
	gps_turn(&g, KNOB_SWAP, s, &f.pos);
	run_radio(&a, &g, s, &f, 2, NULL);
	CHECK(atc_menu(&a, &g, &f, item) > 1 && !strcmp(item[0], "CHECK IN"), "Glasgow offers %s", item[0]);
	call(&a, NULL, &g, s, &f, "CHECK IN");
	run_radio(&a, &g, s, &f, 16, "GLASGOW APPROACH, IDENTIFIED");
	call(&a, NULL, &g, s, &f, "READ BACK");
	CHECK(a.squawk >= 02601 && a.squawk <= 02617, "Glasgow gave us %04o", (unsigned)a.squawk);
	run_radio(&a, &g, s, &f, 60, NULL);
	CHECK(!a.contact && !a.read_back, "sent away again: %s", a.order);
	call(&a, NULL, &g, s, &f, "REQUEST VECTORS");
	run_radio(&a, &g, s, &f, 20, "VECTORS FOR ILS RUNWAY");
}

/* "CONTACT WITH REQUEST", and what we want. */
static void request(atc_t *a, traffic_t *t, gps_t *g, const scene_t *s, const flight_t *f, const char *what, const char *answer)
{
	char hint[ATC_TEXT] = "";
	int i, heard = 0, passed = 0;

	call(a, t, g, s, f, "CONTACT WITH REQUEST");
	for (i = 0; i < 160; i++) {
		atc_update(a, t, g, s, f, 100);
		passed |= strstr(a->text, "PASS YOUR MESSAGE") != NULL;
	}
	CHECK(passed && atc_hint(a, g, hint) && !strcmp(hint, "SPACE: PASS YOUR MESSAGE"), "%s: they do not listen: %s; %s", what, hint, a->text);
	call(a, t, g, s, f, what);
	for (i = 0; i < 200 && !heard; i++) {
		atc_update(a, t, g, s, f, 100);
		heard = a->who == ATC_THEY && strstr(a->text, answer) != NULL;
	}
	CHECK(heard, "%s: not \"%s\", but \"%s\" / \"%s\"", what, answer, a->text, a->order);
	for (i = 0; i < 100; i++)
		atc_update(a, t, g, s, f, 100);
	if (a->read_back)
		call(a, t, g, s, f, "READ BACK");
	for (i = 0; i < 50; i++)
		atc_update(a, t, g, s, f, 100);
}

/* Every change of plan there is, one after the other. */
static void change_plans(const scene_t *s)
{
	static traffic_t t;
	camera_t cam;
	flight_t f;
	gps_t g;
	atc_t a;
	runway_t r;
	vec3 at;
	int i;

	world_start(&cam);
	flight_start(&f, &cam, s);
	flight_run(&f, &(controls_t){ 0 }, s, 100);
	gps_open(&g, s, &f.pos);
	g.com = 118155;
	atc_open(&a, &f);
	run_radio(&a, &g, s, &f, 2, NULL);
	CHECK(!offered(&a, &g, &f, "CONTACT WITH REQUEST"), "a request with nothing to change");
	call(&a, NULL, &g, s, &f, "READY FOR DEPARTURE, CIRCUITS");
	run_radio(&a, &g, s, &f, 12, "CLEARED FOR TAKE-OFF");
	call(&a, NULL, &g, s, &f, "READ BACK");
	request(&a, NULL, &g, s, &f, "CANCEL DEPARTURE", "CLEARANCE CANCELLED");
	CHECK(!a.may_take_off && a.doing == ATC_IDLE, "still cleared to go");
	call(&a, NULL, &g, s, &f, "READY FOR DEPARTURE, CIRCUITS");
	run_radio(&a, &g, s, &f, 12, "CLEARED FOR TAKE-OFF");
	call(&a, NULL, &g, s, &f, "READ BACK");
	/* on final */
	r = a.runway;
	at = r.at;
	at.x -= 31 * fx_sin(r.course);
	at.y -= 31 * fx_cos(r.course);
	at.z += FIX8(150);
	flight_aloft(&f, &at, r.course);
	run_radio(&a, &g, s, &f, 5, NULL);
	CHECK(!offered(&a, &g, &f, "FULL STOP LANDING"), "asked before calling");
	call(&a, NULL, &g, s, &f, "CONTACT WITH REQUEST");
	run_radio(&a, &g, s, &f, 8, "G-IG, PASS YOUR MESSAGE");
	call(&a, NULL, &g, s, &f, "DISREGARD");
	run_radio(&a, &g, s, &f, 9, "ROGER");
	CHECK(a.doing == ATC_CIRCUIT && offered(&a, &g, &f, "DOWNWIND TO LAND"), "disregarded, but something changed");
	call(&a, NULL, &g, s, &f, "FINAL");
	run_radio(&a, &g, s, &f, 14, "CLEARED TOUCH AND GO");
	call(&a, NULL, &g, s, &f, "READ BACK");
	request(&a, NULL, &g, s, &f, "FULL STOP LANDING", "CLEARED TO LAND");
	request(&a, NULL, &g, s, &f, "CIRCUITS, TOUCH AND GO", "CLEARED TOUCH AND GO");
	/* down, a bounce, down and away: that clearance is used up */
	f.on_ground = 1;
	f.v[0] = 50 * 65536;
	run_radio(&a, &g, s, &f, 2, NULL);
	f.on_ground = 0;
	f.pos.z = r.at.z + FIX8(5);
	run_radio(&a, &g, s, &f, 2, NULL);
	CHECK(a.may_land, "a bounce lost us the clearance");
	f.pos.z = r.at.z + FIX8(100);
	run_radio(&a, &g, s, &f, 8, "REPORT DOWNWIND");
	CHECK(!a.may_land && a.doing == ATC_CIRCUIT, "still cleared to land");
	/* it is for that runway only: not at another airport */
	{
		flight_t there = f;
		gps_t other = g;
		atc_t b = a;

		for (i = 0; strncmp(s->airport[i].ident, "EGPF", 4); i++)
			;
		there.pos = s->airport[i].pos;
		there.pos.z += FIX8(300);
		b.may_land = b.may_take_off = b.down = 1;
		other.com = s->channel[s->airport[i].channel].khz;
		run_radio(&b, &other, s, &there, 1, NULL);
		CHECK(b.airport == &s->airport[i] && !b.may_land && !b.may_take_off && !b.down, "cleared at Glasgow by Prestwick");
	}
	/* orbit, with the runway to the right */
	flight_aloft(&f, &at, (angle_t)(r.course - DEG(60)));
	a.coming = 1;
	request(&a, NULL, &g, s, &f, "ORBIT HERE", "ORBIT LEFT");
	CHECK(a.orbiting && !a.coming, "not orbiting");
	call(&a, NULL, &g, s, &f, "ORBIT COMPLETE");
	run_radio(&a, &g, s, &f, 14, "CONTINUE, RUNWAY");
	CHECK(!a.orbiting && a.coming, "still orbiting");
	call(&a, NULL, &g, s, &f, "READ BACK");
	/* somebody beside us: when he is gone */
	traffic_open(&t);
	traffic_update(&t, s, &f, 100);
	{
		int32_t right;
		const int32_t out = out_from(&t.runway, &f.pos, &right);

		for (i = 0; i < TRAFFIC; i++)
			t.plane[i].leg = FLY_GONE;
		t.plane[0].leg = FLY_DOWNWIND;
		t.plane[0].along = -out * 256;
		t.plane[0].side = (right + 500) * 256;
		t.plane[0].height = f.pos.z - t.runway.at.z;
	}
	CHECK(traffic_near(&t, &f) == 0, "nobody beside us");
	request(&a, &t, &g, s, &f, "LEAVE THE CIRCUIT", "WAIT, TRAFFIC IS A CESSNA");
	CHECK(a.doing == ATC_CIRCUIT && a.wanted, "sent off beside another");
	t.plane[0].height += FIX8(400);
	for (i = 0; i < 200; i++)
		atc_update(&a, &t, &g, s, &f, 100);
	CHECK(a.doing == ATC_LEAVING && !a.wanted && a.choosing, "never called back: %s", a.order);
	atc_say(&a, &t, &g, s, &f, 0);
	CHECK(strstr(a.order, "CLEARED TO LEAVE THE CONTROL ZONE VIA "), "no way out of the circuit: %s", a.order);
	run_radio(&a, &g, s, &f, 16, NULL);
	call(&a, NULL, &g, s, &f, "READ BACK");
	run_radio(&a, &g, s, &f, 12, "READBACK CORRECT");
	/* changed our mind */
	request(&a, NULL, &g, s, &f, "CIRCUITS, TOUCH AND GO", "JOIN DOWNWIND");
	CHECK(a.doing == ATC_CIRCUIT && a.coming, "not in the circuit");
	/* to approach, who know what for */
	request(&a, NULL, &g, s, &f, "VECTORS FOR THE ILS", "CONTACT PRESTWICK APPROACH 129.455");
	gps_turn(&g, KNOB_SWAP, s, &f.pos);
	run_radio(&a, &g, s, &f, 2, NULL);
	call(&a, NULL, &g, s, &f, "CHECK IN");
	run_radio(&a, &g, s, &f, 20, "VECTORS FOR ILS RUNWAY");
	run_radio(&a, &g, s, &f, 20, NULL);
	call(&a, NULL, &g, s, &f, "READ BACK");
	run_radio(&a, &g, s, &f, 5, NULL);
	request(&a, NULL, &g, s, &f, "ORBIT HERE", "ORBIT");
	i = (int)a.told;
	run_radio(&a, &g, s, &f, 60, NULL);
	CHECK(a.orbiting && (int)a.told == i, "turned about while orbiting");
	call(&a, NULL, &g, s, &f, "ORBIT COMPLETE");
	run_radio(&a, &g, s, &f, 25, "HEADING");
	call(&a, NULL, &g, s, &f, "READ BACK");
	run_radio(&a, &g, s, &f, 5, NULL);
	/* nowhere else to go, and then there is */
	g.target = -1;
	request(&a, NULL, &g, s, &f, "DIVERT TO THE GPS DESTINATION", "UNABLE");
	CHECK(a.doing == ATC_VECTORS, "unable, but the vectors ended");
	/* and to the tower to land by eye */
	request(&a, NULL, &g, s, &f, "VISUAL APPROACH", "CONTACT PRESTWICK TOWER 118.155");
	gps_turn(&g, KNOB_SWAP, s, &f.pos);
	run_radio(&a, &g, s, &f, 2, NULL);
	call(&a, NULL, &g, s, &f, "CHECK IN");
	run_radio(&a, &g, s, &f, 20, "JOIN DOWNWIND FOR RUNWAY");
	CHECK(a.doing == ATC_JOINING && a.coming, "the tower does not expect us");
	/* Glasgow by GPS, too far to be heard there, and then nearer */
	g.com = 129455;
	for (i = 0; i < (int)s->airports; i++)
		if (strstr(s->airport[i].name, "GLASGOW") && s->airport[i].channels)
			g.target = i;
	run_radio(&a, &g, s, &f, 2, NULL);
	f.pos.y -= FIX8(50000);
	f.pos.z = FIX8(1000);
	request(&a, NULL, &g, s, &f, "DIVERT TO THE GPS DESTINATION", "DIVERSION TO GLASGOW");
	f.pos.y += FIX8(50000);
	request(&a, NULL, &g, s, &f, "DIVERT TO THE GPS DESTINATION", "CONTACT GLASGOW APPROACH 119.105");
	printf("  requests: all answered\n");
}

static void test_atc(void)
{
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	static const struct { int miles, from, feet; } starts[] = {
		{ 5, 0, 2000 }, { 12, 90, 4000 }, { 15, 180, 3000 }, { 15, 270, 3000 }, { 20, 300, 5000 }, { 3, 121, 1500 }, { 3, 301, 1500 },
		{ 20, 121, 3000 }, { 18, 45, 3500 }, { 22, 225, 2500 }, { 1, 30, 1000 }, { 22, 270, 4000 },
	};
	char hint[ATC_TEXT] = "";
	camera_t cam;
	flight_t f;
	gps_t g;
	atc_t a;
	int i, k;
	controls_t c = { 0 };

	CHECK(s && s->channels > 3, "no radio: %s", error);
	if (!s)
		return;
	for (i = 0; i < (int)(sizeof starts / sizeof starts[0]); i++)
		for (k = 0; k < 3; k++) {
			wind_t w = { 0 };

			if (k)
				wind_set(&w, 0, k == 1 ? 150 : 250, 15);
			fly_vectors(s, NULL, starts[i].miles, starts[i].from, starts[i].feet, &w);
		}
	go_north(s, 0);
	go_north(s, 1);
	/* on the runway: the recording, a clearance in the wind there is, and leaving */
	world_start(&cam);
	flight_start(&f, &cam, s);
	flight_run(&f, &c, s, 100);
	wind_set(&f.weather, 0, 150, 12);
	gps_open(&g, s, &f.pos);
	atc_open(&a, &f);
	g.com = 121130;
	run_radio(&a, &g, s, &f, 30, "RUNWAY IN USE 12. SURFACE WIND 150 DEGREES 12 KNOTS");
	g.com = 122000;
	run_radio(&a, &g, s, &f, 5, NULL);
	CHECK(a.kind == ATC_NOBODY && !a.text[0], "somebody is on 122.000");
	g.com = 118155;
	run_radio(&a, &g, s, &f, 2, NULL);
	CHECK(atc_hint(&a, &g, hint) && strstr(hint, "CHECK IN WITH PRESTWICK TOWER"), "hint: %s", hint);
	call(&a, NULL, &g, s, &f, "CHECK IN");
	run_radio(&a, &g, s, &f, 14, "RUNWAY IN USE 12, WIND 150 DEGREES 12 KNOTS, QNH 1013, PASS YOUR ROUTE OUT OF THE CONTROL ZONE, OR CIRCUITS");
	CHECK(atc_hint(&a, &g, hint) && strstr(hint, "CHOOSE YOUR WAY OUT") && !a.read_back, "the hint is: %s", hint);
	call(&a, NULL, &g, s, &f, "READY FOR DEPARTURE, LEAVING");
	{
		const char *item[ATC_ITEMS];

		atc_menu(&a, &g, &f, item);
		CHECK(a.read_back && strcmp(item[0], "READ BACK"), "it can be read back before it is heard");
	}
	run_radio(&a, &g, s, &f, 12, "RUNWAY 12, CLEARED FOR TAKE-OFF, WIND 150 DEGREES 12 KNOTS");
	CHECK(a.read_back && a.may_take_off, "no clearance");
	run_radio(&a, &g, s, &f, 25, "READ BACK");
	call(&a, NULL, &g, s, &f, "READ BACK");
	CHECK(!a.read_back, "it is still not read back");
	f.on_ground = 0;
	f.pos.x += FIX8(9000);
	f.pos.z += FIX8(400);
	run_radio(&a, &g, s, &f, 25, "CONTACT PRESTWICK APPROACH 129.455");
	call(&a, NULL, &g, s, &f, "READ BACK");
	CHECK(g.com_next == 129455 && !g.tune_vloc, "standby is %ld", (long)g.com_next);
	CHECK(atc_hint(&a, &g, hint) && !strcmp(hint, "F6: CHANGE TO 129.455"), "hint: %s", hint);
	/* over to them: they know nothing of the tower's orders, and that we are leaving */
	run_radio(&a, &g, s, &f, 8, NULL);
	gps_turn(&g, KNOB_SWAP, s, &f.pos);
	run_radio(&a, &g, s, &f, 2, NULL);
	{
		const char *item[ATC_ITEMS];
		int n = atc_menu(&a, &g, &f, item);

		CHECK(n > 1 && !strcmp(item[0], "CHECK IN") && strcmp(item[1], "SAY AGAIN"), "approach offers %s, %s", item[0], item[1]);
	}
	CHECK(atc_hint(&a, &g, hint) && strstr(hint, "CHECK IN WITH PRESTWICK APPROACH"), "hint: %s", hint);
	call(&a, NULL, &g, s, &f, "CHECK IN");
	run_radio(&a, &g, s, &f, 5, "FEET, OUTBOUND");
	run_radio(&a, &g, s, &f, 14, "LEAVE THE ZONE VIA ");
	CHECK(a.met && !atc_hint(&a, &g, hint), "not checked in");
	/* without asking */
	g.com = 118155;
	flight_start(&f, &cam, s);
	flight_run(&f, &c, s, 100);
	atc_open(&a, &f);
	run_radio(&a, &g, s, &f, 2, NULL);
	f.on_ground = 0;
	run_radio(&a, &g, s, &f, 5, "WITHOUT CLEARANCE");
	/* round the circuit */
	flight_start(&f, &cam, s);
	flight_run(&f, &c, s, 100);
	atc_open(&a, &f);
	run_radio(&a, &g, s, &f, 2, NULL);
	call(&a, NULL, &g, s, &f, "READY FOR DEPARTURE, CIRCUITS");
	run_radio(&a, &g, s, &f, 12, "REPORT DOWNWIND");
	call(&a, NULL, &g, s, &f, "READ BACK");
	f.on_ground = 0;
	run_radio(&a, &g, s, &f, 12, NULL);
	call(&a, NULL, &g, s, &f, "DOWNWIND");
	run_radio(&a, &g, s, &f, 12, "REPORT FINAL");
	call(&a, NULL, &g, s, &f, "READ BACK");
	run_radio(&a, &g, s, &f, 12, NULL);
	call(&a, NULL, &g, s, &f, "FINAL");
	run_radio(&a, &g, s, &f, 12, "NOT ON FINAL");
	f.pos.x = a.runway.at.x - 31 * fx_sin(a.runway.course);
	f.pos.y = a.runway.at.y - 31 * fx_cos(a.runway.course);
	f.weather.burst = 20;
	call(&a, NULL, &g, s, &f, "FINAL");
	run_radio(&a, &g, s, &f, 14, "CLEARED TOUCH AND GO");
	CHECK(strstr(a.order, "WINDSHEAR"), "nothing about the windshear: %s", a.order);
	f.on_ground = 1;
	f.v[0] = f.v[1] = 0;
	run_radio(&a, &g, s, &f, 12, "WELCOME TO PRESTWICK");
	change_plans(s);
	fly_cleared(s, 0);
	fly_cleared(s, 1);
	world_close();
}

/* The holding point's lines are before us, and its lights take turns. */
static void see_the_line(const scene_t *s, const camera_t *cam)
{
	static uint8_t frame[2][SCREEN_W * SCREEN_H];
	int i, yellow = 0, turns[2] = { 0, 0 };

	CHECK(render_open(s, NULL, 0), "no memory");
	for (i = 0; i < 2; i++) {
		r_time = (uint32_t)i * 600;
		render_prepare(cam, GLANCE_AHEAD);
		render_draw(frame[i]);
	}
	render_close();
	for (i = 0; i < SCREEN_W * VIEW_H; i++) {
		const int a = frame[0][i] == COLOR(RAMP_YELLOW, 15), b = frame[1][i] == COLOR(RAMP_YELLOW, 15);

		yellow += a && b;
		turns[0] += a && !b;
		turns[1] += b && !a;
	}
	CHECK(yellow > 600 && turns[0] >= 8 && turns[1] >= 8, "the holding point: %d yellow, %d and %d flashing", yellow, turns[0], turns[1]);
}

/* From the holding point for the wind: off the runway, cleared from there, and able to get onto it. */
/* Ready once at the holding point of a field, some time after the others began: we do as we are told, and say nothing but what
 * is to be read back. We must get away, by the rules. late: not before a clearance has been taken back from us. */
static void wait_our_turn(const scene_t *s, const char *where, int from, int start, int late, int *seen)
{
	static const char *const said[] = { "LINE UP AND WAIT", "BEHIND THE LANDING", "BEHIND THE DEPARTING", "DELAY DUE TO WAKE", "CAUTION WAKE", "IMMEDIATE", "HOLD POSITION" };
	static flying_t y;
	plan_t plan = { 0 };
	traffic_t *t = &y.traffic;
	atc_t *a = &y.atc;
	flight_t *f = &y.f;
	char last[ATC_TEXT] = "", log[2000] = "";
	int i, k, rolling = 0, entered = 0, rounds = 0, was_round[TRAFFIC] = { 0 };
	fix8 aside = 0;

	strcpy(plan.from, where);
	flying_planned(&y, s, &plan);
	wind_set(&f->weather, 0, from, 10);
	for (k = 0; k < (int)s->airports; k++)
		if (!strncmp(s->airport[k].ident, where, 4))
			for (i = 0; i < s->airport[k].channels; i++)
				if (strstr(s->channel[s->airport[k].channel + i].name, "TOWER"))
					y.gps.com = s->channel[s->airport[k].channel + i].khz;
	traffic_update(t, s, f, 100);
	atc_update(a, t, &y.gps, s, f, 100);
	for (i = get_clearance(a, t, &y.gps, s, f, 0); i < start * 10; i++)
		traffic_update(t, s, f, 100);
	{       /* beside the beginning of the runway that they use */
		const angle_t c = t->runway.course;
		vec3 at = t->runway.at;

		aside = t->aside > 0 ? FIX8(-90) : FIX8(90);
		at.x += fx_mul14(FIX8(40), fx_sin(c)) + fx_mul14(aside, fx_cos(c));
		at.y += fx_mul14(FIX8(40), fx_cos(c)) - fx_mul14(aside, fx_sin(c));
		f->pos = at;
		f->on_ground = 1;
	}
	atc_update(a, t, &y.gps, s, f, 100);
	call(a, t, &y.gps, s, f, "READY FOR DEPARTURE, LEAVING");
	for (i = 0; i < 2500 * 10 && rolling < 250; i++) {
		traffic_update(t, s, f, 100);
		atc_update(a, t, &y.gps, s, f, 100);
		if (strcmp(a->order, last)) {
			strcpy(last, a->order);
			snprintf(log + strlen(log), sizeof log - strlen(log), "%d s %.90s; ", i / 10, last);
			for (k = 0; k < (int)(sizeof said / sizeof *said); k++)
				seen[k] += strstr(last, said[k]) != NULL;
		}
		if (offered(a, &y.gps, f, "READ BACK") && !a->text[0] && !a->queued)
			call(a, t, &y.gps, s, f, "READ BACK");
		CHECK(!offered(a, &y.gps, f, "READY FOR DEPARTURE") || !strstr(a->order, "HOLD"), "asked to say it again");
		/* 12 s to the middle of the runway, when we may and whoever we wait for has passed */
		if (!a->read_back && (a->may_take_off || a->waiting == ATC_WAIT_RUNWAY) && a->behind < 0 && entered < 120 && (!late || strstr(log, "CANCEL TAKE-OFF"))) {
			const angle_t c = t->runway.course;
			const fix8 step = -aside / 120;

			f->pos.x += fx_mul14(step, fx_cos(c));
			f->pos.y -= fx_mul14(step, fx_sin(c));
			entered++;
		}
		if (entered >= 120 && a->may_take_off && !a->read_back) {
			if (!rolling) {
				const int32_t up = traffic_since(t, &t->gone) + 20;

				CHECK(up >= 118, "%s: up %d s behind the %s", where, (int)up, t->gone.name);
				CHECK(traffic_on_runway(t) < 0, "%s: rolling with another on the runway", where);
			}
			rolling++;
		}
		for (k = 0; k < TRAFFIC; k++) {
			rounds += t->plane[k].round && t->plane[k].leg == FLY_UPWIND && !was_round[k];
			was_round[k] = t->plane[k].round && t->plane[k].leg == FLY_UPWIND;
			CHECK(!entered || !t->plane[k].cleared || k == a->behind || rolling, "%s: %s is cleared to land with us on the runway", where, t->plane[k].call);
		}
	}
	printf("ready: %s after %d: up at %d s, %d went round: %s\n", where, start, i / 10, rounds, log);
	CHECK(rolling >= 250, "%s after %d: never away", where, start);
	CHECK(!strstr(log, "CANCEL") == !late && !strstr(log, "14 MILE FINAL"), "%s after %d: %s", where, start, log);
	CHECK(rounds == 0, "%s after %d: %d had to go round for us", where, start, rounds);
}

static void from_the_hold(const scene_t *s, int from, int knots, const char *runway)
{
	const controls_t still = { 0 };
	camera_t cam;
	flight_t f;
	traffic_t t;
	atc_t a;
	gps_t g;
	int32_t right, out, start_out, start_right;
	double apart = 1e9;
	int i, turn;

	world_start(&cam);
	flight_start(&f, &cam, s);
	wind_set(&f.weather, 0, from, knots);
	CHECK(start_at_hold(&f, s), "no holding point");
	CHECK(f.weather.at[0].knots == knots, "the wind is gone");
	see_the_line(s, &f.cam);
	flight_run(&f, &still, s, 100);
	gps_open(&g, s, &f.pos);
	g.com = 118155;
	traffic_open(&t);
	atc_open(&a, &f);
	for (i = 0; i < 1800; i++) {            /* three minutes beside the others */
		traffic_update(&t, s, &f, 100);
		atc_update(&a, &t, &g, s, &f, 100);
		apart = fmin(apart, nearest_other(&t, &f.pos));
	}
	start_out = out = out_from(&t.runway, &f.pos, &right);
	start_right = right;
	CHECK(!strcmp(t.runway.name, runway), "runway %s, not %s", t.runway.name, runway);
	CHECK(labs(right) > 60 && !t.on_runway && f.on_ground && !f.crashed, "it starts on the runway: %ld aside", (long)right);
	/* the nearest real holding point is 89 m from the middle of its runway, where they land */
	CHECK(apart > 80, "another aircraft is %.0f m from the holding point", apart);
	call(&a, &t, &g, s, &f, "READY FOR DEPARTURE, CIRCUITS");
	run_others(&a, &t, &g, s, &f, 400, "CLEARED FOR TAKE-OFF");
	/* to the centre line and round onto it */
	for (i = 0; i < 90 * FLIGHT_HZ; i++) {
		controls_t c = { 0 };
		const int32_t ahead = 50;
		angle_t want;

		out = out_from(&t.runway, &f.pos, &right);
		turn = (int16_t)(f.cam.heading - t.runway.course);
		if (labs(right) < 8 && abs(turn) < (int)DEG(6))
			break;
		want = (angle_t)(t.runway.course - (int32_t)(atan2(right, ahead) / (2 * M_PI) * 65536));
		turn = (int16_t)(want - f.cam.heading) - f.r / 8;
		c.rudder = turn > (int)DEG(3) ? 1 : turn < -(int)DEG(3) ? -1 : 0;
		c.throttle = flight_ground_knots(&f) < 8 ? 1 : -1;
		c.brake = flight_ground_knots(&f) > 12;
		flight_run(&f, &c, s, 1);
	}
	printf("  wind %03d/%02d: from the holding point %ld m in and %ld m aside, lined up on %s in %d s, %ld m in; others %.0f m away\n",
	       from, knots, (long)-start_out, (long)start_right, t.runway.name, i / FLIGHT_HZ, (long)-out, apart);
	CHECK(i < 90 * FLIGHT_HZ && f.on_ground && !f.crashed, "it cannot get onto the runway: %ld aside, heading %d", (long)right,
	      (int)((uint32_t)f.cam.heading * 360 >> 16));
}

/* Everybody in one order, with us at each place in it. */
static void test_traffic(void)
{
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	static const struct { int miles, from, feet, wind; } starts[] = {
		{ 5, 0, 2000, 150 }, { 12, 90, 4000, 250 }, { 15, 270, 3000, 150 }, { 3, 301, 1500, 250 }, { 20, 300, 5000, 150 }, { 22, 225, 2500, 250 },
	};
	camera_t cam;
	flight_t f;
	traffic_t t;
	atc_t a;
	gps_t g;
	int i;

	CHECK(s && s->channels > 3, "no radio: %s", error);
	if (!s)
		return;
	from_the_hold(s, 0, 0, "12");
	from_the_hold(s, 150, 15, "12");
	from_the_hold(s, 300, 15, "30");
	from_the_hold(s, 210, 25, "20");
	from_the_hold(s, 30, 25, "02");
	watch_traffic(s, "EGPK", 150, 0, 0, 8);
	watch_traffic(s, "EGPK", 280, 20, 1, 7);
	watch_traffic(s, "EGPK", 300, 10, 1, 7);
	watch_traffic(s, "EGPK", 20, 25, 1, 0);
	watch_traffic(s, "EGPF", 230, 12, 0, 12);
	watch_traffic(s, "EGPF", 50, 12, 1, 12);
	watch_traffic(s, "EGPH", 240, 15, 0, 22);
	watch_traffic(s, "EGPH", 60, 10, 1, 20);
	for (i = 6; i <= 18; i += 6) {
		hold_them_up(s, "EGPH", 240, i);
		hold_them_up(s, "EGPH", 60, i);
		hold_them_up(s, "EGPF", 230, i);
		hold_them_up(s, "EGPF", 50, i);
	}
	for (i = 0; i < (int)(sizeof starts / sizeof starts[0]); i++) {
		wind_t w = { 0 };

		wind_set(&w, 0, starts[i].wind, 12);
		traffic_open(&t);
		fly_vectors(s, &t, starts[i].miles, starts[i].from, starts[i].feet, &w);
	}
	/* on the runway with somebody about to land on it: he goes round, and we wait for him */
	world_start(&cam);
	flight_start(&f, &cam, s);
	flight_run(&f, &(controls_t){ 0 }, s, 100);
	gps_open(&g, s, &f.pos);
	g.com = 118155;
	traffic_open(&t);
	atc_open(&a, &f);
	traffic_update(&t, s, &f, 100);
	atc_update(&a, &t, &g, s, &f, 100);
	get_clearance(&a, &t, &g, s, &f, 1);
	run_others(&a, &t, &g, s, &f, 300, "GOING AROUND");
	call(&a, &t, &g, s, &f, "READY FOR DEPARTURE, CIRCUITS");
	run_others(&a, &t, &g, s, &f, 20, "CESSNA GOING AROUND");
	CHECK(!a.may_take_off, "cleared to take off under another");
	run_others(&a, &t, &g, s, &f, 120, "CLEARED FOR TAKE-OFF");
	/* and then we stay there */
	run_others(&a, &t, &g, s, &f, 400, "TAKE OFF IMMEDIATELY OR VACATE RUNWAY");
	/* downwind behind the others: told whom to follow, and when to turn */
	traffic_open(&t);
	f.on_ground = 0;
	run_others(&a, &t, &g, s, &f, 60, "");
	{
		const vec3 at = { t.runway.at.x + fx_cos(t.runway.course) * -22, t.runway.at.y + fx_sin(t.runway.course) * 22, FIX8(320) };
		wind_t calm = { 0 };
		int32_t right;

		flight_aloft(&f, &at, (angle_t)(t.runway.course + 0x8000));
		f.weather = calm;
		CHECK(labs(out_from(&t.runway, &f.pos, &right)) < 100 && right < -1200, "not downwind: %ld", (long)right);
		t.plane[0].leg = FLY_BASE;
		t.plane[0].along = FIX8(-1700);
		t.plane[0].side = FIX8(-700);
		t.plane[0].height = FIX8(150);
		t.plane[0].track = DEG(90);
		a.doing = ATC_CIRCUIT;
		a.read_back = a.queued = a.waiting = 0;
		call(&a, &t, &g, s, &f, "DOWNWIND");
		run_others(&a, &t, &g, s, &f, 20, "NUMBER 2, FOLLOW THE CESSNA ON BASE");
	}
	world_close();
}

/* ---- planning, the menu and saved flights */

static void keys(menu_t *m, const char *typed)
{
	for (; *typed; typed++)
		CHECK(menu_key(m, *typed) == MENU_STAY, "the menu wants something at %s", typed);
}

/* Wherever a flight starts, the radio is on somebody who answers: not a recording, nor nobody if there is anybody. */
static void check_first_call(const scene_t *s)
{
	static flying_t y;
	uint32_t i;
	int k, places = 0;

	for (i = 0; i < s->airports; i++) {
		const airport_t *a = &s->airport[i];
		const char *on = NULL;
		int ground = 0, tower = 0;
		plan_t p = { 0 };

		memcpy(p.from, a->ident, 4);
		if (!a->channels || !flying_can_begin(s, p.from))
			continue;
		flying_planned(&y, s, &p);
		for (k = 0; k < a->channels; k++) {
			const channel_t *c = &s->channel[a->channel + k];

			ground |= strstr(c->name, "GROUND") != NULL;
			tower |= strstr(c->name, "TOWER") != NULL;
			if (c->khz == y.gps.com && !on)
				on = c->name;
		}
		CHECK(on && (!ground || strstr(on, "GROUND")) && (ground || !tower || strstr(on, "TOWER")), "%s begins on %ld, %s", p.from, (long)y.gps.com, on ? on : "nobody");
		places++;
	}
	CHECK(places > 100, "only %d airports to begin at", places);
}

/* A flight saved at Heathrow is not loaded where only Scotland is installed; one from Prestwick is, whatever else there is. */
static void other_scenery(void)
{
	static const char *const files[] = { "build/test.london", "build/test.scotland" };
	static const char *const links[][2] = { { "../world/uk.nav", "build/some/uk.nav" }, { "../world/scotland", "build/some/scotland" } };
	static flying_t y;
	plan_t plan = { 0 };
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	int k;

	for (k = 0; s && k < 2; k++) {
		strcpy(plan.from, k ? "EGPK" : "EGLL");
		memset(&y, 0, sizeof y);
		flying_planned(&y, s, &plan);
		error = flying_save(&y, s, files[k]);
		CHECK(!error, "saving: %s", error);
	}
	world_close();
	mkdir("build/some", 0777);
	for (k = 0; k < 2; k++)
		CHECK(!symlink(links[k][0], links[k][1]), "cannot make %s", links[k][1]);
	s = world_open("build/some", &error);
	CHECK(s, "no scenery: %s", error);
	for (k = 0; s && k < 2; k++) {
		error = flying_load(&y, s, files[k]);
		CHECK(k ? !error : error && strstr(error, "INSTALLED"), "%s: %s", files[k], error ? error : "loaded into the sea");
	}
	world_close();
	for (k = 0; k < 2; k++) {
		remove(files[k]);
		remove(links[k][1]);
	}
	rmdir("build/some");
}

static void test_plan(void)
{
	static const char file[] = "build/test.flight";
	static flying_t y, z;
	static menu_t m;
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	const plans_t *p = plans_open("build/world/uk.plans", &error);
	const camera_t start = { { 0, 0, 0 }, 0, 0, 0 };
	char runway[4], (*saved)[MENU_NAME + 1];
	leg_t all;
	int16_t *found;
	int32_t i;
	int n, k, pairs = 0;
	FILE *f;

	CHECK(p != NULL, "no routes: %s", error);
	if (!s || !p)
		return;
	flying_begin(&y, s, &start);

	/* airports by code and by name */
	found = malloc((size_t)p->fields * sizeof *found);
	n = plan_find(p, "EGPK", &p->field[0].pos, found);
	CHECK(n == 1 && !strcmp(p->field[found[0]].ident, "EGPK"), "EGPK: %d found", n);
	n = plan_find(p, "PRESTWICK", &p->field[0].pos, found);
	CHECK(n == 1 && !strcmp(p->field[found[0]].ident, "EGPK"), "Prestwick: %d found", n);
	n = plan_find(p, "", &p->field[plan_field(p, "EGPK")].pos, found);
	CHECK(n == p->fields && !strcmp(p->field[found[0]].ident, "EGPK"), "%d of %ld airports", n, (long)p->fields);
	/* each that one can start from can be chosen */
	for (i = 0; i < (int32_t)s->airports; i++) {
		char ident[5] = "";

		memcpy(ident, s->airport[i].ident, 4);
		CHECK(!flying_can_begin(s, ident) || plan_field(p, ident) >= 0, "%s is in the scenery, but not in the plans", ident);
	}
	n = plan_find(p, "EGP", &p->field[plan_field(p, "EGPK")].pos, found);
	for (k = 1; k < n; k++)
		CHECK(strncmp(p->field[found[k]].ident, "EGP", 3) || !strncmp(p->field[found[k - 1]].ident, "EGP", 3), "codes do not come first");
	free(found);

	/* the published way to Glasgow */
	memset(&m, 0, sizeof m);
	strcpy(m.plan.from, "EGPK");
	strcpy(m.plan.to, "EGPF");
	m.plan.ifr = 1;
	plan_suggest(&m.plan, p, s, "30");
	CHECK(m.plan.routes == 1 && m.plan.points == 4 && !strcmp(m.plan.point[1].name, "TRN") && !strcmp(m.plan.point[2].name, "ROBBO"),
	      "%d routes, of %d points", m.plan.routes, m.plan.points);
	CHECK(m.plan.feet >= 1000 && m.plan.feet <= 8500, "at %ld feet", (long)m.plan.feet);
	plan_total(&all, &m.plan, &y.f.weather);
	CHECK(all.seconds > 0 && labs(all.metres * 36 / all.seconds * 100 - PLAN_KNOTS * 1852) < 4000, "calm: %ld m in %ld s", (long)all.metres,
	      (long)all.seconds);
	/* none back, and never one that is made up */
	strcpy(m.plan.from, "EGPF");
	strcpy(m.plan.to, "EGPK");
	plan_suggest(&m.plan, p, s, "");
	CHECK(m.plan.routes == 0 && m.plan.route == -1 && m.plan.points == 2, "a route from Glasgow: %d", m.plan.routes);

	/* by eye: out by a lane of Prestwick and in by one of Glasgow, the shortest first, not above what is cleared */
	strcpy(m.plan.from, "EGPK");
	strcpy(m.plan.to, "EGPF");
	m.plan.ifr = 0;
	plan_suggest(&m.plan, p, s, "");
	CHECK(m.plan.routes == 2 * 3 + 1 && m.plan.feet == 2000 && m.plan.high == 2000, "%d ways by eye, at %ld ft", m.plan.routes, (long)m.plan.feet);
	{
		int32_t last = 0;
		const int routes = m.plan.routes;

		for (k = 0; k < routes; k++) {
			plan_choose(&m.plan, p, s, "", k);
			plan_total(&all, &m.plan, &y.f.weather);
			CHECK(m.plan.routes == routes && m.plan.route == k && (k == routes - 1 ? m.plan.points == 2 : m.plan.points > 10 && all.metres >= last),
			      "way %d: %d points, %ld m after %ld", k, m.plan.points, (long)all.metres, (long)last);
			last = all.metres;
			/* no corner is far from the one before, but for between the two zones */
			for (n = 1, i = 0; n < m.plan.points; n++) {
				leg_t leg;

				plan_leg(&leg, &m.plan, n - 1, &y.f.weather);
				i += leg.metres > 8000;
			}
			CHECK(i == 1, "way %d has %ld long legs", k, (long)i);
			if (k < routes - 1)
				printf("plan: by eye %d: %ld m, %s%s ... %s\n", k + 1, (long)all.metres, m.plan.point[2].way, m.plan.point[1].name, m.plan.point[m.plan.points - 2].way);
		}
	}
	/* there are reference points but no lanes at Edinburgh */
	strcpy(m.plan.to, "EGPH");
	plan_suggest(&m.plan, p, s, "");
	CHECK(m.plan.routes > 3 && m.plan.point[m.plan.points - 2].name[0] && !m.plan.point[m.plan.points - 2].way[0], "no point on the way to Edinburgh");
	m.plan.ifr = 1;

	/* every pair that has routes: each can be chosen, and its height is one that it allows */
	for (i = 0; i < p->links; i++) {
		const link_t *l = &p->link[i];

		if ((i && l->from == l[-1].from && l->to == l[-1].to) || l->from == l->to)
			continue;
		strcpy(m.plan.from, p->field[l->from].ident);
		strcpy(m.plan.to, p->field[l->to].ident);
		plan_suggest(&m.plan, p, s, "");
		pairs += m.plan.routes > 0;
		CHECK(!m.plan.routes || (m.plan.feet >= m.plan.low && m.plan.feet <= m.plan.high), "%s to %s: %ld feet, but %ld to %ld",
		      m.plan.from, m.plan.to, (long)m.plan.feet, (long)m.plan.low, (long)m.plan.high);
		plan_total(&all, &m.plan, &y.f.weather);
		CHECK(all.metres > 0 && all.seconds > 0 && all.metres < 3000000, "%s to %s: %ld m", m.plan.from, m.plan.to, (long)all.metres);
	}
	CHECK(pairs > 1000, "only %d pairs with a route low enough", pairs);
	printf("plan: %d pairs of airports have a route we can fly\n", pairs);

	check_first_call(s);
	/* through the menu: to Glasgow by IFR */
	CHECK(menu_open(&m, s, p, &y), "no menu");
	menu_show(&m);
	keys(&m, "\4\r");
	CHECK(m.screen == SCREEN_PLAN && !strcmp(m.plan.from, "EGPK") && m.line == PLAN_TO, "a new flight from %s, line %d", m.plan.from, m.line);
	keys(&m, "GLASGOW\r");
	CHECK(m.screen == SCREEN_PLAN && !strcmp(m.plan.to, "EGPF") && m.line == PLAN_RULES, "to %s", m.plan.to);
	CHECK(!m.plan.ifr && m.spaces > 0, "VFR, and no airspace on the way");
	keys(&m, "\2");
	CHECK(m.plan.ifr && m.plan.route == 0, "not IFR by a route");
	keys(&m, "\4\4\4");
	CHECK(m.line == PLAN_FLY && menu_key(&m, MENU_RETURN) == MENU_FLY, "it does not fly");
	flying_planned(&y, s, &m.plan);
	CHECK(y.f.on_ground && y.plan.points == 4 && !strcmp(y.plan.to, "EGPF"), "the plan is not flown");
	flying_runway(&y, s, "EGPK", runway);
	CHECK(runway[0], "no runway in use");
	/* from where there is no scenery it says so */
	menu_show(&m);
	keys(&m, "\4\r\rEGJJ\r\4\4\4\4\r");
	CHECK(m.line == PLAN_FLY && m.message, "Jersey without scenery can be flown from");

	/* a flight comes back as it was, and goes on the same */
	y.f.weather.at[0].knots = 12;
	atc_open(&y.atc, &y.f);
	for (k = 0; k < 600; k++) {
		const controls_t c = { .throttle = 1 };

		flight_run(&y.f, &c, s, 2);
		traffic_update(&y.traffic, s, &y.f, 40);
		atc_update(&y.atc, &y.traffic, &y.gps, s, &y.f, 40);
	}
	error = flying_save(&y, s, file);
	CHECK(!error, "saving: %s", error);
	memset(&z, 0x55, sizeof z);
	error = flying_load(&z, s, file);
	CHECK(!error, "loading: %s", error);
	CHECK(!memcmp(&y, &z, sizeof y), "it has changed");
	CHECK(z.traffic.scene == s && z.traffic.airport == y.traffic.airport && z.traffic.airport, "its airport is lost");
	/* damaged and foreign ones are refused, and leave the flight alone */
	for (k = 0; k < 40; k++) {
		const long at = k < 10 ? k * 4 : (long)(sizeof y / 40) * k;
		int c;

		f = fopen(file, "r+b");
		fseek(f, at, SEEK_SET);
		c = getc(f);
		fseek(f, at, SEEK_SET);
		putc(c ^ 0x10, f);
		fclose(f);
		CHECK(flying_load(&z, s, file) && !memcmp(&y, &z, sizeof y), "damaged at %ld, and loaded", at);
		f = fopen(file, "r+b");
		fseek(f, at, SEEK_SET);
		putc(c, f);
		fclose(f);
	}
	/* a disk that is full or cannot be written to leaves the old one alone */
	mkdir("build/unfinished", 0777);
	CHECK(flying_save(&y, s, file) != NULL, "saved without a place for it");
	rmdir("build/unfinished");
	CHECK(!flying_load(&z, s, file) && !memcmp(&y, &z, sizeof y), "the old one is lost");
	CHECK(!flying_save(&y, s, file) && !flying_save(&y, s, file) && access("build/unfinished", F_OK), "it is not replaced");
	f = fopen(file, "wb");
	fclose(f);
	CHECK(flying_load(&z, s, file) != NULL, "an empty file loaded");
	remove(file);
	CHECK(flying_load(&z, s, file) != NULL, "no file, and loaded");
	CHECK(flying_save(&y, s, "build/no/such/place") != NULL, "saved nowhere");

	/* replacing a saved one takes a second Return */
	saved = calloc(1, sizeof *saved);
	strcpy(saved[0], "EGPK-EGPF");
	m.saved = saved;
	m.saves = 1;
	menu_show(&m);
	keys(&m, "\4\4\r\r");
	CHECK(m.message && !strcmp(m.text, "EGPK-EGPF") && menu_key(&m, MENU_RETURN) == MENU_SAVE, "%s is replaced unasked", m.text);
	menu_show(&m);
	keys(&m, "\3");
	CHECK(m.line == MAIN_QUIT && menu_key(&m, MENU_RETURN) == MENU_QUIT, "up from the top does not quit");
	free(saved);
	menu_close(&m);
	plans_close();
	world_close();
	other_scenery();
}

/* ---- an IFR flight: its clearance, and the plan in the GPS */

static void start_ifr(flying_t *y, const scene_t *s, const plans_t *p, const char *from, const char *to, int32_t feet)
{
	const camera_t start = { { 0, 0, 0 }, 0, 0, 0 };
	char runway[4];
	plan_t plan;

	memset(&plan, 0, sizeof plan);
	strcpy(plan.from, from);
	strcpy(plan.to, to);
	plan.ifr = 1;
	flying_begin(y, s, &start);
	flying_runway(y, s, from, runway);
	plan_suggest(&plan, p, s, runway);
	if (feet)
		plan.feet = feet;
	flying_planned(y, s, &plan);
	run_radio(&y->atc, &y->gps, s, &y->f, 1, NULL);
}

/* Straight along the plan, or the departure and then the plan, at 110 knots: how far it gets. */
static void follow(flying_t *y, const scene_t *s)
{
	int i;

	y->f.on_ground = 0;
	y->f.pos.z = FIX8(1500);
	for (i = 0; i < 20000 && (y->gps.leg >= 0 || y->gps.stop < y->gps.stops - 1); i++) {
		place_t to;
		angle_t way;

		if (!gps_goal(&y->gps, s, &to))
			break;
		way = nav_bearing(&y->f.pos, &to.pos);
		y->f.pos.x += fx_sin(way) * 57 / 64;
		y->f.pos.y += fx_cos(way) * 57 / 64;
		y->f.v[0] = fx_sin(way) * 57 * 4;
		y->f.v[1] = fx_cos(way) * 57 * 4;
		y->f.cam.heading = way;
		gps_update(&y->gps, s, &y->f);
	}
	printf("ifr: %s to %s flown in %d s, at stop %d of %d\n", y->plan.from, y->plan.to, i, y->gps.stop, y->gps.stops);
	CHECK(y->gps.stop == y->gps.stops - 1 && y->gps.leg < 0, "stuck at stop %d, leg %d", y->gps.stop, y->gps.leg);
}

/* The code in an order: one of those for flights by instruments? */
static int ifr_code(const scene_t *s, const char *order)
{
	const char *at = strstr(order, "SQUAWK ");
	const long code = at ? strtol(at + 7, NULL, 8) : 0;
	uint32_t i;

	for (i = 0; i < s->codes; i++)
		if (code >= s->code[i].from && code <= s->code[i].to)
			return 1;
	return 0;
}

static void test_ifr(void)
{
	static flying_t y;
	const char *error, *item[ATC_ITEMS];
	const scene_t *s = world_open("build/world", &error);
	const plans_t *p = plans_open("build/world/uk.plans", &error);
	char hint[ATC_TEXT] = "";
	int32_t i;
	int n, k, found = 0;

	CHECK(s && p, "no scenery or routes");
	if (!s || !p)
		return;

	/* Prestwick to Glasgow, filed higher than its route goes */
	start_ifr(&y, s, p, "EGPK", "EGPF", 12000);
	CHECK(y.gps.stops == 4 && y.gps.stop == 1 && !strcmp(y.gps.fix[1].name, "TRN") && y.gps.use_gps, "the plan is not in the GPS: %d stops", y.gps.stops);
	CHECK(gps_destination(&y.gps, s) >= 0 && !strncmp(s->airport[gps_destination(&y.gps, s)].ident, "EGPF", 4), "it does not lead to Glasgow");
	y.gps.com = 118155;
	run_radio(&y.atc, &y.gps, s, &y.f, 1, NULL);
	CHECK(atc_hint(&y.atc, &y.gps, hint) && strstr(hint, "OPEN YOUR IFR FLIGHT PLAN"), "the hint is \"%s\"", hint);
	n = atc_menu(&y.atc, &y.gps, &y.f, item);
	CHECK(n > 2 && !strcmp(item[0], "OPEN IFR FLIGHT PLAN"), "first on the menu: %s", item[0]);
	for (k = 0; k < n; k++)
		CHECK(!strstr(item[k], "CIRCUITS"), "circuits by IFR");
	call(&y.atc, NULL, &y.gps, s, &y.f, "READY FOR DEPARTURE");
	run_radio(&y.atc, &y.gps, s, &y.f, 12, "NO IFR CLEARANCE");
	CHECK(!y.atc.may_take_off, "off without a clearance");
	call(&y.atc, NULL, &y.gps, s, &y.f, "OPEN IFR FLIGHT PLAN");
	run_radio(&y.atc, &y.gps, s, &y.f, 12, "CLEARED TO GLASGOW");
	CHECK(strstr(y.atc.order, "DIRECT TRN") && strstr(y.atc.order, "CLIMB FL085") && ifr_code(s, y.atc.order), "cleared: %s", y.atc.order);
	printf("ifr: %s\n", y.atc.order);
	CHECK(!y.atc.ifr.cleared, "cleared without the read back");
	call(&y.atc, NULL, &y.gps, s, &y.f, "READ BACK");
	run_radio(&y.atc, &y.gps, s, &y.f, 25, "READBACK CORRECT, REPORT READY");
	CHECK(y.atc.ifr.cleared && !y.atc.read_back, "not cleared after it");
	CHECK(!atc_hint(&y.atc, &y.gps, hint), "still a hint: %s", hint);
	call(&y.atc, NULL, &y.gps, s, &y.f, "READY FOR DEPARTURE");
	run_radio(&y.atc, &y.gps, s, &y.f, 15, "CLEARED FOR TAKE-OFF");
	follow(&y, s);
	/* and back to the holding point: it starts again, uncleared */
	flying_again(&y, s);
	CHECK(y.atc.ifr.filed && !y.atc.ifr.cleared && y.gps.stop == 1, "it does not start again");
	/* by VFR after all */
	run_radio(&y.atc, &y.gps, s, &y.f, 1, NULL);
	call(&y.atc, NULL, &y.gps, s, &y.f, "CANCEL IFR");
	run_radio(&y.atc, &y.gps, s, &y.f, 10, "CANCELLED");
	call(&y.atc, NULL, &y.gps, s, &y.f, "READY FOR DEPARTURE, LEAVING");
	run_radio(&y.atc, &y.gps, s, &y.f, 15, "CLEARED FOR TAKE-OFF");

	/* at Glasgow Ground does it, and sends us to the tower, which knows */
	start_ifr(&y, s, p, "EGPF", "EGAA", 0);
	y.gps.com = 121705;
	run_radio(&y.atc, &y.gps, s, &y.f, 1, NULL);
	CHECK(y.atc.kind == ATC_GROUND, "121.705 is %d", y.atc.kind);
	call(&y.atc, NULL, &y.gps, s, &y.f, "CHECK IN");
	run_radio(&y.atc, &y.gps, s, &y.f, 15, "I HAVE YOUR FLIGHT PLAN");
	call(&y.atc, NULL, &y.gps, s, &y.f, "OPEN IFR FLIGHT PLAN");
	run_radio(&y.atc, &y.gps, s, &y.f, 15, "CLEARED TO ");
	printf("ifr: %s\n", y.atc.order);
	call(&y.atc, NULL, &y.gps, s, &y.f, "READ BACK");
	run_radio(&y.atc, &y.gps, s, &y.f, 25, "CONTACT GLASGOW TOWER");
	call(&y.atc, NULL, &y.gps, s, &y.f, "READ BACK");
	run_radio(&y.atc, &y.gps, s, &y.f, 8, NULL);
	gps_turn(&y.gps, KNOB_SWAP, s, &y.f.pos);
	run_radio(&y.atc, &y.gps, s, &y.f, 1, NULL);
	CHECK(y.atc.kind == ATC_TOWER && y.atc.ifr.cleared, "not with the tower, or not cleared there");
	call(&y.atc, NULL, &y.gps, s, &y.f, "READY FOR DEPARTURE");
	run_radio(&y.atc, &y.gps, s, &y.f, 15, "CLEARED FOR TAKE-OFF");

	/* every route from both: the clearance fits, and those with a departure that we can fly have it in the GPS */
	for (i = 0; i < p->links; i++) {
		const link_t *l = &p->link[i];
		const char *from = p->field[l->from].ident;

		if ((strcmp(from, "EGPK") && strcmp(from, "EGPF")) || (i && l->from == l[-1].from && l->to == l[-1].to))
			continue;
		start_ifr(&y, s, p, from, p->field[l->to].ident, 0);
		y.gps.com = !strcmp(from, "EGPK") ? 118155 : 121705;
		run_radio(&y.atc, &y.gps, s, &y.f, 1, NULL);
		call(&y.atc, NULL, &y.gps, s, &y.f, "OPEN IFR FLIGHT PLAN");
		CHECK(ifr_code(s, y.atc.order) && strlen(y.atc.order) + 30 < ATC_TEXT, "%s to %s: %s", from, y.plan.to, y.atc.order);
		run_radio(&y.atc, &y.gps, s, &y.f, 14, NULL);
		call(&y.atc, NULL, &y.gps, s, &y.f, "READ BACK");
		CHECK((y.gps.leg >= 0) == (strstr(y.atc.queue[0].text, " DEPARTURE,") != NULL), "%s to %s: the GPS has another way", from, y.plan.to);
		if (y.gps.leg >= 0 && !found++)
			printf("ifr: %s\n", y.atc.queue[0].text);
		follow(&y, s);
	}
	printf("ifr: %d with a departure\n", found);
	plans_close();
	world_close();
}

/* From the holding point to another airfield in a straight line, by eye or by instruments, with everything done on the radio that
 * we are told to. Who we talked to, and with which code, goes into log. */
static void journey(flying_t *y, const scene_t *s, const char *from, const char *to, int feet, int ifr, char *log, size_t size)
{
	const char *item[ATC_ITEMS];
	char text[96], last[96] = "";
	const airport_t *goal;
	plan_t p = { 0 };
	int i, n, left = 0, calls_there = 0;

	log[0] = 0;
	strcpy(p.from, from);
	flying_planned(y, s, &p);
	for (i = 0; strncmp(s->airport[i].ident, to, 4); i++)
		;
	goal = &s->airport[i];
	y->gps.target = i;
	run_radio(&y->atc, &y->gps, s, &y->f, 1, NULL);
	if (ifr) {                      /* as if it had been cleared */
		y->atc.ifr.filed = y->atc.ifr.cleared = 1;
		y->atc.squawk = 03401;
		strcpy(y->atc.ifr.to, to);
		y->atc.ifr.feet = feet;
	}
	for (i = 0; i < 4 * 3600; i++) {
		const vec3 *at = &y->f.pos;
		const angle_t way = nav_bearing(at, &goal->pos);

		if (left) {             /* a second at 70 m/s */
			vec3 next = *at;

			next.x += 70 * fx_sin(way) / 64;
			next.y += 70 * fx_cos(way) / 64;
			if (next.z < feet * 78)
				next.z += FIX8(4);
			flight_aloft(&y->f, &next, way);
			if (nav_distance(&next, &goal->pos) < 4000)
				break;
		}
		run_radio(&y->atc, &y->gps, s, &y->f, 1, NULL);
		n = atc_menu(&y->atc, &y->gps, &y->f, item);
		if (y->atc.kind != ATC_NOBODY) {
			snprintf(text, sizeof text, "%.*s%s %04o; ", y->atc.airport ? 4 : 23, y->atc.airport ? y->atc.airport->ident : y->atc.area->area.control,
			         y->atc.kind == ATC_INFO ? "" : ((const char *[]){ "", " ATIS", " TWR", " APP", " GND", " RAD" })[y->atc.kind], (unsigned)y->atc.squawk);
			if (strcmp(text, last) && !y->atc.read_back && y->atc.met) {
				if (strlen(log) + strlen(text) < size)
					strcat(log, text);
				strcpy(last, text);
			}
		}
		if (y->atc.text[0] || y->atc.queued)
			continue;
		if (y->atc.choosing)    /* the first are the circuits */
			atc_say(&y->atc, NULL, &y->gps, s, &y->f, 1);
		else if (n && offered(&y->atc, &y->gps, &y->f, "READ BACK")) {
			call(&y->atc, NULL, &y->gps, s, &y->f, "READ BACK");
			if (y->f.on_ground && y->atc.may_take_off)
				left = 1;
		} else if (y->atc.next && y->atc.next != y->gps.com) {
			CHECK(y->gps.com_next == y->atc.next && !y->gps.tune_vloc, "%s to %s: %ld is not in the standby", from, to, (long)y->atc.next);
			gps_turn(&y->gps, KNOB_SWAP, s, &y->f.pos);
			calls_there = 0;
		} else if (n && !strcmp(item[0], "CHECK IN") && !calls_there++)
			atc_say(&y->atc, NULL, &y->gps, s, &y->f, 0);
		else if (y->f.on_ground && !left && y->atc.kind == ATC_TOWER && y->atc.met)
			call(&y->atc, NULL, &y->gps, s, &y->f, "READY FOR DEPARTURE, LEAVING");
		else if (y->f.on_ground && y->atc.kind == ATC_RADIO)
			left = 1;
	}
	printf("information: %s to %s%s, %d min: %s\n", from, to, ifr ? " by IFR" : "", i / 60, log);
	CHECK(i < 4 * 3600, "%s to %s: never there", from, to);
}

static void test_information(void)
{
	static flying_t y;
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	char log[1200];
	uint32_t i;
	int32_t e, n;
	int nobody = 0;

	CHECK(s && s->infos > 8 && s->codes, "no information areas");
	if (!s)
		return;
	/* somebody everywhere over the land, at any height we can reach */
	for (i = 0; i < s->airports; i++)
		for (n = 0; n < 3 && !strncmp(s->airport[i].ident, "EG", 2) && s->airport[i].ident[2] != 'J'; n++) {
			vec3 at = s->airport[i].pos;    /* not the Channel Islands: they are France's */

			at.z = (1000 + n * 5000) * 78;
			nobody += !gps_information(s, &at);
		}
	CHECK(!nobody, "nobody to ask over %d places", nobody);
	for (e = 0; e < (int32_t)s->infos; e++)
		CHECK(s->info[e].squawk == 07401 || s->info[e].squawk == 01177, "%s has %lo", s->info[e].area.name, (long)s->info[e].squawk);

	journey(&y, s, "EGPK", "EGPI", 3000, 0, log, sizeof log);
	CHECK(strstr(log, "EGPK TWR 4520; EGPK APP 4520; EGPK APP 7000; SCOTTISH INFORMATION 7401; SCOTTISH INFORMATION 7000; EGPI RAD 7000; "), "%s", log);
	journey(&y, s, "EGPO", "EGPE", 3000, 0, log, sizeof log);
	CHECK(strstr(log, "EGPO TWR 7000; SCOTTISH INFORMATION 7401; SCOTTISH INFORMATION 7000; EGPE APP 6177; "), "%s", log);
	journey(&y, s, "EGPK", "EGPF", 2000, 0, log, sizeof log);
	CHECK(!strstr(log, "INFORMATION") && strstr(log, "EGPF APP 26"), "%s", log);
	journey(&y, s, "EGPK", "EGCC", 4500, 0, log, sizeof log);
	CHECK(strstr(log, "SCOTTISH INFORMATION 7401; ") && strstr(log, "LONDON INFORMATION 1177; ") && strstr(log, "EGCC APP 73"), "%s", log);
	journey(&y, s, "EGPF", "EGPB", 12000, 1, log, sizeof log);
	CHECK(strstr(log, "SCOTTISH INFORMATION 3401; ") && !strstr(log, " 7"), "%s", log);
	journey(&y, s, "EGLL", "EGHQ", 9000, 0, log, sizeof log);
	CHECK(strstr(log, "EGLL APP 7000; LONDON INFORMATION 1177; ") && strstr(log, "LONDON INFORMATION 7000; EGHQ APP 1747; "), "%s", log);
	world_close();
}

/* On the frequency of the first who gives clearances there; 0 = nobody does. */
static int at_the_field(flying_t *y, const scene_t *s, const airport_t *p)
{
	plan_t plan = { 0 };

	memcpy(plan.from, p->ident, 4);
	if (!flying_can_begin(s, plan.from))
		return 0;
	flying_planned(y, s, &plan);
	run_radio(&y->atc, &y->gps, s, &y->f, 1, NULL);
	return y->atc.airport == p && (y->atc.kind == ATC_TOWER || y->atc.kind == ATC_GROUND);
}

/* Out of every control zone, by every way there is. */
static void test_zones(void)
{
	static flying_t y;
	const char *error, *item[ATC_ITEMS];
	const scene_t *s = world_open("build/world", &error);
	atc_t *a = &y.atc;
	uint32_t i;
	char hint[ATC_TEXT];
	int k, n, v, page, zones = 0, free = 0, ways = 0, sides = 0, longest = 0;

	CHECK(s, "no scenery: %s", error);
	for (i = 0; s && i < s->airports; i++) {
		const airport_t *p = &s->airport[i];
		int mine = 0, listed = 0;

		if (!at_the_field(&y, s, p))
			continue;
		if (!a->zone) {
			free++;
			call(a, NULL, &y.gps, s, &y.f, "CHECK IN");
			run_radio(a, &y.gps, s, &y.f, 25, NULL);
			CHECK(!a->choosing && !offered(a, &y.gps, &y.f, "REQUEST VFR CLEARANCE"), "%.4s: a clearance for nothing", p->ident);
			continue;
		}
		zones++;
		for (v = 0; v < (int)s->visuals; v++)
			for (k = 0; k < 3; k++) {
				const vec3 at = { s->visual[v].at.x, s->visual[v].at.y, p->pos.z };

				mine += !strncmp(s->visual[v].airport[k], p->ident, 4) && nav_distance(&at, &p->pos) > 3 * 1852;
			}
		call(a, NULL, &y.gps, s, &y.f, "CHECK IN");
		run_radio(a, &y.gps, s, &y.f, 25, NULL);
		if (!a->choosing)
			call(a, NULL, &y.gps, s, &y.f, "REQUEST VFR CLEARANCE");
		for (page = 0; a->choosing && a->page == page && page < 9; page++) {
			for (k = 0; k < a->exits; k++) {
				static flying_t z;

				z = y;
				listed += z.atc.exit[k].at >= 0;
				sides += z.atc.exit[k].at < -1;
				atc_say(&z.atc, NULL, &z.gps, s, &z.f, k);
				n = (int)strlen(z.atc.order);
				longest = n > longest ? n : longest;
				CHECK(z.atc.read_back && strstr(z.atc.order, "CLEARED ") && strstr(z.atc.order, "NOT ABOVE ") && n + 30 < ATC_TEXT, "%.4s: %s", p->ident, z.atc.order);
				CHECK(z.atc.circuits || (z.atc.not_above >= 2000 && z.atc.not_above < 6000), "%.4s: %d feet", p->ident, z.atc.not_above);
				CHECK(strlen(z.atc.exit[k].name) <= 38, "%.4s: too long for the menu: %s", p->ident, z.atc.exit[k].name);
				ways++;
			}
			n = atc_menu(a, &y.gps, &y.f, item);
			CHECK(n == a->exits + 2 && !strcmp(item[n - 2], "MORE"), "%.4s: no MORE", p->ident);
			atc_say(a, NULL, &y.gps, s, &y.f, n - 2);
		}
		CHECK(listed == mine, "%.4s: %d ways out of %d are listed", p->ident, listed, mine);
	}
	printf("zones: %d, and %d towers outside; %d ways, %d by the compass; the longest has %d letters\n", zones, free, ways, sides, longest);
	CHECK(zones > 20 && free > 5, "%d zones, %d outside", zones, free);

	/* and into them, from 25 miles away on eight sides, to land */
	for (i = 0, n = 0; s && i < s->airports; i++) {
		const airport_t *p = &s->airport[i];

		for (k = 0; k < 8; k++) {
			vec3 at = p->pos;

			if (!at_the_field(&y, s, p) || !a->zone)
				break;
			at.x += 25 * 1852 * fx_sin((angle_t)(k << 13)) / 64;
			at.y += 25 * 1852 * fx_cos((angle_t)(k << 13)) / 64;
			at.z += FIX8(1000);
			flight_aloft(&y.f, &at, nav_bearing(&at, &p->pos));
			atc_open(a, &y.f);
			y.gps.target = (int)i;
			for (page = 0; page < p->channels; page++)      /* approach, or else the tower */
				if (strstr(s->channel[p->channel + page].name, "APPROACH") || strstr(s->channel[p->channel + page].name, "RADAR"))
					break;
			for (v = 0; page == p->channels && v < p->channels; v++)
				if (strstr(s->channel[p->channel + v].name, "TOWER"))
					page = v;
			y.gps.com = s->channel[p->channel + page].khz;
			run_radio(a, &y.gps, s, &y.f, 1, NULL);
			if (a->airport != p || (a->kind != ATC_APPROACH && a->kind != ATC_TOWER))
				continue;               /* they do not hear us there */
			say_it(a, NULL, &y.gps, s, &y.f, "CHECK IN");
			if (!a->choosing)
				continue;               /* inside already */
			atc_say(a, NULL, &y.gps, s, &y.f, 0);
			CHECK(a->read_back && strstr(a->order, "CLEARED TO ENTER THE CONTROL ZONE ") && a->not_above >= 2000 && a->not_above < 6000
			      && strlen(a->order) + 30 < ATC_TEXT, "%.4s from side %d: %s", p->ident, k, a->order);
			if (a->via_at >= 0) {
				const vec3 to = { s->visual[a->via_at].at.x, s->visual[a->via_at].at.y, at.z };

				/* on our side of the airport, if it has points all round */
				CHECK(strncmp(p->ident, "EGPK", 4) || nav_distance(&at, &to) < 26 * 1852, "Prestwick from side %d: %s", k, a->order);
			}
			n++;
		}
	}
	printf("zones: %d ways in\n", n);
	CHECK(n > 100, "only %d ways in", n);

	/* Prestwick to the south east: asked for the route at the first call, and ready only after that */
	for (i = 0; s && strncmp(s->airport[i].ident, "EGPK", 4); i++)
		;
	if (s && at_the_field(&y, s, &s->airport[i])) {
		vec3 at;

		run_radio(a, &y.gps, s, &y.f, 1, NULL);
		CHECK(!offered(a, &y.gps, &y.f, "READY FOR DEPARTURE"), "ready at the first call");
		say_it(a, NULL, &y.gps, s, &y.f, "CHECK IN");
		run_radio(a, &y.gps, s, &y.f, 14, "PASS YOUR ROUTE OUT OF THE CONTROL ZONE, OR CIRCUITS");
		/* never mind; and then it can be asked for, but one is not ready */
		say_it(a, NULL, &y.gps, s, &y.f, "DISREGARD");
		run_radio(a, &y.gps, s, &y.f, 8, NULL);
		CHECK(!offered(a, &y.gps, &y.f, "READY FOR DEPARTURE"), "ready without a clearance");
		CHECK(atc_hint(a, &y.gps, hint) && !strcmp(hint, "SPACE: REQUEST VFR CLEARANCE"), "the hint is: %s", hint);
		say_it(a, NULL, &y.gps, s, &y.f, "REQUEST VFR CLEARANCE");
		for (k = 0; k < 3 && !offered(a, &y.gps, &y.f, "CUMNOCK, 11 NM E"); k++) {
			say_it(a, NULL, &y.gps, s, &y.f, "MORE");
		}
		say_it(a, NULL, &y.gps, s, &y.f, "CUMNOCK");
		v = a->via_at;
		run_radio(a, &y.gps, s, &y.f, 14, "CLEARED TO LEAVE THE CONTROL ZONE VIA CUMNOCK, NOT ABOVE 2000 FEET, VFR, QNH 1013, SQUAWK 4520");
		CHECK(!offered(a, &y.gps, &y.f, "READY FOR DEPARTURE"), "ready before it is read back");
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 25, "READBACK CORRECT, REPORT READY FOR DEPARTURE");
		CHECK(!a->may_take_off && !atc_hint(a, &y.gps, hint), "off before we are ready");
		say_it(a, NULL, &y.gps, s, &y.f, "READY FOR DEPARTURE");
		run_radio(a, &y.gps, s, &y.f, 12, "RUNWAY 12, CLEARED FOR TAKE-OFF");
		CHECK(a->may_take_off && a->doing == ATC_LEAVING && a->squawk == 04520, "not away: %s", a->order);
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 8, NULL);
		at = s->airport[i].pos;
		at.z += FIX8(500);
		at.y -= FIX8(6000);
		flight_aloft(&y.f, &at, DEG(120));
		run_radio(a, &y.gps, s, &y.f, 14, "CONTACT PRESTWICK APPROACH");
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 9, NULL);
		gps_turn(&y.gps, KNOB_SWAP, s, &y.f.pos);
		run_radio(a, &y.gps, s, &y.f, 2, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "CHECK IN");
		run_radio(a, &y.gps, s, &y.f, 16, "LEAVE THE ZONE VIA CUMNOCK, NOT ABOVE 2000 FEET, REPORT CUMNOCK");
		at.x = s->visual[v].at.x;
		at.y = s->visual[v].at.y;
		flight_aloft(&y.f, &at, DEG(180));
		run_radio(a, &y.gps, s, &y.f, 9, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "REPORT CUMNOCK");
		run_radio(a, &y.gps, s, &y.f, 4, "G-IG, CUMNOCK, SOUTHBOUND");
		run_radio(a, &y.gps, s, &y.f, 14, "CONTACT SCOTTISH INFORMATION 119.875, SQUAWK 7000");
		CHECK(!offered(a, &y.gps, &y.f, "REPORT CUMNOCK"), "to report twice");
		/* and back again: remain outside, in by Cumnock, and to the tower there */
		at.x += FIX8(15000);
		at.y -= FIX8(15000);
		flight_aloft(&y.f, &at, DEG(300));
		atc_open(a, &y.f);
		y.gps.target = (int)i;
		y.gps.com = 129455;
		run_radio(a, &y.gps, s, &y.f, 1, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "CHECK IN");
		run_radio(a, &y.gps, s, &y.f, 20, "REMAIN OUTSIDE CONTROLLED AIRSPACE, PASS YOUR ENTRY POINT");
		say_it(a, NULL, &y.gps, s, &y.f, "CUMNOCK");
		run_radio(a, &y.gps, s, &y.f, 5, "REQUEST TO ENTER THE ZONE VIA CUMNOCK, TO LAND");
		run_radio(a, &y.gps, s, &y.f, 14, "CLEARED TO ENTER THE CONTROL ZONE VIA CUMNOCK, NOT ABOVE 2000 FEET, VFR, QNH 1013, REPORT CUMNOCK, SQUAWK 4520");
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 14, "READBACK CORRECT");
		at.x = s->visual[v].at.x;
		at.y = s->visual[v].at.y;
		flight_aloft(&y.f, &at, DEG(300));
		run_radio(a, &y.gps, s, &y.f, 3, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "REPORT CUMNOCK");
		run_radio(a, &y.gps, s, &y.f, 4, "G-IG, CUMNOCK, NORTH WESTBOUND");
		run_radio(a, &y.gps, s, &y.f, 12, "CONTACT PRESTWICK TOWER 118.155");
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 8, NULL);
		gps_turn(&y.gps, KNOB_SWAP, s, &y.f.pos);
		run_radio(a, &y.gps, s, &y.f, 2, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "CHECK IN");
		run_radio(a, &y.gps, s, &y.f, 18, "JOIN DOWNWIND FOR RUNWAY 12");
		/* and for circuits */
		at_the_field(&y, s, &s->airport[i]);
		say_it(a, NULL, &y.gps, s, &y.f, "CHECK IN");
		run_radio(a, &y.gps, s, &y.f, 14, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "VISUAL CIRCUITS");
		run_radio(a, &y.gps, s, &y.f, 14, "CLEARED VISUAL CIRCUITS RUNWAY 12, LEFT HAND, NOT ABOVE HEIGHT 1500 FEET, QNH 1013, SQUAWK 7010");
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 25, "REPORT READY FOR DEPARTURE");
		say_it(a, NULL, &y.gps, s, &y.f, "READY FOR DEPARTURE");
		run_radio(a, &y.gps, s, &y.f, 12, "RUNWAY 12, CLEARED FOR TAKE-OFF");
		CHECK(a->doing == ATC_CIRCUIT, "not in the circuit");
		/* called off, the clearance for the zone stands */
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 12, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "CONTACT WITH REQUEST");
		run_radio(a, &y.gps, s, &y.f, 12, NULL);
		say_it(a, NULL, &y.gps, s, &y.f, "CANCEL DEPARTURE");
		run_radio(a, &y.gps, s, &y.f, 12, "TAKE-OFF CLEARANCE CANCELLED");
		CHECK(!a->may_take_off && a->route == ROUTE_CLEARED && offered(a, &y.gps, &y.f, "READY FOR DEPARTURE")
		      && offered(a, &y.gps, &y.f, "REQUEST VFR CLEARANCE"), "the clearance is gone");
		/* landed: another clearance before we are ready again */
		say_it(a, NULL, &y.gps, s, &y.f, "READ BACK");
		run_radio(a, &y.gps, s, &y.f, 12, NULL);
		a->may_land = 1;
		run_radio(a, &y.gps, s, &y.f, 12, "VACATE WHEN ABLE, CALL AGAIN FOR YOUR NEXT CLEARANCE");
		CHECK(!offered(a, &y.gps, &y.f, "READY FOR DEPARTURE") && offered(a, &y.gps, &y.f, "REQUEST VFR CLEARANCE"), "ready at once after landing");
	}
	world_close();
}

/* With a voice, the text waits for its sound and lasts as long; without one it does not. */
static void test_voiced(void)
{
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	static flying_t y;
	atc_t *const a = &y.atc;
	char key[48];
	int i, k, n;

	CHECK(s, "no scenery: %s", error);
	for (i = 0; s && i < (int)s->airports && strncmp(s->airport[i].ident, "EGPK", 4); i++)
		;
	for (k = 0; s && k < 2; k++) {
		at_the_field(&y, s, &s->airport[i]);
		run_radio(a, &y.gps, s, &y.f, 20, NULL);
		a->voiced = 1;
		say_it(a, NULL, &y.gps, s, &y.f, "CHECK IN");
		CHECK(a->queued && !a->made, "nothing is to be said");
		CHECK(!strcmp(atc_voice(a, ATC_WE, a->queue[0].text, key), "WE"), "our voice is %s", key);
		CHECK(!strcmp(atc_voice(a, ATC_THEY, "", key), "PRESTWICK TOWER"), "their voice is %s", key);
		CHECK(!strcmp(atc_voice(a, ATC_OTHERS, "G-BOAT, DOWNWIND", key), "G-BOAT"), "the other's voice is %s", key);
		for (n = 0; n < 100; n++) {
			atc_update(a, NULL, &y.gps, s, &y.f, 100);
			CHECK(!a->text[0], "\"%s\" is shown before it is heard", a->text);
		}
		a->made = k ? -1 : 4000;
		atc_update(a, NULL, &y.gps, s, &y.f, 100);
		CHECK(a->text[0] && !a->made, "it is not shown when it can be heard");
		for (n = 0; n < 200 && a->text[0]; n++)
			atc_update(a, NULL, &y.gps, s, &y.f, 100);
		CHECK(k || (n >= 39 && n <= 41), "it was shown for %d00 ms, not 4000", n);
		/* the answer waits as well */
		for (n = 0; n < 100; n++)
			atc_update(a, NULL, &y.gps, s, &y.f, 100);
		CHECK(a->queued && !a->text[0], "the answer is not waiting for its voice");
	}
	world_close();
}

static void test_ready(void)
{
	static const struct { const char *where; int from; } fields[] = { { "EGPK", 300 }, { "EGPF", 230 }, { "EGPH", 240 }, { "EGLL", 270 }, { "EGCC", 230 }, { "EGPD", 340 } };
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	int i, k, seen[7] = { 0 };

	CHECK(s, "no scenery: %s", error);
	for (i = 0; s && i < (int)(sizeof fields / sizeof *fields); i++)
		for (k = 0; k < 14; k++)
			wait_our_turn(s, fields[i].where, fields[i].from, 60 + k * 27, 0, seen);
	wait_our_turn(s, "EGPK", 300, 107, 1, seen);
	wait_our_turn(s, "EGPH", 240, 201, 1, seen);
	printf("ready: line up %d, behind landing %d, behind departing %d, wake delay %d, caution %d, immediate %d, hold %d\n", seen[0], seen[1], seen[2], seen[3],
	       seen[4], seen[5], seen[6]);
	for (i = 0; i < 7; i++)
		CHECK(seen[i], "they never say number %d", i);
	world_close();
}

/* Parked in calm air, what one sees stands still, wherever it is: every jump of the view is a flicker. */
static void stand_still(void)
{
	static const controls_t none = { 0 };
	static flying_t y;
	const char *error;
	const scene_t *s = world_open("build/world", &error);
	uint32_t i;
	int k, moves, fields = 0;

	for (i = 0; s && i < s->airports; i++) {
		plan_t plan = { 0 };
		camera_t was;

		memcpy(plan.from, s->airport[i].ident, 4);
		if (!flying_can_begin(s, plan.from))
			continue;
		memset(&y, 0, sizeof y);
		flying_planned(&y, s, &plan);
		flight_run(&y.f, &none, s, 5 * FLIGHT_HZ);
		was = y.f.cam;
		for (k = moves = 0; k < 10 * FLIGHT_HZ; k++) {
			flight_run(&y.f, &none, s, 1);
			moves += memcmp(&was, &y.f.cam, sizeof was) != 0;
			was = y.f.cam;
		}
		CHECK(!moves, "parked at %s, the view moves %d times in 10 seconds", plan.from, moves);
		fields++;
	}
	CHECK(fields > 300, "only %d airfields", fields);
	printf("flight: the view stands still at %d airfields\n", fields);
	world_close();
}

static void test_flying(void)
{
	stand_still();
	failures += test_flight();
}

int main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } parts[] = {
		{ "maths", test_maths }, { "engine", test_engine }, { "glance", test_glance }, { "matrix", test_matrix }, { "clip", test_clip },
		{ "fill", test_fill }, { "frames", test_frames }, { "panel", test_panel }, { "papi", test_papi }, { "nav", test_nav }, { "gps", test_gps }, { "airspace", test_airspace }, { "visual", test_visual }, { "approach", test_approach }, { "atc", test_atc }, { "traffic", test_traffic }, { "world", test_world }, { "plan", test_plan }, { "ifr", test_ifr }, { "information", test_information }, { "ready", test_ready }, { "zones", test_zones }, { "voiced", test_voiced }, { "flight", test_flying },
	};
	size_t i;

	if (argc == 4) {
		share_of = atoi(argv[3]);
		share = atoi(argv[2]) - 1;
		argc = 2;
	}
	alarm(60);
	for (i = 0; i < sizeof parts / sizeof parts[0]; i++)
		if (argc == 2 && !strcmp(argv[1], parts[i].name)) {
			parts[i].run();
			if (failures)
				printf("%s: %d checks FAILED\n", argv[1], failures);
			else
				printf(share_of > 1 ? "%s, part %d of %d: passed\n" : "%s: passed\n", argv[1], share + 1, share_of);
			return failures != 0;
		}
	printf("usage: test_core maths|engine|glance|matrix|clip|fill|frames|panel|papi|nav|gps|airspace|visual|approach|atc|traffic|world|plan|ifr|information|ready|zones|voiced|flight\n");
	return 2;
}
