/* The Mac build: renders the test views, of the test scene or of a scenery pack.
 *   amifs-host frames FILE [WORLD]   all of them, raw, to compare with the Amiga's
 *   amifs-host png DIR [WORLD]       all of them, as pictures
 *   amifs-host sheet RAW PNG         a contact sheet of a raw file (from any machine)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/palette.h"
#include "core/testframes.h"
#include "core/testscene.h"
#include "core/world.h"
#include "host/png.h"
#include "core/traffic.h"
#include "render/render.h"

#define ACROSS 6
#define FRAME  (SCREEN_W * SCREEN_H)

static uint8_t frame[FRAME];

static int sheet(const char *raw, const char *png)
{
	FILE *in = fopen(raw, "rb");
	int count, down, n, y, ok = 1;
	uint8_t *all;

	if (!in)
		return 0;
	fseek(in, 0, SEEK_END);
	count = (int)(ftell(in) / FRAME);
	rewind(in);
	down = (count + ACROSS - 1) / ACROSS;
	all = calloc((size_t)(ACROSS * down), FRAME);
	if (!all)
		return 0;
	for (n = 0; ok && n < count; n++) {
		uint8_t *d = all + n / ACROSS * ACROSS * FRAME + n % ACROSS * SCREEN_W;

		ok = fread(frame, FRAME, 1, in) == 1;
		for (y = 0; y < SCREEN_H; y++)
			memcpy(d + y * ACROSS * SCREEN_W, frame + y * SCREEN_W, SCREEN_W);
	}
	fclose(in);
	ok = ok && png_write(png, all, ACROSS * SCREEN_W, down * SCREEN_H, palette_rgb);
	free(all);
	return ok;
}

static int pictures(const char *dir, const views_t *views, const scene_t *scene)
{
	int n, ok = 1;

	for (n = 0; ok && n < views->count; n++) {
		char path[1024];

		testframe_draw(frame, views, n, scene);
		printf("view %2d: %lu tiles, %lu vertices, %lu faces (%lu clipped), %lu pixels\n", n,
		       (unsigned long)r_stats.objects, (unsigned long)r_stats.vertices,
		       (unsigned long)r_stats.faces, (unsigned long)r_stats.clipped,
		       (unsigned long)r_stats.pixels);
		snprintf(path, sizeof path, "%s/view%02d.png", dir, n);
		ok = png_write(path, frame, SCREEN_W, SCREEN_H, palette_rgb);
	}
	return ok;
}

int main(int argc, char **argv)
{
	int frames = argc >= 3 && !strcmp(argv[1], "frames");
	int png = argc >= 3 && !strcmp(argv[1], "png");
	int ok = 0;

	traffic_open(&(traffic_t){ 0 });
	palette_init();
	if (argc == 4 && !strcmp(argv[1], "sheet"))
		ok = sheet(argv[2], argv[3]);
	else if (frames || png) {
		const views_t *views = argc > 3 ? &world_views : &test_views;
		const char *error = "out of memory";
		const scene_t *scene = argc > 3 ? world_open(argv[3], &error) : testscene_open();

		if (!scene)
			fprintf(stderr, "amifs-host: %s\n", *error ? error : "no scenery there");
		else if (render_open(scene, traffic_mover, TRAFFIC)) {
			ok = png ? pictures(argv[2], views, scene) : testframes_write(argv[2], frame, views, scene);
			render_close();
		}
		world_close();
		testscene_close();
	}
	if (!ok)
		fprintf(stderr, "amifs-host: failed (frames FILE [DRAWER] | png DIR [DRAWER] | sheet RAW PNG)\n");
	return ok ? 0 : 1;
}
