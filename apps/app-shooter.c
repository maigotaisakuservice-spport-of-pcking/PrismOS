/* PrismOS — シューティングゲーム (分離版)
 *
 * 内蔵版 (kernel/desktop.c の draw_shooter / SHOOTER のキー・
 * マウス処理) と同じ表示と操作を、自分のアドレス空間で動く
 * ゲストとして実装し直したもの。純粋ロジックは
 * kernel/shooter.c をカーネルとホストテストと共有のまま
 * ゲストにも組み込む。デバイスもファイルも使わない。
 *
 * 入力: キー (W/S = 移動、A/D = 回転、Space = 射撃、n =
 * 新しいゲーム)、マウス移動 (横方向で照準)、クリック
 * (射撃)。敵の AI は 1 秒ごとの TICK で進む (内蔵版が
 * RTC の秒変わりで進めるのと同じ)。
 *
 * 内蔵版との差: なし (描画は同じ寸法・同じ色・同じ文言。
 * 壁の列は内容座標で上端が負になる分を切り詰めるだけ)。
 */
#include "guilib.h"

#include "../kernel/shooter.h"
#include "../kernel/shooter.c"

/* 内蔵版の描画寸法 (kernel/desktop.c と同じ値)。 */
#define COL_STEP 4
#define MAX_COLS 260
#define HUD_H 34

#define rgb(v) ((uint32_t)(v))

static shooter_game game;
static int hitmark;
static int last_aim_x = -1;
static int last_tick_second = -1;

static int vw;
static int vh;

/* 内蔵版の shooter_shade と同じ (壁の陰影)。 */
static uint32_t shade(uint32_t v, int percent) {
    uint8_t r = (uint8_t)(((v >> 16) & 0xFF) * (uint32_t)percent / 100);
    uint8_t g = (uint8_t)(((v >> 8) & 0xFF) * (uint32_t)percent / 100);
    uint8_t b = (uint8_t)((v & 0xFF) * (uint32_t)percent / 100);
    return rgb(((uint32_t)r << 16) | ((uint32_t)g << 8) | b);
}

