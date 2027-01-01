#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/file.h"
#include "core/plan.h"

/* The file, big-endian: 'AFSR', version, how many of each, and then all of each. */
#define MAGIC   0x41465352L
#define VERSION 1

static plans_t plans;

typedef char points_fit[PLAN_POINTS >= 2 * PLAN_CORNERS + 2 && PLAN_POINTS >= PLAN_STOPS + 2 ? 1 : -1];

static int text_ends(const char *s, size_t n)
{
	return !s[n - 1];
}

static int sound(const plans_t *p)
{
	int32_t i;

	for (i = 0; i < p->fields; i++)
		if (!text_ends(p->field[i].ident, 8) || !text_ends(p->field[i].name, 24))
			return 0;
	for (i = 0; i < p->spots; i++)
		if (!text_ends(p->spot[i].ident, 8))
			return 0;
	for (i = 0; i < p->ways; i++)
		if (!text_ends(p->way[i], 8))
			return 0;
	for (i = 0; i < p->links; i++) {
		const link_t *l = &p->link[i];

		if (l->from < 0 || l->from >= p->fields || l->to < 0 || l->to >= p->fields || !text_ends(l->departure, 8)
		    || !text_ends(l->arrival, 8) || l->stops < 0 || l->stops > PLAN_STOPS || l->first < 0 || l->first > p->stops - l->stops)
			return 0;
	}
	for (i = 0; i < p->stops; i++)
		if (p->stop[i].spot < 0 || p->stop[i].spot >= p->spots || p->stop[i].way < -1 || p->stop[i].way >= p->ways)
			return 0;
	return 1;
}

static int get_all(FILE *in, plans_t *p)
{
	int32_t n[5], i;

	if (!file_longs(in, n, 5))
		return 0;
	for (i = 0; i < 5; i++)
		if (n[i] < 0)
			return 0;
	p->fields = n[0];
	p->spots = n[1];
	p->ways = n[2];
	p->links = n[3];
	p->stops = n[4];
	p->field = file_array(in, sizeof *p->field, (size_t)p->fields);
	p->spot = file_array(in, sizeof *p->spot, (size_t)p->spots);
	p->way = file_array(in, sizeof *p->way, (size_t)p->ways);
	p->link = file_array(in, sizeof *p->link, (size_t)p->links);
	p->stop = file_array(in, sizeof *p->stop, (size_t)p->stops);
	if (!p->field || !p->spot || !p->way || !p->link || !p->stop)
		return 0;
	for (i = 0; i < p->fields; i++)
		swap32(&p->field[i].pos, 3);
	for (i = 0; i < p->spots; i++)
		swap32(&p->spot[i].pos, 2);
	for (i = 0; i < p->links; i++) {
		swap16(&p->link[i].from, 2);
		swap32(&p->link[i].low, 2);
		swap16(&p->link[i].rnav1, 2);
		swap32(&p->link[i].first, 2);
	}
	swap16(p->stop, (size_t)p->stops * 2);
	return sound(p);
}

const plans_t *plans_open(const char *path, const char **error)
{
	FILE *in = fopen(path, "rb");
	int32_t head[2];

	*error = "";
	if (!in)
		return NULL;
	if (!file_longs(in, head, 2) || head[0] != MAGIC)
		*error = "the file with the routes is damaged";
	else if (head[1] != VERSION)
		*error = "the file with the routes is of another version";
	else if (!get_all(in, &plans))
		*error = "the file with the routes is damaged, or there is not enough memory";
	else
		*error = NULL;
	fclose(in);
	if (!*error)
		return &plans;
	plans_close();
	return NULL;
}

void plans_close(void)
{
	free(plans.field);
	free(plans.spot);
	free(plans.way);
	free(plans.link);
	free(plans.stop);
	memset(&plans, 0, sizeof plans);
}

/* ---- airports */

int plan_field(const plans_t *p, const char *ident)
{
	int32_t i;

	for (i = 0; i < p->fields; i++)
		if (!strcmp(p->field[i].ident, ident))
			return (int)i;
	return -1;
}

static int32_t apart(const vec2 *a, const vec2 *b, angle_t *bearing)
{
	const vec3 p = { a->x, a->y, 0 }, q = { b->x, b->y, 0 };

	if (bearing)
		*bearing = nav_bearing(&p, &q);
	return nav_distance(&p, &q);
}

int plan_find(const plans_t *p, const char *text, const vec2 *near, int16_t *found)
{
	const size_t n = strlen(text);
	int32_t i;
	int all = 0, codes = 0;

	for (i = 0; i < p->fields; i++) {
		const field_t *f = &p->field[i];
		const int code = !strncmp(f->ident, text, n);
		const int32_t away = apart(near, &f->pos, NULL);
		int at, first;

		if (!code && !strstr(f->name, text))
			continue;
		first = code ? 0 : codes;
		for (at = all++; at > first && (at > (code ? codes : all) || apart(near, &p->field[found[at - 1]].pos, NULL) > away); at--)
			found[at] = found[at - 1];
		found[at] = (int16_t)i;
		codes += code;
	}
	return all;
}

