/**
 * ili9341.c - ILI9341 SPI 4 dây: lệnh dùng polling, pixel dùng 2 buffer DMA luân phiên
 * (CPU chuẩn bị buffer này trong lúc DMA đang gửi buffer kia). PWM đèn nền 20 kHz.
 */
#include <string.h>
#include "ili9341.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

static const char *TAG = "ili9341";

#define CHUNK_PX    2048                /* 4 KB mỗi buffer DMA */
#define BL_CH       LEDC_CHANNEL_0
#define BL_MAX      1023                /* PWM 10 bit */

typedef struct { uint8_t cmd, len, delay_ms, data[15]; } init_cmd_t;

static const init_cmd_t k_init[] = {
    {0x01, 0, 150, {0}},                           /* software reset */
    {0xCB, 5, 0, {0x39, 0x2C, 0x00, 0x34, 0x02}},  /* power control A */
    {0xCF, 3, 0, {0x00, 0xC1, 0x30}},              /* power control B */
    {0xE8, 3, 0, {0x85, 0x00, 0x78}},              /* driver timing A */
    {0xEA, 2, 0, {0x00, 0x00}},                    /* driver timing B */
    {0xED, 4, 0, {0x64, 0x03, 0x12, 0x81}},        /* power on sequence */
    {0xF7, 1, 0, {0x20}},                          /* pump ratio */
    {0xC0, 1, 0, {0x23}},                          /* power control 1 */
    {0xC1, 1, 0, {0x10}},                          /* power control 2 */
    {0xC5, 2, 0, {0x3E, 0x28}},                    /* VCOM 1 */
    {0xC7, 1, 0, {0x86}},                          /* VCOM 2 */
    {0x3A, 1, 0, {0x55}},                          /* 16 bit/pixel */
    {0xB1, 2, 0, {0x00, 0x18}},                    /* frame rate ~79 Hz */
    {0xB6, 3, 0, {0x08, 0x82, 0x27}},              /* display function */
    {0xF2, 1, 0, {0x00}},                          /* tắt 3-gamma */
    {0x26, 1, 0, {0x01}},                          /* gamma curve 1 */
    {0xE0, 15, 0, {0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
                   0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00}},
    {0xE1, 15, 0, {0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
                   0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F}},
    {0x11, 0, 120, {0}},                           /* sleep out */
};

static spi_device_handle_t s_dev;
static SemaphoreHandle_t   s_lock;
static DRAM_ATTR int       s_dc;
static uint16_t           *s_buf[2];               /* buffer DMA */
static spi_transaction_t   s_trans[2];
static int                 s_inflight;
static int                 s_bl = -1;

#define LOCK()   xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)

/* Chạy trong ISR (IRAM): ghi thẳng thanh ghi GPIO để an toàn cả khi cache flash đang tắt
 * (lúc task khác ghi NVS / lưu ảnh) */
static void IRAM_ATTR pre_cb(spi_transaction_t *t)
{
    /* user = 0: lệnh, 1: dữ liệu (D/C nằm ở GPIO < 32) */
    REG_WRITE(t->user ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, 1u << s_dc);
}

static void send(uint8_t cmd, const uint8_t *data, size_t len)
{
    spi_transaction_t t = { .length = 8, .flags = SPI_TRANS_USE_TXDATA, .tx_data = {cmd} };
    spi_device_polling_transmit(s_dev, &t);
    if (!len) return;
    t = (spi_transaction_t){ .length = len * 8, .tx_buffer = data, .user = (void *)1 };
    if (len <= 4) { t.flags = SPI_TRANS_USE_TXDATA; memcpy(t.tx_data, data, len); }
    spi_device_polling_transmit(s_dev, &t);
}

static void set_window(int x0, int y0, int x1, int y1)
{
    uint8_t c[4] = { x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF };
    uint8_t r[4] = { y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF };
    send(0x2A, c, 4);
    send(0x2B, r, 4);
    send(0x2C, NULL, 0);
}

/* Cắt vùng theo màn hình; false = không còn gì để vẽ */
static bool clip(int *x, int *y, int *w, int *h)
{
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > ILI9341_WIDTH)  *w = ILI9341_WIDTH - *x;
    if (*y + *h > ILI9341_HEIGHT) *h = ILI9341_HEIGHT - *y;
    return *w > 0 && *h > 0;
}

