/* Scenery is a drawer of packs, NAME.world, or of drawers with them: each about 100 km square. Whatever is there is used, and
 * what is not is open sea. The packs of one country are on the same flat map, and their tiles meet. A pack is only open,
 * and its list of objects in memory, while some of them can be seen; so what is read does not depend on how much there is,
 * and as the files are small, going to a place in one is quick on any Amiga disk.
 * The file is big-endian and laid out as the 68k has it in memory; other machines swap.
 *   long     'AFSW', version, objects, tiles: the first of the objects
 *   long     x, y, z, heading of the start
 *   long     range[LODS]
 *   long     west, south, tiles across and up: the grid the tiles are in; most corners of a face
 *   long     how the map's north differs from true north: see nav_set_map()
 *   long     its place among the packs: they are used in that order, and we start in the first
 *   char[8]  the country: which .nav goes with it
 *   short    for each place in the grid, the number of its tile, -1 = open sea, or in another part
 *   byte     the moving map's four colours; long: metres to a cell, where the tiles' parts of it are
 *   long     the pack's map in less detail: cells across and up, metres to a cell, and then the map, a byte a cell
 *   long     holding points, and then each: a hold_t
 *   long     hours, fleets, routes, points, and then all of each: fleet_t and so on
 *   objects  long x, y, z, radius, detail; for each level: scale, verts, faces, decals, indices, where it is
 *   then, for each object and level: the vertices, faces (decals last) and indices, together,
 *   and the moving map of each tile: MAP_CELLS squared, south first, 2 bits a cell
 * These last are read when they are needed: see world_near().
 * What NATS publishes is in a file of its own beside them for all of the country, COUNTRY.nav:
 *   long     'AFSN', version
 *   long     radio beacons, and then each: a station_t
 *   long     airports, runways, radio channels, and then all of each: airport_t and so on
 *   long     procedures, points, and then all of each: procedure_t without its last, waypoint_t
 *   long     airspaces, corners, pieces of airway, and then all of each: airspace_t up to its corners,
 *            vec2, airway_t
 *   long     visual reference points, lanes, corners, and then all of each: visual_t, lane_t up to its
 *            corners, vec2
 *   long     information areas, corners, ranges of squawk codes, and then all of each: airspace_t up to its corners
 *            and the rest of info_t, vec2, codes_t
 */
#include <dirent.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/aircraft.h"
#include "core/file.h"
#include "core/nav.h"
#include "core/palette.h"
#include "core/world.h"

#define MAGIC     0x41465357L
#define NAV_MAGIC 0x4146534eL
#define VERSION   14
#define NAV_VERSION 15

#define TILE      8000                  /* metres */
#define MAP_CELLS 50                    /* of the moving map, across a tile */
#define MAP_PART  ((MAP_CELLS * MAP_CELLS + 3) / 4)     /* bytes */
#define MAP_TILES 13                    /* it has so many tiles each way around us */
#define SEA_TILES 13                    /* the same for the open sea: past it, the sky's lowest band is as good */

/* metres; distances as in far_from() */
#define STEP    500                     /* how far we go before the levels are chosen again */
#define NOW     600                     /* so much before it is due, a level must be there: more than STEP */
#define SOON    2500                    /* and so much before, it is read when there is time */
#define KEEP    4000                    /* until so much after, it stays */
#define ROUND   2000                    /* how far we go before the list of what is near is made again */
#define GUESTS  4                       /* finest levels far from us, for who asks how high the ground is there */

static scene_t scene;
static camera_t start;

typedef struct {
	FILE *file;                     /* only open while it has objects in memory */
	char *path;
	char country[8];
	int32_t order;
	camera_t start;
	uint32_t objects, tiles, table, end;    /* table: where the objects are in the file */
	object_t *object;               /* NULL = none can be seen from here */
	int32_t west, south, across, up;        /* its grid: metres, tiles */
	int32_t i, j;                   /* where that is in the grid of them all */
	int16_t *grid;
	uint8_t map_color[4];
	uint32_t map_at;                /* where the tiles' parts of the moving map are in the file */
	picture_t map;                  /* its part of the country's, until they are put together */
} pack_t;

static pack_t *pack;
uint32_t w_reads, w_bytes;
static int packs;
static uint32_t room;                   /* in scene.near */
static int32_t west, south;             /* of the grid of them all */
static uint8_t *map_spare;
static object_t sea[SEA_TILES * SEA_TILES];
static vtx16 sea_corner[4];
static int placed;                      /* the three that follow are set */
static vec3 listed, chosen;             /* where we were when the list was made, and the levels chosen */
static uint32_t ahead;                  /* the next in the list to look at for what is wanted soon */
static struct { const object_t *of; mesh_t mesh; } guest[GUESTS];
static int next_guest;

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
static void swap_faces(face_t *f, size_t n)
{
	for (; n; n--, f++) {
		swap32(&f->first, 1);
		swap16(&f->count, 2);
		swap32(&f->decal, 1);
		swap16(&f->decals, 2);
	}
}
#else
#define swap_faces(f, n) ((void)0)
#endif

static size_t padded(size_t n)
{
	return (n + 3) & ~(size_t)3;
}

static size_t mesh_bytes(const mesh_t *m)
{
	return padded(m->verts * sizeof *m->vert) + (m->faces + m->decals) * sizeof *m->face + padded(m->indices * 2);
}

static void drop(mesh_t *m)
{
	free(m->vert);                  /* the rest is in the same block */
	m->vert = NULL;
	m->face = NULL;
	m->index = NULL;
}

