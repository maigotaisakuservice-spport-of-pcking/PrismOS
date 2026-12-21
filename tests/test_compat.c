/* PrismOS — 互換レイヤーのホストテスト。
 * ELF の解析・呼び出しの対応表・呼び出しの振り分けを、
 * 本物の実証ゲスト (shell/sample_compat.h) を使って確かめる。
 * シリアルはスタブ (tests/stubs/stub_hw.c) で、出力は
 * フックでバッファに受ける。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "sample_compat.h"
#include "vfs.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

/* ---- フック: 出力を受けるバッファと入力のバッファ ---- */

static char g_out[4096];
static size_t g_out_len;
static const char *g_in;
static size_t g_in_pos;
static uint64_t g_last_unsupported;
static int g_unsupported_count;

static void test_write_out(const char *data, size_t len) {
    if (g_out_len + len < sizeof(g_out)) {
        memcpy(g_out + g_out_len, data, len);
        g_out_len += len;
    }
    g_out[g_out_len] = '\0';
}

static int test_read_in(char *buf, size_t len) {
    size_t n = 0;
    while (n < len && g_in != NULL && g_in[g_in_pos] != '\0') {
        buf[n++] = g_in[g_in_pos++];
    }
    return (int)n;
}

static void test_log_unsupported(uint64_t nr) {
    g_last_unsupported = nr;
    g_unsupported_count++;
}

/* 拡張フックの偽物: 描画は記録し、ネットは決まった
 * 応答を返す。ディスパッチャの検証 (切り取り・
 * ハンドル状態・ポインタ検査) が目的。 */
static uint32_t fake_fb[COMPAT_FB_WIDTH * COMPAT_FB_HEIGHT];
static int fake_flushes;
static char fake_sent[128];
static size_t fake_sent_len;
static int fake_net_open;

static int fake_fb_fill(uint32_t x, uint32_t y, uint32_t w,
                        uint32_t h, uint32_t rgb) {
    for (uint32_t row = 0; row < h; row++) {
        for (uint32_t col = 0; col < w; col++) {
            fake_fb[(y + row) * COMPAT_FB_WIDTH + (x + col)] = rgb;
        }
    }
    return 0;
}

static int fake_fb_blit(uint32_t x, uint32_t y, uint32_t w,
                        uint32_t h, const uint32_t *pixels) {
    for (uint32_t row = 0; row < h; row++) {
        for (uint32_t col = 0; col < w; col++) {
            fake_fb[(y + row) * COMPAT_FB_WIDTH + (x + col)] =
                pixels[row * w + col];
        }
    }
    return 0;
}

static int fake_fb_text(uint32_t x, uint32_t y, const char *s,
                        uint32_t rgb) {
    (void)x;
    (void)y;
    (void)s;
    (void)rgb;
    return 0;
}

static int fake_fb_flush(void) {
    fake_flushes++;
    return 0;
}

static int fake_net_resolve(const char *host, uint8_t ip_out[4]) {
    (void)host;
    ip_out[0] = 10;
    ip_out[1] = 0;
    ip_out[2] = 2;
    ip_out[3] = 2;
    return 0;
}

static int fake_net_connect(const char *host, uint16_t port) {
    (void)host;
    (void)port;
    if (fake_net_open) {
        return -1;
    }
    fake_net_open = 1;
    return 0;
}

static int fake_net_send(int handle, const uint8_t *data,
                         size_t len) {
    (void)handle;
    if (len > sizeof(fake_sent)) {
        return -1;
    }
    memcpy(fake_sent, data, len);
    fake_sent_len = len;
    return (int)len;
}

static int fake_net_recv(int handle, uint8_t *buf, size_t cap) {
    (void)handle;
    const char *reply = "pong!";
    size_t n = 5;
    if (n > cap) {
        n = cap;
    }
    memcpy(buf, reply, n);
    return (int)n;
}

static int fake_net_close(int handle) {
    (void)handle;
    fake_net_open = 0;
    return 0;
}

static const compat_ext_io g_test_ext = {
    .fb_fill = fake_fb_fill,
    .fb_blit = fake_fb_blit,
    .fb_text = fake_fb_text,
    .fb_flush = fake_fb_flush,
    .net_resolve = fake_net_resolve,
    .net_connect = fake_net_connect,
    .net_send = fake_net_send,
    .net_recv = fake_net_recv,
    .net_close = fake_net_close,
};

static const compat_io g_test_io = {
    .write_out = test_write_out,
    .read_in = test_read_in,
    .log_unsupported = test_log_unsupported,
    .ext = &g_test_ext,
};

static const compat_io g_test_io_noext = {
    .write_out = test_write_out,
    .read_in = test_read_in,
    .log_unsupported = test_log_unsupported,
    .ext = NULL,
};

/* ---- GUI セッション呼び出しの偽フック ---- */
static int fake_gui_wait_ret;
static int fake_gui_waits;

static int fake_gui_wait(void) {
    fake_gui_waits++;
    return fake_gui_wait_ret;
}

static int fake_gui_time(compat_gui_time *out) {
    memset(out, 0, sizeof(*out));
    out->year = 2026;
    out->month = 11;
    out->day = 28;
    out->hour = 12;
    out->minute = 34;
    out->second = 56;
    out->epoch = 1796000000ULL;
    return 0;
}

static uint32_t fake_gui_last_px;

static int64_t fake_gui_text_aa(uint32_t x, uint32_t y, const char *s,
                                uint32_t fg, int32_t bg, uint32_t px) {
    (void)x;
    (void)y;
    (void)fg;
    (void)bg;
    fake_gui_last_px = px;
    return (int64_t)strlen(s) * 8;
}

static uint64_t fake_gui_text_aa_w(const char *s, uint32_t px) {
    fake_gui_last_px = px;
    return (uint64_t)strlen(s) *
           ((px & ~COMPAT_GUI_TEXT_AA_BOLD) / 2);
}

static int fake_gui_theme(compat_gui_theme *out) {
    memset(out, 0, sizeof(*out));
    out->accent = 0x4CC2FF;
    out->text = 0xEBF0FF;
    out->surf_w = 800;
    out->surf_h = 600;
    return 0;
}

static char fake_gui_logged[160];

static void fake_gui_log(const char *s) {
    size_t n = strlen(s);
    if (n >= sizeof(fake_gui_logged)) {
        n = sizeof(fake_gui_logged) - 1;
    }
    memcpy(fake_gui_logged, s, n);
    fake_gui_logged[n] = '\0';
}

static compat_gui_alarm fake_gui_alarm_state;

static int fake_gui_alarm(int set, compat_gui_alarm *a) {
    if (set) {
        fake_gui_alarm_state = *a;
    } else {
        *a = fake_gui_alarm_state;
    }
    return 0;
}

static uint64_t fake_gui_watch;

static int fake_gui_timer_watch(uint64_t deadline) {
    fake_gui_watch = deadline;
    return 0;
}

static char fake_gui_file_name[32];
static size_t fake_gui_file_len;

static int fake_gui_file_write(const char *name, const uint8_t *data,
                               size_t len) {
    (void)data;
    size_t n = strlen(name);
    if (n >= sizeof(fake_gui_file_name)) {
        n = sizeof(fake_gui_file_name) - 1;
    }
    memcpy(fake_gui_file_name, name, n);
    fake_gui_file_name[n] = '\0';
    fake_gui_file_len = len;
    return 0;
}

static int fake_gui_file_list(compat_gui_file_ent *ent) {
    if (strcmp(ent->suffix, ".wav") == 0 && ent->index == 0) {
        memcpy(ent->name, "melody.wav", 11);
        ent->size = 1234;
        return 0;
    }
    return -1;
}

static long fake_gui_file_read(const char *name, uint8_t *buf,
                               size_t cap) {
    (void)name;
    const char *body = "Ada\t1234\n";
    size_t n = strlen(body);
    if (n > cap) {
        n = cap;
    }
    memcpy(buf, body, n);
    return (long)n;
}

static compat_gui_image fake_gui_image_last;

static int fake_gui_draw_image(compat_gui_image *req) {
    fake_gui_image_last = *req;
    req->img_w = 640;
    req->img_h = 480;
    return 0;
}

static char fake_gui_wallpaper_name[64];

static int fake_gui_set_wallpaper(const char *name) {
    size_t n = strlen(name);
    if (n >= sizeof(fake_gui_wallpaper_name)) {
        n = sizeof(fake_gui_wallpaper_name) - 1;
    }
    memcpy(fake_gui_wallpaper_name, name, n);
    fake_gui_wallpaper_name[n] = '\0';
    return 0;
}

static compat_gui_audio fake_gui_audio_last;

static int fake_gui_audio(compat_gui_audio *a) {
    fake_gui_audio_last = *a;
    a->play_state = 1;
    a->state = 0;
    a->has_device = 1;
    a->checked = 1;
    a->volume = 80;
    a->rate = 22050;
    a->total = 44100;
    a->played = 100;
    memcpy(a->track, "melody.wav", 11);
    return 0;
}

static int fake_gui_notif_cleared;

static int fake_gui_notif(compat_gui_notif *n) {
    if (n->op == COMPAT_GUI_NOTIF_CLEAR) {
        fake_gui_notif_cleared = 1;
    }
    n->count = 2;
    if (n->op == COMPAT_GUI_NOTIF_GET) {
        memcpy(n->time, "09:41", 6);
        memcpy(n->text, "Wallpaper set", 14);
    }
    return 0;
}

static compat_gui_recorder fake_gui_recorder_last;

static int fake_gui_recorder(compat_gui_recorder *a) {
    fake_gui_recorder_last = *a;
    a->has_device = 0;
    a->playing = 1;
    a->result = 0;
    memcpy(a->name, "rec1.wav", 9);
    memcpy(a->status, "Saved.", 7);
    return 0;
}

static compat_gui_camera fake_gui_camera_last;

static int fake_gui_camera(compat_gui_camera *a) {
    fake_gui_camera_last = *a;
    a->present = 1;
    a->streaming = 1;
    a->have_frame = 1;
    a->fmt_count = 2;
    a->fmt_idx = 1;
    a->fmt_w = 640;
    a->fmt_h = 480;
    if (a->op == COMPAT_GUI_CAMERA_DRAW_FRAME) {
        a->frame_drawn = 1;
    }
    return 0;
}

static compat_gui_video fake_gui_video_last;

static int fake_gui_video(compat_gui_video *a) {
    fake_gui_video_last = *a;
    a->frame_count = 24;
    a->frame = 3;
    a->playing = 1;
    a->is_pv1 = 1;
    a->volume = 70;
    a->img_w = 320;
    a->img_h = 240;
    a->loaded = 1;
    a->decode_ok = 1;
    memcpy(a->name, "vid-04.pv1", 11);
    return 0;
}

static compat_gui_store fake_gui_store_last;

static int fake_gui_store(compat_gui_store *a) {
    fake_gui_store_last = *a;
    a->count = 1;
    memcpy(a->names[0], "helloapp", 9);
    memcpy(a->vers[0], "1.0", 4);
    a->installed[0] = 1;
    memcpy(a->status, "Catalog loaded.", 16);
    a->app_count = 24;
    memcpy(a->app_name, "Calendar", 9);
    a->app_state = 1;
    return 0;
}

static compat_gui_mail fake_gui_mail_last;

