#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/menu.h"

int menu_open(menu_t *m, const scene_t *s, const plans_t *p, const flying_t *y)
{
	memset(m, 0, sizeof *m);
	m->scene = s;
	m->plans = p;
	m->flying = y;
	m->found = malloc(((size_t)(p ? p->fields : 0) + 1) * sizeof *m->found);
	return m->found != NULL;
}

void menu_close(menu_t *m)
{
	free(m->found);
	m->found = NULL;
}

static void go(menu_t *m, int screen, int line)
{
	m->screen = screen;
	m->line = line;
	m->message = NULL;
	m->sure = 0;
}

void menu_show(menu_t *m)
{
	go(m, SCREEN_MAIN, MAIN_CONTINUE);
}

static int step(int line, int by, int lines)
{
	return lines ? (line + by + lines) % lines : 0;
}

/* ---- the plan */

static void work_out(menu_t *m)
{
	plan_total(&m->total, &m->plan, &m->flying->f.weather);
	m->spaces = m->plan.ifr ? 0 : plan_spaces(&m->plan, m->scene, m->space, (int)(sizeof m->space / sizeof *m->space));
	m->message = NULL;
}

static void suggest(menu_t *m)
{
	char runway[4];

	flying_runway(m->flying, m->scene, m->plan.from, runway);
	plan_suggest(&m->plan, m->plans, m->scene, runway);
	work_out(m);
}

static void new_plan(menu_t *m)
{
	const airport_t *a = gps_airport(m->scene, &m->flying->f.pos);

	go(m, SCREEN_PLAN, m->plan.from[0] ? PLAN_FROM : PLAN_TO);
	if (!m->plan.from[0] && a && flying_can_begin(m->scene, a->ident))
		snprintf(m->plan.from, sizeof m->plan.from, "%.4s", a->ident);
	suggest(m);
}

static void find(menu_t *m)
{
	vec2 near = { m->flying->f.pos.x, m->flying->f.pos.y };
	const int from = plan_field(m->plans, m->plan.from);

	if (from >= 0)
		near = m->plans->field[from].pos;
	m->rows = plan_find(m->plans, m->text, &near, m->found);
	m->line = 0;
}

static menu_does plan_key(menu_t *m, int key)
{
	const int by = key == MENU_RIGHT ? 1 : key == MENU_LEFT ? -1 : 0;
	char runway[4];

	if (key == MENU_ESC)
		go(m, SCREEN_MAIN, MAIN_NEW);
	else if (key == MENU_UP || key == MENU_DOWN)
		m->line = step(m->line, key == MENU_UP ? -1 : 1, PLAN_LINES);
	else if (m->line <= PLAN_TO && (key == MENU_RETURN || key > ' ')) {
		const int which = m->line;

		go(m, SCREEN_AIRPORT, 0);
		m->text[0] = 0;
		if (key > ' ')
			snprintf(m->text, sizeof m->text, "%c", key);
		find(m);
		m->sure = which;                /* the line to go back to */
	} else if (m->line == PLAN_RULES && (by || key == MENU_RETURN)) {
		m->plan.ifr = !m->plan.ifr;
		suggest(m);
	} else if (m->line == PLAN_FEET && by) {
		plan_climb(&m->plan, by);
		work_out(m);
	} else if (m->line == PLAN_ROUTE && by && m->plan.routes) {
		flying_runway(m->flying, m->scene, m->plan.from, runway);
		plan_choose(&m->plan, m->plans, m->scene, runway, step(m->plan.route, by, m->plan.routes));
		work_out(m);
	} else if (m->line == PLAN_FLY && key == MENU_RETURN) {
		if (!m->plan.points)
			m->message = "CHOOSE WHERE FROM AND WHERE TO";
		else if (!flying_can_begin(m->scene, m->plan.from))
			m->message = "NO SCENERY THERE YET: YOU CAN PLAN IT BUT NOT FLY IT";
		else
			return MENU_FLY;
	}
	return MENU_STAY;
}

