#include "wifi_app.h"
#include "wifi_saved.h"
#include "weather.h"
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"

#define MAX_RETRY       3
#define SCAN_MAX        20
#define MAX_CANDIDATES  (WIFI_SAVED_MAX + 2)

static const char *TAG = "WIFI_APP";

/*
 * Connection model (like a phone):
 *  - auto-join walks a candidate list: saved networks (most recent first),
 *    then the built-in default network, each with MAX_RETRY retries;
 *  - a network picked by the user is tried alone, so a typo reports
 *    "wrong password" instead of silently joining something else;
 *  - while offline, auto-join runs again every WIFI_APP_REJOIN_MS.
 * All state below is protected by s_lock (UI task, event task, timer task).
 */
typedef struct {
    char ssid[33];
    char pass[65];
    bool user;          // typed / chosen by the user in this attempt
} candidate_t;

static SemaphoreHandle_t s_lock;
static volatile wifi_app_state_t s_state = WIFI_APP_IDLE;
static char s_ssid[33];
static char s_pass[65];
static int s_retry;

static candidate_t s_cands[MAX_CANDIDATES];
static int s_cand_count, s_cand_idx;

static wifi_saved_t s_saved;
static bool s_default_disabled;      // user forgot the built-in network

static bool s_switching;             // our own esp_wifi_disconnect() is pending
static bool s_scanning;
static bool s_deferred_disconnect;   // disconnect seen during a scan
static uint16_t s_deferred_reason;
static wifi_ap_record_t s_records[SCAN_MAX];
static wifi_ap_t s_results[SCAN_MAX];
static int s_result_count;

static wifi_app_error_t s_error;
static char s_error_ssid[33];
static unsigned s_error_seq;

static bool s_sntp_started;
static esp_netif_t *s_sta;
static esp_netif_t *s_ap;
static esp_timer_handle_t s_rejoin;

#define LOCK()   xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)

/* ------------------------------------------------------------------ NVS */

static void load_saved(void)
{
    memset(&s_saved, 0, sizeof(s_saved));
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK) return;

    size_t len = sizeof(s_saved.items);
    if (nvs_get_blob(h, "list", s_saved.items, &len) == ESP_OK) {
        s_saved.count = (int)(len / sizeof(s_saved.items[0]));
    } else {
        // Firmware before the WiFi menu kept a single network in two strings.
        char ssid[33], pass[65];
        size_t a = sizeof(ssid), b = sizeof(pass);
        if (nvs_get_str(h, "ssid", ssid, &a) == ESP_OK && nvs_get_str(h, "pass", pass, &b) == ESP_OK)
            wifi_saved_put(&s_saved, ssid, pass);
    }
    uint8_t off = 0;
    s_default_disabled = nvs_get_u8(h, "nodef", &off) == ESP_OK && off;
    nvs_close(h);
    wifi_saved_sanitize(&s_saved);
}

static void store_saved(void)
{
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READWRITE, &h) != ESP_OK) return;
    if (s_saved.count) nvs_set_blob(h, "list", s_saved.items, s_saved.count * sizeof(s_saved.items[0]));
    else nvs_erase_key(h, "list");
    nvs_erase_key(h, "ssid");   // legacy keys are migrated into "list"
    nvs_erase_key(h, "pass");
    nvs_set_u8(h, "nodef", s_default_disabled ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
}

/* ------------------------------------------------------------ candidates */

static void add_candidate(const char *ssid, const char *pass, bool user, const char *skip)
{
    if (!ssid || !ssid[0] || (skip && strcmp(ssid, skip) == 0)) return;
    if (s_cand_count >= MAX_CANDIDATES) return;
    for (int i = 0; i < s_cand_count; i++) {
        if (strcmp(s_cands[i].ssid, ssid) == 0) return;
    }
    candidate_t *c = &s_cands[s_cand_count++];
    snprintf(c->ssid, sizeof(c->ssid), "%s", ssid);
    snprintf(c->pass, sizeof(c->pass), "%s", pass ? pass : "");
    c->user = user;
}

// first (optional) + saved networks + default network, never `skip`.
static void build_auto(const char *first, const char *first_pass, const char *skip)
{
    s_cand_count = 0;
    s_cand_idx = 0;
    if (first) add_candidate(first, first_pass, false, skip);
    for (int i = 0; i < s_saved.count; i++)
        add_candidate(s_saved.items[i].ssid, s_saved.items[i].pass, false, skip);
    if (!s_default_disabled) add_candidate(WIFI_APP_DEFAULT_SSID, WIFI_APP_DEFAULT_PASS, false, skip);
}

