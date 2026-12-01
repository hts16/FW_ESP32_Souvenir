// Images: khung ảnh 10 vị trí, ảnh lưu trong flash (giữ qua tắt nguồn).
//
//  Xem ảnh : ảnh toàn màn. Bấm nút bất kỳ để hiện thanh dưới [<MENU][PRE][NEXT][UPDATE]
//            (tự ẩn sau vài giây); PREV/NEXT chọn nút, SELECT bấm.
//  UPDATE  : danh sách dọc 10 vị trí (ảnh nhỏ + tên, trống = <NULL>) và "Back".
//            PREV/NEXT lên/xuống, SELECT chọn -> hộp Cancel (mặc định) / Replace / Delete
//            (vị trí trống: Cancel / Add).
//  Replace/Add : bật Wi-Fi của board + QR; điện thoại đặt tên ảnh rồi gửi vào đúng vị trí đó.
#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "gfx.h"
#include "ui.h"
#include "ui_assets.h"
#include "buttons.h"
#include "image_store.h"
#include "web_portal.h"

#define BG       ILI9341_COLOR565(12, 18, 28)
#define PANEL    ILI9341_COLOR565(24, 36, 54)
#define FOCUS    ILI9341_COLOR565(25, 100, 160)
#define ACCENT   ILI9341_COLOR565(80, 200, 255)
#define DIM      ILI9341_COLOR565(110, 120, 135)
#define RED      ILI9341_COLOR565(255, 95, 85)
#define WHITE    ILI9341_WHITE

#define BAR_H      32
#define INFO_H     24
#define BAR_HIDE_US 5000000          /* thanh dưới tự ẩn sau 5 s không bấm */
#define LIST_HDR_H 30
#define ROW_H      26                /* 11 hàng: 10 ảnh + Back */
#define THUMB_W    18
#define THUMB_H    24
#define BAND       8

typedef enum { V_VIEW, V_LIST, V_POPUP, V_RECEIVE } view_t;
enum { B_MENU, B_PRE, B_NEXT, B_UPDATE, B_COUNT };
enum { P_CANCEL, P_REPLACE, P_DELETE, P_COUNT };
static const char *const k_bar[B_COUNT]   = { "<MENU", "PRE", "NEXT", "UPDATE" };
static const char *const k_popup[P_COUNT] = { "Cancel", "Replace", "Delete" };

static view_t   s_view;
static bool     s_init, s_ready, s_bar_shown, s_start_failed;
static int      s_cur = -1;                  /* ảnh đang xem */
static int      s_bar_focus = B_NEXT, s_row, s_pop;
static int64_t  s_bar_time;
static uint32_t s_version;
static int      s_progress = -99;

static uint8_t  s_src_row[640];
static uint16_t s_out_row[320];
static uint16_t s_band[240 * BAND];          /* RGB565 LE trong flash = native trên ESP32 */
static uint16_t s_thumb[THUMB_W * THUMB_H];

static int W(void) { return ili9341_width(); }

/* Vẽ một ô chữ nhật trong MỘT lần gửi màn (nền + chữ + ảnh nhỏ cùng lúc), nên không chớp
 * như kiểu tô nền rồi mới vẽ chữ đè lên. */
typedef struct {
    int x, y, w;
    uint16_t bg;
    int nt;
    struct { ui_text_run_t run; uint16_t fg; } t[2];
    const uint16_t *img;                 /* ảnh nhỏ (NULL: ô màu img_bg) */
    int ix, iy, iw, ih;                  /* iw = 0: không có ô ảnh */
    uint16_t img_bg;
} box_t;

static void box_pixels(uint16_t *dst, size_t offset, size_t count, void *ctx)
{
    const box_t *b = ctx;
    for (size_t i = 0; i < count; i++) {
        int px = b->x + (int)((offset + i) % b->w), py = b->y + (int)((offset + i) / b->w);
        if (b->iw && px >= b->ix && px < b->ix + b->iw && py >= b->iy && py < b->iy + b->ih) {
            dst[i] = b->img ? b->img[(py - b->iy) * b->iw + (px - b->ix)] : b->img_bg;
            continue;
        }
        uint16_t c = b->bg;
        for (int k = 0; k < b->nt; k++) {
            unsigned a = ui_run_alpha(&b->t[k].run, px, py);
            if (a) c = ui_blend(c, b->t[k].fg, a);
        }
        dst[i] = c;
    }
}