/* 0 = could not. A level with nothing in it is there. */
static int have(FILE *file, mesh_t *m)
{
	const uint32_t faces = m->faces + m->decals;
	uint32_t i, k;
	char *p;

	if (m->vert || !m->verts)
		return 1;
	if (!(p = malloc(mesh_bytes(m))))
		return 0;
	if (fseek(file, (long)m->at, SEEK_SET) || fread(p, mesh_bytes(m), 1, file) != 1) {
		free(p);
		return 0;
	}
	w_reads++;
	w_bytes += (uint32_t)mesh_bytes(m);
	m->vert = (vtx16 *)p;
	p += padded(m->verts * sizeof *m->vert);
	m->face = (face_t *)p;
	m->index = (uint16_t *)(p + faces * sizeof *m->face);
	swap16(m->vert, m->verts * 3);
	swap_faces(m->face, faces);
	swap16(m->index, m->indices);
	/* a damaged file must not send the renderer off into the weeds */
	for (i = 0; i < faces; i++) {
		const face_t *f = &m->face[i];

		if (!f->count || f->count == 2 || f->count > scene.most_corners || f->first > m->indices || f->count > m->indices - f->first
		    || (f->decals && (f->decal > faces || f->decals > faces - f->decal)))
			break;
	}
	for (k = 0; k < m->indices && m->index[k] < m->verts; k++)
		;
	if (i < faces || k < m->indices) {
		drop(m);
		m->verts = m->faces = m->decals = m->indices = 0;       /* do not try it again */
		return 0;
	}
	mesh_finish(m);
	return 1;
}

/* ---- what is near */

/* Over the ground, roughly: an octagon, as in choose_lod(). */
static fix8 far_from(const vec3 *a, const vec3 *b)
{
	const fix8 x = labs(a->x - b->x), y = labs(a->y - b->y);

	return x > y ? x + y / 2 : y + x / 2;
}

/* Is a level used within so many metres of there? */
static int wanted(const object_t *o, int l, fix8 far, int32_t slack)
{
	return o->lod[l].verts && far - FIX8(slack) < scene.range[l] >> o->detail
	       && (!l || far + FIX8(slack) >= scene.range[l - 1] >> o->detail);
}

static int32_t floor_div(int32_t a, int32_t b)
{
	return a < 0 ? -((b - 1 - a) / b) : a / b;
}

/* The number of a pack's tile at a place in the grid of them all, -1 = it has none. */
static int tile_in(const pack_t *p, int32_t i, int32_t j)
{
	i -= p->i;
	j -= p->j;
	return i >= 0 && i < p->across && j >= 0 && j < p->up ? p->grid[j * p->across + i] : -1;
}

/* The pack that has a tile there, NULL = open sea. */
static pack_t *pack_at(int32_t i, int32_t j)
{
	int k;

	for (k = 0; k < packs; k++)
		if (tile_in(&pack[k], i, j) >= 0)
			return &pack[k];
	return NULL;
}

static void forget_objects(pack_t *p)
{
	uint32_t i;
	int l;

	if (p->file)
		fclose(p->file);
	p->file = NULL;
	if (!p->object)
		return;
	for (l = 0; l < GUESTS; l++)
		if (guest[l].of >= p->object && guest[l].of < p->object + p->objects) {
			drop(&guest[l].mesh);
			guest[l].of = NULL;
		}
	for (i = 0; i < p->objects; i++)
		for (l = 0; l < LODS; l++)
			drop(&p->object[i].lod[l]);
	free(p->object);
	p->object = NULL;
}

/* Have the list of its objects in memory. 0 = could not: then it is not tried again, and its land is open sea. */
static int get_objects(pack_t *p)
{
	int32_t v[5 + LODS * 6];
	uint32_t i;
	int l;

	if (p->object)
		return 1;
	p->object = calloc((size_t)p->objects + 1, sizeof *p->object);
	p->file = fopen(p->path, "rb");
	if (!p->object || !p->file || fseek(p->file, (long)p->table, SEEK_SET))
		goto bad;
	for (i = 0; i < p->objects; i++) {
		object_t *o = &p->object[i];

		if (!file_longs(p->file, v, 5 + LODS * 6) || v[4] < 0 || v[4] > 4)
			goto bad;
		o->origin.x = v[0];
		o->origin.y = v[1];
		o->origin.z = v[2];
		o->radius = v[3];
		o->detail = v[4];
		for (l = 0; l < LODS; l++) {
			mesh_t *m = &o->lod[l];
			const int32_t *n = &v[5 + l * 6];

			m->scale = n[0];
			m->verts = (uint32_t)n[1];
			m->faces = (uint32_t)n[2];
			m->decals = (uint32_t)n[3];
			m->indices = (uint32_t)n[4];
			m->at = (uint32_t)n[5];
			if (m->scale < 0 || m->scale > 8 || m->verts > 0xffff || m->faces > 0xffff || m->decals > 0xffff || m->indices > 0xfffff
			    || m->at > p->end || mesh_bytes(m) > p->end - m->at)
				goto bad;
		}
	}
	w_reads++;
	w_bytes += p->objects * (uint32_t)sizeof v;
	return 1;
bad:
	forget_objects(p);
	memset(p->grid, 0xff, (size_t)p->across * (size_t)p->up * 2);
	return 0;
}

static void get_part(uint8_t *to, int32_t stride, int32_t i, int32_t j)
{
	const pack_t *p = pack_at(i, j);
	const uint8_t *map_color = p ? p->map_color : pack[0].map_color;
	uint8_t part[MAP_PART];
	int x, y;

	if (!p || !p->file || fseek(p->file, (long)(p->map_at + (uint32_t)tile_in(p, i, j) * MAP_PART), SEEK_SET) || fread(part, sizeof part, 1, p->file) != 1)
		memset(part, 0, sizeof part);
	for (y = 0; y < MAP_CELLS; y++, to += stride)
		for (x = 0; x < MAP_CELLS; x++) {
			const int n = y * MAP_CELLS + x;

			to[x] = map_color[part[n >> 2] >> (6 - (n & 3) * 2) & 3];
		}
}

