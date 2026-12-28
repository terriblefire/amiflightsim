/* AmiFS on the Amiga.
 *   amifs            fly, over egpk.world if it is there or else the test scene:
 *                    cursor keys or joystick = stick, A/Z power, comma/point pedals,
 *                    F/R flaps down/up, T/G trim nose down/up, B brakes,
 *                    Return back to the runway, Esc quits
 *   amifs BENCH [N]  show every test view N times (5) and write the timings to amifs.log
 *   amifs TEST FILE [WORLD]  write the test views to a file, without opening a screen
 *   amifs SHOW N     show test view N for ten seconds
 */
#include <exec/execbase.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amiga/amiga.h"
#include "core/palette.h"
#include "core/testframes.h"
#include "core/testscene.h"
#include "core/world.h"
#include "render/panel.h"
#include "render/render.h"

#define BENCH_ROUNDS 5
#define WORLD_FILE   "egpk.world"

static UBYTE *frame;
static const views_t *views;            /* of what is loaded */

typedef struct {
	ULONG frames, prepare, draw, panel, show;      /* E-clock ticks */
	ULONG objects, vertices, faces, clipped, pixels;
} totals_t;

static void one_frame(const flight_t *f, ULONG fps10, totals_t *t)
{
	ULONG t0 = timer_ticks(), t1, t2, t3;

	render_prepare(&f->cam);
	t1 = timer_ticks();
	render_draw(frame);
	t2 = timer_ticks();
	panel_update(frame, f, fps10);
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

static void bench(int rounds)
{
	totals_t t = { 0 };
	flight_t f;
	FILE *log;
	int round, n;

	panel_background(frame);
	for (round = 0; round < rounds; round++)
		for (n = 0; n < views->count; n++) {
			testframe_flight(&f, views, n);
			one_frame(&f, 0, &t);
		}
	log = fopen("amifs.log", "w");
	if (log) {
		fprintf(log, "AmiFS, %s build on a %s, %s\n", BUILD_CPU, cpu_name(),
		        views == &world_views ? "scenery pack" : "test scene");
		report(log, &t);
		fclose(log);
	}
}

static void fly(const scene_t *scene)
{
	totals_t t = { 0 };
	camera_t start;
	flight_t f;
	ULONG last = timer_ms(), since = last, shown = 0, fps10 = 0, due = 0;

	views->start(&start);
	flight_start(&f, &start, scene);
	panel_background(frame);
	for (;;) {
		controls_t c;
		ULONG now = timer_ms();

		input_poll();
		if (input_pressed(KEY_ESC))
			break;
		if (input_pressed(KEY_RETURN))
			flight_start(&f, &start, scene);
		if (input_pressed(KEY_F) && f.flap_lever < 3)
			f.flap_lever++;
		if (input_pressed(KEY_R) && f.flap_lever > 0)
			f.flap_lever--;
		input_controls(&c);
		due += now - last;
		last = now;
		flight_run(&f, &c, scene, (int)(due / (1000 / FLIGHT_HZ)));
		due %= 1000 / FLIGHT_HZ;
		one_frame(&f, fps10, &t);
		shown++;
		if (now - since >= 1000) {
			fps10 = shown * 10000 / (now - since);
			since = now;
			shown = 0;
		}
	}
	video_close();
	report(stdout, &t);
	printf("ended at heading %lu, pitch %ld, %ld feet, %ld knots, %s\n",
	       (unsigned long)f.cam.heading * 360 >> 16, (long)(int16_t)f.cam.pitch * 360 / 65536,
	       (long)flight_feet(&f), (long)flight_knots(&f),
	       f.crashed ? "crashed" : f.on_ground ? "on the ground" : "flying");
}

int main(int argc, char **argv)
{
	const scene_t *scene = NULL;
	const char *error = NULL;
	int test = argc >= 3 && !stricmp(argv[1], "TEST");
	int show = argc == 3 && !stricmp(argv[1], "SHOW") ? atoi(argv[2]) : -1;

	if (!(SysBase->AttnFlags & AFF_68020)) {
		fprintf(stderr, "amifs: needs a 68030 or better\n");
		return 20;
	}
	palette_init();
	frame = malloc(SCREEN_W * SCREEN_H);
	/* TEST has the test scene unless a pack is named, so that it always means the same */
	scene = world_open(test ? argc > 3 ? argv[3] : "" : WORLD_FILE, &error);
	views = scene ? &world_views : &test_views;
	if (!scene && !*error) {
		error = NULL;
		scene = testscene_open();
	}
	if (error)
		;
	else if (!frame || !scene || !render_open(scene))
		error = "not enough memory";
	else if (test)
		error = testframes_write(argv[2], frame, views, scene) ? NULL : "cannot write the test frames";
	else if (!timer_open())
		error = "cannot open timer.device";
	else if (!(error = video_open())) {
		if (show >= 0 && show < views->count) {
			testframe_draw(frame, views, show);
			video_show(frame);
			Delay(500);
		} else if (argc >= 2 && !stricmp(argv[1], "BENCH"))
			bench(argc > 2 ? atoi(argv[2]) : BENCH_ROUNDS);
		else
			fly(scene);
	}
	video_close();
	timer_close();
	render_close();
	world_close();
	testscene_close();
	free(frame);
	if (error)
		printf("amifs: %s\n", error);
	return error ? 20 : 0;
}