static void box_draw(box_t *b, int h)
{
    ili9341_draw_generated(b->x, b->y, b->w, h, box_pixels, b);
}

static void box_text(box_t *b, const ui_font_t *f, const char *s, int x, int y, uint16_t fg)
{
    b->t[b->nt].run = (ui_text_run_t){ f, s, x, y };
    b->t[b->nt++].fg = fg;
}

/* Ô một dòng chữ căn giữa */
static void label_box(int x, int y, int w, int h, const char *s, const ui_font_t *f, uint16_t fg, uint16_t bg)
{
    box_t b = { .x = x, .y = y, .w = w, .bg = bg };
    box_text(&b, f, s, x + (w - ui_text_width(f, s)) / 2, y + (h - f->height) / 2, fg);
    box_draw(&b, h);
}
static int H(void) { return ili9341_height(); }

static void text_center(int y, const char *s, const ui_font_t *f, uint16_t fg, uint16_t bg)
{
    ui_text_center(W() / 2, y, s, f, fg, bg);
}

/* Cắt chuỗi UTF-8 cho vừa `width`, thêm "…" nếu bị cắt */
static void fit_text(char *dst, size_t cap, const char *src, const ui_font_t *f, int width)
{
    snprintf(dst, cap, "%s", src);
    if (ui_text_width(f, dst) <= width) return;
    int ell = ui_text_width(f, "…"), n = 0;
    for (const char *p = src; *p;) {
        const char *q = p;
        ui_utf8_next(&q);
        if (ui_text_width_n(f, src, q - src) + ell > width || (size_t)(q - src) + 4 > cap) break;
        n = q - src;
        p = q;
    }
    snprintf(dst, cap, "%.*s…", n, src);
}

static int next_image(int from, int step)    /* ảnh có dữ liệu kế tiếp theo hướng step; -1 nếu trống hết */
{
    for (int k = 1; k <= IMAGE_COUNT; k++) {
        int i = ((from + step * k) % IMAGE_COUNT + IMAGE_COUNT) % IMAGE_COUNT;
        if (image_store_info(i, NULL)) return i;
    }
    return -1;
}

/* ------------------------------------------------------------- xem ảnh */

/* Ảnh vừa màn thì vẽ 1:1 từng dải 8 hàng (đọc flash xong mới gửi màn); lớn hơn thì thu nhỏ */
static bool draw_photo(int index)
{
    image_record_t rec;
    if (!image_store_lock(index, &rec)) return false;
    int w = W(), h = H(), dw = rec.width, dh = rec.height;
    if (dw > w) { dh = dh * w / dw; dw = w; }
    if (dh > h) { dw = dw * h / dh; dh = h; }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int x = (w - dw) / 2, y = (h - dh) / 2, last_sy = -1;
    if (dw < w || dh < h) ili9341_fill_screen(ILI9341_BLACK);
    bool ok = true;
    if (dw == (int)rec.width && dh == (int)rec.height) {
        for (int r = 0; r < dh && ok; r += BAND) {
            int n = dh - r < BAND ? dh - r : BAND;
            ok = image_store_read((size_t)r * dw * 2, s_band, (size_t)n * dw * 2) == ESP_OK;
            if (ok) ili9341_draw_image(x, y + r, dw, n, s_band);
        }
    } else {
        for (int dy = 0; dy < dh && ok; dy++) {
            int sy = (uint32_t)dy * rec.height / dh;
            if (sy != last_sy) ok = image_store_read(sy * rec.width * 2, s_src_row, rec.width * 2) == ESP_OK;
            last_sy = sy;
            for (int dx = 0; dx < dw; dx++) {
                unsigned sx = (uint32_t)dx * rec.width / dw;
                s_out_row[dx] = s_src_row[sx * 2] | (uint16_t)s_src_row[sx * 2 + 1] << 8;
            }
            ili9341_draw_image(x, y + dy, dw, 1, s_out_row);
        }
    }
    image_store_unlock();
    return ok;
}

static void draw_bar(void)
{
    int y = H() - BAR_H, x = 0, total = 0, widths[B_COUNT];
    for (int b = 0; b < B_COUNT; b++) total += widths[b] = ui_text_width(&ui_font_small, k_bar[b]);
    int spare = W() - total;
    for (int b = 0; b < B_COUNT; b++) {
        int bw = widths[b] + spare / B_COUNT + (b == B_COUNT - 1 ? spare % B_COUNT : 0);
        label_box(x, y, bw, BAR_H, k_bar[b], &ui_font_small, WHITE, b == s_bar_focus ? FOCUS : PANEL);
        if (b) gfx_fill_rect(x, y + 7, 1, BAR_H - 14, BG);
        x += bw;
    }
}

