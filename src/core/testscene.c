#include <stdlib.h>

#include "core/palette.h"
#include "core/testscene.h"

#define GRID    32                      /* cells a side */
#define CELL    250                     /* metres */
#define HALF    (GRID * CELL / 2)
#define FIELD_Z 5                       /* airfield height, metres */
#define FX0     14                      /* the cells it covers */
#define FX1     18
#define FY0     10
#define FY1     22
#define GROUND_SCALE   2                /* quarter metres */
#define BUILDING_SCALE 4                /* sixteenths */
#define AIRFIELD_EDGE  (2 * (FX1 - FX0 + FY1 - FY0))

typedef struct { int16_t x, y, w, h; uint8_t color; } rect_t;          /* metres */
typedef struct { int16_t x, y, w, d, h; uint8_t ramp; } box_t;

static const rect_t markings[] = {
	{ -25, -1200, 50, 2400, COLOR(RAMP_TARMAC, 6) },        /* runway */
	{ 25, -100, 175, 20, COLOR(RAMP_TARMAC, 9) },           /* taxiway */
	{ 200, -250, 150, 400, COLOR(RAMP_TARMAC, 11) },        /* apron */
	{ -20, -1190, 6, 45, COLOR(RAMP_GREY, 14) },            /* thresholds */
	{ -10, -1190, 6, 45, COLOR(RAMP_GREY, 14) },
	{ 4, -1190, 6, 45, COLOR(RAMP_GREY, 14) },
	{ 14, -1190, 6, 45, COLOR(RAMP_GREY, 14) },
	{ -20, 1145, 6, 45, COLOR(RAMP_GREY, 14) },
	{ -10, 1145, 6, 45, COLOR(RAMP_GREY, 14) },
	{ 4, 1145, 6, 45, COLOR(RAMP_GREY, 14) },
	{ 14, 1145, 6, 45, COLOR(RAMP_GREY, 14) },
};
#define MARKINGS (sizeof markings / sizeof markings[0])
#define DASHES   36                     /* centre line: 30 m in every 60 */

static const box_t boxes[] = {
	{ 370, -220, 45, 70, 14, RAMP_WALL },
	{ 370, -120, 45, 70, 14, RAMP_ROOF },
	{ 370, 0, 30, 90, 9, RAMP_WALL },
	{ 380, 115, 9, 9, 28, RAMP_GREY },
};
#define BOXES (sizeof boxes / sizeof boxes[0])

static object_t objects[2];
static scene_t scene = { .objects = 2, .object = objects, .range = { 0x7fffffff, 0, 0, 0 } };

/* ---- building meshes ---------------------------------------------------- */

static int mesh_alloc(mesh_t *m, uint32_t verts, uint32_t faces, uint32_t indices)
{
	m->vert = malloc(verts * sizeof *m->vert);
	m->face = malloc(faces * sizeof *m->face);
	m->index = malloc(indices * sizeof *m->index);
	return m->vert && m->face && m->index;
}

static uint16_t add_vert(mesh_t *m, int32_t x, int32_t y, int32_t z)
{
	vtx16 *v = &m->vert[m->verts];

	v->x = (int16_t)(x * (1 << m->scale));
	v->y = (int16_t)(y * (1 << m->scale));
	v->z = (int16_t)(z * (1 << m->scale));
	return (uint16_t)m->verts++;
}

static face_t *add_face(mesh_t *m, uint32_t slot)
{
	face_t *f = &m->face[slot];

	f->first = m->indices;
	f->count = 0;
	f->color = 0;
	f->decal = 0;
	f->decals = 0;
	f->rise = 0;
	return f;
}

static void add_corner(mesh_t *m, face_t *f, uint16_t v)
{
	m->index[m->indices++] = v;
	f->count++;
}

/* Shade 0..15 of a face from its first three corners, sun in the south-west. */
static int shade(const mesh_t *m, const face_t *f)
{
	static const int16_t sun[3] = { -7300, -8900, 11650 };  /* Q14 */
	const vtx16 *a = &m->vert[m->index[f->first]];
	const vtx16 *b = &m->vert[m->index[f->first + 1]];
	const vtx16 *c = &m->vert[m->index[f->first + 2]];
	int32_t ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z;
	int32_t vx = c->x - a->x, vy = c->y - a->y, vz = c->z - a->z;
	int32_t nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
	int32_t len, lit;

	while (labs(nx) >= 0x4000 || labs(ny) >= 0x4000 || labs(nz) >= 0x4000) {
		nx >>= 1;
		ny >>= 1;
		nz >>= 1;
	}
	len = (int32_t)fx_isqrt((uint32_t)(nx * nx + ny * ny + nz * nz));
	if (!len)
		return 0;
	lit = (nx * sun[0] + ny * sun[1] + nz * sun[2]) / len;  /* Q14 */
	if (lit < 0)
		lit = 0;
	return 3 + (int)((lit * 12) >> 14);
}

