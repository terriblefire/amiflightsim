#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/flying.h"
#include "core/world.h"

static const airport_t *airport_of(const scene_t *s, const char *ident)
{
	uint32_t i;

	for (i = 0; i < s->airports; i++)
		if (!strncmp(s->airport[i].ident, ident, 4))
			return &s->airport[i];
	return NULL;
}

void flying_again(flying_t *y, const scene_t *s)
{
	const wind_t weather = y->f.weather;

	flight_start(&y->f, &y->start, s);
	y->f.weather = weather;
	start_at_hold(&y->f, s);
	traffic_open(&y->traffic);              /* one of them may stand there */
	atc_open(&y->atc, &y->f);
	if (y->plan.points) {
		atc_file(&y->atc, &y->plan);
		plan_load(&y->plan, &y->gps, &y->f.pos);
	}
}

void flying_begin(flying_t *y, const scene_t *s, const camera_t *start)
{
	memset(y, 0, sizeof *y);
	y->start = *start;
	flying_again(y, s);
	gps_open(&y->gps, s, &y->f.pos);
}

int flying_can_begin(const scene_t *s, const char *airport)
{
	const airport_t *a = airport_of(s, airport);
	uint32_t i;

	for (i = 0; a && i < s->holds; i++)
		if (level_distance(&s->hold[i].pos, &a->pos) < 5000)
			return 1;
	return 0;
}

void flying_planned(flying_t *y, const scene_t *s, const plan_t *plan)
{
	memset(&y->start, 0, sizeof y->start);
	y->start.pos = airport_of(s, plan->from)->pos;
	gps_open(&y->gps, s, &y->start.pos);
	y->plan = *plan;
	flying_again(y, s);
}

void flying_runway(const flying_t *y, const scene_t *s, const char *airport, char name[4])
{
	const airport_t *a = airport_of(s, airport);
	flight_t there = y->f;
	runway_t r;

	name[0] = 0;
	if (!a)
		return;
	there.pos = a->pos;
	there.on_ground = 0;
	if (choose_runway(&r, s, a, &there, 0))
		memcpy(name, r.name, sizeof r.name);
}

/* ---- to and from a file */

#define MAGIC   0x41465347L             /* 'AFSG' */
#define VERSION 3

/* The parts that lead elsewhere, as numbers. */
enum { ATC_AIRPORT, TRAFFIC_AIRPORT, ATC_ILS_OF, TRAFFIC_ILS, OUR_ILS, ATC_AREA, LINKS };

typedef struct {
	uint32_t magic, version, size, data, sum;       /* data: which scenery's */
	int32_t link[LINKS];                            /* -1 = nowhere */
	int32_t land;                                   /* on_land() */
} head_t;

static uint32_t sum_of(const void *p, size_t n, uint32_t sum)
{
	const uint8_t *b = p;

	for (; n; n--)
		sum = (sum << 5 | sum >> 27) + *b++;
	return sum;
}

static uint32_t data_of(const scene_t *s)
{
	uint32_t sum = sum_of(s->station, s->stations * sizeof *s->station, 1);

	sum = sum_of(s->airport, s->airports * sizeof *s->airport, sum);
	sum = sum_of(s->waypoint, s->waypoints * sizeof *s->waypoint, sum);
	sum = sum_of(s->visual, s->visuals * sizeof *s->visual, sum);
	sum = sum_of(s->way, s->ways * sizeof *s->way, sum);
	sum = sum_of(s->info_corner, s->info_corners * sizeof *s->info_corner, sum);
	return sum_of(s->corner, s->corners * sizeof *s->corner, sum);
}

/* Where it has to have scenery: 1 = here, 2 = where it starts again. Not over the open sea. The parts that are installed may
 * differ from when it was saved, as long as these are there. */
static int on_land(const flying_t *y)
{
	return (world_tile(y->f.pos.x, y->f.pos.y) != NULL) | (world_tile(y->start.pos.x, y->start.pos.y) != NULL) << 1;
}

static uint32_t head_sum(const head_t *h) { return sum_of(&h->link, sizeof h->link + sizeof h->land, 1); }

static int32_t airport_number(const scene_t *s, const airport_t *a)
{
	return a ? (int32_t)(a - s->airport) : -1;
}

static int32_t ils_number(const scene_t *s, const runway_t *r)
{
	return r->ils ? (int32_t)(r->ils - s->procedure) : -1;
}

