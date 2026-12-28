/* Lights: a pixel or a few each. */
#include <stdlib.h>

#include "core/palette.h"
#include "render/render.h"

#define BIG_Z      FIX8(200)            /* nearer than this they are two pixels wide */
#define PAPI_STEP  9                    /* metres between the four */
#define PAPI_LEAST 3                    /* pixels between them, however far: or they would merge */

static void dot(uint8_t *frame, int x, int y, int size, uint8_t color)
{
	int i, j;

	for (j = y; j < y + size; j++)
		for (i = x; i < x + size; i++)
			if (i >= 0 && i < SCREEN_W && j >= 0 && j < VIEW_H) {
				frame[j * SCREEN_W + i] = color;
				r_stats.pixels++;
			}
}

void draw_light(uint8_t *frame, const spt *p, int32_t z, const face_t *f, const vec3 *at, const vec3 *eye)
{
	/* the units turn from red to white 10 and 30 minutes of arc either side of the slope;
	 * the one farthest from the runway (the left one) first */
	static const int16_t unit[4] = { -143, -48, 48, 143 };
	int x = p->x >> 4, y = p->y >> 4, i, step;
	int32_t dx = eye->x - at->x, dy = eye->y - at->y, away;

	if (f->color & FACE_ONE_WAY) {
		int16_t s = fx_sin((angle_t)f->decal), c = fx_cos((angle_t)f->decal);
		int32_t ahead = fx_mul14(dx, s) + fx_mul14(dy, c);

		/* a PAPI's beam is narrower */
		if (ahead <= 0 || ((f->color & FACE_PAPI) && labs(fx_mul14(dx, c) - fx_mul14(dy, s)) > ahead / 2))
			return;
	}
	r_stats.faces++;
	if (!(f->color & FACE_PAPI)) {
		dot(frame, x, y, z < BIG_Z ? 2 : 1, (uint8_t)f->color);
		return;
	}
	dx >>= 8;
	dy >>= 8;
	away = (int32_t)fx_isqrt((uint32_t)(dx * dx + dy * dy));
	step = (PAPI_STEP << (8 + FOCAL_BITS)) / z;
	if (step < PAPI_LEAST)
		step = PAPI_LEAST;
	for (i = 0; i < 4; i++)
		dot(frame, x + (2 * i - 3) * step / 2, y, 2,
		    (eye->z - at->z) * 64 >= away * (f->rise + unit[i]) ? COLOR(RAMP_GREY, 15) : COLOR(RAMP_SIGNAL, 0));
}
