/* Air traffic control, by text: whoever is on the frequency of the talking radio. Headings are true, like everything on the panel. */
#ifndef CORE_ATC_H
#define CORE_ATC_H

#include "core/plan.h"
#include "core/traffic.h"

enum { ATC_NOBODY, ATC_ATIS, ATC_TOWER, ATC_APPROACH, ATC_GROUND, ATC_RADIO };
enum { ATC_WAIT_OFF = 1, ATC_WAIT_BASE, ATC_WAIT_LAND };        /* to be cleared, or told to turn */
enum { ATC_THEY, ATC_WE, ATC_OTHERS };          /* who speaks */
enum { ATC_IDLE, ATC_CIRCUIT, ATC_LEAVING, ATC_JOINING, ATC_VECTORS, ATC_OWN_NAV, ATC_ILS, ATC_MAYDAY };

#define ATC_TEXT 200
#define ATC_ITEMS 9

typedef struct {
	uint32_t now;                   /* ms */
	int32_t com;                    /* kHz heard */
	int kind;                       /* who is on it */
	const airport_t *airport;       /* and where */
	int met;                        /* they have heard from us before */
	uint32_t tuned;                 /* when we came onto it */
	int32_t next;                   /* kHz we have said we will go to */

	int doing;                      /* what we agreed on */
	runway_t runway;
	int may_take_off, may_land, handed_on;
	int heading, feet;              /* told to fly, -1 = nothing */
	uint32_t told, checked;         /* when */
	int leg;                        /* of the vectors */
	uint32_t strayed;               /* when we were last not on the ILS */
	int was_on_ground;
	int waiting;                    /* for one of ATC_WAIT_... */
	int coming;                     /* we have reported in the circuit */
	int full_stop;                  /* in the circuit: this landing is the last */
	int down;                       /* the wheels have touched since we were cleared to land */
	int requesting;                 /* they wait for our message */
	int wanted;                     /* what we asked for and wait for, while others are near */
	int orbiting;
	int wants_vectors;              /* what the tower sent us to approach for */

	int read_back;                  /* they wait for it */
	int32_t contact;                /* kHz to go to, once read back */
	uint32_t asked;
	char order[ATC_TEXT];           /* what to read back, or to say again */

	struct { char text[ATC_TEXT]; int who; } queue[4];
	int queued;
	char text[ATC_TEXT];            /* on the air now, or "" */
	int who;
	uint32_t until;
	int atis;                       /* part of its message to come */

	struct {                        /* the IFR flight plan that they have */
		int filed;              /* there is one, */
		int given, cleared;     /* and its clearance has been given; and read back */
		char to[8], name[24], first[40];        /* first: the point to fly to, "" = straight there */
		char departure[8];      /* the point it ends at, "" = none */
		int32_t feet;           /* as filed, or what the route allows */
		int squawk;             /* as it is written: octal */
	} ifr;
} atc_t;

void atc_open(atc_t *a, const flight_t *f);             /* also when a flight starts again */
void atc_file(atc_t *a, const plan_t *plan);            /* and then this, if there is a plan. VFR ones they do not have */
/* t: the other aircraft, or NULL */
void atc_update(atc_t *a, traffic_t *t, const gps_t *g, const scene_t *s, const flight_t *f, uint32_t ms);
/* What can be said now, up to ATC_ITEMS; and to say one of them. */
int atc_menu(const atc_t *a, const gps_t *g, const flight_t *f, const char *item[ATC_ITEMS]);
/* What to press next when changing frequency; 0 = nothing. */
int atc_hint(const atc_t *a, const gps_t *g, char s[ATC_TEXT]);
void atc_say(atc_t *a, traffic_t *t, gps_t *g, const scene_t *s, const flight_t *f, int item);

#endif
