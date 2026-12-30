/* The main menu, which Esc brings up while the flight waits: planning a new one, saving and
 * loading. Drawn by render/menuview.c; the platform gives it keys and does what it asks for. */
#ifndef CORE_MENU_H
#define CORE_MENU_H

#include "core/flying.h"

/* Keys: letters and digits as they are, and these. */
enum { MENU_LEFT = 1, MENU_RIGHT, MENU_UP, MENU_DOWN, MENU_RUBOUT = 8, MENU_RETURN = 13, MENU_ESC = 27 };

enum { SCREEN_MAIN, SCREEN_PLAN, SCREEN_AIRPORT, SCREEN_SAVE, SCREEN_LOAD, SCREEN_CONTROLS };
enum { MAIN_CONTINUE, MAIN_NEW, MAIN_SAVE, MAIN_LOAD, MAIN_CONTROLS, MAIN_QUIT, MAIN_LINES };
enum { PLAN_FROM, PLAN_TO, PLAN_RULES, PLAN_FEET, PLAN_ROUTE, PLAN_FLY, PLAN_LINES };

#define MENU_ROWS 16                    /* of a list on the screen at once; it scrolls */
#define MENU_NAME 22                    /* letters of a saved flight's: with .flight it is 29, and Amiga disks take 30 */

/* What the platform is to do after a key. */
typedef enum { MENU_STAY, MENU_RESUME, MENU_FLY, MENU_SAVE, MENU_LOAD, MENU_QUIT } menu_does;

typedef struct {
	const scene_t *scene;
	const plans_t *plans;           /* or NULL */
	const flying_t *flying;
	int screen, line;
	plan_t plan;                    /* being made */
	char text[MENU_NAME + 1];       /* being typed */
	int16_t *found;                 /* airports */
	int rows;                       /* of the list: airports or saved flights */
	char (*saved)[MENU_NAME + 1];   /* the platform's list, by name */
	int saves;
	int sure;                       /* asked whether to replace a file */
	const char *message;            /* or NULL */
	leg_t total;
	int32_t space[4];               /* airspace on the way that needs a clearance, the first of */
	int spaces;
} menu_t;

int menu_open(menu_t *m, const scene_t *s, const plans_t *p, const flying_t *y);        /* once; 0 = no memory */
void menu_close(menu_t *m);
void menu_show(menu_t *m);                      /* from the top */
menu_does menu_key(menu_t *m, int key);         /* MENU_SAVE and MENU_LOAD: the name is in text */

#endif
