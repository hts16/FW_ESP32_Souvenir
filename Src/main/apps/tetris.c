#include "tetris.h"
#include <string.h>

// I O T S Z J L, each in a 4x4 matrix (bit 0 is top left).
static const uint16_t shapes[7] = {0x00f0, 0x0066, 0x0072, 0x0036, 0x0063, 0x0071, 0x0074};
bool tetris_cell(int piece, int rotation, int x, int y)
{
    if (piece < 0 || piece > 6 || x < 0 || x > 3 || y < 0 || y > 3) return false;
    int size = piece == 0 ? 4 : 3;
    if (piece == 1) rotation = 0;
    if (x >= size || y >= size) return false;
    for (int i = 0; i < rotation % 4; ++i) {
        int old_x = x;
        x = y;
        y = size - 1 - old_x;
    }
    return (shapes[piece] & (1u << (y * 4 + x))) != 0;
}
static uint32_t random_next(tetris_t *g)
{
    g->random ^= g->random << 13;
    g->random ^= g->random >> 17;
    g->random ^= g->random << 5;
    return g->random;
}
static int take_piece(tetris_t *g)
{
    if (!g->remaining) {
        for (int i = 0; i < 7; ++i) g->bag[i] = i;
        for (int i = 6; i > 0; --i) {
            int j = random_next(g) % (i + 1);
            uint8_t tmp = g->bag[i]; g->bag[i] = g->bag[j]; g->bag[j] = tmp;
        }
        g->remaining = 7;
    }
    return g->bag[--g->remaining];
}
static bool fits(const tetris_t *g, int x, int y, int rotation)
{
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) {
        if (!tetris_cell(g->piece, rotation, c, r)) continue;
        int bx = x + c, by = y + r;
        if (bx < 0 || bx >= TETRIS_W || by < 0 || by >= TETRIS_H || g->board[by][bx]) return false;
    }
    return true;
}
static void spawn(tetris_t *g)
{
    g->piece = g->next;
    g->next = take_piece(g);
    g->rotation = 0; g->x = 3; g->y = 0;
    g->over = !fits(g, g->x, g->y, g->rotation);
}
void tetris_init(tetris_t *g, uint32_t seed)
{
    memset(g, 0, sizeof(*g));
    g->random = seed ? seed : 0x485453;
    g->next = take_piece(g);
    spawn(g);
}
bool tetris_move(tetris_t *g, int dx, int dy)
{
    if (g->over || g->paused || !fits(g, g->x + dx, g->y + dy, g->rotation)) return false;
    g->x += dx; g->y += dy;
    return true;
}
bool tetris_rotate(tetris_t *g)
{
    static const int kicks[] = {0, -1, 1, -2, 2};
    if (g->over || g->paused) return false;
    int r = (g->rotation + 1) % 4;
    for (unsigned i = 0; i < sizeof(kicks) / sizeof(kicks[0]); ++i)
        if (fits(g, g->x + kicks[i], g->y, r)) {
            g->x += kicks[i]; g->rotation = r; return true;
        }
    return false;
}
static void lock_piece(tetris_t *g)
{
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c)
        if (tetris_cell(g->piece, g->rotation, c, r)) g->board[g->y + r][g->x + c] = g->piece + 1;
    unsigned cleared = 0;
    for (int r = TETRIS_H - 1; r >= 0; --r) {
        bool full = true;
        for (int c = 0; c < TETRIS_W; ++c) if (!g->board[r][c]) full = false;
        if (!full) continue;
        for (int y = r; y > 0; --y) memcpy(g->board[y], g->board[y - 1], TETRIS_W);
        memset(g->board[0], 0, TETRIS_W);
        ++cleared; ++r;
    }
    static const unsigned points[] = {0, 100, 300, 500, 800};
    g->score += points[cleared] * (g->lines / 10 + 1);
    g->lines += cleared;
    spawn(g);
}
void tetris_step(tetris_t *g)
{
    if (!g->over && !g->paused && !tetris_move(g, 0, 1)) lock_piece(g);
}
void tetris_drop(tetris_t *g)
{
    if (g->over || g->paused) return;
    while (tetris_move(g, 0, 1)) g->score += 2;
    lock_piece(g);
}
int tetris_interval_ms(const tetris_t *g)
{
    unsigned level = g->lines / 10;
    return level >= 10 ? 100 : 700 - (int)level * 60;
}
