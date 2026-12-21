/* PrismOS - weather core (pure logic).
 *
 * 110-app program batch 55 (104/110). Parses the
 * Open-Meteo forecast JSON (current conditions plus a
 * 3-day daily forecast) with fixed-point integers only,
 * maps WMO weather codes to text, and builds the fetch
 * URL from latitude/longitude. No API key is needed for
 * that service; the guest shows the source and the time
 * of the last successful fetch.
 */
#ifndef PRISM_WEATHERCORE_H
#define PRISM_WEATHERCORE_H

#include <stddef.h>
#include <stdint.h>

#define WEATHER_DAYS 3
#define WEATHER_PLACES 6

typedef struct {
    const char *name_en;
    const char *name_ja;
    int lat10000; /* latitude x10000 */
    int lon10000; /* longitude x10000 */
} weather_place;

typedef struct {
    int valid;
    int temp10;     /* current temperature x10 degC */
    int humidity;   /* percent, -1 = absent */
    int wind10;     /* wind speed x10 km/h, -1 = absent */
    int code;       /* WMO weather code, -1 = absent */
    int day_max10[WEATHER_DAYS];
    int day_min10[WEATHER_DAYS];
    int day_code[WEATHER_DAYS];
    int days;       /* daily entries parsed */
} weather_report;

const weather_place *weather_place_at(int index);
/* Parse Open-Meteo JSON. Returns 0 when current
 * temperature was found. */
int weather_parse(const char *json, size_t len,
                  weather_report *out);
/* WMO code to short text (English / Japanese). */
const char *weather_code_text(int code, int ja);
/* Build the Open-Meteo URL for a location.
 * Returns length or -1. */
int weather_build_url(int lat10000, int lon10000,
                      char *buf, size_t cap);
/* Parse "35.68" / "-0.13" into x10000. 0 on success. */
int weather_parse_coord(const char *s, int *out10000);

#endif
