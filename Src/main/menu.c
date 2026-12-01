// Home screen: a phone-style grid of app icons (2 columns x 4 rows)
// under a status bar with the title, time, Wi-Fi signal and battery.
// An odd item count leaves the last grid cell empty (background only).
// Every pixel is computed by a shader (anti-aliased shapes and text) and
// streamed one cell at a time, so redrawing a cell gives identical pixels.
#include "menu.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "gfx.h"
#include "ui_font.h"
#include "ui_assets.h"
#include "esp_timer.h"
#include "wifi_app.h"
#include "ui.h"

#define RGB ILI9341_COLOR565
#define BG_TOP     RGB(18, 26, 42)
#define BG_BOTTOM  RGB(6, 9, 16)
#define HEADER_LINE RGB(34, 44, 62)
#define SEL_FILL   RGB(36, 52, 80)
#define SEL_EDGE   RGB(70, 150, 255)
#define TEXT       RGB(236, 240, 246)
#define BAR_OFF    RGB(70, 80, 98)
#define TITLE      RGB(120, 200, 255)

static int s_selected;
static char s_status_time[8];
static int s_status_bars = -1;
static ui_battery_t s_status_bat = { .percent = -2 };
static int64_t s_status_checked;

typedef struct {
    const char *label;
    const uint8_t *icon;
    uint16_t color;
} item_t;

// Same order as k_apps in main.c.
static const item_t k_items[MENU_ITEM_COUNT] = {
    {"Images",     ui_icon_images,     RGB(52, 199, 89)},
    {"Letter",     ui_icon_letter,     RGB(255, 94, 128)},
    {"Clock",      ui_icon_clock,      RGB(10, 132, 255)},
    {"Weather",    ui_icon_weather,    RGB(255, 149, 0)},
    {"Tetris",     ui_icon_tetris,     RGB(255, 69, 58)},
    {"Wi-Fi",      ui_icon_wifi,       RGB(88, 86, 214)},
    {"Brightness", ui_icon_brightness, RGB(255, 204, 0)},
    {"Sleep",      ui_icon_sleep,      RGB(72, 76, 96)},
};

#define COLS 2
#define ROWS ((MENU_ITEM_COUNT + COLS - 1) / COLS)
#define BOX  40
#define LABEL_GAP 3

static void item_rect(int index, int *x, int *y, int *w, int *h)
{
    int c = index % COLS, r = index / COLS;
    int W = ili9341_width(), H = ili9341_height() - MENU_HEADER_H;
    int x0 = c * W / COLS, x1 = (c + 1) * W / COLS;
    int y0 = MENU_HEADER_H + r * H / ROWS, y1 = MENU_HEADER_H + (r + 1) * H / ROWS;
    *x = x0; *y = y0; *w = x1 - x0; *h = y1 - y0;
}

// Vertical background gradient.
static uint16_t page_bg(int y)
{
    int H = ili9341_height();
    return ui_mix(BG_TOP, BG_BOTTOM, (unsigned)(y * 255 / (H - 1)));
}

/* ------------------------------------------------------------------ cell */

typedef struct {
    int x, y, w;             // window
    const item_t *item;
    bool selected;
    float card[4];           // selection card
    float box[4];            // icon square
    int icon_x, icon_y;
    ui_text_run_t label;
} cell_ctx_t;

