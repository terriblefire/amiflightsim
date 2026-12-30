/* Polygons ready to be filled, and the loop that makes and sorts them: C on the Mac,
 * assembly on the Amiga. */
#ifndef RENDER_POLY_H
#define RENDER_POLY_H

#include <stddef.h>

#include "render/points.h"

/* An object in view, at the level of detail chosen for it. */
typedef struct {
	const mesh_t *mesh;
	const vec3 *place;              /* its origin in the world */
	const matrix_t *turn;
	rvert *vert;
	rside *side;
	cvec origin;                    /* in camera space */
	int decals_ready;               /* their vertices are transformed too */
} shown;

/* A polygon to fill, or a light: all that it takes is together here, so that filling does
 * not go back to the mesh and the vertices, which the processor's cache no longer has. */
typedef struct poly {
	struct poly *next;
	const face_t *face;
	shown *in;
	uint16_t count, color;
	spt at[];
} poly;

/* Bytes of one with n corners; the next is right after it. */
#define POLY_SIZE(n)  ((offsetof(poly, at) + (size_t)(n) * sizeof(spt) + 7) & ~(size_t)7)

#ifdef __m68k__
_Static_assert(offsetof(shown, vert) == 12 && offsetof(poly, at) == 16 && offsetof(mesh_t, index) == 32,
               "sort.s knows the layout of these");
#endif

/* Depth buckets: the exponent of z and its top KEY_BITS bits, so near faces are
 * told apart by centimetres and far ones by hundreds of metres. */
#define KEY_BITS 6
#define BUCKETS  (32 << KEY_BITS)

extern poly *r_bucket[BUCKETS];         /* of equal depth, the first to draw first */

/* The corners of a face on the screen, clipped to the window if need be, and how many: 0 if
 * nothing is left. to: count + CLIP_PLANES of them. */
int face_corners(spt *to, const shown *s, const face_t *f);

/* Drawing order only: this puts a skirt behind everything it could wrongly cover. */
#define SKIRT_BACK FIX8(2000)

/* Put the faces of an object in the buckets, but for those out of view or seen from behind.
 * Backwards, because a bucket is last in, first out: faces of equal depth are then drawn in
 * scene order. The depth is the farthest corner's, so ground goes down before what stands
 * on it. room: for all of them, however they are clipped; returns the end of what it took. */
char *sort_faces(shown *s REG("a0"), char *room REG("a1"));

#endif