static int fake_gui_mail(compat_gui_mail *a) {
    fake_gui_mail_last = *a;
    a->count = 2;
    a->configured = 1;
    memcpy(a->folder, "Inbox", 6);
    memcpy(a->folders[0], "Inbox", 6);
    memcpy(a->folders[1], "Sent", 5);
    memcpy(a->from, "alice@example.jp", 17);
    memcpy(a->subject, "Hello", 6);
    memcpy(a->status, "2 messages", 11);
    if (a->buf != 0 && a->cap >= 5) {
        memcpy((void *)(uintptr_t)a->buf, "body!", 5);
        a->len = 5;
        a->total = 5;
    }
    return 0;
}

static compat_gui_settings fake_gui_settings_last;

static int fake_gui_settings(compat_gui_settings *a) {
    fake_gui_settings_last = *a;
    a->page = 3;
    a->is_admin = 1;
    a->sec_selected = 5;
    a->sec_pin_min = 4;
    memcpy(a->sec_status, "Security saved.", 16);
    a->user_count = 1;
    memcpy(a->user_names[0], "alice", 6);
    a->user_is_admin[0] = 0;
    a->pin_len = 0; /* 秘密は長さだけ */
    if (a->op == COMPAT_GUI_SETTINGS_KEY && a->code == 0x1B) {
        a->exit_req = 1;
    }
    return 0;
}

static compat_gui_browser fake_gui_browser_last;

static int fake_gui_browser(compat_gui_browser *a) {
    fake_gui_browser_last = *a;
    a->state = 1;
    a->tab_count = 2;
    a->tab_cur = 0;
    memcpy(a->title, "Example", 8);
    memcpy(a->url, "example.com", 12);
    if (a->op == COMPAT_GUI_BROWSER_KEY && a->code == 0x1B) {
        a->exit_req = 1;
    }
    if (a->op == COMPAT_GUI_BROWSER_GET_LINES && a->buf != 0 &&
        a->cap >= 4) {
        uint32_t one = 1;
        memcpy((void *)(uintptr_t)a->buf, &one, 4);
        a->len = 4;
        a->count = 1;
    }
    return 0;
}

static compat_gui_terminal fake_gui_terminal_last;

static int fake_gui_terminal(compat_gui_terminal *a) {
    fake_gui_terminal_last = *a;
    a->cols = 80;
    a->rows = 25;
    a->cursor_col = 3;
    a->cursor_row = 4;
    a->gen = 42;
    if (a->op == COMPAT_GUI_TERMINAL_KEY && a->code == 0x1B) {
        a->consumed = 1;
    }
    return 0;
}

static compat_gui_installer fake_gui_installer_last;

static int fake_gui_installer(compat_gui_installer *a) {
    fake_gui_installer_last = *a;
    a->step = 1;
    a->has_disk = 1;
    a->kind = 3;
    a->target = 0;
    a->profile = -1;
    memcpy(a->model, "FakeDisk", 9);
    a->sectors = 204800;
    a->part_count = 1;
    a->part_type[0] = 0x0C;
    a->part_bootable[0] = 1;
    a->part_start[0] = 2048;
    a->part_sectors[0] = 102400;
    a->total_files = 128;
    a->minimal_files = 12;
    memcpy(a->profile_name, "standard", 9);
    if (a->op == COMPAT_GUI_INSTALLER_KEY && a->code == 0x1B) {
        a->exit_req = 1;
    }
    return 0;
}

static compat_gui_policy fake_gui_policy_last;

static int fake_gui_policy(compat_gui_policy *a) {
    fake_gui_policy_last = *a;
    a->pin_min_len = 6;
    a->pin_require_digit = 1;
    a->lockout_attempts = 5;
    a->lockout_seconds = 300;
    a->guest_login = 1;
    a->store_admin_only = 0;
    a->auto_security = 1;
    a->usb_media = 0;
    a->sel = 0;
    a->dirty = 0;
    a->is_admin = 1;
    if (a->op == COMPAT_GUI_POLICY_SAVE) {
        a->saved = 1;
    }
    memcpy(a->status, "Saved.", 7);
    return 0;
}

static compat_gui_taskmgr fake_gui_taskmgr_last;

static int fake_gui_taskmgr(compat_gui_taskmgr *a) {
    fake_gui_taskmgr_last = *a;
    if (a->op == COMPAT_GUI_TASKMGR_GET_VIEW) {
        a->count = 2;
        a->sel = 1;
        a->uptime_sec = 3661;
        a->mem_total = 512ull * 1024 * 1024;
        a->mem_used = 128ull * 1024 * 1024;
        a->heap_total = 8ull * 1024 * 1024;
        a->heap_used = 3ull * 1024 * 1024;
        memcpy(a->status, "Ready.", 7);
    }
    if (a->op == COMPAT_GUI_TASKMGR_GET_ENTRY) {
        a->app_id = 4;
        a->is_self = 0;
        a->surf_w = 1280;
        a->surf_h = 800;
        a->surf_bytes = 1280ull * 800 * 4;
        memcpy(a->name, "Notes", 6);
    }
    if (a->op == COMPAT_GUI_TASKMGR_KILL) {
        a->killed = 1;
    }
    return 0;
}

static compat_gui_auditview fake_gui_auditview_last;

static int fake_gui_auditview(compat_gui_auditview *a) {
    fake_gui_auditview_last = *a;
    if (a->op == COMPAT_GUI_AUDITVIEW_GET_VIEW ||
        a->op == COMPAT_GUI_AUDITVIEW_VERIFY) {
        a->sealed = 0;
        a->verify_rc = 0;
        a->total = 3;
        a->bad_seq = 0;
        a->sel = 2;
        memcpy(a->status, "Verified.", 10);
    }
    if (a->op == COMPAT_GUI_AUDITVIEW_GET_ENTRY) {
        a->seq = 7;
        memcpy(a->time, "2026-12-12 10:00:00", 20);
        memcpy(a->event, "login-ok", 9);
        memcpy(a->detail, "PIN accepted", 13);
        memcpy(a->hash, "0123456789abcdef", 17);
    }
    return 0;
}

static compat_gui_diskmgmt fake_gui_diskmgmt_last;

static int fake_gui_diskmgmt(compat_gui_diskmgmt *a) {
    fake_gui_diskmgmt_last = *a;
    if (a->op == COMPAT_GUI_DISKMGMT_GET_VIEW) {
        a->dev_count = 2;
        a->sel = 0;
        a->part_count = 1;
        a->disk_present = 1;
        a->installed = 1;
        a->fde_state = 1;
        a->data_part = 1;
        a->file_count = 42;
        a->snap_count = 1;
        a->disk_sectors = 2097152;
        a->files_bytes = 1234567;
        memcpy(a->status, "Read.", 6);
    }
    if (a->op == COMPAT_GUI_DISKMGMT_GET_DEV) {
        a->dev_index = 0;
        a->is_system = 1;
        a->sectors = 2097152;
        memcpy(a->kind, "ata", 4);
        memcpy(a->model, "QEMU HARDDISK", 14);
    }
    if (a->op == COMPAT_GUI_DISKMGMT_GET_PART) {
        a->part_type = 0x83;
        a->part_bootable = 1;
        a->part_start = 2048;
        a->part_sectors = 2095104;
    }
    if (a->op == COMPAT_GUI_DISKMGMT_SYNC) {
        a->sync_rc = 1;
        memcpy(a->status, "Synced.", 8);
    }
    if (a->op == COMPAT_GUI_DISKMGMT_GET_SNAP) {
        memcpy(a->snap_name, "before-update", 14);
        memcpy(a->snap_time, "2026-12-13 09:00:00", 20);
        a->snap_files = 40;
    }
    return 0;
}

static compat_gui_devmgr fake_gui_devmgr_last;

static int fake_gui_devmgr(compat_gui_devmgr *a) {
    fake_gui_devmgr_last = *a;
    if (a->op == COMPAT_GUI_DEVMGR_GET_VIEW) {
        a->dev_count = 30;
        a->sel = 2;
        a->top = 0;
        a->working_count = 24;
        a->nodriver_count = 3;
        memcpy(a->status, "Enumerated.", 12);
    }
    if (a->op == COMPAT_GUI_DEVMGR_GET_DEV) {
        a->state = COMPAT_GUI_DEVMGR_ST_NODRIVER;
        memcpy(a->category, "PCI", 4);
        memcpy(a->name, "8086:7113 SMBus", 16);
        memcpy(a->detail, "0:1.3 class 0c/05/00, no driver",
               32);
    }
    if (a->op == COMPAT_GUI_DEVMGR_KEY) {
        a->exit_req = a->code == 0x1B ? 1u : 0u;
    }
    return 0;
}

static compat_gui_perfmon fake_gui_perfmon_last;

static int fake_gui_perfmon(compat_gui_perfmon *a) {
    fake_gui_perfmon_last = *a;
    if (a->op == COMPAT_GUI_PERFMON_GET_VIEW) {
        a->cpu_count = 4;
        a->session_count = 7;
        a->tick_rate = 100;
        a->uptime_sec = 3723;
        a->mem_total = 512ull * 1024 * 1024;
        a->mem_used = 128ull * 1024 * 1024;
        a->mem_free = 384ull * 1024 * 1024;
        a->heap_total = 8ull * 1024 * 1024;
        a->heap_used = 2ull * 1024 * 1024;
        a->heap_free = 6ull * 1024 * 1024;
        a->surf_bytes = 3ull * 1024 * 1024;
        memcpy(a->status, "Measured.", 10);
    }
    if (a->op == COMPAT_GUI_PERFMON_KEY) {
        a->exit_req = a->code == 0x1B ? 1u : 0u;
    }
    return 0;
}

static compat_gui_prismsec fake_gui_prismsec_last;

static int fake_gui_prismsec(compat_gui_prismsec *a) {
    fake_gui_prismsec_last = *a;
    if (a->op == COMPAT_GUI_PRISMSEC_GET_VIEW) {
        a->sel = 0;
        a->findings = 3;
        a->warnings = 1;
        a->infos = 2;
        a->baseline_exists = 1;
        a->baseline_files = 4;
        a->scanned_files = 4;
        a->audit_entries = 42;
        a->chain_rc = 0;
        a->denied_apps = 1;
        a->sessions = 5;
        memcpy(a->status, "Scan complete.", 15);
    }
    if (a->op == COMPAT_GUI_PRISMSEC_GET_FINDING) {
        if (a->index >= 3) {
            return -1;
        }
        a->severity = a->index == 0 ? 1u : 0u;
        a->category = 0;
        memcpy(a->text, "settings.txt changed", 21);
    }
    if (a->op == COMPAT_GUI_PRISMSEC_KEY) {
        a->exit_req = a->code == 0x1B ? 1u : 0u;
    }
    return 0;
}

static compat_gui_backup fake_gui_backup_last;

static int fake_gui_backup(compat_gui_backup *a) {
    fake_gui_backup_last = *a;
    if (a->op == COMPAT_GUI_BACKUP_GET_VIEW) {
        a->sel = 0;
        a->count = 2;
        a->user_files = 7;
        a->user_bytes = 12345;
        memcpy(a->status, "Ready.", 7);
    }
    if (a->op == COMPAT_GUI_BACKUP_GET_ENTRY) {
        if (a->index >= 2) {
            return -1;
        }
        memcpy(a->name, "backup-20261213-120000.zip", 27);
        a->files = 7;
        a->size = 4096;
        a->content_bytes = 12345;
    }
    if (a->op == COMPAT_GUI_BACKUP_KEY) {
        a->exit_req = a->code == 0x1B ? 1u : 0u;
    }
    return 0;
}

