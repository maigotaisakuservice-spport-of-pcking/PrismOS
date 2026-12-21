/* PrismOS — 天気 (分離ゲスト)
 *
 * 110 本プログラム第 55 弾 (104/110)。Open-Meteo
 * (キー不要) から現在の天気と3日予報を取得する。
 * 取得はダウンロード委譲 (シェル側、TLS ピン留め) で
 * 行い、取得元と最終取得時刻を画面に明記する。
 * 取得できないときはその旨を表示し、古い値を新しい
 * ものとして見せない (キャッシュは取得時刻付き)。
 *
 * 操作: 左右=地点、f=取得、c=緯度経度入力、
 * u=取得URL上書き (空=既定)。設定は weather.txt、
 * 取得結果は weather.json に保存する。
 */
#include "guilib.h"
#include "../kernel/weathercore.h"
#include "../kernel/weathercore.c"

static int place_idx;
static int lat10000, lon10000;
static char url_override[256];
static char updated[32]; /* 最終取得時刻の表示 */
static weather_report report;
static int pending;
static int mode; /* 0 表示 1 座標 2 URL */
static int field;
static char f_lat[16], f_lon[16], f_url[256];
static const char *status_en;
static const char *status_ja;
static gui_download_io dio;

static void cat_str(char *b, size_t cap, const char *s) {
    size_t p = g_strlen(b);
    while (*s != '\0' && p + 1 < cap) b[p++] = *s++;
    b[p] = '\0';
}
static void cat_num(char *b, size_t cap, int v) {
    size_t p = g_strlen(b);
    if (v < 0 && p + 13 < cap) {
        b[p++] = '-';
        b[p] = '\0';
        v = -v;
    }
    if (p + 12 < cap) {
        char *e = g_append_u32(b + p, (uint32_t)v);
        *e = '\0';
    }
}
static void cat_x10(char *b, size_t cap, int v) {
    if (v < 0) {
        cat_str(b, cap, "-");
        v = -v;
    }
    cat_num(b, cap, v / 10);
    cat_str(b, cap, ".");
    cat_num(b, cap, v % 10);
}
static void cat_coord(char *b, size_t cap, int v10000) {
    int v = v10000;
    if (v < 0) {
        cat_str(b, cap, "-");
        v = -v;
    }
    cat_num(b, cap, v / 10000);
    cat_str(b, cap, ".");
    int frac = v % 10000;
    char tmp[8];
    tmp[0] = (char)('0' + frac / 1000);
    tmp[1] = (char)('0' + (frac / 100) % 10);
    tmp[2] = '\0';
    cat_str(b, cap, tmp);
}

static void set_status(const char *en, const char *ja) {
    status_en = en;
    status_ja = ja;
}

static void save_settings(void) {
    char buf[640];
    buf[0] = '\0';
    cat_num(buf, sizeof(buf), place_idx);
    cat_str(buf, sizeof(buf), "\t");
    cat_num(buf, sizeof(buf), lat10000);
    cat_str(buf, sizeof(buf), "\t");
    cat_num(buf, sizeof(buf), lon10000);
    cat_str(buf, sizeof(buf), "\t");
    cat_str(buf, sizeof(buf), updated);
    cat_str(buf, sizeof(buf), "\t");
    cat_str(buf, sizeof(buf), url_override);
    cat_str(buf, sizeof(buf), "\n");
    (void)gui_file_write("weather.txt", buf, g_strlen(buf));
}

static int parse_int_at(const char *s, size_t len) {
    int sign = 1;
    size_t i = 0;
    if (i < len && s[i] == '-') {
        sign = -1;
        i++;
    }
    int v = 0;
    for (; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
        v = v * 10 + (s[i] - '0');
    }
    return sign * v;
}

