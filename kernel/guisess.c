/* PrismOS — GUI セッション (guisess.h を見ること)。
 *
 * セッションはアプリごとに 1 つ。ELF は互換ランナーと
 * 同じローダでサンドボックスへ載せ、サーフェスとメール
 * ボックスのページをゲストへ張る。描画系の syscall は
 * fb リダイレクトでサーフェスへ向け、シェルが合成する。
 */
#include "guisess.h"

#include "../shell/vfs.h"
#include "aafont.h"
#include "compat_run.h"
#include "fb.h"
#include "heap.h"
#include "persist.h"
#include "pmm.h"
#include "rtc.h"
#include "sandbox.h"
#include "serial.h"
#include "string.h"

extern uint64_t compat_guest_cr3; /* compat_gate.S の .bss */

/* 同時に生きていられるセッション数。分離済みアプリは
 * 15 本 (第 7 バッチまで) + 自己テスト用 1 本が上限で、
 * 余裕を見て 20。セッションはサーフェス (画面全体分)
 * を 1 つずつ持つ。 */
#define GUISESS_MAX 28

typedef struct {
    int used;
    int app_id;
    uint64_t pml4;
    uint64_t stack_phys;
    compat_image img;
    /* サーフェス: 起動時点の画面全体分を確保し、実際に
     * 使う寸法 (viewport) だけを合成・描画範囲にする。
     * これでウィンドウの拡大縮小では張り直しが要らない。 */
    uint64_t surf_phys;
    uint32_t alloc_w;
    uint32_t alloc_h;
    uint32_t surf_w;
    uint32_t surf_h;
    int started;
    int has_frame;
    uint64_t frame[20];
    int ev_pending;
    int ev_delivered;
    compat_io io;
    compat_ext_io ext;
} guisess;

static guisess g_sess[GUISESS_MAX];
static guisess *g_cur; /* ターン実行中のセッション */
static uint64_t g_hhdm;
static guisess_hooks g_hooks;

void guisess_set_hhdm(uint64_t hhdm_offset) {
    g_hhdm = hhdm_offset;
}

void guisess_register_hooks(const guisess_hooks *hooks) {
    if (hooks != NULL) {
        g_hooks = *hooks;
    }
}

static uint32_t pack_rgb(uint32_t rgb) {
    return fb_rgb((uint8_t)((rgb >> 16) & 0xFF),
                  (uint8_t)((rgb >> 8) & 0xFF),
                  (uint8_t)(rgb & 0xFF));
}

static uint8_t *surf_ptr(const guisess *s) {
    return (uint8_t *)(uintptr_t)(s->surf_phys + g_hhdm);
}

static uint64_t surf_pitch(const guisess *s) {
    return (uint64_t)s->alloc_w * fb_pixel_bytes();
}

static guisess *find_sess(int app_id) {
    for (int i = 0; i < GUISESS_MAX; i++) {
        if (g_sess[i].used && g_sess[i].app_id == app_id) {
            return &g_sess[i];
        }
    }
    return NULL;
}

int guisess_alive(int app_id) {
    return find_sess(app_id) != NULL;
}

int guisess_current_app(void) {
    return g_cur != NULL ? g_cur->app_id : -1;
}

static void destroy_sess(guisess *s) {
    if (!s->used) {
        return;
    }
    /* サーフェスとスタックのページもページテーブル経由で
     * 解放される (互換ランナーと同じ)。 */
    compat_sandbox_unload(s->pml4);
    s->used = 0;
    s->pml4 = 0;
    s->surf_phys = 0;
}

void guisess_close(int app_id) {
    guisess *s = find_sess(app_id);
    if (s != NULL) {
        destroy_sess(s);
    }
}

/* ---- セッション台帳の写し (タスクマネージャー用) ---- */

int guisess_session_count(void) {
    int n = 0;
    for (int i = 0; i < GUISESS_MAX; i++) {
        if (g_sess[i].used) {
            n++;
        }
    }
    return n;
}

