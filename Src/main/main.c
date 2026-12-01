/**
 * Souvenir - ESP32-WROOM-32 + ER-TFT022-1 (ILI9341, 240x320 dọc)
 *
 * Menu 2x4: Images, Letter, Clock, Weather, Tetris, Wi-Fi, Brightness, Sleep.
 * Nút: BTN1 = PREVIOUS, BTN2 = SELECT (giữ 3 s: về menu / ở menu thì ngủ), BTN3 = NEXT.
 * Bật nguồn vào thẳng Images. Chạy pin, không bấm nút AUTO_SLEEP_S giây thì ngủ sâu
 * (tắt đèn nền, màn, Wi-Fi); nút nào cũng đánh thức. LED xanh nháy khi pin yếu.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "driver/rtc_io.h"
#include "soc/rtc_io_reg.h"
#include "sdkconfig.h"
#if CONFIG_ULP_COPROC_ENABLED
#include "ulp.h"
#endif
#include "nvs.h"
#include "board_pins.h"
#include "buttons.h"
#include "gfx.h"
#include "ili9341.h"
#include "menu.h"
#include "power_monitor.h"
#include "ui.h"
#include "ui_font.h"
#include "ui_assets.h"
#include "web_portal.h"
#include "wifi_app.h"

static const char *TAG = "souvenir";

#define LOOP_MS          20
#define AUTO_SLEEP_S     120      /* 0 = tắt tự ngủ */
#define LOW_BAT_PERCENT  10
#define POWER_PERIOD_MS  5000

#define GRAY    ILI9341_COLOR565(60, 60, 60)
#define FOCUSED ILI9341_COLOR565(25, 100, 160)

/* Cùng thứ tự với ô trong menu.c */
static const app_t *const k_apps[MENU_ITEM_COUNT] = {
    &app_images, &app_letter, &app_clock, &app_weather,
    &app_tetris, &app_wifi, &app_brightness, &app_sleep,
};
static const app_t *s_current;                 /* NULL = menu */
enum { FOCUS_NONE = -1, FOCUS_MENU, FOCUS_ACTION };
static int s_focus = FOCUS_NONE;
static bool s_go_menu, s_bar_hidden;
static uint8_t s_brightness = 100;
static bool s_pwr_ok;
static power_status_t s_pwr = { .vbat_mv = -1 };

/* ---------------------------------------------------------------- ui.h */

void ui_draw_back_button(void)
{
    uint16_t bg = s_focus == FOCUS_MENU ? FOCUSED : GRAY;
    gfx_fill_rect(0, 0, UI_BACK_W, UI_BUTTON_H, bg);
    ui_text_center(UI_BACK_W / 2, (UI_BUTTON_H - ui_font_small.height) / 2, "< Menu",
                   &ui_font_small, ILI9341_WHITE, bg);
}

void ui_draw_action_button(void)
{
    if (!s_current || !s_current->action) return;
    int x = ili9341_width() - UI_ACTION_W;
    uint16_t bg = s_focus == FOCUS_ACTION ? FOCUSED : GRAY;
    gfx_fill_rect(x, 0, UI_ACTION_W, UI_BUTTON_H, bg);
    ui_text_center(x + UI_ACTION_W / 2, (UI_BUTTON_H - ui_font_small.height) / 2,
                   s_current->action(), &ui_font_small, ILI9341_WHITE, bg);
}

void ui_go_menu(void) { s_go_menu = true; }
bool ui_focus_active(void) { return s_focus != FOCUS_NONE; }
void ui_hide_bar(void) { s_bar_hidden = true; }
uint8_t ui_brightness(void) { return s_brightness; }

void ui_set_brightness(uint8_t percent)
{
    s_brightness = percent;
    ili9341_set_backlight(percent);
    nvs_handle_t h;
    if (nvs_open("souvenir", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "bl", percent);
        nvs_commit(h);
        nvs_close(h);
    }
}

/* Phần trăm pin LiPo gần đúng theo điện áp (không tải) */
static int battery_percent(int mv)
{
    static const int k[][2] = { {3300, 0}, {3600, 10}, {3700, 25}, {3800, 50},
                                {3900, 65}, {4000, 80}, {4100, 92}, {4200, 100} };
    if (mv <= k[0][0]) return 0;
    for (int i = 1; i < 8; i++)
        if (mv < k[i][0])
            return k[i - 1][1] + (mv - k[i - 1][0]) * (k[i][1] - k[i - 1][1]) / (k[i][0] - k[i - 1][0]);
    return 100;
}

