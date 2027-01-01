/* AmiFS on the Amiga.
 *   amifs            fly, over the parts of a country in the drawer scenery, or else the test scene:
 *                    cursor keys or joystick = stick, A/Z power, comma/point pedals,
 *                    F/R flaps down/up, T/G trim nose down/up, B brakes,
 *                    M the GPS and radios (its keys are written on it), [ and ] VOR course,
 *                    Return back to the runway, Esc the main menu: new flights, save, load, quit
 *   amifs BENCH [N]  show every test view N times (5) and write the timings to amifs.log
 *   amifs TEST FILE [DRAWER]  write the test views to a file, without opening a screen
 *   amifs SHOW N     show test view N for ten seconds
 * From its icon it flies too, and what goes wrong comes in a requester.
 */
#include <exec/execbase.h>
#include <dos/var.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amiga/amiga.h"
#include "amiga/c2p.h"
#include "core/palette.h"
#include "core/testframes.h"
#include "core/testscene.h"
#include "core/world.h"
#include "render/atcview.h"
#include "render/gpsview.h"
#include "render/menuview.h"
#include "render/panel.h"
#include "render/render.h"

/* libnix starts us with at least this much (see AMI_LDFLAGS): the usual 4096 are not enough. */
unsigned long __stack = 256 * 1024;
/* From an icon it takes us to the icon's drawer, and what we print goes here. */
const char *__stdiowin = "NIL:";

#define BENCH_ROUNDS 5
#define SCENERY      "scenery"
#define PLANS_FILE   SCENERY "/uk.plans"

static UBYTE *frame;
static const views_t *views;            /* of what is loaded */

typedef struct {
	ULONG frames, prepare, draw, panel, show;      /* E-clock ticks */
	ULONG objects, vertices, faces, clipped, pixels;
} totals_t;

/* radio: what is said, drawn over the view; or NULL */
static void one_frame(const flight_t *f, const nav_reading *nav, const atc_t *radio, const gps_t *g, int menu,
                      ULONG fps10, totals_t *t)
{
	ULONG t0 = timer_ticks(), t1, t2, t3;

	r_time = timer_ms();
	render_prepare(&f->cam, input_glance());
	t1 = timer_ticks();
	render_draw(frame);
	t2 = timer_ticks();
	panel_radio(frame, nav);
	if (radio) {
		atc_draw(frame, radio, g, f, menu);
		gps_message(frame, g);
	}
	panel_update(frame, f, nav, fps10);
	t3 = timer_ticks();
	video_show(frame);
	t->show += timer_ticks() - t3;
	t->prepare += t1 - t0;
	t->draw += t2 - t1;
	t->panel += t3 - t2;
	t->frames++;
	t->objects += r_stats.objects;
	t->vertices += r_stats.vertices;
	t->faces += r_stats.faces;
	t->clipped += r_stats.clipped;
	t->pixels += r_stats.pixels;
}

static void report(FILE *out, const totals_t *t)
{
	unsigned long n = t->frames, prepare, draw, panel, show, sum;

	if (!n)
		return;
	prepare = timer_ticks_to_us(t->prepare / n);
	draw = timer_ticks_to_us(t->draw / n);
	panel = timer_ticks_to_us(t->panel / n);
	show = timer_ticks_to_us(t->show / n);
	sum = prepare + draw + panel + show;
	fprintf(out, "%lu frames; per frame: transform and sort %lu us, fill %lu us, panel %lu us, "
	        "display %lu us, "
	        "all %lu us (%lu fps)\n", n, prepare, draw, panel, show, sum, sum ? 1000000UL / sum : 0);
	fprintf(out, "per frame: %lu tiles, %lu vertices, %lu faces (%lu clipped), %lu pixels\n",
	        t->objects / n, t->vertices / n, t->faces / n, t->clipped / n, t->pixels / n);
}

static const char *cpu_name(void)
{
	UWORD f = SysBase->AttnFlags;

	return f & 0x80 ? "68060" : f & AFF_68040 ? "68040" : f & AFF_68030 ? "68030" : "68020";
}

