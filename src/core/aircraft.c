#include "core/aircraft.h"
#include "core/palette.h"

#define SCALE 4                         /* sixteenths of a metre */
#define VERTS 72
#define FACES 64

/* Every part is drawn between rings of four corners, from low to high along one axis: at[0]
 * is where, then the least and most along the next axis and along the one after that (x is
 * followed by y, y by z, z by x). In tenths of a metre. */
typedef struct {
	int8_t axis, rings;
	uint8_t ramp;
	int16_t at[4][5];
} part_t;

#define PARTS 5
static const part_t parts[LOOKS][PARTS] = {
	[LOOK_HIGH_WING] = {
		{ 1, 4, RAMP_GREY, { { -52, 1, 5, -1, 1 }, { -12, -6, 9, -5, 5 }, { 10, -6, 9, -5, 5 }, { 26, -5, 3, -4, 4 } } },
		{ 0, 2, RAMP_GREY, { { -55, -6, 7, 9, 11 }, { 55, -6, 7, 9, 11 } } },
		{ 0, 2, RAMP_GREY, { { -17, -52, -43, 3, 4 }, { 17, -52, -43, 3, 4 } } },
		{ 2, 2, RAMP_SIGNAL, { { 4, -1, 1, -52, -36 }, { 18, -1, 1, -54, -46 } } },
		{ 0, 2, RAMP_TARMAC, { { -11, -4, 0, -12, -7 }, { 11, -4, 0, -12, -7 } } },
	},
	[LOOK_LOW_WING] = {
		{ 1, 4, RAMP_GREY, { { -48, 1, 5, -1, 1 }, { -12, -5, 9, -5, 5 }, { 6, -5, 9, -5, 5 }, { 25, -5, 3, -4, 4 } } },
		{ 0, 2, RAMP_GREY, { { -53, -8, 7, -5, -3 }, { 53, -8, 7, -5, -3 } } },
		{ 0, 2, RAMP_GREY, { { -19, -49, -41, 2, 3 }, { 19, -49, -41, 2, 3 } } },
		{ 2, 2, RAMP_WATER, { { 4, -1, 1, -48, -34 }, { 16, -1, 1, -50, -43 } } },
		{ 0, 2, RAMP_TARMAC, { { -15, -4, 0, -11, -6 }, { 15, -4, 0, -11, -6 } } },
	},
	[LOOK_JET] = {
		{ 1, 4, RAMP_GREY, { { -175, 8, 14, -3, 3 }, { -90, -17, 20, -19, 19 }, { 125, -17, 20, -19, 19 }, { 160, -8, 4, -7, 7 } } },
		{ 0, 3, RAMP_GREY, { { -170, -60, -44, -4, -1 }, { 0, -30, 40, -15, -9 }, { 170, -60, -44, -4, -1 } } },
		{ 0, 2, RAMP_GREY, { { -70, -172, -156, 9, 11 }, { 70, -172, -156, 9, 11 } } },
		{ 2, 2, RAMP_WATER, { { 14, -2, 2, -170, -110 }, { 85, -2, 2, -182, -160 } } },
		{ 0, 2, RAMP_TARMAC, { { -30, -12, 0, -30, -16 }, { 30, -12, 0, -30, -16 } } },
	},
	[LOOK_PROP] = {
		{ 1, 4, RAMP_GREY, { { -130, 6, 12, -2, 2 }, { -70, -14, 14, -14, 14 }, { 90, -14, 14, -14, 14 }, { 122, -8, 3, -6, 6 } } },
		{ 0, 2, RAMP_GREY, { { -135, -8, 10, 14, 17 }, { 135, -8, 10, 14, 17 } } },
		{ 0, 2, RAMP_GREY, { { -36, -132, -118, 52, 54 }, { 36, -132, -118, 52, 54 } } },
		{ 2, 2, RAMP_ROOF, { { 11, -2, 2, -128, -90 }, { 54, -2, 2, -134, -116 } } },
		{ 0, 2, RAMP_TARMAC, { { -20, -10, 2, -24, -14 }, { 20, -10, 2, -24, -14 } } },
	},
};
/* The wide one is a bigger jet. Tenths of its drawing's size, of a metre to the wheels; metres. */
static const struct { int parts, tenths, wheels, radius; } size[LOOKS] = {
	{ LOOK_HIGH_WING, 10, 12, 8 }, { LOOK_LOW_WING, 10, 11, 8 }, { LOOK_JET, 10, 30, 26 }, { LOOK_PROP, 10, 24, 20 }, { LOOK_JET, 17, 51, 44 },
};