int guisess_session_at(int index, guisess_session_info *out) {
    if (out == NULL || index < 0) {
        return -1;
    }
    /* アプリ ID の昇順に走査し、index 番目を返す。台帳は
     * 最大でも GUISESS_MAX 件なので毎回の線形走査で足りる。 */
    int seen = 0;
    int prev = -1;
    for (;;) {
        guisess *best = NULL;
        for (int i = 0; i < GUISESS_MAX; i++) {
            if (!g_sess[i].used || g_sess[i].app_id <= prev) {
                continue;
            }
            if (best == NULL || g_sess[i].app_id < best->app_id) {
                best = &g_sess[i];
            }
        }
        if (best == NULL) {
            return -1;
        }
        if (seen == index) {
            out->app_id = best->app_id;
            out->surf_w = best->surf_w;
            out->surf_h = best->surf_h;
            out->surf_bytes = (uint64_t)best->alloc_w *
                              (uint64_t)best->alloc_h *
                              (uint64_t)fb_pixel_bytes();
            return 0;
        }
        prev = best->app_id;
        seen++;
    }
}

/* ---- ゲスト向けフック (ターン中は g_cur が対象) ---- */

static void sess_write_out(const char *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        serial_write_char(data[i]);
    }
}

static int sess_read_in(char *buf, size_t len) {
    (void)buf;
    (void)len;
    return 0; /* GUI アプリに標準入力はない */
}

static void sess_log_unsupported(uint64_t nr) {
    serial_write("guisess: unsupported syscall ");
    /* 数字は小さいので簡易出力。 */
    char tmp[24];
    int n = 0;
    if (nr == 0) {
        tmp[n++] = '0';
    }
    while (nr > 0 && n < 20) {
        tmp[n++] = (char)('0' + (nr % 10));
        nr /= 10;
    }
    for (int i = n - 1; i >= 0; i--) {
        serial_write_char(tmp[i]);
    }
    serial_write_char('\n');
}

static int sess_begin_draw(guisess *s) {
    return fb_redirect_begin(surf_ptr(s), s->surf_w, s->surf_h,
                             surf_pitch(s));
}

static int sess_fb_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        uint32_t rgb) {
    guisess *s = g_cur;
    if (s == NULL || sess_begin_draw(s) != 0) {
        return -1;
    }
    fb_fill_rect(x, y, w, h, pack_rgb(rgb));
    fb_redirect_end();
    return 0;
}

static int sess_fb_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        const uint32_t *pixels) {
    guisess *s = g_cur;
    if (s == NULL || sess_begin_draw(s) != 0) {
        return -1;
    }
    for (uint32_t dy = 0; dy < h; dy++) {
        for (uint32_t dx = 0; dx < w; dx++) {
            fb_put_pixel(x + dx, y + dy,
                         pack_rgb(pixels[dy * w + dx]));
        }
    }
    fb_redirect_end();
    return 0;
}

static int sess_fb_text(uint32_t x, uint32_t y, const char *str,
                        uint32_t rgb) {
    guisess *s = g_cur;
    if (s == NULL || sess_begin_draw(s) != 0) {
        return -1;
    }
    uint32_t bg = 0;
    if (g_hooks.theme != NULL) {
        compat_gui_theme t;
        if (g_hooks.theme(&t) == 0) {
            bg = t.window_bg;
        }
    }
    fb_draw_text(x, y, str, pack_rgb(rgb), pack_rgb(bg), 1);
    fb_redirect_end();
    return 0;
}

static int sess_fb_flush(void) {
    return 0; /* サーフェスへの描画は即時。合成はシェル側 */
}

static int sess_wait_event(void) {
    if (g_cur == NULL || !g_cur->ev_pending ||
        g_cur->ev_delivered) {
        return 0;
    }
    /* イベントは 1 ターンに 1 つだけ渡す。合図はここで
     * 消す (ゲストが同じイベントを二重に受けないため)。
     * 中身はメールボックスに残っているので、ゲストは
     * 戻った後に読み出せる。再開されたゲストは再開その
     * ものが受け渡しになるので、sess_turn が最初から
     * ev_delivered を立てておく。 */
    g_cur->ev_pending = 0;
    g_cur->ev_delivered = 1;
    return 1;
}

static int sess_time(compat_gui_time *out) {
    prism_rtc_time t;
    if (rtc_read(&t) != 0) {
        return -1;
    }
    out->year = 2000u + t.year;
    out->month = t.month;
    out->day = t.day;
    out->hour = t.hour;
    out->minute = t.minute;
    out->second = t.second;
    out->epoch = rtc_to_unix(&t);
    return 0;
}

