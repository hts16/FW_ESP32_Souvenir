#include "weather.h"
#include "weather_parse.h"
#include "wifi_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"

#define URL "https://api.open-meteo.com/v1/forecast?latitude=" WEATHER_LAT "&longitude=" WEATHER_LON \
            "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,wind_speed_10m,wind_direction_10m,surface_pressure" \
            "&daily=weather_code,temperature_2m_min,temperature_2m_max,sunrise,sunset,moonrise,moonset,moon_phase" \
            "&forecast_days=5&timezone=Asia%2FHo_Chi_Minh&timeformat=unixtime"
#define REFRESH_MS        (10 * 60 * 1000)
#define RETRY_MS          (30 * 1000)

static const char *TAG = "WEATHER";

static weather_t s_data;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;

static void update(const weather_t *w)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    unsigned seq = s_data.seq + 1;
    s_data = *w;
    s_data.seq = seq;
    xSemaphoreGive(s_lock);
}

void weather_get(weather_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_data;
    xSemaphoreGive(s_lock);
}

static bool fetch(weather_t *w)
{
    esp_http_client_config_t cfg = {
        .url = URL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;

    const int capacity = 8192;
    char *buf = malloc(capacity);
    if (!buf) { esp_http_client_cleanup(c); return false; }
    int len = 0;
    bool ok = false;
    if (esp_http_client_open(c, 0) == ESP_OK) {
        esp_http_client_fetch_headers(c);
        if (esp_http_client_get_status_code(c) == 200) {
            int r = -1;
            while (len < capacity - 1 &&
                   (r = esp_http_client_read(c, buf + len, capacity - 1 - len)) > 0) {
                len += r;
            }
            buf[len] = 0;
            ok = r == 0 && weather_parse(buf, w);
        }
    }
    esp_http_client_cleanup(c);
    free(buf);
    return ok;
}

static void weather_task(void *arg)
{
    uint32_t wait_ms = REFRESH_MS;
    while (1) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
        if (wifi_app_state() != WIFI_APP_CONNECTED) { wait_ms = RETRY_MS; continue; }

        weather_t w;
        weather_get(&w);
        w.fetching = true;
        update(&w);

        // SNTP may need a moment after the first connection
        for (int i = 0; i < 10 && !wifi_app_time_synced(); i++) vTaskDelay(pdMS_TO_TICKS(500));

        bool ok = fetch(&w);
        w.fetching = false;
        w.error = !ok;
        if (ok) {
            w.valid = true;
            w.updated = wifi_app_time_synced() ? time(NULL) : 0;
        } else {
            ESP_LOGW(TAG, "fetch failed");
        }
        update(&w);
        wait_ms = ok ? REFRESH_MS : RETRY_MS;
    }
}

void weather_start(void)
{
    if (s_task) return;
    s_lock = xSemaphoreCreateMutex();
    xTaskCreate(weather_task, "weather", 8192, NULL, 4, &s_task);
}

void weather_refresh(void)
{
    if (s_task) xTaskNotifyGive(s_task);
}
