#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/palette.h"
#include "render/gpsview.h"
#include "render/lcd.h"

#define CASE     COLOR(RAMP_PANEL, 5)
#define EDGE     COLOR(RAMP_PANEL, 13)
#define KEY      COLOR(RAMP_GREY, 13)
#define KEY_NOTE COLOR(RAMP_GREY, 9)
#define BLACK    COLOR(RAMP_GREY, 0)
#define WHITE    COLOR(RAMP_GREY, 15)
#define BLUE     COLOR(RAMP_WATER, 5)
#define CYAN     COLOR(RAMP_SKY, 11)
#define GREEN    COLOR(RAMP_SIGNAL, 15)
#define YELLOW   COLOR(RAMP_SAND, 14)
#define MAGENTA  COLOR(RAMP_MAGENTA, 15)
#define AIRSPACE COLOR(RAMP_SIGNAL, 14)
#define AIRWAY   COLOR(RAMP_GREY, 9)
#define BY_EYE   COLOR(RAMP_YELLOW, 15)        /* reference points and lanes */

/* the screen, 240 across, and its parts; it is as tall as the view allows */
#define PAGE_END (VIEW_H - 17)
static const rect_t screen = { 40, 4, 280, VIEW_H - 4 };
static const rect_t radios = { 40, 4, 98, PAGE_END }, page = { 99, 4, 280, PAGE_END }, foot = { 40, PAGE_END + 1, 280, VIEW_H - 4 };
#define FOOT_Y (PAGE_END + 4)

#define PAGE_X (99 + 4)
#define LINE_Y(n) (4 + 14 + (n) * 11)
#define LINES  ((PAGE_END - LINE_Y(0)) / 11)    /* of a list, under a heading */
#define KEY_Y(n) (4 + (n) * ((VIEW_H - 22) / 7))        /* the eight down each side */
#define FIELD_Y(n) (54 + (n) * ((PAGE_END - 54) / 2))   /* the two rows of numbers */

static const char *const page_name[GPS_PAGES + 1] = { "NAV", "MAP", "NEAREST", "RADIO", "PROC", "AIRSPACE", "PLAN", "WIND" };

static void box(uint8_t *frame, int x0, int y0, int x1, int y1, uint8_t color)
{
	const rect_t r = { x0, y0, x1, y1 };

	lcd_fill(frame, &r, color);
}

/* The keys that work the knob or button beside them, on the case. */
static void legend(uint8_t *frame, int x, int y, const char *keys, const char *what)
{
	lcd_text(frame, x, y, keys, 1, KEY);
	lcd_text(frame, x, y + 8, what, 1, KEY_NOTE);
}

static void draw_case(uint8_t *frame)
{
	box(frame, 0, 0, SCREEN_W, VIEW_H, CASE);
	box(frame, screen.x0 - 2, screen.y0 - 2, screen.x1 + 2, screen.y1 + 2, EDGE);
	legend(frame, 3, KEY_Y(0), "F1 F2", "MHZ");
	legend(frame, 3, KEY_Y(1), "F3 F4", "KHZ");
	legend(frame, 3, KEY_Y(2), "F5", "RADIO");
	legend(frame, 3, KEY_Y(3), "F6", "SWAP");
	legend(frame, 3, KEY_Y(4), "I", "GPS/V");
	legend(frame, 3, KEY_Y(5), "C", "CRS");
	legend(frame, 3, KEY_Y(6), "[ ]", "VOR");
	legend(frame, 3, KEY_Y(7), "N", "MSG");
	legend(frame, 286, KEY_Y(0), "F7 F8", "PAGE");
	legend(frame, 286, KEY_Y(1), "- =", "RANGE");
	legend(frame, 286, KEY_Y(2), "RET", "ENTER");
	legend(frame, 286, KEY_Y(3), "DEL", "CLR");
	legend(frame, 286, KEY_Y(4), "D", "GO TO");
	legend(frame, 286, KEY_Y(5), "P", "PROC");
	legend(frame, 286, KEY_Y(6), "O", "OBS");
	legend(frame, 286, KEY_Y(7), "M", "CLOSE");
}

static void frequency(uint8_t *frame, int y, int32_t khz, int tuned, uint8_t ink)
{
	char s[24];

	snprintf(s, sizeof s, "%3ld.%03ld", (long)khz / 1000, (long)khz % 1000);
	if (tuned)
		box(frame, 42, y - 1, 87, y + 15, CYAN);
	lcd_text(frame, 44, y, s, 2, tuned ? BLACK : ink);
}

static void draw_radios(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f, int squawk)
{
	nav_reading r;
	char text[24];

	lcd_fill(frame, &radios, BLUE);
	lcd_text(frame, 43, 6, "COM", 1, CYAN);
	frequency(frame, 15, g->com, 0, WHITE);
	frequency(frame, 32, g->com_next, !g->tune_vloc, CYAN);
	lcd_text(frame, 43, 51, "VLOC", 1, CYAN);
	frequency(frame, 60, g->vloc * 10, 0, WHITE);
	frequency(frame, 77, g->vloc_next * 10, g->tune_vloc, CYAN);
	nav_read(&r, s, g->vloc, g->course, &f->pos, f->cam.heading);
	if (r.received) {               /* whose signal it is */
		snprintf(text, sizeof text, "%s %.4s", r.kind == NAV_ILS ? "ILS" : "VOR", r.name);
		lcd_text(frame, 43, 97, text, 1, GREEN);
	}
	snprintf(text, sizeof text, "GS %ldKT", (long)flight_ground_knots(f));
	lcd_text(frame, 43, 108, text, 1, WHITE);
	snprintf(text, sizeof text, "SQK %04o", (unsigned)squawk);      /* the transponder has no panel of its own yet */
	lcd_text(frame, 43, 119, text, 1, WHITE);
}