static void cell_pixels(uint16_t *dst, size_t offset, size_t count, void *arg)
{
    const cell_ctx_t *c = arg;
    for (size_t i = 0; i < count; ++i) {
        int px = c->x + (int)((offset + i) % c->w);
        int py = c->y + (int)((offset + i) / c->w);
        uint16_t color = page_bg(py);
        if (!c->item) { dst[i] = color; continue; }      // empty grid cell

        const float *k = c->card;
        if (c->selected && px >= k[0] - 1 && px <= k[2] && py >= k[1] - 1 && py <= k[3]) {
            unsigned outer = ui_round_rect_cov(px, py, k[0], k[1], k[2], k[3], 14);
            unsigned inner = ui_round_rect_cov(px, py, k[0] + 1.5f, k[1] + 1.5f, k[2] - 1.5f, k[3] - 1.5f, 12.5f);
            color = ui_mix(color, SEL_EDGE, outer);
            color = ui_mix(color, SEL_FILL, inner);
        }

        const float *b = c->box;
        bool in_box = px >= b[0] - 1 && px <= b[2] && py >= b[1] - 1 && py <= b[3];
        unsigned cov = in_box ? ui_round_rect_cov(px, py, b[0], b[1], b[2], b[3], (b[2] - b[0]) * 0.27f) : 0;
        if (cov) {
            // Soft top highlight like a phone icon.
            unsigned lift = (unsigned)(70 * (b[3] - py) / (b[3] - b[1]));
            uint16_t tile = ui_mix(c->item->color, RGB(255, 255, 255), lift > 70 ? 70 : lift);
            color = ui_mix(color, tile, cov);
            unsigned a = ui_mask_alpha(c->item->icon, UI_ICON_SIZE, UI_ICON_SIZE,
                                       px - c->icon_x, py - c->icon_y);
            if (a) color = ui_blend(color, RGB(255, 255, 255), a);
        }

        unsigned t = ui_run_alpha(&c->label, px, py);
        if (t) color = ui_blend(color, TEXT, t);
        dst[i] = color;
    }
}

static void draw_cell(int index)
{
    int x, y, w, h;
    item_rect(index, &x, &y, &w, &h);
    cell_ctx_t c = {0};
    c.x = x; c.y = y; c.w = w;
    if (index >= MENU_ITEM_COUNT) {                   // empty cell: background only
        ili9341_draw_generated(x, y, w, h, cell_pixels, &c);
        return;
    }
    c.item = &k_items[index];
    c.selected = index == s_selected;

    int box = BOX;
    const ui_font_t *font = &ui_font_label;
    int content = box + LABEL_GAP + font->height;
    int top = y + (h - content) / 2;
    int bx = x + (w - box) / 2;
    c.box[0] = bx; c.box[1] = top; c.box[2] = bx + box; c.box[3] = top + box;
    c.icon_x = bx + (box - UI_ICON_SIZE) / 2;
    c.icon_y = top + (box - UI_ICON_SIZE) / 2;
    c.label.font = font;
    c.label.text = c.item->label;
    c.label.x = x + (w - ui_text_width(font, c.item->label)) / 2;
    c.label.y = top + box + LABEL_GAP;

    float m = 4;
    c.card[0] = x + m; c.card[1] = y + m * 0.5f; c.card[2] = x + w - m; c.card[3] = y + h - m * 0.5f;
    ili9341_draw_generated(x, y, w, h, cell_pixels, &c);
}

/* ---------------------------------------------------------------- header */

typedef struct {
    int w;
    ui_text_run_t title, clock;
    int bars_x, bars_y, bars;     // bars < 0: offline
    int bat_x, bat_y;
    ui_battery_t bat;
} header_ctx_t;

