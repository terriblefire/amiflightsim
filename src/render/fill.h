/* The polygon filler: C on the Mac, assembly on the Amiga. */
#ifndef RENDER_FILL_H
#define RENDER_FILL_H

#include "render/render.h"

#ifdef __m68k__
#define REG(r) __asm(r)
#else
#define REG(r)
#endif

enum { FILL_BACK, FILL_EMPTY, FILL_DONE };      /* seen from behind; covers no pixel; drawn */

/* Fill a convex polygon of n (3 or more) corners, all of them inside the 3D window; it is
 * drawn if its corners go anticlockwise on the screen. A pixel belongs to the polygon that
 * holds its centre, with ties going one way, so polygons sharing an edge leave no gap and
 * never overlap. Counts what it draws in r_stats. */
int fill_poly(uint8_t *frame REG("a0"), const spt *p REG("a1"), int32_t n REG("d0"), uint32_t color REG("d1"));

/* The same for one that is known to be seen from the front. */
int fill_front(uint8_t *frame REG("a0"), const spt *p REG("a1"), int32_t n REG("d0"), uint32_t color REG("d1"));

/* Twice the area of a polygon on the screen; one seen from the front has a negative one. */
static inline int32_t screen_area(const spt *p, int n)
{
	int16_t ax = p[n - 1].x, ay = p[n - 1].y;
	int32_t sum = 0;

	do {
		int16_t bx = p->x, by = p->y;

		sum += ax * by - bx * ay;
		ax = bx;
		ay = by;
		p++;
	} while (--n);
	return sum;
}

#endif