static void load_settings(void) {
    place_idx = 0;
    const weather_place *p = weather_place_at(0);
    lat10000 = p->lat10000;
    lon10000 = p->lon10000;
    url_override[0] = '\0';
    updated[0] = '\0';
    report.valid = 0;
    static char buf[640];
    long n = gui_file_read("weather.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        const char *f[5];
        size_t fl[5];
        int nf = 0;
        size_t start = 0;
        for (size_t i = 0; i <= (size_t)n && nf < 5; i++) {
            if (i == (size_t)n || buf[i] == '\t' ||
                buf[i] == '\n') {
                f[nf] = buf + start;
                fl[nf] = i - start;
                nf++;
                start = i + 1;
                if (i < (size_t)n && buf[i] == '\n') break;
            }
        }
        if (nf >= 3) {
            place_idx = parse_int_at(f[0], fl[0]);
            lat10000 = parse_int_at(f[1], fl[1]);
            lon10000 = parse_int_at(f[2], fl[2]);
            if (place_idx < 0 ||
                place_idx >= WEATHER_PLACES) {
                place_idx = 0;
            }
        }
        if (nf >= 4) {
            size_t m = fl[3] < sizeof(updated) - 1
                           ? fl[3] : sizeof(updated) - 1;
            for (size_t i = 0; i < m; i++) updated[i] = f[3][i];
            updated[m] = '\0';
        }
        if (nf >= 5) {
            size_t m = fl[4] < sizeof(url_override) - 1
                           ? fl[4]
                           : sizeof(url_override) - 1;
            for (size_t i = 0; i < m; i++) {
                url_override[i] = f[4][i];
            }
            url_override[m] = '\0';
        }
    }
    /* 前回の取得結果があれば取得時刻付きで表示する。 */
    static char json[8192];
    long jn = gui_file_read("weather.json", json,
                            sizeof(json) - 1);
    if (jn > 0 &&
        weather_parse(json, (size_t)jn, &report) == 0) {
        set_status("Showing the last fetched data.",
                   "前回取得したデータを表示しています。");
    } else {
        report.valid = 0;
        set_status("Press f to fetch the weather.",
                   "f で天気を取得します。");
    }
}

