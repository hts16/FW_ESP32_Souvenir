// Letter: đọc thư theo trang. Ba nút dưới màn: "<MENU", "PRE", "NEXT".
// PREV/NEXT (nút cứng) chuyển ô đang chọn, SELECT để bấm. Giữ SELECT 3 s cũng về menu.
// Nội dung nằm trong letter_content.h.
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "gfx.h"
#include "ui.h"
#include "ui_assets.h"
#include "buttons.h"
#include "letter_content.h"

#define PAGE_COUNT  ((int)(sizeof(k_letter_pages) / sizeof(k_letter_pages[0])))

#define PAPER   ILI9341_COLOR565(250, 243, 228)
#define INK     ILI9341_COLOR565(62, 42, 32)
#define MUTED   ILI9341_COLOR565(160, 140, 120)
#define RULE    ILI9341_COLOR565(225, 205, 180)
#define BAR     ILI9341_COLOR565(236, 224, 204)
#define ACCENT  ILI9341_COLOR565(214, 70, 100)

#define HEADER_H  34
#define BAR_H     34
#define MARGIN    14
#define LINE_H    (ui_font_body.height + 2)

enum { BTN_MENU, BTN_PREV, BTN_NEXT, BTN_COUNT };
static const char *const k_labels[BTN_COUNT] = { "<MENU", "PRE", "NEXT" };

static int s_page, s_focus = BTN_NEXT;      // giữ trang đang đọc khi quay lại

static bool enabled(int b)
{
    return b == BTN_MENU || (b == BTN_PREV && s_page > 0) || (b == BTN_NEXT && s_page < PAGE_COUNT - 1);
}

static void draw_bar(void)
{
    int w = ili9341_width(), y = ili9341_height() - BAR_H;
    int widths[BTN_COUNT], total = 0;
    for (int b = 0; b < BTN_COUNT; b++) total += widths[b] = ui_text_width(&ui_font_small, k_labels[b]);
    int x = 0, spare = w - total;                       // chia đều phần trống cho 3 ô
    for (int b = 0; b < BTN_COUNT; b++) {
        int bw = widths[b] + spare / BTN_COUNT + (b == BTN_COUNT - 1 ? spare % BTN_COUNT : 0);
        bool focus = b == s_focus;
        uint16_t bg = focus ? ACCENT : BAR, fg = focus ? ILI9341_WHITE : enabled(b) ? INK : MUTED;
        gfx_fill_rect(x, y, bw, BAR_H, bg);
        ui_text_center(x + bw / 2, y + (BAR_H - ui_font_small.height) / 2, k_labels[b], &ui_font_small, fg, bg);
        if (b) gfx_fill_rect(x, y + 6, 1, BAR_H - 12, focus || s_focus == b - 1 ? bg : RULE);
        x += bw;
    }
}

static void draw_header(void)
{
    int w = ili9341_width();
    char num[16];
    snprintf(num, sizeof(num), "%d / %d", s_page + 1, PAGE_COUNT);
    gfx_fill_rect(0, 0, w, HEADER_H, PAPER);
    ui_text(MARGIN, (HEADER_H - ui_font_label.height) / 2, LETTER_TITLE, &ui_font_label, ACCENT, PAPER);
    ui_text(w - MARGIN - ui_text_width(&ui_font_small, num), (HEADER_H - ui_font_small.height) / 2,
            num, &ui_font_small, MUTED, PAPER);
    gfx_fill_rect(MARGIN, HEADER_H - 1, w - 2 * MARGIN, 1, RULE);
}

// Tìm điểm ngắt dòng: dài nhất vừa `width`, ưu tiên ngắt ở khoảng trắng.
static const char *line_end(const char *p, int width)
{
    const char *q = p, *space = NULL;
    int w = 0;
    while (*q && *q != '\n') {
        const char *n = q;
        uint32_t cp = ui_utf8_next(&n);
        int cw = ui_text_width_n(&ui_font_body, q, n - q);
        if (w + cw > width) break;
        if (cp == ' ') space = q;
        w += cw;
        q = n;
    }
    if (*q && *q != '\n' && space) return space;      // tràn: ngắt ở khoảng trắng gần nhất
    if (q == p && *q && *q != '\n') ui_utf8_next(&q); // từ dài hơn cả dòng: lấy ít nhất 1 ký tự
    return q;
}

static void draw_text(void)
{
    int w = ili9341_width(), top = HEADER_H + 8, bottom = ili9341_height() - BAR_H - 4;
    gfx_fill_rect(0, HEADER_H, w, ili9341_height() - BAR_H - HEADER_H, PAPER);
    const char *p = k_letter_pages[s_page];
    char buf[160];
    for (int y = top; *p; y += LINE_H) {
        if (y + ui_font_body.height > bottom) {
            ESP_LOGW("letter", "page %d too long, text cut: \"%.20s...\"", s_page + 1, p);
            break;
        }
        const char *end = line_end(p, w - 2 * MARGIN);
        int n = end - p < (int)sizeof(buf) - 1 ? end - p : (int)sizeof(buf) - 1;
        memcpy(buf, p, n);
        buf[n] = 0;
        ui_text(MARGIN, y, buf, &ui_font_body, INK, PAPER);
        p = end;
        if (*p == ' ' || *p == '\n') p++;               // bỏ khoảng trắng/xuống dòng vừa ngắt
    }
}

static void enter(void)
{
    if (s_page >= PAGE_COUNT) s_page = 0;
    ui_hide_bar();                                     // app tự vẽ thanh nút ở dưới
    draw_header();
    draw_text();
    draw_bar();
}

static void update(void) {}

static void turn(int delta)
{
    int page = s_page + delta;
    if (page < 0 || page >= PAGE_COUNT) return;
    s_page = page;
    draw_header();
    draw_text();
    draw_bar();
}

static bool key(uint32_t keys)
{
    if (keys & BUTTON_SELECT) {
        if (s_focus == BTN_MENU) ui_go_menu();
        else turn(s_focus == BTN_NEXT ? 1 : -1);
    } else if (keys & BUTTON_PREVIOUS) {
        if (s_focus > 0) { s_focus--; draw_bar(); }
    } else if (keys & BUTTON_NEXT) {
        if (s_focus < BTN_COUNT - 1) { s_focus++; draw_bar(); }
    } else {
        return false;
    }
    return true;
}

const app_t app_letter = { "Letter", enter, update, key, NULL, NULL };