/* ---- the route */

/* 0 = its departure can be flown from the runway in use, or we do not know of any there */
static int no_departure(const link_t *l, const plan_t *plan, const scene_t *s, const char *runway)
{
	const size_t n = strlen(l->departure);
	uint32_t i;
	int any = 0;

	if (!n || !*runway)
		return 0;
	for (i = 0; i < s->procedures; i++) {
		const procedure_t *d = &s->procedure[i];

		if (d->kind != PROC_DEPARTURE || strncmp(d->airport, plan->from, 4))
			continue;
		any = 1;
		if (!strncmp(d->name, l->departure, n) && !strncmp(d->runway, runway, 2))
			return 0;
	}
	return any;
}

/* The lower the better: what it takes that we do not have. */
static int worse(const link_t *l, const plan_t *plan, const scene_t *s, const char *runway)
{
	return (l->rnav1 > 0) * 2 + no_departure(l, plan, s, runway);
}

static void add_point(plan_t *plan, const char *name, const char *way, const vec2 *pos)
{
	point_t p = { .pos = *pos };

	snprintf(p.name, sizeof p.name, "%s", name);
	snprintf(p.way, sizeof p.way, "%s", way);
	plan->point[plan->points++] = p;
}

/* By eye there is more than one way out of an airport and in: its lanes, or if it has none its
 * reference points, or else straight. */
typedef struct {
	int32_t lane, visual;           /* -1 = not that */
	int32_t metres;                 /* from the airport to `outer` */
	vec2 outer;
} gate_t;

/* How near `p` is to the line from a to b, in metres; far if it is not beside it. */
static int32_t beside(const vec2 *p, const vec2 *a, const vec2 *b)
{
	const int32_t x = (b->x - a->x) >> 10, y = (b->y - a->y) >> 10, u = (p->x - a->x) >> 10, v = (p->y - a->y) >> 10;
	const int32_t along = u * x + v * y, square = x * x + y * y;

	if (labs(u) > 10000 || labs(v) > 10000 || along < 0 || along > square)
		return INT32_MAX;
	return labs(u * y - v * x) / ((int32_t)fx_isqrt((uint32_t)square) + 1) * 4;
}

/* A lane inwards, and on along the one that it joins. Returns how many corners. */
static int lane_line(const scene_t *s, int32_t n, vec2 line[PLAN_CORNERS])
{
	const lane_t *l = &s->lane[n];
	int32_t i, k;
	int all = 0;

	if (l->corners > PLAN_CORNERS)
		return 0;
	for (k = 0; k < l->corners; k++)
		line[all++] = l->at[k];
	for (i = 0; i < (int32_t)s->lanes; i++) {
		const lane_t *on = &s->lane[i];

		if (i == n || strncmp(on->airport, l->airport, 4))
			continue;
		for (k = 1; k < on->corners; k++)
			if (beside(&line[l->corners - 1], &on->at[k - 1], &on->at[k]) < 150) {
				for (; k < on->corners && all < PLAN_CORNERS; k++)
					line[all++] = on->at[k];
				return all;
			}
	}
	return all;
}

static int belongs(const visual_t *v, const char *airport)
{
	return !strncmp(v->airport[0], airport, 4) || !strncmp(v->airport[1], airport, 4) || !strncmp(v->airport[2], airport, 4);
}

/* Its own memory; NULL = there is not enough. The last way is always straight. */
static gate_t *gates(const scene_t *s, const field_t *f, int *count)
{
	gate_t *g = malloc((s->lanes + s->visuals + 1) * sizeof *g);
	vec2 line[PLAN_CORNERS];
	uint32_t i;
	int n = 0, k;

	if (!g)
		return NULL;
	for (i = 0; i < s->lanes; i++) {
		if (strncmp(s->lane[i].airport, f->ident, 4) || !(k = lane_line(s, (int32_t)i, line)))
			continue;
		g[n].lane = (int32_t)i;
		g[n].visual = -1;
		g[n].outer = line[0];
		for (g[n].metres = apart(&line[k - 1], &f->pos, NULL); --k > 0; )
			g[n].metres += apart(&line[k - 1], &line[k], NULL);
		n++;
	}
	for (i = 0; i < s->visuals && !(n && g[0].lane >= 0); i++)
		if (belongs(&s->visual[i], f->ident)) {
			g[n].lane = -1;
			g[n].visual = (int32_t)i;
			g[n].outer = s->visual[i].at;
			g[n++].metres = apart(&s->visual[i].at, &f->pos, NULL);
		}
	if (!n) {
		g[n].lane = g[n].visual = -1;
		g[n].outer = f->pos;
		g[n++].metres = 0;
	}
	*count = n;
	return g;
}