static void draw_foot(uint8_t *frame, const gps_t *g)
{
	int i, x = 280 - GPS_PAGES * 7;

	lcd_fill(frame, &foot, BLUE);
	lcd_text(frame, 43, FOOT_Y, g->use_gps ? "GPS" : "VLOC", 1, g->use_gps ? MAGENTA : GREEN);
	if (g->message) {
		box(frame, 78, FOOT_Y - 1, 98, FOOT_Y + 8, YELLOW);
		lcd_text(frame, 79, FOOT_Y, "MSG", 1, BLACK);
	}
	lcd_text(frame, x - 6 - LCD_W * (int)strlen(page_name[g->page]), FOOT_Y, page_name[g->page], 1, WHITE);
	for (i = 0; i < GPS_PAGES; i++)
		box(frame, x + i * 7, FOOT_Y, x + i * 7 + 5, FOOT_Y + 7, i == g->page ? WHITE : CASE);
}

static void field(uint8_t *frame, int x, int y, const char *name, const char *value)
{
	lcd_text(frame, x, y, name, 1, CYAN);
	lcd_text(frame, x, y + 9, value, 2, WHITE);
}

#define WIDE ((page.x1 - PAGE_X) / LCD_W)       /* letters in a line of the page */

/* How many letters of a name go in the first of two lines: all, if it fits. */
static int first_line(const char *name)
{
	const int all = (int)strlen(name);
	int n = WIDE;

	if (all <= n)
		return all;
	while (n > 0 && name[n] != ' ')
		n--;
	return n && all - n - 1 <= WIDE ? n : WIDE;
}

static void draw_name(uint8_t *frame, int y, int y2, const char *name, uint8_t ink)
{
	const int n = first_line(name);
	char text[48];

	snprintf(text, sizeof text, "%.*s", n, name);
	lcd_text(frame, PAGE_X, y, text, 1, ink);
	lcd_text(frame, PAGE_X, y2, name + n + (name[n] == ' '), 1, ink);
}

static void degrees(char *text, size_t size, angle_t a)
{
	snprintf(text, size, "%03lu", (unsigned long)a * 360 >> 16);
}

/* The height at a point: "4000 FT", with + for no lower and - for no higher, or a flight level.
 * "" if none is given. */
static const char *height(char *text, size_t size, const waypoint_t *w)
{
	const long feet = (long)gps_feet(w->pos.z);

	if (!w->rule)
		text[0] = 0;
	else if (feet > 6000)
		snprintf(text, size, "FL%03ld%s", (feet + 50) / 100, w->rule == ALT_ABOVE ? "+" : w->rule == ALT_BELOW ? "-" : "");
	else
		snprintf(text, size, "%ld%s FT", feet, w->rule == ALT_ABOVE ? "+" : w->rule == ALT_BELOW ? "-" : "");
	return text;
}

/* "EGPK ILS 12", "EGPK TRN2L RWY 12" */
static void title(char *text, size_t size, const procedure_t *p)
{
	snprintf(text, size, p->kind == PROC_DEPARTURE ? "%.4s %s RWY %.4s" : "%.4s %s", p->airport, p->name, p->runway);
}

/* What is under way, the course bar, and the six numbers: how far, the track wanted and the
 * bearing; the speed, the track made good and the time. Our own two are there without a goal too. */
static void draw_nav(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f, const nav_reading *nav)
{
	const uint8_t color = nav->kind == NAV_GPS ? MAGENTA : GREEN;
	const int32_t speed = flight_ground_knots(f);
	const int far = nav->kind && nav->miles10 >= 0;
	char text[48];
	place_t p;
	int i;

	if (!nav->kind) {
		lcd_text(frame, PAGE_X, 8, g->use_gps ? "NO DESTINATION: PRESS D" : "NOTHING ON THIS FREQUENCY", 1, YELLOW);
	} else {
		if (nav->kind == NAV_GPS && g->leg < 0 && gps_place(s, g->target, &p) && !p.kind)
			snprintf(text, sizeof text, "TO %.22s", s->airport[g->target].name);
		else if (nav->kind == NAV_GPS && g->leg < 0 && gps_place(s, g->target, &p) && p.kind == GPS_VISUAL)
			snprintf(text, sizeof text, "TO %s", p.ident);
		else if (nav->kind == NAV_GPS && g->leg < 0 && g->stop >= 0)
			snprintf(text, sizeof text, "TO %s", g->fix[g->stop].name);
		else
			snprintf(text, sizeof text, "%s%.7s", nav->kind == NAV_ILS ? "ILS RUNWAY " : nav->kind == NAV_VOR ? "VOR " : "TO ", nav->name);
		draw_name(frame, text[first_line(text)] ? 5 : 8, 13, text, color);
	}
	/* the course bar, as on the dial */
	for (i = -2; i <= 2; i++)
		box(frame, 188 + i * 32, 30, 191 + i * 32, 33, WHITE);
	box(frame, 189, 22, 190, 41, WHITE);
	if (nav->kind && nav->received)
		box(frame, 188 + nav->needle / 2, 21, 191 + nav->needle / 2, 42, color);
	else if (nav->kind)
		lcd_text(frame, 160, 44, "NO SIGNAL", 1, YELLOW);
	if (nav->kind && g->leg >= 0) { /* what the procedure wants, below the heading */
		const procedure_t *a = &s->procedure[g->proc];

		const waypoint_t *w = &a->at[g->leg];
		char high[24], knots[16] = "";

		if (w->knots)
			snprintf(knots, sizeof knots, " %ld KT", (long)w->knots);
		if (a->frequency && gps_on_final(g, s) && g->vloc != a->frequency)
			snprintf(text, sizeof text, "TUNE ILS %ld.%02ld", (long)a->frequency / 100, (long)a->frequency % 100);
		else if (nav->missed && a->kind == PROC_GPS && nav->kind == NAV_GPS)
			snprintf(text, sizeof text, "SLOPE %ld FT  GO ROUND: O", (long)nav->feet);
		else if (nav->missed)
			strcpy(text, "GO ROUND: O");
		else
			snprintf(text, sizeof text, "%s%s%s%s", w->name, w->rule == ALT_AT ? " AT " : w->rule ? " " : "", height(high, sizeof high, w), knots);
		if (nav->received)
			lcd_text(frame, PAGE_X, 44, text, 1, YELLOW);
	}
	strcpy(text, "---");
	if (far)
		snprintf(text, sizeof text, "%ld.%ld", (long)nav->miles10 / 10, (long)nav->miles10 % 10);
	field(frame, PAGE_X, FIELD_Y(0), "DIS NM", text);
	strcpy(text, "---");
	if (nav->kind)
		degrees(text, sizeof text, nav->shown);
	field(frame, PAGE_X + 62, FIELD_Y(0), nav->kind == NAV_VOR || nav->kind == NAV_ILS ? "CRS" : "DTK", text);
	strcpy(text, "---");
	if (nav->kind)
		degrees(text, sizeof text, nav_true(nav->bearing, &f->pos));
	field(frame, PAGE_X + 118, FIELD_Y(0), "BRG", text);
	snprintf(text, sizeof text, "%ld", (long)speed);
	field(frame, PAGE_X, FIELD_Y(1), "GS KT", text);
	degrees(text, sizeof text, nav_true(flight_track(f), &f->pos));
	field(frame, PAGE_X + 62, FIELD_Y(1), "TRK", text);
	strcpy(text, "---");
	if (far && speed > 5) {
		long seconds = (long)nav->miles10 * 360 / speed;

		if (seconds < 3600)
			snprintf(text, sizeof text, "%ld:%02ld", seconds / 60, seconds % 60);
		else
			snprintf(text, sizeof text, "%ldH%02ld", seconds / 3600, seconds / 60 % 60);
	}
	field(frame, PAGE_X + 118, FIELD_Y(1), "ETE", text);
}