static void draw_info(void)
{
    char line[64], fitted[64];
    image_record_t rec;
    if (s_cur >= 0 && image_store_info(s_cur, &rec)) snprintf(line, sizeof(line), "%d/%d  %s", s_cur + 1, IMAGE_COUNT, rec.name);
    else snprintf(line, sizeof(line), "No image");
    fit_text(fitted, sizeof(fitted), line, &ui_font_small, W() - 16);
    box_t b = { .x = 0, .y = 0, .w = W(), .bg = PANEL };
    box_text(&b, &ui_font_small, fitted, 8, (INFO_H - ui_font_small.height) / 2, WHITE);
    box_draw(&b, INFO_H);
}

static void render_view(void)
{
    if (!s_ready) {
        ili9341_fill_screen(BG);
        text_center(H() / 2 - 24, "Image storage unavailable", &ui_font_label, RED, BG);
        text_center(H() / 2, "Flash again with idf.py flash", &ui_font_small, WHITE, BG);
        s_bar_shown = true;
    } else if (s_cur < 0 || !draw_photo(s_cur)) {
        s_cur = -1;
        ili9341_fill_screen(BG);
        text_center(H() / 2 - 30, "<NULL>", &ui_font_title, WHITE, BG);
        text_center(H() / 2 + 6, "No image yet", &ui_font_small, DIM, BG);
        text_center(H() / 2 + 24, "Select UPDATE to add photos", &ui_font_small, DIM, BG);
        s_bar_shown = true;                             /* không có ảnh: luôn hiện thanh nút */
    }
    if (s_bar_shown) { draw_info(); draw_bar(); }
    s_bar_time = esp_timer_get_time();
}

static void show_view(void)
{
    s_view = V_VIEW;
    s_version = image_store_version();
    if (s_cur < 0 || !image_store_info(s_cur, NULL)) s_cur = next_image(s_cur < 0 ? -1 : s_cur, 1);
    render_view();
}

/* ----------------------------------------------------- danh sách 10 ảnh */

/* Ảnh nhỏ 18x24 vào s_thumb; false nếu vị trí trống */
static bool load_thumb(int index)
{
    image_record_t rec;
    if (!image_store_lock(index, &rec)) return false;
    bool ok = true;
    for (int ty = 0; ty < THUMB_H && ok; ty++) {
        int sy = ty * rec.height / THUMB_H;
        ok = image_store_read((size_t)sy * rec.width * 2, s_src_row, rec.width * 2) == ESP_OK;
        for (int tx = 0; tx < THUMB_W; tx++) {
            int sx = tx * rec.width / THUMB_W;
            s_thumb[ty * THUMB_W + tx] = s_src_row[sx * 2] | (uint16_t)s_src_row[sx * 2 + 1] << 8;
        }
    }
    image_store_unlock();
    return ok;
}

static void draw_row(int row)
{
    int y = LIST_HDR_H + row * ROW_H, ty = y + (ROW_H - ui_font_label.height) / 2;
    bool focus = row == s_row;
    box_t b = { .x = 0, .y = y, .w = W(), .bg = focus ? FOCUS : BG };
    char num[12], name[48];
    if (row == IMAGE_COUNT) {                           /* hàng cuối: quay lại xem ảnh */
        box_text(&b, &ui_font_label, "< Back", 36, ty, focus ? WHITE : ACCENT);
        box_draw(&b, ROW_H);
        return;
    }
    snprintf(num, sizeof(num), "%d", row + 1);
    box_text(&b, &ui_font_small, num, 14 - ui_text_width(&ui_font_small, num) / 2,
             y + (ROW_H - ui_font_small.height) / 2, focus ? WHITE : DIM);
    int tx = 30, nx = tx + THUMB_W + 10;
    image_record_t rec;
    b.ix = tx; b.iy = y + 1; b.iw = THUMB_W; b.ih = THUMB_H;
    if (image_store_info(row, &rec)) {
        b.img = load_thumb(row) ? s_thumb : NULL;
        b.img_bg = PANEL;
        fit_text(name, sizeof(name), rec.name, &ui_font_label, W() - nx - 8);
        box_text(&b, &ui_font_label, name, nx, ty, WHITE);
    } else {
        b.img_bg = focus ? BG : PANEL;
        box_text(&b, &ui_font_label, "<NULL>", nx, ty, focus ? WHITE : DIM);
    }
    box_draw(&b, ROW_H);
}