/* The points of a way out or in, without the airport. */
static void add_gate(plan_t *plan, const scene_t *s, const gate_t *g, const char *airport, int in)
{
	vec2 line[PLAN_CORNERS];
	const char *name = "";
	char way[20];
	uint32_t i;
	int n, k;

	if (g->visual >= 0)
		add_point(plan, s->visual[g->visual].name, "", &g->outer);
	if (g->lane < 0)
		return;
	for (i = 0; i < s->visuals; i++)
		if (belongs(&s->visual[i], airport) && apart(&s->visual[i].at, &g->outer, NULL) < 1000)
			name = s->visual[i].name;
	snprintf(way, sizeof way, "%s LANE", s->lane[g->lane].name);
	n = lane_line(s, g->lane, line);
	for (k = 0; k < n; k++) {
		const int c = in ? k : n - 1 - k;

		add_point(plan, c ? "" : name, k ? way : "", &line[c]);
	}
	if (g->lane >= 0 && s->lane[g->lane].cleared && (!plan->high || s->lane[g->lane].cleared < plan->high))
		plan->high = s->lane[g->lane].cleared;
}

/* The route-th shortest by eye; after them all, straight. */
static void choose_visual(plan_t *plan, const scene_t *s, const field_t *from, const field_t *to, int route)
{
	int outs = 0, ins = 0, i, k, best = -1;
	gate_t *out = gates(s, from, &outs), *in = gates(s, to, &ins);
	int32_t *metres = out && in ? malloc((size_t)(outs * ins) * sizeof *metres) : NULL;

	add_point(plan, from->ident, "", &from->pos);
	if (metres && (out[0].metres || in[0].metres)) {
		const int all = outs * ins;

		for (i = 0; i < all; i++)
			metres[i] = out[i / ins].metres + apart(&out[i / ins].outer, &in[i % ins].outer, NULL) + in[i % ins].metres;
		for (k = 0; k <= route && k < all; k++) {
			best = 0;
			for (i = 1; i < all; i++)
				if (metres[i] < metres[best])
					best = i;
			if (k < route)
				metres[best] = INT32_MAX;       /* done with */
		}
		plan->routes = all + 1;
		plan->route = route;
		if (route < all) {
			add_gate(plan, s, &out[best / ins], from->ident, 0);
			add_gate(plan, s, &in[best % ins], to->ident, 1);
		}
	}
	add_point(plan, to->ident, "", &to->pos);
	free(metres);
	free(out);
	free(in);
}

void plan_choose(plan_t *plan, const plans_t *p, const scene_t *s, const char *runway, int route)
{
	const int from = plan_field(p, plan->from), to = plan_field(p, plan->to);
	const link_t *best = NULL;
	int32_t i;
	int rank, left = route;

	plan->points = plan->routes = 0;
	plan->route = -1;
	plan->low = plan->high = 0;
	plan->rnav1 = 0;
	plan->departure[0] = plan->arrival[0] = 0;
	plan->name[0] = 0;
	if (from < 0 || to < 0 || from == to)
		return;
	strcpy(plan->name, p->field[to].name);
	if (!plan->ifr) {
		choose_visual(plan, s, &p->field[from], &p->field[to], route);
		return;
	}
	for (rank = 0; rank < 4; rank++)
		for (i = 0; i < p->links; i++) {
			const link_t *l = &p->link[i];

			if (l->from != from || l->to != to || l->low > PLAN_CEILING || worse(l, plan, s, runway) != rank)
				continue;
			plan->routes++;
			if (left-- == 0)
				best = l;
		}
	add_point(plan, plan->from, "", &p->field[from].pos);
	if (best) {
		plan->route = route;
		plan->low = best->low;
		plan->high = best->high;
		plan->rnav1 = best->rnav1;
		strcpy(plan->departure, best->departure);
		strcpy(plan->arrival, best->arrival);
		for (i = 0; i < best->stops; i++) {
			const stop_t *t = &p->stop[best->first + i];

			add_point(plan, p->spot[t->spot].ident, t->way < 0 ? "" : p->way[t->way], &p->spot[t->spot].pos);
		}
	}
	add_point(plan, plan->to, "", &p->field[to].pos);
}

/* IFR to the east is at odd thousands of feet, to the west at even ones. */
static int32_t usual(const plan_t *plan, int32_t feet)
{
	angle_t track;

	apart(&plan->point[0].pos, &plan->point[plan->points - 1].pos, &track);
	feet = (feet + 999) / 1000;
	return (feet + ((feet & 1) == (track >= 0x8000))) * 1000;
}

