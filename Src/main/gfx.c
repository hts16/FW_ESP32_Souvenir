#include "gfx.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

void gfx_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w <= 0 || h <= 0) return;
    ili9341_fill_rectangle(x, y, w, h, color);
}

void gfx_line(int x0, int y0, int x1, int y1, uint16_t color, int thick)
{
    int dx = abs(x1 - x0), dy = abs(y1 - y0);
    int sx = x1 >= x0 ? 1 : -1, sy = y1 >= y0 ? 1 : -1;

    if (thick > 1) {
        int n = dx > dy ? dx : dy;
        for (int i = 0; i <= n; i++) {
            int x = n ? x0 + (x1 - x0) * i / n : x0;
            int y = n ? y0 + (y1 - y0) * i / n : y0;
            gfx_fill_rect(x - thick / 2, y - thick / 2, thick, thick, color);
        }
        return;
    }

    if (dx >= dy) {
        int err = dx / 2, y = y0, xs = x0;
        for (int x = x0;; x += sx) {
            err -= dy;
            bool last = (x == x1);
            if (err < 0 || last) {
                gfx_fill_rect(sx > 0 ? xs : x, y, abs(x - xs) + 1, 1, color);
                xs = x + sx;
                if (err < 0) { y += sy; err += dx; }
            }
            if (last) break;
        }
    } else {
        int err = dy / 2, x = x0, ys = y0;
        for (int y = y0;; y += sy) {
            err -= dx;
            bool last = (y == y1);
            if (err < 0 || last) {
                gfx_fill_rect(x, sy > 0 ? ys : y, 1, abs(y - ys) + 1, color);
                ys = y + sy;
                if (err < 0) { x += sx; err += dy; }
            }
            if (last) break;
        }
    }
}

static void plot(int x, int y, uint16_t c)
{
    if (x >= 0 && y >= 0) ili9341_fill_rectangle(x, y, 1, 1, c);
}

void gfx_circle(int cx, int cy, int r, uint16_t color)
{
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        plot(cx + x, cy + y, color); plot(cx - x, cy + y, color);
        plot(cx + x, cy - y, color); plot(cx - x, cy - y, color);
        plot(cx + y, cy + x, color); plot(cx - y, cy + x, color);
        plot(cx + y, cy - x, color); plot(cx - y, cy - x, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void gfx_fill_circle(int cx, int cy, int r, uint16_t color)
{
    for (int dy = -r; dy <= r; dy++) {
        int half = (int)sqrtf((float)(r * r - dy * dy));
        gfx_fill_rect(cx - half, cy + dy, 2 * half + 1, 1, color);
    }
}

void gfx_text_center(int cx, int y, const char *s, FontDef font, uint16_t fg, uint16_t bg)
{
    int x = cx - (int)(strlen(s) * font.width) / 2;
    if (x < 0) x = 0;
    ili9341_write_string(x, y, s, font, fg, bg);
}

typedef struct {
    const char *text;
    FontDef font;
    int scale, width, crop_x, crop_y;
    uint16_t fg, bg;
} text_source_t;

static void text_pixels(uint16_t *dst, size_t offset, size_t count, void *ctx)
{
    const text_source_t *s = ctx;
    while (count) {
        int col = offset % s->width;
        int row = (s->crop_y + offset / s->width) / s->scale;
        size_t n = s->width - col;
        if (n > count) n = count;
        for (size_t i = 0; i < n; ++i) {
            int column = (s->crop_x + col + i) / s->scale;
            unsigned char ch = (unsigned char)s->text[column / s->font.width];
            if (ch < 32 || ch > 126) ch = '?';
            uint16_t bits = s->font.data[(ch - 32) * s->font.height + row];
            dst[i] = bits & (0x8000 >> (column % s->font.width)) ? s->fg : s->bg;
        }
        dst += n; offset += n; count -= n;
    }
}

void gfx_text_scaled(int x, int y, const char *s, FontDef font, int scale,
                     uint16_t fg, uint16_t bg)
{
    if (scale < 1 || font.width == 0 || font.width > 16 || !*s) return;
    int left = x < 0 ? 0 : x;
    int right = x + (int)strlen(s) * font.width * scale;
    if (right > ili9341_width()) right = ili9341_width();
    int top = y < 0 ? 0 : y;
    int bottom = y + font.height * scale;
    if (bottom > ili9341_height()) bottom = ili9341_height();
    if (right <= left || bottom <= top) return;
    text_source_t source = {s, font, scale, right - left, left - x, top - y, fg, bg};
    ili9341_draw_generated(left, top, right - left, bottom - top, text_pixels, &source);
}
