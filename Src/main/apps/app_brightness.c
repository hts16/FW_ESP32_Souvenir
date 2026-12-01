// Brightness: PREV dimmer, NEXT brighter, SELECT back to menu. Saved across power off.
// Sleep: tile that puts the board into deep sleep (SELECT wakes it).
#include <stdio.h>
#include "gfx.h"
#include "ui.h"
#include "buttons.h"

#define BG    ILI9341_COLOR565(12, 18, 28)
#define BAR   ILI9341_COLOR565(40, 52, 70)
#define FILL  ILI9341_COLOR565(255, 204, 0)
#define DIM   ILI9341_COLOR565(120, 130, 146)
#define STEP  10

static void draw_level(void)
{
    int w = ili9341_width(), y = 150, pct = ui_brightness();
    char buf[8];
    snprintf(buf, sizeof(buf), " %d%% ", pct);
    gfx_text_center(w / 2, 100, buf, Font_16x26, ILI9341_WHITE, BG);
    int bw = w - 40, fw = bw * pct / 100;
    gfx_fill_rect(20, y, fw, 24, FILL);
    gfx_fill_rect(20 + fw, y, bw - fw, 24, BAR);
}

static void enter(void)
{
    int w = ili9341_width(), h = ili9341_height();
    ili9341_fill_screen(BG);
    ui_draw_back_button();
    gfx_text_center(w / 2, 60, "BRIGHTNESS", Font_11x18, DIM, BG);
    draw_level();
    gfx_text_center(w / 2, h - 60, "PREV: dimmer   NEXT: brighter", Font_7x10, ILI9341_WHITE, BG);
    gfx_text_center(w / 2, h - 44, "SELECT: back to menu", Font_7x10, ILI9341_WHITE, BG);
}

static void update(void) {}

static bool key(uint32_t keys)
{
    int pct = ui_brightness();
    if (keys & BUTTON_SELECT) { ui_go_menu(); return true; }
    if (keys & BUTTON_PREVIOUS) pct = pct - STEP < STEP ? STEP : pct - STEP;
    else if (keys & BUTTON_NEXT) pct = pct + STEP > 100 ? 100 : pct + STEP;
    else return false;
    ui_set_brightness(pct);
    draw_level();
    return true;
}

const app_t app_brightness = { "Brightness", enter, update, key, NULL, NULL };

static void sleep_enter(void) { ui_sleep(); }
const app_t app_sleep = { "Sleep", sleep_enter, update, NULL, NULL, NULL };