/* ---- the ground ----------------------------------------------------------- */

static int32_t lattice(int32_t x, int32_t y)            /* 0..255 */
{
	uint32_t h = (uint32_t)x * 374761393UL + (uint32_t)y * 668265263UL;

	h = (h ^ (h >> 13)) * 1274126177UL;
	return (int32_t)((h >> 16) & 255);
}

static int32_t noise(int32_t x, int32_t y, int bits)    /* 0..255, one lattice step per 2^bits */
{
	int32_t ix = x >> bits, iy = y >> bits, mask = (1 << bits) - 1;
	int32_t fx = x & mask, fy = y & mask;
	int32_t a = (lattice(ix, iy) << bits) + (lattice(ix + 1, iy) - lattice(ix, iy)) * fx;
	int32_t b = (lattice(ix, iy + 1) << bits)
	          + (lattice(ix + 1, iy + 1) - lattice(ix, iy + 1)) * fx;

	return ((a << bits) + (b - a) * fy) >> (2 * bits);
}

static int in_field(int i, int j)
{
	return i >= FX0 && i <= FX1 && j >= FY0 && j <= FY1;
}

static int32_t height(int i, int j)                     /* metres, at a grid corner */
{
	int32_t inland = i - 8, h;

	if (in_field(i, j))
		return FIELD_Z;
	if (inland <= 0)
		return 0;
	h = inland * 2 + noise(i, j, 1) * inland / 40;
	if (i > 20)
		h += (i - 20) * noise(i + 50, j, 2) / 6;
	return h;
}

static void ground_color(const mesh_t *m, face_t *f)
{
	int32_t low = 32767, high = 0;
	int i, ramp;

	for (i = 0; i < f->count; i++) {
		int32_t z = m->vert[m->index[f->first + i]].z >> m->scale;

		if (z < low)
			low = z;
		if (z > high)
			high = z;
	}
	if (high == 0) {
		f->color = COLOR(RAMP_WATER, 9);
		return;
	}
	ramp = low == 0 ? RAMP_SAND : low > 170 ? RAMP_MOOR : low > 70 ? RAMP_FOREST : RAMP_GRASS;
	f->color = (uint16_t)COLOR(ramp, shade(m, f));
}

static uint16_t corner(int i, int j)
{
	return (uint16_t)(j * (GRID + 1) + i);
}

static void add_rect(mesh_t *m, const rect_t *r)
{
	face_t *f = add_face(m, m->faces + m->decals++);

	f->color = r->color;
	add_corner(m, f, add_vert(m, r->x, r->y, FIELD_Z));
	add_corner(m, f, add_vert(m, r->x + r->w, r->y, FIELD_Z));
	add_corner(m, f, add_vert(m, r->x + r->w, r->y + r->h, FIELD_Z));
	add_corner(m, f, add_vert(m, r->x, r->y + r->h, FIELD_Z));
}

static int build_ground(mesh_t *m)
{
	uint32_t cells = GRID * GRID - (FX1 - FX0) * (FY1 - FY0);
	uint32_t decals = MARKINGS + DASHES;
	face_t *f;
	int i, j;

	m->scale = GROUND_SCALE;
	if (!mesh_alloc(m, (GRID + 1) * (GRID + 1) + decals * 4, cells * 2 + 1 + decals,
	                cells * 6 + AIRFIELD_EDGE + decals * 4))
		return 0;
	for (j = 0; j <= GRID; j++)
		for (i = 0; i <= GRID; i++)
			add_vert(m, i * CELL - HALF, j * CELL - HALF, height(i, j));
	for (j = 0; j < GRID; j++)
		for (i = 0; i < GRID; i++) {
			if (i >= FX0 && i < FX1 && j >= FY0 && j < FY1)
				continue;
			f = add_face(m, m->faces++);
			add_corner(m, f, corner(i, j));
			add_corner(m, f, corner(i + 1, j));
			add_corner(m, f, corner(i + 1, j + 1));
			ground_color(m, f);
			f = add_face(m, m->faces++);
			add_corner(m, f, corner(i, j));
			add_corner(m, f, corner(i + 1, j + 1));
			add_corner(m, f, corner(i, j + 1));
			ground_color(m, f);
		}
	/* The airfield is one face. It has every grid corner on its edge, so that its
	 * neighbours' edges match it exactly. */
	f = add_face(m, m->faces++);
	for (i = FX0; i < FX1; i++)
		add_corner(m, f, corner(i, FY0));
	for (j = FY0; j < FY1; j++)
		add_corner(m, f, corner(FX1, j));
	for (i = FX1; i > FX0; i--)
		add_corner(m, f, corner(i, FY1));
	for (j = FY1; j > FY0; j--)
		add_corner(m, f, corner(FX0, j));
	f->color = COLOR(RAMP_GRASS, 11);
	f->decal = m->faces;
	f->decals = (uint16_t)decals;
	for (i = 0; i < (int)MARKINGS; i++)
		add_rect(m, &markings[i]);
	for (i = 0; i < DASHES; i++) {
		rect_t r = { -1, 0, 2, 30, COLOR(RAMP_GREY, 13) };

		r.y = (int16_t)(-1070 + i * 60);
		add_rect(m, &r);
	}
	return 1;
}

