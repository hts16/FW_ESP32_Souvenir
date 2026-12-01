/**
 * buttons.h - 3 nút PREVIOUS / SELECT / NEXT (nhấn = 0), gọi buttons_poll() mỗi ~20 ms.
 *
 *  PREVIOUS, NEXT : phát khi nhấn (đã chống dội 30 ms)
 *  BOTH           : đang giữ một nút PREV/NEXT thì nhấn nút còn lại
 *  SELECT         : nhả SELECT trước 3 s
 *  EXIT           : giữ SELECT đủ 3 s (một lần, không phát thêm SELECT khi nhả)
 */
#pragma once
#include <stdint.h>
#include "esp_err.h"

#define BUTTON_PREVIOUS (1u << 0)
#define BUTTON_NEXT     (1u << 1)
#define BUTTON_SELECT   (1u << 2)
#define BUTTON_EXIT     (1u << 3)
#define BUTTON_BOTH     (1u << 4)

esp_err_t buttons_init(int pin_prev, int pin_select, int pin_next);
uint32_t  buttons_poll(uint32_t now_ms);
