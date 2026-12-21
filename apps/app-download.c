/* PrismOS - ダウンロードマネージャー
 * (分離版、第43弾 59/110)
 * 委譲型ゲスト (GUI_DOWNLOAD = 90)。キュー・転送・
 * 保存はすべてシェル側で、ここでは URL と保存
 * ファイル名の入力と、一覧・進捗の表示だけを行う。
 * URL 解析とファイル名提案は kernel/apicore.c と
 * kernel/dlcore.c をシェル側と共有する。
 * 認証情報は扱わない (URL の user:pass@ は拒否)。 */
#include "guilib.h"

#include "../kernel/apicore.h"
#include "../kernel/apicore.c"
#include "../kernel/dlcore.h"
#include "../kernel/dlcore.c"

static gui_download_io dio;
static char url[API_URL_MAX];
static char name[DL_NAME_MAX + 1];
static int focus; /* 0=URL 1=ファイル名 2=一覧 */
static int selected;
static int confirm_overwrite;
static char local_status[160];

static void append(char *d, size_t cap, const char *s) {
    size_t p = g_strlen(d), i = 0;
    while (s[i] && p + 1 < cap) d[p++] = s[i++];
    d[p] = '\0';
}

static void call_op(uint32_t op) {
    char keep_url[API_URL_MAX];
    char keep_name[DL_NAME_MAX + 1];
    g_memset(keep_url, 0, sizeof(keep_url));
    g_memset(keep_name, 0, sizeof(keep_name));
    append(keep_url, sizeof(keep_url), url);
    append(keep_name, sizeof(keep_name), name);
    g_memset(&dio, 0, sizeof(dio));
    dio.op = op;
    dio.index = (uint32_t)selected;
    append(dio.url, sizeof(dio.url), keep_url);
    append(dio.name, sizeof(dio.name), keep_name);
    if (op == GUI_DOWNLOAD_ADD && confirm_overwrite == 2) {
        dio.overwrite = 1;
    }
    if (gui_download(&dio) != 0) {
        dio.result = GUI_DOWNLOAD_ERR;
        dio.text[0] = '\0';
        dio.status[0] = '\0';
        append(dio.status, sizeof(dio.status),
               L("Delegation failed.",
                 "委譲に失敗しました"));
        dio.active = -1;
    }
    if (selected >= (int)dio.count) {
        selected = dio.count > 0 ? (int)dio.count - 1 : 0;
    }
}

static void suggest_from_url(void) {
    api_url u;
    if (api_url_parse(url, &u) != API_OK) {
        local_status[0] = '\0';
        append(local_status, sizeof(local_status),
               L("Invalid URL (http/https only, no "
                 "user:pass@).",
                 "URLが正しくありません (http/httpsのみ、"
                 "user:pass@不可)"));
        return;
    }
    dl_suggest_name(u.path, name, sizeof(name));
    local_status[0] = '\0';
    focus = 1;
}

static void do_add(void) {
    call_op(GUI_DOWNLOAD_ADD);
    if (dio.result == GUI_DOWNLOAD_NEED_CONFIRM) {
        confirm_overwrite = 1;
        return;
    }
    confirm_overwrite = 0;
    if (dio.result == GUI_DOWNLOAD_OK) {
        focus = 2;
        if (dio.count > 0) {
            selected = (int)dio.count - 1;
        }
        url[0] = '\0';
        name[0] = '\0';
        /* すぐ転送を始める (以後は TICK ごとに進む)。 */
        call_op(GUI_DOWNLOAD_STEP);
    }
}

