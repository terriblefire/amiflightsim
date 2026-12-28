/* The reference for src/amiga/points.s, which must give exactly the same results. */
#include "render/points.h"

void transform_points(const vtx16 *v, const matrix_t *m, rvert *out, const cvec *t, int32_t shift,
                      uint32_t count)
{
	for (; count; count--, v++, out++) {
		out->c.x = ((m->m[0][0] * v->x + m->m[0][1] * v->y + m->m[0][2] * v->z) >> shift) + t->x;
		out->c.y = ((m->m[1][0] * v->x + m->m[1][1] * v->y + m->m[1][2] * v->z) >> shift) + t->y;
		out->c.z = ((m->m[2][0] * v->x + m->m[2][1] * v->y + m->m[2][2] * v->z) >> shift) + t->z;
		out->s.x = (int16_t)(UNPROJECTED | (int)clip_outcode(&out->c));
		out->s.y = 0;
	}
}