static mesh_t mesh[LOOKS];
static vtx16 vert[LOOKS][VERTS];
static face_t face[LOOKS][FACES];
static uint16_t corner[LOOKS][FACES * 4];

static face_t *add_face(mesh_t *m, int count, int color)
{
	face_t *f = &m->face[m->faces++];

	f->first = m->indices;
	f->count = (uint16_t)count;
	f->color = (uint16_t)color;
	m->indices += (uint32_t)count;
	return f;
}

/* outward: the axis it faces along, `up` whether towards more of it */
static void add_quad(mesh_t *m, const part_t *p, int outward, int up, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
	/* the sun is high; the red to green ramp is no shading, and one red will do */
	const int shade = p->ramp == RAMP_SIGNAL ? 0 : outward == 2 ? (up ? 15 : 6) : outward == 0 ? 11 : 9;
	const face_t *f = add_face(m, 4, COLOR(p->ramp, shade));
	uint16_t *ix = m->index + f->first;

	ix[0] = (uint16_t)a;
	ix[1] = (uint16_t)b;
	ix[2] = (uint16_t)c;
	ix[3] = (uint16_t)d;
}

static void add_part(mesh_t *m, const part_t *p, int tenths)
{
	const int next = (p->axis + 1) % 3, after = (p->axis + 2) % 3;
	const uint32_t first = m->verts, last = first + 4 * (uint32_t)(p->rings - 1);
	uint32_t v;
	int k, i;

	for (k = 0; k < p->rings; k++)
		for (i = 0; i < 4; i++) {
			const int16_t *at = p->at[k];
			int16_t to[3];

			to[p->axis] = at[0];
			to[next] = at[i == 1 || i == 2 ? 2 : 1];
			to[after] = at[i >= 2 ? 4 : 3];
			m->vert[m->verts].x = (int16_t)(to[0] * tenths * (1 << SCALE) / 100);
			m->vert[m->verts].y = (int16_t)(to[1] * tenths * (1 << SCALE) / 100);
			m->vert[m->verts++].z = (int16_t)(to[2] * tenths * (1 << SCALE) / 100);
		}
	for (v = first; v < last; v += 4)
		for (i = 0; i < 4; i++) {
			const uint32_t j = (uint32_t)(i + 1) % 4;

			add_quad(m, p, i & 1 ? next : after, i == 1 || i == 2, v + (uint32_t)i, v + j, v + 4 + j, v + 4 + (uint32_t)i);
		}
	add_quad(m, p, p->axis, 1, last, last + 1, last + 2, last + 3);
	add_quad(m, p, p->axis, 0, first + 3, first + 2, first + 1, first);
}

const mesh_t *aircraft_mesh(int look)
{
	mesh_t *m = &mesh[look];
	int i;

	if (m->faces)
		return m;
	m->scale = SCALE;
	m->vert = vert[look];
	m->face = face[look];
	m->index = corner[look];
	for (i = 0; i < PARTS; i++)
		add_part(m, &parts[size[look].parts][i], size[look].tenths);
	/* a white light on the fin, which shows it from afar */
	m->index[add_face(m, 1, COLOR(RAMP_GREY, 15))->first] = (uint16_t)(m->verts - 9);
	mesh_finish(m);
	return m;
}

fix8 aircraft_wheels(int look) { return size[look].wheels * 256 / 10; }
fix8 aircraft_radius(int look) { return FIX8(size[look].radius); }
