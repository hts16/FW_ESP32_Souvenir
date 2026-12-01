#include "weather_parse.h"
#include "cJSON.h"
#include <math.h>
#include <string.h>

static const cJSON *field(const cJSON *o, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(o, key);
}
static bool number(const cJSON *v, double *out)
{
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble)) return false;
    *out = v->valuedouble;
    return true;
}
static const cJSON *day(const cJSON *daily, const char *key, int i)
{
    return cJSON_GetArrayItem(field(daily, key), i);
}
static time_t timestamp(const cJSON *item)
{
    double v;
    return number(item, &v) && v > 0 && v < 4102444800.0 ? (time_t)v : 0;
}

bool weather_parse(const char *json, weather_t *out)
{
    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    if (!root) return false;
    const cJSON *cur = field(root, "current");
    double t, feels, humidity, wind, direction, pressure, code;
    bool ok = number(field(cur,"temperature_2m"), &t) && t >= -100 && t <= 70 &&
        number(field(cur,"apparent_temperature"), &feels) && feels >= -150 && feels <= 100 &&
        number(field(cur,"relative_humidity_2m"), &humidity) && humidity >= 0 && humidity <= 100 &&
        number(field(cur,"wind_speed_10m"), &wind) && wind >= 0 && wind <= 500 &&
        number(field(cur,"wind_direction_10m"), &direction) && direction >= 0 && direction <= 360 &&
        number(field(cur,"surface_pressure"), &pressure) && pressure > 0 && pressure < 1200 &&
        number(field(cur,"weather_code"), &code) && code >= 0 && code <= 99;
    if (ok) {
        weather_t next = *out;
        next.temp_c=t; next.feels_c=feels; next.humidity=(int)humidity;
        next.wind_kmh=wind; next.wind_deg=direction; next.pressure_hpa=pressure; next.code=(int)code;
        const cJSON *daily = field(root, "daily");
        memset(next.forecast, 0, sizeof(next.forecast));
        for (int i=0; i<WEATHER_FORECAST_DAYS; ++i) {
            weather_day_t *d = &next.forecast[i];
            double lo, hi, c;
            d->date = timestamp(day(daily,"time",i+1));
            d->valid = d->date && number(day(daily,"temperature_2m_min",i+1),&lo) &&
                number(day(daily,"temperature_2m_max",i+1),&hi) &&
                number(day(daily,"weather_code",i+1),&c) &&
                lo >= -100 && hi <= 70 && lo <= hi && c >= 0 && c <= 99;
            if (d->valid) { d->low_c=lo; d->high_c=hi; d->code=(int)c; }
        }
        next.sunrise=timestamp(day(daily,"sunrise",0));
        next.sunset=timestamp(day(daily,"sunset",0));
        next.moonrise=timestamp(day(daily,"moonrise",0));
        next.moonset=timestamp(day(daily,"moonset",0));
        double phase;
        next.moon_valid=number(day(daily,"moon_phase",0),&phase) && phase>=0 && phase<=1;
        next.moon_phase=next.moon_valid ? phase : 0;
        *out=next;
    }
    cJSON_Delete(root);
    return ok;
}
