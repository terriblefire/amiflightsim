/* The reference for src/amiga/points.s, which must give exactly the same results. */
#include "render/points.h"

void transform_points(const vtx16 *v, const matrix_t *m, rvert *out, const cvec *t, rside *side, int32_t shift,
                      uint32_t count)
{
	for (; count; count--, v++, out++, side++) {
		cvec c;
		unsigned code;

		c.x = ((m->m[0][0] * v->x + m->m[0][1] * v->y + m->m[0][2] * v->z) >> shift) + t->x;
		c.y = ((m->m[1][0] * v->x + m->m[1][1] * v->y + m->m[1][2] * v->z) >> shift) + t->y;
		c.z = ((m->m[2][0] * v->x + m->m[2][1] * v->y + m->m[2][2] * v->z) >> shift) + t->z;
		side->x = c.x;
		side->y = c.y;
		out->z = c.z;
		code = clip_outcode(&c);
		out->s.x = (int16_t)(UNPROJECTED | (int)code);
		out->s.y = 0;
		if (!code)
			project(&out->s, &c);
	}
}