static void show_list(void)
{
    s_view = V_LIST;
    ili9341_fill_screen(BG);
    ui_text(10, (LIST_HDR_H - ui_font_label.height) / 2, "UPDATE", &ui_font_label, ACCENT, BG);
    const char *hint = "Choose a slot";
    ui_text(W() - 10 - ui_text_width(&ui_font_small, hint), (LIST_HDR_H - ui_font_small.height) / 2,
            hint, &ui_font_small, DIM, BG);
    gfx_fill_rect(0, LIST_HDR_H - 1, W(), 1, PANEL);
    for (int r = 0; r <= IMAGE_COUNT; r++) draw_row(r);
    s_version = image_store_version();
}

/* --------------------------------- hộp Cancel/Replace/Delete hoặc Cancel/Add */

static bool s_pop_has;                                 /* vị trí đang chọn có ảnh? */
static int  pop_count(void) { return s_pop_has ? P_COUNT : 2; }
static const char *pop_label(int p) { return p == P_REPLACE && !s_pop_has ? "Add" : k_popup[p]; }

#define POP_W   200
#define POP_BTN 34
static int pop_h(void) { return 46 + pop_count() * POP_BTN; }
static int pop_x(void) { return (W() - POP_W) / 2; }
static int pop_y(void) { return (H() - pop_h()) / 2; }

static void draw_popup_option(int p)
{
    bool focus = p == s_pop;
    uint16_t bg = focus ? (p == P_DELETE ? ILI9341_COLOR565(170, 40, 40) : FOCUS) : BG;
    uint16_t fg = p == P_DELETE && !focus ? RED : WHITE;
    label_box(pop_x() + 10, pop_y() + 40 + p * POP_BTN, POP_W - 20, 28, pop_label(p), &ui_font_label, fg, bg);
}

static void show_popup(void)
{
    s_view = V_POPUP;
    s_pop = P_CANCEL;                                  /* mặc định Cancel */
    image_record_t rec;
    s_pop_has = image_store_info(s_row, &rec);
    int bx = pop_x(), by = pop_y(), bh = pop_h();
    gfx_fill_rect(bx - 2, by - 2, POP_W + 4, bh + 4, ACCENT);
    gfx_fill_rect(bx, by, POP_W, bh, PANEL);
    char title[64], fitted[64];
    snprintf(title, sizeof(title), "Slot %d: %s", s_row + 1, s_pop_has ? rec.name : "<NULL>");
    fit_text(fitted, sizeof(fitted), title, &ui_font_label, POP_W - 20);
    ui_text(bx + 10, by + 10, fitted, &ui_font_label, WHITE, PANEL);
    for (int p = 0; p < pop_count(); p++) draw_popup_option(p);
}

/* ------------------------------------------------------------ nhận ảnh */

static void draw_receive_status(void)
{
    int y = H() - 58;
    char line[48];
    s_progress = web_portal_image_progress();
    gfx_fill_rect(0, y, W(), 24, BG);
    if (s_start_failed) text_center(y, "Phone Wi-Fi failed. SELECT to go back.", &ui_font_small, RED, BG);
    else if (s_progress >= 0 && s_progress < 100) {
        snprintf(line, sizeof(line), "Receiving... %d%%", s_progress);
        text_center(y, line, &ui_font_label, ACCENT, BG);
    } else if (s_progress == -2) text_center(y, "Upload failed. Send again.", &ui_font_label, RED, BG);
    else text_center(y, "Waiting for photo...", &ui_font_label, WHITE, BG);
}

static void show_receive(void)
{
    s_view = V_RECEIVE;
    s_start_failed = web_portal_start() != ESP_OK;
    if (!s_start_failed) web_portal_set_target(s_row);
    ili9341_fill_screen(BG);
    char title[32];
    snprintf(title, sizeof(title), image_store_info(s_row, NULL) ? "Replace slot %d" : "Add to slot %d", s_row + 1);
    ui_text(10, (LIST_HDR_H - ui_font_label.height) / 2, title, &ui_font_label, ACCENT, BG);
    if (!s_start_failed) portal_ui_draw(LIST_HDR_H, PORTAL_URL_IMAGES, "3. Name the photo, then send");
    draw_receive_status();
    text_center(H() - 26, "SELECT: cancel", &ui_font_small, DIM, BG);
    s_version = image_store_version();
}