/* The moving map, with a tile in its middle: what it has already is only moved. */
static void centre_map(int32_t i, int32_t j)
{
	picture_t *m = &scene.map;
	const int32_t wide = MAP_TILES * MAP_CELLS, part = wide * MAP_CELLS;
	const int32_t i0 = i - MAP_TILES / 2, j0 = j - MAP_TILES / 2;
	const int32_t old_i = (m->west - west) / TILE, old_j = (m->south - south) / TILE;
	uint8_t *new = map_spare;
	int x, y, k;

	if (m->wide && i0 == old_i && j0 == old_j)
		return;
	for (y = 0; y < MAP_TILES; y++)
		for (x = 0; x < MAP_TILES; x++) {
			const int32_t from_x = i0 + x - old_i, from_y = j0 + y - old_j;
			uint8_t *to = new + y * part + x * MAP_CELLS;

			if (m->wide && from_x >= 0 && from_x < MAP_TILES && from_y >= 0 && from_y < MAP_TILES)
				for (k = 0; k < MAP_CELLS; k++)
					memcpy(to + k * wide, m->at + from_y * part + from_x * MAP_CELLS + k * wide, MAP_CELLS);
			else
				get_part(to, wide, i0 + x, j0 + y);
		}
	map_spare = m->at;
	m->at = new;
	m->wide = m->high = wide;
	m->west = west + i0 * TILE;
	m->south = south + j0 * TILE;
}

static int add_near(object_t *o)
{
	if (scene.nears == room) {
		object_t **more = realloc(scene.near, (room + 256) * sizeof *more);

		if (!more)
			return 0;
		scene.near = more;
		room += 256;
	}
	scene.near[scene.nears++] = o;
	return 1;
}

/* Can anything of a pack be near enough to be listed? */
static int in_reach(const pack_t *p, int32_t i, int32_t j)
{
	/* we may be at any corner of our tile, and the middle of an airport's building a little outside its own */
	const int32_t most = (scene.range[LODS - 1] >> 8) + KEEP + ROUND + ROUND / 2 + TILE / 2 * 3 / 2 + TILE / 2, reach = most / TILE;
	int32_t x, y;

	if (i + reach < p->i || i - reach >= p->i + p->across || j + reach < p->j || j - reach >= p->j + p->up)
		return 0;
	for (y = -reach; y <= reach; y++)
		for (x = -reach; x <= reach; x++) {
			const int32_t u = labs(x) * TILE, v = labs(y) * TILE;

			if ((u > v ? u + v / 2 : v + u / 2) <= most && tile_in(p, i + x, j + y) >= 0)
				return 1;
		}
	return 0;
}

static void list_near(const vec3 *pos)
{
	const int32_t i = floor_div((pos->x >> 8) - west, TILE), j = floor_div((pos->y >> 8) - south, TILE);
	uint32_t n;
	int x, y, l, k;

	scene.nears = 0;
	for (k = 0; k < packs; k++)             /* first, to have the room */
		if (!in_reach(&pack[k], i, j))
			forget_objects(&pack[k]);
	for (k = 0; k < packs; k++) {
		pack_t *p = &pack[k];

		if (!in_reach(p, i, j) || !get_objects(p))
			continue;
		for (n = 0; n < p->objects; n++) {
			object_t *o = &p->object[n];

			for (l = LODS - 1; l > 0 && !o->lod[l].verts; l--)
				;
			if (far_from(&o->origin, pos) < (scene.range[l] >> o->detail) + FIX8(KEEP + ROUND + ROUND / 2) && !add_near(o))
				break;
		}
	}
	for (y = 0; y < SEA_TILES; y++)
		for (x = 0; x < SEA_TILES; x++) {
			const int32_t u = i + x - SEA_TILES / 2, v = j + y - SEA_TILES / 2;
			object_t *o = &sea[y * SEA_TILES + x];

			o->origin.x = FIX8(west + u * TILE + TILE / 2);
			o->origin.y = FIX8(south + v * TILE + TILE / 2);
			if (!pack_at(u, v))
				add_near(o);
		}
	centre_map(i, j);
	listed = *pos;
}

/* Where an object's meshes are; NULL = the sea's, which are always there. */
static FILE *file_of(const object_t *o)
{
	int k;

	for (k = 0; k < packs; k++)
		if (pack[k].object && o >= pack[k].object && o < pack[k].object + pack[k].objects)
			return pack[k].file;
	return NULL;
}

void world_near(const vec3 *pos)
{
	uint32_t n;
	int l;

	if (!packs)
		return;
	if (!placed || far_from(pos, &chosen) >= FIX8(STEP)) {
		for (n = 0; n < scene.nears; n++) {
			object_t *o = scene.near[n];

			for (l = 0; l < LODS; l++)
				if (o->lod[l].at && o->lod[l].vert && !wanted(o, l, far_from(&o->origin, pos), KEEP))
					drop(&o->lod[l]);
		}
		if (!placed || far_from(pos, &listed) >= FIX8(ROUND))
			list_near(pos);
		for (n = 0; n < scene.nears; n++) {
			object_t *o = scene.near[n];

			for (l = 0; l < LODS; l++)
				if (!o->lod[l].vert && wanted(o, l, far_from(&o->origin, pos), NOW))
					have(file_of(o), &o->lod[l]);
		}
		chosen = *pos;
		placed = 1;
		ahead = 0;
		return;
	}
	for (n = 32; n && ahead < scene.nears; n--, ahead++) {
		object_t *o = scene.near[ahead];

		for (l = 0; l < LODS; l++)
			if (!o->lod[l].vert && wanted(o, l, far_from(&o->origin, pos), SOON) && have(file_of(o), &o->lod[l]))
				return;                 /* one each time */
	}
}

