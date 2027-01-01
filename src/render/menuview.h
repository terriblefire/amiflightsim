#ifndef RENDER_MENUVIEW_H
#define RENDER_MENUVIEW_H

#include "core/menu.h"
#include "render/render.h"

extern const uint8_t title_picture[SCREEN_W * SCREEN_H];        /* behind the main menu: tools/gen_title.py */

void menu_draw(uint8_t *frame, const menu_t *m);        /* all of the frame, the panel too */

#endif