/* The map: the way we are going is up, and we are here. */
#define OWN_X   189
#define OWN_Y   (PAGE_END * 2 / 3)
#define REACH   (OWN_Y - 8)                      /* pixels from there to the range chosen */

typedef struct {
	vec3 pos;
	int16_t sin, cos;
	int32_t scale;                  /* metres to a pixel, times 16 */
} map_t;

static void on_map(const map_t *m, fix8 x, fix8 y, int32_t *px, int32_t *py)
{
	int32_t dx = (x - m->pos.x) >> 8, dy = (y - m->pos.y) >> 8;

	*px = OWN_X + (fx_mul14(dx, m->cos) - fx_mul14(dy, m->sin)) * 16 / m->scale;
	*py = OWN_Y - (fx_mul14(dx, m->sin) + fx_mul14(dy, m->cos)) * 16 / m->scale;
}

/* Going over a picture of the land with 16 more bits to a cell. */
typedef struct {
	const picture_t *of;
	int32_t u, v, rx, ry;           /* at the start of a line, and a step of one pixel to the right */
} scan_t;

static void begin_scan(scan_t *c, const picture_t *p, const map_t *m)
{
	const int32_t step = m->scale * 4096 / p->cell;

	c->of = p;
	c->rx = fx_mul14(step, m->cos);
	c->ry = -fx_mul14(step, m->sin);
	c->u = (m->pos.x - FIX8(p->west)) / p->cell * 256 + (page.x0 - OWN_X) * c->rx - (OWN_Y - page.y0) * c->ry;
	c->v = (m->pos.y - FIX8(p->south)) / p->cell * 256 + (page.x0 - OWN_X) * c->ry + (OWN_Y - page.y0) * c->rx;
}

/* What is there, -1 = it is outside. */
static int land_at(const picture_t *p, int32_t u, int32_t v)
{
	const int32_t i = u >> 16, j = v >> 16;

	return i >= 0 && i < p->wide && j >= 0 && j < p->high ? p->at[j * p->wide + i] : -1;
}

static void draw_land(uint8_t *frame, const map_t *m, const scene_t *s)
{
	scan_t near, far;
	int x, y;

	begin_scan(&near, &s->map, m);
	begin_scan(&far, &s->country, m);
	for (y = page.y0; y < page.y1; y++) {
		uint8_t *d = frame + y * SCREEN_W + page.x0;
		int32_t u = near.u, v = near.v, fu = far.u, fv = far.v;

		for (x = page.x0; x < page.x1; x++) {
			int c = land_at(near.of, u, v);

			if (c < 0 && (c = land_at(far.of, fu, fv)) < 0)
				c = BLACK;
			*d++ = (uint8_t)c;
			u += near.rx;
			v += near.ry;
			fu += far.rx;
			fv += far.ry;
		}
		near.u += near.ry;
		near.v -= near.rx;
		far.u += far.ry;
		far.v -= far.rx;
	}
}

/* ident: 4 letters or up to a zero */
static void label(uint8_t *frame, int32_t x, int32_t y, const char *ident, uint8_t color)
{
	char s[8];

	snprintf(s, sizeof s, "%.7s", ident);
	if (x + LCD_W * (int)strlen(s) <= page.x1 && x >= page.x0 && y >= page.y0 && y + 7 <= page.y1)
		lcd_text(frame, (int)x, (int)y, s, 1, color);
}

/* "SFC", "5500 FT" or "FL85" */
static void limit(char *text, size_t size, int32_t feet, int32_t above)
{
	if (!feet)
		snprintf(text, size, "SFC");
	else
		snprintf(text, size, above == ABOVE_LEVEL ? "FL%ld" : above == ABOVE_GROUND ? "%ld FT AGL" : "%ld FT",
		         above == ABOVE_LEVEL ? (long)feet / 100 : (long)feet);
}

