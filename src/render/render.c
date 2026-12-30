#include <stdlib.h>
#include <string.h>

#include "render/poly.h"

/* They are kept in blocks, more of them when a view needs more than any before it. */
typedef struct block {
	struct block *next;
	size_t size;
	char room[];
} block;
#define BLOCK 65536

render_stats r_stats;
uint32_t r_time;

static const scene_t *scene;
static const mover_t *mover;
static uint32_t movers;
static matrix_t *turned;                /* one for each mover */
static matrix_t view;
static vec3 eye;
static shown *visible;
static rvert *verts;
static rside *sides;
poly *r_bucket[BUCKETS];
static block *blocks, *filling;         /* all of them, and the one in use */
static char *room, *room_end;           /* left in it */
static cvec *clip_a, *clip_b;
static spt *corners;

static const object_t *object_at(uint32_t i)
{
	return i < scene->objects ? &scene->object[i] : &mover[i - scene->objects].object;
}

int render_open(const scene_t *s, const mover_t *moving, uint32_t count)
{
	uint32_t nv = 0, most = 0, i, j, l;

	scene = s;
	mover = moving;
	movers = count;
	for (i = 0; i < s->objects + movers; i++) {
		uint32_t v = 0;                 /* of its largest level: only one is drawn */

		for (l = 0; l < LODS; l++) {
			const mesh_t *m = &object_at(i)->lod[l];

			if (m->verts > v)
				v = m->verts;
			for (j = 0; j < m->faces + m->decals; j++)
				if (m->face[j].count > most)
					most = m->face[j].count;
		}
		nv += v;
	}
	most += CLIP_PLANES;            /* each plane adds at most one corner */
	visible = malloc((s->objects + movers) * sizeof *visible);
	verts = malloc(nv * sizeof *verts);
	sides = malloc(nv * sizeof *sides);
	clip_a = malloc(most * sizeof *clip_a);
	clip_b = malloc(most * sizeof *clip_b);
	corners = malloc(most * sizeof *corners);
	turned = malloc((movers + 1) * sizeof *turned);
	if (turned && visible && verts && sides && clip_a && clip_b && corners)
		return 1;
	render_close();
	return 0;
}

void render_close(void)
{
	while (blocks) {
		block *b = blocks;

		blocks = b->next;
		free(b);
	}
	room = room_end = NULL;
	free(visible);
	free(verts);
	free(sides);
	free(clip_a);
	free(clip_b);
	free(corners);
	free(turned);
	turned = NULL;
	visible = NULL;
	verts = NULL;
	sides = NULL;
	clip_a = clip_b = NULL;
	corners = NULL;
}

/* The object's origin in camera space, or 0 if none of the object can be in view. */
static int locate(cvec *t, const object_t *o, const vec3 *d)
{
	int32_t *axis[3], r = o->radius;
	cvec p;
	int i;

	axis[0] = &t->x;
	axis[1] = &t->y;
	axis[2] = &t->z;
	for (i = 0; i < 3; i++)
		*axis[i] = fx_mul14(d->x, view.m[i][0]) + fx_mul14(d->y, view.m[i][1])
		         + fx_mul14(d->z, view.m[i][2]);
	/* The view's edge planes slope, so the sphere's distance to them grows by the
	 * slope's length: under 1 + 3/16, and under 1 + 1/8 for top and bottom. */
	p.x = labs(t->x) - r - r / 16 * 3;
	p.y = labs(t->y) - r - r / 8;
	p.z = t->z;
	if (p.z + r < NEAR_Z)
		return 0;
	if (p.z < 0)
		return p.x < 0 && p.y < 0;
	return p.x <= fx_mul14(p.z, 10240) && p.y <= fx_mul14(p.z, 6144);
}

/* The level of detail for a distance over the ground (roughly: an octagon), -1 = too far. */
static int choose_lod(const vec3 *d, int detail)
{
	fix8 x = labs(d->x), y = labs(d->y), far_xy = x > y ? x + y / 2 : y + x / 2;
	int l;

	for (l = 0; l < LODS; l++)
		if (far_xy < scene->range[l] >> detail)
			return l;
	return -1;
}

/* n of an object's vertices, from the given one on */
static void transform(const shown *s, uint32_t first, uint32_t n)
{
	/* the shift takes Q14 * 2^-scale metres to fix8 */
	if (n)
		transform_points(s->mesh->vert + first, s->turn, s->vert + first, &s->origin, s->side + first,
		                 6 + s->mesh->scale, n);
	r_stats.vertices += n;
}

