#ifndef WIFI_APP_H
#define WIFI_APP_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Always tried after the saved networks (it is never written to NVS by itself).
#define WIFI_APP_DEFAULT_SSID  "HTS"
#define WIFI_APP_DEFAULT_PASS  "68686868"

// Local time zone for SNTP (POSIX TZ string, "ICT-7" = UTC+7, Vietnam).
#define WIFI_APP_TIMEZONE      "ICT-7"

// While offline, auto-join saved networks again after this delay.
#define WIFI_APP_REJOIN_MS     (60 * 1000)

typedef enum {
    WIFI_APP_IDLE,
    WIFI_APP_CONNECTING,
    WIFI_APP_CONNECTED,
    WIFI_APP_FAILED,        // gave up (network not found / wrong password)
} wifi_app_state_t;

// Why the last network chosen by the user could not be joined.
typedef enum {
    WIFI_APP_ERR_NONE,
    WIFI_APP_ERR_WRONG_PASSWORD,
    WIFI_APP_ERR_NOT_FOUND,
    WIFI_APP_ERR_OTHER,
} wifi_app_error_t;

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secured;
} wifi_ap_t;

// Details of the current connection (settings "info" page).
typedef struct {
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    bool secured;
    char ip[16];
    char gateway[16];
    char netmask[16];
} wifi_app_link_t;

// Starts WiFi (non blocking): saved networks (most recent first), then the
// default one. Also starts SNTP and the weather task once connected.
esp_err_t wifi_app_init(void);

// Enable the board's own access point (phone portal) alongside the station connection.
esp_err_t wifi_app_start_ap(const char *ssid, const char *password);

wifi_app_state_t wifi_app_state(void);
const char *wifi_app_ssid(void);   // network being used / last tried

// Non-blocking scan. Fails with ESP_ERR_INVALID_STATE while a connection
// attempt is in progress. Works while connected.
esp_err_t wifi_app_scan_start(void);
bool wifi_app_scanning(void);
// Copies the latest results (strongest first, no duplicates). Returns the count.
int wifi_app_scan_results(wifi_ap_t *out, int max);
// Blocking scan (~2 s) built on the functions above. Returns the count.
int wifi_app_scan(wifi_ap_t *out, int max);

// Connect to a network chosen by the user; saved to NVS once it works.
// pass == NULL uses the saved password of that network (or none).
esp_err_t wifi_app_connect(const char *ssid, const char *pass);
// Forget a saved network. When it is the current one, disconnect and join
// another known network.
esp_err_t wifi_app_forget(const char *ssid);

// Saved networks, most recent first.
int wifi_app_saved_count(void);
bool wifi_app_saved_ssid(int index, char *ssid, int len);
bool wifi_app_is_saved(const char *ssid);

// Valid only while connected.
bool wifi_app_link_info(wifi_app_link_t *out);

// Result of the last user-initiated connection. `seq` changes every time a
// new error is recorded (optional, may be NULL); ssid may be NULL.
wifi_app_error_t wifi_app_last_error(char *ssid, int len, unsigned *seq);

// True once SNTP has set the system clock.
bool wifi_app_time_synced(void);

#ifdef __cplusplus
}
#endif

#endif // WIFI_APP_H