static void log_state(const char *what) {
    const weather_place *p = weather_place_at(place_idx);
    char b[320];
    b[0] = '\0';
    cat_str(b, sizeof(b), "weather: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " place ");
    cat_str(b, sizeof(b), p ? p->name_en : "?");
    cat_str(b, sizeof(b), " lat ");
    cat_num(b, sizeof(b), lat10000);
    cat_str(b, sizeof(b), " lon ");
    cat_num(b, sizeof(b), lon10000);
    cat_str(b, sizeof(b), " valid ");
    cat_num(b, sizeof(b), report.valid);
    if (report.valid) {
        cat_str(b, sizeof(b), " temp10 ");
        cat_num(b, sizeof(b), report.temp10);
        cat_str(b, sizeof(b), " code ");
        cat_num(b, sizeof(b), report.code);
        cat_str(b, sizeof(b), " humidity ");
        cat_num(b, sizeof(b), report.humidity);
        cat_str(b, sizeof(b), " wind10 ");
        cat_num(b, sizeof(b), report.wind10);
        cat_str(b, sizeof(b), " days ");
        cat_num(b, sizeof(b), report.days);
        if (report.days > 0) {
            cat_str(b, sizeof(b), " max0 ");
            cat_num(b, sizeof(b), report.day_max10[0]);
            cat_str(b, sizeof(b), " min0 ");
            cat_num(b, sizeof(b), report.day_min10[0]);
            cat_str(b, sizeof(b), " code0 ");
            cat_num(b, sizeof(b), report.day_code[0]);
        }
    }
    gui_log(b);
}

static void stamp_now(void) {
    gui_time t;
    gui_now(&t);
    updated[0] = '\0';
    cat_num(updated, sizeof(updated), (int)t.year);
    cat_str(updated, sizeof(updated), "-");
    if (t.month < 10) cat_str(updated, sizeof(updated), "0");
    cat_num(updated, sizeof(updated), (int)t.month);
    cat_str(updated, sizeof(updated), "-");
    if (t.day < 10) cat_str(updated, sizeof(updated), "0");
    cat_num(updated, sizeof(updated), (int)t.day);
    cat_str(updated, sizeof(updated), " ");
    if (t.hour < 10) cat_str(updated, sizeof(updated), "0");
    cat_num(updated, sizeof(updated), (int)t.hour);
    cat_str(updated, sizeof(updated), ":");
    if (t.minute < 10) cat_str(updated, sizeof(updated), "0");
    cat_num(updated, sizeof(updated), (int)t.minute);
}

static void start_fetch(void) {
    char url[512];
    if (url_override[0] != '\0') {
        url[0] = '\0';
        cat_str(url, sizeof(url), url_override);
    } else if (weather_build_url(lat10000, lon10000, url,
                                 sizeof(url)) < 0) {
        set_status("Invalid location.",
                   "地点が正しくありません。");
        gui_log("weather: fetch failed bad location");
        return;
    }
    /* 古いキャッシュを消してから取得する。 */
    (void)gui_file_write("weather.json", "", 0);
    g_memset(&dio, 0, sizeof(dio));
    dio.op = GUI_DOWNLOAD_ADD;
    dio.overwrite = 1;
    cat_str(dio.url, sizeof(dio.url), url);
    cat_str(dio.name, sizeof(dio.name), "weather.json");
    if (gui_download(&dio) != 0 ||
        dio.result != GUI_DOWNLOAD_OK) {
        set_status("Fetch could not start (no network?).",
                   "取得を開始できませんでした (通信不可?)。");
        gui_log("weather: fetch failed to start");
        return;
    }
    pending = 1;
    g_memset(&dio, 0, sizeof(dio));
    dio.op = GUI_DOWNLOAD_STEP;
    (void)gui_download(&dio);
    set_status("Fetching...", "取得中です...");
    gui_log("weather: fetching");
}

static void check_pending(void) {
    if (!pending) return;
    g_memset(&dio, 0, sizeof(dio));
    dio.op = GUI_DOWNLOAD_STEP;
    if (gui_download(&dio) != 0) return;
    if (dio.active != -1) return;
    pending = 0;
    static char json[8192];
    long n = gui_file_read("weather.json", json,
                           sizeof(json) - 1);
    if (n > 0 &&
        weather_parse(json, (size_t)n, &report) == 0) {
        stamp_now();
        save_settings();
        set_status("Fetched just now.", "取得しました。");
        log_state("fetched");
    } else {
        report.valid = 0;
        set_status(
            "Fetch failed. Check the network connection.",
            "取得に失敗しました。通信環境を確認してください。");
        gui_log("weather: fetch failed");
        log_state("failed");
    }
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Weather", "天気"), th->accent,
                   (int32_t)th->window_bg);
    const weather_place *p = weather_place_at(place_idx);
    char line[384];
    line[0] = '\0';
    cat_str(line, sizeof(line), L(p->name_en, p->name_ja));
    cat_str(line, sizeof(line), "  (");
    cat_coord(line, sizeof(line), lat10000);
    cat_str(line, sizeof(line), ", ");
    cat_coord(line, sizeof(line), lon10000);
    cat_str(line, sizeof(line), ")");
    gui_text_aa(12, 36, line, th->text,
                (int32_t)th->window_bg, 26);
    line[0] = '\0';
    cat_str(line, sizeof(line),
            L("Source: Open-Meteo (api.open-meteo.com)",
              "取得元: Open-Meteo (api.open-meteo.com)"));
    if (url_override[0] != '\0') {
        cat_str(line, sizeof(line),
                L(" / custom URL", " / URL上書き中"));
    }
    gui_text_small(12, 76, line, th->dim,
                   (int32_t)th->window_bg);
    line[0] = '\0';
    if (updated[0] != '\0') {
        cat_str(line, sizeof(line),
                L("Last fetched: ", "最終取得: "));
        cat_str(line, sizeof(line), updated);
    } else {
        cat_str(line, sizeof(line),
                L("Not fetched yet.", "未取得です。"));
    }
    gui_text_small(12, 76 + cell_h + 4, line, th->dim,
                   (int32_t)th->window_bg);
    int y = 76 + 2 * (cell_h + 4) + 16;
    if (mode == 1) {
        const char *labels[2] = {L("Latitude", "緯度"),
                                 L("Longitude", "経度")};
        char *texts[2] = {f_lat, f_lon};
        for (int i = 0; i < 2; i++) {
            line[0] = '\0';
            cat_str(line, sizeof(line),
                    i == field ? "> " : "  ");
            cat_str(line, sizeof(line), labels[i]);
            cat_str(line, sizeof(line), ": ");
            cat_str(line, sizeof(line), texts[i]);
            if (i == field) cat_str(line, sizeof(line), "_");
            gui_text_aa(24, (uint32_t)y, line,
                        i == field ? th->text : th->dim,
                        (int32_t)th->window_bg, 22);
            y += 36;
        }
    } else if (mode == 2) {
        line[0] = '\0';
        cat_str(line, sizeof(line),
                L("Fetch URL (empty = default): ",
                  "取得URL (空=既定): "));
        cat_str(line, sizeof(line), f_url);
        cat_str(line, sizeof(line), "_");
        gui_text_small(12, (uint32_t)y, line, th->text,
                       (int32_t)th->window_bg);
    } else if (report.valid) {
        line[0] = '\0';
        cat_x10(line, sizeof(line), report.temp10);
        cat_str(line, sizeof(line), " degC  ");
        cat_str(line, sizeof(line),
                weather_code_text(report.code, LANG_JA));
        gui_text_aa(12, (uint32_t)y, line, th->text,
                    (int32_t)th->window_bg, 34);
        y += 48;
        line[0] = '\0';
        if (report.humidity >= 0) {
            cat_str(line, sizeof(line),
                    L("Humidity ", "湿度 "));
            cat_num(line, sizeof(line), report.humidity);
            cat_str(line, sizeof(line), "%  ");
        }
        if (report.wind10 >= 0) {
            cat_str(line, sizeof(line), L("Wind ", "風速 "));
            cat_x10(line, sizeof(line), report.wind10);
            cat_str(line, sizeof(line), " km/h");
        }
        gui_text_small(12, (uint32_t)y, line, th->dim,
                       (int32_t)th->window_bg);
        y += cell_h + 14;
        for (int i = 0; i < report.days; i++) {
            line[0] = '\0';
            cat_str(line, sizeof(line),
                    i == 0 ? L("Today     ", "今日  ")
                    : i == 1 ? L("Tomorrow  ", "明日  ")
                             : L("Day after ", "明後日"));
            cat_str(line, sizeof(line), " ");
            cat_x10(line, sizeof(line), report.day_min10[i]);
            cat_str(line, sizeof(line), " - ");
            cat_x10(line, sizeof(line), report.day_max10[i]);
            cat_str(line, sizeof(line), " degC  ");
            cat_str(line, sizeof(line),
                    weather_code_text(report.day_code[i],
                                      LANG_JA));
            gui_text_small(16, (uint32_t)y, line, th->text,
                           (int32_t)th->window_bg);
            y += cell_h + 8;
        }
    } else {
        gui_text_small(
            12, (uint32_t)y,
            L("No weather data. Press f to fetch.",
              "天気データがありません。f で取得します。"),
            th->dim, (int32_t)th->window_bg);
    }
    gui_text_small(12,
                   (uint32_t)((int)th->surf_h - 2 * cell_h - 8),
                   L(status_en, status_ja), th->dim,
                   (int32_t)th->window_bg);
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        mode == 0
            ? L("Left/Right place, f fetch, c coordinates, u URL",
                "左右=地点、f=取得、c=緯度経度、u=URL")
            : L("Tab: field, Enter: save, Esc: cancel",
                "Tab=項目、Enter=保存、Esc=取消"),
        th->dim, (int32_t)th->window_bg);
}

