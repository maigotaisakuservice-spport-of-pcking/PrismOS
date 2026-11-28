/* PrismOS — カレンダーアプリ (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_calendar とキー/クリック
 * 処理) と同じ月グリッド表示と操作を、自分のアドレス空間
 * で動くゲストとして実装し直したもの。日付計算は RTC の
 * 時刻を GUI_TIME で受け取り、ゲスト内で行う。
 */
#include "guilib.h"

static int offset;   /* 今月からの月ずれ */
static int sel_day;  /* 選択中の日 (0 = 未選択) */
static int nav_x[2];
static int grid_x, grid_y, pitch, rpitch, first, days;

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    uint32_t fg = th->text;
    uint32_t bg = th->window_bg;
    uint32_t acc = th->accent;
    int cell_h = (int)th->cell_h;
    int x0 = 8;
    int y0 = 8;
    int rows = (int)((th->surf_h - 16) / (uint32_t)cell_h);
    gui_clear(bg);
    gui_time t;
    gui_now(&t);
    if (t.year == 0) {
        gui_text_small((uint32_t)x0, (uint32_t)y0,
                       L("Calendar - (no clock)",
                         "カレンダー - (時計なし)"),
                       acc, (int32_t)bg);
        return;
    }
    int year = (int)t.year;
    int month = (int)t.month + offset;
    while (month < 1) {
        month += 12;
        year -= 1;
    }
    while (month > 12) {
        month -= 12;
        year += 1;
    }
    int is_current = offset == 0;
    char title[32];
    {
        char *p = title;
        const char *pre = L("Calendar - ", "カレンダー - ");
        while (*pre != '\0') {
            *p++ = *pre++;
        }
        p = g_append_u32(p, (uint32_t)year);
        *p++ = '-';
        p = g_append_2digit(p, (uint32_t)month);
        *p = '\0';
    }
    gui_text_small((uint32_t)x0, (uint32_t)y0, title, acc,
                   (int32_t)bg);
    /* 前月/次月ボタン。 */
    {
        uint32_t bw = 36;
        int by = y0 - 2;
        int bx2 = x0 + (int)th->surf_w - 16 - (int)bw;
        int bx1 = bx2 - (int)bw - 8;
        nav_x[0] = bx1;
        nav_x[1] = bx2;
        const char *sym[2] = {"<", ">"};
        int bxs[2] = {bx1, bx2};
        for (int i = 0; i < 2; i++) {
            uint32_t face =
                gui_hover(bxs[i], by, (int)bw, cell_h + 4)
                    ? th->hover
                    : th->title_bg;
            gui_fill_round((uint32_t)bxs[i], (uint32_t)by, bw,
                           (uint32_t)(cell_h + 4), 4, face);
            gui_stroke_round((uint32_t)bxs[i], (uint32_t)by, bw,
                             (uint32_t)(cell_h + 4), 4, th->border);
            uint32_t sw = gui_text_aa_w(sym[i], th->aa_body_px);
            gui_text_small(bxs[i] + (bw - sw) / 2,
                           (uint32_t)(by + 2), sym[i], fg,
                           (int32_t)face);
        }
    }
    pitch = (int)((th->surf_w - 16) / 7);
    if (pitch > 84) {
        pitch = 84;
    }
    if (pitch < 40) {
        pitch = 40;
    }
    rpitch = cell_h + 14;
    grid_x = x0;
    grid_y = y0 + 3 * cell_h;
    first = g_weekday(year, month, 1);
    days = g_days_in_month(year, month);
    static const char *const wd_en[7] = {"Su", "Mo", "Tu", "We",
                                         "Th", "Fr", "Sa"};
    static const char *const wd_ja[7] = {"日", "月", "火", "水",
                                         "木", "金", "土"};
    for (int i = 0; i < 7; i++) {
        int cx = x0 + i * pitch;
        const char *s = LANG_JA ? wd_ja[i] : wd_en[i];
        uint32_t sw = gui_text_aa_w(s, th->aa_body_px);
        gui_text_small((uint32_t)(cx + (pitch - (int)sw) / 2),
                       (uint32_t)(y0 + 3 * cell_h), s,
                       i == 0 ? 0xD43A2F : i == 6 ? acc : th->dim,
                       (int32_t)bg);
    }
    if (sel_day < 1 || sel_day > days) {
        sel_day = is_current ? (int)t.day : 1;
    }
    for (int d = 1; d <= days; d++) {
        int idx = first + d - 1;
        int r = idx / 7;
        int c = idx % 7;
        int cx = x0 + c * pitch;
        int cy = y0 + 4 * cell_h + r * rpitch;
        char cell[4];
        cell[0] = (char)('0' + (d / 10) % 10);
        cell[1] = (char)('0' + d % 10);
        cell[2] = '\0';
        uint32_t cw = gui_text_aa_w(cell, th->aa_body_px);
        uint32_t cell_face = bg;
        if (d == sel_day) {
            gui_fill((uint32_t)(cx + 2), (uint32_t)(cy - 2),
                     (uint32_t)(pitch - 4), (uint32_t)(rpitch - 4),
                     th->title_bg);
            cell_face = th->title_bg;
        } else if (gui_hover(cx + 2, cy - 2, pitch - 4,
                             rpitch - 4)) {
            gui_fill((uint32_t)(cx + 2), (uint32_t)(cy - 2),
                     (uint32_t)(pitch - 4), (uint32_t)(rpitch - 4),
                     th->hover);
            cell_face = th->hover;
        }
        gui_text_small((uint32_t)(cx + (pitch - (int)cw) / 2),
                       (uint32_t)cy, cell, fg, (int32_t)cell_face);
        if (is_current && d == (int)t.day) {
            gui_fill((uint32_t)(cx + 2), (uint32_t)(cy - 2),
                     (uint32_t)(pitch - 4), 2, acc);
            gui_fill((uint32_t)(cx + 2),
                     (uint32_t)(cy + rpitch - 6),
                     (uint32_t)(pitch - 4), 2, acc);
            gui_fill((uint32_t)(cx + 2), (uint32_t)(cy - 2), 2,
                     (uint32_t)(rpitch - 4), acc);
            gui_fill((uint32_t)(cx + pitch - 4), (uint32_t)(cy - 2),
                     2, (uint32_t)(rpitch - 4), acc);
        }
    }
    /* 選んだ日の詳細行。 */
    {
        char dl[48];
        char *p = dl;
        p = g_append_u32(p, (uint32_t)year);
        const char *ys = LANG_JA ? "年" : "-";
        while (*ys != '\0') {
            *p++ = *ys++;
        }
        p = g_append_2digit(p, (uint32_t)month);
        const char *ms = LANG_JA ? "月" : "-";
        while (*ms != '\0') {
            *p++ = *ms++;
        }
        p = g_append_2digit(p, (uint32_t)sel_day);
        if (LANG_JA) {
            const char *ds = "日";
            while (*ds != '\0') {
                *p++ = *ds++;
            }
        }
        *p++ = ' ';
        const char *wn = LANG_JA
                             ? wd_ja[g_weekday(year, month, sel_day)]
                             : wd_en[g_weekday(year, month, sel_day)];
        while (*wn != '\0') {
            *p++ = *wn++;
        }
        *p = '\0';
        gui_text_small((uint32_t)x0,
                       (uint32_t)(y0 + 4 * cell_h + 6 * rpitch + 6),
                       dl, acc, (int32_t)bg);
    }
    gui_text_small(
        (uint32_t)x0, (uint32_t)(y0 + (rows - 1) * cell_h),
        L("Left/Right = month, Esc = back to Terminal",
          "左右 = 月移動、Esc = ターミナルへ戻る"),
        th->dim, (int32_t)bg);
}

static void on_click(int x, int y) {
    gui_theme_refresh();
    int cell_h = (int)g_theme.cell_h;
    int nby = 8 - 2;
    if (y >= nby && y < nby + cell_h + 4) {
        for (int i = 0; i < 2; i++) {
            if (x >= nav_x[i] && x < nav_x[i] + 36) {
                offset += i == 0 ? -1 : 1;
                return;
            }
        }
    }
    int gx = x - grid_x;
    int gy = y - (grid_y + cell_h);
    if (gx >= 0 && gy >= 0 && pitch > 0) {
        int c = gx / pitch;
        int r = gy / rpitch;
        int d = r * 7 + c - first + 1;
        if (c < 7 && d >= 1 && d <= days) {
            sel_day = d;
        }
    }
}

void app_main(void) {
    gui_log("calendar: isolated app started");
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_KEY:
            if (ev.code == KEY_LEFT) {
                offset--;
            } else if (ev.code == KEY_RIGHT) {
                offset++;
            }
            break;
        case GUI_EV_CLICK:
            on_click(ev.x, ev.y);
            break;
        default:
            break;
        }
        draw();
    }
}