static void schedule_rejoin(void)
{
    if (!s_rejoin) return;
    esp_timer_stop(s_rejoin);
    esp_timer_start_once(s_rejoin, (uint64_t)WIFI_APP_REJOIN_MS * 1000);
}

static void start_candidate(void)
{
    const candidate_t *c = &s_cands[s_cand_idx];
    snprintf(s_ssid, sizeof(s_ssid), "%s", c->ssid);
    snprintf(s_pass, sizeof(s_pass), "%s", c->pass);

    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, s_ssid, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, s_pass, sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = s_pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;

    ESP_LOGI(TAG, "joining '%s'", s_ssid);
    s_retry = 0;
    s_state = WIFI_APP_CONNECTING;
    esp_wifi_set_config(WIFI_IF_STA, &cfg);
    esp_wifi_connect();
}

// Leave the current network (if any) and try the candidate list from the top.
static void begin(void)
{
    if (s_rejoin) esp_timer_stop(s_rejoin);
    if (s_scanning) {
        esp_wifi_scan_stop();
        s_scanning = false;
        s_deferred_disconnect = false;
    }
    if (s_state == WIFI_APP_CONNECTED || s_state == WIFI_APP_CONNECTING) {
        s_switching = true;
        esp_wifi_disconnect();
    }
    if (s_cand_count == 0) {
        s_ssid[0] = 0;
        s_state = WIFI_APP_FAILED;
        schedule_rejoin();
        return;
    }
    start_candidate();
}

/* --------------------------------------------------------------- events */

static wifi_app_error_t classify(uint16_t reason)
{
    switch (reason) {
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
        return WIFI_APP_ERR_WRONG_PASSWORD;
    case WIFI_REASON_NO_AP_FOUND:
        return WIFI_APP_ERR_NOT_FOUND;
    default:
        // 210..212: no AP with a compatible security mode / threshold.
        return (reason >= 210 && reason <= 212) ? WIFI_APP_ERR_NOT_FOUND : WIFI_APP_ERR_OTHER;
    }
}

static void handle_disconnect(uint16_t reason)
{
    if (s_state == WIFI_APP_FAILED || s_state == WIFI_APP_IDLE) return;
    if (s_state == WIFI_APP_CONNECTED) {
        ESP_LOGW(TAG, "lost '%s' (reason %d)", s_ssid, reason);
        s_retry = 0;
    }
    const candidate_t *c = &s_cands[s_cand_idx];
    wifi_app_error_t err = classify(reason);
    // A wrong password typed by the user will not get better by retrying.
    int max_retry = (c->user && err == WIFI_APP_ERR_WRONG_PASSWORD) ? 1 : MAX_RETRY;
    if (s_retry < max_retry) {
        s_retry++;
        s_state = WIFI_APP_CONNECTING;
        esp_wifi_connect();
        return;
    }
    if (c->user) {
        ESP_LOGW(TAG, "cannot join '%s' (reason %d)", c->ssid, reason);
        s_error = err;
        snprintf(s_error_ssid, sizeof(s_error_ssid), "%s", c->ssid);
        s_error_seq++;
        s_state = WIFI_APP_FAILED;
        schedule_rejoin();
        return;
    }
    if (++s_cand_idx < s_cand_count) {
        ESP_LOGW(TAG, "'%s' unavailable, trying '%s'", c->ssid, s_cands[s_cand_idx].ssid);
        start_candidate();
        return;
    }
    ESP_LOGW(TAG, "no known network available");
    s_state = WIFI_APP_FAILED;
    schedule_rejoin();
}

static void on_disconnected(uint16_t reason)
{
    if (s_switching && reason == WIFI_REASON_ASSOC_LEAVE) {
        s_switching = false;          // caused by begin(), not a failure
        return;
    }
    if (s_scanning) {                 // cannot reconnect until the scan ends
        s_deferred_disconnect = true;
        s_deferred_reason = reason;
        return;
    }
    handle_disconnect(reason);
}

