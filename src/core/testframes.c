#include <stdio.h>
#include <string.h>

#include "core/aircraft.h"
#include "core/testframes.h"
#include "core/testscene.h"
#include "core/world.h"
#include "render/atcview.h"
#include "render/gpsview.h"
#include "render/panel.h"
#include "render/render.h"

const views_t test_views = { TEST_POSES, testscene_pose, testscene_start };
const views_t world_views = { WORLD_VIEWS, world_view, world_start };

void testframe_flight(flight_t *f, nav_reading *nav, const views_t *views, int n, const scene_t *scene)
{
	memset(f, 0, sizeof *f);
	views->get(n, &f->cam);
	world_near(&f->cam.pos);
	f->pos = f->cam.pos;
	f->airspeed = n * 128;
	f->v[2] = (n % 21 - 10) * 65536;
	f->r = (n % 13 - 6) * 1000;
	f->slip = (n % 5 - 2) * 30000;
	f->throttle = n * 256;
	f->trim = -n * 256;
	f->flap_lever = n % 4;
	f->stalled = n % 3 == 1;
	f->crashed = n % 7 == 6;
	nav_read(nav, scene, scene->stations ? scene->station[(uint32_t)n % scene->stations].frequency : 0, (angle_t)(n * 3000),
	         &f->pos, f->cam.heading);
}

void testframe_draw(uint8_t *frame, const views_t *views, int n, const scene_t *scene)
{
	flight_t f;
	nav_reading nav;

	testframe_flight(&f, &nav, views, n, scene);
	if (scene->map.at && n >= views->count - TEST_GPS) {       /* the GPS, on each of its pages */
		gps_t g;
		int i;

		n -= views->count - TEST_GPS;
		gps_open(&g, scene, &f.pos);
		g.page = n % GPS_PAGES;
		g.range = n % GPS_RANGES;
		g.line = n;
		g.target = n;
		if (n >= TEST_GPS - 2) {
			g.page = GPS_WIND;
			g.runways = n & 1;
			g.line = LINE_SHEAR;
			wind_set(&f.weather, 0, 250, 17);
			f.weather.shear = 400;
		} else if (n >= GPS_PAGES) {
			g.proc = (int)((uint32_t)n * 5 % scene->procedures);
			g.leg = n % scene->procedure[g.proc].points;
			g.view = n & 1 ? PROC_PLAN : PROC_LIST;
			g.group = n % 3;
		}
		g.less = n / 5 % 3;
		if (g.page == GPS_AIRSPACE || n == GPS_PAGES + GPS_MAP)         /* what is near, one of them, and pointing at one */
			for (i = 0; i < (int)scene->airspaces; i++)
				gps_update(&g, scene, &f);
		g.line = g.page == GPS_AIRSPACE ? 0 : g.line;
		g.pointing = n == GPS_PAGES + GPS_MAP;
		g.message = n & 1;
		if (n == GPS_PLAN || n == GPS_PAGES + GPS_MAP) {        /* a flight plan, on its page and on the map */
			for (i = 0; i < 12 && i < (int)scene->waypoints; i++) {
				strcpy(g.fix[i].name, scene->waypoint[i].name);
				g.fix[i].at.x = scene->waypoint[i].pos.x;
				g.fix[i].at.y = scene->waypoint[i].pos.y;
			}
			g.stops = i;
			g.stop = 2;
		}
		if (n == GPS_PAGES + GPS_AIRSPACE)
			g.review = (int)(scene->airspaces / 2);
		g.use_gps = n < GPS_PAGES;
		g.from.x = g.from.y = g.from.z = 0;
		if (n == TEST_GPS - 3 && scene->lanes) {        /* over a reference point near the lanes, pointing at it, on the way to another */
			for (i = 0; i < (int)scene->visuals - 2 && strncmp(scene->visual[i].airport[0], scene->lane[0].airport, 4); i++)
				;
			f.pos.x = scene->visual[i].at.x;
			f.pos.y = scene->visual[i].at.y;
			g.page = GPS_MAP;
			g.pointing = 1;
			g.proc = g.leg = -1;
			g.range = 3;
			g.less = 0;
			g.target = gps_places(scene) + i + 1;
			g.use_gps = 1;
		}
		gps_read(&nav, &g, scene, &f.pos, f.cam.heading);
		gps_draw(frame, &g, scene, &f, &nav, ATC_VFR);
		{
			atc_t radio;            /* somebody on the air, and what can be said */

			atc_open(&radio, &f);
			for (i = 0; i < 3; i++)
				atc_update(&radio, NULL, &g, scene, &f, 800);
			atc_say(&radio, NULL, &g, scene, &f, n % 3);
			for (i = 0; i < 3; i++)
				atc_update(&radio, NULL, &g, scene, &f, 800);
			atc_draw(frame, &radio, &g, &f, n & 1);
		}
		panel_background(frame);
		panel_update(frame, &f, &nav, (uint32_t)n);
		return;
	}
	{                                               /* another aircraft, near and from all sides */
		int i;

		for (i = 0; i < TRAFFIC; i++) {
			camera_t c = f.cam;
			const int32_t ahead = 40 + n * 7 + i * 60;

			c.pos.x += fx_sin(c.heading) * ahead / 64;
			c.pos.y += fx_cos(c.heading) * ahead / 64;
			c.heading = (angle_t)(n * 5000 + i * 9000);
			c.roll = (angle_t)(n * 1500);
			traffic_pose(i, i % LOOKS, n % 6 == i ? &c : NULL);
		}
	}
	r_time = (uint32_t)n * 400;
	render_prepare(&f.cam, GLANCE_AHEAD);
	render_draw(frame);
	panel_background(frame);
	panel_radio(frame, &nav);
	panel_update(frame, &f, &nav, (uint32_t)n);
}

