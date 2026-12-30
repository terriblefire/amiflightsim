/* The file is big-endian and laid out as the 68k has it in memory; other machines swap.
 *   long     'AFSW', version, objects
 *   long     x, y, z, heading of the start
 *   long     range[LODS]
 *   objects  long x, y, z, radius, detail; for each level: scale, verts, faces, decals, indices
 *   then for each object and level: the vertices, faces (decals last) and indices
 *   long     map cells across, metres to a cell, and then the map, a byte a cell
 *   long     holding points, and then each: a hold_t
 *   long     hours, fleets, routes, points, and then all of each: fleet_t and so on
 * What NATS publishes is in a file of its own beside it, with .nav for .world:
 *   long     'AFSN', version
 *   long     radio beacons, and then each: a station_t
 *   long     airports, runways, radio channels, and then all of each: airport_t and so on
 *   long     procedures, points, and then all of each: procedure_t without its last, waypoint_t
 *   long     airspaces, corners, pieces of airway, and then all of each: airspace_t up to its corners,
 *            vec2, airway_t
 *   long     visual reference points, lanes, corners, and then all of each: visual_t, lane_t up to its
 *            corners, vec2
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/aircraft.h"
#include "core/file.h"
#include "core/world.h"

#define MAGIC     0x41465357L
#define NAV_MAGIC 0x4146534eL
#define VERSION   11

static scene_t scene;
static camera_t start;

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

static int get_mesh(FILE *in, mesh_t *m)
{
	uint32_t faces = m->faces + m->decals, i, k;

	m->vert = file_array(in, sizeof *m->vert, m->verts);
	m->face = file_array(in, sizeof *m->face, faces);
	m->index = file_array(in, sizeof *m->index, m->indices);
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

static int get_map(FILE *in)
{
	int32_t size[2];

	if (!file_longs(in, size, 2) || size[0] < 1 || size[0] > 0x7fff || size[1] < 1)
		return 0;
	scene.map_size = size[0];
	scene.map_cell = size[1];
	scene.map = file_array(in, (size_t)size[0], (size_t)size[0]);
	return scene.map != NULL;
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

static int get_airspace(FILE *in)
{
	const size_t head = offsetof(airspace_t, corners) + sizeof(int32_t), text = offsetof(airspace_t, khz);
	int32_t n[3], k;
	uint32_t i;

	if (!file_longs(in, n, 3) || n[0] < 0 || n[1] < 0 || n[2] < 0)
		return 0;
	scene.airspace = calloc((size_t)n[0] + 1, sizeof *scene.airspace);
	if (!scene.airspace)
		return 0;
	for (i = 0; i < (uint32_t)n[0]; i++) {
		airspace_t *a = &scene.airspace[i];

		if (fread(a, text, 1, in) != 1 || !file_longs(in, &a->khz, (head - text) / 4))
			return 0;
		a->name[27] = a->letter[3] = a->control[23] = 0;
		if (a->kind < 0 || a->kind >= AIR_KINDS || a->low_above < 0 || a->low_above > ABOVE_LEVEL || a->high_above < 0
		    || a->high_above > ABOVE_LEVEL || a->corners < 3 || !within(a->first, a->corners, (uint32_t)n[1]))
			return 0;
	}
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
	for (i = 0; i < scene.airspaces; i++) {
		airspace_t *a = &scene.airspace[i];
		vec2 low, high;

		a->at = &scene.corner[a->first];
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

static int get_holds(FILE *in)
{
	int32_t n;

	if (!file_longs(in, &n, 1) || n < 0)
		return 0;
	scene.hold = file_array(in, sizeof *scene.hold, (size_t)n);
	if (!scene.hold)
		return 0;
	scene.holds = (uint32_t)n;
	swap32(scene.hold, scene.holds * (sizeof *scene.hold / 4));
	return 1;
}

static int get_routes(FILE *in)
{
	int32_t n[4];
	uint32_t i;

	if (!file_longs(in, n, 4) || n[0] < 1 || n[1] < 0 || n[2] < 0 || n[3] < 0)
		return 0;
	scene.fleet = file_array(in, sizeof *scene.fleet, (size_t)n[1]);
	scene.route = file_array(in, sizeof *scene.route, (size_t)n[2]);
	scene.way = file_array(in, sizeof *scene.way, (size_t)n[3]);
	if (!scene.fleet || !scene.route || !scene.way)
		return 0;
	scene.hours = n[0];
	scene.fleets = (uint32_t)n[1];
	scene.routes = (uint32_t)n[2];
	scene.ways = (uint32_t)n[3];
	for (i = 0; i < scene.fleets; i++) {
		fleet_t *f = &scene.fleet[i];

		swap32(&f->look, 2);
		f->name[11] = 0;
		if (f->look < 0 || f->look >= LOOKS || f->flights < 1 || f->flights > 0xffff)
			return 0;
	}
	for (i = 0; i < scene.routes; i++) {
		route_t *t = &scene.route[i];

		swap32(&t->leaving, 4);
		t->runway[3] = 0;
		if (t->flights < 1 || t->flights > 0xffff || t->ways < 2 || !within(t->way, t->ways, scene.ways))
			return 0;
	}
	swap32(scene.way, scene.ways * 4);
	for (i = 0; i < scene.ways; i++)
		if (scene.way[i].knots < 50 || scene.way[i].knots > 1000)
			return 0;
	return 1;
}

static const char damaged[] = "the scenery is damaged, or there is not enough memory for it";
static const char other_version[] = "the scenery is for another version of AmiFS";

/* what is beside the world file: NULL = all well */
static const char *get_nav(const char *path)
{
	size_t stem = strlen(path);
	char *name = malloc(stem + 5);
	const char *error = NULL;
	int32_t head[2];
	FILE *in;

	if (!name)
		return damaged;
	strcpy(name, path);
	if (stem > 6 && !strcmp(name + stem - 6, ".world"))
		stem -= 6;
	strcpy(name + stem, ".nav");
	in = fopen(name, "rb");
	free(name);
	if (!in)
		return "the .nav file is missing: it goes beside the .world file";
	if (!file_longs(in, head, 2) || head[0] != NAV_MAGIC)
		error = damaged;
	else if (head[1] != VERSION)
		error = other_version;
	else if (!get_stations(in) || !get_airports(in) || !get_procedures(in) || !get_airspace(in) || !get_visual(in))
		error = damaged;
	fclose(in);
	return error;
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
	*error = damaged;
	ok = file_longs(in, head, 7 + LODS) && head[0] == MAGIC;
	if (ok && head[1] != VERSION) {
		*error = other_version;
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

		ok = file_longs(in, v, 5 + LODS * 5);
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
	ok = ok && get_map(in) && get_holds(in) && get_routes(in);
	fclose(in);
	if (ok) {
		*error = get_nav(path);
		if (!*error)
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
	scene.object = NULL;
	scene.station = NULL;
	scene.airport = NULL;
	scene.strip = NULL;
	scene.channel = NULL;
	scene.map = NULL;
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
	scene.fleets = scene.routes = scene.ways = 0;
	scene.procedures = scene.waypoints = 0;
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
