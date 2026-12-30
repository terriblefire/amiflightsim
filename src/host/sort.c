/* The reference for src/amiga/sort.s, which must do exactly the same. */
#include "render/poly.h"

static unsigned depth_key(uint32_t z)
{
	int e = 31 - __builtin_clz((unsigned)z);        /* z >= NEAR_Z, so e >= KEY_BITS */

	return ((unsigned)e << KEY_BITS) | ((z >> (e - KEY_BITS)) & ((1u << KEY_BITS) - 1));
}

char *sort_faces(shown *s, char *room)
{
	const mesh_t *mesh = s->mesh;
	const face_t *f = mesh->face + mesh->faces;
	const rvert *vert = s->vert;

	while (f-- > mesh->face) {
		const uint16_t *ix = mesh->index + f->first;
		int all = -1, some = 0, n = f->count, i;
		unsigned key;
		int32_t far_z = 0;
		poly *p = (poly *)room;

		for (i = 0; i < n; i++) {
			const rvert *v = &vert[*ix++];

			all &= v->s.x;
			some |= v->s.x;
			p->at[i] = v->s;
			if (v->z > far_z)
				far_z = v->z;
		}
		if (all < 0 && (all & 31))
			continue;               /* all of it is outside one plane */
		if (some < 0 && !(n = face_corners(p->at, s, f)))
			continue;
		if (n > 1 && screen_area(p->at, n) >= 0)
			continue;
		if (f->color & FACE_SKIRT)
			far_z += SKIRT_BACK;
		key = depth_key((uint32_t)far_z);
		p->face = f;
		p->in = s;
		p->count = (uint16_t)n;
		p->color = f->color;
		p->next = r_bucket[key];
		r_bucket[key] = p;
		room += POLY_SIZE(n);
	}
	return room;
}
