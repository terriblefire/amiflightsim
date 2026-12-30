/* The reference for src/amiga/fill.s, which must fill exactly the same pixels. */
#include <string.h>

#include "render/fill.h"

typedef struct {
	int vertex, end;                /* corner reached, first line below this edge */
	int32_t x, slope;               /* 16.16 pixels, x biased so that x >> 16 is the pixel */
} edge_t;

/* first line (or column) whose centre is at or after a 28.4 position */
#define FIRST(v)  (((v) + 7) >> 4)

/* Move to the edge that crosses the centre of line y. 0 = none left. */
static int next_edge(edge_t *e, const spt *p, int n, int step, int y)
{
	int tries;

	for (tries = 0; tries < n; tries++) {
		const spt *a = &p[e->vertex], *b;

		e->vertex += step;
		if (e->vertex == n)
			e->vertex = 0;
		else if (e->vertex < 0)
			e->vertex = n - 1;
		b = &p[e->vertex];
		e->end = FIRST(b->y);
		if (e->end > y) {
			e->slope = (b->x - a->x) * 65536 / (b->y - a->y);
			e->x = a->x * 4096 + ((e->slope * (y * 16 + 8 - a->y)) >> 4) + 0x7fff;
			return 1;
		}
	}
	return 0;
}

/* On each of `lines` lines, the pixels from left up to but not including right; then both
 * edges move by their slopes. Returns the number of pixels filled. */
static uint32_t fill_lines(uint8_t *row, int32_t left, int32_t right, int32_t left_slope,
                           int32_t right_slope, uint32_t color, int32_t lines)
{
	uint32_t pixels = 0;

	for (; lines; lines--, row += SCREEN_W) {
		int x = left >> 16, n = (right >> 16) - x;

		if (n > 0) {
			memset(row + x, (int)color, (size_t)n);
			pixels += (uint32_t)n;
		}
		left += left_slope;
		right += right_slope;
	}
	return pixels;
}

int fill_front(uint8_t *frame, const spt *p, int32_t n, uint32_t color)
{
	edge_t left, right;
	int16_t high = p->y, low = high;        /* on the screen, so high is the least y */
	int i, top = 0, y, last;

	for (i = 1; i < n; i++) {
		int16_t v = p[i].y;

		if (v < high) {
			high = v;
			top = i;
		} else if (v > low)
			low = v;
	}
	y = FIRST(high);
	last = FIRST(low);
	if (y == last)
		return FILL_EMPTY;
	r_stats.faces++;
	left.vertex = right.vertex = top;
	left.end = right.end = y;
	frame += y * SCREEN_W;
	while (y < last) {              /* once for each stretch between corners */
		int lines, end = last;

		if (left.end <= y && !next_edge(&left, p, n, 1, y))
			break;
		if (right.end <= y && !next_edge(&right, p, n, -1, y))
			break;
		if (left.end < end)
			end = left.end;
		if (right.end < end)
			end = right.end;
		lines = end - y;
		r_stats.pixels += fill_lines(frame, left.x, right.x, left.slope, right.slope, color, lines);
		if (end == last)
			break;
		left.x += left.slope * lines;
		right.x += right.slope * lines;
		frame += lines * SCREEN_W;
		y = end;
	}
	return FILL_DONE;
}

int fill_poly(uint8_t *frame, const spt *p, int32_t n, uint32_t color)
{
	return screen_area(p, n) >= 0 ? FILL_BACK : fill_front(frame, p, n, color);
}