static int build_boxes(mesh_t *m)
{
	/* corner bits: 1 = x, 2 = y, 4 = z */
	static const uint8_t side[5][4] = {
		{ 0, 1, 5, 4 }, { 1, 3, 7, 5 }, { 3, 2, 6, 7 }, { 2, 0, 4, 6 }, { 4, 5, 7, 6 }
	};
	uint32_t b;
	int i, k;

	m->scale = BUILDING_SCALE;
	if (!mesh_alloc(m, BOXES * 8, BOXES * 5, BOXES * 20))
		return 0;
	for (b = 0; b < BOXES; b++) {
		const box_t *o = &boxes[b];
		uint16_t v0 = (uint16_t)m->verts;

		for (i = 0; i < 8; i++)
			add_vert(m, o->x + (i & 1 ? o->w : 0), o->y + (i & 2 ? o->d : 0),
			         i & 4 ? o->h : 0);
		for (k = 0; k < 5; k++) {
			face_t *f = add_face(m, m->faces++);

			for (i = 0; i < 4; i++)
				add_corner(m, f, (uint16_t)(v0 + side[k][i]));
			f->color = (uint16_t)COLOR(o->ramp, shade(m, f));
		}
	}
	return 1;
}

const scene_t *testscene_open(void)
{
	objects[0].radius = FIX8(6000);
	objects[1].origin.z = FIX8(FIELD_Z);
	objects[1].radius = FIX8(600);
	if (build_ground(&objects[0].lod[0]) && build_boxes(&objects[1].lod[0])) {
		mesh_finish(&objects[0].lod[0]);
		mesh_finish(&objects[1].lod[0]);
		return &scene;
	}
	testscene_close();
	return NULL;
}

void testscene_close(void)
{
	static const object_t empty;
	int i;

	for (i = 0; i < 2; i++) {
		free(objects[i].lod[0].vert);
		free(objects[i].lod[0].face);
		free(objects[i].lod[0].index);
		objects[i] = empty;
	}
}

/* ---- cameras --------------------------------------------------------------- */

static void set(camera_t *c, int32_t x, int32_t y, int32_t z, int heading, int pitch, int roll)
{
	c->pos.x = FIX8(x);
	c->pos.y = FIX8(y);
	c->pos.z = FIX8(z);
	c->heading = DEG(heading);
	c->pitch = DEG(pitch);
	c->roll = DEG(roll);
}

void testscene_start(camera_t *cam)
{
	set(cam, 0, -1180, FIELD_Z + 2, 0, 0, 0);
}

void testscene_pose(int n, camera_t *cam)
{
	static const int16_t fixed[][6] = {
		{ 0, -1180, 7, 0, 0, 0 },               /* on the threshold */
		{ 0, -2800, 150, 0, -4, 0 },            /* final approach */
		{ 900, -900, 220, -45, -10, -30 },      /* banked over the field */
		{ 300, -300, 12, 45, 3, 0 },            /* in front of the hangars */
		{ 0, 0, 900, 0, -90, 0 },               /* straight down */
		{ 0, 0, 300, 90, 90, 0 },               /* straight up */
		{ 0, -1500, 400, 10, -10, 180 },        /* inverted */
		{ -3500, 0, 60, 90, 2, 0 },             /* from the sea to the hills */
		{ 392, -180, 10, 0, 0, 0 },             /* inside a hangar */
		{ -9000, -9000, 1500, 45, -8, 0 },      /* the whole of it, from outside */
		{ 3000, 3000, 2500, 200, -30, 90 },     /* knife edge */
		{ 0, 1300, 6, 180, 0, 5 },              /* low, other end */
	};
	int count = (int)(sizeof fixed / sizeof fixed[0]);

	if (n < count) {
		const int16_t *p = fixed[n];

		set(cam, p[0], p[1], p[2], p[3], p[4], p[5]);
		return;
	}
	/* the rest are arbitrary, down to the last bit of every value */
	cam->pos.x = (lattice(n, 1) - 128) * 7000 + lattice(n, 2);
	cam->pos.y = (lattice(n, 3) - 128) * 7000 + lattice(n, 4);
	cam->pos.z = FIX8(400) + lattice(n, 5) * 1200 + lattice(n, 6);
	cam->heading = (angle_t)(lattice(n, 7) * 257 + lattice(n, 8));
	cam->pitch = (angle_t)((lattice(n, 9) - 160) * 64 + lattice(n, 10));
	cam->roll = (angle_t)((lattice(n, 11) - 128) * 200);
}
