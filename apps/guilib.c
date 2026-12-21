/* PrismOS — 分離アプリ用ライブラリの実装 (ゲスト側)。 */
#include "guilib.h"

gui_theme g_theme;

/* 引数は rdi/rsi/rdx/r10/r8/r9 の順 (呼び出し規約の
 * 位置が固定でなければならないので、レジスタ指定付き
 * 変数で組み立てる)。 */
static long gui_call(long nr, uint64_t a, uint64_t b, uint64_t c,
                     uint64_t d, uint64_t e, uint64_t f) {
    long ret;
    register uint64_t r10 __asm__("r10") = d;
    register uint64_t r8 __asm__("r8") = e;
    register uint64_t r9 __asm__("r9") = f;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(nr), "D"(a), "S"(b), "d"(c), "r"(r10),
                       "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}

void gui_exit(int code) {
    gui_call(SYS_EXIT, (uint64_t)code, 0, 0, 0, 0, 0);
    for (;;) {
        __asm__ volatile("hlt");
    }
}

void gui_wait_event(gui_event *ev) {
    gui_call(SYS_GUI_WAIT, 0, 0, 0, 0, 0, 0);
    const volatile gui_event *mb =
        (const volatile gui_event *)(uintptr_t)GUI_MAILBOX_VA;
    ev->type = mb->type;
    ev->code = mb->code;
    ev->x = mb->x;
    ev->y = mb->y;
    ev->w = mb->w;
    ev->h = mb->h;
}

void gui_now(gui_time *t) {
    if (gui_call(SYS_GUI_TIME, (uint64_t)(uintptr_t)t, 0, 0, 0, 0,
                 0) != 0) {
        g_memset(t, 0, sizeof(*t));
    }
}

void gui_theme_refresh(void) {
    gui_call(SYS_GUI_THEME, (uint64_t)(uintptr_t)&g_theme, 0, 0, 0,
             0, 0);
}

void gui_log(const char *s) {
    gui_call(SYS_GUI_LOG, (uint64_t)(uintptr_t)s, 0, 0, 0, 0, 0);
}

void gui_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
              uint32_t rgb) {
    gui_call(SYS_FB_FILL, x, y, w, h, rgb, 0);
}

void gui_fill_round(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t r, uint32_t rgb) {
    gui_call(SYS_GUI_FILL_ROUND, x, y, w, h, r, rgb);
}

void gui_stroke_round(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                      uint32_t r, uint32_t rgb) {
    gui_call(SYS_GUI_STROKE_ROUND, x, y, w, h, r, rgb);
}

void gui_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
              uint32_t rgb) {
    gui_call(SYS_GUI_LINE, (uint64_t)(uint32_t)x0,
             (uint64_t)(uint32_t)y0, (uint64_t)(uint32_t)x1,
             (uint64_t)(uint32_t)y1, rgb, 0);
}

uint32_t gui_text_aa(uint32_t x, uint32_t y, const char *s,
                     uint32_t fg, int32_t bg, uint32_t px) {
    long w = gui_call(SYS_GUI_TEXT_AA, x, y,
                      (uint64_t)(uintptr_t)s, fg,
                      (uint64_t)(int64_t)bg, px);
    return w < 0 ? 0 : (uint32_t)w;
}

uint32_t gui_text_aa_w(const char *s, uint32_t px) {
    long w = gui_call(SYS_GUI_TEXT_AA_W,
                      (uint64_t)(uintptr_t)s, 0, 0, 0, 0, px);
    return w < 0 ? 0 : (uint32_t)w;
}

uint32_t gui_text_aa_b(uint32_t x, uint32_t y, const char *s,
                       uint32_t fg, int32_t bg, uint32_t px,
                       int bold) {
    if (bold) {
        px |= GUI_TEXT_AA_BOLD;
    }
    return gui_text_aa(x, y, s, fg, bg, px);
}

uint32_t gui_text_aa_w_b(const char *s, uint32_t px, int bold) {
    if (bold) {
        px |= GUI_TEXT_AA_BOLD;
    }
    return gui_text_aa_w(s, px);
}

uint32_t gui_text_small(uint32_t x, uint32_t y, const char *s,
                        uint32_t fg, int32_t bg) {
    return gui_text_aa(x, y, s, fg, bg, g_theme.aa_body_px);
}

