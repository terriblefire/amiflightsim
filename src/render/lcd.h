/* Letters and lines inside a rectangle of the frame, for screens in the cockpit. */
#ifndef RENDER_LCD_H
#define RENDER_LCD_H

#include "render/render.h"

typedef struct { int x0, y0, x1, y1; } rect_t;          /* x1, y1 are past the end */

#define LCD_W 6                         /* a letter with its gap; 7 lines high */

void lcd_fill(uint8_t *frame, const rect_t *r, uint8_t color);
/* tall = 2 draws every line twice. No letter may stick out of the frame. */
void lcd_text(uint8_t *frame, int x, int y, const char *s, int tall, uint8_t ink);
/* the same, dotted, and in dashes */
void lcd_dots(uint8_t *frame, const rect_t *clip, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t color);
void lcd_dashes(uint8_t *frame, const rect_t *clip, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t color);
void lcd_line(uint8_t *frame, const rect_t *clip, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t color);

#endif