static menu_does airport_key(menu_t *m, int key)
{
	const size_t n = strlen(m->text);
	const int back = m->sure;

	if (key == MENU_UP || key == MENU_DOWN)
		m->line = step(m->line, key == MENU_UP ? -1 : 1, m->rows);
	else if (key == MENU_RUBOUT && n) {
		m->text[n - 1] = 0;
		find(m);
	} else if (key >= ' ' && n < sizeof m->text - 1) {
		m->text[n] = (char)key;
		m->text[n + 1] = 0;
		find(m);
	} else if (key == MENU_ESC || (key == MENU_RETURN && m->rows)) {
		if (key == MENU_RETURN)
			strcpy(back == PLAN_TO ? m->plan.to : m->plan.from, m->plans->field[m->found[m->line]].ident);
		go(m, SCREEN_PLAN, key == MENU_ESC ? back : back + 1);
		suggest(m);
	}
	return MENU_STAY;
}

/* ---- files */

static menu_does save_key(menu_t *m, int key)
{
	const size_t n = strlen(m->text);
	int i;

	if (key == MENU_ESC) {
		go(m, SCREEN_MAIN, MAIN_SAVE);
	} else if (key == MENU_RETURN && n) {
		for (i = 0; i < m->saves && !m->sure; i++)
			if (!strcmp(m->saved[i], m->text)) {
				m->sure = 1;
				m->message = "THERE IS ONE ALREADY: RETURN REPLACES IT";
				return MENU_STAY;
			}
		return MENU_SAVE;
	} else {
		if (key == MENU_RUBOUT && n)
			m->text[n - 1] = 0;
		else if (n < MENU_NAME && ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') || key == '-' || (key == ' ' && n))) {
			m->text[n] = (char)key;
			m->text[n + 1] = 0;
		} else
			return MENU_STAY;
		m->sure = 0;
		m->message = NULL;
	}
	return MENU_STAY;
}

static menu_does load_key(menu_t *m, int key)
{
	if (key == MENU_ESC)
		go(m, SCREEN_MAIN, MAIN_LOAD);
	else if (key == MENU_UP || key == MENU_DOWN) {
		m->line = step(m->line, key == MENU_UP ? -1 : 1, m->saves);
		m->message = NULL;
	} else if (key == MENU_RETURN && m->saves) {
		strcpy(m->text, m->saved[m->line]);
		return MENU_LOAD;
	}
	return MENU_STAY;
}

static menu_does main_key(menu_t *m, int key)
{
	const plan_t *p = &m->flying->plan;

	if (key == MENU_ESC)
		return MENU_RESUME;
	if (key == MENU_UP || key == MENU_DOWN) {
		m->line = step(m->line, key == MENU_UP ? -1 : 1, MAIN_LINES);
		m->message = NULL;
	}
	if (key != MENU_RETURN)
		return MENU_STAY;
	switch (m->line) {
	case MAIN_CONTINUE:
		return MENU_RESUME;
	case MAIN_NEW:
		if (m->plans)
			new_plan(m);
		else
			m->message = "THE FILE WITH THE ROUTES IS MISSING OR DAMAGED";
		break;
	case MAIN_SAVE:
		go(m, SCREEN_SAVE, 0);
		snprintf(m->text, sizeof m->text, "%s%s%s", p->points ? p->from : "FLIGHT", p->points ? "-" : "", p->points ? p->to : "");
		break;
	case MAIN_LOAD:
		go(m, SCREEN_LOAD, 0);
		break;
	case MAIN_CONTROLS:
		go(m, SCREEN_CONTROLS, 0);
		break;
	default:
		return MENU_QUIT;
	}
	return MENU_STAY;
}

menu_does menu_key(menu_t *m, int key)
{
	switch (m->screen) {
	case SCREEN_PLAN:
		return plan_key(m, key);
	case SCREEN_AIRPORT:
		return airport_key(m, key);
	case SCREEN_SAVE:
		return save_key(m, key);
	case SCREEN_LOAD:
		return load_key(m, key);
	case SCREEN_CONTROLS:
		if (key == MENU_ESC || key == MENU_RETURN)
			go(m, SCREEN_MAIN, MAIN_CONTROLS);
		return MENU_STAY;
	default:
		return main_key(m, key);
	}
}