static int64_t sess_text_aa(uint32_t x, uint32_t y, const char *str,
                            uint32_t fg, int32_t bg, uint32_t px) {
    guisess *s = g_cur;
    if (s == NULL || sess_begin_draw(s) != 0) {
        return -1;
    }
    int bold = (px & COMPAT_GUI_TEXT_AA_BOLD) != 0;
    uint32_t size = px & ~COMPAT_GUI_TEXT_AA_BOLD;
    int32_t bgp = bg < 0 ? -1 : (int32_t)pack_rgb((uint32_t)bg);
    uint64_t w = fb_draw_text_aa(
        (int64_t)x, (int64_t)y + (int64_t)(size * 13 / 16), str,
        pack_rgb(fg), bgp, (int)size, bold);
    fb_redirect_end();
    return (int64_t)w;
}

static uint64_t sess_text_aa_width(const char *str, uint32_t px) {
    int bold = (px & COMPAT_GUI_TEXT_AA_BOLD) != 0;
    uint32_t size = px & ~COMPAT_GUI_TEXT_AA_BOLD;
    return fb_text_aa_width(str, (int)size, bold);
}

static int sess_theme(compat_gui_theme *out) {
    guisess *s = g_cur;
    if (s == NULL || g_hooks.theme == NULL) {
        return -1;
    }
    if (g_hooks.theme(out) != 0) {
        return -1;
    }
    out->surf_w = s->surf_w;
    out->surf_h = s->surf_h;
    return 0;
}

static void sess_log(const char *str) {
    serial_write("[app] ");
    serial_write_line(str);
}

static int sess_fill_round(uint32_t x, uint32_t y, uint32_t w,
                           uint32_t h, uint32_t r, uint32_t rgb) {
    guisess *s = g_cur;
    if (s == NULL || sess_begin_draw(s) != 0) {
        return -1;
    }
    fb_fill_round_rect((int64_t)x, (int64_t)y, (int64_t)w,
                       (int64_t)h, (int64_t)r, pack_rgb(rgb));
    fb_redirect_end();
    return 0;
}

static int sess_stroke_round(uint32_t x, uint32_t y, uint32_t w,
                             uint32_t h, uint32_t r, uint32_t rgb) {
    guisess *s = g_cur;
    if (s == NULL || sess_begin_draw(s) != 0) {
        return -1;
    }
    fb_stroke_round_rect((int64_t)x, (int64_t)y, (int64_t)w,
                         (int64_t)h, (int64_t)r, pack_rgb(rgb));
    fb_redirect_end();
    return 0;
}

/* 直線をサーフェスへ描く。座標は絞ってから描く
 * (Bresenham の反復回数が座標差で決まるため)。 */
static int sess_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                     uint32_t rgb) {
    guisess *s = g_cur;
    if (s == NULL || sess_begin_draw(s) != 0) {
        return -1;
    }
    if (x0 < -8192) {
        x0 = -8192;
    }
    if (x0 > 8192) {
        x0 = 8192;
    }
    if (y0 < -8192) {
        y0 = -8192;
    }
    if (y0 > 8192) {
        y0 = 8192;
    }
    if (x1 < -8192) {
        x1 = -8192;
    }
    if (x1 > 8192) {
        x1 = 8192;
    }
    if (y1 < -8192) {
        y1 = -8192;
    }
    if (y1 > 8192) {
        y1 = 8192;
    }
    fb_draw_line((int64_t)x0, (int64_t)y0, (int64_t)x1, (int64_t)y1,
                 pack_rgb(rgb));
    fb_redirect_end();
    return 0;
}

static int sess_alarm(int set, compat_gui_alarm *a) {
    if (g_hooks.alarm == NULL) {
        return -1;
    }
    return g_hooks.alarm(set, a);
}

static int sess_timer_watch(uint64_t deadline_epoch) {
    if (g_hooks.timer_watch == NULL) {
        return -1;
    }
    return g_hooks.timer_watch(deadline_epoch);
}

static int sess_file_write(const char *name, const uint8_t *data,
                           size_t len) {
    if (vfs_write(name, (const char *)data, len) != 0) {
        return -1;
    }
    persist_maybe_sync();
    return 0;
}

/* 名前の末尾が suffix と一致するか (大文字小文字は
 * 区別しない)。デスクトップ側の判定と同じ規則。 */
