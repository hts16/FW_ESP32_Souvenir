#ifndef WEATHER_H
#define WEATHER_H

#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

// Location for the forecast (Open-Meteo, no API key needed).
#define WEATHER_CITY  "Ho Chi Minh City"
#define WEATHER_LAT   "10.82"
#define WEATHER_LON   "106.63"

#define WEATHER_FORECAST_DAYS 4
// POSIX timestamps from Open-Meteo (UTC); format with localtime_r in the UI.
typedef struct {
    bool valid;
    time_t date;
    float low_c, high_c;
    int code;
} weather_day_t;

typedef struct {
    bool valid;         // at least one successful fetch
    bool error;         // last fetch failed
    bool fetching;
    float temp_c;
    float feels_c;
    int humidity;       // %
    float wind_kmh;
    float pressure_hpa;
    float wind_deg;
    weather_day_t forecast[WEATHER_FORECAST_DAYS];
    time_t sunrise, sunset, moonrise, moonset;
    bool moon_valid;
    float moon_phase;   // 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter
    int code;           // WMO weather code
    time_t updated;     // 0 until the clock is synced
    unsigned seq;       // increments on every state change
} weather_t;

// Creates the background task (called by wifi_app_init).
void weather_start(void);
// Fetch now (ignored while offline); also refreshed every 10 minutes.
void weather_refresh(void);
void weather_get(weather_t *out);

#ifdef __cplusplus
}
#endif

#endif // WEATHER_H
