#include "core/scene.h"

void mesh_finish(mesh_t *m)
{
	uint32_t i, k;

	m->ground_verts = 0;
	for (i = 0; i < m->faces; i++)
		for (k = 0; k < m->face[i].count; k++) {
			uint32_t v = m->index[m->face[i].first + k];

			if (v >= m->ground_verts)
				m->ground_verts = v + 1;
		}
}
