// QR Code model 2 (ISO/IEC 18004), restricted to what the UI needs:
// byte mode, ECC level M, versions 1-3 (one Reed-Solomon block each).
#include "qr.h"
#include <string.h>
#include <stdbool.h>

#define MAX_CODEWORDS 70

static const struct { uint8_t data, ecc; } k_version[4] = {
    {0, 0}, {16, 10}, {28, 16}, {44, 26},   // version 1..3, level M
};

typedef struct {
    int size;
    uint8_t (*m)[QR_MAX_SIZE];               // output modules
    bool fn[QR_MAX_SIZE][QR_MAX_SIZE];       // function pattern (not data)
} grid_t;

/* ---------------------------------------------------------- Reed-Solomon */

static uint8_t gf_mul(uint8_t x, uint8_t y)
{
    unsigned z = 0;
    for (int i = 7; i >= 0; i--) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1u) * x;
    }
    return (uint8_t)z;
}

static void rs_ecc(const uint8_t *data, int len, uint8_t *ecc, int degree)
{
    uint8_t gen[32] = {0};
    gen[degree - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; i++) {
        for (int j = 0; j < degree; j++) {
            gen[j] = gf_mul(gen[j], root);
            if (j + 1 < degree) gen[j] ^= gen[j + 1];
        }
        root = gf_mul(root, 2);
    }
    memset(ecc, 0, degree);
    for (int i = 0; i < len; i++) {
        uint8_t factor = data[i] ^ ecc[0];
        memmove(ecc, ecc + 1, degree - 1);
        ecc[degree - 1] = 0;
        for (int j = 0; j < degree; j++) ecc[j] ^= gf_mul(gen[j], factor);
    }
}

/* ------------------------------------------------------ function patterns */

static void set_fn(grid_t *g, int x, int y, bool dark)
{
    g->m[y][x] = dark;
    g->fn[y][x] = true;
}

static void finder(grid_t *g, int cx, int cy)
{
    for (int dy = -4; dy <= 4; dy++)
        for (int dx = -4; dx <= 4; dx++) {
            int x = cx + dx, y = cy + dy;
            if (x < 0 || y < 0 || x >= g->size || y >= g->size) continue;
            int d = dx < 0 ? -dx : dx;
            int e = dy < 0 ? -dy : dy;
            int dist = d > e ? d : e;            // 4 = separator
            set_fn(g, x, y, dist != 2 && dist != 4);
        }
}

static void alignment(grid_t *g, int cx, int cy)
{
    for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++) {
            int d = dx < 0 ? -dx : dx;
            int e = dy < 0 ? -dy : dy;
            set_fn(g, cx + dx, cy + dy, (d > e ? d : e) != 1);
        }
}

static void format_bits(grid_t *g, int mask)
{
    int data = (0 << 3) | mask;              // level M = 00
    int rem = data;
    for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = ((data << 10) | rem) ^ 0x5412;
    int n = g->size;
    for (int i = 0; i <= 5; i++) set_fn(g, 8, i, (bits >> i) & 1);
    set_fn(g, 8, 7, (bits >> 6) & 1);
    set_fn(g, 8, 8, (bits >> 7) & 1);
    set_fn(g, 7, 8, (bits >> 8) & 1);
    for (int i = 9; i < 15; i++) set_fn(g, 14 - i, 8, (bits >> i) & 1);
    for (int i = 0; i < 8; i++) set_fn(g, n - 1 - i, 8, (bits >> i) & 1);
    for (int i = 8; i < 15; i++) set_fn(g, 8, n - 15 + i, (bits >> i) & 1);
    set_fn(g, 8, n - 8, true);               // dark module
}

static void function_patterns(grid_t *g, int version)
{
    int n = g->size;
    for (int i = 0; i < n; i++) {            // timing patterns
        set_fn(g, 6, i, i % 2 == 0);
        set_fn(g, i, 6, i % 2 == 0);
    }
    finder(g, 3, 3);
    finder(g, n - 4, 3);
    finder(g, 3, n - 4);
    if (version >= 2) alignment(g, n - 7, n - 7);
    format_bits(g, 0);                       // reserve the area
}

/* ------------------------------------------------------------- data/mask */

static void place_data(grid_t *g, const uint8_t *cw, int count)
{
    int n = g->size, i = 0;
    for (int right = n - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;           // skip the vertical timing column
        for (int vert = 0; vert < n; vert++) {
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                bool upward = ((right + 1) & 2) == 0;
                int y = upward ? n - 1 - vert : vert;
                if (g->fn[y][x]) continue;
                if (i < count * 8) g->m[y][x] = (cw[i >> 3] >> (7 - (i & 7))) & 1;
                i++;                         // remainder bits stay light
            }
        }
    }
}

