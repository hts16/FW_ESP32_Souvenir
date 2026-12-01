/**
 * power_monitor.c - Đo pin (IO34), phát hiện USB (IO39), trạng thái sạc TP4056 (IO35/IO36).
 */
#include "power_monitor.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_check.h"

#define DIV          2         /* cả 2 cầu chia đều 1:1 (470k/470k, 100k/100k) */
#define VBUS_MIN_MV  4000

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t         s_cali;
static adc_channel_t             s_ch_vbat, s_ch_vbus;

static int read_mv(adc_channel_t ch)
{
    int raw, sum = 0, mv;
    for (int i = 0; i < 8; i++) {
        if (adc_oneshot_read(s_adc, ch, &raw) != ESP_OK) return -1;
        sum += raw;
    }
    raw = sum / 8;
    if (s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) return mv * DIV;
    return raw * 3100 / 4095 * DIV;                /* ước lượng khi không có hiệu chuẩn */
}

esp_err_t power_monitor_init(void)
{
    adc_unit_t unit;
    ESP_RETURN_ON_ERROR(adc_oneshot_io_to_channel(PIN_VBAT_ADC, &unit, &s_ch_vbat), "power", "io34");
    ESP_RETURN_ON_ERROR(adc_oneshot_io_to_channel(PIN_VBUS_DET, &unit, &s_ch_vbus), "power", "io39");

    adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = unit };
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&ucfg, &s_adc), "power", "adc");
    adc_oneshot_chan_cfg_t ccfg = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    adc_oneshot_config_channel(s_adc, s_ch_vbat, &ccfg);
    adc_oneshot_config_channel(s_adc, s_ch_vbus, &ccfg);

    adc_cali_line_fitting_config_t cal = {
        .unit_id = unit, .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT, .default_vref = 1100,
    };
    if (adc_cali_create_scheme_line_fitting(&cal, &s_cali) != ESP_OK) s_cali = NULL;

    gpio_config_t io = {                           /* kéo lên R7/R8 100k trên board */
        .pin_bit_mask = (1ULL << PIN_CHRG) | (1ULL << PIN_STDBY),
        .mode = GPIO_MODE_INPUT,
    };
    return gpio_config(&io);
}

void power_monitor_read(power_status_t *st)
{
    int vbus = read_mv(s_ch_vbus);
    st->vbat_mv  = read_mv(s_ch_vbat);
    st->usb      = vbus >= VBUS_MIN_MV;
    st->charging = st->usb && gpio_get_level(PIN_CHRG) == 0;
    st->full     = st->usb && gpio_get_level(PIN_STDBY) == 0;
}
