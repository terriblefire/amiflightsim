#include <stdlib.h>
#include <string.h>

#include "render/points.h"

/* Depth buckets: the exponent of z and its top KEY_BITS bits, so near faces are
 * told apart by centimetres and far ones by hundreds of metres. */
#define KEY_BITS 6
#define BUCKETS  (32 << KEY_BITS)

/* An object in view, at the level of detail chosen for it. */
typedef struct {
	const mesh_t *mesh;
	const vec3 *place;              /* its origin in the world */
	const matrix_t *turn;
	rvert *vert;
	cvec origin;                    /* in camera space */
	int decals_ready;               /* their vertices are transformed too */
} shown;

typedef struct entry {
	struct entry *next;
	const face_t *face;
	shown *in;
} entry;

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
static entry *entries, *bucket[BUCKETS];
static cvec *clip_a, *clip_b;
static spt *corners;

static const object_t *object_at(uint32_t i)
{
	return i < scene->objects ? &scene->object[i] : &mover[i - scene->objects].object;
}

int render_open(const scene_t *s, const mover_t *moving, uint32_t count)
{
	uint32_t nv = 0, nf = 0, most = 0, i, j, l;

	scene = s;
	mover = moving;
	movers = count;
	for (i = 0; i < s->objects + movers; i++) {
		uint32_t v = 0, f = 0;          /* of its largest level: only one is drawn */

		for (l = 0; l < LODS; l++) {
			const mesh_t *m = &object_at(i)->lod[l];

			if (m->verts > v)
				v = m->verts;
			if (m->faces > f)
				f = m->faces;
			for (j = 0; j < m->faces + m->decals; j++)
				if (m->face[j].count > most)
					most = m->face[j].count;
		}
		nv += v;
		nf += f;
	}
	most += CLIP_PLANES;            /* each plane adds at most one corner */
	visible = malloc((s->objects + movers) * sizeof *visible);
	verts = malloc(nv * sizeof *verts);
	entries = malloc(nf * sizeof *entries);
	clip_a = malloc(most * sizeof *clip_a);
	clip_b = malloc(most * sizeof *clip_b);
	corners = malloc(most * sizeof *corners);
	turned = malloc((movers + 1) * sizeof *turned);
	if (turned && visible && verts && entries && clip_a && clip_b && corners)
		return 1;
	render_close();
	return 0;
}

void render_close(void)
{
	free(visible);
	free(verts);
	free(entries);
	free(clip_a);
	free(clip_b);
	free(corners);
	free(turned);
	turned = NULL;
	visible = NULL;
	verts = NULL;
	entries = NULL;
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
	 * slope's length: under 1 + 3/16, and under 1 + 1/16 for top and bottom. */
	p.x = labs(t->x) - r - r / 16 * 3;
	p.y = labs(t->y) - r - r / 16;
	p.z = t->z;
	if (p.z + r < NEAR_Z)
		return 0;
	if (p.z < 0)
		return p.x < 0 && p.y < 0;
	return p.x <= fx_mul14(p.z, 10240) && p.y <= fx_mul14(p.z, 4352);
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
		transform_points(s->mesh->vert + first, s->turn, s->vert + first, &s->origin,
		                 6 + s->mesh->scale, n);
	r_stats.vertices += n;
}

static unsigned depth_key(uint32_t z)
{
	int e = 31 - __builtin_clz((unsigned)z);        /* z >= NEAR_Z, so e >= KEY_BITS */

	return ((unsigned)e << KEY_BITS) | ((z >> (e - KEY_BITS)) & ((1u << KEY_BITS) - 1));
}

/* Drawing order only: this puts a skirt behind everything it could wrongly cover. */
#define SKIRT_BACK FIX8(2000)

