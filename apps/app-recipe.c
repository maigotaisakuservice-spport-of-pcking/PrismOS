/* PrismOS — レシピ管理 (分離ゲスト)
 *
 * 110 本プログラム第 55 弾 (103/110)。レシピ登録
 * (材料・手順・人数)、人数換算 (分量は分数のまま
 * 正確に比例計算)、題名と材料名の検索。recipes.txt
 * (TSV) に保存する。
 *
 * 操作: 上下=選択、+/-=表示人数、a=レシピ追加、
 * i=材料追加、s=検索、d=削除。入力中は Tab=項目移動、
 * Enter=保存、Esc=取消。分量は 2 / 1.5 / 3/4 の形。
 */
#include "guilib.h"
#include "imecommon.h"
#include "../kernel/recipecore.h"
#include "../kernel/recipecore.c"

static recipe_list list;
static int selected; /* list 内の番号 */
static int target;   /* 表示人数 */
static int mode;     /* 0 一覧 1 追加 2 材料 3 検索 */
static int field;
static char query[48];
static char f_title[48];
static char f_servings[8];
static char f_steps[160];
static char f_name[32];
static char f_qty[16];
static char f_unit[16];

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

static void save_list(void) {
    static char buf[16384];
    int n = recipe_serialize(&list, buf, sizeof(buf));
    if (n >= 0) {
        (void)gui_file_write("recipes.txt", buf, (size_t)n);
    }
}

static void load_list(void) {
    static char buf[16384];
    recipe_init(&list);
    long n = gui_file_read("recipes.txt", buf,
                           sizeof(buf) - 1);
    if (n > 0) {
        recipe_parse(&list, buf, (size_t)n);
    }
    if (list.count == 0) {
        int i = recipe_add(&list, "Curry Rice", 2,
                           "Fry onion and meat;"
                           "Add water and simmer;"
                           "Melt roux and serve");
        recipe_add_ing(&list, i, "Rice", 300, 1, "g");
        recipe_add_ing(&list, i, "Water", 3, 2, "cup");
        recipe_add_ing(&list, i, "Curry roux", 1, 2, "box");
        i = recipe_add(&list, "Miso Soup", 4,
                       "Boil dashi;Dissolve miso;Serve");
        recipe_add_ing(&list, i, "Miso", 4, 1, "tbsp");
        recipe_add_ing(&list, i, "Tofu", 1, 2, "pack");
        save_list();
    }
    selected = 0;
    target = list.count > 0 ? list.entries[0].servings : 2;
}

static int filtered(int *out) {
    return recipe_search(&list, query, out, RECIPE_MAX);
}

static void log_state(const char *what) {
    char b[384];
    b[0] = '\0';
    cat_str(b, sizeof(b), "recipe: ");
    cat_str(b, sizeof(b), what);
    cat_str(b, sizeof(b), " count ");
    cat_num(b, sizeof(b), list.count);
    int out[RECIPE_MAX];
    int hits = filtered(out);
    cat_str(b, sizeof(b), " hits ");
    cat_num(b, sizeof(b), hits);
    if (selected >= 0 && selected < list.count) {
        const recipe_entry *e = &list.entries[selected];
        cat_str(b, sizeof(b), " selected ");
        cat_str(b, sizeof(b), e->title);
        cat_str(b, sizeof(b), " servings ");
        cat_num(b, sizeof(b), e->servings);
        cat_str(b, sizeof(b), " target ");
        cat_num(b, sizeof(b), target);
        if (e->ing_count > 0) {
            int num, den;
            recipe_scale(&e->ings[0], e->servings, target,
                         &num, &den);
            cat_str(b, sizeof(b), " ing0 ");
            cat_str(b, sizeof(b), e->ings[0].name);
            cat_str(b, sizeof(b), " ");
            cat_num(b, sizeof(b), num);
            cat_str(b, sizeof(b), "/");
            cat_num(b, sizeof(b), den);
            cat_str(b, sizeof(b), " ");
            cat_str(b, sizeof(b), e->ings[0].unit);
            cat_str(b, sizeof(b), " x100 ");
            cat_num(b, sizeof(b),
                    recipe_scale_x100(&e->ings[0],
                                      e->servings, target));
        }
    }
    gui_log(b);
}