const char *flying_save(const flying_t *y, const scene_t *s, const char *path)
{
	flying_t *copy = malloc(sizeof *copy);
	head_t h;
	FILE *out;
	static const char name[] = "unfinished";        /* not longer: Amiga disks take 30 letters */
	const char *const slash = strrchr(path, '/');
	const size_t drawer = slash ? (size_t)(slash + 1 - path) : 0;
	char *fresh = malloc(drawer + sizeof name);
	int ok;

	if (!copy || !fresh) {
		free(copy);
		free(fresh);
		return "NOT ENOUGH MEMORY";
	}
	memcpy(copy, y, sizeof *copy);
	memset(&h, 0, sizeof h);
	h.magic = MAGIC;
	h.version = VERSION;
	h.size = sizeof *copy;
	h.data = data_of(s);
	h.link[ATC_AIRPORT] = airport_number(s, y->atc.airport);
	h.link[TRAFFIC_AIRPORT] = airport_number(s, y->traffic.airport);
	h.link[ATC_AREA] = y->atc.area ? (int32_t)(y->atc.area - s->info) : -1;
	h.link[ATC_ILS_OF] = ils_number(s, &y->atc.runway);
	h.link[TRAFFIC_ILS] = ils_number(s, &y->traffic.runway);
	h.link[OUR_ILS] = ils_number(s, &y->traffic.ours);
	copy->atc.airport = copy->traffic.airport = NULL;
	copy->atc.area = NULL;
	copy->atc.runway.ils = copy->traffic.runway.ils = copy->traffic.ours.ils = NULL;
	copy->traffic.scene = NULL;
	h.land = on_land(y);
	h.sum = sum_of(copy, sizeof *copy, head_sum(&h));
	/* the old one goes when the new one is safe */
	memcpy(fresh, path, drawer);
	strcpy(fresh + drawer, name);
	out = fopen(fresh, "wb");
	ok = out && fwrite(&h, sizeof h, 1, out) == 1 && fwrite(copy, sizeof *copy, 1, out) == 1;
	if (out && fclose(out))
		ok = 0;
	free(copy);
	if (ok && rename(fresh, path)) {        /* an Amiga does not, onto one that is there */
		remove(path);
		ok = !rename(fresh, path);
	} else if (!ok && out)
		remove(fresh);
	free(fresh);
	return ok ? NULL : "COULD NOT WRITE THE FILE";
}

const char *flying_load(flying_t *y, const scene_t *s, const char *path)
{
	const int32_t most[LINKS] = { (int32_t)s->airports, (int32_t)s->airports, (int32_t)s->procedures, (int32_t)s->procedures,
	                              (int32_t)s->procedures, (int32_t)s->infos };
	flying_t *copy = malloc(sizeof *copy);
	const char *error = NULL;
	FILE *in = fopen(path, "rb");
	head_t h;
	int i;

	if (!copy)
		error = "NOT ENOUGH MEMORY";
	else if (!in)
		error = "COULD NOT OPEN THE FILE";
	else if (fread(&h, sizeof h, 1, in) != 1 || h.magic != MAGIC)
		error = "THIS IS NOT A SAVED FLIGHT";
	else if (h.version != VERSION || h.size != sizeof *copy)
		error = "SAVED BY ANOTHER VERSION OF AMIFS";
	else if (h.data != data_of(s))
		error = "SAVED WITH OTHER SCENERY";
	else if (fread(copy, sizeof *copy, 1, in) != 1 || h.sum != sum_of(copy, sizeof *copy, head_sum(&h)))
		error = "THE FILE IS DAMAGED";
	for (i = 0; !error && i < LINKS; i++)
		if (h.link[i] < -1 || h.link[i] >= most[i])
			error = "THE FILE IS DAMAGED";
	if (!error && h.land & ~on_land(copy))
		error = "THE SCENERY WHERE IT IS HAS NOT BEEN INSTALLED";
	if (in)
		fclose(in);
	if (!error) {
#define AIRPORT(n) (h.link[n] < 0 ? NULL : &s->airport[h.link[n]])
#define ILS(n)     (h.link[n] < 0 ? NULL : &s->procedure[h.link[n]])
		copy->atc.airport = AIRPORT(ATC_AIRPORT);
		copy->atc.area = h.link[ATC_AREA] < 0 ? NULL : &s->info[h.link[ATC_AREA]];
		copy->traffic.airport = AIRPORT(TRAFFIC_AIRPORT);
		copy->atc.runway.ils = ILS(ATC_ILS_OF);
		copy->traffic.runway.ils = ILS(TRAFFIC_ILS);
		copy->traffic.ours.ils = ILS(OUR_ILS);
		copy->traffic.scene = s;
		memcpy(y, copy, sizeof *y);
		world_near(&y->f.pos);
	}
	free(copy);
	return error;
}