void render_prepare(const camera_t *cam)
{
	entry *e = entries;
	rvert *end = verts;
	shown *s = visible;
	uint32_t i;

	memset(&r_stats, 0, sizeof r_stats);
	memset(bucket, 0, sizeof bucket);
	camera_matrix(&view, cam);
	eye = cam->pos;
	for (i = 0; i < scene->objects + movers; i++) {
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
		s->vert = end;
		s->origin = t;
		s->decals_ready = 0;
		transform(s, 0, s->mesh->ground_verts);
		end += s->mesh->verts;
		s++;
		r_stats.objects++;
	}
	/* Backwards, because a bucket is last in, first out: faces of equal depth are then
	 * drawn in scene order. The depth is the farthest corner's, so ground goes down
	 * before what stands on it. */
	while (s-- > visible) {
		const mesh_t *mesh = s->mesh;
		const face_t *f = mesh->face + mesh->faces;

		end = s->vert;
		while (f-- > mesh->face) {
			const uint16_t *ix = mesh->index + f->first;
			int all = 31;
			unsigned key;
			int32_t far_z = 0;
			int n;

			for (n = f->count; n; n--) {
				const rvert *v = &end[*ix++];

				all &= v->s.x;
				if (v->c.z > far_z)
					far_z = v->c.z;
			}
			if (all)
				continue;       /* all of it is outside one plane */
			if (f->color & FACE_SKIRT)
				far_z += SKIRT_BACK;
			key = depth_key((uint32_t)far_z);
			e->face = f;
			e->in = s;
			e->next = bucket[key];
			bucket[key] = e++;
		}
	}
}

static void light(uint8_t *frame, const shown *s, const face_t *f)
{
	int i = s->mesh->index[f->first], unit = 256 >> s->mesh->scale;
	const vtx16 *p = &s->mesh->vert[i];
	rvert *v = &s->vert[i];
	vec3 at;

	if (v->s.x < 0) {
		if (CODE(v))
			return;
		project(&v->s, &v->c);
	}
	at.x = s->place->x + p->x * unit;
	at.y = s->place->y + p->y * unit;
	at.z = s->place->z + p->z * unit;
	draw_light(frame, &v->s, v->c.z, f, &at, &eye, &view);
}

/* Returns a FILL_ code. Off the screen counts as empty. */
static int draw_face(uint8_t *frame, const shown *s, const face_t *f)
{
	const uint16_t *ix = s->mesh->index + f->first;
	rvert *verts_of = s->vert;
	spt *to = corners;
	int any = 0, all = 31, n = f->count, i;

	if (n == 1) {
		light(frame, s, f);
		return FILL_EMPTY;
	}

	/* as if all of it were in view, until a corner turns out not to be */
	for (i = n; i; i--) {
		rvert *v = &verts_of[*ix++];

		if (v->s.x < 0) {               /* not projected yet */
			int code = CODE(v);

			if (code) {
				any = 1;
				break;
			}
			project(&v->s, &v->c);
		}
		*to++ = v->s;
	}
	if (any) {
		const cvec *out;

		ix = s->mesh->index + f->first;
		for (any = 0, i = 0; i < n; i++) {
			const rvert *v = &verts_of[ix[i]];
			int code = v->s.x < 0 ? CODE(v) : 0;

			any |= code;
			all &= code;
		}
		if (all)
			return FILL_EMPTY;

		for (i = 0; i < n; i++)
			clip_a[i] = s->vert[ix[i]].c;
		n = clip_face(clip_a, clip_b, n, (unsigned)any, &out);
		if (n < 3)
			return FILL_EMPTY;
		for (i = 0; i < n; i++)
			project(&corners[i], &out[i]);
		r_stats.clipped++;
	}
	return fill_poly(frame, corners, n, (uint8_t)f->color);
}

static void draw_decals(uint8_t *frame, shown *s, const face_t *host)
{
	const mesh_t *m = s->mesh;
	int i;

	if (!s->decals_ready) {
		transform(s, m->ground_verts, m->verts - m->ground_verts);
		s->decals_ready = 1;
	}
	for (i = 0; i < host->decals; i++)
		draw_face(frame, s, m->face + host->decal + i);
}

void render_draw(uint8_t *frame)
{
	int key;

	draw_sky(frame, &view);
	for (key = BUCKETS; key-- > 0; ) {
		const entry *e;

		for (e = bucket[key]; e; e = e->next)
			if (draw_face(frame, e->in, e->face) == FILL_DONE && e->face->decals)
				draw_decals(frame, e->in, e->face);
	}
}