static void header_pixels(uint16_t *dst, size_t offset, size_t count, void *arg)
{
    const header_ctx_t *c = arg;
    for (size_t i = 0; i < count; ++i) {
        int px = (int)((offset + i) % c->w);
        int py = (int)((offset + i) / c->w);
        uint16_t color = py == MENU_HEADER_H - 1 ? HEADER_LINE : page_bg(py);
        unsigned a = ui_run_alpha(&c->title, px, py);
        if (a) color = ui_blend(color, TITLE, a);
        a = ui_run_alpha(&c->clock, px, py);
        if (a) color = ui_blend(color, TEXT, a);
        // Signal bars: 4 rounded bars of growing height.
        for (int k = 0; k < 4; ++k) {
            float x0 = c->bars_x + k * 5.0f, bh = 4 + k * 3.0f;
            float y1 = c->bars_y + 13.0f;
            unsigned cov = ui_round_rect_cov(px, py, x0, y1 - bh, x0 + 3.5f, y1, 1.0f);
            if (cov) color = ui_mix(color, k < c->bars ? TEXT : BAR_OFF, cov);
        }
        // Battery: 22x11 outline + nub, fill by percent (green on USB, red below 20 %).
        if (c->bat.percent >= 0 && px >= c->bat_x - 1 && px <= c->bat_x + 25 &&
            py >= c->bat_y - 1 && py <= c->bat_y + 12) {
            float x0 = c->bat_x, y0 = c->bat_y;
            unsigned o = ui_round_rect_cov(px, py, x0, y0, x0 + 22, y0 + 11, 2.5f);
            unsigned in = ui_round_rect_cov(px, py, x0 + 1.5f, y0 + 1.5f, x0 + 20.5f, y0 + 9.5f, 1.5f);
            color = ui_mix(color, TEXT, o);
            color = ui_mix(color, page_bg(py), in);
            uint16_t fill = c->bat.usb ? RGB(70, 220, 110) : c->bat.percent < 20 ? RGB(255, 80, 70) : TEXT;
            float fw = 17.0f * (c->bat.percent < 5 ? 5 : c->bat.percent) / 100;
            unsigned f = ui_round_rect_cov(px, py, x0 + 2.5f, y0 + 2.5f, x0 + 2.5f + fw, y0 + 8.5f, 1);
            color = ui_mix(color, fill, f);
            unsigned nub = ui_round_rect_cov(px, py, x0 + 22.5f, y0 + 3.5f, x0 + 24.5f, y0 + 7.5f, 1);
            color = ui_mix(color, TEXT, nub);
        }
        dst[i] = color;
    }
}

static int signal_bars(void)
{
    if (wifi_app_state() != WIFI_APP_CONNECTED) return 0;
    wifi_app_link_t link;
    if (!wifi_app_link_info(&link)) return 0;
    if (link.rssi >= -55) return 4;
    if (link.rssi >= -67) return 3;
    if (link.rssi >= -78) return 2;
    return 1;
}

static void read_status(char *clock, size_t cap, int *bars, ui_battery_t *bat)
{
    ui_battery(bat);
    if (wifi_app_time_synced()) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        snprintf(clock, cap, "%02d:%02d", tm.tm_hour, tm.tm_min);
    } else {
        snprintf(clock, cap, "--:--");
    }
    *bars = signal_bars();
}

static void draw_header(void)
{
    read_status(s_status_time, sizeof(s_status_time), &s_status_bars, &s_status_bat);
    header_ctx_t c = {0};
    c.w = ili9341_width();
    c.title = (ui_text_run_t){&ui_font_title, "Souvenir", 12, (MENU_HEADER_H - ui_font_title.height) / 2};
    c.bat = s_status_bat;
    c.bat_x = c.w - 10 - 25;
    c.bat_y = (MENU_HEADER_H - 11) / 2;
    c.bars = s_status_bars;
    c.bars_x = (c.bat.percent >= 0 ? c.bat_x - 8 : c.w - 10) - 18;
    c.bars_y = (MENU_HEADER_H - 14) / 2 - 1;
    int tw = ui_text_width(&ui_font_body, s_status_time);
    c.clock = (ui_text_run_t){&ui_font_body, s_status_time, c.bars_x - 10 - tw,
                              (MENU_HEADER_H - ui_font_body.height) / 2};
    ili9341_draw_generated(0, 0, c.w, MENU_HEADER_H, header_pixels, &c);
    s_status_checked = esp_timer_get_time();
}

/* ------------------------------------------------------------------- API */

int menu_selected(void) { return s_selected; }

void menu_select(int index)
{
    if (index < 0 || index >= MENU_ITEM_COUNT || index == s_selected) return;
    int old = s_selected;
    s_selected = index;
    draw_cell(old);
    draw_cell(index);
}

void menu_draw(void)
{
    draw_header();
    for (int i = 0; i < ROWS * COLS; ++i) draw_cell(i);
}

void menu_tick(void)
{
    if (esp_timer_get_time() - s_status_checked < 1000000) return;
    char clock[8];
    int bars;
    ui_battery_t bat;
    read_status(clock, sizeof(clock), &bars, &bat);
    if (strcmp(clock, s_status_time) != 0 || bars != s_status_bars ||
        bat.percent != s_status_bat.percent || bat.usb != s_status_bat.usb) draw_header();
    else s_status_checked = esp_timer_get_time();
}
