/**
 * ui.h - Khung ứng dụng: thanh trên cùng có nút "< Menu" (trái) và nút hành động (phải).
 *
 * Điều khiển bằng 3 nút (xem buttons.h):
 *  - Giữ SELECT 3 s: về menu (ở menu: ngủ sâu).
 *  - App có key(): nhận phím trước, trả true nếu đã dùng phím đó.
 *  - Phím còn lại: PREV/NEXT chọn "< Menu" / nút hành động, SELECT để bấm.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define UI_TOP_BAR_H  28
#define UI_BACK_W     56
#define UI_ACTION_W   76
#define UI_BUTTON_H   (UI_TOP_BAR_H - 4)

typedef struct {
    const char *name;
    void (*enter)(void);                 /* vẽ lại toàn màn hình */
    void (*update)(void);                /* gọi mỗi ~20 ms */
    bool (*key)(uint32_t keys);          /* tùy chọn */
    const char *(*action)(void);         /* tùy chọn: nhãn nút góc phải, NULL = không có */
    void (*activate)(void);              /* tùy chọn: bấm nút góc phải */
} app_t;

typedef struct {
    int  percent;                        /* -1: không có pin */
    bool usb, charging;
} ui_battery_t;

void ui_draw_back_button(void);
void ui_draw_action_button(void);        /* dùng nhãn từ app->action() */
void ui_go_menu(void);                   /* về menu sau vòng lặp hiện tại */
bool ui_focus_active(void);              /* đang chọn "< Menu" hoặc nút góc phải */
void ui_hide_bar(void);                  /* gọi khi vẽ: bỏ thanh trên (ảnh toàn màn) đến khi bấm PREV/NEXT */
void ui_sleep(void);                     /* tắt màn, ngủ sâu, SELECT để bật lại */
void ui_battery(ui_battery_t *out);
uint8_t ui_brightness(void);
void ui_set_brightness(uint8_t percent); /* áp dụng ngay và lưu NVS */

extern const app_t app_clock, app_weather, app_images, app_letter,
                   app_tetris, app_wifi, app_brightness, app_sleep;

/* Màn hướng dẫn kết nối điện thoại (portal_ui.c): 2 mã QR + các bước, từ y0 xuống */
void portal_ui_draw(int y0, const char *url, const char *step3);
