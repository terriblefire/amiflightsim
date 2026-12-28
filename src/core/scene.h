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

/* A radio beacon, as in world files. */
enum { NAV_NDB = 1, NAV_VOR, NAV_ILS };

typedef struct {
	int32_t kind;
	int32_t frequency;              /* 10 kHz; of an NDB, kHz */
	vec3 pos;                       /* of an ILS, its localizer */
	int32_t course;                 /* of an ILS: the landing heading, an angle */
	int32_t glide;                  /* and the tangent of its glide slope, Q14; 0 = has none */
	int32_t range;                  /* metres */
	vec3 glide_pos;
	int32_t has_dme;
	vec3 dme_pos;
	char ident[4], runway[4];       /* filled up with zeros */
	char airport[4];                /* of an ILS */
} station_t;

/* What the moving map knows. An airport has its own stretch of the lists that follow. */
typedef struct {
	char ident[4], name[24];
	vec3 pos;
	int32_t strip, strips, channel, channels;
} airport_t;

typedef struct { fix8 x0, y0, x1, y1; } strip_t;                /* a runway */
typedef struct { int32_t khz; char name[12]; } channel_t;       /* to talk to */

/* An instrument approach to a runway with an ILS: the points it goes through. You join at one
 * of the first three; the runway is where you must see it or go round, by the last two. */
enum { APP_LEFT, APP_RIGHT, APP_TURN, APP_FINAL, APP_RUNWAY, APP_AWAY, APP_HOLD, APP_POINTS };

typedef struct {
	char name[8];
	vec3 pos;                       /* z = height to be at */
} waypoint_t;

typedef struct {
	char airport[4], runway[4];
	int32_t frequency;              /* of its ILS, 10 kHz */
	waypoint_t at[APP_POINTS];
} approach_t;

typedef struct {
	uint32_t objects;
	object_t *object;
	uint32_t stations;
	station_t *station;
	uint32_t airports, strips, channels;
	airport_t *airport;
	strip_t *strip;
	channel_t *channel;
	uint32_t approaches;
	approach_t *approach;
	/* a square picture of the land in palette colours, its middle at 0, 0, south first */
	int32_t map_size, map_cell;     /* cells across, metres across a cell */
	uint8_t *map;
	fix8 range[LODS];               /* how far away each level is used */
} scene_t;

typedef struct {
	vec3 pos;
	angle_t heading;                /* clockwise from north */
	angle_t pitch;                  /* nose up */
	angle_t roll;                   /* right wing down */
} camera_t;

#endif
