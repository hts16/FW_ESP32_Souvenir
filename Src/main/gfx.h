#ifndef GFX_H
#define GFX_H

#include <stdint.h>
#include "ili9341.h"

// Small drawing helpers on top of the ili9341 driver. Coordinates are signed,
// off-screen parts are clipped.

// thick == 1 uses fast horizontal/vertical runs, thick > 1 stamps squares.
void gfx_line(int x0, int y0, int x1, int y1, uint16_t color, int thick);
void gfx_circle(int cx, int cy, int r, uint16_t color);
void gfx_fill_circle(int cx, int cy, int r, uint16_t color);
void gfx_fill_rect(int x, int y, int w, int h, uint16_t color);
// Text centered around cx (single line).
void gfx_text_center(int cx, int y, const char *s, FontDef font, uint16_t fg, uint16_t bg);


// Integer-scaled text for the large weather clock.
void gfx_text_scaled(int x, int y, const char *s, FontDef font, int scale,
                     uint16_t fg, uint16_t bg);

#endif // GFX_H
