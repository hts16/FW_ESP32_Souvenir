// Phone connection guide shared by Images (UPDATE) and Wi-Fi (SETUP):
// QR 1 joins the board's Wi-Fi, QR 2 opens the page.
#include <stdio.h>
#include "gfx.h"
#include "qr.h"
#include "ui.h"
#include "web_portal.h"

#define BG     ILI9341_COLOR565(12, 18, 28)
#define ACCENT ILI9341_COLOR565(80, 200, 255)
#define DIM    ILI9341_COLOR565(110, 120, 135)

static uint8_t s_modules[QR_MAX_SIZE][QR_MAX_SIZE];
typedef struct { int n, scale, side; } qr_src_t;

static void qr_pixels(uint16_t *dst, size_t offset, size_t count, void *ctx)
{
    const qr_src_t *q = ctx;
    for (size_t i = 0; i < count; i++) {
        int row = (int)((offset + i) / q->side) / q->scale - QR_QUIET;
        int col = (int)((offset + i) % q->side) / q->scale - QR_QUIET;
        bool dark = row >= 0 && col >= 0 && row < q->n && col < q->n && s_modules[row][col];
        dst[i] = dark ? ILI9341_BLACK : ILI9341_WHITE;
    }
}

// Draws a QR code centered on cx (black on white, with quiet zone). Returns its height.
static int draw_qr(int cx, int y, const char *text, int scale)
{
    qr_src_t q = { qr_encode(text, s_modules), scale, 0 };
    if (!q.n) return 0;
    q.side = (q.n + 2 * QR_QUIET) * scale;
    ili9341_draw_generated(cx - q.side / 2, y, q.side, q.side, qr_pixels, &q);
    return q.side;
}

static void text(int cx, int y, const char *s, uint16_t color)
{
    gfx_text_center(cx, y, s, Font_7x10, color, BG);
}

void portal_ui_draw(int y0, const char *url, const char *step3)
{
    int w = ili9341_width(), c1 = w / 4 + 2, c2 = w * 3 / 4 - 2;
    gfx_fill_rect(0, y0, w, ili9341_height() - y0, BG);
    text(c1, y0 + 6, "1. Join Wi-Fi", ACCENT);
    text(c2, y0 + 6, "2. Open page", ACCENT);
    int h1 = draw_qr(c1, y0 + 20, PORTAL_QR_JOIN, 3);
    int h2 = draw_qr(c2, y0 + 20, url, 3);
    int y = y0 + 28 + (h1 > h2 ? h1 : h2);
    text(w / 2, y, "Wi-Fi: " PORTAL_SSID, ILI9341_WHITE);
    text(w / 2, y + 14, "Password: " PORTAL_PASS, ILI9341_WHITE);
    text(w / 2, y + 28, url + 7, DIM);                 /* bỏ "http://" */
    text(w / 2, y + 48, step3, ACCENT);
    text(w / 2, y + 62, "Stay on Wi-Fi without Internet", DIM);
}
