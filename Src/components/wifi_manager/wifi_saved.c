#include "wifi_saved.h"
#include <string.h>
#include <stdio.h>

int wifi_saved_find(const wifi_saved_t *s, const char *ssid)
{
    if (!ssid || !ssid[0]) return -1;
    for (int i = 0; i < s->count; i++) {
        if (strcmp(s->items[i].ssid, ssid) == 0) return i;
    }
    return -1;
}

void wifi_saved_put(wifi_saved_t *s, const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return;
    wifi_saved_entry_t e;
    memset(&e, 0, sizeof(e));
    snprintf(e.ssid, sizeof(e.ssid), "%s", ssid);
    snprintf(e.pass, sizeof(e.pass), "%s", pass ? pass : "");

    int i = wifi_saved_find(s, e.ssid);
    if (i < 0) i = s->count < WIFI_SAVED_MAX ? s->count++ : WIFI_SAVED_MAX - 1;
    memmove(&s->items[1], &s->items[0], (size_t)i * sizeof(s->items[0]));
    s->items[0] = e;
}

bool wifi_saved_remove(wifi_saved_t *s, const char *ssid)
{
    int i = wifi_saved_find(s, ssid);
    if (i < 0) return false;
    memmove(&s->items[i], &s->items[i + 1], (size_t)(s->count - i - 1) * sizeof(s->items[0]));
    s->count--;
    memset(&s->items[s->count], 0, sizeof(s->items[0]));
    return true;
}

void wifi_saved_sanitize(wifi_saved_t *s)
{
    if (s->count < 0) s->count = 0;
    if (s->count > WIFI_SAVED_MAX) s->count = WIFI_SAVED_MAX;
    int out = 0;
    for (int i = 0; i < s->count; i++) {
        wifi_saved_entry_t e = s->items[i];
        e.ssid[sizeof(e.ssid) - 1] = 0;
        e.pass[sizeof(e.pass) - 1] = 0;
        if (!e.ssid[0]) continue;
        bool dup = false;
        for (int j = 0; j < out; j++) {
            if (strcmp(s->items[j].ssid, e.ssid) == 0) { dup = true; break; }
        }
        if (!dup) s->items[out++] = e;
    }
    for (int i = out; i < WIFI_SAVED_MAX; i++) memset(&s->items[i], 0, sizeof(s->items[i]));
    s->count = out;
}