/* Room for that many bytes of polygons together, or 0 = out of memory. */
static int make_room(size_t bytes)
{
	block *b;

	if ((size_t)(room_end - room) >= bytes)
		return 1;
	for (b = filling ? filling->next : blocks; b && b->size < bytes; b = b->next)
		;
	if (!b) {
		const size_t size = bytes > BLOCK ? bytes : BLOCK;

		if (!(b = malloc(sizeof *b + size)))
			return 0;
		b->size = size;
		b->next = NULL;
		if (blocks) {
			block *last = blocks;

			while (last->next)
				last = last->next;
			last->next = b;
		} else
			blocks = b;
	}
	filling = b;
	room = b->room;
	room_end = room + b->size;
	return 1;
}

int face_corners(spt *to, const shown *s, const face_t *f)
{
	const uint16_t *ix = s->mesh->index + f->first;
	const cvec *out;
	int n = f->count, any = 0, all = 31, i;

	for (i = 0; i < n; i++) {
		const rvert *v = &s->vert[ix[i]];
		const int code = CODE(v);

		any |= code;
		all &= code;
		to[i] = v->s;
	}
	if (all)
		return 0;
	if (!any)
		return n;
	for (i = 0; i < n; i++) {
		const rside *side = &s->side[ix[i]];

		clip_a[i].x = side->x;
		clip_a[i].y = side->y;
		clip_a[i].z = s->vert[ix[i]].z;
	}
	n = clip_face(clip_a, clip_b, n, (unsigned)any, &out);
	if (n < 3)
		return 0;
	for (i = n; i; i--)
		project(to++, out++);
	r_stats.clipped++;
	return n;
}

void render_prepare(const camera_t *cam)
{
	uint32_t used = 0;
	shown *s = visible;
	uint32_t i;

	memset(&r_stats, 0, sizeof r_stats);
	memset(r_bucket, 0, sizeof r_bucket);
	camera_matrix(&view, cam);
	eye = cam->pos;
	filling = NULL;
	room = room_end = NULL;
	/* From the last object to the first, for the buckets as above. Each is sorted straight
	 * after its vertices are transformed, while the processor still has them in its cache. */
	for (i = scene->objects + movers; i-- > 0; ) {
		const object_t *o = object_at(i);
		const mover_t *m = i < scene->objects ? NULL : &mover[i - scene->objects];
		const vec3 *at = m ? &m->at.pos : &o->origin;
		vec3 d;
		cvec t;
		int l;

		d.x = at->x - cam->pos.x;
		d.y = at->y - cam->pos.y;
		d.z = at->z - cam->pos.z;
		if (m && !m->shown)
			continue;
		if ((l = choose_lod(&d, (int)o->detail)) < 0 || !locate(&t, o, &d))
			continue;
		if (!o->lod[l].faces)
			continue;               /* too far for this one to have anything to show */
		s->mesh = &o->lod[l];
		s->place = at;
		s->turn = &view;
		if (m) {
			turned_matrix(&turned[m - mover], &view, &m->at);
			s->turn = &turned[m - mover];
		}
		s->vert = verts + used;
		s->side = sides + used;
		s->origin = t;
		s->decals_ready = 0;
		transform(s, 0, s->mesh->ground_verts);
		if (make_room(s->mesh->faces * POLY_SIZE(CLIP_PLANES + 1) + s->mesh->indices * sizeof(spt)))
			room = sort_faces(s, room);
		used += s->mesh->verts;
		s++;
		r_stats.objects++;
	}
}

static void light(uint8_t *frame, const spt *seen, const shown *s, const face_t *f)
{
	int i = s->mesh->index[f->first], unit = 256 >> s->mesh->scale;
	const vtx16 *p = &s->mesh->vert[i];
	vec3 at;

	at.x = s->place->x + p->x * unit;
	at.y = s->place->y + p->y * unit;
	at.z = s->place->z + p->z * unit;
	draw_light(frame, seen, s->vert[i].z, f, &at, &eye, &view);
}

static void draw_decals(uint8_t *frame, shown *s, const face_t *host)
{
	const mesh_t *m = s->mesh;
	const face_t *f = m->face + host->decal;
	int i, n;

	if (!s->decals_ready) {
		transform(s, m->ground_verts, m->verts - m->ground_verts);
		s->decals_ready = 1;
	}
	for (i = host->decals; i; i--, f++)
		if ((n = face_corners(corners, s, f)) == 1)
			light(frame, corners, s, f);
		else if (n)
			fill_poly(frame, corners, n, f->color & 255);
}

void render_draw(uint8_t *frame)
{
	int key;

	draw_sky(frame, &view);
	for (key = BUCKETS; key-- > 0; ) {
		const poly *p;

		for (p = r_bucket[key]; p; p = p->next)
			if (p->count == 1)
				light(frame, p->at, p->in, p->face);
			else if (fill_front(frame, p->at, p->count, p->color & 255) == FILL_DONE && p->face->decals)
				draw_decals(frame, p->in, p->face);
	}
}