static void draw_airspace(uint8_t *frame, const map_t *m, const airspace_t *a, int bold)
{
	const int32_t reach = (a->reach >> 8) * 23 / m->scale + 1;      /* to a corner of the square round it */
	int32_t x, y, x0, y0, x1, y1, k;

	on_map(m, a->centre.x, a->centre.y, &x, &y);
	if (x + reach < page.x0 || x - reach >= page.x1 || y + reach < page.y0 || y - reach >= page.y1)
		return;
	on_map(m, a->at[a->corners - 1].x, a->at[a->corners - 1].y, &x0, &y0);
	for (k = 0; k < a->corners; k++, x0 = x1, y0 = y1) {
		on_map(m, a->at[k].x, a->at[k].y, &x1, &y1);
		if (a->kind == AIR_ATZ && !bold)
			lcd_dots(frame, &page, x0, y0, x1, y1, AIRSPACE);
		else
			lcd_line(frame, &page, x0, y0, x1, y1, AIRSPACE);
		if (bold) {
			lcd_line(frame, &page, x0 + 1, y0, x1 + 1, y1, AIRSPACE);
			lcd_line(frame, &page, x0, y0 + 1, x1, y1 + 1, AIRSPACE);
		}
	}
}

/* A small diamond, edged in black. */
static void draw_visual(uint8_t *frame, const map_t *m, const vec2 *at, uint8_t color)
{
	int32_t x, y;
	int i;

	on_map(m, at->x, at->y, &x, &y);
	if (x < page.x0 + 3 || x >= page.x1 - 3 || y < page.y0 + 3 || y >= page.y1 - 3)
		return;
	for (i = -3; i <= 3; i++) {
		const int half = 3 - abs(i);

		box(frame, (int)x - half, (int)y + i, (int)x + half + 1, (int)y + i + 1, BLACK);
		if (half)
			box(frame, (int)x - half + 1, (int)y + i, (int)x + half, (int)y + i + 1, color);
	}
}

static void draw_lane(uint8_t *frame, const map_t *m, const lane_t *l)
{
	int32_t x0, y0, x1, y1, k;

	on_map(m, l->at[0].x, l->at[0].y, &x0, &y0);
	for (k = 1; k < l->corners; k++, x0 = x1, y0 = y1) {
		on_map(m, l->at[k].x, l->at[k].y, &x1, &y1);
		lcd_dashes(frame, &page, x0, y0, x1, y1, BY_EYE);
	}
}

static void draw_pointer(uint8_t *frame, const gps_t *g, const map_t *m, const scene_t *s, const vec3 *pos)
{
	const vec3 at = gps_pointer(g, pos);
	const int visual = gps_pointed_visual(g, s, pos);
	const int32_t space = visual < 0 ? gps_pointed(g, s, pos, 0) : -1;
	const char *name = "F7 F8 - = MOVE IT", *key = "";
	vec3 to = at;
	char text[40];
	int32_t x, y, miles;
	int i, y2;

	if (visual >= 0) {
		to.x = s->visual[visual].at.x;          /* it is not quite at the pointer */
		to.y = s->visual[visual].at.y;
		name = s->visual[visual].name;
		key = "D GO TO";
		draw_visual(frame, m, &s->visual[visual].at, WHITE);
	} else if (space >= 0) {
		name = s->airspace[space].name;
		key = "RET REVIEW";
		draw_airspace(frame, m, &s->airspace[space], 1);
	}
	miles = nav_miles10(nav_distance(pos, &to));
	on_map(m, at.x, at.y, &x, &y);
	for (i = 0; i < 8; i++)                         /* an arrow, its tip there */
		lcd_line(frame, &page, x + i / 3, y + i, x + i - i / 3, y + i - i / 3, WHITE);
	y2 = page.y0 + (name[first_line(name)] ? 20 : 11);
	box(frame, page.x0, page.y0, page.x1, y2 + 9, BLACK);
	draw_name(frame, page.y0 + 2, page.y0 + 11, name, GREEN);
	snprintf(text, sizeof text, "%03lu %3ld.%ldNM", (unsigned long)nav_true(nav_bearing(pos, &to), pos) * 360 >> 16, (long)miles / 10, (long)miles % 10);
	lcd_text(frame, PAGE_X, y2, text, 1, GREEN);
	lcd_text(frame, page.x1 - 2 - LCD_W * (int)strlen(key), y2, key, 1, CYAN);
}

/* Whether an airport is on the map: the small ones only close by. */
static int airport_shown(const gps_t *g, const scene_t *s, const airport_t *a)
{
	int32_t longest = 0, i;

	if (g->range <= 4)
		return 1;
	for (i = 0; i < a->channels; i++)
		if (strstr(s->channel[a->channel + i].name, "TOWER"))
			longest = 1600;                 /* metres: it counts as one of medium size */
	for (i = 0; i < a->strips; i++) {
		const strip_t *r = &s->strip[a->strip + i];
		const int32_t dx = labs(r->x1 - r->x0) >> 8, dy = labs(r->y1 - r->y0) >> 8;
		const int32_t length = (int32_t)fx_isqrt((uint32_t)(dx * dx + dy * dy));

		if (length > longest)
			longest = length;
	}
	return longest > (g->range <= 6 ? 1524 : 2469);
}

