/* flights WORLD SEED FRAMES [AIRPORT]: the loop of src/amiga/main.c with keys pressed at random.
 * It prints a sum over the flight, the others, the radio and the picture every 1000 frames, which
 * has to be the same on the Mac and on both Amigas. With an airport, all flights begin on its ILS. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/atc.h"
#include "core/engine.h"
#include "core/palette.h"
#include "core/world.h"
#include "render/atcview.h"
#include "render/gpsview.h"
#include "render/panel.h"
#include "render/render.h"

static uint8_t frame[SCREEN_W * SCREEN_H];
static traffic_t traffic;
static engine_t engine;
static engine_sound_t sound;
static int8_t heard[256];
static uint32_t seed, sum = 5381;
static long flights, frames;

/* 0 to n - 1. Never two in one list of arguments: compilers differ in which comes first. */
static int any(int n)
{
	seed = seed * 1664525u + 1013904223u;
	return (int)((seed >> 12) % (uint32_t)n);
}

static void add(uint32_t v) { sum = sum * 33 ^ v; }

#ifdef __amigaos__
#include <exec/tasks.h>
#include <proto/exec.h>

unsigned long __stack = 65536;
volatile uint32_t trap_number, trap_at;
extern void trap_entry(void);

/* The address is to be compared with this function's, in the map. */
void trapped(void)
{
	printf("TRAP %lu at %08lx, trapped() is at %08lx, flight %ld, frame %ld\n", (unsigned long)trap_number, (unsigned long)trap_at,
	       (unsigned long)trapped, flights, frames);
	exit(20);
}

__asm__("_trap_entry:\n\tmove.l (sp)+,_trap_number\n\tmove.l 2(sp),_trap_at\n\tmove.l #_trapped,2(sp)\n\trte\n");

static void catch_traps(void) { FindTask(NULL)->tc_TrapCode = (APTR)trap_entry; }
#else
static void catch_traps(void) { }
#endif

/* Somewhere in the air, or 8 to 14 miles out on the ILS there. */
static void put_aloft(flight_t *f, const scene_t *s, const airport_t *there)
{
	vec3 at;
	runway_t r;
	wind_t w;
	int out;

	if (!there) {
		at.x = FIX8(any(90000) - 45000);
		at.y = FIX8(any(90000) - 45000);
		at.z = FIX8(200 + any(1500));
		if (any(2)) {
			at.x /= 8;
			at.y /= 8;
		}
		flight_aloft(f, &at, (angle_t)any(65536));
		return;
	}
	out = 15000 + any(11000);
	flight_aloft(f, &there->pos, 0);
	wind_set(&f->weather, 0, 50, 8 + any(10));
	if (!choose_runway(&r, s, there, f, 1))
		return;
	at = r.at;
	at.x -= fx_mul14(out, fx_sin(r.course)) * 256;
	at.y -= fx_mul14(out, fx_cos(r.course)) * 256;
	at.z += FIX8(800);
	w = f->weather;
	flight_aloft(f, &at, r.course);
	f->weather = w;
}

/* A pilot who keeps it in the air and is often drawn to the airport. */
static void steer(controls_t *c, const flight_t *f, const scene_t *s, const airport_t *there, int *bank, int *climb)
{
	int by;

	if (any(300) == 0) {
		*bank = (any(3) - 1) * 4500;
		*climb = any(3000) - 1500;
	}
	if (any(200) == 0) {
		by = (int16_t)(nav_bearing(&f->pos, there ? &there->pos : &s->airport[0].pos) - f->cam.heading);
		*bank = by > 4000 ? 4000 : by < -4000 ? -4000 : by;
	}
	if (flight_feet(f) < 1500)
		*climb = 600;
	if (flight_feet(f) > 9000)
		*climb = -600;
	by = *bank - (int16_t)f->cam.roll;
	c->right = by > 600 ? 1 : by < -600 ? -1 : 0;
	by = *climb - (int)flight_climb(f);
	if (f->on_ground)
		c->pull = flight_knots(f) > 55;
	else
		c->pull = by > 300 && (int16_t)f->cam.pitch < (int)DEG(12) ? 1 : by < -300 && (int16_t)f->cam.pitch > -(int)DEG(10) ? -1 : 0;
	c->throttle = 1;
}

static void wild(controls_t *c)
{
	if (any(15) == 0) {
		c->pull = any(3) - 1;
		c->right = any(3) - 1;
		c->rudder = any(3) - 1;
		c->trim = any(3) - 1;
	}
	c->throttle = any(3) ? 1 : -1;
}

static void press_knob(gps_t *g, const scene_t *s, flight_t *f, int *open)
{
	const knob k = (knob)any(KNOB_PLAN + 1);

	if (k == KNOB_PROC || k == KNOB_WIND || k == KNOB_PLAN)
		*open = 1;
	if (g->page == GPS_WIND && k <= KNOB_RADIO) {
		if (*open)
			gps_wind(g, &f->weather, k, s, &f->pos);
	} else if (*open || k == KNOB_SWAP || k == KNOB_SOURCE || k == KNOB_COURSE || k == KNOB_OBS)
		gps_turn(g, k, s, &f->pos);
}