int world_loaded(void)
{
	return packs > 0;
}

int world_lists(void)
{
	int k, n = 0;

	for (k = 0; k < packs; k++)
		n += pack[k].object != NULL;
	return n;
}

const object_t *world_tile(fix8 x, fix8 y)
{
	const int32_t i = floor_div((x >> 8) - west, TILE), j = floor_div((y >> 8) - south, TILE);
	pack_t *p = pack_at(i, j);

	return p && get_objects(p) ? &p->object[tile_in(p, i, j)] : NULL;
}

const mesh_t *world_finest(const object_t *o)
{
	mesh_t *m;
	int i;

	if (o->lod[0].vert)
		return &o->lod[0];
	for (i = 0; i < GUESTS; i++)
		if (guest[i].of == o && guest[i].mesh.vert)
			return &guest[i].mesh;
	m = &guest[next_guest].mesh;
	drop(m);
	*m = o->lod[0];
	guest[next_guest].of = o;
	next_guest = (next_guest + 1) % GUESTS;
	return have(file_of(o), m) && m->vert ? m : NULL;
}

/* ---- opening */

static int get_stations(FILE *in)
{
	const size_t longs = offsetof(station_t, ident) / 4;
	int32_t n;
	uint32_t i;

	if (!file_longs(in, &n, 1) || n < 0)
		return 0;
	scene.station = file_array(in, sizeof *scene.station, (size_t)n);
	if (!scene.station)
		return 0;
	scene.stations = (uint32_t)n;
	for (i = 0; i < scene.stations; i++) {
		swap32(&scene.station[i], longs);
		if (scene.station[i].kind < NAV_NDB || scene.station[i].kind > NAV_ILS)
			return 0;
	}
	(void)longs;
	return 1;
}

static int within(int32_t first, int32_t n, uint32_t all)
{
	return first >= 0 && n >= 0 && (uint32_t)first <= all && (uint32_t)n <= all - (uint32_t)first;
}

static int get_airports(FILE *in)
{
	int32_t n[3];
	uint32_t i;

	if (!file_longs(in, n, 3) || n[0] < 0 || n[1] < 0 || n[2] < 0)
		return 0;
	scene.airport = file_array(in, sizeof *scene.airport, (size_t)n[0]);
	scene.strip = file_array(in, sizeof *scene.strip, (size_t)n[1]);
	scene.channel = file_array(in, sizeof *scene.channel, (size_t)n[2]);
	if (!scene.airport || !scene.strip || !scene.channel)
		return 0;
	scene.airports = (uint32_t)n[0];
	scene.strips = (uint32_t)n[1];
	scene.channels = (uint32_t)n[2];
	for (i = 0; i < scene.airports; i++) {
		airport_t *a = &scene.airport[i];

		swap32(&a->pos, (sizeof *a - offsetof(airport_t, pos)) / 4);
		if (!within(a->strip, a->strips, scene.strips) || !within(a->channel, a->channels, scene.channels))
			return 0;
	}
	swap32(scene.strip, scene.strips * 4);
	for (i = 0; i < scene.channels; i++)
		swap32(&scene.channel[i].khz, 1);
	return 1;
}

static int get_grid(pack_t *p)
{
	const size_t n = (size_t)p->across * (size_t)p->up;
	size_t i;

	if (p->across < 1 || p->up < 1 || p->across > 1000 || p->up > 1000 || p->tiles > 0x7fff || p->tiles > p->objects)
		return 0;
	p->grid = file_array(p->file, 2, n);
	if (!p->grid)
		return 0;
	swap16(p->grid, n);
	for (i = 0; i < n; i++)
		if (p->grid[i] < -1 || p->grid[i] >= (int)p->tiles)
			return 0;
	return 1;
}

static int get_map(pack_t *p)
{
	picture_t *c = &p->map;
	int32_t v[2], size[3];

	if (fread(p->map_color, sizeof p->map_color, 1, p->file) != 1 || !file_longs(p->file, v, 2) || v[0] != TILE / MAP_CELLS
	    || !file_longs(p->file, size, 3) || size[2] < 1 || TILE % size[2] || size[0] != p->across * (TILE / size[2])
	    || size[1] != p->up * (TILE / size[2]))
		return 0;
	scene.map.cell = v[0];
	p->map_at = (uint32_t)v[1];
	c->wide = size[0];
	c->high = size[1];
	c->cell = size[2];
	c->at = file_array(p->file, (size_t)size[0], (size_t)size[1]);
	return c->at != NULL;
}