static void append_num(char *dst, int v) {
    char rev[12];
    int ri = 0;
    if (v == 0) {
        rev[ri++] = '0';
    } else {
        while (v > 0 && ri < 11) {
            rev[ri++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    while (ri > 0) {
        size_t n = g_strlen(dst);
        dst[n] = rev[--ri];
        dst[n + 1] = '\0';
    }
}

static void draw(void) {
    int view_h = vh > HUD_H ? vh - HUD_H : vh;
    int cols = vw / COL_STEP;
    if (cols > MAX_COLS) {
        cols = MAX_COLS;
    }
    static int32_t wall_dists[MAX_COLS];
    /* 天井と床。 */
    gui_fill(0, 0, (uint32_t)vw, (uint32_t)(view_h / 2), rgb(0x1A2038));
    gui_fill(0, (uint32_t)(view_h / 2), (uint32_t)vw,
             (uint32_t)(view_h - view_h / 2), rgb(0x2A2A30));
    int64_t mid = (int64_t)(view_h / 2);
    for (int c = 0; c < cols; c++) {
        int centre = c * COL_STEP + COL_STEP / 2;
        int offset = (centre - (vw / 2)) * SHOOTER_FOV_STEPS / vw;
        int side = 0;
        int32_t dist = shooter_ray(game.px, game.py,
                                   game.angle + offset, &side);
        if (dist < SHOOTER_FX_ONE / 8) {
            dist = SHOOTER_FX_ONE / 8;
        }
        wall_dists[c] = dist;
        int64_t line_h = ((int64_t)view_h << 16) / dist;
        if (line_h > (int64_t)(view_h * 2)) {
            line_h = (int64_t)(view_h * 2);
        }
        int64_t y0 = mid - line_h / 2;
        int64_t y1 = mid + line_h / 2;
        int cells = (int)(dist >> 16);
        int bright = cells < 4 ? 100 : (cells < 8 ? 60 : 35);
        uint32_t base = side == 0 ? 0xB0503C : 0x7A3828;
        /* 内容座標では上端が負になる分を切り詰める。 */
        if (y0 < 0) {
            y0 = 0;
        }
        if (y1 > view_h) {
            y1 = view_h;
        }
        if (y1 > y0) {
            gui_fill((uint32_t)(c * COL_STEP), (uint32_t)y0,
                     COL_STEP, (uint32_t)(y1 - y0),
                     shade(base, bright));
        }
    }
    /* 敵 (遠い順に描く)。 */
    int vis_idx[SHOOTER_MAX_ENEMIES];
    int32_t vis_sx[SHOOTER_MAX_ENEMIES];
    int32_t vis_dist[SHOOTER_MAX_ENEMIES];
    int vis_n = 0;
    for (int i = 0; i < game.enemy_count; i++) {
        shooter_enemy *e = &game.enemies[i];
        if (!e->alive) {
            continue;
        }
        int32_t sx = 0;
        int32_t ed = 0;
        if (!shooter_enemy_screen(&game, e, &sx, &ed)) {
            continue;
        }
        vis_idx[vis_n] = i;
        vis_sx[vis_n] = sx;
        vis_dist[vis_n] = ed;
        vis_n++;
    }
    for (int i = 0; i < vis_n; i++) {
        for (int j = i + 1; j < vis_n; j++) {
            if (vis_dist[j] > vis_dist[i]) {
                int ti = vis_idx[i];
                int32_t ts = vis_sx[i];
                int32_t td = vis_dist[i];
                vis_idx[i] = vis_idx[j];
                vis_sx[i] = vis_sx[j];
                vis_dist[i] = vis_dist[j];
                vis_idx[j] = ti;
                vis_sx[j] = ts;
                vis_dist[j] = td;
            }
        }
    }
    for (int k = 0; k < vis_n; k++) {
        int32_t sx = vis_sx[k];
        int32_t ed = vis_dist[k];
        (void)vis_idx[k];
        int64_t ex = (int64_t)(((int64_t)sx * (int64_t)vw) >> 16);
        int col = (int)(ex / COL_STEP);
        if (col < 0) {
            col = 0;
        }
        if (col >= cols) {
            col = cols - 1;
        }
        if (ed >= wall_dists[col]) {
            continue;
        }
        int64_t line_h = ((int64_t)view_h << 16) / ed;
        if (line_h > (int64_t)(view_h * 2)) {
            line_h = (int64_t)(view_h * 2);
        }
        int64_t sh = line_h * 9 / 10;
        int64_t sw = sh * 2 / 3;
        int64_t bottom = mid + line_h / 2;
        int64_t top = bottom - sh;
        if (top < 0) {
            top = 0;
        }
        if (bottom > view_h) {
            bottom = view_h;
        }
        if (bottom <= top || sw <= 0) {
            continue;
        }
        gui_fill((uint32_t)(ex - sw / 2), (uint32_t)(top + sh / 3),
                 (uint32_t)sw, (uint32_t)(sh * 2 / 3), rgb(0x8B1A1A));
        gui_fill((uint32_t)(ex - sw / 6), (uint32_t)top,
                 (uint32_t)(sw / 3), (uint32_t)(sh / 3), rgb(0xE8C39A));
    }
    /* 照準 (十字)。 */
    int64_t cx = (int64_t)(vw / 2);
    gui_line((int32_t)(cx - 8), (int32_t)mid, (int32_t)(cx + 8),
             (int32_t)mid, rgb(0xFFFFFF));
    gui_line((int32_t)cx, (int32_t)(mid - 8), (int32_t)cx,
             (int32_t)(mid + 8), rgb(0xFFFFFF));
    if (hitmark) {
        gui_line((int32_t)(cx - 10), (int32_t)(mid - 10),
                 (int32_t)(cx + 10), (int32_t)(mid + 10),
                 rgb(0xFF4040));
        gui_line((int32_t)(cx - 10), (int32_t)(mid + 10),
                 (int32_t)(cx + 10), (int32_t)(mid - 10),
                 rgb(0xFF4040));
        hitmark = 0;
    }
    /* HUD: スコア・体力・残りの敵。 */
    char hud[64];
    hud[0] = '\0';
    g_strcat(hud, g_theme.language ? "スコア: " : "Score: ");
    append_num(hud, game.score);
    g_strcat(hud, g_theme.language ? "  体力: " : "  Health: ");
    append_num(hud, game.health);
    g_strcat(hud, g_theme.language ? "  敵: " : "  Enemies: ");
    append_num(hud, shooter_enemies_left(&game));
    gui_fill(0, (uint32_t)view_h, (uint32_t)vw,
             (uint32_t)(vh - view_h), rgb(0x14161C));
    gui_fill(0, (uint32_t)view_h, (uint32_t)vw, 1, g_theme.accent);
    gui_text_small(10, (uint32_t)(view_h + 6), hud, g_theme.text,
                   (int32_t)rgb(0x14161C));
    if (game.phase == 2) {
        gui_text_small(8, (uint32_t)(8 + 2 * (int)g_theme.cell_h),
                       g_theme.language
                           ? "勝利! nで新しいゲーム"
                           : "You win! Press n for a new game.",
                       g_theme.accent, (int32_t)rgb(0x1A2038));
    } else if (game.phase == 3) {
        gui_text_small(8, (uint32_t)(8 + 2 * (int)g_theme.cell_h),
                       g_theme.language
                           ? "ゲームオーバー。nで再挑戦"
                           : "Game over. Press n to retry.",
                       g_theme.accent, (int32_t)rgb(0x1A2038));
    }
    {
        const char *help = g_theme.language
            ? "W/S = 移動、A/D = 回転、Space = 射撃"
            : "W/S = move, A/D = turn, Space = shoot";
        uint32_t w = gui_text_aa_w(help, g_theme.aa_body_px);
        int hx = vw - 10 - (int)w;
        if (hx < 0) {
            hx = 0;
        }
        gui_text_small((uint32_t)hx, (uint32_t)(view_h + 6), help,
                       g_theme.dim, (int32_t)rgb(0x14161C));
    }
}

static void log_num(const char *pre, int v, const char *post) {
    char buf[64];
    buf[0] = '\0';
    g_strcat(buf, pre);
    append_num(buf, v);
    g_strcat(buf, post);
    gui_log(buf);
}

static void fire(void) {
    if (game.phase != 1) {
        return;
    }
    int side = 0;
    int32_t wall = shooter_ray(game.px, game.py, game.angle, &side);
    int left_before = shooter_enemies_left(&game);
    int hit = shooter_shoot(&game, wall);
    if (hit < 0) {
        gui_log("shooter: shot (miss)");
        return;
    }
    hitmark = 1;
    log_num("shooter: hit! score=", game.score, "");
    if (shooter_enemies_left(&game) < left_before) {
        log_num("shooter: enemy down (", shooter_enemies_left(&game),
                " left)");
    }
    if (game.phase == 2) {
        log_num("shooter: you win! score=", game.score, "");
    }
}

static void new_game(void) {
    shooter_new_game(&game);
    hitmark = 0;
    last_tick_second = -1;
    gui_log("shooter: new game");
}

static void on_key(int c) {
    if (c == 'n' || c == 'N') {
        new_game();
        return;
    }
    if (c == ' ') {
        fire();
        return;
    }
    if (game.phase != 1) {
        return;
    }
    if (c == 'w' || c == 'W' || c == KEY_UP) {
        shooter_try_move(&game.px, &game.py, game.angle,
                         SHOOTER_FX_ONE * 15 / 100);
    } else if (c == 's' || c == 'S' || c == KEY_DOWN) {
        shooter_try_move(&game.px, &game.py,
                         (game.angle + 512) & 1023,
                         SHOOTER_FX_ONE * 15 / 100);
    } else if (c == 'a' || c == 'A' || c == KEY_LEFT) {
        shooter_turn(&game, -8);
    } else if (c == 'd' || c == 'D' || c == KEY_RIGHT) {
        shooter_turn(&game, 8);
    }
}

static void on_move(int x, int y) {
    (void)y;
    if (game.phase != 1) {
        last_aim_x = x;
        return;
    }
    if (last_aim_x < 0) {
        last_aim_x = x;
        return;
    }
    int steps = (x - last_aim_x) / 2;
    if (steps > 32) {
        steps = 32;
    }
    if (steps < -32) {
        steps = -32;
    }
    if (steps != 0) {
        shooter_turn(&game, steps);
    }
    last_aim_x = x;
}

static void on_tick(void) {
    gui_time t;
    gui_now(&t);
    if (game.phase != 1) {
        return;
    }
    if ((int)t.second == last_tick_second) {
        return;
    }
    last_tick_second = (int)t.second;
    int hp_before = game.health;
    shooter_enemy_tick(&game, (int)t.second);
    if (game.health < hp_before) {
        log_num("shooter: hit by enemy, health=", game.health, "");
    }
    if (game.phase == 3) {
        gui_log("shooter: game over");
    }
}

void app_main(void) {
    gui_log("shooter: isolated app started");
    gui_theme_refresh();
    vw = (int)g_theme.surf_w;
    vh = (int)g_theme.surf_h;
    shooter_new_game(&game);
    hitmark = 0;
    last_aim_x = -1;
    last_tick_second = -1;
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        switch (ev.type) {
        case GUI_EV_INIT:
            gui_theme_refresh();
            vw = (int)g_theme.surf_w;
            vh = (int)g_theme.surf_h;
            shooter_new_game(&game);
            hitmark = 0;
            last_aim_x = -1;
            last_tick_second = -1;
            break;
        case GUI_EV_KEY:
            on_key((int)ev.code);
            break;
        case GUI_EV_CLICK:
            fire();
            break;
        case GUI_EV_MOVE:
            on_move((int)ev.x, (int)ev.y);
            break;
        case GUI_EV_TICK:
            on_tick();
            break;
        case GUI_EV_RESIZE:
            gui_theme_refresh();
            vw = (int)g_theme.surf_w;
            vh = (int)g_theme.surf_h;
            break;
        default:
            break;
        }
        draw();
    }
}