static void draw_fields(const char *const *labels, int n,
                        char *const *texts) {
    const gui_theme *th = &g_theme;
    int y = 80;
    for (int i = 0; i < n; i++) {
        char line[288];
        line[0] = '\0';
        cat_str(line, sizeof(line), i == field ? "> " : "  ");
        cat_str(line, sizeof(line), labels[i]);
        cat_str(line, sizeof(line), ": ");
        cat_str(line, sizeof(line), texts[i]);
        if (i == field) cat_str(line, sizeof(line), "_");
        gui_text_aa(24, (uint32_t)y, line,
                    i == field ? th->text : th->dim,
                    (int32_t)th->window_bg, 22);
        y += 36;
    }
    ime_draw_panel((int)th->surf_h - 2 * (int)th->cell_h - 8);
}

static void draw(void) {
    gui_theme_refresh();
    const gui_theme *th = &g_theme;
    gui_clear(th->window_bg);
    int cell_h = (int)th->cell_h;
    gui_text_small(12, 8, L("Recipe Manager", "レシピ管理"),
                   th->accent, (int32_t)th->window_bg);
    if (mode == 1) {
        const char *labels[3] = {
            L("Title", "題名"), L("Servings", "人数"),
            L("Steps (; separated)", "手順 (; 区切り)")};
        char *texts[3] = {f_title, f_servings, f_steps};
        draw_fields(labels, 3, texts);
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - cell_h - 4),
            L("Tab: field, Enter: save, Esc: cancel",
              "Tab=項目、Enter=保存、Esc=取消"),
            th->dim, (int32_t)th->window_bg);
        return;
    }
    if (mode == 2) {
        const char *labels[3] = {
            L("Ingredient", "材料"),
            L("Quantity (2, 1.5, 3/4)", "分量 (2, 1.5, 3/4)"),
            L("Unit", "単位")};
        char *texts[3] = {f_name, f_qty, f_unit};
        draw_fields(labels, 3, texts);
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - cell_h - 4),
            L("Tab: field, Enter: add ingredient, Esc: cancel",
              "Tab=項目、Enter=材料追加、Esc=取消"),
            th->dim, (int32_t)th->window_bg);
        return;
    }
    if (mode == 3) {
        const char *labels[1] = {L("Search", "検索")};
        char *texts[1] = {query};
        draw_fields(labels, 1, texts);
        gui_text_small(
            12, (uint32_t)((int)th->surf_h - cell_h - 4),
            L("Enter: search title/ingredients, Esc: clear",
              "Enter=題名・材料を検索、Esc=解除"),
            th->dim, (int32_t)th->window_bg);
        return;
    }
    char head[224];
    head[0] = '\0';
    if (query[0] != '\0') {
        cat_str(head, sizeof(head), L("Search: ", "検索: "));
        cat_str(head, sizeof(head), query);
    } else {
        cat_str(head, sizeof(head),
                L("Quantities scale exactly as fractions.",
                  "分量は分数のまま正確に換算します。"));
    }
    gui_text_small(12, 36, head, th->dim,
                   (int32_t)th->window_bg);
    int out[RECIPE_MAX];
    int hits = filtered(out);
    int y = 36 + cell_h + 8;
    for (int i = 0; i < hits && i < 8; i++) {
        const recipe_entry *e = &list.entries[out[i]];
        int sel = out[i] == selected;
        if (sel) {
            gui_fill_round(8, (uint32_t)(y - 2), 764,
                           (uint32_t)(cell_h + 6), 5, th->card);
        }
        char line[224];
        line[0] = '\0';
        cat_str(line, sizeof(line), e->title);
        cat_str(line, sizeof(line), "  (");
        cat_num(line, sizeof(line), e->servings);
        cat_str(line, sizeof(line),
                L(" servings, ", " 人分、"));
        cat_num(line, sizeof(line), e->ing_count);
        cat_str(line, sizeof(line),
                L(" ingredients)", " 材料)"));
        gui_text_small(16, (uint32_t)y, line,
                       sel ? th->text : th->dim,
                       sel ? (int32_t)th->card
                           : (int32_t)th->window_bg);
        y += cell_h + 8;
    }
    if (hits == 0) {
        gui_text_small(16, (uint32_t)y,
                       L("No matching recipe.",
                         "一致するレシピがありません。"),
                       th->dim, (int32_t)th->window_bg);
        y += cell_h + 8;
    }
    y += 8;
    if (selected >= 0 && selected < list.count) {
        const recipe_entry *e = &list.entries[selected];
        char line[288];
        line[0] = '\0';
        cat_str(line, sizeof(line), e->title);
        cat_str(line, sizeof(line), L(" for ", " "));
        cat_num(line, sizeof(line), target);
        cat_str(line, sizeof(line),
                L(" servings (base ", " 人分 (基本 "));
        cat_num(line, sizeof(line), e->servings);
        cat_str(line, sizeof(line), ")");
        gui_text_small(12, (uint32_t)y, line, th->text,
                       (int32_t)th->window_bg);
        y += cell_h + 6;
        for (int k = 0; k < e->ing_count &&
                        y < (int)th->surf_h - 4 * cell_h;
             k++) {
            int num, den;
            recipe_scale(&e->ings[k], e->servings, target,
                         &num, &den);
            line[0] = '\0';
            cat_str(line, sizeof(line), "  ");
            cat_str(line, sizeof(line), e->ings[k].name);
            cat_str(line, sizeof(line), ": ");
            cat_num(line, sizeof(line), num);
            if (den != 1) {
                cat_str(line, sizeof(line), "/");
                cat_num(line, sizeof(line), den);
            }
            cat_str(line, sizeof(line), " ");
            cat_str(line, sizeof(line), e->ings[k].unit);
            gui_text_small(16, (uint32_t)y, line, th->dim,
                           (int32_t)th->window_bg);
            y += cell_h + 4;
        }
        /* 手順を ; で分けて表示する。 */
        const char *p = e->steps;
        int step_no = 1;
        while (*p != '\0' &&
               y < (int)th->surf_h - 2 * cell_h) {
            char step[160];
            size_t n = 0;
            while (p[n] != '\0' && p[n] != ';' &&
                   n + 1 < sizeof(step)) {
                step[n] = p[n];
                n++;
            }
            step[n] = '\0';
            line[0] = '\0';
            cat_num(line, sizeof(line), step_no++);
            cat_str(line, sizeof(line), ". ");
            cat_str(line, sizeof(line), step);
            gui_text_small(16, (uint32_t)y, line, th->dim,
                           (int32_t)th->window_bg);
            y += cell_h + 4;
            p += n;
            if (*p == ';') p++;
        }
    }
    gui_text_small(
        12, (uint32_t)((int)th->surf_h - cell_h - 4),
        L("Up/Down select, +/- servings, a add, i ingredient, s search, d delete",
          "上下=選択、+/-=人数、a=追加、i=材料、s=検索、d=削除"),
        th->dim, (int32_t)th->window_bg);
}

