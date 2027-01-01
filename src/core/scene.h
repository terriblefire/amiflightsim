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
 * they are seen from, about the glide slope whose tangent (Q14) is `rise`. Flashing: those
 * with `rise` 0 and 1 take turns. */
#define FACE_ONE_WAY 0x200
#define FACE_PAPI    0x400
#define FACE_FLASH   0x800

typedef struct {
	int32_t scale;                  /* vertices are in units of 2^-scale metres */
	uint32_t verts, faces;          /* faces: the hosts only; decals follow them */
	uint32_t decals, indices;
	uint32_t ground_verts;          /* the first so many are all that the hosts use */
	vtx16 *vert;
	face_t *face;
	uint16_t *index;
	uint32_t at;                    /* where it is in its file; not in memory while vert is NULL */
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
	int32_t basic, from, to;        /* squawk codes: for those who only want to be known; for others. 0 = has none */
} airport_t;

typedef struct { fix8 x0, y0, x1, y1; } strip_t;                /* a runway */
typedef struct { int32_t khz; char name[12]; } channel_t;       /* to talk to */

/* The points of an approach to a runway with an ILS: you join at one of the first three; the
 * runway is where you must see it or go round, by the last two. */
enum { APP_LEFT, APP_RIGHT, APP_TURN, APP_FINAL, APP_RUNWAY, APP_AWAY, APP_HOLD, APP_POINTS };

typedef struct {
	char name[8];
	vec3 pos;                       /* z = height for the rule */
	int32_t rule, knots;            /* ALT_...; the most allowed, 0 = any */
	int32_t path, course;           /* PATH_... to it, and the angle for PATH_COURSE */
	int32_t over;                   /* turn after it, not before */
} waypoint_t;

enum { ALT_NONE, ALT_AT, ALT_ABOVE, ALT_BELOW };
enum { PATH_TRACK, PATH_DIRECT, PATH_COURSE };  /* from the last point, from here, along its course */

/* A way to an airport, down to a runway or out. It begins at one of the first `joins` points; from
 * those before number `turn` it goes on there, and from there through all the rest. */
enum { PROC_ILS, PROC_GPS, PROC_DEPARTURE, PROC_ARRIVAL };

typedef struct {
	char airport[4], runway[4];
	char name[12];
	int32_t kind;
	int32_t frequency;              /* of its ILS, 10 kHz */
	int32_t joins, turn;
	int32_t land;                   /* the point that is the runway, -1 = none; after it, going round */
	int32_t first, points;
	const waypoint_t *at;           /* its own; the file does not have this */
} procedure_t;

/* What flies where: how many of each kind came to an airport, and the routes they took to and
 * from its runways, out of flight recordings. */
typedef struct {
	char airport[4], name[12];
	int32_t look, flights;          /* look: as in aircraft.h */
} fleet_t;

typedef struct {
	char airport[4], runway[4];
	int32_t leaving, flights;       /* flights: that it stands for */
	int32_t way, ways;              /* in the order they are flown */
} route_t;

typedef struct { vec3 pos; int32_t knots; } way_t;

/* Where aircraft wait before a runway: standing just behind the line. */
typedef struct {
	vec3 pos;
	int32_t heading;                /* along the taxiway to the runway */
	int32_t course;                 /* of that runway, either way */
} hold_t;

typedef struct { fix8 x, y; } vec2;

/* A piece of airspace. The kinds in the order they are drawn, as in tools/airspace.py. */
enum { AIR_TMZ, AIR_RMZ, AIR_TMA, AIR_CTA, AIR_CTR, AIR_LFZ, AIR_ATZ, AIR_RESTRICTED, AIR_DANGER, AIR_PROHIBITED, AIR_KINDS };
enum { ABOVE_SEA, ABOVE_GROUND, ABOVE_LEVEL };          /* the last: it is a flight level */

typedef struct {
	char name[28];
	char letter[4];                 /* its class, A to G; empty = has none */
	char control[24];               /* who answers for it; empty = nobody */
	int32_t khz;
	int32_t kind;
	int32_t low, low_above, high, high_above;       /* feet, ABOVE_... */
	int32_t first, corners;
	/* the file does not have the rest */
	const vec2 *at;
	vec2 centre;                    /* of a square round it all, */
	fix8 reach;                     /* and from there to its sides */
} airspace_t;

/* A flight information area: airspace, with who answers there. */
typedef struct {
	airspace_t area;
	int32_t squawk;
	int32_t control;                /* to flights by instruments they are CONTROL, not INFORMATION */
} info_t;

typedef struct { int32_t from, to; } codes_t;           /* squawks */

typedef struct { char name[16]; vec2 end[2]; } airway_t;        /* a piece of one, or of several */

/* A place to find by eye, which an aerodrome sends visitors to. As in tools/visual.py, like lane_t. */
typedef struct {
	char name[40];
	char airport[3][4];             /* whose it is; empty = no more */
	vec2 at;
} visual_t;

/* A way in and out by eye, from the edge of a control zone to the airport. */
typedef struct {
	char airport[4], name[12];
	int32_t width;                  /* metres, all of it */
	int32_t ceiling;                /* feet: the AIP's limit in poor visibility, NOT what is cleared */
	int32_t cleared;                /* feet: the most that usually is; 0 = not known */
	int32_t left;                   /* keep the centre line on the left, not the right */
	int32_t first, corners;
	const vec2 *at;                 /* inwards; the file does not have this */
} lane_t;

/* A picture of land in palette colours, south first. */
typedef struct {
	int32_t wide, high;             /* cells */
	int32_t cell;                   /* metres across one */
	int32_t west, south;            /* metres: the picture's corner */
	uint8_t *at;
} picture_t;

typedef struct {
	uint32_t objects;
	object_t *object;
	/* What can be seen from where we are, in the same order, and then the open sea; NULL = everything is
	 * always there. See world_near(). */
	object_t **near;
	uint32_t nears;
	uint32_t most_corners;          /* of any face; 0 = not known */
	uint32_t stations;
	station_t *station;
	uint32_t airports, strips, channels;
	airport_t *airport;
	strip_t *strip;
	channel_t *channel;
	uint32_t procedures, waypoints; /* the procedures by airport, and then by kind */
	procedure_t *procedure;
	waypoint_t *waypoint;
	int32_t hours;                  /* in which the fleets came */
	uint32_t fleets, routes, ways;
	fleet_t *fleet;
	route_t *route;
	way_t *way;
	uint32_t holds;
	hold_t *hold;
	uint32_t airspaces, corners, airways;
	airspace_t *airspace;
	vec2 *corner;
	airway_t *airway;
	uint32_t infos, info_corners, codes;
	info_t *info;
	vec2 *info_corner;
	codes_t *code;                  /* for flights by instruments */
	uint32_t visuals, lanes, lane_corners;
	visual_t *visual;
	lane_t *lane;
	vec2 *lane_corner;
	picture_t map, country;         /* the land around us, and all of it in less detail; at = NULL: none */
	fix8 range[LODS];               /* how far away each level is used */
} scene_t;

typedef struct {
	vec3 pos;
	angle_t heading;                /* clockwise from north */
	angle_t pitch;                  /* nose up */
	angle_t roll;                   /* right wing down */
} camera_t;

/* An object that moves and turns: another aircraft. */
typedef struct {
	int shown;
	camera_t at;
	object_t object;                /* its origin does not count */
} mover_t;

#endif