static void bench(int rounds, const scene_t *scene)
{
	nav_reading nav;
	totals_t t = { 0 };
	flight_t f;
	FILE *log;
	int round, n;

	panel_background(frame);
	for (round = 0; round < rounds; round++)
		for (n = 0; n < views->count; n++) {
			testframe_flight(&f, &nav, views, n, scene);
			one_frame(&f, &nav, NULL, NULL, 0, 0, &t);
		}
	log = fopen("amifs.log", "w");
	if (log) {
		const struct Task *us = FindTask(NULL);

		fprintf(log, "AmiFS, %s build on a %s, %s\n", BUILD_CPU, cpu_name(),
		        views == &world_views ? "scenery pack" : "test scene");
		report(log, &t);
		fprintf(log, "stack: %ld\n", (long)((UBYTE *)us->tc_SPUpper - (UBYTE *)us->tc_SPLower));
		fclose(log);
	}
}

/* REPORT: the state of the flight in a global variable, for tools/drive.py. */
static void tell_state(const flight_t *f, const gps_t *g, const nav_reading *nav, const atc_t *a, const traffic_t *t)
{
	static char s[900];

	snprintf(s, sizeof s, "x=%ld y=%ld feet=%ld knots=%ld climb=%ld heading=%lu pitch=%ld roll=%ld power=%ld trim=%ld "
	         "ground=%d crashed=%d page=%d kind=%d to=%s course=%lu needle=%d glide=%d hasglide=%d miles10=%ld leg=%d gs=%ld track=%lu wind=%ld/%ld/%ld loss=%ld shear=%d com=%ld atc=%d/%d told=%d/%d readback=%d want=%ld runway=%s number=%d others=%d/%d/%d etas=%ld/%ld/%ld said=%s",
	         (long)f->pos.x >> 8, (long)f->pos.y >> 8, (long)flight_feet(f), (long)flight_knots(f), (long)flight_climb(f),
	         (unsigned long)f->cam.heading * 360 >> 16, (long)(int16_t)f->cam.pitch * 360 / 65536,
	         (long)(int16_t)f->cam.roll * 360 / 65536, (long)f->throttle * 100 / 16384, (long)f->trim * 1000 / 16384,
	         f->on_ground, f->crashed, g->page, nav->kind, nav->name, (unsigned long)nav->course * 360 >> 16,
	         nav->needle, nav->glide, nav->has_glide, (long)nav->miles10, g->leg, (long)flight_ground_knots(f),
	         (unsigned long)flight_track(f) * 360 >> 16, (long)f->wind[0] * 2 / 67431, (long)f->wind[1] * 2 / 67431,
	         (long)f->wind[2] * 2 / 67431, (long)f->loss * 100 / 16384, f->shear,
	         (long)g->com, a->kind, a->doing, a->heading, a->feet, a->read_back, (long)nav->feet, t->runway.name, traffic_number(t),
	         t->plane[0].leg, t->plane[1].leg, t->plane[2].leg, (long)t->eta[0], (long)t->eta[1], (long)t->eta[2], a->text);
	SetVar((STRPTR)"amifs", (STRPTR)s, -1, GVF_GLOBAL_ONLY);
}

static flying_t y;                      /* ours */
static const plans_t *plans;            /* or NULL */

/* The flight waits for the main menu. 0 = to quit. */
static int in_menu(menu_t *m, const scene_t *scene)
{
	char path[FILES_PATH];
	menu_does does = MENU_STAY;
	const char *error;

	menu_show(m);
	m->saves = files_list(&m->saved);
	input_forget();
	while (does != MENU_RESUME && does != MENU_QUIT) {
		int key;

		menu_draw(frame, m);
		video_show(frame);
		do {
			WaitTOF();
			input_poll();
			key = input_key();
		} while (!key);
		does = menu_key(m, key);
		if (does == MENU_FLY) {
			flying_planned(&y, scene, &m->plan);
			does = MENU_RESUME;
		} else if (does == MENU_SAVE) {
			files_make_drawer();
			error = flying_save(&y, scene, files_path(m->text, path));
			m->saves = files_list(&m->saved);
			menu_show(m);
			m->message = error ? error : "SAVED";
		} else if (does == MENU_LOAD) {
			error = flying_load(&y, scene, files_path(m->text, path));
			if (error)
				m->message = error;
			else
				does = MENU_RESUME;
		}
	}
	free(m->saved);
	m->saved = NULL;
	input_forget();
	return does != MENU_QUIT;
}

