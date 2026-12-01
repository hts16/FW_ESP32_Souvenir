#ifndef TETRIS_GAME_H
#define TETRIS_GAME_H
#include <stdbool.h>
#include <stdint.h>
#define TETRIS_W 10
#define TETRIS_H 20

typedef struct {
    uint8_t board[TETRIS_H][TETRIS_W];
    int piece, next, rotation, x, y;
    uint32_t score, lines, random;
    uint8_t bag[7];
    int remaining;
    bool over, paused;
} tetris_t;
void tetris_init(tetris_t *g, uint32_t seed);
bool tetris_cell(int piece, int rotation, int x, int y);
bool tetris_move(tetris_t *g, int dx, int dy);
bool tetris_rotate(tetris_t *g);
void tetris_step(tetris_t *g);
void tetris_drop(tetris_t *g);
int tetris_interval_ms(const tetris_t *g);
#endif