static int parse_int(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}

/* テキスト欄へのキー入力。IME 経由を優先する。 */
static void text_key(char *buf, size_t cap, int c) {
    if (c == '\b' || c == 0x7F) {
        ime_backspace(buf);
        return;
    }
    if (ime_feed_into(c, buf, cap)) return;
    if (c >= 0x20 && c < 0x7F) {
        char tmp[2] = {(char)c, '\0'};
        ime_append(buf, cap, tmp);
    }
}

static void on_key(int c) {
    if (mode == 1) {
        if (c == '\t') {
            field = (field + 1) % 3;
        } else if (c == '\r' || c == '\n') {
            int i = recipe_add(&list, f_title,
                               parse_int(f_servings), f_steps);
            if (i >= 0) {
                selected = i;
                target = list.entries[i].servings;
                save_list();
                log_state("added");
            } else {
                gui_log("recipe: add failed");
            }
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        } else if (field == 0) {
            text_key(f_title, sizeof(f_title), c);
        } else if (field == 1) {
            if (c >= '0' && c <= '9') {
                char tmp[2] = {(char)c, '\0'};
                ime_append(f_servings, sizeof(f_servings),
                           tmp);
            } else if (c == '\b' || c == 0x7F) {
                ime_backspace(f_servings);
            }
        } else {
            text_key(f_steps, sizeof(f_steps), c);
        }
        return;
    }
    if (mode == 2) {
        if (c == '\t') {
            field = (field + 1) % 3;
        } else if (c == '\r' || c == '\n') {
            int num, den;
            if (recipe_parse_qty(f_qty, &num, &den) == 0 &&
                recipe_add_ing(&list, selected, f_name, num,
                               den, f_unit) == 0) {
                save_list();
                log_state("ing-added");
            } else {
                gui_log("recipe: ingredient failed");
            }
            mode = 0;
        } else if (c == 0x1B) {
            mode = 0;
        } else if (field == 0) {
            text_key(f_name, sizeof(f_name), c);
        } else if (field == 1) {
            if ((c >= '0' && c <= '9') || c == '.' ||
                c == '/') {
                char tmp[2] = {(char)c, '\0'};
                ime_append(f_qty, sizeof(f_qty), tmp);
            } else if (c == '\b' || c == 0x7F) {
                ime_backspace(f_qty);
            }
        } else {
            text_key(f_unit, sizeof(f_unit), c);
        }
        return;
    }
    if (mode == 3) {
        if (c == '\r' || c == '\n') {
            int out[RECIPE_MAX];
            int hits = filtered(out);
            if (hits > 0) {
                selected = out[0];
                target = list.entries[selected].servings;
            }
            log_state("searched");
            mode = 0;
        } else if (c == 0x1B) {
            query[0] = '\0';
            mode = 0;
        } else {
            text_key(query, sizeof(query), c);
        }
        return;
    }
    int out[RECIPE_MAX];
    int hits = filtered(out);
    int pos = -1;
    for (int i = 0; i < hits; i++) {
        if (out[i] == selected) pos = i;
    }
    if (c == KEY_DOWN) {
        if (pos + 1 < hits) {
            selected = out[pos + 1];
            target = list.entries[selected].servings;
        }
        log_state("selected");
    } else if (c == KEY_UP) {
        if (pos > 0) {
            selected = out[pos - 1];
            target = list.entries[selected].servings;
        }
        log_state("selected");
    } else if (c == '+' || c == '=') {
        if (target < 64) target++;
        log_state("scaled");
    } else if (c == '-') {
        if (target > 1) target--;
        log_state("scaled");
    } else if (c == 'a' || c == 'A') {
        mode = 1;
        field = 0;
        f_title[0] = '\0';
        f_servings[0] = '\0';
        f_steps[0] = '\0';
        gui_log("recipe: add mode");
    } else if (c == 'i' || c == 'I') {
        if (selected >= 0 && selected < list.count) {
            mode = 2;
            field = 0;
            f_name[0] = '\0';
            f_qty[0] = '\0';
            f_unit[0] = '\0';
            gui_log("recipe: ingredient mode");
        }
    } else if (c == 's' || c == 'S') {
        mode = 3;
        field = 0;
        query[0] = '\0';
        gui_log("recipe: search mode");
    } else if (c == 'd' || c == 'D') {
        if (recipe_remove(&list, selected) == 0) {
            if (selected >= list.count) {
                selected = list.count - 1;
            }
            if (selected >= 0) {
                target = list.entries[selected].servings;
            }
            save_list();
            log_state("deleted");
        }
    }
}

void app_main(void) {
    gui_log("recipe: isolated app started");
    mode = 0;
    query[0] = '\0';
    load_list();
    log_state("ready");
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_TICK) {
            continue;
        }
        if (ev.type == GUI_EV_CRASH) {
            gui_log("recipe: faulting now (on purpose)");
            volatile uint8_t *bad = (volatile uint8_t *)0;
            *bad = 1;
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        draw();
    }
}
