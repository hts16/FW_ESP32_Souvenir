#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "gfx.h"
#include "ui.h"
#include "tetris.h"
#include "buttons.h"

#define HINT_H 30
#define DROP_STEP_US 40000

#define BG ILI9341_COLOR565(12, 18, 28)
#define PANEL ILI9341_COLOR565(35, 48, 65)
static const uint16_t colors[] = {
    BG, ILI9341_CYAN, ILI9341_YELLOW, ILI9341_COLOR565(180, 70, 220),
    ILI9341_GREEN, ILI9341_RED, ILI9341_BLUE, ILI9341_COLOR565(255, 150, 30)
};
static tetris_t game;
static bool initialized, dropping;
static int cell, board_x, board_y, side_x;
static int64_t last_fall;
static uint8_t drawn[TETRIS_H][TETRIS_W];

static void render(void)
{
    uint8_t view[TETRIS_H][TETRIS_W];
    memcpy(view, game.board, sizeof(view));
    if (!game.over)
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c)
            if (tetris_cell(game.piece, game.rotation, c, r)) view[game.y + r][game.x + c] = game.piece + 1;
    for (int y = 0; y < TETRIS_H; ++y) for (int x = 0; x < TETRIS_W; ++x)
        if (view[y][x] != drawn[y][x]) {
            gfx_fill_rect(board_x + x * cell, board_y + y * cell, cell - 1, cell - 1, colors[view[y][x]]);
            drawn[y][x] = view[y][x];
        }
    int w = ili9341_width() - side_x;
    gfx_fill_rect(side_x, UI_TOP_BAR_H, w, 118, BG);
    char text[24];
    gfx_text_center(side_x + w / 2, 32, "TETRIS", Font_11x18, ILI9341_WHITE, BG);
    snprintf(text, sizeof(text), "Score %lu", (unsigned long)game.score);
    ili9341_write_string(side_x, 57, text, Font_7x10, ILI9341_WHITE, BG);
    snprintf(text, sizeof(text), "Lines %lu", (unsigned long)game.lines);
    ili9341_write_string(side_x, 73, text, Font_7x10, ILI9341_WHITE, BG);
    snprintf(text, sizeof(text), "Level %lu", (unsigned long)(game.lines / 10 + 1));
    ili9341_write_string(side_x, 89, text, Font_7x10, ILI9341_WHITE, BG);
    ili9341_write_string(side_x, 101, "Next", Font_7x10, ILI9341_WHITE, BG);
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x)
        if (tetris_cell(game.next, 0, x, y)) gfx_fill_rect(side_x + x * 9, 113 + y * 9, 8, 8, colors[game.next + 1]);
    ili9341_write_string(side_x, 134, game.over ? "GAME OVER" : "         ", Font_7x10, ILI9341_YELLOW, BG);
    ili9341_write_string(side_x, 146, game.over ? "SELECT:" : "       ", Font_7x10, ILI9341_WHITE, BG);
    ili9341_write_string(side_x, 158, game.over ? "restart" : "       ", Font_7x10, ILI9341_WHITE, BG);

}
static void enter(void)
{
    if (!initialized) {
        tetris_init(&game, (uint32_t)esp_timer_get_time());
        initialized = true;
    }
    int w = ili9341_width(), h = ili9341_height();
    cell = (h - HINT_H - UI_TOP_BAR_H - 4) / TETRIS_H;
    board_x = 6; board_y = UI_TOP_BAR_H + 2;
    side_x = board_x + TETRIS_W * cell + 10;
    ili9341_fill_screen(BG);
    gfx_fill_rect(board_x - 1, board_y - 1, TETRIS_W * cell + 1, TETRIS_H * cell + 1, PANEL);
    memset(drawn, 255, sizeof(drawn));
    gfx_text_center(w / 2, h - HINT_H + 4, "PREV/NEXT move  SELECT turn", Font_7x10, ILI9341_WHITE, BG);
    gfx_text_center(w / 2, h - HINT_H + 17, "PREV+NEXT drop  hold SELECT exit", Font_7x10, ILI9341_WHITE, BG);
    render();
    last_fall = esp_timer_get_time();
}
// Owns all short presses: PREV left, NEXT right, SELECT turn (restart after game over),
// PREV+NEXT together drops the piece. Holding SELECT 3 s still exits (handled in main.c).
static bool key(uint32_t keys)
{
    int64_t now = esp_timer_get_time();
    bool dirty = false;
    if (game.over) {
        if (keys & BUTTON_SELECT) {
            tetris_init(&game, (uint32_t)now);
            dropping = false; last_fall = now; dirty = true;
        }
    } else if (!dropping) {
        if (keys & BUTTON_BOTH) { dropping = true; last_fall = now; }
        else if (keys & BUTTON_SELECT) dirty = tetris_rotate(&game);
        else if (keys & BUTTON_PREVIOUS) dirty = tetris_move(&game, -1, 0);
        else if (keys & BUTTON_NEXT) dirty = tetris_move(&game, 1, 0);
    }
    if (dirty) render();
    return true;
}
static void update(void)
{
    int64_t now = esp_timer_get_time();
    bool dirty = false;
    int64_t interval = dropping ? DROP_STEP_US : tetris_interval_ms(&game) * 1000LL;
    if (!game.over && now - last_fall >= interval) {
        if (dropping) {
            // Animate one row per frame without blocking input or the 3-second exit timer.
            if (tetris_move(&game, 0, 1)) game.score += 2;
            else { tetris_step(&game); dropping = false; }
        } else {
            tetris_step(&game);
        }
        last_fall = now; dirty = true;
    }
    if (dirty) render();
}
const app_t app_tetris = {"Tetris", enter, update, key, NULL, NULL};