void testflight(const scene_t *scene, const camera_t *start, int32_t out[TRACE_SECONDS][TRACE_VALUES])
{
	flight_t f;
	int s, i;

	flight_start(&f, start, scene);
	for (s = 0; s < TRACE_SECONDS; s++) {
		controls_t c = { 0 };

		c.throttle = s >= 2 && s < 60 ? 1 : s >= 100 ? -1 : 0;
		f.flap_lever = s >= 100;
		c.brake = s < 2;
		for (i = 0; i < 10; i++) {
			c.pull = s < 40 && flight_knots(&f) > 55 && (int16_t)f.cam.pitch < (int)DEG(7);
			c.right = s < 45 || s >= 100 ? 0 : (int16_t)f.cam.roll < (int)(s < 65 ? DEG(20) : 0) ? 1 : s >= 65 ? -1 : 0;
			c.rudder = s == 80;
			flight_run(&f, &c, scene, FLIGHT_HZ / 10);
		}
		{
			const int32_t now[TRACE_VALUES] = { f.pos.x, f.pos.y, f.pos.z, f.v[0], f.v[1], f.v[2],
				(int32_t)f.heading, (int32_t)f.pitch, (int32_t)f.roll,
				f.airspeed * 4 + f.crashed * 2 + f.on_ground };

			memcpy(out[s], now, sizeof now);
		}
	}
}

int testframes_write(const char *path, uint8_t *frame, const views_t *views, const scene_t *scene)
{
	static int32_t trace[TRACE_SECONDS][TRACE_VALUES];
	camera_t start;
	FILE *out = fopen(path, "wb");
	int n, ok = out != NULL;

	for (n = 0; ok && n < views->count; n++) {
		testframe_draw(frame, views, n, scene);
		ok = fwrite(frame, SCREEN_W * SCREEN_H, 1, out) == 1;
	}
	views->start(&start);
	testflight(scene, &start, trace);
	for (n = 0; ok && n < TRACE_SECONDS * TRACE_VALUES; n++) {
		uint32_t v = (uint32_t)trace[n / TRACE_VALUES][n % TRACE_VALUES];
		const uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };

		ok = fwrite(b, sizeof b, 1, out) == 1;
	}
	if (out && fclose(out))
		ok = 0;
	return ok;
}
