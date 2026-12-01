/**
 * buttons.c - Đọc 3 nút bằng polling, chống dội, nhấn ngắn / giữ 3 s.
 */
#include <stdbool.h>
#include "buttons.h"
#include "driver/gpio.h"

#define DEBOUNCE_MS   30
#define EXIT_HOLD_MS  3000

enum { PREV, NEXT, SEL };

static struct {
    int pin;
    bool raw, down;              /* mức đọc thô / mức đã chống dội */
    uint32_t changed, pressed_at;
    bool armed, long_sent;
} s_btn[3];

esp_err_t buttons_init(int pin_prev, int pin_select, int pin_next)
{
    s_btn[PREV].pin = pin_prev;
    s_btn[NEXT].pin = pin_next;
    s_btn[SEL].pin  = pin_select;
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << pin_prev) | (1ULL << pin_select) | (1ULL << pin_next),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,        /* board đã có 4.7k, thêm cho chắc */
    };
    esp_err_t err = gpio_config(&io);
    /* Nút đang giữ lúc khởi động (vd. SELECT vừa đánh thức board) không phát sự kiện */
    for (int i = 0; i < 3; i++) s_btn[i].raw = s_btn[i].down = gpio_get_level(s_btn[i].pin) == 0;
    return err;
}

uint32_t buttons_poll(uint32_t now)
{
    uint32_t ev = 0;
    for (int i = 0; i < 3; i++) {
        bool raw = gpio_get_level(s_btn[i].pin) == 0;
        if (raw != s_btn[i].raw) { s_btn[i].raw = raw; s_btn[i].changed = now; }
        if (raw == s_btn[i].down || now - s_btn[i].changed < DEBOUNCE_MS) continue;

        s_btn[i].down = raw;
        if (i != SEL) {
            if (raw) ev |= s_btn[i ^ 1].down ? BUTTON_BOTH : (i == PREV ? BUTTON_PREVIOUS : BUTTON_NEXT);
        } else if (raw) {
            s_btn[i].pressed_at = now;
            s_btn[i].armed = true;
            s_btn[i].long_sent = false;
        } else {
            if (s_btn[i].armed && !s_btn[i].long_sent) ev |= BUTTON_SELECT;
            s_btn[i].armed = false;
        }
    }
    if (s_btn[SEL].down && s_btn[SEL].armed && !s_btn[SEL].long_sent &&
        now - s_btn[SEL].pressed_at >= EXIT_HOLD_MS) {
        ev |= BUTTON_EXIT;
        s_btn[SEL].long_sent = true;
    }
    return ev;
}
