/* Sky and distant ground: the window cut into bands parallel to the horizon. */
#include "core/palette.h"
#include "render/render.h"

/* Each cut adds at most one corner to the 4 of the window. */
#define BANDS       8
#define MAX_CORNERS (4 + BANDS + 2)

/* lower edge of each band above the first: height over the horizon, Q14 of the focal length */
static const int16_t edge[BANDS - 1] = { 0, 330, 820, 1640, 3280, 6550, 13100 };
static const uint8_t band_color[BANDS] = {
	COLOR(RAMP_WATER, 11), COLOR(RAMP_SKY, 15), COLOR(RAMP_SKY, 13), COLOR(RAMP_SKY, 11),
	COLOR(RAMP_SKY, 9), COLOR(RAMP_SKY, 7), COLOR(RAMP_SKY, 5), COLOR(RAMP_SKY, 3),
};

static void band(uint8_t *frame, const spt *p, int n, uint8_t color)
{
	if (n >= 3)
		fill_poly(frame, p, n, color);
}

void draw_sky(uint8_t *frame, const matrix_t *m)
{
	spt poly[MAX_CORNERS] = {
		{ 0, 0 }, { 0, VIEW_H * 16 }, { SCREEN_W * 16, VIEW_H * 16 }, { SCREEN_W * 16, 0 }
	};
	int n = 4, i, k;

	for (k = 0; k < BANDS - 1 && n >= 3; k++) {
		spt below[MAX_CORNERS], above[MAX_CORNERS];
		int nb = 0, na = 0;
		int32_t limit = (int32_t)edge[k] << (FOCAL_BITS + 4);
		int32_t h[MAX_CORNERS];

		for (i = 0; i < n; i++)
			h[i] = m->m[0][2] * (poly[i].x - SCREEN_W / 2 * 16)
			     + m->m[1][2] * (VIEW_H / 2 * 16 - poly[i].y)
			     + m->m[2][2] * (16 << FOCAL_BITS) - limit;
		for (i = 0; i < n; i++) {
			int j = i + 1 == n ? 0 : i + 1;

			if (h[i] >= 0)
				above[na++] = poly[i];
			else
				below[nb++] = poly[i];
			if ((h[i] >= 0) != (h[j] >= 0)) {
				int in = h[i] >= 0 ? i : j, out = in == i ? j : i;
				int32_t t = fx_ratio15(h[in], h[in] - h[out]);
				spt c;

				c.x = (int16_t)fx_lerp15(poly[in].x, poly[out].x, t);
				c.y = (int16_t)fx_lerp15(poly[in].y, poly[out].y, t);
				above[na++] = c;
				below[nb++] = c;
			}
		}
		band(frame, below, nb, band_color[k]);
		for (i = 0; i < na; i++)
			poly[i] = above[i];
		n = na;
	}
	band(frame, poly, n, band_color[k]);
}