static void draw_map(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f)
{
	const angle_t up = flight_track(f);
	map_t m = { f->pos, fx_sin(up), fx_cos(up), gps_range[g->range] * 1852L * 16 / 10 / REACH };
	char text[24];
	int32_t x, y, x1 = 0, y1 = 0;
	uint32_t i;
	place_t p;
	int n;

	if (s->map.at)
		draw_land(frame, &m, s);
	for (i = 0; !g->less && i < s->airways; i++) {
		on_map(&m, s->airway[i].end[0].x, s->airway[i].end[0].y, &x, &y);
		on_map(&m, s->airway[i].end[1].x, s->airway[i].end[1].y, &x1, &y1);
		lcd_line(frame, &page, x, y, x1, y1, AIRWAY);
	}
	for (i = 0; i < s->airspaces; i++)
		if (gps_drawn(g, &s->airspace[i]))
			draw_airspace(frame, &m, &s->airspace[i], 0);
	for (i = 0; gps_lanes_drawn(g) && i < s->lanes; i++)
		draw_lane(frame, &m, &s->lane[i]);
	for (i = 0; gps_visuals_drawn(g) && i < s->visuals; i++)
		draw_visual(frame, &m, &s->visual[i].at, BY_EYE);
	for (i = 0; g->range <= 4 && i < s->strips; i++) {      /* further out they are only dots */
		on_map(&m, s->strip[i].x0, s->strip[i].y0, &x, &y);
		on_map(&m, s->strip[i].x1, s->strip[i].y1, &x1, &y1);
		lcd_line(frame, &page, x, y, x1, y1, WHITE);
	}
	for (n = 0; n < g->stops; n++, x1 = x, y1 = y) {        /* the flight plan */
		on_map(&m, g->fix[n].at.x, g->fix[n].at.y, &x, &y);
		if (n)
			lcd_line(frame, &page, x1, y1, x, y, WHITE);
		if (!n || n == g->stops - 1 || g->by_eye || x < page.x0 + 2 || x >= page.x1 - 2 || y < page.y0 + 2 || y >= page.y1 - 2)
			continue;
		box(frame, (int)x - 1, (int)y - 1, (int)x + 2, (int)y + 2, WHITE);
		label(frame, x + 4, y - 3, g->fix[n].name, n == g->stop ? MAGENTA : WHITE);
	}
	if (g->proc >= 0) {             /* the procedure, and how to go round */
		const procedure_t *a = &s->procedure[g->proc];
		const waypoint_t *at = a->at;
		const int land = a->land < 0 ? (int)a->points : (int)a->land;

		for (n = g->start; n >= 0; n = gps_next(a, n)) {
			const uint8_t color = n == g->leg ? MAGENTA : n > land ? KEY_NOTE : WHITE;

			on_map(&m, at[n].pos.x, at[n].pos.y, &x, &y);
			if (n != g->start)
				lcd_line(frame, &page, x1, y1, x, y, color);
			x1 = x;
			y1 = y;
			if (x < page.x0 + 2 || x >= page.x1 - 2 || y < page.y0 + 2 || y >= page.y1 - 2)
				continue;
			box(frame, (int)x - 1, (int)y - 1, (int)x + 2, (int)y + 2, color);
			if (n != land && (land == a->points || n != a->points - 1))
				label(frame, x + 4, y - 3, at[n].name, color);
		}
	}
	if (gps_goal(g, s, &p)) {
		on_map(&m, g->from.x, g->from.y, &x, &y);
		on_map(&m, p.pos.x, p.pos.y, &x1, &y1);
		lcd_line(frame, &page, x, y, x1, y1, MAGENTA);
		if (p.kind == GPS_VISUAL)
			draw_visual(frame, &m, &s->visual[g->target - gps_places(s)].at, MAGENTA);
	}
	for (n = gps_places(s); n-- > 0; ) {    /* the nearest, and the airports, on top */
		const int chosen = n == g->target;

		if (!gps_place(s, n, &p))
			continue;
		if (!chosen && (g->less == 3 || (p.kind == NAV_NDB && g->range > 4) || (!p.kind && !airport_shown(g, s, &s->airport[n]))))
			continue;
		snprintf(text, sizeof text, "%.4s", p.ident);
		on_map(&m, p.pos.x, p.pos.y, &x, &y);
		if (x < page.x0 + 3 || x >= page.x1 - 3 || y < page.y0 + 3 || y >= page.y1 - 3)
			continue;
		if (p.kind == NAV_VOR) {        /* a square with a dot */
			box(frame, (int)x - 3, (int)y - 3, (int)x + 4, (int)y + 4, CYAN);
			box(frame, (int)x - 2, (int)y - 2, (int)x + 3, (int)y + 3, BLACK);
			box(frame, (int)x, (int)y, (int)x + 1, (int)y + 1, CYAN);
		} else if (p.kind) {            /* a ring of dots */
			lcd_dots(frame, &page, x - 2, y - 2, x + 2, y - 2, MAGENTA);
			lcd_dots(frame, &page, x - 2, y + 2, x + 2, y + 2, MAGENTA);
			box(frame, (int)x, (int)y, (int)x + 1, (int)y + 1, MAGENTA);
		} else if (g->range > 2) {      /* a disc with a runway */
			box(frame, (int)x - 1, (int)y - 2, (int)x + 2, (int)y + 3, MAGENTA);
			box(frame, (int)x - 2, (int)y - 1, (int)x + 3, (int)y + 2, MAGENTA);
			box(frame, (int)x - 1, (int)y, (int)x + 2, (int)y + 1, WHITE);
		}
		label(frame, x + 5, p.kind || y - 8 < page.y0 ? y + 2 : y - 8, text, chosen ? MAGENTA : WHITE);
	}
	if (g->pointing)
		draw_pointer(frame, g, &m, s, &f->pos);
	else {
		snprintf(text, sizeof text, "%03lu", (unsigned long)nav_true(up, &f->pos) * 360 >> 16);
		box(frame, OWN_X - 11, page.y0, OWN_X + 11, page.y0 + 10, BLACK);
		lcd_text(frame, OWN_X - 9, page.y0 + 2, text, 1, WHITE);
	}
	/* us */
	for (n = 0; n < 11; n++) {
		static const uint16_t plane[11] = { 0x020, 0x020, 0x070, 0x070, 0x3fe, 0x7ff, 0x070, 0x020, 0x020, 0x0f8, 0x0f8 };
		uint8_t *d = frame + (OWN_Y - 5 + n) * SCREEN_W + OWN_X - 5;
		int k;

		for (k = 0; k < 11; k++, d++)
			if (plane[n] >> (10 - k) & 1)
				*d = WHITE;
	}
	n = gps_range[g->range];
	snprintf(text, sizeof text, n % 10 ? "%d.%dNM" : "%dNM", n / 10, n % 10);
	if (g->less)
		snprintf(text + strlen(text), sizeof text - strlen(text), "-%d", g->less);
	box(frame, page.x0, page.y1 - 10, page.x0 + LCD_W * (int)strlen(text) + 4, page.y1, BLACK);
	lcd_text(frame, page.x0 + 2, page.y1 - 8, text, 1, WHITE);
}

