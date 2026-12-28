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
			testframe_draw(mem[i] + GUARD, views, n);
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
	static scene_t s = { 1, &o, { FIX8(9000), FIX8(9000), FIX8(9000), FIX8(9000) } };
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
		panel_update(fresh, &f, fps);
		/* its memory of what it shows must be of `kept` again */
		panel_background(kept);
		panel_update(kept, &before, fps_before);
		panel_update(kept, &f, fps);
		CHECK(!memcmp(kept, fresh, sizeof kept), "panel %d differs from a fresh one", n);
	}
	/* 104.2 frames a second must not lose its first digit */
	memset(&f, 0, sizeof f);
	panel_background(fresh);
	panel_update(fresh, &f, 2042);
	panel_background(kept);
	panel_update(kept, &f, 1042);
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

static void test_flying(void)
{
	failures += test_flight();
}

int main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } parts[] = {
		{ "maths", test_maths }, { "matrix", test_matrix }, { "clip", test_clip },
		{ "fill", test_fill }, { "frames", test_frames }, { "panel", test_panel }, { "papi", test_papi }, { "world", test_world }, { "flight", test_flying },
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
	printf("usage: test_core maths|matrix|clip|fill|frames|panel|papi|world|flight\n");
	return 2;
}