/* aloft: where to begin in the air (metres, feet, degrees), or NULL */
static void fly(const scene_t *scene, int tell, char **aloft)
{
	totals_t t = { 0 };
	camera_t start;
	nav_reading nav;
	int menu = 0;                   /* of things to say, on the screen */
	int i;
	menu_t main_menu;
	int open = 0;                   /* the GPS is on the screen */
	int share;                      /* of the processor, for the sound */
	unsigned long gaps;
	ULONG drawn = 0, told = 0;
	ULONG last = timer_ms(), since = last, shown = 0, fps10 = 0, due = 0;

	views->start(&start);
	flying_begin(&y, scene, &start);
	if (!menu_open(&main_menu, scene, plans, &y))
		return;
	if (aloft) {
		vec3 pos;

		pos.x = atol(aloft[0]) * 256;
		pos.y = atol(aloft[1]) * 256;
		pos.z = atol(aloft[2]) * 78;    /* 1 foot is 78.03 / 256 m */
		flight_aloft(&y.f, &pos, (angle_t)(atol(aloft[3]) * 65536 / 360));
	}
	if (aloft) {
		gps_open(&y.gps, scene, &y.f.pos);
		atc_open(&y.atc, &y.f);
	}
	panel_background(frame);
	for (;;) {
		controls_t c;
		ULONG now = timer_ms();
		int fresh = 0;
		ULONG passed;
		knob k;

		input_poll();
		if (input_pressed(KEY_ESC)) {
			if (!open && !menu) {
				voice_quiet();
				sound_quiet();
				if (!in_menu(&main_menu, scene))
					break;
				panel_background(frame);
				last = since = timer_ms();
				shown = 0;
				continue;
			}
			fresh = 1;
			if (menu)
				menu = 0;
			else
				open = 0;
		}
		if (input_pressed(KEY_SPACE))
			fresh = menu = !menu;
		for (i = 0; i < ATC_ITEMS; i++)
			if (input_pressed(KEY_1 + i) && menu) {
				atc_say(&y.atc, &y.traffic, &y.gps, scene, &y.f, i);
				menu = 0;
				fresh = 1;
			}
		if (input_pressed(KEY_M)) {
			fresh = open = !open;
			y.gps.back.closed = 0;
		}
		while (input_knob(&k)) {
			/* out of sight, only what the line over the view shows */
			if (k == KNOB_PROC || k == KNOB_WIND || k == KNOB_PLAN)
				open = 1;
			if (k == KNOB_MESSAGE) {
				open = gps_messages(&y.gps, open);
				fresh = 1;
				continue;
			}
			if (k == KNOB_ENTER && !open) { /* it is Return */
				flying_again(&y, scene);
			}
			if (y.gps.page == GPS_WIND && k <= KNOB_RADIO) {
				if (open)
					gps_wind(&y.gps, &y.f.weather, k, scene, &y.f.pos);
				fresh = 1;
				continue;
			}
			if (open || k == KNOB_SWAP || k == KNOB_SOURCE || k == KNOB_COURSE || k == KNOB_OBS)
				gps_turn(&y.gps, k, scene, &y.f.pos);
			fresh = 1;
		}
		if (input_pressed(KEY_F) && y.f.flap_lever < 3)
			y.f.flap_lever++;
		if (input_pressed(KEY_R) && y.f.flap_lever > 0)
			y.f.flap_lever--;
		if (input_pressed(KEY_S))
			sound_toggle();
		input_controls(&c);
		due += now - last;
		passed = now - last;
		y.gps.course += (angle_t)(input_course() * (int)(now - last) * (int)DEG(20) / 1000);
		last = now;
		flight_run(&y.f, &c, scene, (int)(due / (1000 / FLIGHT_HZ)));
		due %= 1000 / FLIGHT_HZ;
		gps_update(&y.gps, scene, &y.f);
		traffic_update(&y.traffic, scene, &y.f, passed);
		voice_before(&y.atc);
		atc_update(&y.atc, &y.traffic, &y.gps, scene, &y.f, passed);
		voice_after(&y.atc);
		sound_update(&y.f, y.atc.voiced && y.atc.text[0]);
		gps_read(&nav, &y.gps, scene, &y.f.pos, y.f.cam.heading);
		if (tell && now - told >= 200) {
			told = now;
			tell_state(&y.f, &y.gps, &nav, &y.atc, &y.traffic);
		}
		traffic_show(&y.traffic, &y.f.cam.pos);
		if (!open)
			one_frame(&y.f, &nav, &y.atc, &y.gps, menu, fps10, &t);
		else {                          /* it hides the view, and changes twice a second */
			if (fresh || now - drawn >= 500) {
				gps_draw(frame, &y.gps, scene, &y.f, &nav, y.atc.squawk);
				atc_draw(frame, &y.atc, &y.gps, &y.f, menu);
				drawn = now;
			}
			panel_update(frame, &y.f, &nav, fps10);
			video_show(frame);
		}
		shown++;
		if (now - since >= 1000) {
			fps10 = shown * 10000 / (now - since);
			since = now;
			shown = 0;
		}
	}
	menu_close(&main_menu);
	video_close();
	report(stdout, &t);
	share = sound_share(&gaps);
	printf("sound: %d.%d%% of the processor, %lu gaps\n", share / 10, share % 10, gaps);
	printf("radio: com %ld, vloc %ld, needles %d %.4s, course %lu, ", (long)y.gps.com, (long)y.gps.vloc, nav.kind, nav.name,
	       (unsigned long)nav.course * 360 >> 16);
	printf("ended at heading %lu, pitch %ld, %ld feet, %ld knots, %s\n",
	       (unsigned long)y.f.cam.heading * 360 >> 16, (long)(int16_t)y.f.cam.pitch * 360 / 65536,
	       (long)flight_feet(&y.f), (long)flight_knots(&y.f),
	       y.f.crashed ? "crashed" : y.f.on_ground ? "on the ground" : "flying");
}

