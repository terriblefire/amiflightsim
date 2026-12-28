/* The file is big-endian and laid out as the 68k has it in memory; other machines swap.
 *   long     'AFSW', version, objects
 *   long     x, y, z, heading of the start
 *   long     range[LODS]
 *   objects  long x, y, z, radius, detail; for each level: scale, verts, faces, decals, indices
 *   then for each object and level: the vertices, faces (decals last) and indices
 *   long     radio beacons, and then each: a station_t
 *   long     airports, runways, radio channels, and then all of each: airport_t and so on
 *   long     map cells across, metres to a cell, and then the map, a byte a cell
 *   long     approaches, and then each: an approach_t
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "core/world.h"

#define MAGIC   0x41465357L
#define VERSION 5

static scene_t scene;
static camera_t start;

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
static void swap16(void *p, size_t n)
{
	uint16_t *w = p;

	for (; n; n--, w++)
		*w = __builtin_bswap16(*w);
}

static void swap32(void *p, size_t n)
{
	uint32_t *l = p;

	for (; n; n--, l++)
		*l = __builtin_bswap32(*l);
}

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
#define swap16(p, n)     ((void)0)
#define swap32(p, n)     ((void)0)
#define swap_faces(f, n) ((void)0)
#endif

static int get_longs(FILE *in, int32_t *to, size_t n)
{
	int ok = fread(to, 4, n, in) == n;

	swap32(to, n);
	return ok;
}

static void *get_array(FILE *in, size_t size, size_t n)
{
	void *p = malloc(n * size + 1);         /* + 1: never an empty block */

	if (p && fread(p, size, n, in) != n) {
		free(p);
		p = NULL;
	}
	return p;
}

static int get_mesh(FILE *in, mesh_t *m)
{
	uint32_t faces = m->faces + m->decals, i, k;

	m->vert = get_array(in, sizeof *m->vert, m->verts);
	m->face = get_array(in, sizeof *m->face, faces);
	m->index = get_array(in, sizeof *m->index, m->indices);
	if (!m->vert || !m->face || !m->index)
		return 0;
	swap16(m->vert, m->verts * 3);
	swap_faces(m->face, faces);
	swap16(m->index, m->indices);
	/* a damaged file must not send the renderer off into the weeds */
	for (i = 0; i < faces; i++) {
		const face_t *f = &m->face[i];

		if (!f->count || f->count == 2 || f->first > m->indices || f->count > m->indices - f->first
		    || (f->decals && (f->decal > faces || f->decals > faces - f->decal)))
			return 0;
	}
	for (k = 0; k < m->indices; k++)
		if (m->index[k] >= m->verts)
			return 0;
	mesh_finish(m);
	return 1;
}

static int get_stations(FILE *in)
{
	const size_t longs = offsetof(station_t, ident) / 4;
	int32_t n;
	uint32_t i;

	if (!get_longs(in, &n, 1) || n < 0)
		return 0;
	scene.station = get_array(in, sizeof *scene.station, (size_t)n);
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

static int get_map(FILE *in)
{
	int32_t n[3], size[2];
	uint32_t i;

	if (!get_longs(in, n, 3) || n[0] < 0 || n[1] < 0 || n[2] < 0)
		return 0;
	scene.airport = get_array(in, sizeof *scene.airport, (size_t)n[0]);
	scene.strip = get_array(in, sizeof *scene.strip, (size_t)n[1]);
	scene.channel = get_array(in, sizeof *scene.channel, (size_t)n[2]);
	if (!scene.airport || !scene.strip || !scene.channel || !get_longs(in, size, 2)
	    || size[0] < 1 || size[0] > 0x7fff || size[1] < 1)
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
	scene.map_size = size[0];
	scene.map_cell = size[1];
	scene.map = get_array(in, (size_t)size[0], (size_t)size[0]);
	return scene.map != NULL;
}

static int get_approaches(FILE *in)
{
	int32_t n;
	uint32_t i;
	int k;

	if (!get_longs(in, &n, 1) || n < 0)
		return 0;
	scene.approach = get_array(in, sizeof *scene.approach, (size_t)n);
	if (!scene.approach)
		return 0;
	scene.approaches = (uint32_t)n;
	for (i = 0; i < scene.approaches; i++) {
		approach_t *a = &scene.approach[i];

		swap32(&a->frequency, 1);
		for (k = 0; k < APP_POINTS; k++) {
			swap32(&a->at[k].pos, 3);
			a->at[k].name[7] = 0;
		}
	}
	return 1;
}

const scene_t *world_open(const char *path, const char **error)
{
	FILE *in = *path ? fopen(path, "rb") : NULL;
	int32_t head[7 + LODS], v[5 + LODS * 5];
	uint32_t i;
	int l, ok;

	if (!in) {
		*error = "";
		return NULL;
	}
	*error = "the world file is damaged, or there is not enough memory for it";
	ok = get_longs(in, head, 7 + LODS) && head[0] == MAGIC;
	if (ok && head[1] != VERSION) {
		*error = "the world file is for another version of AmiFS";
		ok = 0;
	}
	if (ok) {
		start.pos.x = head[3];
		start.pos.y = head[4];
		start.pos.z = head[5];
		start.heading = (angle_t)head[6];
		for (l = 0; l < LODS; l++)
			scene.range[l] = head[7 + l];
		scene.object = calloc((size_t)head[2], sizeof *scene.object);
		ok = scene.object != NULL;
	}
	if (ok)
		scene.objects = (uint32_t)head[2];
	for (i = 0; ok && i < scene.objects; i++) {
		object_t *o = &scene.object[i];

		ok = get_longs(in, v, 5 + LODS * 5);
		if (!ok)
			break;
		o->origin.x = v[0];
		o->origin.y = v[1];
		o->origin.z = v[2];
		o->radius = v[3];
		o->detail = v[4];
		if (o->detail < 0 || o->detail > 4) {
			ok = 0;
			break;
		}
		for (l = 0; l < LODS; l++) {
			mesh_t *m = &o->lod[l];
			const int32_t *n = &v[5 + l * 5];

			m->scale = n[0];
			m->verts = (uint32_t)n[1];
			m->faces = (uint32_t)n[2];
			m->decals = (uint32_t)n[3];
			m->indices = (uint32_t)n[4];
		}
	}
	for (i = 0; ok && i < scene.objects; i++)
		for (l = 0; ok && l < LODS; l++)
			ok = get_mesh(in, &scene.object[i].lod[l]);
	ok = ok && get_stations(in) && get_map(in) && get_approaches(in);
	fclose(in);
	if (ok) {
		*error = NULL;
		return &scene;
	}
	world_close();
	return NULL;
}

void world_close(void)
{
	uint32_t i;
	int l;

	for (i = 0; i < scene.objects; i++)
		for (l = 0; l < LODS; l++) {
			free(scene.object[i].lod[l].vert);
			free(scene.object[i].lod[l].face);
			free(scene.object[i].lod[l].index);
		}
	free(scene.object);
	free(scene.station);
	free(scene.airport);
	free(scene.strip);
	free(scene.channel);
	free(scene.map);
	free(scene.approach);
	scene.object = NULL;
	scene.station = NULL;
	scene.airport = NULL;
	scene.strip = NULL;
	scene.channel = NULL;
	scene.map = NULL;
	scene.approach = NULL;
	scene.approaches = 0;
	scene.objects = scene.stations = scene.airports = scene.strips = scene.channels = 0;
	scene.map_size = 0;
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