static bool mask_bit(int mask, int x, int y)
{
    switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

static void apply_mask(grid_t *g, int mask)
{
    for (int y = 0; y < g->size; y++)
        for (int x = 0; x < g->size; x++)
            if (!g->fn[y][x] && mask_bit(mask, x, y)) g->m[y][x] ^= 1;
}

// Light outside the symbol, so finder-like runs at the edge count.
static int at(const grid_t *g, int x, int y, bool horizontal, int k)
{
    int xx = horizontal ? k : x, yy = horizontal ? y : k;
    if (xx < 0 || yy < 0 || xx >= g->size || yy >= g->size) return 0;
    return g->m[yy][xx];
}

static long penalty(const grid_t *g)
{
    int n = g->size;
    long score = 0;
    for (int dir = 0; dir < 2; dir++) {
        bool h = dir == 0;
        for (int line = 0; line < n; line++) {
            // N1: runs of 5+ same-colored modules
            int run = 1;
            for (int k = 1; k <= n; k++) {
                if (k < n && at(g, line, line, h, k) == at(g, line, line, h, k - 1)) { run++; continue; }
                if (run >= 5) score += run - 2;
                run = 1;
            }
            // N3: 1:1:3:1:1 finder-like pattern with 4 light modules on one side
            static const int pat[11] = {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0};
            for (int k = -4; k < n; k++) {
                bool fwd = true, back = true;
                for (int p = 0; p < 11; p++) {
                    if (at(g, line, line, h, k + p) != pat[p]) fwd = false;
                    if (at(g, line, line, h, k + p) != pat[10 - p]) back = false;
                }
                score += (fwd ? 40 : 0) + (back ? 40 : 0);
            }
        }
    }
    // N2: 2x2 blocks
    for (int y = 0; y + 1 < n; y++)
        for (int x = 0; x + 1 < n; x++) {
            int c = g->m[y][x];
            if (c == g->m[y][x + 1] && c == g->m[y + 1][x] && c == g->m[y + 1][x + 1]) score += 3;
        }
    // N4: balance of dark modules
    int dark = 0;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) dark += g->m[y][x];
    int total = n * n;
    int diff = dark * 20 - total * 10;       // distance from 50 %, in 5 % steps
    if (diff < 0) diff = -diff;
    int k = (diff + total - 1) / total - 1;
    if (k > 0) score += (long)k * 10;
    return score;
}

/* ------------------------------------------------------------------ API */

int qr_encode(const char *text, uint8_t out[QR_MAX_SIZE][QR_MAX_SIZE])
{
    int len = (int)strlen(text);
    int version = 1;
    while (version <= 3 && 12 + len * 8 > k_version[version].data * 8) version++;
    if (version > 3) return 0;

    int data_len = k_version[version].data, ecc_len = k_version[version].ecc;
    uint8_t cw[MAX_CODEWORDS] = {0};
    int bit = 0;
    #define PUT(value, count) do { for (int b_ = (count) - 1; b_ >= 0; b_--, bit++) \
        if (((value) >> b_) & 1) cw[bit >> 3] |= (uint8_t)(0x80 >> (bit & 7)); } while (0)
    PUT(0x4, 4);                             // byte mode
    PUT(len, 8);                             // character count (versions 1-9)
    for (int i = 0; i < len; i++) PUT((uint8_t)text[i], 8);
    int cap = data_len * 8;
    int term = cap - bit < 4 ? cap - bit : 4;
    bit += term;                             // terminator (zeros)
    bit = (bit + 7) & ~7;
    for (int pad = 0xEC; bit < cap; pad ^= 0xEC ^ 0x11) PUT(pad, 8);
    #undef PUT
    rs_ecc(cw, data_len, cw + data_len, ecc_len);

    grid_t g;
    memset(&g, 0, sizeof(g));
    g.size = 17 + 4 * version;
    g.m = out;
    memset(out, 0, sizeof(uint8_t) * QR_MAX_SIZE * QR_MAX_SIZE);
    function_patterns(&g, version);
    place_data(&g, cw, data_len + ecc_len);

    int best = 0;
    long best_score = -1;
    for (int mask = 0; mask < 8; mask++) {
        apply_mask(&g, mask);
        format_bits(&g, mask);
        long s = penalty(&g);
        if (best_score < 0 || s < best_score) { best_score = s; best = mask; }
        apply_mask(&g, mask);                // undo (XOR)
    }
    apply_mask(&g, best);
    format_bits(&g, best);
    return g.size;
}