static void wait_one(void)
{
    spi_transaction_t *done;
    spi_device_get_trans_result(s_dev, &done, portMAX_DELAY);
    s_inflight--;
}

/* Gửi `n` pixel trong buffer idx; buffer chỉ được ghi lại sau khi DMA của nó xong */
static void submit(int idx, const uint16_t *buf, size_t n)
{
    if (s_inflight == 2) wait_one();
    s_trans[idx] = (spi_transaction_t){ .length = n * 16, .tx_buffer = buf, .user = (void *)1 };
    spi_device_queue_trans(s_dev, &s_trans[idx], portMAX_DELAY);
    s_inflight++;
}

static void flush(void)
{
    while (s_inflight) wait_one();
}

static void stream_generated(size_t count, ili9341_pixel_source_t src, void *ctx)
{
    int idx = 0;
    for (size_t off = 0; off < count; off += CHUNK_PX, idx ^= 1) {
        size_t n = count - off > CHUNK_PX ? CHUNK_PX : count - off;
        if (s_inflight == 2) wait_one();               /* buffer idx đã rảnh */
        src(s_buf[idx], off, n, ctx);
        for (size_t i = 0; i < n; i++) s_buf[idx][i] = __builtin_bswap16(s_buf[idx][i]);
        submit(idx, s_buf[idx], n);
    }
    flush();
}

static void fill_locked(int x, int y, int w, int h, uint16_t color)
{
    if (!clip(&x, &y, &w, &h)) return;
    size_t count = (size_t)w * h, n = count > CHUNK_PX ? CHUNK_PX : count;
    uint16_t c = __builtin_bswap16(color);
    for (size_t i = 0; i < n; i++) s_buf[0][i] = c;
    set_window(x, y, x + w - 1, y + h - 1);
    if (count <= 32) {                                  /* khối nhỏ: polling cho nhanh */
        spi_transaction_t t = { .length = count * 16, .tx_buffer = s_buf[0], .user = (void *)1 };
        spi_device_polling_transmit(s_dev, &t);
        return;
    }
    for (int idx = 0; count; idx ^= 1) {               /* cả 2 transaction cùng đọc 1 buffer màu */
        n = count > CHUNK_PX ? CHUNK_PX : count;
        submit(idx, s_buf[0], n);
        count -= n;
    }
    flush();
}

esp_err_t ili9341_init(const ili9341_config_t *cfg)
{
    s_dc = cfg->pin_dc;
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << cfg->pin_dc) | (1ULL << cfg->pin_rst),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "gpio");

    spi_bus_config_t bus = {
        .sclk_io_num = cfg->pin_sclk, .mosi_io_num = cfg->pin_mosi,
        .miso_io_num = -1, .quadwp_io_num = -1, .quadhd_io_num = -1,
        .max_transfer_sz = CHUNK_PX * 2,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(cfg->host, &bus, SPI_DMA_CH_AUTO), TAG, "spi bus");
    spi_device_interface_config_t dev = {
        .clock_speed_hz = cfg->clock_hz, .spics_io_num = cfg->pin_cs,
        .queue_size = 2, .pre_cb = pre_cb,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(cfg->host, &dev, &s_dev), TAG, "spi dev");
    for (int i = 0; i < 2; i++) {
        s_buf[i] = heap_caps_malloc(CHUNK_PX * 2, MALLOC_CAP_DMA);
        ESP_RETURN_ON_FALSE(s_buf[i], ESP_ERR_NO_MEM, TAG, "DMA mem");
    }

    s_bl = cfg->pin_bl;
    gpio_hold_dis(s_bl);                                /* bỏ giữ mức 0 từ lần ngủ sâu trước */
    ledc_timer_config_t tc = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0, .freq_hz = 20000, .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_channel_config_t cc = {
        .gpio_num = cfg->pin_bl, .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = BL_CH, .timer_sel = LEDC_TIMER_0, .duty = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&tc), TAG, "ledc");
    ESP_RETURN_ON_ERROR(ledc_channel_config(&cc), TAG, "ledc");

    gpio_set_level(cfg->pin_rst, 0);                    /* reset cứng */
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(cfg->pin_rst, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    LOCK();
    for (size_t i = 0; i < sizeof(k_init) / sizeof(k_init[0]); i++) {
        send(k_init[i].cmd, k_init[i].data, k_init[i].len);
        if (k_init[i].delay_ms) vTaskDelay(pdMS_TO_TICKS(k_init[i].delay_ms));
    }
    uint8_t madctl = 0x40 | (cfg->bgr ? 0x08 : 0);     /* dọc 240x320 (MX); ảnh lật thì đổi 0x40 -> 0x80 */
    send(0x36, &madctl, 1);
    send(cfg->invert ? 0x21 : 0x20, NULL, 0);
    fill_locked(0, 0, ILI9341_WIDTH, ILI9341_HEIGHT, ILI9341_BLACK);
    send(0x29, NULL, 0);                                /* display on */
    UNLOCK();
    return ESP_OK;
}