/* what went wrong, where whoever started us will see it */
static void complain(int from_icon, const char *error)
{
	struct EasyStruct say = { sizeof say, 0, (STRPTR)"AmiFS", (STRPTR)"%s", (STRPTR)"OK" };

	if (from_icon)
		EasyRequest(NULL, &say, NULL, (ULONG)error);
	else
		printf("amifs: %s\n", error);
}

/* argc is 0 from an icon */
int main(int argc, char **argv)
{
	const scene_t *scene = NULL;
	const char *error = NULL;
	int test = argc >= 3 && !stricmp(argv[1], "TEST");
	int tell = (argc == 2 || argc == 6) && !stricmp(argv[1], "REPORT");
	int show = argc == 3 && !stricmp(argv[1], "SHOW") ? atoi(argv[2]) : -1;

	if (!(SysBase->AttnFlags & AFF_68020)) {
		complain(!argc, "This needs a 68030 or better.");
		return 20;
	}
	palette_init();
	traffic_open(&y.traffic);
	frame = malloc(SCREEN_W * SCREEN_H);
	/* TEST has the test scene unless a pack is named, so that it always means the same */
	scene = world_open(test ? argc > 3 ? argv[3] : "" : SCENERY, &error);
	views = scene ? &world_views : &test_views;
	if (!scene && !*error) {
		error = NULL;
		scene = testscene_open();
	}
	if (error)
		;
	else if (!frame || !scene || !render_open(scene, traffic_mover, TRAFFIC))
		error = "not enough memory";
	else if (test)          /* and then the last of the frames is tried on the converter */
		error = testframes_write(argv[2], frame, views, scene) ? c2p_check(frame) : "cannot write the test frames";
	else if (!timer_open())
		error = "cannot open timer.device";
	else if (!(error = video_open())) {
		if (show >= 0 && show < views->count) {
			testframe_draw(frame, views, show, scene);
			video_show(frame);
			Delay(500);
		} else if (argc >= 2 && !stricmp(argv[1], "BENCH"))
			bench(argc > 2 ? atoi(argv[2]) : BENCH_ROUNDS, scene);
		else {
			const char *missing;    /* the menu says so, when it is needed */

			plans = plans_open(PLANS_FILE, &missing);
			voice_open();
			sound_open();
			fly(scene, tell, tell && argc == 6 ? argv + 2 : NULL);
			sound_close();
			voice_close();
			plans_close();
		}
	}
	video_close();
	timer_close();
	render_close();
	world_close();
	testscene_close();
	free(frame);
	if (error)
		complain(!argc, error);
	return error ? 20 : 0;
}