/* Put the packs in one grid, and their maps in one picture. */
static int join(void)
{
	const size_t bytes = MAP_TILES * MAP_CELLS * MAP_TILES * MAP_CELLS;
	picture_t *c = &scene.country;
	int32_t east = pack[0].west, north = pack[0].south, i, j, y;
	int k;

	west = east;
	south = north;
	for (k = 0; k < packs; k++) {
		const pack_t *p = &pack[k];

		if ((p->west - pack[0].west) % TILE || (p->south - pack[0].south) % TILE || p->map.cell != pack[0].map.cell)
			return 0;
		west = p->west < west ? p->west : west;
		south = p->south < south ? p->south : south;
		east = p->west + p->across * TILE > east ? p->west + p->across * TILE : east;
		north = p->south + p->up * TILE > north ? p->south + p->up * TILE : north;
	}
	c->west = west;
	c->south = south;
	c->cell = pack[0].map.cell;
	c->wide = (east - west) / c->cell;
	c->high = (north - south) / c->cell;
	c->at = malloc((size_t)c->wide * (size_t)c->high);
	scene.map.at = malloc(bytes);
	map_spare = malloc(bytes);
	if (!c->at || !scene.map.at || !map_spare)
		return 0;
	memset(c->at, pack[0].map_color[0], (size_t)c->wide * (size_t)c->high);
	for (k = 0; k < packs; k++) {
		pack_t *p = &pack[k];
		const int32_t side = TILE / c->cell;

		p->i = (p->west - west) / TILE;
		p->j = (p->south - south) / TILE;
		for (j = 0; j < p->up; j++)
			for (i = 0; i < p->across; i++)
				for (y = 0; y < side && p->grid[j * p->across + i] >= 0; y++)
					memcpy(c->at + ((p->j + j) * side + y) * c->wide + (p->i + i) * side,
					       p->map.at + (j * side + y) * p->map.wide + i * side, (size_t)side);
		free(p->map.at);
		p->map.at = NULL;
	}
	return 1;
}

/* One tile of open sea, for all of them. */
static void make_sea(void)
{
	static uint16_t corner[4] = { 0, 1, 2, 3 };
	static face_t face = { 0, 4, COLOR(RAMP_WATER, 9), 0, 0, 0 };
	const int16_t half = TILE / 2 * 4;
	int i, l;

	for (i = 0; i < 4; i++) {
		sea_corner[i].x = (int16_t)(i == 1 || i == 2 ? half : -half);
		sea_corner[i].y = (int16_t)(i >= 2 ? half : -half);
	}
	for (i = 0; i < SEA_TILES * SEA_TILES; i++) {
		sea[i].radius = FIX8(TILE / 2 * 3 / 2);
		for (l = 0; l < LODS; l++) {
			mesh_t *m = &sea[i].lod[l];

			m->scale = 2;
			m->verts = m->ground_verts = m->indices = 4;
			m->faces = 1;
			m->vert = sea_corner;
			m->face = &face;
			m->index = corner;
		}
	}
}

static int get_procedures(FILE *in)
{
	const size_t head = offsetof(procedure_t, at), text = offsetof(procedure_t, kind);
	int32_t n[2];
	uint32_t i;

	if (!file_longs(in, n, 2) || n[0] < 0 || n[1] < 0)
		return 0;
	scene.procedure = calloc((size_t)n[0] + 1, sizeof *scene.procedure);
	if (!scene.procedure)
		return 0;
	for (i = 0; i < (uint32_t)n[0]; i++) {
		procedure_t *p = &scene.procedure[i];

		if (fread(p, text, 1, in) != 1 || !file_longs(in, &p->kind, (head - text) / 4))
			return 0;
		p->name[11] = 0;
		if (p->kind < PROC_ILS || p->kind > PROC_ARRIVAL || p->points < 1 || !within(p->first, p->points, (uint32_t)n[1])
		    || p->turn < 0 || p->turn >= p->points || p->joins < 1 || p->joins > p->turn + 1
		    || p->land >= p->points - 1 || (p->land >= 0 ? p->land <= p->turn : p->kind <= PROC_GPS)
		    || (p->kind == PROC_ILS && p->points != APP_POINTS))
			return 0;
	}
	scene.waypoint = file_array(in, sizeof *scene.waypoint, (size_t)n[1]);
	if (!scene.waypoint)
		return 0;
	scene.procedures = (uint32_t)n[0];
	scene.waypoints = (uint32_t)n[1];
	for (i = 0; i < scene.waypoints; i++) {
		swap32(&scene.waypoint[i].pos, (sizeof(waypoint_t) - offsetof(waypoint_t, pos)) / 4);
		scene.waypoint[i].name[7] = 0;
	}
	for (i = 0; i < scene.procedures; i++)
		scene.procedure[i].at = &scene.waypoint[scene.procedure[i].first];
	return 1;
}

/* An airspace_t up to its corners. */
static int get_space(FILE *in, airspace_t *a, uint32_t corners)
{
	const size_t head = offsetof(airspace_t, corners) + sizeof(int32_t), text = offsetof(airspace_t, khz);

	if (fread(a, text, 1, in) != 1 || !file_longs(in, &a->khz, (head - text) / 4))
		return 0;
	a->name[27] = a->letter[3] = a->control[23] = 0;
	return a->kind >= 0 && a->kind < AIR_KINDS && a->low_above >= 0 && a->low_above <= ABOVE_LEVEL && a->high_above >= 0
	       && a->high_above <= ABOVE_LEVEL && a->corners >= 3 && within(a->first, a->corners, corners);
}

/* What the file does not have. */
static void finish_space(airspace_t *a, const vec2 *corner)
{
	vec2 low, high;
	int32_t k;

	a->at = &corner[a->first];
	low = high = a->at[0];
	for (k = 1; k < a->corners; k++) {
		const vec2 *c = &a->at[k];

		if (c->x < low.x) low.x = c->x;
		if (c->y < low.y) low.y = c->y;
		if (c->x > high.x) high.x = c->x;
		if (c->y > high.y) high.y = c->y;
	}
	a->centre.x = low.x / 2 + high.x / 2;
	a->centre.y = low.y / 2 + high.y / 2;
	a->reach = (high.x / 2 - low.x / 2 > high.y / 2 - low.y / 2 ? high.x / 2 - low.x / 2 : high.y / 2 - low.y / 2) + 2;
}