static const compat_gui_io g_test_gui = {
    .wait_event = fake_gui_wait,
    .time = fake_gui_time,
    .text_aa = fake_gui_text_aa,
    .text_aa_width = fake_gui_text_aa_w,
    .theme = fake_gui_theme,
    .log = fake_gui_log,
    .alarm = fake_gui_alarm,
    .timer_watch = fake_gui_timer_watch,
    .file_write = fake_gui_file_write,
    .file_list = fake_gui_file_list,
    .file_read = fake_gui_file_read,
    .draw_image = fake_gui_draw_image,
    .set_wallpaper = fake_gui_set_wallpaper,
    .audio = fake_gui_audio,
    .notif = fake_gui_notif,
    .recorder = fake_gui_recorder,
    .camera = fake_gui_camera,
    .video = fake_gui_video,
    .store = fake_gui_store,
    .mail = fake_gui_mail,
    .settings = fake_gui_settings,
    .browser = fake_gui_browser,
    .terminal = fake_gui_terminal,
    .installer = fake_gui_installer,
    .policy = fake_gui_policy,
    .taskmgr = fake_gui_taskmgr,
    .auditview = fake_gui_auditview,
    .diskmgmt = fake_gui_diskmgmt,
    .devmgr = fake_gui_devmgr,
    .perfmon = fake_gui_perfmon,
    .prismsec = fake_gui_prismsec,
    .backup = fake_gui_backup,
};

static const compat_ext_io g_test_ext_sess = {
    .fb_fill = fake_fb_fill,
    .fb_blit = fake_fb_blit,
    .fb_text = fake_fb_text,
    .fb_flush = fake_fb_flush,
    .net_resolve = fake_net_resolve,
    .net_connect = fake_net_connect,
    .net_send = fake_net_send,
    .net_recv = fake_net_recv,
    .net_close = fake_net_close,
    .fb_w = 800,
    .fb_h = 600,
};

static const compat_io g_test_io_gui = {
    .write_out = test_write_out,
    .read_in = test_read_in,
    .log_unsupported = test_log_unsupported,
    .ext = &g_test_ext_sess,
    .gui = &g_test_gui,
};

static compat_regs make_regs(uint64_t nr, uint64_t a0, uint64_t a1,
                             uint64_t a2) {
    compat_regs r;
    memset(&r, 0, sizeof(r));
    r.rax = nr;
    r.rdi = a0;
    r.rsi = a1;
    r.rdx = a2;
    return r;
}

static compat_regs make_regs5(uint64_t nr, uint64_t a0, uint64_t a1,
                              uint64_t a2, uint64_t a3, uint64_t a4) {
    compat_regs r = make_regs(nr, a0, a1, a2);
    r.r10 = a3;
    r.r8 = a4;
    return r;
}