/* Marks the line chosen; returns the colour to write it in. */
static uint8_t list_line(uint8_t *frame, int y, int chosen)
{
	if (chosen)
		box(frame, page.x0 + 1, y - 2, page.x1 - 1, y + 9, CYAN);
	return chosen ? BLACK : WHITE;
}

static void draw_nearest(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f)
{
	static const char *const kinds[] = { "APT", "NDB", "VOR" };
	const int first = g->line >= LINES ? g->line - LINES + 1 : 0;
	int i;

	lcd_text(frame, PAGE_X, 7, "PLACE     BRG   NM   FREQ", 1, CYAN);
	for (i = 0; i < LINES; i++) {
		const int n = gps_nearest(s, &f->pos, first + i);
		const int32_t y = LINE_Y(i);
		int32_t miles;
		char text[48];
		uint8_t ink;
		place_t p;

		if (n < 0 || !gps_place(s, n, &p))
			break;
		ink = list_line(frame, (int)y, first + i == g->line);
		miles = nav_miles10(nav_distance(&f->pos, &p.pos));
		snprintf(text, sizeof text, "%-4.4s %s %03lu%4ld.%ld", p.ident, kinds[p.kind],
		         (unsigned long)nav_true(nav_bearing(&f->pos, &p.pos), &f->pos) * 360 >> 16, (long)miles / 10, (long)miles % 10);
		lcd_text(frame, PAGE_X, (int)y, text, 1, ink);
		if (p.kind == NAV_VOR)
			snprintf(text, sizeof text, "%ld.%02ld", (long)p.frequency / 100, (long)p.frequency % 100);
		else if (p.kind == NAV_NDB)
			snprintf(text, sizeof text, "%ld", (long)p.frequency);
		else
			text[0] = 0;
		lcd_text(frame, page.x1 - 2 - LCD_W * (int)strlen(text), (int)y, text, 1, ink);
	}
}

static void draw_channels(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f)
{
	const airport_t *a = gps_airport(s, &f->pos);
	const int first = g->line >= LINES ? g->line - LINES + 1 : 0;
	char text[48];
	line_t l;
	int i;

	if (!a) {
		lcd_text(frame, PAGE_X, 7, "NO AIRPORT NEAR", 1, YELLOW);
		return;
	}
	snprintf(text, sizeof text, "%.4s %.23s", a->ident, a->name);
	lcd_text(frame, PAGE_X, 7, text, 1, CYAN);
	for (i = 0; i < LINES && gps_line(s, a, &f->pos, first + i, &l); i++) {
		const uint8_t ink = list_line(frame, LINE_Y(i), first + i == g->line);
		const long khz = (long)l.frequency * (l.vloc ? 10 : 1);

		snprintf(text, sizeof text, l.vloc ? "ILS %.4s" : "%.20s", l.name);
		lcd_text(frame, PAGE_X, LINE_Y(i), text, 1, ink);
		snprintf(text, sizeof text, "%ld.%03ld", khz / 1000, khz % 1000);
		lcd_text(frame, page.x1 - 4 - LCD_W * 7, LINE_Y(i), text, 1, ink);
	}
}

static void draw_procedures(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f)
{
	static const char *const from[8] = { "NORTH", "NORTH EAST", "EAST", "SOUTH EAST", "SOUTH", "SOUTH WEST", "WEST", "NORTH WEST" };
	static const char *const kinds[] = { "APPROACHES", "APPROACHES", "DEPARTURES", "ARRIVALS" };
	const int first = g->line >= LINES ? g->line - LINES + 1 : 0;
	const procedure_t *p;
	char text[48], high[24], knots[16];
	int i;

	if (g->view == PROC_KINDS) {
		lcd_text(frame, PAGE_X, 7, s->procedures ? "CHOOSE WHERE AND WHAT" : "NO PROCEDURES HERE", 1, CYAN);
		for (i = 0; i < LINES && gps_group(s, first + i) < s->procedures; i++) {
			p = &s->procedure[gps_group(s, first + i)];
			snprintf(text, sizeof text, "%.4s %s", p->airport, kinds[p->kind]);
			lcd_text(frame, PAGE_X, LINE_Y(i), text, 1, list_line(frame, LINE_Y(i), first + i == g->line));
		}
		return;
	}
	if (g->view == PROC_LIST) {
		const uint32_t begin = gps_group(s, g->group), end = gps_group(s, g->group + 1);

		p = &s->procedure[begin];
		snprintf(text, sizeof text, "%.4s %s", p->airport, kinds[p->kind]);
		lcd_text(frame, PAGE_X, 7, text, 1, CYAN);
		for (i = 0; i < LINES && begin + (uint32_t)(first + i) < end; i++) {
			p = &s->procedure[begin + (uint32_t)(first + i)];
			if (p->kind == PROC_ILS)
				snprintf(text, sizeof text, "%-9s %ld.%02ld", p->name, (long)p->frequency / 100, (long)p->frequency % 100);
			else if (p->kind == PROC_DEPARTURE)
				snprintf(text, sizeof text, "%-9s RWY %.4s", p->name, p->runway);
			else
				snprintf(text, sizeof text, "%-9s FROM %s", p->name, p->at[0].name);
			if (p->kind == PROC_GPS)
				text[strlen(p->name)] = 0;
			lcd_text(frame, PAGE_X, LINE_Y(i), text, 1, list_line(frame, LINE_Y(i), first + i == g->line));
		}
		return;
	}
	p = &s->procedure[g->view == PROC_START ? g->pick : g->proc];
	title(text, sizeof text, p);
	lcd_text(frame, PAGE_X, 7, text, 1, CYAN);
	if (g->view == PROC_START)
		lcd_text(frame, page.x1 - 4 - LCD_W * 7, 7, "JOIN AT", 1, CYAN);
	lcd_text(frame, PAGE_X, LINE_Y(LINES) - 5, p->kind == PROC_ILS ? "GENERATED, NOT A REAL CHART" : "NATS DATA, NOT FOR FLYING", 1, YELLOW);
	if (g->view == PROC_START) {
		for (i = 0; i < p->joins; i++) {
			const angle_t way = nav_bearing(&p->at[p->turn].pos, &p->at[i].pos);
			const angle_t on = nav_bearing(&p->at[p->turn].pos, &p->at[p->turn + 1].pos);

			if (i == p->turn || labs((int16_t)(way + 0x8000 - on)) < (int32_t)DEG(20))
				snprintf(text, sizeof text, "%-6s STRAIGHT IN", p->at[i].name);
			else
				snprintf(text, sizeof text, "%-6s FROM %s", p->at[i].name, from[(angle_t)(way + 0x1000) >> 13]);
			lcd_text(frame, PAGE_X, LINE_Y(i), text, 1, list_line(frame, LINE_Y(i), i == g->line));
		}
		return;
	}
	for (i = 0; i < LINES && gps_plan(g, s, first + i) >= 0; i++) {
		const int leg = gps_plan(g, s, first + i), y = LINE_Y(i);
		const waypoint_t *w = &p->at[leg];
		vec3 level = f->pos;
		int32_t miles;
		uint8_t ink = list_line(frame, y, first + i == g->line);

		level.z = w->pos.z;
		miles = nav_miles10(nav_distance(&level, &w->pos));
		if (first + i != g->line)
			ink = leg == g->leg ? MAGENTA : p->land > 0 && leg > p->land ? KEY : ink;
		knots[0] = 0;
		if (w->knots)
			snprintf(knots, sizeof knots, "%ldKT", (long)w->knots);
		snprintf(text, sizeof text, "%c%-6s%3ld.%ldNM %8s %s", leg == g->leg ? '>' : ' ', w->name,
		         (long)miles / 10, (long)miles % 10, height(high, sizeof high, w), knots);
		lcd_text(frame, PAGE_X, y, text, 1, ink);
	}
	if (i < LINES)
		lcd_text(frame, PAGE_X, LINE_Y(i), " CHOOSE ANOTHER", 1, list_line(frame, LINE_Y(i), first + i == g->line));
}