void plan_suggest(plan_t *plan, const plans_t *p, const scene_t *s, const char *runway)
{
	plan_choose(plan, p, s, runway, 0);
	if (!plan->points)
		return;
	plan->feet = !plan->ifr && plan->high && plan->high < 2000 ? plan->high : 2000;
	if (plan->ifr) {
		plan->feet = usual(plan, plan->low ? plan->low : 6000);
		while (plan->high && plan->feet > plan->high)
			plan->feet -= 1000;
		if (plan->feet < plan->low)     /* it has only the one level */
			plan->feet = plan->low;
	}
	if (plan->feet > PLAN_CEILING)
		plan->feet = PLAN_CEILING;
}

void plan_climb(plan_t *plan, int steps)
{
	plan->feet += steps * (plan->ifr ? 1000 : 500);
	if (plan->feet < 1000)
		plan->feet = 1000;
	if (plan->feet > PLAN_CEILING)
		plan->feet = PLAN_CEILING;
}

/* ---- how it goes */

int plan_leg(leg_t *leg, const plan_t *plan, int n, const wind_t *w)
{
	const int32_t tas = PLAN_KNOTS * 16;
	int32_t v[2], along, across, root;

	if (n < 0 || n >= plan->points - 1)
		return 0;
	leg->metres = apart(&plan->point[n].pos, &plan->point[n + 1].pos, &leg->track);
	wind_aloft(w, plan->feet, v);
	v[0] = v[0] * 16 / WIND_KNOT;
	v[1] = v[1] * 16 / WIND_KNOT;
	along = fx_mul14(v[0], fx_sin(leg->track)) + fx_mul14(v[1], fx_cos(leg->track));
	across = fx_mul14(v[0], fx_cos(leg->track)) - fx_mul14(v[1], fx_sin(leg->track));
	root = (int32_t)fx_isqrt((uint32_t)(tas * tas - across * across));      /* the wind is never as fast */
	leg->heading = (angle_t)(leg->track - fx_mul14(fx_angle(across, root), 10430));         /* radians to a turn's parts */
	root += along;
	leg->knots = (root + 8) / 16;
	leg->seconds = leg->metres * 311 / (root * 10);         /* 1852 m in an hour over 16 */
	return 1;
}

void plan_total(leg_t *all, const plan_t *plan, const wind_t *w)
{
	leg_t leg;
	int i;

	memset(all, 0, sizeof *all);
	for (i = 0; plan_leg(&leg, plan, i, w); i++) {
		all->metres += leg.metres;
		all->seconds += leg.seconds;
	}
}

int32_t plan_litres(int32_t seconds)
{
	return (seconds / 60 * PLAN_LITRES + 59) / 60;
}

int plan_spaces(const plan_t *plan, const scene_t *s, int32_t *space, int most)
{
	uint8_t *met = calloc(s->airspaces + 1, 1);
	int i, k, found = 0;

	for (i = 0; met && i < plan->points - 1; i++) {
		const vec2 a = plan->point[i].pos, b = plan->point[i + 1].pos;
		const int steps = (int)(apart(&a, &b, NULL) / 500) + 1;

		for (k = 0; k <= steps; k++) {
			const vec3 at = { a.x + (b.x - a.x) / steps * k, a.y + (b.y - a.y) / steps * k, plan->feet * 78 };
			uint32_t j;

			for (j = 0; j < s->airspaces; j++) {
				const airspace_t *z = &s->airspace[j];

				if (met[j] || z->kind < AIR_TMA || z->kind > AIR_ATZ || z->letter[0] < 'A' || z->letter[0] > 'D'
				    || plan->feet > z->high || (plan->feet < z->low && z->low_above != ABOVE_GROUND) || !gps_under(z, &at))
					continue;
				met[j] = 1;
				if (found < most)
					space[found] = (int32_t)j;
				found++;
			}
		}
	}
	free(met);
	return found;
}

void plan_load(const plan_t *plan, gps_t *g, const vec3 *pos)
{
	int i, bend = 0;

	for (i = 0; i < plan->points; i++) {
		const point_t *p = &plan->point[i];

		if (p->name[0])
			strcpy(g->fix[i].name, p->name);
		else                            /* a bend of a lane */
			snprintf(g->fix[i].name, sizeof g->fix[i].name, "%s %d", p->way[0] ? p->way : p[1].way, ++bend);      /* its first is on the way to it */
		g->fix[i].at = p->pos;
	}
	g->stops = plan->points;
	g->by_eye = !plan->ifr;
	gps_fly_plan(g, 1, pos, 0);
}

const char *plan_height(int32_t feet, char s[PLAN_HEIGHT])
{
	if (feet > PLAN_LEVELS)
		snprintf(s, PLAN_HEIGHT, "FL%03d", (int)(feet / 100));
	else
		snprintf(s, PLAN_HEIGHT, "%d FT", (int)feet);
	return s;
}