int main(void) {
    /* ---- ELF の解析 (本物のゲスト) ---- */
    compat_elf_info info;
    check(compat_elf_parse(compat_guest_hello, compat_guest_hello_len,
                           &info) == 0,
          "parse hello.elf");
    check(info.entry == 0x400000, "hello entry is 0x400000");
    check(info.is_exec == 1, "hello is EXEC");
    check(info.seg_count == 1, "hello has 1 segment");
    check(info.segs[0].filesz == info.segs[0].memsz,
          "hello has no bss");
    check(compat_elf_parse(compat_guest_calc, compat_guest_calc_len,
                           &info) == 0,
          "parse calc.elf");
    check(compat_elf_parse(compat_guest_cat, compat_guest_cat_len,
                           &info) == 0,
          "parse cat.elf");
    check(info.segs[0].memsz > info.segs[0].filesz,
          "cat has bss (memsz > filesz)");
    check(compat_elf_parse(compat_guest_unsup, compat_guest_unsup_len,
                           &info) == 0,
          "parse unsup.elf");

    /* ---- 壊れた ELF ---- */
    check(compat_elf_parse(compat_guest_hello, 10, &info) != 0,
          "too small file rejected");
    {
        uint8_t bad[512];
        memcpy(bad, compat_guest_hello, compat_guest_hello_len);
        bad[1] = 'X'; /* マジックを壊す */
        check(compat_elf_parse(bad, compat_guest_hello_len, &info) != 0,
              "bad magic rejected");
        check(strstr(compat_elf_error(-2), "not an ELF") != NULL,
              "error message for bad magic");
    }
    {
        uint8_t bad[512];
        memcpy(bad, compat_guest_hello, compat_guest_hello_len);
        bad[18] = 0x28; /* 種別を x86-64 (62) から変える */
        bad[19] = 0x00;
        check(compat_elf_parse(bad, compat_guest_hello_len, &info) != 0,
              "wrong type rejected");
    }
    {
        uint8_t bad[512];
        memcpy(bad, compat_guest_hello, compat_guest_hello_len);
        bad[16] = 1; /* type を EXEC (2) から REL (1) に変える */
        bad[17] = 0;
        check(compat_elf_parse(bad, compat_guest_hello_len, &info) != 0,
              "REL type rejected");
    }
    {
        /* maindyn.elf の PT_DYNAMIC の大きさを壊す:
         * 動的セクションとして不正なので、動的リンクの
         * 解析ではっきり断ること。 */
        static uint8_t bad[16384];
        memcpy(bad, compat_guest_maindyn, compat_guest_maindyn_len);
        uint64_t phoff = 0;
        memcpy(&phoff, bad + 32, 8);
        int found = 0;
        for (int i = 0; i < 16 && !found; i++) {
            uint8_t *ph = bad + phoff + (size_t)i * 56;
            uint32_t ptype = 0;
            memcpy(&ptype, ph, 4);
            if (ptype == 2) {
                uint64_t tiny = 8; /* 1 エントリ未満 */
                memcpy(ph + 32, &tiny, 8);
                found = 1;
            }
        }
        check(found == 1, "maindyn has a PT_DYNAMIC header");
        int rc = compat_elf_parse(bad, compat_guest_maindyn_len,
                                  &info);
        check(rc != 0, "malformed PT_DYNAMIC rejected");
        check(strstr(compat_elf_error(rc), "dynamic") != NULL,
              "error message mentions dynamic linking");
    }
    {
        /* 実物の動的ゲスト (maindyn.elf) が解析でき、
         * 依存ライブラリと再配置の場所が取れること。 */
        check(compat_elf_parse(compat_guest_maindyn,
                               compat_guest_maindyn_len, &info) == 0,
              "parse maindyn.elf");
        check(info.dyn.present == 1, "maindyn has a dynamic section");
        check(info.dyn.needed_count == 1, "maindyn needs 1 library");
        check(strcmp(info.dyn.needed[0], "libguest.so") == 0,
              "maindyn needs libguest.so");
        check(info.dyn.sym_count >= 2, "maindyn dynsym count sane");
        check(info.dyn.jmprel_sz == 24, "maindyn has 1 PLT relocation");
        check(info.dyn.rela_sz == 24, "maindyn has 1 RELA relocation");
        check(compat_elf_parse(compat_guest_libguest,
                               compat_guest_libguest_len, &info) == 0,
              "parse libguest.so");
        check(info.dyn.present == 1, "libguest has a dynamic section");
        check(info.dyn.needed_count == 0, "libguest needs nothing");
        check(info.dyn.init_array_sz == 8, "libguest has 1 init entry");
    }
    {
        /* 細工 ELF の回帰: セグメントのアドレス検証。 */
        static uint8_t bad2[16384];
        uint64_t phoff = 0;
        /* 1) カーネル上半分への配置を断る。 */
        memcpy(bad2, compat_guest_maindyn, compat_guest_maindyn_len);
        memcpy(&phoff, bad2 + 32, 8);
        for (int i = 0; i < 16; i++) {
            uint8_t *ph = bad2 + phoff + (size_t)i * 56;
            uint32_t ptype = 0;
            memcpy(&ptype, ph, 4);
            if (ptype == 1) {
                uint64_t kv = 0xFFFFFFFF80000000ULL;
                memcpy(ph + 16, &kv, 8);
                break;
            }
        }
        check(compat_elf_parse(bad2, compat_guest_maindyn_len,
                               &info) == -22,
              "kernel-half segment rejected");
        check(strstr(compat_elf_error(-22), "user space") != NULL,
              "error mentions user space");
        /* 2) セグメント同士の重なりを断る。 */
        memcpy(bad2, compat_guest_maindyn, compat_guest_maindyn_len);
        uint64_t first_v = 0;
        int seen = 0;
        for (int i = 0; i < 16; i++) {
            uint8_t *ph = bad2 + phoff + (size_t)i * 56;
            uint32_t ptype = 0;
            memcpy(&ptype, ph, 4);
            if (ptype != 1) {
                continue;
            }
            if (seen == 0) {
                memcpy(&first_v, ph + 16, 8);
                seen = 1;
            } else {
                memcpy(ph + 16, &first_v, 8);
                break;
            }
        }
        check(compat_elf_parse(bad2, compat_guest_maindyn_len,
                               &info) == -23,
              "overlapping segments rejected");
        /* 3) vaddr + memsz の溢れを断る。 */
        memcpy(bad2, compat_guest_maindyn, compat_guest_maindyn_len);
        for (int i = 0; i < 16; i++) {
            uint8_t *ph = bad2 + phoff + (size_t)i * 56;
            uint32_t ptype = 0;
            memcpy(&ptype, ph, 4);
            if (ptype == 1) {
                uint64_t v = 0x00007FFFFFFFFF00ULL;
                uint64_t msz = 0x100000;
                memcpy(ph + 16, &v, 8);
                memcpy(ph + 40, &msz, 8);
                break;
            }
        }
        check(compat_elf_parse(bad2, compat_guest_maindyn_len,
                               &info) == -24,
              "overflowing segment range rejected");
    }
    {
        /* 入口を載せる範囲の外にずらす。 */
        uint8_t bad[512];
        memcpy(bad, compat_guest_hello, compat_guest_hello_len);
        bad[24] = 0x00;
        bad[25] = 0x00;
        bad[26] = 0x50;
        bad[27] = 0x00;
        check(compat_elf_parse(bad, compat_guest_hello_len, &info) != 0,
              "entry outside segments rejected");
    }

    /* ---- 呼び出しの対応表 ---- */
    check(strcmp(compat_syscall_name(0), "exit") == 0, "call 0 is exit");
    check(strcmp(compat_syscall_name(1), "write") == 0,
          "call 1 is write");
    check(strcmp(compat_syscall_name(2), "read") == 0, "call 2 is read");
    check(strcmp(compat_syscall_name(3), "open") == 0, "call 3 is open");
    check(strcmp(compat_syscall_name(4), "close") == 0,
          "call 4 is close");
    check(strcmp(compat_syscall_name(5), "fstat") == 0,
          "call 5 is fstat");
    check(strcmp(compat_syscall_name(6), "brk") == 0, "call 6 is brk");
    check(strcmp(compat_syscall_name(7), "getpid") == 0,
          "call 7 is getpid");
    check(strcmp(compat_syscall_name(8), "lseek") == 0,
          "call 8 is lseek");
    check(compat_syscall_supported(8) == 1, "lseek is supported");
    check(compat_syscall_name(999) == NULL, "call 999 has no name");
    check(compat_syscall_supported(0) == 1, "exit is supported");
    check(compat_syscall_supported(999) == 0, "999 is not supported");

    /* ---- イメージの載せ降ろし ---- */
    vfs_set_allocator(malloc, free);
    vfs_init();
    check(vfs_file_count() == 244, "244 built-in files");
    compat_image img;
    check(compat_elf_parse(compat_guest_cat, compat_guest_cat_len,
                           &info) == 0,
          "parse cat again for load");
    check(compat_load_image(&info, compat_guest_cat, compat_guest_cat_len,
                            malloc, &img) == 0,
          "load cat image");
    check(img.seg_count == 1, "loaded 1 segment");
    check(img.entry != 0, "loaded entry is set");
    /* 載せた中身は元のファイルと同じ。 */
    check(memcmp(img.seg_base[0], compat_guest_cat + info.segs[0].offset,
                 (size_t)info.segs[0].filesz) == 0,
          "loaded segment matches the file");
    /* bss の部分は 0 で埋まっている。 */
    {
        int zero = 1;
        for (size_t i = (size_t)info.segs[0].filesz;
             i < (size_t)info.segs[0].memsz; i++) {
            if (img.seg_base[0][i] != 0) {
                zero = 0;
                break;
            }
        }
        check(zero, "bss is zeroed");
    }
    check(img.brk_base != NULL, "brk arena allocated");
    check(img.brk_cur == (uint64_t)img.brk_base, "brk starts at base");

    /* ---- 呼び出しの振り分け ---- */
    {
        /* ゲストのメモリに見立てる領域: スタック用のバッファ。 */
        static uint8_t stack[COMPAT_STACK_SIZE];
        compat_set_ranges(&img, stack, sizeof(stack));
        compat_set_context(&g_test_io, &img, malloc, free);
        compat_reset_state();
        g_out_len = 0;
        g_out[0] = '\0';
        g_in = "ab";
        g_in_pos = 0;
        g_unsupported_count = 0;

        /* write(1, "hi", 2) -> 2、出力に "hi" が残る。 */
        const char *msg = "hi";
        memcpy(stack, msg, 2);
        compat_regs r =
            make_regs(COMPAT_SYS_WRITE, 1, (uint64_t)stack, 2);
        check(compat_syscall_dispatch_c(&r) == 2, "write returns 2");
        check(strcmp(g_out, "hi") == 0, "write output captured");

        /* write(0, ...) は EBADF。 */
        r = make_regs(COMPAT_SYS_WRITE, 0, (uint64_t)stack, 2);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EBADF,
              "write to fd 0 is EBADF");

        /* 範囲外のポインタは EFAULT (カーネルを壊さない)。 */
        r = make_regs(COMPAT_SYS_WRITE, 1, 0x1234, 2);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "write from bad pointer is EFAULT");

        /* read(0, buf, 2) -> 入力 "ab" が読める。 */
        r = make_regs(COMPAT_SYS_READ, 0, (uint64_t)(stack + 64), 2);
        check(compat_syscall_dispatch_c(&r) == 2, "read stdin returns 2");
        check(stack[64] == 'a' && stack[65] == 'b', "stdin bytes match");
        /* もう読むものは無い -> 0。 */
        r = make_regs(COMPAT_SYS_READ, 0, (uint64_t)(stack + 64), 2);
        check(compat_syscall_dispatch_c(&r) == 0, "read stdin empty is 0");

        /* getpid -> 1。 */
        r = make_regs(COMPAT_SYS_GETPID, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 1, "getpid returns 1");

        /* brk: 0 で今の位置、範囲内なら進む、範囲外なら動かない。 */
        uint64_t brk0 = (uint64_t)img.brk_base;
        r = make_regs(COMPAT_SYS_BRK, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == (int64_t)brk0,
              "brk(0) returns base");
        r = make_regs(COMPAT_SYS_BRK, brk0 + 4096, 0, 0);
        check(compat_syscall_dispatch_c(&r) == (int64_t)(brk0 + 4096),
              "brk grows inside the arena");
        r = make_regs(COMPAT_SYS_BRK, brk0 + 1024 * 1024, 0, 0);
        check(compat_syscall_dispatch_c(&r) == (int64_t)(brk0 + 4096),
              "brk outside the arena does not move");

        /* open/read/fstat/close: about.txt を読む。 */
        const char *path = "about.txt";
        memcpy(stack + 128, path, strlen(path) + 1);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128), 0, 0);
        int64_t fd = compat_syscall_dispatch_c(&r);
        check(fd >= 3, "open about.txt returns a fd");
        uint64_t sz = 0;
        r = make_regs(COMPAT_SYS_FSTAT, (uint64_t)fd,
                      (uint64_t)(stack + 256), 0);
        check(compat_syscall_dispatch_c(&r) == 0, "fstat succeeds");
        memcpy(&sz, stack + 256, 8);
        size_t want_len = 0;
        (void)vfs_read_ptr("about.txt", &want_len);
        check(sz == want_len, "fstat size matches the file");
        r = make_regs(COMPAT_SYS_READ, (uint64_t)fd,
                      (uint64_t)(stack + 512), 256);
        int64_t got = compat_syscall_dispatch_c(&r);
        check(got == (int64_t)want_len, "read returns the whole file");
        check(memcmp(stack + 512, vfs_read_ptr("about.txt", NULL),
                     want_len) == 0,
              "read content matches the file");
        r = make_regs(COMPAT_SYS_READ, (uint64_t)fd,
                      (uint64_t)(stack + 512), 256);
        check(compat_syscall_dispatch_c(&r) == 0, "read at EOF is 0");
        /* lseek: SEEK_END は大きさ、SEEK_SET で戻ると
         * 先頭から読み直せる。負の位置は EINVAL。 */
        r = make_regs(COMPAT_SYS_LSEEK, (uint64_t)fd, 0,
                      COMPAT_SEEK_END);
        check(compat_syscall_dispatch_c(&r) == (int64_t)want_len,
              "lseek END returns the size");
        r = make_regs(COMPAT_SYS_LSEEK, (uint64_t)fd, 7,
                      COMPAT_SEEK_SET);
        check(compat_syscall_dispatch_c(&r) == 7,
              "lseek SET returns the new offset");
        r = make_regs(COMPAT_SYS_READ, (uint64_t)fd,
                      (uint64_t)(stack + 512), 4);
        check(compat_syscall_dispatch_c(&r) == 4,
              "read after lseek returns bytes");
        check(memcmp(stack + 512,
                     vfs_read_ptr("about.txt", NULL) + 7, 4) == 0,
              "read after lseek starts at the offset");
        r = make_regs(COMPAT_SYS_LSEEK, (uint64_t)fd,
                      (uint64_t)-100, COMPAT_SEEK_SET);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "lseek to a negative offset is EINVAL");
        r = make_regs(COMPAT_SYS_LSEEK, 1, 0, COMPAT_SEEK_SET);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "lseek on stdout is EINVAL");
        r = make_regs(COMPAT_SYS_CLOSE, (uint64_t)fd, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0, "close succeeds");
        r = make_regs(COMPAT_SYS_READ, (uint64_t)fd,
                      (uint64_t)(stack + 512), 256);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EBADF,
              "read after close is EBADF");

        /* open: 無いファイルは ENOENT。 */
        memcpy(stack + 128, "nope.txt", 9);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOENT,
              "open missing file is ENOENT");

        /* 保護ファイル: ゲストからは読みも書きも禁止。 */
        check(vfs_write(".account", "v1$xx$yy", 8) == 0,
              "host plants an account file");
        memcpy(stack + 128, ".account", 9);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EACCES,
              "guest cannot read .account");
        memcpy(stack + 128, "settings.txt", 13);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128),
                      COMPAT_O_WRONLY | COMPAT_O_CREAT, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EACCES,
              "guest cannot write settings.txt");
        memcpy(stack + 128, "pqkem.key", 10);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EACCES,
              "guest cannot read .key files");
        /* 既存ファイルの上書きも禁止 (自分で作った物以外)。 */
        memcpy(stack + 128, "about.txt", 10);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128),
                      COMPAT_O_WRONLY | COMPAT_O_TRUNC, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EACCES,
              "guest cannot overwrite existing files");

        /* 書き込み: 作って書いて閉じると VFS に残る。 */
        memcpy(stack + 128, "guest.txt", 10);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128),
                      COMPAT_O_WRONLY | COMPAT_O_CREAT | COMPAT_O_TRUNC,
                      0);
        fd = compat_syscall_dispatch_c(&r);
        check(fd >= 3, "open for write returns a fd");
        memcpy(stack + 512, "guest-data", 10);
        r = make_regs(COMPAT_SYS_WRITE, (uint64_t)fd,
                      (uint64_t)(stack + 512), 10);
        check(compat_syscall_dispatch_c(&r) == 10,
              "write to file returns 10");
        r = make_regs(COMPAT_SYS_CLOSE, (uint64_t)fd, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "close after write succeeds");
        {
            size_t glen = 0;
            const char *g = vfs_read_ptr("guest.txt", &glen);
            check(g != NULL && glen == 10 &&
                      memcmp(g, "guest-data", 10) == 0,
                  "guest file is stored in VFS after close");
        }

        /* lseek + 書き直し: 自分で作ったファイルは
         * 開き直して位置を戻し、上書きできる。 */
        memcpy(stack + 128, "guest.txt", 10);
        r = make_regs(COMPAT_SYS_OPEN, (uint64_t)(stack + 128),
                      COMPAT_O_WRONLY, 0);
        fd = compat_syscall_dispatch_c(&r);
        check(fd >= 3, "reopen own file for write");
        r = make_regs(COMPAT_SYS_LSEEK, (uint64_t)fd, 6,
                      COMPAT_SEEK_SET);
        check(compat_syscall_dispatch_c(&r) == 6,
              "lseek in write mode returns 6");
        memcpy(stack + 512, "DATA", 4);
        r = make_regs(COMPAT_SYS_WRITE, (uint64_t)fd,
                      (uint64_t)(stack + 512), 4);
        check(compat_syscall_dispatch_c(&r) == 4,
              "write at the seek position returns 4");
        r = make_regs(COMPAT_SYS_CLOSE, (uint64_t)fd, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "close after seek-write succeeds");
        {
            size_t glen = 0;
            const char *g = vfs_read_ptr("guest.txt", &glen);
            check(g != NULL && glen == 10 &&
                      memcmp(g, "guest-DATA", 10) == 0,
                  "seek-write replaced bytes in place");
        }

        /* fb_info: 窓の大きさ (640x480) が返る。 */
        r = make_regs(COMPAT_SYS_FB_INFO, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0, "fb_info returns 0");
        check(*(uint32_t *)(stack + 512) == COMPAT_FB_WIDTH &&
                  *(uint32_t *)(stack + 516) == COMPAT_FB_HEIGHT,
              "fb_info reports 640x480");

        /* fb_fill: はみ出しは窓の範囲に切り取られる。 */
        memset(fake_fb, 0, sizeof(fake_fb));
        r = make_regs5(COMPAT_SYS_FB_FILL, 630, 470, 100, 100,
                       0x112233);
        check(compat_syscall_dispatch_c(&r) == 0, "fb_fill returns 0");
        check(fake_fb[470 * COMPAT_FB_WIDTH + 630] == 0x112233 &&
                  fake_fb[479 * COMPAT_FB_WIDTH + 639] == 0x112233,
              "fb_fill painted the clipped corner");
        check(fake_fb[0] == 0, "fb_fill stayed inside the window");

        /* fb_blit: 画素がそのまま入る。 */
        {
            uint32_t px4[4] = {1, 2, 3, 4};
            memcpy(stack + 600, px4, sizeof(px4));
        }
        r = make_regs5(COMPAT_SYS_FB_BLIT, 0, 0, 2, 2,
                       (uint64_t)(stack + 600));
        check(compat_syscall_dispatch_c(&r) == 0, "fb_blit returns 0");
        check(fake_fb[0] == 1 && fake_fb[1] == 2 &&
                  fake_fb[COMPAT_FB_WIDTH] == 3 &&
                  fake_fb[COMPAT_FB_WIDTH + 1] == 4,
              "fb_blit copied the pixels");

        /* fb_flush: フックが数えられる。 */
        fake_flushes = 0;
        r = make_regs(COMPAT_SYS_FB_FLUSH, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0 &&
                  fake_flushes == 1,
              "fb_flush reaches the hook");

        /* net: 解決 → 接続 → 送受信 → 切断。 */
        memcpy(stack + 700, "host", 5);
        r = make_regs(COMPAT_SYS_NET_RESOLVE,
                      (uint64_t)(stack + 700),
                      (uint64_t)(stack + 720), 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "net_resolve returns 0");
        check(stack[720] == 10 && stack[721] == 0 &&
                  stack[722] == 2 && stack[723] == 2,
              "net_resolve wrote the address");
        r = make_regs(COMPAT_SYS_NET_CONNECT,
                      (uint64_t)(stack + 700), 8730, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "net_connect returns handle 0");
        memcpy(stack + 730, "abc", 3);
        r = make_regs(COMPAT_SYS_NET_SEND, 1,
                      (uint64_t)(stack + 730), 3);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EBADF,
              "net_send on a closed handle is EBADF");
        r = make_regs(COMPAT_SYS_NET_SEND, 0,
                      (uint64_t)(stack + 730), 3);
        check(compat_syscall_dispatch_c(&r) == 3 &&
                  fake_sent_len == 3 &&
                  memcmp(fake_sent, "abc", 3) == 0,
              "net_send delivered the bytes");
        r = make_regs(COMPAT_SYS_NET_RECV, 0,
                      (uint64_t)(stack + 740), 16);
        check(compat_syscall_dispatch_c(&r) == 5 &&
                  memcmp(stack + 740, "pong!", 5) == 0,
              "net_recv got the reply");
        r = make_regs(COMPAT_SYS_NET_CLOSE, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "net_close returns 0");
        r = make_regs(COMPAT_SYS_NET_CLOSE, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EBADF,
              "double net_close is EBADF");

        /* ext が無い文脈では ENOSYS (嘘の成功をしない)。 */
        compat_set_context(&g_test_io_noext, &img, malloc, free);
        r = make_regs5(COMPAT_SYS_FB_FILL, 0, 0, 10, 10, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "fb_fill without ext is ENOSYS");
        compat_set_context(&g_test_io, &img, malloc, free);

        /* GUI セッション呼び出し: gui フックが無い文脈では
         * ENOSYS (分離アプリでないゲストには使わせない)。 */
        r = make_regs(COMPAT_SYS_GUI_WAIT, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "gui_wait without gui io is ENOSYS");
        r = make_regs(COMPAT_SYS_GUI_TIME, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "gui_time without gui io is ENOSYS");
        r = make_regs(COMPAT_SYS_GUI_THEME, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "gui_theme without gui io is ENOSYS");
        r = make_regs(COMPAT_SYS_GUI_RECORDER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "gui_recorder without gui io is ENOSYS");
        r = make_regs(COMPAT_SYS_GUI_CAMERA,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "gui_camera without gui io is ENOSYS");
        r = make_regs(COMPAT_SYS_GUI_VIDEO,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "gui_video without gui io is ENOSYS");
        r = make_regs5(COMPAT_SYS_GUI_LINE, 0, 0, 10, 10, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "gui_line without gui io is ENOSYS");

        /* gui フックがある文脈では各呼び出しが届く。 */
        compat_set_context(&g_test_io_gui, &img, malloc, free);

        /* fb_info はセッションのサーフェス寸法を返す。 */
        r = make_regs(COMPAT_SYS_FB_INFO, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "fb_info in a session returns 0");
        check(*(uint32_t *)(stack + 512) == 800 &&
                  *(uint32_t *)(stack + 516) == 600,
              "fb_info reports the session surface 800x600");

        /* gui_time: フックの時刻がそのまま入る。 */
        memset(stack + 512, 0, 64);
        r = make_regs(COMPAT_SYS_GUI_TIME, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_time returns 0");
        {
            compat_gui_time *t =
                (compat_gui_time *)(stack + 512);
            check(t->year == 2026 && t->month == 11 &&
                      t->day == 28 && t->hour == 12 &&
                      t->minute == 34 && t->second == 56 &&
                      t->epoch == 1796000000ULL,
                  "gui_time delivers the hook's time");
        }
        /* 範囲外ポインタは EFAULT。 */
        r = make_regs(COMPAT_SYS_GUI_TIME, 0x1234, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_time with a bad pointer is EFAULT");

        /* gui_theme: フックのテーマがそのまま入る。 */
        memset(stack + 512, 0, sizeof(compat_gui_theme));
        r = make_regs(COMPAT_SYS_GUI_THEME, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_theme returns 0");
        {
            compat_gui_theme *th =
                (compat_gui_theme *)(stack + 512);
            check(th->accent == 0x4CC2FF && th->surf_w == 800 &&
                      th->surf_h == 600,
                  "gui_theme delivers the hook's theme");
        }

        /* gui_wait: イベントありなら 1、無ければ 0 を返し
         * yield 合図が立つ (ゲストの文脈保存はゲート側)。 */
        fake_gui_wait_ret = 1;
        gui_yield_pending = 0;
        r = make_regs(COMPAT_SYS_GUI_WAIT, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 1,
              "gui_wait with an event returns 1");
        check(gui_yield_pending == 0,
              "gui_wait with an event does not yield");
        fake_gui_wait_ret = 0;
        r = make_regs(COMPAT_SYS_GUI_WAIT, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_wait without an event returns 0");
        check(gui_yield_pending == 1,
              "gui_wait without an event sets the yield flag");
        gui_yield_pending = 0;

        /* gui_text_aa_w: フックの幅が返る。 */
        memcpy(stack + 512, "hello", 6);
        r = make_regs(COMPAT_SYS_GUI_TEXT_AA_W,
                      (uint64_t)(stack + 512), 0, 0);
        r.r9 = 16;
        check(compat_syscall_dispatch_c(&r) == 40,
              "gui_text_aa_w returns the hook's width");

        /* gui_text_aa_w の太字ビット: 寸法は素の値で検証し、
         * ビットはフックへそのまま渡る (幅は変わらない)。 */
        fake_gui_last_px = 0;
        r = make_regs(COMPAT_SYS_GUI_TEXT_AA_W,
                      (uint64_t)(stack + 512), 0, 0);
        r.r9 = COMPAT_GUI_TEXT_AA_BOLD | 16;
        check(compat_syscall_dispatch_c(&r) == 40,
              "gui_text_aa_w with the bold bit keeps the width");
        check(fake_gui_last_px ==
                  (COMPAT_GUI_TEXT_AA_BOLD | 16),
              "gui_text_aa_w passes the bold bit to the hook");
        /* 太字ビットだけ (寸法 0) と寸法過大は従来どおり
         * 拒否する。 */
        r = make_regs(COMPAT_SYS_GUI_TEXT_AA_W,
                      (uint64_t)(stack + 512), 0, 0);
        r.r9 = COMPAT_GUI_TEXT_AA_BOLD;
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_text_aa_w rejects a zero size with bold bit");
        r = make_regs(COMPAT_SYS_GUI_TEXT_AA_W,
                      (uint64_t)(stack + 512), 0, 0);
        r.r9 = COMPAT_GUI_TEXT_AA_BOLD | 129;
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_text_aa_w rejects an oversize with bold bit");
        /* gui_text_aa 側も太字ビットがフックへ届く。 */
        fake_gui_last_px = 0;
        r = make_regs(COMPAT_SYS_GUI_TEXT_AA,
                      1, 2, (uint64_t)(stack + 512));
        r.r10 = 0xFFFFFF;
        r.r8 = (uint64_t)-1;
        r.r9 = COMPAT_GUI_TEXT_AA_BOLD | 24;
        check(compat_syscall_dispatch_c(&r) == 40,
              "gui_text_aa with the bold bit returns the width");
        check(fake_gui_last_px ==
                  (COMPAT_GUI_TEXT_AA_BOLD | 24),
              "gui_text_aa passes the bold bit to the hook");

        /* gui_log: 文字列がフックへ届く。 */
        fake_gui_logged[0] = '\0';
        memcpy(stack + 512, "guest says hi", 14);
        r = make_regs(COMPAT_SYS_GUI_LOG, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_log returns 0");
        check(strcmp(fake_gui_logged, "guest says hi") == 0,
              "gui_log delivered the string");

        /* gui_alarm: 書き込み → 読み戻しが一致する。 */
        {
            compat_gui_alarm *a =
                (compat_gui_alarm *)(stack + 512);
            a->hour = 7;
            a->minute = 30;
            a->on = 1;
        }
        r = make_regs(COMPAT_SYS_GUI_ALARM, (uint64_t)(stack + 512),
                      1, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_alarm set returns 0");
        memset(stack + 512, 0, sizeof(compat_gui_alarm));
        r = make_regs(COMPAT_SYS_GUI_ALARM, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_alarm get returns 0");
        {
            compat_gui_alarm *a =
                (compat_gui_alarm *)(stack + 512);
            check(a->hour == 7 && a->minute == 30 && a->on == 1,
                  "gui_alarm round-trips through the hook");
        }

        /* gui_timer_watch: 期限がフックへ届く。 */
        r = make_regs(COMPAT_SYS_GUI_TIMER_WATCH, 1796003600ULL,
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_timer_watch returns 0");
        check(fake_gui_watch == 1796003600ULL,
              "gui_timer_watch delivered the deadline");

        /* gui_file_write: 名前と長さがフックへ届く。 */
        memcpy(stack + 128, "paint.bmp", 10);
        memcpy(stack + 512, "BMdata", 6);
        r = make_regs(COMPAT_SYS_GUI_FILE_WRITE,
                      (uint64_t)(stack + 128),
                      (uint64_t)(stack + 512), 6);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_file_write returns 0");
        check(strcmp(fake_gui_file_name, "paint.bmp") == 0 &&
                  fake_gui_file_len == 6,
              "gui_file_write delivered name and length");
        /* 上限超えは EINVAL。 */
        r = make_regs(COMPAT_SYS_GUI_FILE_WRITE,
                      (uint64_t)(stack + 128),
                      (uint64_t)(stack + 512),
                      COMPAT_GUI_FILE_MAX + 1);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_file_write over the cap is EINVAL");

        /* gui_file_list: フックが見つけた項目が戻る。 */
        {
            compat_gui_file_ent *e =
                (compat_gui_file_ent *)(stack + 512);
            memset(e, 0, sizeof(*e));
            memcpy(e->suffix, ".wav", 5);
            e->index = 0;
        }
        r = make_regs(COMPAT_SYS_GUI_FILE_LIST,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_file_list hit returns 0");
        {
            compat_gui_file_ent *e =
                (compat_gui_file_ent *)(stack + 512);
            check(strcmp(e->name, "melody.wav") == 0 &&
                      e->size == 1234,
                  "gui_file_list delivered name and size");
            e->index = 9;
        }
        r = make_regs(COMPAT_SYS_GUI_FILE_LIST,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOENT,
              "gui_file_list miss is ENOENT");

        /* gui_file_read: 中身がゲストへ届く。上限超えは EINVAL。 */
        memcpy(stack + 128, "contacts.txt", 13);
        r = make_regs(COMPAT_SYS_GUI_FILE_READ,
                      (uint64_t)(stack + 128),
                      (uint64_t)(stack + 512), 64);
        check(compat_syscall_dispatch_c(&r) == 9,
              "gui_file_read returns the length");
        check(memcmp(stack + 512, "Ada\t1234\n", 9) == 0,
              "gui_file_read delivered the bytes");
        r = make_regs(COMPAT_SYS_GUI_FILE_READ,
                      (uint64_t)(stack + 128),
                      (uint64_t)(stack + 512),
                      COMPAT_GUI_FILE_MAX + 1);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_file_read over the cap is EINVAL");

        /* gui_draw_image: 寸法だけが書き戻る。rot 不正は EINVAL。 */
        {
            compat_gui_image *im =
                (compat_gui_image *)(stack + 512);
            memset(im, 0, sizeof(*im));
            memcpy(im->name, "prism.bmp", 10);
            im->dw = 96;
            im->dh = 72;
            im->sw = 800;
            im->sh = 600;
        }
        r = make_regs(COMPAT_SYS_GUI_DRAW_IMAGE,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_draw_image returns 0");
        {
            compat_gui_image *im =
                (compat_gui_image *)(stack + 512);
            check(im->img_w == 640 && im->img_h == 480 &&
                      fake_gui_image_last.dw == 96 &&
                      fake_gui_image_last.sw == 800,
                  "gui_draw_image wrote back only the size");
            im->rot = 4;
        }
        r = make_regs(COMPAT_SYS_GUI_DRAW_IMAGE,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_draw_image with rot 4 is EINVAL");

        /* gui_set_wallpaper: 名前がフックへ届く。 */
        fake_gui_wallpaper_name[0] = '\0';
        memcpy(stack + 128, "prism.bmp", 10);
        r = make_regs(COMPAT_SYS_GUI_SET_WALLPAPER,
                      (uint64_t)(stack + 128), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_set_wallpaper returns 0");
        check(strcmp(fake_gui_wallpaper_name, "prism.bmp") == 0,
              "gui_set_wallpaper delivered the name");

        /* gui_audio: 状態が書き戻る。op 不正は EINVAL。 */
        {
            compat_gui_audio *a =
                (compat_gui_audio *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_AUDIO_PLAY;
            memcpy(a->name, "melody.wav", 11);
        }
        r = make_regs(COMPAT_SYS_GUI_AUDIO, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_audio returns 0");
        {
            compat_gui_audio *a =
                (compat_gui_audio *)(stack + 512);
            check(a->play_state == 1 && a->volume == 80 &&
                      a->total == 44100 && a->played == 100 &&
                      strcmp(a->track, "melody.wav") == 0 &&
                      fake_gui_audio_last.op ==
                          COMPAT_GUI_AUDIO_PLAY,
                  "gui_audio round-trips the state");
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_AUDIO, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_audio with a bad op is EINVAL");

        /* gui_notif: 件数と 1 件が書き戻る。op 不正は EINVAL。 */
        {
            compat_gui_notif *n =
                (compat_gui_notif *)(stack + 512);
            memset(n, 0, sizeof(*n));
            n->op = COMPAT_GUI_NOTIF_GET;
            n->index = 0;
        }
        r = make_regs(COMPAT_SYS_GUI_NOTIF, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_notif get returns 0");
        {
            compat_gui_notif *n =
                (compat_gui_notif *)(stack + 512);
            check(n->count == 2 && strcmp(n->time, "09:41") == 0 &&
                      strcmp(n->text, "Wallpaper set") == 0,
                  "gui_notif round-trips an entry");
            n->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_NOTIF, (uint64_t)(stack + 512),
                      0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_notif with a bad op is EINVAL");

        /* gui_recorder: 結果と状態が書き戻る。op 不正は
         * EINVAL。 */
        {
            compat_gui_recorder *a =
                (compat_gui_recorder *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_RECORDER_RECORD;
            a->secs = 2;
        }
        r = make_regs(COMPAT_SYS_GUI_RECORDER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_recorder returns 0");
        {
            compat_gui_recorder *a =
                (compat_gui_recorder *)(stack + 512);
            check(a->result == 0 && a->playing == 1 &&
                      strcmp(a->name, "rec1.wav") == 0 &&
                      strcmp(a->status, "Saved.") == 0 &&
                      fake_gui_recorder_last.op ==
                          COMPAT_GUI_RECORDER_RECORD &&
                      fake_gui_recorder_last.secs == 2,
                  "gui_recorder round-trips the result");
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_RECORDER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_recorder with a bad op is EINVAL");

        /* gui_camera: 状態とフレーム描画結果が書き戻る。 */
        {
            compat_gui_camera *a =
                (compat_gui_camera *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_CAMERA_DRAW_FRAME;
            a->dx = 9;
            a->dy = 9;
            a->dw = 558;
            a->dh = 298;
        }
        r = make_regs(COMPAT_SYS_GUI_CAMERA,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_camera returns 0");
        {
            compat_gui_camera *a =
                (compat_gui_camera *)(stack + 512);
            check(a->present == 1 && a->streaming == 1 &&
                      a->fmt_w == 640 && a->fmt_h == 480 &&
                      a->frame_drawn == 1 &&
                      fake_gui_camera_last.dw == 558,
                  "gui_camera round-trips the state");
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_CAMERA,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_camera with a bad op is EINVAL");

        /* gui_video: 状態とデコード結果が書き戻る。 */
        {
            compat_gui_video *a =
                (compat_gui_video *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_VIDEO_DRAW_FRAME;
        }
        r = make_regs(COMPAT_SYS_GUI_VIDEO,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_video returns 0");
        {
            compat_gui_video *a =
                (compat_gui_video *)(stack + 512);
            check(a->frame_count == 24 && a->frame == 3 &&
                      a->playing == 1 && a->is_pv1 == 1 &&
                      a->img_w == 320 && a->loaded == 1 &&
                      strcmp(a->name, "vid-04.pv1") == 0 &&
                      fake_gui_video_last.op ==
                          COMPAT_GUI_VIDEO_DRAW_FRAME,
                  "gui_video round-trips the state");
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_VIDEO,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_video with a bad op is EINVAL");

        /* gui_store: カタログと状態欄が書き戻る。op 不正は
         * EINVAL、範囲外ポインタは EFAULT。 */
        {
            compat_gui_store *a =
                (compat_gui_store *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_STORE_GET_CATALOG;
        }
        r = make_regs(COMPAT_SYS_GUI_STORE,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_store returns 0");
        {
            compat_gui_store *a =
                (compat_gui_store *)(stack + 512);
            check(a->count == 1 &&
                      strcmp(a->names[0], "helloapp") == 0 &&
                      strcmp(a->vers[0], "1.0") == 0 &&
                      a->installed[0] == 1 &&
                      strcmp(a->status, "Catalog loaded.") == 0 &&
                      a->app_count == 24 &&
                      strcmp(a->app_name, "Calendar") == 0 &&
                      fake_gui_store_last.op ==
                          COMPAT_GUI_STORE_GET_CATALOG,
                  "gui_store round-trips the catalog");
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_STORE,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_store with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_STORE, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_store with a bad pointer is EFAULT");

        /* gui_mail: 状態と見出しが書き戻る。op 不正と
         * 上限超のバッファは EINVAL、範囲外ポインタは
         * EFAULT。パスワード欄は構造体に無い。 */
        {
            compat_gui_mail *a =
                (compat_gui_mail *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_MAIL_GET_STATE;
        }
        r = make_regs(COMPAT_SYS_GUI_MAIL,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_mail returns 0");
        {
            compat_gui_mail *a =
                (compat_gui_mail *)(stack + 512);
            check(a->count == 2 && a->configured == 1 &&
                      strcmp(a->folder, "Inbox") == 0 &&
                      strcmp(a->folders[1], "Sent") == 0 &&
                      strcmp(a->status, "2 messages") == 0 &&
                      fake_gui_mail_last.op ==
                          COMPAT_GUI_MAIL_GET_STATE,
                  "gui_mail round-trips the state");
        }
        {
            compat_gui_mail *a =
                (compat_gui_mail *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_MAIL_GET_VIEW;
            a->index = 0;
            a->buf = (uint64_t)(stack + 4096);
            a->cap = 64;
        }
        r = make_regs(COMPAT_SYS_GUI_MAIL,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_mail view returns 0");
        {
            compat_gui_mail *a =
                (compat_gui_mail *)(stack + 512);
            check(a->len == 5 &&
                      memcmp((void *)(stack + 4096), "body!",
                             5) == 0,
                  "gui_mail view writes the body back");
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_MAIL,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_mail with a bad op is EINVAL");
        {
            compat_gui_mail *a =
                (compat_gui_mail *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_MAIL_GET_VIEW;
            a->buf = (uint64_t)(stack + 4096);
            a->cap = COMPAT_GUI_MAIL_TEXT_MAX + 1;
        }
        r = make_regs(COMPAT_SYS_GUI_MAIL,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_mail with an oversized buffer is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_MAIL, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_mail with a bad pointer is EFAULT");

        /* gui_settings: スナップショットが書き戻る。Esc の
         * KEY は exit_req を返す。op 不正は EINVAL、範囲外
         * ポインタは EFAULT。PIN は長さだけが構造体に
         * 載る (実値の欄は無い)。 */
        {
            compat_gui_settings *a =
                (compat_gui_settings *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_SETTINGS_GET_VIEW;
            a->page = 3;
            a->content_h = 1234;
        }
        r = make_regs(COMPAT_SYS_GUI_SETTINGS,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_settings returns 0");
        {
            compat_gui_settings *a =
                (compat_gui_settings *)(stack + 512);
            check(a->page == 3 && a->is_admin == 1 &&
                      a->sec_selected == 5 &&
                      strcmp(a->sec_status,
                             "Security saved.") == 0 &&
                      a->user_count == 1 &&
                      strcmp(a->user_names[0], "alice") == 0 &&
                      fake_gui_settings_last.op ==
                          COMPAT_GUI_SETTINGS_GET_VIEW &&
                      fake_gui_settings_last.content_h == 1234,
                  "gui_settings round-trips the snapshot");
        }
        {
            compat_gui_settings *a =
                (compat_gui_settings *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_SETTINGS_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_SETTINGS,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_settings key returns 0");
        {
            compat_gui_settings *a =
                (compat_gui_settings *)(stack + 512);
            check(a->exit_req == 1 &&
                      fake_gui_settings_last.code == 0x1B,
                  "gui_settings Esc asks the guest to exit");
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_SETTINGS,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_settings with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_SETTINGS, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_settings with a bad pointer is EFAULT");

        /* gui_browser: スナップショットが書き戻る。Esc の
         * KEY は exit_req を返す。GET_LINES の容量上限を
         * 超えると EINVAL、op 不正は EINVAL、範囲外
         * ポインタは EFAULT。Cookie の実値は構造体に
         * 載らない (欄が無い)。 */
        {
            compat_gui_browser *a =
                (compat_gui_browser *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_BROWSER_GET_STATE;
        }
        r = make_regs(COMPAT_SYS_GUI_BROWSER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_browser returns 0");
        {
            compat_gui_browser *a =
                (compat_gui_browser *)(stack + 512);
            check(a->state == 1 && a->tab_count == 2 &&
                      strcmp(a->title, "Example") == 0 &&
                      strcmp(a->url, "example.com") == 0 &&
                      fake_gui_browser_last.op ==
                          COMPAT_GUI_BROWSER_GET_STATE,
                  "gui_browser round-trips the snapshot");
        }
        {
            compat_gui_browser *a =
                (compat_gui_browser *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_BROWSER_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_BROWSER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_browser key returns 0");
        {
            compat_gui_browser *a =
                (compat_gui_browser *)(stack + 512);
            check(a->exit_req == 1 &&
                      fake_gui_browser_last.code == 0x1B,
                  "gui_browser Esc asks the guest to exit");
        }
        {
            compat_gui_browser *a =
                (compat_gui_browser *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_BROWSER_GET_LINES;
            a->buf = (uint64_t)(stack + 8192);
            a->cap = 64;
        }
        r = make_regs(COMPAT_SYS_GUI_BROWSER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_browser get_lines returns 0");
        {
            compat_gui_browser *a =
                (compat_gui_browser *)(stack + 512);
            check(a->len == 4 && a->count == 1 &&
                      fake_gui_browser_last.cap == 64,
                  "gui_browser get_lines copies back len/count");
            a->cap = COMPAT_GUI_BROWSER_LINES_MAX + 1;
        }
        r = make_regs(COMPAT_SYS_GUI_BROWSER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_browser get_lines over the cap is EINVAL");
        {
            compat_gui_browser *a =
                (compat_gui_browser *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_BROWSER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_browser with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_BROWSER, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_browser with a bad pointer is EFAULT");

        /* gui_terminal: 表示状態のスナップショットが
         * 書き戻る。KEY の消費判定も書き戻る。op 不正は
         * EINVAL、範囲外ポインタは EFAULT。グリッドの
         * 実体は構造体に載らない (欄が無い)。 */
        {
            compat_gui_terminal *a =
                (compat_gui_terminal *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_TERMINAL_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_TERMINAL,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_terminal returns 0");
        {
            compat_gui_terminal *a =
                (compat_gui_terminal *)(stack + 512);
            check(a->cols == 80 && a->rows == 25 &&
                      a->cursor_col == 3 && a->cursor_row == 4 &&
                      a->gen == 42 &&
                      fake_gui_terminal_last.op ==
                          COMPAT_GUI_TERMINAL_GET_VIEW,
                  "gui_terminal round-trips the view snapshot");
        }
        {
            compat_gui_terminal *a =
                (compat_gui_terminal *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_TERMINAL_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_TERMINAL,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_terminal key returns 0");
        {
            compat_gui_terminal *a =
                (compat_gui_terminal *)(stack + 512);
            check(a->consumed == 1 &&
                      fake_gui_terminal_last.code == 0x1B,
                  "gui_terminal key copies back the verdict");
        }
        {
            compat_gui_terminal *a =
                (compat_gui_terminal *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_TERMINAL,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_terminal with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_TERMINAL, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_terminal with a bad pointer is EFAULT");

        /* gui_installer: 表示状態のスナップショットが
         * 書き戻る。KEY の終了合図も書き戻る。op 不正は
         * EINVAL、範囲外ポインタは EFAULT。ディスクへの
         * 書き込み経路は構造体に無い (欄が無い)。 */
        {
            compat_gui_installer *a =
                (compat_gui_installer *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_INSTALLER_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_INSTALLER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_installer returns 0");
        {
            compat_gui_installer *a =
                (compat_gui_installer *)(stack + 512);
            check(a->step == 1 && a->has_disk == 1 &&
                      a->kind == 3 && a->sectors == 204800 &&
                      a->part_count == 1 &&
                      a->part_type[0] == 0x0C &&
                      a->part_bootable[0] == 1 &&
                      a->total_files == 128 &&
                      a->minimal_files == 12 &&
                      fake_gui_installer_last.op ==
                          COMPAT_GUI_INSTALLER_GET_VIEW,
                  "gui_installer round-trips the view snapshot");
        }
        {
            compat_gui_installer *a =
                (compat_gui_installer *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_INSTALLER_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_INSTALLER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_installer key returns 0");
        {
            compat_gui_installer *a =
                (compat_gui_installer *)(stack + 512);
            check(a->exit_req == 1 &&
                      fake_gui_installer_last.code == 0x1B,
                  "gui_installer key copies back the exit request");
        }
        {
            compat_gui_installer *a =
                (compat_gui_installer *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_INSTALLER,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_installer with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_INSTALLER, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_installer with a bad pointer is EFAULT");

        /* gui_policy: 表示状態のスナップショットが
         * 書き戻る。SAVE の合図も書き戻る。op 不正は
         * EINVAL、範囲外ポインタは EFAULT。 */
        {
            compat_gui_policy *a =
                (compat_gui_policy *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_POLICY_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_POLICY,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_policy returns 0");
        {
            compat_gui_policy *a =
                (compat_gui_policy *)(stack + 512);
            check(a->pin_min_len == 6 &&
                      a->pin_require_digit == 1 &&
                      a->lockout_attempts == 5 &&
                      a->lockout_seconds == 300 &&
                      a->guest_login == 1 &&
                      a->store_admin_only == 0 &&
                      a->auto_security == 1 &&
                      a->usb_media == 0 && a->is_admin == 1 &&
                      fake_gui_policy_last.op ==
                          COMPAT_GUI_POLICY_GET_VIEW,
                  "gui_policy round-trips the view snapshot");
        }
        {
            compat_gui_policy *a =
                (compat_gui_policy *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_POLICY_SAVE;
        }
        r = make_regs(COMPAT_SYS_GUI_POLICY,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_policy save returns 0");
        {
            compat_gui_policy *a =
                (compat_gui_policy *)(stack + 512);
            check(a->saved == 1 &&
                      fake_gui_policy_last.op ==
                          COMPAT_GUI_POLICY_SAVE,
                  "gui_policy save copies back the saved flag");
        }
        {
            compat_gui_policy *a =
                (compat_gui_policy *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_POLICY,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_policy with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_POLICY, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_policy with a bad pointer is EFAULT");

        /* gui_taskmgr: 実測スナップショットと 1 件分が
         * 書き戻る。KILL の結果も書き戻る。op 不正は
         * EINVAL、範囲外ポインタは EFAULT。 */
        {
            compat_gui_taskmgr *a =
                (compat_gui_taskmgr *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_TASKMGR_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_TASKMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_taskmgr returns 0");
        {
            compat_gui_taskmgr *a =
                (compat_gui_taskmgr *)(stack + 512);
            check(a->count == 2 && a->sel == 1 &&
                      a->uptime_sec == 3661 &&
                      a->mem_total == 512ull * 1024 * 1024 &&
                      a->mem_used == 128ull * 1024 * 1024 &&
                      a->heap_total == 8ull * 1024 * 1024 &&
                      a->heap_used == 3ull * 1024 * 1024 &&
                      fake_gui_taskmgr_last.op ==
                          COMPAT_GUI_TASKMGR_GET_VIEW,
                  "gui_taskmgr round-trips the view snapshot");
        }
        {
            compat_gui_taskmgr *a =
                (compat_gui_taskmgr *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_TASKMGR_GET_ENTRY;
            a->index = 1;
        }
        r = make_regs(COMPAT_SYS_GUI_TASKMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_taskmgr entry returns 0");
        {
            compat_gui_taskmgr *a =
                (compat_gui_taskmgr *)(stack + 512);
            check(a->app_id == 4 && a->surf_w == 1280 &&
                      a->surf_h == 800 &&
                      a->surf_bytes == 1280ull * 800 * 4 &&
                      fake_gui_taskmgr_last.index == 1,
                  "gui_taskmgr entry round-trips one session");
        }
        {
            compat_gui_taskmgr *a =
                (compat_gui_taskmgr *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_TASKMGR_KILL;
        }
        r = make_regs(COMPAT_SYS_GUI_TASKMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_taskmgr kill returns 0");
        {
            compat_gui_taskmgr *a =
                (compat_gui_taskmgr *)(stack + 512);
            check(a->killed == 1 &&
                      fake_gui_taskmgr_last.op ==
                          COMPAT_GUI_TASKMGR_KILL,
                  "gui_taskmgr kill copies back the result");
        }
        {
            compat_gui_taskmgr *a =
                (compat_gui_taskmgr *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_TASKMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_taskmgr with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_TASKMGR, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_taskmgr with a bad pointer is EFAULT");

        /* gui_auditview: 件数・検証結果と 1 件分が書き
         * 戻る。VERIFY の結果も書き戻る。op 不正は
         * EINVAL、範囲外ポインタは EFAULT。 */
        {
            compat_gui_auditview *a =
                (compat_gui_auditview *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_AUDITVIEW_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_AUDITVIEW,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_auditview returns 0");
        {
            compat_gui_auditview *a =
                (compat_gui_auditview *)(stack + 512);
            check(a->total == 3 && a->sel == 2 &&
                      a->verify_rc == 0 && a->sealed == 0 &&
                      fake_gui_auditview_last.op ==
                          COMPAT_GUI_AUDITVIEW_GET_VIEW,
                  "gui_auditview round-trips the view snapshot");
        }
        {
            compat_gui_auditview *a =
                (compat_gui_auditview *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_AUDITVIEW_GET_ENTRY;
            a->index = 2;
        }
        r = make_regs(COMPAT_SYS_GUI_AUDITVIEW,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_auditview entry returns 0");
        {
            compat_gui_auditview *a =
                (compat_gui_auditview *)(stack + 512);
            check(a->seq == 7 &&
                      strcmp(a->event, "login-ok") == 0 &&
                      strcmp(a->detail, "PIN accepted") == 0 &&
                      fake_gui_auditview_last.index == 2,
                  "gui_auditview entry round-trips one record");
        }
        {
            compat_gui_auditview *a =
                (compat_gui_auditview *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_AUDITVIEW_VERIFY;
        }
        r = make_regs(COMPAT_SYS_GUI_AUDITVIEW,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_auditview verify returns 0");
        {
            compat_gui_auditview *a =
                (compat_gui_auditview *)(stack + 512);
            check(a->verify_rc == 0 && a->total == 3 &&
                      fake_gui_auditview_last.op ==
                          COMPAT_GUI_AUDITVIEW_VERIFY,
                  "gui_auditview verify copies back the result");
        }
        {
            compat_gui_auditview *a =
                (compat_gui_auditview *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_AUDITVIEW,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_auditview with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_AUDITVIEW, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_auditview with a bad pointer is EFAULT");

        /* gui_diskmgmt: 台数・使用量と 1 台分・
         * パーティション 1 件分・同期結果・復元
         * ポイント 1 件分が書き戻る。op 不正は
         * EINVAL、範囲外ポインタは EFAULT。 */
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DISKMGMT_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_DISKMGMT,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_diskmgmt returns 0");
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            check(a->dev_count == 2 && a->installed == 1 &&
                      a->fde_state == 1 &&
                      a->file_count == 42 &&
                      a->files_bytes == 1234567 &&
                      fake_gui_diskmgmt_last.op ==
                          COMPAT_GUI_DISKMGMT_GET_VIEW,
                  "gui_diskmgmt round-trips the view snapshot");
        }
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DISKMGMT_GET_DEV;
            a->index = 0;
        }
        r = make_regs(COMPAT_SYS_GUI_DISKMGMT,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_diskmgmt device returns 0");
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            check(a->is_system == 1 &&
                      a->sectors == 2097152 &&
                      strcmp(a->kind, "ata") == 0 &&
                      strcmp(a->model, "QEMU HARDDISK") == 0,
                  "gui_diskmgmt device round-trips one disk");
        }
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DISKMGMT_GET_PART;
            a->index = 0;
        }
        r = make_regs(COMPAT_SYS_GUI_DISKMGMT,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_diskmgmt partition returns 0");
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            check(a->part_type == 0x83 &&
                      a->part_bootable == 1 &&
                      a->part_start == 2048 &&
                      a->part_sectors == 2095104,
                  "gui_diskmgmt partition round-trips");
        }
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DISKMGMT_SYNC;
        }
        r = make_regs(COMPAT_SYS_GUI_DISKMGMT,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_diskmgmt sync returns 0");
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            check(a->sync_rc == 1 &&
                      fake_gui_diskmgmt_last.op ==
                          COMPAT_GUI_DISKMGMT_SYNC,
                  "gui_diskmgmt sync copies back the result");
        }
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DISKMGMT_GET_SNAP;
            a->index = 0;
        }
        r = make_regs(COMPAT_SYS_GUI_DISKMGMT,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_diskmgmt snapshot returns 0");
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            check(strcmp(a->snap_name, "before-update") == 0 &&
                      a->snap_files == 40,
                  "gui_diskmgmt snapshot round-trips");
        }
        {
            compat_gui_diskmgmt *a =
                (compat_gui_diskmgmt *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_DISKMGMT,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_diskmgmt with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_DISKMGMT, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_diskmgmt with a bad pointer is EFAULT");

        /* gui_devmgr: 件数・内訳と 1 件分が書き戻る。
         * op 不正は EINVAL、範囲外ポインタは EFAULT。 */
        {
            compat_gui_devmgr *a =
                (compat_gui_devmgr *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DEVMGR_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_DEVMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_devmgr returns 0");
        {
            compat_gui_devmgr *a =
                (compat_gui_devmgr *)(stack + 512);
            check(a->dev_count == 30 && a->sel == 2 &&
                      a->working_count == 24 &&
                      a->nodriver_count == 3 &&
                      fake_gui_devmgr_last.op ==
                          COMPAT_GUI_DEVMGR_GET_VIEW,
                  "gui_devmgr round-trips the view snapshot");
        }
        {
            compat_gui_devmgr *a =
                (compat_gui_devmgr *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DEVMGR_GET_DEV;
            a->index = 5;
        }
        r = make_regs(COMPAT_SYS_GUI_DEVMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_devmgr device returns 0");
        {
            compat_gui_devmgr *a =
                (compat_gui_devmgr *)(stack + 512);
            check(a->state ==
                          COMPAT_GUI_DEVMGR_ST_NODRIVER &&
                      strcmp(a->category, "PCI") == 0 &&
                      strcmp(a->name, "8086:7113 SMBus") == 0 &&
                      fake_gui_devmgr_last.index == 5,
                  "gui_devmgr device round-trips one device");
        }
        {
            compat_gui_devmgr *a =
                (compat_gui_devmgr *)(stack + 512);
            memset(a, 0, sizeof(*a));
            a->op = COMPAT_GUI_DEVMGR_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_DEVMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_devmgr key returns 0");
        {
            compat_gui_devmgr *a =
                (compat_gui_devmgr *)(stack + 512);
            check(a->exit_req == 1,
                  "gui_devmgr Esc asks to exit");
        }
        {
            compat_gui_devmgr *a =
                (compat_gui_devmgr *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_DEVMGR,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_devmgr with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_DEVMGR, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_devmgr with a bad pointer is EFAULT");

        /* gui_perfmon: 実測値スナップショットが書き戻る。 */
        {
            compat_gui_perfmon *a =
                (compat_gui_perfmon *)(stack + 512);
            a->op = COMPAT_GUI_PERFMON_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_PERFMON,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_perfmon returns 0");
        {
            compat_gui_perfmon *a =
                (compat_gui_perfmon *)(stack + 512);
            check(a->cpu_count == 4 &&
                      a->session_count == 7 &&
                      a->uptime_sec == 3723 &&
                      a->mem_total ==
                          512ull * 1024 * 1024 &&
                      a->mem_used + a->mem_free ==
                          a->mem_total &&
                      a->heap_used + a->heap_free ==
                          a->heap_total &&
                      fake_gui_perfmon_last.op ==
                          COMPAT_GUI_PERFMON_GET_VIEW,
                  "gui_perfmon round-trips the measured "
                  "snapshot");
        }
        {
            compat_gui_perfmon *a =
                (compat_gui_perfmon *)(stack + 512);
            a->op = COMPAT_GUI_PERFMON_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_PERFMON,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_perfmon key returns 0");
        {
            compat_gui_perfmon *a =
                (compat_gui_perfmon *)(stack + 512);
            check(a->exit_req == 1,
                  "gui_perfmon Esc asks to exit");
        }
        {
            compat_gui_perfmon *a =
                (compat_gui_perfmon *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_PERFMON,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_perfmon with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_PERFMON, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_perfmon with a bad pointer is EFAULT");

        /* gui_prismsec: 判定サマリが書き戻る。 */
        {
            compat_gui_prismsec *a =
                (compat_gui_prismsec *)(stack + 512);
            a->op = COMPAT_GUI_PRISMSEC_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_PRISMSEC,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_prismsec returns 0");
        {
            compat_gui_prismsec *a =
                (compat_gui_prismsec *)(stack + 512);
            check(a->findings == 3 && a->warnings == 1 &&
                      a->infos == 2 &&
                      a->baseline_exists == 1 &&
                      a->scanned_files == 4 &&
                      a->audit_entries == 42 &&
                      a->chain_rc == 0 &&
                      fake_gui_prismsec_last.op ==
                          COMPAT_GUI_PRISMSEC_GET_VIEW,
                  "gui_prismsec round-trips the scan summary");
        }
        {
            compat_gui_prismsec *a =
                (compat_gui_prismsec *)(stack + 512);
            a->op = COMPAT_GUI_PRISMSEC_GET_FINDING;
            a->index = 0;
        }
        r = make_regs(COMPAT_SYS_GUI_PRISMSEC,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_prismsec finding returns 0");
        {
            compat_gui_prismsec *a =
                (compat_gui_prismsec *)(stack + 512);
            check(a->severity == 1 && a->category == 0 &&
                      strcmp(a->text,
                             "settings.txt changed") == 0,
                  "gui_prismsec finding round-trips");
        }
        {
            compat_gui_prismsec *a =
                (compat_gui_prismsec *)(stack + 512);
            a->op = COMPAT_GUI_PRISMSEC_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_PRISMSEC,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_prismsec key returns 0");
        {
            compat_gui_prismsec *a =
                (compat_gui_prismsec *)(stack + 512);
            check(a->exit_req == 1,
                  "gui_prismsec Esc asks to exit");
        }
        {
            compat_gui_prismsec *a =
                (compat_gui_prismsec *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_PRISMSEC,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_prismsec with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_PRISMSEC, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_prismsec with a bad pointer is EFAULT");

        /* gui_backup: 一覧サマリが書き戻る。 */
        {
            compat_gui_backup *a =
                (compat_gui_backup *)(stack + 512);
            a->op = COMPAT_GUI_BACKUP_GET_VIEW;
        }
        r = make_regs(COMPAT_SYS_GUI_BACKUP,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_backup returns 0");
        {
            compat_gui_backup *a =
                (compat_gui_backup *)(stack + 512);
            check(a->count == 2 && a->user_files == 7 &&
                      a->user_bytes == 12345 &&
                      fake_gui_backup_last.op ==
                          COMPAT_GUI_BACKUP_GET_VIEW,
                  "gui_backup round-trips the list summary");
        }
        {
            compat_gui_backup *a =
                (compat_gui_backup *)(stack + 512);
            a->op = COMPAT_GUI_BACKUP_GET_ENTRY;
            a->index = 0;
        }
        r = make_regs(COMPAT_SYS_GUI_BACKUP,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_backup entry returns 0");
        {
            compat_gui_backup *a =
                (compat_gui_backup *)(stack + 512);
            check(a->files == 7 && a->size == 4096 &&
                      a->content_bytes == 12345 &&
                      strcmp(a->name,
                             "backup-20261213-120000.zip") ==
                          0,
                  "gui_backup entry round-trips");
        }
        {
            compat_gui_backup *a =
                (compat_gui_backup *)(stack + 512);
            a->op = COMPAT_GUI_BACKUP_KEY;
            a->code = 0x1B;
        }
        r = make_regs(COMPAT_SYS_GUI_BACKUP,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0,
              "gui_backup key returns 0");
        {
            compat_gui_backup *a =
                (compat_gui_backup *)(stack + 512);
            check(a->exit_req == 1,
                  "gui_backup Esc asks to exit");
        }
        {
            compat_gui_backup *a =
                (compat_gui_backup *)(stack + 512);
            a->op = 99;
        }
        r = make_regs(COMPAT_SYS_GUI_BACKUP,
                      (uint64_t)(stack + 512), 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EINVAL,
              "gui_backup with a bad op is EINVAL");
        r = make_regs(COMPAT_SYS_GUI_BACKUP, 0x1000, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_EFAULT,
              "gui_backup with a bad pointer is EFAULT");

        compat_set_context(&g_test_io, &img, malloc, free);

        /* 未対応の呼び出し: -38 を返し、ログに残る。 */
        r = make_regs(999, 0, 0, 0);
        check(compat_syscall_dispatch_c(&r) == -COMPAT_ENOSYS,
              "unknown call returns ENOSYS");
        check(g_unsupported_count == 1 && g_last_unsupported == 999,
              "unsupported call is logged");

        /* exit: 合図が立ち、終了コードが残る。 */
        r = make_regs(COMPAT_SYS_EXIT, 42, 0, 0);
        check(compat_syscall_dispatch_c(&r) == 0, "exit returns 0");
        check(compat_exit_pending == 1, "exit sets the pending flag");
        check(compat_exit_code == 42, "exit code is kept");
        compat_reset_state();
        check(compat_exit_pending == 0, "reset clears the exit flag");

        compat_clear_ranges();
        compat_set_context(NULL, NULL, NULL, NULL);
    }
    compat_free_image(&img, free);
    check(img.seg_base[0] == NULL && img.brk_base == NULL,
          "free clears the image");

    printf("compat tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
