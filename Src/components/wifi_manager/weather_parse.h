#ifndef WEATHER_PARSE_H
#define WEATHER_PARSE_H
#include "weather.h"
// Transactional: malformed/partial current data leaves the old sample intact.
bool weather_parse(const char *json, weather_t *out);
#endif