static int sess_name_ends(const char *name, const char *suffix) {
    size_t nl = 0;
    size_t sl = 0;
    while (name[nl] != '\0') {
        nl++;
    }
    while (suffix[sl] != '\0') {
        sl++;
    }
    if (nl < sl) {
        return 0;
    }
    const char *tail = name + nl - sl;
    for (size_t i = 0; i < sl; i++) {
        char a = tail[i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

static int sess_file_list(compat_gui_file_ent *ent) {
    int n = vfs_file_count();
    uint32_t seen = 0;
    for (int i = 0; i < n; i++) {
        const char *name = vfs_file_name(i);
        if (name == NULL ||
            !sess_name_ends(name, ent->suffix)) {
            continue;
        }
        if (seen == ent->index) {
            size_t p = 0;
            while (name[p] != '\0' &&
                   p + 1 < sizeof(ent->name)) {
                ent->name[p] = name[p];
                p++;
            }
            ent->name[p] = '\0';
            size_t len = 0;
            if (vfs_read_ptr(name, &len) == NULL) {
                return -1;
            }
            ent->size = (uint32_t)len;
            return 0;
        }
        seen++;
    }
    return -1;
}

static int64_t sess_file_read(const char *name, uint8_t *buf,
                              size_t cap) {
    size_t len = 0;
    const char *data = vfs_read_ptr(name, &len);
    if (data == NULL) {
        return -COMPAT_ENOENT;
    }
    if (len > cap) {
        len = cap;
    }
    if (len > 0) {
        memcpy(buf, data, len);
    }
    return (int64_t)len;
}

static int sess_draw_image(compat_gui_image *req) {
    guisess *s = g_cur;
    if (s == NULL || g_hooks.draw_image == NULL) {
        return -1;
    }
    if (sess_begin_draw(s) != 0) {
        return -1;
    }
    int rc = g_hooks.draw_image(req);
    fb_redirect_end();
    return rc;
}

static int sess_set_wallpaper(const char *name) {
    if (g_hooks.set_wallpaper == NULL) {
        return -1;
    }
    return g_hooks.set_wallpaper(name);
}

static int sess_audio(compat_gui_audio *a) {
    if (g_hooks.audio == NULL) {
        return -1;
    }
    return g_hooks.audio(a);
}

static int sess_notif(compat_gui_notif *n) {
    if (g_hooks.notif == NULL) {
        return -1;
    }
    return g_hooks.notif(n);
}

static int sess_recorder(compat_gui_recorder *a) {
    if (g_hooks.recorder == NULL) {
        return -1;
    }
    return g_hooks.recorder(a);
}

static int sess_camera(compat_gui_camera *a) {
    if (g_hooks.camera == NULL) {
        return -1;
    }
    if (a->op == COMPAT_GUI_CAMERA_DRAW_FRAME) {
        /* フレーム描画はサーフェスへ差し替えてから渡す
         * (画像描画と同じ)。 */
        guisess *s = g_cur;
        if (s == NULL || sess_begin_draw(s) != 0) {
            return -1;
        }
        int rc = g_hooks.camera(a);
        fb_redirect_end();
        return rc;
    }
    return g_hooks.camera(a);
}

static int sess_video(compat_gui_video *a) {
    if (g_hooks.video == NULL) {
        return -1;
    }
    if (a->op == COMPAT_GUI_VIDEO_DRAW_FRAME) {
        guisess *s = g_cur;
        if (s == NULL || sess_begin_draw(s) != 0) {
            return -1;
        }
        int rc = g_hooks.video(a);
        fb_redirect_end();
        return rc;
    }
    return g_hooks.video(a);
}

static int sess_files(compat_gui_files *a) {
    if (g_hooks.files == NULL) {
        return -1;
    }
    return g_hooks.files(a);
}

static int sess_ime(compat_gui_ime *a) {
    if (g_hooks.ime == NULL) {
        return -1;
    }
    return g_hooks.ime(a);
}

static int sess_textclip(compat_gui_textclip *a) {
    if (g_hooks.textclip == NULL) {
        return -1;
    }
    return g_hooks.textclip(a);
}

static int sess_store(compat_gui_store *a) {
    if (g_hooks.store == NULL) {
        return -1;
    }
    return g_hooks.store(a);
}

static int sess_mail(compat_gui_mail *a) {
    if (g_hooks.mail == NULL) {
        return -1;
    }
    return g_hooks.mail(a);
}

static int sess_settings(compat_gui_settings *a) {
    if (g_hooks.settings == NULL) {
        return -1;
    }
    return g_hooks.settings(a);
}

static int sess_browser(compat_gui_browser *a) {
    if (g_hooks.browser == NULL) {
        return -1;
    }
    if (a->op == COMPAT_GUI_BROWSER_DRAW_IMAGE) {
        /* 画像描画はサーフェスへ差し替えてから渡す
         * (カメラの DRAW_FRAME と同じ)。 */
        guisess *s = g_cur;
        if (s == NULL || sess_begin_draw(s) != 0) {
            return -1;
        }
        int rc = g_hooks.browser(a);
        fb_redirect_end();
        return rc;
    }
    return g_hooks.browser(a);
}

static int sess_installer(compat_gui_installer *a) {
    if (g_hooks.installer == NULL) {
        return -1;
    }
    return g_hooks.installer(a);
}

static int sess_policy(compat_gui_policy *a) {
    if (g_hooks.policy == NULL) {
        return -1;
    }
    return g_hooks.policy(a);
}

static int sess_taskmgr(compat_gui_taskmgr *a) {
    if (g_hooks.taskmgr == NULL) {
        return -1;
    }
    return g_hooks.taskmgr(a);
}

static int sess_auditview(compat_gui_auditview *a) {
    if (g_hooks.auditview == NULL) {
        return -1;
    }
    return g_hooks.auditview(a);
}

static int sess_terminal(compat_gui_terminal *a) {
    if (g_hooks.terminal == NULL) {
        return -1;
    }
    if (a->op == COMPAT_GUI_TERMINAL_DRAW_VIEW) {
        /* 可視グリッドの描画はサーフェスへ差し替えてから
         * 渡す (ブラウザの DRAW_IMAGE と同じ)。 */
        guisess *s = g_cur;
        if (s == NULL || sess_begin_draw(s) != 0) {
            return -1;
        }
        int rc = g_hooks.terminal(a);
        fb_redirect_end();
        return rc;
    }
    return g_hooks.terminal(a);
}

static const compat_gui_io g_sess_gui_io = {
    .wait_event = sess_wait_event,
    .time = sess_time,
    .text_aa = sess_text_aa,
    .text_aa_width = sess_text_aa_width,
    .theme = sess_theme,
    .log = sess_log,
    .fill_round = sess_fill_round,
    .stroke_round = sess_stroke_round,
    .line = sess_line,
    .alarm = sess_alarm,
    .timer_watch = sess_timer_watch,
    .file_write = sess_file_write,
    .file_list = sess_file_list,
    .file_read = sess_file_read,
    .draw_image = sess_draw_image,
    .set_wallpaper = sess_set_wallpaper,
    .audio = sess_audio,
    .notif = sess_notif,
    .recorder = sess_recorder,
    .camera = sess_camera,
    .video = sess_video,
    .files = sess_files,
    .ime = sess_ime,
    .textclip = sess_textclip,
    .store = sess_store,
    .mail = sess_mail,
    .settings = sess_settings,
    .browser = sess_browser,
    .terminal = sess_terminal,
    .installer = sess_installer,
    .policy = sess_policy,
    .taskmgr = sess_taskmgr,
    .auditview = sess_auditview,
};

/* ---- ターン実行 ---- */

static int sess_turn(guisess *s) {
    g_cur = s;
    s->ext.fb_w = s->surf_w;
    s->ext.fb_h = s->surf_h;
    compat_set_context(&s->io, &s->img, kmalloc, kfree);
    compat_set_ranges(&s->img,
                      (const uint8_t *)(uintptr_t)COMPAT_GUEST_STACK_VA,
                      COMPAT_STACK_SIZE);
    compat_exit_pending = 0;
    gui_yield_pending = 0;
    compat_guest_cr3 = s->pml4;
    compat_guest_active = 1;
    sandbox_watchdog_start();
    int code;
    if (!s->started) {
        s->ev_delivered = 0; /* 初回の GUI_WAIT が INIT を渡す */
        /* 初回: スタック先頭に argc = 0 を置いて入口へ。 */
        uint8_t *stack_alias =
            (uint8_t *)(uintptr_t)(s->stack_phys + g_hhdm);
        uint64_t zero = 0;
        memcpy(stack_alias + COMPAT_STACK_SIZE - 8, &zero, 8);
        code = compat_call_entry(
            s->img.entry, COMPAT_GUEST_STACK_VA + COMPAT_STACK_SIZE - 8);
        s->started = 1;
    } else {
        /* 再開そのものがイベントの受け渡し (止まっていた
         * GUI_WAIT が 1 で返る)。このターンの GUI_WAIT は
         * 次のイベントまで yield する。 */
        s->ev_delivered = 1;
        s->frame[0] = 1; /* GUI_WAIT の戻り値: イベントあり */
        code = gui_resume_entry(s->frame);
    }
    sandbox_watchdog_stop();
    compat_guest_active = 0;
    compat_guest_cr3 = 0;
    compat_clear_ranges();
    compat_set_context(NULL, NULL, NULL, NULL);
    g_cur = NULL;
    if (code == COMPAT_YIELD) {
        memcpy(s->frame, gui_saved_frame, sizeof(s->frame));
        s->has_frame = 1;
        return GUISESS_YIELDED;
    }
    if (compat_exit_pending) {
        return GUISESS_EXITED;
    }
    return GUISESS_KILLED;
}

int guisess_event(int app_id, const compat_gui_event *ev) {
    guisess *s = find_sess(app_id);
    if (s == NULL || ev == NULL) {
        return GUISESS_NONE;
    }
    if (compat_guest_copy_in(s->pml4, GUI_MAILBOX_VA,
                             (const uint8_t *)ev,
                             sizeof(*ev)) != 0) {
        destroy_sess(s);
        return GUISESS_KILLED;
    }
    s->ev_pending = 1;
    int rc = sess_turn(s);
    s->ev_pending = 0;
    if (rc != GUISESS_YIELDED) {
        destroy_sess(s);
    }
    return rc;
}

/* ---- セッションの作成 ---- */

int guisess_start(int app_id, const char *elf_name, uint32_t surf_w,
                  uint32_t surf_h) {
    guisess *s = find_sess(app_id);
    if (s != NULL) {
        if (surf_w <= s->alloc_w && surf_h <= s->alloc_h) {
            s->surf_w = surf_w;
            s->surf_h = surf_h;
            return 0;
        }
        /* 確保済みより大きい: 作り直す (状態は失われる)。 */
        destroy_sess(s);
        serial_write_line(
            "guisess: surface outgrew allocation, session restarted");
    }
    if (surf_w == 0 || surf_h == 0 || g_hhdm == 0) {
        return -1;
    }
    int slot = -1;
    for (int i = 0; i < GUISESS_MAX; i++) {
        if (!g_sess[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        serial_write_line("guisess: no free session slot");
        return -1;
    }
    size_t len = 0;
    const char *data = vfs_read_ptr(elf_name, &len);
    if (data == NULL) {
        serial_write("guisess: no such app file: ");
        serial_write_line(elf_name);
        return -1;
    }
    s = &g_sess[slot];
    memset(s, 0, sizeof(*s));
    s->app_id = app_id;
    uint64_t pml4 = 0;
    uint64_t stack_phys = 0;
    if (compat_sandbox_load_static((const uint8_t *)data, len, &pml4,
                                   &stack_phys, &s->img) != 0) {
        serial_write("guisess: could not load ");
        serial_write_line(elf_name);
        return -1;
    }
    s->pml4 = pml4;
    s->stack_phys = stack_phys;
    s->used = 1; /* ここからは destroy_sess で片付けられる */

    /* サーフェス: 画面全体分 (拡大に備える)。 */
    s->alloc_w = (uint32_t)fb_width();
    s->alloc_h = (uint32_t)fb_height();
    if (s->alloc_w == 0 || s->alloc_h == 0) {
        destroy_sess(s);
        return -1;
    }
    uint64_t surf_bytes = surf_pitch(s) * s->alloc_h;
    if (surf_bytes > GUI_SURFACE_MAX) {
        destroy_sess(s);
        return -1;
    }
    uint64_t pages = (surf_bytes + 4095) / 4096;
    s->surf_phys = pmm_alloc_pages((size_t)pages);
    if (s->surf_phys == 0) {
        destroy_sess(s);
        return -1;
    }
    for (uint64_t p = 0; p < surf_bytes; p += 4096) {
        if (sandbox_map(pml4, GUI_SURFACE_VA + p, s->surf_phys + p,
                        1, 0) != 0) {
            /* 張れた分は destroy が解放する。残りだけ返す。 */
            pmm_free_pages(s->surf_phys + p,
                           (size_t)((surf_bytes - p) / 4096));
            s->surf_phys = 0;
            destroy_sess(s);
            return -1;
        }
    }
    memset(surf_ptr(s), 0, (size_t)surf_bytes);
    /* メールボックス (1 ページ)。 */
    if (sandbox_map_new(pml4, GUI_MAILBOX_VA, 1, 0, NULL) != 0) {
        destroy_sess(s);
        return -1;
    }
    /* ポインタ検証の範囲にサーフェスとメールボックスを
     * 加える (イメージのセグメントとして登録)。 */
    if (s->img.seg_count + 2 > COMPAT_MAX_SEGMENTS) {
        destroy_sess(s);
        return -1;
    }
    int sc = s->img.seg_count;
    s->img.seg_base[sc] = (uint8_t *)(uintptr_t)GUI_SURFACE_VA;
    s->img.seg_memsz[sc] = surf_bytes;
    sc++;
    s->img.seg_base[sc] = (uint8_t *)(uintptr_t)GUI_MAILBOX_VA;
    s->img.seg_memsz[sc] = 4096;
    sc++;
    s->img.seg_count = sc;

    s->surf_w = surf_w;
    s->surf_h = surf_h;
    s->ext.fb_fill = sess_fb_fill;
    s->ext.fb_blit = sess_fb_blit;
    s->ext.fb_text = sess_fb_text;
    s->ext.fb_flush = sess_fb_flush;
    s->ext.fb_w = surf_w;
    s->ext.fb_h = surf_h;
    s->io.write_out = sess_write_out;
    s->io.read_in = sess_read_in;
    s->io.log_unsupported = sess_log_unsupported;
    s->io.ext = &s->ext;
    s->io.gui = &g_sess_gui_io;
    s->used = 1;
    compat_reset_state();
    serial_write("guisess: session started for ");
    serial_write_line(elf_name);
    return 0;
}

int guisess_ensure_size(int app_id, uint32_t surf_w, uint32_t surf_h) {
    guisess *s = find_sess(app_id);
    if (s == NULL || surf_w == 0 || surf_h == 0) {
        return 0;
    }
    if (s->surf_w == surf_w && s->surf_h == surf_h) {
        return 0;
    }
    if (surf_w <= s->alloc_w && surf_h <= s->alloc_h) {
        s->surf_w = surf_w;
        s->surf_h = surf_h;
        return 1;
    }
    /* 確保済みより大きい: 破棄する (呼び出し側が開始し直す)。 */
    destroy_sess(s);
    serial_write_line(
        "guisess: surface outgrew allocation, session dropped");
    return 1;
}

void guisess_composite(int app_id, uint64_t x, uint64_t y) {
    guisess *s = find_sess(app_id);
    if (s == NULL) {
        return;
    }
    fb_blit_from(surf_ptr(s), surf_pitch(s), x, y, s->surf_w,
                 s->surf_h);
}

/* ---- 封じ込めの自己テスト ---- */

void guisess_selftest(void) {
    serial_write_line("appisol: self-test starting");
    if (guisess_start(GUISESS_TEST_APP, "app-crash.elf", 320, 200) !=
        0) {
        serial_write_line(
            "appisol: self-test FAILED (test guest did not start)");
        return;
    }
    compat_gui_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = GUI_EV_INIT;
    int rc = guisess_event(GUISESS_TEST_APP, &ev);
    if (rc != GUISESS_YIELDED) {
        serial_write_line(
            "appisol: self-test FAILED (guest did not reach wait)");
        guisess_close(GUISESS_TEST_APP);
        return;
    }
    serial_write_line("appisol: test guest is running isolated");
    memset(&ev, 0, sizeof(ev));
    ev.type = GUI_EV_CRASH;
    rc = guisess_event(GUISESS_TEST_APP, &ev);
    if (rc == GUISESS_KILLED && !guisess_alive(GUISESS_TEST_APP)) {
        serial_write_line(
            "appisol: self-test PASSED (fault contained, session "
            "closed, shell alive)");
    } else {
        serial_write_line(
            "appisol: self-test FAILED (fault was not contained)");
        guisess_close(GUISESS_TEST_APP);
    }
}