void ili9341_set_backlight(uint8_t percent)
{
    if (percent > 100) percent = 100;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_CH, percent * BL_MAX / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_CH);
}

void ili9341_power(bool on)
{
    LOCK();
    if (on) {
        send(0x11, NULL, 0);
        vTaskDelay(pdMS_TO_TICKS(120));
        send(0x29, NULL, 0);
    } else {
        ili9341_set_backlight(0);
        send(0x28, NULL, 0);
        send(0x10, NULL, 0);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    UNLOCK();
}

void ili9341_backlight_hold_off(void)
{
    if (s_bl < 0) return;
    ledc_stop(LEDC_LOW_SPEED_MODE, BL_CH, 0);           /* PWM dừng, chân về mức 0 */
    gpio_hold_en(s_bl);                                 /* IO4 là chân RTC: giữ được cả khi ngủ sâu */
}

void ili9341_fill_rectangle(int x, int y, int w, int h, uint16_t color)
{
    LOCK();
    fill_locked(x, y, w, h, color);
    UNLOCK();
}

void ili9341_fill_screen(uint16_t color)
{
    ili9341_fill_rectangle(0, 0, ILI9341_WIDTH, ILI9341_HEIGHT, color);
}

typedef struct { const char *text; FontDef font; int width; uint16_t fg, bg; } text_src_t;

static void text_pixels(uint16_t *dst, size_t offset, size_t count, void *ctx)
{
    const text_src_t *s = ctx;
    for (size_t i = 0; i < count; i++) {
        size_t p = offset + i;
        int col = p % s->width, row = p / s->width;
        unsigned char ch = s->text[col / s->font.width];
        if (ch < 32 || ch > 126) ch = '?';
        uint16_t bits = s->font.data[(ch - 32) * s->font.height + row];
        dst[i] = bits & (0x8000 >> (col % s->font.width)) ? s->fg : s->bg;
    }
}

void ili9341_write_string(int x, int y, const char *str, FontDef font, uint16_t fg, uint16_t bg)
{
    if (!str || !font.width || font.width > 16) return;
    LOCK();
    while (*str && y + font.height <= ILI9341_HEIGHT) {   /* xuống dòng khi tràn phải */
        if (x + font.width > ILI9341_WIDTH) {
            x = 0;
            y += font.height;
            if (*str == ' ') str++;
            continue;
        }
        int n = 0, room = (ILI9341_WIDTH - x) / font.width;
        while (n < room && str[n]) n++;
        text_src_t src = { str, font, n * font.width, fg, bg };
        set_window(x, y, x + src.width - 1, y + font.height - 1);
        stream_generated((size_t)src.width * font.height, text_pixels, &src);
        x += src.width;
        str += n;
    }
    UNLOCK();
}

static void image_pixels(uint16_t *dst, size_t offset, size_t count, void *ctx)
{
    memcpy(dst, (const uint16_t *)ctx + offset, count * 2);
}

void ili9341_draw_image(int x, int y, int w, int h, const uint16_t *data)
{
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > ILI9341_WIDTH || y + h > ILI9341_HEIGHT) return;
    ili9341_draw_generated(x, y, w, h, image_pixels, (void *)data);
}

void ili9341_draw_generated(int x, int y, int w, int h, ili9341_pixel_source_t source, void *ctx)
{
    if (!source || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > ILI9341_WIDTH || y + h > ILI9341_HEIGHT)
        return;
    LOCK();
    set_window(x, y, x + w - 1, y + h - 1);
    stream_generated((size_t)w * h, source, ctx);
    UNLOCK();
}
