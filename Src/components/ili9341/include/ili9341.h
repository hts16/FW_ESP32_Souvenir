/**
 * ili9341.h - Driver ILI9341 (ER-TFT022-1, 240x320, dọc cố định), SPI 4 dây + DMA, PWM đèn nền.
 *
 * Màu ở dạng RGB565 "native" (uint16_t), driver tự đổi byte khi gửi.
 * Mọi hàm vẽ đều cắt theo màn hình và an toàn đa luồng.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/spi_master.h"
#include "fonts.h"

#define ILI9341_WIDTH   240
#define ILI9341_HEIGHT  320

#define ILI9341_COLOR565(r, g, b) ((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3))
#define ILI9341_BLACK   0x0000
#define ILI9341_BLUE    0x001F
#define ILI9341_RED     0xF800
#define ILI9341_GREEN   0x07E0
#define ILI9341_CYAN    0x07FF
#define ILI9341_MAGENTA 0xF81F
#define ILI9341_YELLOW  0xFFE0
#define ILI9341_WHITE   0xFFFF

typedef struct {
    spi_host_device_t host;
    int  pin_sclk, pin_mosi, pin_cs, pin_dc, pin_rst;
    int  pin_bl;                /* PWM đèn nền, mức cao = sáng */
    int  clock_hz;
    bool bgr;                   /* đỏ <-> xanh dương bị đổi: đảo giá trị này */
    bool invert;                /* màu âm bản: đảo giá trị này */
} ili9341_config_t;

/* Bộ sinh pixel cho ili9341_draw_generated(): ghi `count` pixel bắt đầu từ `offset`
 * (tính theo thứ tự quét của cửa sổ). Chạy khi đang giữ khóa màn hình,
 * không được gọi API vẽ khác. */
typedef void (*ili9341_pixel_source_t)(uint16_t *dst, size_t offset, size_t count, void *ctx);

esp_err_t ili9341_init(const ili9341_config_t *cfg);   /* xóa đen, đèn nền vẫn tắt */
static inline uint16_t ili9341_width(void)  { return ILI9341_WIDTH; }
static inline uint16_t ili9341_height(void) { return ILI9341_HEIGHT; }

void ili9341_set_backlight(uint8_t percent);           /* 0..100 */
void ili9341_power(bool on);                           /* tắt: đèn nền 0 + DISPOFF + SLPIN */
void ili9341_backlight_hold_off(void);                 /* trước ngủ sâu: chân PWM giữ mức 0 (ili9341_init tự bỏ giữ) */

void ili9341_fill_rectangle(int x, int y, int w, int h, uint16_t color);
void ili9341_fill_screen(uint16_t color);
void ili9341_write_string(int x, int y, const char *str, FontDef font, uint16_t fg, uint16_t bg);
/* w*h pixel RGB565 native */
void ili9341_draw_image(int x, int y, int w, int h, const uint16_t *data);
/* Một cửa sổ, pixel do `source` sinh thẳng vào buffer DMA đang rảnh */
void ili9341_draw_generated(int x, int y, int w, int h, ili9341_pixel_source_t source, void *ctx);