static void draw(void) {
    gui_theme_refresh();
    uint32_t bg = g_theme.window_bg;
    uint32_t fg = g_theme.text;
    uint32_t dim = g_theme.dim;
    uint32_t accent = g_theme.accent;
    int ch = (int)g_theme.cell_h;
    int sh = (int)g_theme.surf_h;
    gui_clear(bg);
    gui_text_small(8, 8,
                   L("Download Manager",
                     "ダウンロードマネージャー"),
                   fg, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + ch),
        L("HTTP/HTTPS downloads, one at a time, up to "
          "4MB each. No credentials are sent.",
          "HTTP/HTTPSダウンロード (1件ずつ、最大4MB)。"
          "認証情報は送信しません"),
        dim, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + 2 * ch),
        L("Pause keeps the partial data in memory; "
          "resume uses Range when the server allows "
          "it, otherwise it restarts.",
          "一時停止中は途中データをメモリに保持し、"
          "再開はRange対応時のみ続きから、不可なら"
          "最初から取り直します"),
        dim, (int32_t)bg);
    char line[600];
    line[0] = '\0';
    append(line, sizeof(line), focus == 0 ? "> " : "  ");
    append(line, sizeof(line), "URL: ");
    append(line, sizeof(line), url);
    if (focus == 0) append(line, sizeof(line), "_");
    gui_text_small(8, (uint32_t)(8 + 4 * ch), line,
                   focus == 0 ? accent : fg, (int32_t)bg);
    line[0] = '\0';
    append(line, sizeof(line), focus == 1 ? "> " : "  ");
    append(line, sizeof(line),
           L("Save as: ", "保存ファイル名: "));
    append(line, sizeof(line), name);
    if (focus == 1) append(line, sizeof(line), "_");
    gui_text_small(8, (uint32_t)(8 + 5 * ch), line,
                   focus == 1 ? accent : fg, (int32_t)bg);
    gui_text_small(
        8, (uint32_t)(8 + 7 * ch),
        L("Tab = switch field, Enter = next / add. "
          "In the list: Up/Down select, P pause, "
          "R resume/retry, C cancel, D remove, "
          "X clear finished, Esc = back.",
          "Tab = 欄の切替、Enter = 次へ/追加。"
          "一覧では上下で選択、P一時停止、R再開/再試行、"
          "C中止、D削除、X完了分を消去、Esc = 戻る"),
        dim, (int32_t)bg);
    int y = 8 + 9 * ch;
    if (dio.count == 0) {
        gui_text_small(
            8, (uint32_t)y,
            L("(queue is empty; finished and failed "
              "items stay here as history while the "
              "OS runs)",
              "(キューは空です。完了・失敗は起動中の"
              "履歴としてここに残ります)"),
            dim, (int32_t)bg);
        y += ch;
    }
    const char *p = dio.text;
    int item = -1;
    while (*p && y < sh - 3 * ch) {
        char row[256];
        int n = 0;
        while (*p && *p != '\n' && n < 255) {
            row[n++] = *p++;
        }
        row[n] = '\0';
        if (*p == '\n') p++;
        int is_item = row[0] == '#';
        if (is_item) item++;
        uint32_t color = fg;
        if (focus == 2 && item == selected) {
            color = accent;
        }
        char shown[260];
        shown[0] = '\0';
        append(shown, sizeof(shown),
               (is_item && focus == 2 &&
                item == selected)
                   ? "> "
                   : "  ");
        append(shown, sizeof(shown), row);
        gui_text_small(8, (uint32_t)y, shown, color,
                       (int32_t)bg);
        y += ch;
    }
    if (confirm_overwrite == 1) {
        gui_text_small(
            8, (uint32_t)(sh - 2 * ch),
            L("File exists. Overwrite it when the "
              "download completes? Y = yes, N = no",
              "既存ファイルがあります。完了時に上書き"
              "しますか? Y = はい、N = いいえ"),
            accent, (int32_t)bg);
    }
    gui_text_small(8, (uint32_t)(sh - ch),
                   local_status[0] != '\0' ? local_status
                                           : dio.status,
                   accent, (int32_t)bg);
}

static void edit_field(char *buf, size_t cap, int c) {
    size_t n = g_strlen(buf);
    if (c == 0x08 || c == 0x7F) {
        if (n > 0) buf[n - 1] = '\0';
    } else if (c >= 0x20 && c < 0x7F && n + 1 < cap) {
        buf[n] = (char)c;
        buf[n + 1] = '\0';
    }
}

void app_main(void) {
    gui_log("download: isolated app started");
    url[0] = '\0';
    name[0] = '\0';
    local_status[0] = '\0';
    focus = 0;
    selected = 0;
    confirm_overwrite = 0;
    call_op(GUI_DOWNLOAD_STATUS);
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("download: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                0x0000DEAD00000000ULL = 0x41;
        }
        if (ev.type == GUI_EV_TICK) {
            if (dio.active != -1) {
                call_op(GUI_DOWNLOAD_STEP);
            }
        }
        if (ev.type == GUI_EV_KEY) {
            int c = (int)ev.code;
            local_status[0] = '\0';
            if (confirm_overwrite == 1) {
                if (c == 'y' || c == 'Y') {
                    confirm_overwrite = 2;
                    do_add();
                } else if (c == 'n' || c == 'N') {
                    confirm_overwrite = 0;
                    call_op(GUI_DOWNLOAD_STATUS);
                }
            } else if (c == '\t') {
                focus = (focus + 1) % 3;
            } else if (focus == 0) {
                if (c == '\n' || c == '\r') {
                    suggest_from_url();
                } else {
                    edit_field(url, sizeof(url), c);
                }
            } else if (focus == 1) {
                if (c == '\n' || c == '\r') {
                    do_add();
                } else {
                    edit_field(name, sizeof(name), c);
                }
            } else {
                if (c == KEY_UP) {
                    if (selected > 0) selected--;
                } else if (c == KEY_DOWN) {
                    if (selected + 1 < (int)dio.count) {
                        selected++;
                    }
                } else if (c == 'p' || c == 'P') {
                    call_op(GUI_DOWNLOAD_PAUSE);
                } else if (c == 'r' || c == 'R' ||
                           c == '\n' || c == '\r') {
                    call_op(GUI_DOWNLOAD_RESUME);
                    if (dio.result == GUI_DOWNLOAD_OK) {
                        call_op(GUI_DOWNLOAD_STEP);
                    }
                } else if (c == 'c' || c == 'C') {
                    call_op(GUI_DOWNLOAD_CANCEL);
                } else if (c == 'd' || c == 'D') {
                    call_op(GUI_DOWNLOAD_REMOVE);
                } else if (c == 'x' || c == 'X') {
                    call_op(GUI_DOWNLOAD_CLEAR_DONE);
                }
            }
        }
        draw();
    }
}