static int get_airspace(FILE *in)
{
	int32_t n[3];
	uint32_t i;

	if (!file_longs(in, n, 3) || n[0] < 0 || n[1] < 0 || n[2] < 0)
		return 0;
	scene.airspace = calloc((size_t)n[0] + 1, sizeof *scene.airspace);
	if (!scene.airspace)
		return 0;
	for (i = 0; i < (uint32_t)n[0]; i++)
		if (!get_space(in, &scene.airspace[i], (uint32_t)n[1]))
			return 0;
	scene.corner = file_array(in, sizeof *scene.corner, (size_t)n[1]);
	scene.airway = file_array(in, sizeof *scene.airway, (size_t)n[2]);
	if (!scene.corner || !scene.airway)
		return 0;
	scene.airspaces = (uint32_t)n[0];
	scene.corners = (uint32_t)n[1];
	scene.airways = (uint32_t)n[2];
	swap32(scene.corner, scene.corners * 2);
	for (i = 0; i < scene.airways; i++) {
		swap32(scene.airway[i].end, 4);
		scene.airway[i].name[15] = 0;
	}
	for (i = 0; i < scene.airspaces; i++)
		finish_space(&scene.airspace[i], scene.corner);
	return 1;
}

static int get_information(FILE *in)
{
	int32_t n[3];
	uint32_t i;

	if (!file_longs(in, n, 3) || n[0] < 0 || n[1] < 0 || n[2] < 0)
		return 0;
	scene.info = calloc((size_t)n[0] + 1, sizeof *scene.info);
	if (!scene.info)
		return 0;
	for (i = 0; i < (uint32_t)n[0]; i++)
		if (!get_space(in, &scene.info[i].area, (uint32_t)n[1]) || !file_longs(in, &scene.info[i].squawk, 2))
			return 0;
	scene.info_corner = file_array(in, sizeof *scene.info_corner, (size_t)n[1]);
	scene.code = file_array(in, sizeof *scene.code, (size_t)n[2]);
	if (!scene.info_corner || !scene.code)
		return 0;
	scene.infos = (uint32_t)n[0];
	scene.info_corners = (uint32_t)n[1];
	scene.codes = (uint32_t)n[2];
	swap32(scene.info_corner, scene.info_corners * 2);
	swap32(scene.code, scene.codes * 2);
	for (i = 0; i < scene.infos; i++)
		finish_space(&scene.info[i].area, scene.info_corner);
	for (i = 0; i < scene.codes; i++)
		if (scene.code[i].from < 1 || scene.code[i].to < scene.code[i].from || scene.code[i].to > 07777)
			return 0;
	return 1;
}

static int get_visual(FILE *in)
{
	const size_t head = offsetof(lane_t, corners) + sizeof(int32_t), text = offsetof(lane_t, width);
	int32_t n[3];
	uint32_t i;

	if (!file_longs(in, n, 3) || n[0] < 0 || n[1] < 0 || n[2] < 0)
		return 0;
	scene.visual = file_array(in, sizeof *scene.visual, (size_t)n[0]);
	scene.lane = calloc((size_t)n[1] + 1, sizeof *scene.lane);
	if (!scene.visual || !scene.lane)
		return 0;
	for (i = 0; i < (uint32_t)n[0]; i++) {
		swap32(&scene.visual[i].at, 2);
		scene.visual[i].name[sizeof scene.visual[i].name - 1] = 0;
	}
	for (i = 0; i < (uint32_t)n[1]; i++) {
		lane_t *l = &scene.lane[i];

		if (fread(l, text, 1, in) != 1 || !file_longs(in, &l->width, (head - text) / 4))
			return 0;
		l->name[11] = 0;
		if (l->width < 1 || l->ceiling < 1 || l->cleared < 0 || l->cleared > l->ceiling || l->left < 0 || l->left > 1
		    || l->corners < 2 || !within(l->first, l->corners, (uint32_t)n[2]))
			return 0;
	}
	scene.lane_corner = file_array(in, sizeof *scene.lane_corner, (size_t)n[2]);
	if (!scene.lane_corner)
		return 0;
	scene.visuals = (uint32_t)n[0];
	scene.lanes = (uint32_t)n[1];
	scene.lane_corners = (uint32_t)n[2];
	swap32(scene.lane_corner, scene.lane_corners * 2);
	for (i = 0; i < scene.lanes; i++)
		scene.lane[i].at = &scene.lane_corner[scene.lane[i].first];
	return 1;
}

/* More of an array from the file, behind the `had` that there are: a new one, and the old is gone. NULL = failed, and it is not. */
static void *add_array(FILE *in, void *old, size_t size, uint32_t had, int32_t n)
{
	char *all = n < 0 ? NULL : malloc((had + (size_t)n) * size + 1);

	if (!all)
		return NULL;
	if (n && fread(all + had * size, size, (size_t)n, in) != (size_t)n) {
		free(all);
		return NULL;
	}
	if (had)
		memcpy(all, old, had * size);
	free(old);
	return all;
}

static int get_holds(FILE *in)
{
	int32_t n;
	void *p;

	if (!file_longs(in, &n, 1) || !(p = add_array(in, scene.hold, sizeof *scene.hold, scene.holds, n)))
		return 0;
	scene.hold = p;
	swap32(scene.hold + scene.holds, (size_t)n * (sizeof *scene.hold / 4));
	scene.holds += (uint32_t)n;
	return 1;
}