void ui_battery(ui_battery_t *out)
{
    /* Dưới 2.5 V = không có pin (đang cấp nguồn ngoài để test) */
    out->percent  = s_pwr_ok && s_pwr.vbat_mv >= 2500 ? battery_percent(s_pwr.vbat_mv) : -1;
    out->usb      = s_pwr.usb;
    out->charging = s_pwr.charging;
}

/* Chân 3 nút: dùng chung cho ULP và đánh thức */
static const int k_btn_pins[3] = { PIN_BTN1, PIN_BTN2, PIN_BTN3 };

/* ULP (lõi phụ siêu tiết kiệm) đọc 3 nút mỗi 20 ms khi chip ngủ sâu, nút nào xuống 0 thì đánh thức.
 * ext0/ext1 của ESP32 không làm được "1 trong 3 chân xuống 0", nên phải dùng ULP. */
static bool arm_button_wakeup(void)
{
#if CONFIG_ULP_COPROC_ENABLED
    uint32_t mask = 0;
    for (int i = 0; i < 3; i++) {
        int rtc = rtc_io_number_get(k_btn_pins[i]);
        if (rtc < 0 || rtc > 15) return false;
        mask |= 1u << rtc;
        rtc_gpio_init(k_btn_pins[i]);
        rtc_gpio_set_direction(k_btn_pins[i], RTC_GPIO_MODE_INPUT_ONLY);
        rtc_gpio_pulldown_dis(k_btn_pins[i]);
        rtc_gpio_pullup_en(k_btn_pins[i]);             /* board đã có 4.7k, thêm cho chắc */
    }
    const ulp_insn_t program[] = {
        I_RD_REG(RTC_GPIO_IN_REG, RTC_GPIO_IN_NEXT_S, RTC_GPIO_IN_NEXT_S + 15),   /* RTC GPIO 0..15 */
        I_ANDI(R0, R0, mask),
        M_BL(1, mask),                                  /* có bit nào về 0 -> nhảy tới đánh thức */
        I_HALT(),
        M_LABEL(1),
        I_WAKE(),
        I_HALT(),
    };
    size_t size = sizeof(program) / sizeof(program[0]);
    if (ulp_process_macros_and_load(0, program, &size) != ESP_OK) return false;
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);   /* giữ RTC IO + pull-up */
    ulp_set_wakeup_period(0, 20000);
    if (esp_sleep_enable_ulp_wakeup() != ESP_OK || ulp_run(0) != ESP_OK) return false;
    return true;
#else
    return false;
#endif
}

void ui_sleep(void)
{
    ESP_LOGI(TAG, "deep sleep - press any button to wake");
    ili9341_fill_screen(ILI9341_BLACK);
    gfx_text_center(ili9341_width() / 2, ili9341_height() / 2 - 9, "Sleeping...", Font_11x18,
                    ILI9341_WHITE, ILI9341_BLACK);
    /* Đợi nhả hết nút, không thì vừa ngủ đã bị đánh thức */
    for (int i = 0; i < 3; i++)
        while (gpio_get_level(k_btn_pins[i]) == 0) vTaskDelay(pdMS_TO_TICKS(10));
    vTaskDelay(pdMS_TO_TICKS(300));

    ili9341_power(false);                              /* đèn nền 0 %, màn SLPIN */
    ili9341_backlight_hold_off();                      /* khóa chân PWM ở mức 0 suốt lúc ngủ */
    gpio_set_level(PIN_LED, 0);
    if (!arm_button_wakeup()) {
        ESP_LOGW(TAG, "ULP unavailable, only BTN2 wakes the board");
        esp_sleep_enable_ext0_wakeup(PIN_BTN2, 0);    /* R17 4.7k giữ mức cao */
    }
    esp_deep_sleep_start();
}

/* ---------------------------------------------------------- điều hướng */

static void open_app(const app_t *app)
{
    s_current = app;
    s_focus = FOCUS_NONE;
    s_bar_hidden = false;
    if (!app) { menu_draw(); return; }
    app->enter();
    if (s_bar_hidden) return;
    ui_draw_back_button();
    ui_draw_action_button();
}