static void draw_runways(uint8_t *frame, const scene_t *s, const flight_t *f)
{
	const airport_t *a = gps_airport(s, &f->pos);
	char text[48];
	int i;

	snprintf(text, sizeof text, "%.4s  WIND %03d AT %d KT", a ? a->ident : "", f->weather.at[0].from, f->weather.at[0].knots);
	lcd_text(frame, PAGE_X, 7, text, 1, CYAN);
	for (i = 0; a && i < a->strips * 2 && i < LINES; i++) {
		const strip_t *r = &s->strip[a->strip + i / 2];
		const vec3 from = { r->x0, r->y0, 0 }, to = { r->x1, r->y1, 0 };
		const angle_t heading = i & 1 ? nav_bearing(&to, &from) : nav_bearing(&from, &to);
		int ahead, right;

		wind_on(&f->weather, heading, &ahead, &right);
		snprintf(text, sizeof text, "%03lu  %s%3d  CROSS%3d %s", (unsigned long)nav_true(heading, &from) * 360 >> 16,
		         ahead < 0 ? "TAIL" : "HEAD", abs(ahead), abs(right), right < 0 ? "LEFT" : right ? "RIGHT" : "");
		lcd_text(frame, PAGE_X, LINE_Y(i), text, 1, ahead < 0 ? KEY_NOTE : WHITE);
	}
}

static void draw_wind(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f)
{
	const wind_t *w = &f->weather;
	char text[48];
	int i;

	if (g->runways) {
		draw_runways(frame, s, f);
		return;
	}
	lcd_text(frame, PAGE_X, 7, "WIND       FROM     KNOTS", 1, CYAN);
	lcd_text(frame, PAGE_X, LINE_Y(LINES) - 5, "F1F2 TURN  F3F4 SET  W RWYS", 1, YELLOW);
	for (i = 0; i < WIND_LINES; i++) {
		const int layer = LINE_SURFACE - i;

		if (layer > 0)
			snprintf(text, sizeof text, "%5d FT   %03d    %5d", wind_feet[layer], w->at[layer].from, w->at[layer].knots);
		else if (!layer)
			snprintf(text, sizeof text, "SURFACE    %03d    %5d", w->at[0].from, w->at[0].knots);
		else if (i == LINE_GUSTS)
			snprintf(text, sizeof text, "GUSTS                 %s", w->gusts ? "ON" : "OFF");
		else if (i == LINE_SHEAR)
			snprintf(text, sizeof text, w->shear ? "SHEAR AT         %5d FT" : "SHEAR AT              OFF", w->shear);
		else
			snprintf(text, sizeof text, w->burst ? "BURST %-12s%4d KT" : "BURST %-12s    OFF", w->hidden ? "SOMEWHERE" : "ON FINAL", w->burst);
		lcd_text(frame, PAGE_X, LINE_Y(i), text, 1, list_line(frame, LINE_Y(i), i == g->line));
	}
}

static const char *air_status(char *text, size_t size, const alert_t *a)
{
	static const char *const what[] = { "NO ALARM", "INSIDE", "< 2NM, AHEAD", "< 2NM", "AHEAD" };

	if (a->status == AIR_AHEAD || a->status == AIR_NEAR_AHEAD)
		snprintf(text, size, "%s %ld:%02ld", what[a->status], (long)a->seconds / 60, (long)a->seconds % 60);
	else
		snprintf(text, size, "%s", what[a->status]);
	return text;
}

static void draw_alerts(uint8_t *frame, const gps_t *g, const scene_t *s)
{
	const int rows = LINES / 2, first = g->line >= rows ? g->line - rows + 1 : 0;
	char text[32];
	int i;

	lcd_text(frame, PAGE_X, 7, g->alerts ? "NEAREST AIRSPACE" : "NO AIRSPACE NEAR OR AHEAD", 1, CYAN);
	for (i = 0; i < rows && first + i < g->alerts; i++) {
		const alert_t *a = &g->alert[first + i];
		const int y = LINE_Y(i * 2);

		lcd_text(frame, PAGE_X, y, s->airspace[a->space].name, 1, list_line(frame, y, first + i == g->line));
		lcd_text(frame, PAGE_X + 12, y + 11, air_status(text, sizeof text, a), 1, a->status == AIR_INSIDE ? YELLOW : GREEN);
	}
}

