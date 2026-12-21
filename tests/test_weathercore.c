/* weathercore の単体テスト */
#include <stdio.h>
#include <string.h>
#include "weathercore.h"

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

static const char *JSON =
    "{\"latitude\":35.68,\"longitude\":139.69,"
    "\"current_units\":{\"temperature_2m\":\"degC\"},"
    "\"current\":{\"time\":\"2026-12-20T12:00\","
    "\"temperature_2m\":8.4,\"relative_humidity_2m\":55,"
    "\"weather_code\":2,\"wind_speed_10m\":12.3},"
    "\"daily\":{\"time\":[\"2026-12-20\",\"2026-12-21\","
    "\"2026-12-22\"],\"weather_code\":[2,61,0],"
    "\"temperature_2m_max\":[11.2,9.8,13.0],"
    "\"temperature_2m_min\":[3.1,5.4,2.9]}}";

int main(void) {
    weather_report r;
    CHECK(weather_parse(JSON, strlen(JSON), &r) == 0);
    CHECK(r.valid == 1);
    CHECK(r.temp10 == 84);
    CHECK(r.humidity == 55);
    CHECK(r.wind10 == 123);
    CHECK(r.code == 2);
    CHECK(r.days == 3);
    CHECK(r.day_max10[0] == 112);
    CHECK(r.day_max10[1] == 98);
    CHECK(r.day_min10[2] == 29);
    CHECK(r.day_code[0] == 2);
    CHECK(r.day_code[1] == 61);
    CHECK(r.day_code[2] == 0);

    /* 負の気温と四捨五入。 */
    const char *cold =
        "{\"current\":{\"temperature_2m\":-3.25,"
        "\"weather_code\":71}}";
    CHECK(weather_parse(cold, strlen(cold), &r) == 0);
    CHECK(r.temp10 == -33);
    CHECK(r.code == 71);
    CHECK(r.humidity == -1);
    CHECK(r.days == 0);

    CHECK(weather_parse("{}", 2, &r) == -1);
    CHECK(weather_parse(NULL, 0, &r) == -1);

    CHECK(strcmp(weather_code_text(0, 0), "Clear sky") == 0);
    CHECK(strcmp(weather_code_text(61, 0), "Rain") == 0);
    CHECK(strcmp(weather_code_text(95, 1), "雷雨") == 0);
    CHECK(strcmp(weather_code_text(1234, 0), "Unknown") == 0);

    const weather_place *tokyo = weather_place_at(0);
    CHECK(tokyo != NULL && tokyo->lat10000 == 356800);
    CHECK(weather_place_at(WEATHER_PLACES) == NULL);
    CHECK(weather_place_at(-1) == NULL);

    char url[512];
    int n = weather_build_url(356800, 1396900, url,
                              sizeof(url));
    CHECK(n > 0);
    CHECK(strstr(url, "latitude=35.6800") != NULL);
    CHECK(strstr(url, "longitude=139.6900") != NULL);
    CHECK(strstr(url, "api.open-meteo.com") != NULL);
    CHECK(weather_build_url(515100, -1300, url,
                            sizeof(url)) > 0);
    CHECK(strstr(url, "longitude=-0.1300") != NULL);
    CHECK(weather_build_url(9999999, 0, url,
                            sizeof(url)) == -1);

    int coord;
    CHECK(weather_parse_coord("35.68", &coord) == 0);
    CHECK(coord == 356800);
    CHECK(weather_parse_coord("-0.13", &coord) == 0);
    CHECK(coord == -1300);
    CHECK(weather_parse_coord("139", &coord) == 0);
    CHECK(coord == 1390000);
    CHECK(weather_parse_coord("abc", &coord) == -1);
    CHECK(weather_parse_coord("", &coord) == -1);

    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
