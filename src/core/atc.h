/* Air traffic control, by text: whoever is on the frequency of the talking radio. Headings are true, like everything on the panel. */
#ifndef CORE_ATC_H
#define CORE_ATC_H

#include "core/plan.h"
#include "core/traffic.h"

enum { ATC_NOBODY, ATC_ATIS, ATC_TOWER, ATC_APPROACH, ATC_GROUND, ATC_RADIO, ATC_INFO };
/* To be cleared, or told to turn. ATC_WAIT_RUNWAY: we may line up, but not take off yet. */
enum { ATC_WAIT_OFF = 1, ATC_WAIT_BASE, ATC_WAIT_LAND, ATC_WAIT_RUNWAY };
enum { ROUTE_NONE, ROUTE_GIVEN, ROUTE_CLEARED };        /* given: they wait for the read-back */
enum { ATC_THEY, ATC_WE, ATC_OTHERS };          /* who speaks */
enum { ATC_IDLE, ATC_CIRCUIT, ATC_LEAVING, ATC_JOINING, ATC_VECTORS, ATC_OWN_NAV, ATC_ILS, ATC_MAYDAY };

#define ATC_VFR  07000                  /* the squawk of those who have been given none */
#define ATC_TEXT 240
#define ATC_ITEMS 9
#define ATC_EXITS (ATC_ITEMS - 2)       /* on a page of them */

typedef struct {
	uint32_t now;                   /* ms */
	int32_t com;                    /* kHz heard */
	int kind;                       /* who is on it */
	const airport_t *airport;       /* and where; of ATC_INFO there is none, */
	const info_t *area;             /* but this */
	int squawk;                     /* as it is written: octal */
	uint32_t inside;                /* when we were last in their area */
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
	int behind;                     /* the plane that must pass before we line up, or -1 */
	int delayed;                    /* they have said why we wait: 1 = others, 2 = wake */
	int hurried;                    /* they have told us to get off the runway, up or aside */
	int coming;                     /* we have reported in the circuit */
	int full_stop;                  /* in the circuit: this landing is the last */
	int down;                       /* the wheels have touched since we were cleared to land */
	int requesting;                 /* they wait for our message */
	int wanted;                     /* what we asked for and wait for, while others are near */
	int orbiting;
	int wants_vectors;              /* what the tower sent us to approach for */

	/* by eye out of a control zone, or round the circuit in it */
	int zone;                       /* the airport is in one */
	int route;                      /* one of ROUTE_... */
	int circuits, entering;         /* it is for those; or into the zone, to land */
	int ready;                      /* we have said that already: 1 = to leave, 2 = for circuits */
	char via[40];
	int via_at;                     /* that visual_t, or -1 */
	int not_above;                  /* feet */
	int over, reported;             /* the visual_t that we are at, -1 = none; the last that we have told them of */
	char over_name[48];             /* as on the menu */
	uint32_t looked;
	int choosing, page;             /* which way? */
	struct { char name[48]; int at; } exit[ATC_EXITS];      /* at: which visual_t, or below 0 one of VIA_... */
	int exits;

	int read_back;                  /* they wait for it */
	int32_t contact;                /* kHz to go to, once read back */
	uint32_t asked;
	char order[ATC_TEXT];           /* what to read back, or to say again */

	struct { char text[ATC_TEXT]; int who; } queue[4];
	int queued;
	char text[ATC_TEXT];            /* on the air now, or "" */
	int who;
	uint32_t until;
	/* With a voice, nothing is on the air before it can be heard: */
	int voiced;                     /* there is one; to be said before each update */
	int32_t made;                   /* how many ms the first in the queue takes to say; 0 = it is not ready, -1 = it cannot be said */
	int atis;                       /* part of its message to come */

	struct {                        /* the IFR flight plan that they have */
		int filed;              /* there is one, */
		int given, cleared;     /* and its clearance has been given; and read back */
		char to[8], name[24], first[40];        /* first: the point to fly to, "" = straight there */
		char departure[8];      /* the point it ends at, "" = none */
		int32_t feet;           /* as filed, or what the route allows */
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
/* By whose voice that is said. */
const char *atc_voice(const atc_t *a, int who, const char *text, char key[48]);
void atc_say(atc_t *a, traffic_t *t, gps_t *g, const scene_t *s, const flight_t *f, int item);

#endif
