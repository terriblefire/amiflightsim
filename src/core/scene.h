/* What the renderer draws: objects, each a mesh of flat-coloured convex faces at one or
 * more levels of detail. */
#ifndef CORE_SCENE_H
#define CORE_SCENE_H

#include "core/fixed.h"

/* World axes: x east, y north, z up. */
typedef struct { fix8 x, y, z; } vec3;
typedef struct { int16_t x, y, z; } vtx16;

/* Corners run anticlockwise seen from the front. Decals are faces lying in the plane of
 * their host; they are drawn straight after it, so they need no depth of their own. */
typedef struct {
	uint32_t first;                 /* into mesh.index */
	uint16_t count;
	uint16_t color;
	uint32_t decal;                 /* first decal, into mesh.face; of a light, see below */
	uint16_t decals;
	uint16_t rise;                  /* the same 16 bytes everywhere, and in world files */
} face_t;

/* Added to a colour: a skirt, hung from a tile's edge to hide the gap to a neighbour at
 * another level of detail. It is drawn before anything else near it. */
#define FACE_SKIRT 0x100

/* A face with a single corner is a light. One way: it is only seen from in front, `decal`
 * being the heading it shines to. PAPI: four in a row that show white or red by how high
 * they are seen from, about the glide slope whose tangent (Q14) is `rise`. */
#define FACE_ONE_WAY 0x200
#define FACE_PAPI    0x400

typedef struct {
	int32_t scale;                  /* vertices are in units of 2^-scale metres */
	uint32_t verts, faces;          /* faces: the hosts only; decals follow them */
	uint32_t decals, indices;
	uint32_t ground_verts;          /* the first so many are all that the hosts use */
	vtx16 *vert;
	face_t *face;
	uint16_t *index;
} mesh_t;

void mesh_finish(mesh_t *m);            /* works out ground_verts */

#define LODS 4

typedef struct {
	vec3 origin;
	fix8 radius;                    /* of a sphere round the origin that holds it all */
	int32_t detail;                 /* the scene's ranges are 2^detail times shorter for it */
	mesh_t lod[LODS];               /* finest first */
} object_t;

typedef struct {
	uint32_t objects;
	object_t *object;
	fix8 range[LODS];               /* how far away each level is used */
} scene_t;

typedef struct {
	vec3 pos;
	angle_t heading;                /* clockwise from north */
	angle_t pitch;                  /* nose up */
	angle_t roll;                   /* right wing down */
} camera_t;

#endif
