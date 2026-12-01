#ifndef WIFI_SAVED_H
#define WIFI_SAVED_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Known networks, most recently used first (like a phone's "saved networks").
#define WIFI_SAVED_MAX 5

typedef struct {
    char ssid[33];
    char pass[65];
} wifi_saved_entry_t;

typedef struct {
    int count;
    wifi_saved_entry_t items[WIFI_SAVED_MAX];
} wifi_saved_t;

// Index of ssid, or -1.
int wifi_saved_find(const wifi_saved_t *s, const char *ssid);
// Insert or update, then move to the front. The oldest entry drops out when full.
void wifi_saved_put(wifi_saved_t *s, const char *ssid, const char *pass);
// Returns true when something was removed.
bool wifi_saved_remove(wifi_saved_t *s, const char *ssid);
// Drops empty or duplicated entries (data loaded from flash).
void wifi_saved_sanitize(wifi_saved_t *s);

#ifdef __cplusplus
}
#endif

#endif // WIFI_SAVED_H
