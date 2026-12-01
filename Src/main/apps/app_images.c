// Images: shows the photo saved from the phone (kept in flash across power off), full screen.
// The top bar appears after PREV/NEXT. UPDATE turns on the phone portal;
// the new photo appears as soon as it is saved.
#include <stdio.h>
#include "gfx.h"
#include "ui.h"
#include "image_store.h"
#include "web_portal.h"

#define BG     ILI9341_COLOR565(12, 18, 28)
#define ACCENT ILI9341_COLOR565(80, 200, 255)

static bool s_init, s_ready, s_guide, s_start_failed;
static uint32_t s_shown_seq;
static int s_shown_progress = -99;
static uint8_t  s_src_row[640];
static uint16_t s_out_row[320];
#define BAND 8
static uint16_t s_band[240 * BAND];        /* RGB565 LE trong flash = native trên ESP32 */

static void text(int y, const char *s, uint16_t color)
{
    gfx_text_center(ili9341_width() / 2, y, s, Font_7x10, color, BG);
}

static void status_draw(void)
{
    int y = ili9341_height() - 16;
    s_shown_progress = web_portal_image_progress();
    /* Trên ảnh toàn màn chỉ hiện dòng trạng thái khi đang nhận hoặc lỗi */
    if (!s_guide && s_ready && s_shown_progress != -2 && (s_shown_progress < 0 || s_shown_progress >= 100))
        return;
    gfx_fill_rect(0, y, ili9341_width(), 16, BG);
    char label[40];
    if (s_shown_progress >= 0 && s_shown_progress < 100) {
        snprintf(label, sizeof(label), "Receiving... %d%%", s_shown_progress);
        text(y + 2, label, ACCENT);
    } else if (s_shown_progress == -2) text(y + 2, "Upload failed. Send again.", ILI9341_RED);
    else if (s_shown_progress == 100) text(y + 2, "Image saved", ACCENT);
    else if (web_portal_started()) text(y + 2, "Phone Wi-Fi is on", ACCENT);
}

// Draws the stored image centered on the whole screen: 1:1 when it fits
// (the phone already resized it to 240x320), otherwise scaled down row by row.
static bool draw_photo(int w, int h)
{
    image_record_t rec;
    if (!image_store_lock(&rec)) {
        s_shown_seq = 0;
        ili9341_fill_screen(BG);
        gfx_text_center(w / 2, h / 2 - 18, "<NULL>", Font_11x18, ILI9341_WHITE, BG);
        text(h / 2 + 6, "Select UPDATE to send a photo", ILI9341_COLOR565(110, 120, 135));
        return false;
    }
    s_shown_seq = rec.sequence;
    int dw = rec.width, dh = rec.height;
    if (dw > w)  { dh = dh * w / dw; dw = w; }
    if (dh > h)  { dw = dw * h / dh; dh = h; }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int x = (w - dw) / 2, y = (h - dh) / 2, last_sy = -1;
    bool ok = true;
    if (dw == (int)rec.width && dh == (int)rec.height) {    /* vừa màn: vẽ 1:1, mỗi lần 8 hàng */
        /* Đọc flash xong mới gửi: không đọc flash khi DMA màn hình đang chạy */
        for (int r = 0; r < dh && ok; r += BAND) {
            int n = dh - r < BAND ? dh - r : BAND;
            ok = image_store_read((size_t)r * dw * 2, s_band, (size_t)n * dw * 2) == ESP_OK;
            if (ok) ili9341_draw_image(x, y + r, dw, n, s_band);
        }
    } else for (int dy = 0; dy < dh && ok; dy++) {
        int sy = (uint32_t)dy * rec.height / dh;
        if (sy != last_sy)
            ok = image_store_read(sy * rec.width * 2, s_src_row, rec.width * 2) == ESP_OK;
        last_sy = sy;
        for (int dx = 0; dx < dw; dx++) {
            unsigned sx = (uint32_t)dx * rec.width / dw;
            s_out_row[dx] = s_src_row[sx * 2] | (uint16_t)s_src_row[sx * 2 + 1] << 8;
        }
        ili9341_draw_image(x, y + dy, dw, 1, s_out_row);
    }
    image_store_unlock();
    if (!ok) text(h / 2, "Image read failed", ILI9341_RED);
    return true;
}

static void render(void)
{
    int w = ili9341_width(), h = ili9341_height();
    bool photo = s_ready && !s_guide;
    ili9341_fill_screen(photo ? ILI9341_BLACK : BG);
    if (!s_ready) {
        text(h / 2 - 12, "Image storage unavailable", ILI9341_RED);
        text(h / 2 + 4, "Flash the partition table", ILI9341_WHITE);
    } else if (s_guide) {
        image_record_t rec;
        if (image_store_lock(&rec)) { s_shown_seq = rec.sequence; image_store_unlock(); }
        portal_ui_draw(UI_TOP_BAR_H, PORTAL_URL_IMAGES, "3. Choose photo and send");
    } else {
        photo = draw_photo(w, h);
        if (s_start_failed) text(h - 34, "Phone Wi-Fi failed. Retry.", ILI9341_RED);
    }
    if (photo && !ui_focus_active()) ui_hide_bar();
    else { ui_draw_back_button(); ui_draw_action_button(); }
    status_draw();
}

static void enter(void)
{
    if (!s_init) s_init = s_ready = image_store_init() == ESP_OK;
    render();
}

static void update(void)
{
    image_record_t rec;
    bool changed = false;
    if (s_ready && image_store_lock(&rec)) {
        changed = rec.sequence != s_shown_seq;
        image_store_unlock();
    }
    if (changed) { s_guide = false; render(); }
    else if (s_shown_progress != web_portal_image_progress()) status_draw();
}

static const char *action(void) { return s_guide ? "VIEW" : "UPDATE"; }

static void activate(void)
{
    if (!s_ready) return;
    if (s_guide) s_guide = false;
    else s_guide = !(s_start_failed = web_portal_start() != ESP_OK);
    render();
}

const app_t app_images = { "Images", enter, update, NULL, action, activate };