static void menu_keys(uint32_t keys)
{
    int n = MENU_ITEM_COUNT, i = menu_selected();
    if (keys & BUTTON_EXIT) ui_sleep();
    else if (keys & BUTTON_SELECT) open_app(k_apps[i]);
    else if (keys == BUTTON_PREVIOUS) menu_select((i + n - 1) % n);
    else if (keys == BUTTON_NEXT) menu_select((i + 1) % n);
}

static void app_keys(uint32_t keys)
{
    if (keys & BUTTON_EXIT) { open_app(NULL); return; }
    if (s_focus == FOCUS_NONE && s_current->key && s_current->key(keys)) return;
    if (keys & BUTTON_SELECT) {
        if (s_focus == FOCUS_MENU) open_app(NULL);
        else if (s_focus == FOCUS_ACTION && s_current->activate) s_current->activate();
    } else if (keys & (BUTTON_PREVIOUS | BUTTON_NEXT)) {
        /* Lần đầu chọn "< Menu"; app có nút hành động thì đổi qua lại giữa 2 nút */
        int count = s_current->action ? 2 : 1;
        s_focus = s_focus == FOCUS_NONE ? FOCUS_MENU : (s_focus + 1) % count;
        s_bar_hidden = false;
        ui_draw_back_button();
        ui_draw_action_button();
    }
}

/* --------------------------------------------------------------- nguồn */

static void power_tick(int64_t now_ms, int64_t idle_ms)
{
    static int64_t last_read = -POWER_PERIOD_MS, last_log;
    if (s_pwr_ok && now_ms - last_read >= POWER_PERIOD_MS) {
        last_read = now_ms;
        power_monitor_read(&s_pwr);
        if (now_ms - last_log >= 30000 || last_log == 0) {
            last_log = now_ms;
            ESP_LOGI(TAG, "battery %d mV | USB %s | %s", s_pwr.vbat_mv, s_pwr.usb ? "yes" : "no",
                     s_pwr.charging ? "charging" : s_pwr.full ? "full" : "not charging");
        }
    }
    ui_battery_t bat;
    ui_battery(&bat);
    bool on_battery = bat.percent >= 0 && !bat.usb;
    bool low = on_battery && bat.percent <= LOW_BAT_PERCENT;
    gpio_set_level(PIN_LED, low && (now_ms / 500) % 2);
    if (AUTO_SLEEP_S && on_battery && !web_portal_started() && idle_ms >= AUTO_SLEEP_S * 1000) ui_sleep();
}

/* ---------------------------------------------------------------- main */

void app_main(void)
{
    /* Thức dậy từ ngủ sâu: trả 3 nút về GPIO thường, bỏ khóa chân đèn nền */
    for (int i = 0; i < 3; i++) rtc_gpio_deinit(k_btn_pins[i]);
    gpio_reset_pin(PIN_LED);
    gpio_set_direction(PIN_LED, GPIO_MODE_OUTPUT);

    ili9341_config_t lcd = {
        .host = LCD_HOST, .clock_hz = LCD_SPI_HZ,
        .pin_sclk = PIN_LCD_SCK, .pin_mosi = PIN_LCD_MOSI, .pin_cs = PIN_LCD_CS,
        .pin_dc = PIN_LCD_DC, .pin_rst = PIN_LCD_RST, .pin_bl = PIN_LCD_BL,
        .bgr = true, .invert = false,
    };
    ESP_ERROR_CHECK(ili9341_init(&lcd));
    ESP_ERROR_CHECK(buttons_init(PIN_BTN1, PIN_BTN2, PIN_BTN3));
    ESP_ERROR_CHECK(wifi_app_init());            /* cũng khởi tạo NVS; kết nối chạy nền */

    nvs_handle_t h;
    if (nvs_open("souvenir", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "bl", &s_brightness);
        nvs_close(h);
    }
    if (s_brightness < 10 || s_brightness > 100) s_brightness = 100;
    s_pwr_ok = power_monitor_init() == ESP_OK;

    open_app(&app_images);
    ili9341_set_backlight(s_brightness);
    ESP_LOGI(TAG, "ready");

    int64_t last_key = esp_timer_get_time() / 1000;
    for (;;) {
        int64_t now = esp_timer_get_time() / 1000;
        uint32_t keys = buttons_poll((uint32_t)now);
        if (keys) {
            last_key = now;
            if (s_current) app_keys(keys);
            else menu_keys(keys);
        }
        if (s_current) s_current->update();
        else menu_tick();
        if (s_go_menu) { s_go_menu = false; open_app(NULL); }
        power_tick(now, now - last_key);
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
}