/* One of those at the airport, or anywhere. */
static int32_t some_channel(const scene_t *s, const airport_t *there)
{
	return s->channel[there ? there->channel + any(there->channels) : any((int)s->channels)].khz;
}

static void one_flight(const scene_t *s, const airport_t *there, int is_wild, long last)
{
	camera_t start;
	flight_t f;
	gps_t g;
	atc_t a;
	nav_reading nav;
	controls_t c = { 0 };
	int menu = 0, open = 0, due = 0, dead = 0, bank = 0, climb = 0, i, k;
	const int often = 5 + any(60), length = there ? 9000 : 3000 + any(30000);

	flights++;
	world_start(&start);
	flight_start(&f, &start, s);
	start_at_hold(&f, s);
	if (there || any(4))
		put_aloft(&f, s, there);
	if (!there && any(2)) {
		const int from = any(360), knots = any(40);

		wind_set(&f.weather, 0, from, knots);
	}
	traffic_open(&traffic);
	gps_open(&g, s, &f.pos);
	atc_open(&a, &f);
	if (there) {
		g.com = some_channel(s, there);
		g.target = (int)(there - s->airport);
	}
	panel_background(frame);
	for (i = 0; i < length && dead < 60 && frames < last; i++, frames++) {
		const int ms = 20 + any(120);

		if (any(20) == 0)
			menu = !menu;
		if (menu && any(4) == 0) {
			atc_say(&a, &traffic, &g, s, &f, any(ATC_ITEMS));
			menu = 0;
		}
		if (any(often) == 0)
			open = !open;
		if (any(8) == 0)
			press_knob(&g, s, &f, &open);
		if (any(200) == 0)
			g.com = some_channel(s, there ? there : any(2) ? &s->airport[0] : NULL);
		if (any(300) == 0)
			f.flap_lever = any(4);
		if (is_wild)
			wild(&c);
		else
			steer(&c, &f, s, there, &bank, &climb);
		due += ms;
		flight_run(&f, &c, s, due / (1000 / FLIGHT_HZ));
		due %= 1000 / FLIGHT_HZ;
		gps_update(&g, s, &f);
		traffic_update(&traffic, s, &f, (uint32_t)ms);
		atc_update(&a, &traffic, &g, s, &f, (uint32_t)ms);
		gps_read(&nav, &g, s, &f.pos, f.cam.heading);
		traffic_show(&traffic, &f.cam.pos);
		if (frames % 8 == 0) {
			if (open)
				gps_draw(frame, &g, s, &f, &nav, a.squawk);
			else {
				render_prepare(&f.cam, GLANCE_AHEAD);
				render_draw(frame);
				panel_radio(frame, &nav);
			}
			atc_draw(frame, &a, &g, &f, menu);
			panel_update(frame, &f, &nav, 120);
		}
		engine_hear(&engine, &f);
		engine_make(&sound, &engine, heard, sizeof heard);
		for (k = 0; k < (int)sizeof heard; k++)
			add((uint8_t)heard[k]);
		add((uint32_t)f.pos.x);
		add((uint32_t)f.pos.y);
		add((uint32_t)f.pos.z);
		for (k = 0; k <= TRAFFIC; k++)
			add((uint32_t)traffic.eta[k]);
		for (k = 0; a.text[k]; k++)
			add((uint8_t)a.text[k]);
		if (frames % 64 == 0)
			for (k = 0; k < SCREEN_W * SCREEN_H; k++)
				add(frame[k]);
		if (frames % 1000 == 0) {
			printf("%ld %08lx\n", frames, (unsigned long)sum);
			fflush(stdout);
		}
		dead += f.crashed;
	}
}

int main(int argc, char **argv)
{
	const char *error = "";
	const scene_t *s;
	const airport_t *there = NULL;
	uint32_t i;
	int is_wild;

	if (argc < 4) {
		printf("usage: flights SCENERY SEED FRAMES [AIRPORT]\n");
		return 20;
	}
	catch_traps();
	seed = (uint32_t)atol(argv[2]) * 7919;
	is_wild = atol(argv[2]) % 3 == 0;
	palette_init();
	traffic_open(&traffic);
	s = world_open(argv[1], &error);
	if (!s || !render_open(s, traffic_mover, TRAFFIC)) {
		printf("flights: %s\n", s ? "not enough memory" : error);
		return 20;
	}
	for (i = 0; argc > 4 && i < s->airports; i++)
		if (!strncmp(s->airport[i].ident, argv[4], 4))
			there = &s->airport[i];
	if (argc > 4 && (!there || !there->channels)) {
		printf("flights: no radio at %s\n", argv[4]);
		return 20;
	}
	while (frames < atol(argv[3]))
		one_flight(s, there, is_wild, atol(argv[3]));
	printf("end: %ld flights, %ld frames\n", flights, frames);
	render_close();
	world_close();
	return 0;
}