void gui_clear(uint32_t rgb) {
    gui_fill(0, 0, g_theme.surf_w, g_theme.surf_h, rgb);
}

int gui_hover(int x, int y, int w, int h) {
    return g_theme.mouse_x >= x && g_theme.mouse_x < x + w &&
           g_theme.mouse_y >= y && g_theme.mouse_y < y + h;
}

int gui_file_write(const char *name, const void *data, size_t len) {
    return gui_call(SYS_GUI_FILE_WRITE, (uint64_t)(uintptr_t)name,
                    (uint64_t)(uintptr_t)data, len, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_alarm_get(gui_alarm *a) {
    return gui_call(SYS_GUI_ALARM, (uint64_t)(uintptr_t)a, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_alarm_set(const gui_alarm *a) {
    return gui_call(SYS_GUI_ALARM, (uint64_t)(uintptr_t)a, 1, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_timer_watch(uint64_t deadline_epoch) {
    return gui_call(SYS_GUI_TIMER_WATCH, deadline_epoch, 0, 0, 0, 0,
                    0) == 0
               ? 0
               : -1;
}

int gui_file_list(const char *suffix, uint32_t index,
                  gui_file_ent *out) {
    g_memset(out, 0, sizeof(*out));
    size_t p = 0;
    while (suffix[p] != '\0' && p + 1 < sizeof(out->suffix)) {
        out->suffix[p] = suffix[p];
        p++;
    }
    out->suffix[p] = '\0';
    out->index = index;
    return gui_call(SYS_GUI_FILE_LIST, (uint64_t)(uintptr_t)out, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

long gui_file_read(const char *name, void *buf, size_t cap) {
    return gui_call(SYS_GUI_FILE_READ, (uint64_t)(uintptr_t)name,
                    (uint64_t)(uintptr_t)buf, cap, 0, 0, 0);
}

int gui_draw_image(gui_image *req) {
    return gui_call(SYS_GUI_DRAW_IMAGE, (uint64_t)(uintptr_t)req, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_set_wallpaper(const char *name) {
    return gui_call(SYS_GUI_SET_WALLPAPER,
                    (uint64_t)(uintptr_t)name, 0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_audio(gui_audio_io *a) {
    return gui_call(SYS_GUI_AUDIO, (uint64_t)(uintptr_t)a, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_notif(gui_notif_io *n) {
    return gui_call(SYS_GUI_NOTIF, (uint64_t)(uintptr_t)n, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_recorder(gui_recorder_io *a) {
    return gui_call(SYS_GUI_RECORDER, (uint64_t)(uintptr_t)a, 0, 0,
                    0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_camera(gui_camera_io *a) {
    return gui_call(SYS_GUI_CAMERA, (uint64_t)(uintptr_t)a, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_video(gui_video_io *a) {
    return gui_call(SYS_GUI_VIDEO, (uint64_t)(uintptr_t)a, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

/* 戻り値は呼び出しの結果そのまま (0 = 成功、負は
 * エラー番号: -13 = 保護ファイル)。 */
int gui_files(gui_files_io *a) {
    return (int)gui_call(SYS_GUI_FILES, (uint64_t)(uintptr_t)a, 0,
                         0, 0, 0, 0);
}

int gui_ime(gui_ime_io *a) {
    return gui_call(SYS_GUI_IME, (uint64_t)(uintptr_t)a, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_store(gui_store_io *a) {
    return gui_call(SYS_GUI_STORE, (uint64_t)(uintptr_t)a, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_mail(gui_mail_io *a) {
    return gui_call(SYS_GUI_MAIL, (uint64_t)(uintptr_t)a, 0, 0, 0,
                    0, 0) == 0
               ? 0
               : -1;
}

int gui_settings(gui_settings_io *a) {
    return gui_call(SYS_GUI_SETTINGS, (uint64_t)(uintptr_t)a, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_browser(gui_browser_io *a) {
    return gui_call(SYS_GUI_BROWSER, (uint64_t)(uintptr_t)a, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_terminal(gui_terminal_io *a) {
    return gui_call(SYS_GUI_TERMINAL, (uint64_t)(uintptr_t)a, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_installer(gui_installer_io *a) {
    return gui_call(SYS_GUI_INSTALLER, (uint64_t)(uintptr_t)a, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_policy(gui_policy_io *a) {
    return gui_call(SYS_GUI_POLICY, (uint64_t)(uintptr_t)a, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_taskmgr(gui_taskmgr_io *a) {
    return gui_call(SYS_GUI_TASKMGR, (uint64_t)(uintptr_t)a, 0,
                    0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_auditview(gui_auditview_io *a) {
    return gui_call(SYS_GUI_AUDITVIEW, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_diskmgmt(gui_diskmgmt_io *a) {
    return gui_call(SYS_GUI_DISKMGMT, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_devmgr(gui_devmgr_io *a) {
    return gui_call(SYS_GUI_DEVMGR, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_perfmon(gui_perfmon_io *a) {
    return gui_call(SYS_GUI_PERFMON, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_prismsec(gui_prismsec_io *a) {
    return gui_call(SYS_GUI_PRISMSEC, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_backup(gui_backup_io *a) {
    return gui_call(SYS_GUI_BACKUP, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_prismv(gui_prismv_io *a) {
    return gui_call(SYS_GUI_PRISMV, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_archive(gui_archive_io *a) {
    return gui_call(SYS_GUI_ARCHIVE, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_apiclient(gui_apiclient_io *a) {
    return gui_call(SYS_GUI_APICLIENT,
                    (uint64_t)(uintptr_t)a, 0, 0, 0, 0,
                    0) == 0
               ? 0
               : -1;
}

int gui_startup(gui_startup_io *a) {
    return gui_call(SYS_GUI_STARTUP, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_uninstaller(gui_uninstaller_io *a) {
    return gui_call(SYS_GUI_UNINSTALLER, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_diskusage(gui_diskusage_io *a) {
    return gui_call(SYS_GUI_DISKUSAGE, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_filesearch(gui_filesearch_io *a) {
    return gui_call(SYS_GUI_FILESEARCH, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_dupfinder(gui_dupfinder_io *a) {
    return gui_call(SYS_GUI_DUPFINDER, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_shredder(gui_shredder_io *a) {
    return gui_call(SYS_GUI_SHREDDER, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0
               ? 0
               : -1;
}

int gui_sysinfo(gui_sysinfo_io *a) {
    return gui_call(SYS_GUI_SYSINFO, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_fontmgr(gui_fontmgr_io *a) {
    return gui_call(SYS_GUI_FONTMGR, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_scheduler(gui_scheduler_io *a) {
    return gui_call(SYS_GUI_SCHEDULER, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_cliphist(gui_cliphist_io *a) {
    return gui_call(SYS_GUI_CLIPHIST, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_vault(gui_vault_io *a) {
    return gui_call(SYS_GUI_VAULT, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_pwgen(gui_pwgen_io *a) {
    return gui_call(SYS_GUI_PWGEN, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_filecrypt(gui_filecrypt_io *a) {
    return gui_call(SYS_GUI_FILECRYPT, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_totpapp(gui_totpapp_io *a) {
    return gui_call(SYS_GUI_TOTPAPP, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_certmgr(gui_certmgr_io *a) {
    return gui_call(SYS_GUI_CERTMGR, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_firewall(gui_firewall_io *a) {
    return gui_call(SYS_GUI_FIREWALL, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_seccheck(gui_seccheck_io *a) {
    return gui_call(SYS_GUI_SECCHECK, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_usbkey(gui_usbkey_io *a) {
    return gui_call(SYS_GUI_USBKEY, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_auditreport(gui_auditreport_io *a) {
    return gui_call(SYS_GUI_AUDITREPORT,
                    (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_secnotes(gui_secnotes_io *a) {
    return gui_call(SYS_GUI_SECNOTES,
                    (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_vnc(gui_vnc_io *a) {
    return gui_call(SYS_GUI_VNC, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_ftp(gui_ftp_io *a) {
    return gui_call(SYS_GUI_FTP, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_speed(gui_speed_io *a) {
    return gui_call(SYS_GUI_SPEED, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_portscan(gui_portscan_io *a) {
    return gui_call(SYS_GUI_PORTSCAN, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_dnslook(gui_dnslook_io *a) {
    return gui_call(SYS_GUI_DNSLOOK, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_wol(gui_wol_io *a) {
    return gui_call(SYS_GUI_WOL, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_share(gui_share_io *a) {
    return gui_call(SYS_GUI_SHARE, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_traffic(gui_traffic_io *a) {
    return gui_call(SYS_GUI_TRAFFIC, (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_download(gui_download_io *a) {
    return gui_call(SYS_GUI_DOWNLOAD,
                    (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_connlist(gui_connlist_io *a) {
    return gui_call(SYS_GUI_CONNLIST,
                    (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_screc(gui_screc_io *a) {
    return gui_call(SYS_GUI_SCREC,
                    (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_shotedit(gui_shotedit_io *a) {
    return gui_call(SYS_GUI_SHOTEDIT,
                    (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int gui_a11y(gui_a11y_io *a) {
    return gui_call(SYS_GUI_A11Y,
                    (uint64_t)(uintptr_t)a,
                    0, 0, 0, 0, 0) == 0 ? 0 : -1;
}

long gui_textclip_get(char *buf, size_t cap) {
    static gui_textclip_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_TEXTCLIP_GET;
    if (gui_call(SYS_GUI_TEXTCLIP, (uint64_t)(uintptr_t)&io, 0, 0,
                 0, 0, 0) != 0) {
        return -1;
    }
    size_t n = io.len;
    if (n >= cap) {
        n = cap > 0 ? cap - 1 : 0;
    }
    for (size_t i = 0; i < n; i++) {
        buf[i] = io.text[i];
    }
    if (cap > 0) {
        buf[n] = '\0';
    }
    return (long)n;
}

int gui_textclip_set(const char *text, size_t len, uint32_t note) {
    static gui_textclip_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_TEXTCLIP_SET;
    io.note = note;
    if (len > GUI_TEXTCLIP_MAX) {
        len = GUI_TEXTCLIP_MAX;
    }
    for (size_t i = 0; i < len; i++) {
        io.text[i] = text[i];
    }
    io.text[len] = '\0';
    return gui_call(SYS_GUI_TEXTCLIP, (uint64_t)(uintptr_t)&io, 0, 0,
                    0, 0, 0) == 0
               ? 0
               : -1;
}

/* ---- 小物 ---- */

size_t g_strlen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

void g_strcpy(char *dst, const char *src) {
    while (*src != '\0') {
        *dst++ = *src++;
    }
    *dst = '\0';
}

char *g_strcat(char *dst, const char *src) {
    char *p = dst + g_strlen(dst);
    g_strcpy(p, src);
    return dst;
}

char *g_append_u32(char *dst, uint32_t v) {
    char rev[10];
    int n = 0;
    if (v == 0) {
        rev[n++] = '0';
    }
    while (v > 0) {
        rev[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) {
        *dst++ = rev[--n];
    }
    *dst = '\0';
    return dst;
}

char *g_append_2digit(char *dst, uint32_t v) {
    dst[0] = (char)('0' + (v / 10) % 10);
    dst[1] = (char)('0' + v % 10);
    dst[2] = '\0';
    return dst + 2;
}

int g_weekday(int year, int month, int day) {
    /* Zeller (kernel/rtc.c と同じ)。0 = 日曜。 */
    int y = year;
    int m = month;
    if (m < 3) {
        m += 12;
        y -= 1;
    }
    int k = y % 100;
    int j = y / 100;
    int h = (day + (13 * (m + 1)) / 5 + k + k / 4 + j / 4 + 5 * j) % 7;
    return (h + 6) % 7;
}

int g_days_in_month(int year, int month) {
    static const int days[12] = {31, 28, 31, 30, 31, 30,
                                 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return 30;
    }
    if (month == 2) {
        int leap = (year % 4 == 0 && year % 100 != 0) ||
                   (year % 400 == 0);
        return leap ? 29 : 28;
    }
    return days[month - 1];
}

void *g_memset(void *dst, int v, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) {
        p[i] = (uint8_t)v;
    }
    return dst;
}

void *g_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
    return dst;
}

/* libc 名の別名 (コンパイラが自動で呼ぶことがある)。 */
void *memset(void *dst, int v, size_t n) {
    return g_memset(dst, v, n);
}
void *memcpy(void *dst, const void *src, size_t n) {
    return g_memcpy(dst, src, n);
}
size_t strlen(const char *s) {
    return g_strlen(s);
}

/* 入口: スタックの argc/argv は使わない。 */
__attribute__((used)) void _start(void) {
    app_main();
    gui_exit(0);
}
