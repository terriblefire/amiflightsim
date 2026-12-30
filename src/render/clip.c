#include "render/render.h"

/* half the window over the focal length, times z (points.s has these too) */
#define EDGE_X(z)  (((z) * 5) >> 3)
#define EDGE_Y(z)  (((z) * 3) >> 3)
_Static_assert(SCREEN_W / 2 * 8 == 5 << FOCAL_BITS, "EDGE_X is for another window");
_Static_assert(VIEW_H / 2 * 8 == 3 << FOCAL_BITS, "EDGE_Y is for another window");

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

/* How far inside a plane a point is; negative = outside. */
static inline int32_t distance(const cvec *v, int plane)
{
	switch (plane) {
	case 0:  return v->z - NEAR_Z;
	case 1:  return EDGE_X(v->z) + v->x;
	case 2:  return EDGE_X(v->z) - v->x;
	case 3:  return EDGE_Y(v->z) + v->y;
	default: return EDGE_Y(v->z) - v->y;
	}
}

/* Always worked out from the inside point, so that two faces sharing an edge get the
 * same crossing whichever way round each has it. */
static inline void crossing(cvec *out, const cvec *in, int32_t din, const cvec *ex, int32_t dex)
{
	const int32_t t = fx_ratio15(din, din - dex);

	out->x = fx_lerp15(in->x, ex->x, t);
	out->y = fx_lerp15(in->y, ex->y, t);
	out->z = fx_lerp15(in->z, ex->z, t);
}

/* The n corners in a against one plane, to b; returns how many are left. Written out for
 * each plane by the compiler. */
static inline __attribute__((always_inline)) int clip_plane(const cvec *a, cvec *b, int n, int plane)
{
	const cvec *prev = &a[n - 1];
	int32_t dprev = distance(prev, plane);
	cvec *dst = b;

	do {
		const int32_t d = distance(a, plane);

		if (d >= 0) {
			if (dprev < 0)
				crossing(dst++, a, d, prev, dprev);
			*dst++ = *a;
		} else if (dprev >= 0)
			crossing(dst++, prev, dprev, a, d);
		prev = a++;
		dprev = d;
	} while (--n);
	return (int)(dst - b);
}

/* Clip the n corners in a against the planes in the mask, using b as the other buffer. */
int clip_face(cvec *a, cvec *b, int n, unsigned planes, const cvec **out)
{
	int plane;

	for (plane = 0; planes && n >= 3; plane++, planes >>= 1) {
		cvec *swap;

		if (!(planes & 1))
			continue;
		switch (plane) {
		case 0:  n = clip_plane(a, b, n, 0); break;
		case 1:  n = clip_plane(a, b, n, 1); break;
		case 2:  n = clip_plane(a, b, n, 2); break;
		case 3:  n = clip_plane(a, b, n, 3); break;
		default: n = clip_plane(a, b, n, 4); break;
		}
		swap = a;
		a = b;
		b = swap;
	}
	*out = a;
	return n;
}