static void text_key(char *buf, size_t cap, int c,
                     int coord_only) {
    if (c == '\b' || c == 0x7F) {
        size_t n = g_strlen(buf);
        if (n > 0) buf[n - 1] = '\0';
        return;
    }
    int ok = coord_only
                 ? ((c >= '0' && c <= '9') || c == '.' ||
                    c == '-')
                 : (c >= 0x20 && c < 0x7F);
    if (ok) {
        size_t n = g_strlen(buf);
        if (n + 1 < cap) {
            buf[n] = (char)c;
            buf[n + 1] = '\0';
        }
    }
}

static void on_key(int c) {
    if (mode == 1) {
        if (c == '\t') {
            field = (field + 1) % 2;
        } else if (c == '\r' || c == '\n') {
            int la, lo;
            if (weather_parse_coord(f_lat, &la) == 0 &&
                weather_parse_coord(f_lon, &lo) == 0 &&
                la >= -900000 && la <= 900000 &&
                lo >= -1800000 && lo <= 1800000) {
                lat10000 = la;
                lon10000 = lo;
                save_settings();
                log_state("place-set");
            } else {
                gui_log("weather: bad coordinates");
            }
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        } else {
            text_key(field == 0 ? f_lat : f_lon,
                     field == 0 ? sizeof(f_lat)
                                : sizeof(f_lon),
                     c, 1);
        }
        return;
    }
    if (mode == 2) {
        if (c == '\r' || c == '\n') {
            url_override[0] = '\0';
            cat_str(url_override, sizeof(url_override), f_url);
            save_settings();
            gui_log("weather: url set");
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        } else {
            text_key(f_url, sizeof(f_url), c, 0);
        }
        return;
    }
    if (c == KEY_RIGHT || c == KEY_LEFT) {
        int d = c == KEY_RIGHT ? 1 : -1;
        place_idx = (place_idx + d + WEATHER_PLACES) %
                    WEATHER_PLACES;
        const weather_place *p = weather_place_at(place_idx);
        lat10000 = p->lat10000;
        lon10000 = p->lon10000;
        save_settings();
        log_state("place");
    } else if (c == 'f' || c == 'F') {
        start_fetch();
    } else if (c == 'c' || c == 'C') {
        mode = 1;
        field = 0;
        f_lat[0] = '\0';
        f_lon[0] = '\0';
        gui_log("weather: coordinate mode");
    } else if (c == 'u' || c == 'U') {
        mode = 2;
        f_url[0] = '\0';
        cat_str(f_url, sizeof(f_url), url_override);
        gui_log("weather: url mode");
    }
}

void app_main(void) {
    gui_log("weather: isolated app started");
    mode = 0;
    pending = 0;
    load_settings();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("weather: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_TICK) {
            check_pending();
            draw();
            continue;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