static void leave_receive(void)
{
    web_portal_set_target(-1);
    show_list();
}

/* ----------------------------------------------------------------- app */

static void enter(void)
{
    if (!s_init) s_init = s_ready = image_store_init() == ESP_OK;
    web_portal_set_target(-1);                         /* bỏ lượt nhận ảnh dở (nếu thoát ra menu giữa chừng) */
    ui_hide_bar();                                     /* app tự vẽ thanh nút dưới */
    s_bar_shown = true;
    s_bar_focus = B_NEXT;
    show_view();
}

static void update(void)
{
    if (s_view == V_VIEW) {
        if (s_ready && s_version != image_store_version()) {    /* có thay đổi từ nơi khác */
            s_version = image_store_version();
            show_view();
        } else if (s_bar_shown && s_cur >= 0 && esp_timer_get_time() - s_bar_time > BAR_HIDE_US) {
            s_bar_shown = false;                       /* ẩn thanh nút: vẽ lại ảnh trọn màn */
            render_view();
        }
    } else if (s_view == V_RECEIVE) {
        if (s_version != image_store_version() && web_portal_target() < 0) {
            s_cur = s_row;                             /* đã lưu xong: về danh sách */
            leave_receive();
        } else if (s_progress != web_portal_image_progress()) {
            draw_receive_status();
        }
    }
}

static void view_key(uint32_t keys)
{
    if (!s_bar_shown) {                                /* phím đầu tiên chỉ hiện thanh nút */
        s_bar_shown = true;
        draw_info();
        draw_bar();
        s_bar_time = esp_timer_get_time();
        return;
    }
    s_bar_time = esp_timer_get_time();
    if (keys & BUTTON_PREVIOUS) { if (s_bar_focus > 0) s_bar_focus--; draw_bar(); return; }
    if (keys & BUTTON_NEXT) { if (s_bar_focus < B_COUNT - 1) s_bar_focus++; draw_bar(); return; }
    if (!(keys & BUTTON_SELECT)) return;
    switch (s_bar_focus) {
    case B_MENU: ui_go_menu(); break;
    case B_PRE:
    case B_NEXT: {
        int i = next_image(s_cur, s_bar_focus == B_NEXT ? 1 : -1);
        if (i >= 0 && i != s_cur) { s_cur = i; render_view(); }
        break;
    }
    case B_UPDATE:
        if (s_ready) { s_row = s_cur >= 0 ? s_cur : 0; show_list(); }
        break;
    }
}

static void list_key(uint32_t keys)
{
    int n = IMAGE_COUNT + 1, old = s_row;
    if (keys & BUTTON_PREVIOUS) s_row = (s_row + n - 1) % n;
    else if (keys & BUTTON_NEXT) s_row = (s_row + 1) % n;
    else if (keys & BUTTON_SELECT) {
        if (s_row == IMAGE_COUNT) { s_bar_shown = true; s_bar_focus = B_NEXT; show_view(); }
        else show_popup();
        return;
    } else return;
    draw_row(old);
    draw_row(s_row);
}

static void popup_key(uint32_t keys)
{
    if (keys & (BUTTON_PREVIOUS | BUTTON_NEXT)) {
        int n = pop_count(), old = s_pop;
        s_pop = (s_pop + (keys & BUTTON_NEXT ? 1 : n - 1)) % n;
        draw_popup_option(old);                        /* chỉ vẽ lại 2 nút đổi trạng thái */
        draw_popup_option(s_pop);
    } else if (keys & BUTTON_SELECT) {
        if (s_pop == P_REPLACE) show_receive();
        else {
            if (s_pop == P_DELETE) image_store_delete(s_row);
            show_list();
        }
    }
}

static bool key(uint32_t keys)
{
    switch (s_view) {
    case V_VIEW:    view_key(keys); break;
    case V_LIST:    list_key(keys); break;
    case V_POPUP:   popup_key(keys); break;
    case V_RECEIVE: if (keys & BUTTON_SELECT) leave_receive(); break;
    }
    return true;
}

const app_t app_images = { "Images", enter, update, key, NULL, NULL };