static int get_routes(FILE *in)
{
	const uint32_t fleets = scene.fleets, routes = scene.routes, ways = scene.ways;
	int32_t n[4];
	uint32_t i;
	void *p;

	if (!file_longs(in, n, 4) || n[0] < 0)
		return 0;
	if (!(p = add_array(in, scene.fleet, sizeof *scene.fleet, fleets, n[1])))
		return 0;
	scene.fleet = p;
	if (!(p = add_array(in, scene.route, sizeof *scene.route, routes, n[2])))
		return 0;
	scene.route = p;
	if (!(p = add_array(in, scene.way, sizeof *scene.way, ways, n[3])))
		return 0;
	scene.way = p;
	if (n[1] && !n[0])
		return 0;
	scene.hours = n[0] > scene.hours ? n[0] : scene.hours;
	scene.fleets += (uint32_t)n[1];
	scene.routes += (uint32_t)n[2];
	scene.ways += (uint32_t)n[3];
	for (i = fleets; i < scene.fleets; i++) {
		fleet_t *f = &scene.fleet[i];

		swap32(&f->look, 2);
		f->name[11] = 0;
		if (f->look < 0 || f->look >= LOOKS || f->flights < 1 || f->flights > 0xffff)
			return 0;
	}
	for (i = routes; i < scene.routes; i++) {
		route_t *t = &scene.route[i];

		swap32(&t->leaving, 4);
		t->runway[3] = 0;
		if (t->flights < 1 || t->flights > 0xffff || t->ways < 2 || !within(t->way, t->ways, (uint32_t)n[3]))
			return 0;
		t->way += (int32_t)ways;
	}
	swap32(scene.way + ways, (size_t)n[3] * 4);
	for (i = ways; i < scene.ways; i++)
		if (scene.way[i].knots < 50 || scene.way[i].knots > 1000)
			return 0;
	return 1;
}

static const char damaged[] = "the scenery is damaged, or there is not enough memory for it";
static const char other_version[] = "the scenery is for another version of AmiFS";

/* DRAWER/NAME, its own memory */
static char *in_drawer(const char *drawer, const char *name, const char *ending)
{
	const size_t n = strlen(drawer);
	char *path = malloc(n + strlen(name) + strlen(ending) + 2);

	if (path)
		sprintf(path, "%s%s%s%s", drawer, n && drawer[n - 1] != '/' && drawer[n - 1] != ':' ? "/" : "", name, ending);
	return path;
}

/* what is beside the packs: NULL = all well */
static const char *get_nav(const char *drawer)
{
	char country[9] = { 0 }, *name;
	const char *error = NULL;
	int32_t head[2];
	FILE *in;

	memcpy(country, pack[0].country, 8);
	if (!(name = in_drawer(drawer, country, ".nav")))
		return damaged;
	in = fopen(name, "rb");
	free(name);
	if (!in)
		return "the .nav file is missing: it goes beside the .world files";
	if (!file_longs(in, head, 2) || head[0] != NAV_MAGIC)
		error = damaged;
	else if (head[1] != NAV_VERSION)
		error = other_version;
	else if (!get_stations(in) || !get_airports(in) || !get_procedures(in) || !get_airspace(in) || !get_visual(in)
	         || !get_information(in))
		error = damaged;
	fclose(in);
	return error;
}

static void close_pack(pack_t *p)
{
	forget_objects(p);
	free(p->path);
	free(p->grid);
	free(p->map.at);
}

/* NULL = all well */
static const char *open_pack(pack_t *p)
{
	int32_t head[8 + LODS + 8];
	long end;
	int l;

	p->file = p->path ? fopen(p->path, "rb") : NULL;
	if (!p->file || !file_longs(p->file, head, 2) || head[0] != MAGIC)
		return damaged;
	if (head[1] != VERSION)
		return other_version;
	if (!file_longs(p->file, head + 2, 8 + LODS + 6) || fread(p->country, sizeof p->country, 1, p->file) != 1 || head[2] < 0 || head[3] < 0
	    || head[2] > 0xfffff)
		return damaged;
	p->objects = (uint32_t)head[2];
	p->tiles = (uint32_t)head[3];
	p->start.pos.x = head[4];
	p->start.pos.y = head[5];
	p->start.pos.z = head[6];
	p->start.heading = (angle_t)head[7];
	for (l = 0; l < LODS; l++)
		scene.range[l] = head[8 + l];
	p->west = head[8 + LODS];
	p->south = head[9 + LODS];
	p->across = head[10 + LODS];
	p->up = head[11 + LODS];
	if (head[12 + LODS] < 0 || head[12 + LODS] > 0xffff)
		return damaged;
	if ((uint32_t)head[12 + LODS] > scene.most_corners)
		scene.most_corners = (uint32_t)head[12 + LODS];
	nav_set_map(head[13 + LODS], head[14 + LODS]);
	p->order = head[15 + LODS];
	if (!get_grid(p))
		return damaged;
	if (!get_map(p) || !get_holds(p->file) || !get_routes(p->file))
		return damaged;
	p->table = (uint32_t)ftell(p->file);
	if (fseek(p->file, 0, SEEK_END) || (end = ftell(p->file)) < 0)
		return damaged;
	p->end = (uint32_t)end;
	fclose(p->file);
	p->file = NULL;
	/* the map's parts are the end of the file */
	return p->map_at + p->tiles * MAP_PART == p->end ? NULL : damaged;
}

static int by_order(const void *a, const void *b)
{
	const pack_t *p = a, *q = b;

	return p->order != q->order ? (p->order > q->order) - (p->order < q->order) : strcmp(p->path, q->path);
}

static int by_name(const void *a, const void *b)
{
	return strcmp(((const pack_t *)a)->path, ((const pack_t *)b)->path);
}