static void on_got_ip(void)
{
    ESP_LOGI(TAG, "connected to '%s'", s_ssid);
    if (s_rejoin) esp_timer_stop(s_rejoin);
    s_retry = 0;
    s_state = WIFI_APP_CONNECTED;

    const candidate_t *c = &s_cands[s_cand_idx];
    int i = wifi_saved_find(&s_saved, c->ssid);
    bool known = i >= 0;
    if (c->user || known) {
        bool changed = i != 0 || strcmp(s_saved.items[0].pass, c->pass) != 0;
        if (c->user && strcmp(c->ssid, WIFI_APP_DEFAULT_SSID) == 0 && s_default_disabled) {
            s_default_disabled = false;
            changed = true;
        }
        if (changed) {
            wifi_saved_put(&s_saved, c->ssid, c->pass);
            store_saved();
        }
    }
    if (c->user) s_error = WIFI_APP_ERR_NONE;

    // If this network drops later, auto-join starts with it and then the others.
    char ssid[33], pass[65];
    snprintf(ssid, sizeof(ssid), "%s", s_ssid);
    snprintf(pass, sizeof(pass), "%s", s_pass);
    build_auto(ssid, pass, NULL);

    if (!s_sntp_started) {
        esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        if (esp_netif_sntp_init(&sntp) == ESP_OK) s_sntp_started = true;
    }
}

static void on_scan_done(void)
{
    uint16_t n = SCAN_MAX;
    if (esp_wifi_scan_get_ap_records(&n, s_records) != ESP_OK) n = 0;   // also frees the driver list
    int count = 0;
    for (int i = 0; i < n && count < SCAN_MAX; i++) {   // sorted by signal strength
        const char *ssid = (const char *)s_records[i].ssid;
        if (!ssid[0]) continue;                          // hidden network
        bool dup = false;
        for (int j = 0; j < count; j++) {
            if (strcmp(s_results[j].ssid, ssid) == 0) { dup = true; break; }
        }
        if (dup) continue;
        snprintf(s_results[count].ssid, sizeof(s_results[count].ssid), "%s", ssid);
        s_results[count].rssi = s_records[i].rssi;
        s_results[count].secured = s_records[i].authmode != WIFI_AUTH_OPEN;
        count++;
    }
    s_result_count = count;
    s_scanning = false;
    if (s_deferred_disconnect) {
        s_deferred_disconnect = false;
        handle_disconnect(s_deferred_reason);
    }
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    bool got_ip = false;
    LOCK();
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        on_disconnected(d ? d->reason : 0);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        on_scan_done();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        on_got_ip();
        got_ip = true;
    }
    UNLOCK();
    if (got_ip) weather_refresh();
}

static void rejoin_cb(void *arg)
{
    LOCK();
    if (s_state == WIFI_APP_FAILED) {
        if (s_scanning) {
            schedule_rejoin();       // try again after the user's scan
        } else {
            ESP_LOGI(TAG, "auto-join retry");
            build_auto(NULL, NULL, NULL);
            begin();
        }
    }
    UNLOCK();
}

/* ------------------------------------------------------------------ API */

esp_err_t wifi_app_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    load_saved();

    setenv("TZ", WIFI_APP_TIMEZONE, 1);
    tzset();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta = esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event_handler, NULL));

    const esp_timer_create_args_t timer = { .callback = rejoin_cb, .name = "wifi_rejoin" };
    ESP_ERROR_CHECK(esp_timer_create(&timer, &s_rejoin));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    weather_start();

    LOCK();
    build_auto(NULL, NULL, NULL);
    begin();
    UNLOCK();
    return ESP_OK;
}

wifi_app_state_t wifi_app_state(void) { return s_state; }
const char *wifi_app_ssid(void)       { return s_ssid; }

esp_err_t wifi_app_start_ap(const char *ssid, const char *password)
{
    if (!s_ap) s_ap = esp_netif_create_default_wifi_ap();
    if (!s_ap) return ESP_ERR_NO_MEM;
    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.ap.ssid, ssid, sizeof(cfg.ap.ssid));
    strlcpy((char *)cfg.ap.password, password, sizeof(cfg.ap.password));
    cfg.ap.ssid_len = strlen(ssid);
    cfg.ap.channel = 1;
    cfg.ap.max_connection = 2;
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) return err;
    return esp_wifi_set_config(WIFI_IF_AP, &cfg);
}

esp_err_t wifi_app_scan_start(void)
{
    esp_err_t err = ESP_OK;
    LOCK();
    if (!s_scanning) {
        if (s_state == WIFI_APP_CONNECTING) {
            err = ESP_ERR_INVALID_STATE;     // the driver refuses to scan now
        } else {
            err = esp_wifi_scan_start(NULL, false);
            if (err == ESP_OK) s_scanning = true;
        }
    }
    UNLOCK();
    return err;
}

bool wifi_app_scanning(void) { return s_scanning; }

int wifi_app_scan_results(wifi_ap_t *out, int max)
{
    LOCK();
    int n = s_result_count < max ? s_result_count : max;
    if (n > 0) memcpy(out, s_results, (size_t)n * sizeof(*out));
    UNLOCK();
    return n;
}

