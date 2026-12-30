/* Vertices on their way to the screen, and the loop that transforms them: C on the Mac,
 * assembly on the Amiga. */
#ifndef RENDER_POINTS_H
#define RENDER_POINTS_H

#include "render/fill.h"
#include "render/render.h"

/* In two parts, so that the cache holds more of what every face needs. 8 bytes, as the
 * processor finds one of those by its number at no cost. */
typedef struct {
	int32_t z;                      /* camera space */
	spt s;                          /* on the screen; or, for one that is out of view, s.x is
	                                 * UNPROJECTED | the planes it is outside of */
} rvert;

typedef struct { int32_t x, y; } rside;         /* camera space: for those that need clipping */

#define UNPROJECTED  (-0x8000)
#define CODE(v)      ((v)->s.x < 0 ? (v)->s.x & 31 : 0)

_Static_assert(sizeof(rvert) == 8, "points.s knows the layout of rvert");

/* For count (1 or more) vertices: camera space = (m * v >> shift) + t, and s as above. */
void transform_points(const vtx16 *v REG("a0"), const matrix_t *m REG("a1"), rvert *out REG("a2"),
                      const cvec *t REG("a3"), rside *side REG("a4"), int32_t shift REG("d0"), uint32_t count REG("d1"));

static inline int32_t clamp(int32_t v, int32_t max)
{
	return v < 0 ? 0 : v > max ? max : v;
}

/* Only for points inside the view: the clamp takes off no more than rounding. */
static inline void project(spt *out, const cvec *v)
{
	int32_t x = v->x, y = v->y, z = v->z;

	if (z < NEAR_Z)
		z = NEAR_Z;
	if (z >= 0x8000) {
		int shift = 17 - __builtin_clz((unsigned)z);

		z >>= shift;
		x >>= shift;
		y >>= shift;
	}
	out->x = (int16_t)clamp(SCREEN_W / 2 * 16 + fx_div16(x * (16 << FOCAL_BITS), (int16_t)z), SCREEN_W * 16);
	out->y = (int16_t)clamp(VIEW_H / 2 * 16 - fx_div16(y * (16 << FOCAL_BITS), (int16_t)z), VIEW_H * 16);
}

#endif
