#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/nav.h"
#include "core/runway.h"

int32_t level_distance(const vec3 *p, const vec3 *q)
{
	vec3 v = *p;

	v.z = q->z;
	return nav_distance(&v, q);
}

/* Metres before the runway along its approach, and to the right of it as seen on the way in. */
int32_t out_from(const runway_t *r, const vec3 *p, int32_t *right)
{
	const int32_t x = (p->x - r->at.x) >> 8, y = (p->y - r->at.y) >> 8;

	*right = fx_mul14(x, fx_cos(r->course)) - fx_mul14(y, fx_sin(r->course));
	return -fx_mul14(x, fx_sin(r->course)) - fx_mul14(y, fx_cos(r->course));
}

/* `far`: the end it begins at. */
void get_runway(runway_t *r, const scene_t *s, const airport_t *a, const strip_t *t, int far)
{
	const vec3 one = { t->x0, t->y0, a->pos.z }, two = { t->x1, t->y1, a->pos.z };
	uint32_t i;
	int n;

	r->at = far ? two : one;
	r->course = nav_bearing(&r->at, far ? &one : &two);
	r->length = nav_distance(&one, &two);
	n = ((int)(((uint32_t)nav_true(r->course, &r->at) * 360 + 32768) >> 16) + 5) / 10;
	n = n ? n : 36;
	snprintf(r->name, sizeof r->name, "%02d", n % 100);
	r->ils = NULL;
	for (i = 0; i < s->procedures; i++)
		if (s->procedure[i].kind == PROC_ILS && !strncmp(s->procedure[i].airport, a->ident, 4)
		    && level_distance(&s->procedure[i].at[APP_RUNWAY].pos, &r->at) < r->length / 3
		    /* the ends of two runways can be close together */
		    && abs((int16_t)(nav_bearing(&s->procedure[i].at[APP_FINAL].pos, &s->procedure[i].at[APP_RUNWAY].pos) - r->course)) < (int)DEG(10)) {
			r->ils = &s->procedure[i];
			snprintf(r->name, sizeof r->name, "%.3s", r->ils->runway);
		}
}

/* The one in use: into the wind, long, and with an ILS if that matters little. The one we
 * stand on will do if the wind allows. */
int choose_runway(runway_t *best, const scene_t *s, const airport_t *a, const flight_t *f, int need_ils)
{
	int32_t most = INT32_MIN;
	int i;

	for (i = 0; i < a->strips * 2; i++) {
		runway_t r;
		int32_t score, out, right;
		int ahead, across;

		get_runway(&r, s, a, &s->strip[a->strip + i / 2], i & 1);
		if (need_ils && !r.ils)
			continue;
		wind_on(&f->weather, r.course, &ahead, &across);
		score = ahead * 100 + r.length / 10 + (r.ils ? 300 : 0);
		out = out_from(&r, &f->pos, &right);
		if (f->on_ground && ahead >= -10 && labs(right) < 60 && out < 100 && -out < r.length
		    && abs((int16_t)(f->cam.heading - r.course)) < (int)DEG(60))
			score += 100000;
		if (score > most) {
			most = score;
			*best = r;
		}
	}
	return most > INT32_MIN;
}

int start_at_hold(flight_t *f, const scene_t *s)
{
	const airport_t *a = NULL;
	const hold_t *best = NULL;
	const wind_t weather = f->weather;
	flight_t off = *f;
	camera_t where = f->cam;
	runway_t r;
	uint32_t i;

	for (i = 0; i < s->airports; i++)
		if (!a || level_distance(&f->pos, &s->airport[i].pos) < level_distance(&f->pos, &a->pos))
			a = &s->airport[i];
	off.on_ground = 0;              /* the tower's choice, wherever we stand now */
	if (!a || !s->holds || !choose_runway(&r, s, a, &off, 0))
		return 0;
	for (i = 0; i < s->holds; i++)
		if (abs((int16_t)((s->hold[i].course - r.course) * 2)) < (int)DEG(20)   /* of this runway */
		    && (!best || level_distance(&s->hold[i].pos, &r.at) < level_distance(&best->pos, &r.at)))
			best = &s->hold[i];
	if (!best || level_distance(&best->pos, &r.at) > r.length / 2)
		return 0;
	where.pos = best->pos;
	where.heading = (angle_t)best->heading;
	flight_start(f, &where, s);
	f->weather = weather;
	return 1;
}
