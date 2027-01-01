#include <stdlib.h>
#include <string.h>

#include "core/ground.h"
#include "core/palette.h"
#include "core/world.h"

/* Is x, y (mesh units) in the face, seen from above? */
static int inside(const mesh_t *m, const face_t *f, int32_t x, int32_t y)
{
	const uint16_t *ix = m->index + f->first;
	const vtx16 *a = &m->vert[ix[f->count - 1]];
	int n;

	for (n = f->count; n; n--) {
		const vtx16 *b = &m->vert[*ix++];

		if ((b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x) < 0)
			return 0;
		a = b;
	}
	return 1;
}

static int32_t slope(int32_t n, int32_t nz)
{
	while (labs(n) >= 0x10000 || nz >= 0x10000) {
		n /= 2;
		nz /= 2;
	}
	return nz ? -n * 16384 / nz : 0;
}

static void plane(const object_t *o, const mesh_t *m, const face_t *f, ground_t *g)
{
	const uint16_t *ix = m->index + f->first;
	const vtx16 *a = &m->vert[ix[0]];
	const vtx16 *b = &m->vert[ix[f->count / 3]], *c = &m->vert[ix[f->count * 2 / 3]];
	int32_t ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z;
	int32_t vx = c->x - a->x, vy = c->y - a->y, vz = c->z - a->z;
	int32_t nz = ux * vy - uy * vx;
	int unit = 256 >> m->scale;

	g->x = o->origin.x + a->x * unit;
	g->y = o->origin.y + a->y * unit;
	g->z = o->origin.z + a->z * unit;
	g->slope_x = slope(uy * vz - uz * vy, nz);
	g->slope_y = slope(uz * vx - ux * vz, nz);
	g->water = (f->color & 0xf0) == COLOR(RAMP_WATER, 0);
}

/* on this object? */
static int find_on(const object_t *o, const mesh_t *m, fix8 x, fix8 y, ground_t *g)
{
	static const object_t *last_o;          /* the aircraft is mostly where it just was */
	static uint32_t last;
	const int unit = 256 >> m->scale;
	const int32_t mx = (x - o->origin.x) / unit, my = (y - o->origin.y) / unit;
	uint32_t n;

	for (n = o == last_o && last < m->faces ? 0 : 1; n <= m->faces; n++) {
		const uint32_t k = n ? n - 1 : last;
		const face_t *f = &m->face[k];

		if (f->count > 2 && !(f->color & FACE_SKIRT) && inside(m, f, mx, my)) {
			last_o = o;
			last = k;
			plane(o, m, f, g);
			return 1;
		}
	}
	return 0;
}

int ground_find(const scene_t *s, fix8 x, fix8 y, ground_t *g)
{
	uint32_t i;

	if (world_loaded()) {
		const object_t *o = world_tile(x, y);
		const mesh_t *m = o ? world_finest(o) : NULL;

		if (m && find_on(o, m, x, y, g))
			return 1;
	} else
		for (i = 0; i < s->objects; i++) {
			const object_t *o = &s->object[i];

			if (labs(x - o->origin.x) <= FIX8(4000) && labs(y - o->origin.y) <= FIX8(4000) && find_on(o, &o->lod[0], x, y, g))
				return 1;
		}
	memset(g, 0, sizeof *g);
	g->water = 1;
	return 0;
}

fix8 ground_height(const ground_t *g, fix8 x, fix8 y)
{
	return g->z + fx_mul14(x - g->x, g->slope_x) + fx_mul14(y - g->y, g->slope_y);
}
