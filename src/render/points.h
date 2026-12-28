/* Vertices on their way to the screen, and the loop that transforms them: C on the Mac,
 * assembly on the Amiga. */
#ifndef RENDER_POINTS_H
#define RENDER_POINTS_H

#include "render/fill.h"
#include "render/render.h"

/* 16 bytes, so that finding one by number takes no multiply. */
typedef struct {
	cvec c;                         /* camera space */
	spt s;                          /* on the screen, once projected. Until then s.x is
	                                 * UNPROJECTED | the view planes it is outside of */
} rvert;

#define UNPROJECTED  (-0x8000)
#define CODE(v)      ((v)->s.x & 31)    /* only while it is not projected */

_Static_assert(sizeof(rvert) == 16, "points.s knows the layout of rvert");

/* For count (1 or more) vertices: c = (m * v >> shift) + t, s = { UNPROJECTED |
 * clip_outcode(c), 0 }. */
void transform_points(const vtx16 *v REG("a0"), const matrix_t *m REG("a1"), rvert *out REG("a2"),
                      const cvec *t REG("a3"), int32_t shift REG("d0"), uint32_t count REG("d1"));

#endif