/* All about one airspace. */
static void draw_review(uint8_t *frame, const gps_t *g, const scene_t *s)
{
	static const char *const kinds[AIR_KINDS] = { "TRANSPONDER ZONE", "RADIO ZONE", "TERMINAL AREA", "CONTROL AREA", "CONTROL ZONE", "LOCAL FLYING ZONE",
		"AIR TRAFFIC ZONE", "RESTRICTED AREA", "DANGER AREA", "PROHIBITED AREA" };
	const airspace_t *a = &s->airspace[g->review];
	alert_t now = { 0, AIR_CLEAR, 0 };
	char text[40];
	int i;

	for (i = 0; i < g->alerts; i++)
		if (g->alert[i].space == g->review)
			now = g->alert[i];
	snprintf(text, sizeof text, a->letter[0] ? "%s, CLASS %s" : "%s", kinds[a->kind], a->letter);
	lcd_text(frame, PAGE_X, 7, text, 1, CYAN);
	lcd_text(frame, PAGE_X, 20, a->name, 1, WHITE);
	lcd_text(frame, PAGE_X, 40, "CONTROLLED BY", 1, CYAN);
	lcd_text(frame, PAGE_X, 52, a->control[0] ? a->control : "NOBODY", 1, GREEN);
	if (a->khz) {
		snprintf(text, sizeof text, "%ld.%03ld", (long)a->khz / 1000, (long)a->khz % 1000);
		lcd_text(frame, PAGE_X, 63, text, 2, GREEN);
	}
	lcd_text(frame, PAGE_X, 88, "STATUS", 1, CYAN);
	lcd_text(frame, PAGE_X, 100, air_status(text, sizeof text, &now), 1, now.status == AIR_INSIDE ? YELLOW : GREEN);
	lcd_text(frame, PAGE_X + 108, 88, "LIMITS", 1, CYAN);
	limit(text, sizeof text, a->high, a->high_above);
	lcd_text(frame, PAGE_X + 108, 100, text, 1, GREEN);
	box(frame, PAGE_X + 108, 110, page.x1 - 6, 111, CYAN);
	limit(text, sizeof text, a->low, a->low_above);
	lcd_text(frame, PAGE_X + 108, 114, text, 1, GREEN);
	if (a->khz)
		lcd_text(frame, PAGE_X, page.y1 - 21, "RET  FREQUENCY TO STANDBY", 1, KEY_NOTE);
	lcd_text(frame, PAGE_X, page.y1 - 10, "- =  OTHERS     DEL  BACK", 1, KEY_NOTE);
}

static void draw_plan(uint8_t *frame, const gps_t *g, const flight_t *f)
{
	const int first = g->line >= LINES ? g->line - LINES + 1 : 0;
	char text[48];
	int i;

	if (!g->stops) {
		lcd_text(frame, PAGE_X, 7, "NO FLIGHT PLAN: ESC, NEW FLIGHT", 1, YELLOW);
		return;
	}
	snprintf(text, sizeof text, "%.4s TO %.4s", g->fix[0].name, g->fix[g->stops - 1].name);
	lcd_text(frame, PAGE_X, 7, text, 1, CYAN);
	lcd_text(frame, page.x1 - 4 - LCD_W * 3, 7, "DTK", 1, CYAN);
	for (i = 0; i < LINES && first + i < g->stops; i++) {
		const int n = first + i;
		const vec3 at = { g->fix[n].at.x, g->fix[n].at.y, f->pos.z };
		const vec3 before = { g->fix[n ? n - 1 : 0].at.x, g->fix[n ? n - 1 : 0].at.y, f->pos.z };
		const int32_t miles = nav_miles10(nav_distance(&f->pos, &at));
		uint8_t ink = list_line(frame, LINE_Y(i), n == g->line);

		if (n != g->line && g->leg < 0 && n == g->stop)
			ink = MAGENTA;
		snprintf(text, sizeof text, "%c%-16.16s%4ld.%ldNM ", g->leg < 0 && n == g->stop ? '>' : ' ', g->fix[n].name, (long)miles / 10, (long)miles % 10);
		if (n)
			snprintf(text + strlen(text), 4, "%03lu", (unsigned long)nav_true(nav_bearing(&before, &at), &before) * 360 >> 16);
		lcd_text(frame, PAGE_X, LINE_Y(i), text, 1, ink);
	}
}

void gps_message(uint8_t *frame, const gps_t *g)
{
	if (!g->message)
		return;
	/* on the right: the radio has the left */
	box(frame, SCREEN_W - 7 - LCD_W * 5, 4, SCREEN_W - 4, 15, YELLOW);
	lcd_text(frame, SCREEN_W - 5 - LCD_W * 5, 6, "MSG N", 1, BLACK);
}

void gps_draw(uint8_t *frame, const gps_t *g, const scene_t *s, const flight_t *f, const nav_reading *nav, int squawk)
{
	draw_case(frame);
	lcd_fill(frame, &screen, EDGE);
	lcd_fill(frame, &page, BLACK);
	if (g->review >= 0)
		draw_review(frame, g, s);
	else switch (g->page) {
	case GPS_AIRSPACE: draw_alerts(frame, g, s); break;
	case GPS_NAV:     draw_nav(frame, g, s, f, nav); break;
	case GPS_MAP:     draw_map(frame, g, s, f); break;
	case GPS_NEAREST: draw_nearest(frame, g, s, f); break;
	case GPS_RADIO:   draw_channels(frame, g, s, f); break;
	case GPS_PROC:    draw_procedures(frame, g, s, f); break;
	case GPS_PLAN:    draw_plan(frame, g, f); break;
	case GPS_WIND:    draw_wind(frame, g, s, f); break;
	}
	draw_radios(frame, g, s, f, squawk);
	draw_foot(frame, g);
}