/* Find the packs in a drawer, and in the drawers in it. 0 = not enough memory. */
static int find_packs(const char *drawer, int deeper)
{
	static const char ending[] = ".world";
	DIR *dir = opendir(drawer);
	const struct dirent *e;
	int ok = 1;

	while (dir && ok && (e = readdir(dir))) {
		const size_t n = strlen(e->d_name);
		pack_t *more;
		char *path;

		if (n >= sizeof ending && !strcmp(e->d_name + n - (sizeof ending - 1), ending)) {
			more = realloc(pack, (size_t)(packs + 1) * sizeof *pack);
			if ((ok = more != NULL)) {
				pack = more;
				memset(&pack[packs], 0, sizeof *pack);
				ok = (pack[packs++].path = in_drawer(drawer, e->d_name, "")) != NULL;
			}
		} else if (deeper && !strchr(e->d_name, '.')) {         /* it may be a drawer */
			ok = (path = in_drawer(drawer, e->d_name, "")) && find_packs(path, 0);
			free(path);
		}
	}
	if (dir)
		closedir(dir);
	return ok;
}

/* All the packs in a drawer. NULL = all well, but perhaps there are none. */
static const char *open_packs(const char *drawer)
{
	const char *error = NULL;
	int k;

	if (!find_packs(drawer, 1))
		return damaged;
	if (!packs)
		return NULL;
	qsort(pack, (size_t)packs, sizeof *pack, by_name);      /* a drawer has no order that can be relied on */
	for (k = 0; k < packs && !error; k++)
		error = open_pack(&pack[k]);
	if (error)
		return error;
	qsort(pack, (size_t)packs, sizeof *pack, by_order);
	for (k = 1; k < packs; k++)
		if (memcmp(pack[k].country, pack[0].country, sizeof pack->country))
			return "there is scenery of two countries: only one can be used so far";
	return join() ? NULL : damaged;
}

const scene_t *world_open(const char *drawer, const char **error)
{
	*error = *drawer ? open_packs(drawer) : NULL;
	if (!*error && !packs) {
		*error = "";
		return NULL;
	}
	if (!*error) {
		make_sea();
		start = pack[0].start;
		*error = get_nav(drawer);
	}
	if (!*error) {
		world_near(&start.pos);
		return &scene;
	}
	world_close();
	return NULL;
}

void world_close(void)
{
	while (packs)
		close_pack(&pack[--packs]);
	free(pack);
	pack = NULL;
	placed = 0;
	nav_set_map(0, 0);
	free(scene.near);
	scene.near = NULL;
	scene.nears = room = 0;
	free(map_spare);
	map_spare = NULL;
	free(scene.country.at);
	free(scene.station);
	free(scene.airport);
	free(scene.strip);
	free(scene.channel);
	free(scene.map.at);
	free(scene.procedure);
	free(scene.waypoint);
	free(scene.fleet);
	free(scene.route);
	free(scene.way);
	free(scene.hold);
	free(scene.airspace);
	free(scene.corner);
	free(scene.airway);
	free(scene.visual);
	free(scene.lane);
	free(scene.lane_corner);
	free(scene.info);
	free(scene.info_corner);
	free(scene.code);
	scene.most_corners = 0;
	scene.station = NULL;
	scene.airport = NULL;
	scene.strip = NULL;
	scene.channel = NULL;
	memset(&scene.map, 0, sizeof scene.map);
	memset(&scene.country, 0, sizeof scene.country);
	scene.procedure = NULL;
	scene.waypoint = NULL;
	scene.fleet = NULL;
	scene.route = NULL;
	scene.way = NULL;
	scene.hold = NULL;
	scene.holds = 0;
	scene.airspace = NULL;
	scene.corner = NULL;
	scene.airway = NULL;
	scene.airspaces = scene.corners = scene.airways = 0;
	scene.visual = NULL;
	scene.lane = NULL;
	scene.lane_corner = NULL;
	scene.visuals = scene.lanes = scene.lane_corners = 0;
	scene.info = NULL;
	scene.info_corner = NULL;
	scene.code = NULL;
	scene.infos = scene.info_corners = scene.codes = 0;
	scene.fleets = scene.routes = scene.ways = 0;
	scene.procedures = scene.waypoints = 0;
	scene.stations = scene.airports = scene.strips = scene.channels = 0;
}

void world_start(camera_t *cam)
{
	*cam = start;
}

void world_view(int n, camera_t *cam)
{
	/* metres ahead of and to the right of the start, height above it; degrees */
	static const int16_t fixed[][6] = {
		{ 0, 0, 0, 0, 0, 0 },                   /* lined up */
		{ -3500, 0, 190, 0, -3, 0 },            /* on the approach */
		{ -900, 0, 45, 0, -3, 0 },              /* short final */
		{ 1500, 1800, 500, -90, -14, 0 },       /* downwind, looking across */
		{ 1200, 0, 3500, 0, -90, 0 },           /* from straight above */
		{ -6000, 0, 700, 90, -4, 0 },           /* along the coast */
		{ 0, 0, 400, 150, -2, 25 },             /* turning out to sea */
		{ 3000, 0, 1000, 10, -6, -20 },         /* inland */
	};
	int count = (int)(sizeof fixed / sizeof fixed[0]);
	int16_t s = fx_sin(start.heading), c = fx_cos(start.heading);
	int32_t ahead, right;

	*cam = start;
	if (n < count) {
		const int16_t *p = fixed[n];

		ahead = FIX8(p[0]);
		right = FIX8(p[1]);
		cam->pos.z += FIX8(p[2]);
		cam->heading += DEG(p[3]);
		cam->pitch = DEG(p[4]);
		cam->roll = DEG(p[5]);
	} else {                                /* all round, from higher and higher */
		n -= count;
		ahead = FIX8(1800) * n;
		right = FIX8(-1100) * n;
		cam->pos.z += FIX8(300) + FIX8(170) * n;
		cam->heading += DEG(67) * n;
		cam->pitch = DEG(-5);
	}
	cam->pos.x += fx_mul14(ahead, s) + fx_mul14(right, c);
	cam->pos.y += fx_mul14(ahead, c) - fx_mul14(right, s);
}