int wifi_app_scan(wifi_ap_t *out, int max)
{
    if (wifi_app_scan_start() != ESP_OK) return 0;
    for (int i = 0; i < 100 && wifi_app_scanning(); i++) vTaskDelay(pdMS_TO_TICKS(50));
    return wifi_app_scan_results(out, max);
}

esp_err_t wifi_app_connect(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    LOCK();
    char pw[65] = "";
    if (pass) {
        snprintf(pw, sizeof(pw), "%s", pass);
    } else {
        int i = wifi_saved_find(&s_saved, ssid);
        if (i >= 0) snprintf(pw, sizeof(pw), "%s", s_saved.items[i].pass);
    }
    s_cand_count = 0;
    s_cand_idx = 0;
    add_candidate(ssid, pw, true, NULL);
    s_error = WIFI_APP_ERR_NONE;
    begin();
    UNLOCK();
    return ESP_OK;
}

esp_err_t wifi_app_forget(const char *ssid)
{
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    LOCK();
    bool removed = wifi_saved_remove(&s_saved, ssid);
    if (strcmp(ssid, WIFI_APP_DEFAULT_SSID) == 0 && !s_default_disabled) {
        s_default_disabled = true;
        removed = true;
    }
    if (removed) store_saved();

    bool current = (s_state == WIFI_APP_CONNECTED || s_state == WIFI_APP_CONNECTING) &&
                   strcmp(s_ssid, ssid) == 0;
    if (current) {
        build_auto(NULL, NULL, ssid);    // join another known network
        begin();
    } else if (s_state == WIFI_APP_CONNECTED) {
        char cur[33], pass[65];
        snprintf(cur, sizeof(cur), "%s", s_ssid);
        snprintf(pass, sizeof(pass), "%s", s_pass);
        build_auto(cur, pass, ssid);     // keep the fallback list in sync
    }
    UNLOCK();
    return removed || current ? ESP_OK : ESP_ERR_NOT_FOUND;
}

int wifi_app_saved_count(void)
{
    LOCK();
    int n = s_saved.count + (s_default_disabled || wifi_saved_find(&s_saved, WIFI_APP_DEFAULT_SSID) >= 0 ? 0 : 1);
    UNLOCK();
    return n;
}

// The built-in network is listed last while it is enabled.
bool wifi_app_saved_ssid(int index, char *ssid, int len)
{
    bool ok = false;
    LOCK();
    if (index >= 0 && index < s_saved.count) {
        snprintf(ssid, len, "%s", s_saved.items[index].ssid);
        ok = true;
    } else if (index == s_saved.count && !s_default_disabled &&
               wifi_saved_find(&s_saved, WIFI_APP_DEFAULT_SSID) < 0) {
        snprintf(ssid, len, "%s", WIFI_APP_DEFAULT_SSID);
        ok = true;
    }
    UNLOCK();
    return ok;
}

bool wifi_app_is_saved(const char *ssid)
{
    LOCK();
    bool saved = wifi_saved_find(&s_saved, ssid) >= 0 ||
                 (!s_default_disabled && ssid && strcmp(ssid, WIFI_APP_DEFAULT_SSID) == 0);
    UNLOCK();
    return saved;
}

bool wifi_app_link_info(wifi_app_link_t *out)
{
    if (s_state != WIFI_APP_CONNECTED) return false;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
    memset(out, 0, sizeof(*out));
    snprintf(out->ssid, sizeof(out->ssid), "%s", (const char *)ap.ssid);
    out->rssi = ap.rssi;
    out->channel = ap.primary;
    out->secured = ap.authmode != WIFI_AUTH_OPEN;
    esp_netif_ip_info_t ip;
    if (s_sta && esp_netif_get_ip_info(s_sta, &ip) == ESP_OK) {
        snprintf(out->ip, sizeof(out->ip), IPSTR, IP2STR(&ip.ip));
        snprintf(out->gateway, sizeof(out->gateway), IPSTR, IP2STR(&ip.gw));
        snprintf(out->netmask, sizeof(out->netmask), IPSTR, IP2STR(&ip.netmask));
    }
    return true;
}

wifi_app_error_t wifi_app_last_error(char *ssid, int len, unsigned *seq)
{
    LOCK();
    wifi_app_error_t err = s_error;
    if (ssid && len > 0) snprintf(ssid, len, "%s", s_error_ssid);
    if (seq) *seq = s_error_seq;
    UNLOCK();
    return err;
}

bool wifi_app_time_synced(void)
{
    return time(NULL) > 1700000000;   // after Nov 2023
}
