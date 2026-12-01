#include "ui_font.h"
#include <math.h>
#include <string.h>
#include "ili9341.h"

uint32_t ui_utf8_next(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t cp = s[0];
    int n = cp < 0x80 ? 0 : (cp & 0xE0) == 0xC0 ? 1 : (cp & 0xF0) == 0xE0 ? 2 : (cp & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0) { *p += 1; return '?'; }
    if (n) cp &= 0x3F >> n;
    for (int i = 1; i <= n; ++i) {
        if ((s[i] & 0xC0) != 0x80) { *p += i; return '?'; }    // truncated sequence
        cp = cp << 6 | (s[i] & 0x3F);
    }
    *p += n + 1;
    return cp;
}

static const ui_glyph_t *glyph_of(const ui_font_t *f, uint32_t cp)
{
    if (cp >= 32 && cp <= 126) return &f->glyph[cp - 32];
    int lo = 95, hi = f->count - 1;                        // extras are sorted
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (f->codes[mid] == cp) return &f->glyph[mid];
        if (f->codes[mid] < cp) lo = mid + 1; else hi = mid - 1;
    }
    return &f->glyph['?' - 32];
}

int ui_text_width_n(const ui_font_t *font, const char *text, int bytes)
{
    int w = 0;
    for (const char *p = text, *end = text + bytes; p < end && *p;) w += glyph_of(font, ui_utf8_next(&p))->advance;
    return w;
}

int ui_text_width(const ui_font_t *font, const char *text)
{
    int w = 0;
    for (const char *p = text; *p;) w += glyph_of(font, ui_utf8_next(&p))->advance;
    return w;
}

unsigned ui_mask_alpha(const uint8_t *mask, int w, int h, int x, int y)
{
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    int i = y * w + x;
    uint8_t b = mask[i >> 1];
    return (i & 1) ? (b & 0x0F) : (b >> 4);
}

unsigned ui_run_alpha(const ui_text_run_t *run, int px, int py)
{
    const ui_font_t *f = run->font;
    int gy0 = py - run->y;
    if (gy0 < 0 || gy0 >= f->height + 2) return 0;
    int pen = run->x;
    unsigned best = 0;
    for (const char *p = run->text; *p;) {
        const ui_glyph_t *g = glyph_of(f, ui_utf8_next(&p));
        int gx = px - (pen + g->x);
        if (gx < -32) break;                          // past the pixel, nothing further left
        if (gx >= 0 && gx < g->w) {
            unsigned a = ui_mask_alpha(f->data + g->offset, g->w, g->h, gx, gy0 - g->y);
            if (a > best) best = a;
        }
        pen += g->advance;
    }
    return best;
}

uint16_t ui_mix(uint16_t bg, uint16_t fg, unsigned a)
{
    if (a == 0) return bg;
    if (a >= 255) return fg;
    int br = bg >> 11, bgc = (bg >> 5) & 63, bb = bg & 31;
    int fr = fg >> 11, fgc = (fg >> 5) & 63, fb = fg & 31;
    int r = br + ((fr - br) * (int)a + 127) / 255;
    int g = bgc + ((fgc - bgc) * (int)a + 127) / 255;
    int b = bb + ((fb - bb) * (int)a + 127) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

uint16_t ui_blend(uint16_t bg, uint16_t fg, unsigned alpha15)
{
    return ui_mix(bg, fg, alpha15 * 17);
}

unsigned ui_round_rect_cov(int px, int py, float x0, float y0, float x1, float y1, float r)
{
    // Signed distance to a rounded box, sampled at the pixel center.
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    float qx = fabsf(px + 0.5f - cx) - ((x1 - x0) * 0.5f - r);
    float qy = fabsf(py + 0.5f - cy) - ((y1 - y0) * 0.5f - r);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float inside = qx > qy ? qx : qy;
    float d = sqrtf(ox * ox + oy * oy) + (inside < 0 ? inside : 0) - r;
    float c = 0.5f - d;
    if (c <= 0) return 0;
    if (c >= 1) return 255;
    return (unsigned)(c * 255.0f + 0.5f);
}

typedef struct {
    ui_text_run_t run;
    int x0, y0, w;
    uint16_t fg, bg;
} text_ctx_t;

static void text_pixels(uint16_t *dst, size_t offset, size_t count, void *ctx)
{
    const text_ctx_t *t = ctx;
    for (size_t i = 0; i < count; ++i) {
        int px = t->x0 + (int)((offset + i) % t->w);
        int py = t->y0 + (int)((offset + i) / t->w);
        dst[i] = ui_blend(t->bg, t->fg, ui_run_alpha(&t->run, px, py));
    }
}

void ui_text(int x, int y, const char *text, const ui_font_t *font, uint16_t fg, uint16_t bg)
{
    if (!text || !*text) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + ui_text_width(font, text), y1 = y + font->height;
    if (x1 > ili9341_width()) x1 = ili9341_width();
    if (y1 > ili9341_height()) y1 = ili9341_height();
    if (x1 <= x0 || y1 <= y0) return;
    text_ctx_t ctx = { {font, text, x, y}, x0, y0, x1 - x0, fg, bg };
    ili9341_draw_generated(x0, y0, x1 - x0, y1 - y0, text_pixels, &ctx);
}

void ui_text_center(int cx, int y, const char *text, const ui_font_t *font, uint16_t fg, uint16_t bg)
{
    ui_text(cx - ui_text_width(font, text) / 2, y, text, font, fg, bg);
}
