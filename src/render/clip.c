#include "render/render.h"

/* half the window over the focal length, times z (points.s has these too) */
#define EDGE_X(z)  (((z) * 5) >> 3)
#define EDGE_Y(z)  (((z) * 17) >> 6)
_Static_assert(SCREEN_W / 2 * 8 == 5 << FOCAL_BITS, "EDGE_X is for another window");
_Static_assert(VIEW_H / 2 * 64 == 17 << FOCAL_BITS, "EDGE_Y is for another window");

/* how far inside a plane a point is; negative = outside */
static int32_t distance(const cvec *v, int plane)
{
	switch (plane) {
	case 0:  return v->z - NEAR_Z;
	case 1:  return EDGE_X(v->z) + v->x;
	case 2:  return EDGE_X(v->z) - v->x;
	case 3:  return EDGE_Y(v->z) + v->y;
	default: return EDGE_Y(v->z) - v->y;
	}
}

unsigned clip_outcode(const cvec *v)
{
	int32_t ex = EDGE_X(v->z), ey = EDGE_Y(v->z);
	unsigned code = 0;

	if (v->z < NEAR_Z) code |= 1;
	if (ex + v->x < 0) code |= 2;
	if (ex - v->x < 0) code |= 4;
	if (ey + v->y < 0) code |= 8;
	if (ey - v->y < 0) code |= 16;
	return code;
}

/* Always worked out from the inside point, so that two faces sharing an edge get the
 * same crossing whichever way round each has it. */
static void crossing(cvec *out, const cvec *in, int32_t din, const cvec *ex, int32_t dex)
{
	int32_t t = fx_ratio15(din, din - dex);

	out->x = fx_lerp15(in->x, ex->x, t);
	out->y = fx_lerp15(in->y, ex->y, t);
	out->z = fx_lerp15(in->z, ex->z, t);
}

/* Clip the n corners in a against the planes in the mask, using b as the other buffer. */
int clip_face(cvec *a, cvec *b, int n, unsigned planes, const cvec **out)
{
	int plane;

	for (plane = 0; plane < CLIP_PLANES && n >= 3; plane++) {
		const cvec *prev;
		cvec *dst = b, *swap;
		int32_t dprev;
		int i;

		if (!(planes & (1u << plane)))
			continue;
		prev = &a[n - 1];
		dprev = distance(prev, plane);
		for (i = 0; i < n; i++) {
			const cvec *cur = &a[i];
			int32_t dcur = distance(cur, plane);

			if (dprev >= 0 && dcur < 0)
				crossing(dst++, prev, dprev, cur, dcur);
			else if (dprev < 0 && dcur >= 0)
				crossing(dst++, cur, dcur, prev, dprev);
			if (dcur >= 0)
				*dst++ = *cur;
			prev = cur;
			dprev = dcur;
		}
		n = (int)(dst - b);
		swap = a;
		a = b;
		b = swap;
	}
	*out = a;
	return n;
}

static int32_t clamp(int32_t v, int32_t max)
{
	return v < 0 ? 0 : v > max ? max : v;
}

/* Only for points inside the view: the clamp takes off no more than rounding. */
void project(spt *out, const cvec *v)
{
	int32_t x = v->x, y = v->y, z = v->z;

	if (z < NEAR_Z)
		z = NEAR_Z;
	if (z >= 0x8000) {
		int shift = 17 - __builtin_clz((unsigned)z);

		z >>= shift;
		x >>= shift;
		y >>= shift;
	}
	out->x = (int16_t)clamp(SCREEN_W / 2 * 16 + x * (16 << FOCAL_BITS) / z, SCREEN_W * 16);
	out->y = (int16_t)clamp(VIEW_H / 2 * 16 - y * (16 << FOCAL_BITS) / z, VIEW_H * 16);
}
