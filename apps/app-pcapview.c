/* PrismOS — パケット解析ビューアー (分離ゲスト)
 *
 * 110 本プログラム第 30 弾。純ロジック型の分離
 * ゲストで、新規 GUI syscall は使わない。pcap と
 * Ethernet / ARP / IPv4 / IPv6 / ICMP / TCP / UDP /
 * DNS / HTTP / TLS / DHCP の解析は kernel/pcapcore.c
 * を取り込んで使い、ファイル読み取りはファイル
 * syscall、IME は F9 橋渡し、コピー / 貼り付けは
 * クリップボード syscall を使う。開くと組み込みの
 * sample.pcap を表示する (無ければ空の状態)。
 *
 * できること:
 *   パケット一覧 (番号・時刻・送信元・宛先・
 *   プロトコル・長さ・要約)、選択パケットの詳細
 *   ツリー (各層のフィールドとチェックサム検証
 *   結果)、16 進ダンプ、表示フィルタ (プロトコル /
 *   port / host / src / dst / 自由文字列の AND)、
 *   プロトコル統計と通信先の集計、要約行のコピー。
 *
 * やらないこと (画面にも表示):
 *   ライブキャプチャはしない。ゲストへ生フレームを
 *   渡す委譲経路が無く、受信はシェル側で完結して
 *   いるため、pcap ファイルの読み込み専用とする。
 *   TCP ストリーム再構成・断片の再組み立て・暗号化
 *   ペイロードの復号・pcapng 形式も対象外。
 *   リンク種別は Ethernet / 生 IP / ループバック
 *   のみで、それ以外は理由を出して拒否する。
 *
 * 上限 (画面にも表示し、超過時は理由を出して
 * 拒否する。黙って切り捨てない): ファイル
 * 262144 バイト、保持パケット 768 件 (超えた分は
 * 件数だけ数えてその旨を表示)、ファイル一覧
 * 256 件、クリップボード 1023 バイト。保護
 * ファイルは一覧に明示して開けない (ファイル
 * syscall 側でも拒否)。切り捨てられたパケットと
 * 壊れたレコードは明示する。
 */
#include "guilib.h"

#include "../kernel/pcapcore.h"
#include "../kernel/pcapcore.c"

#define PCAP_FILE_CAP 262144
#define MAX_PKTS 768
#define MAX_ENT 256
#define NAME_CAP 64
#define FILTER_CAP 128
#define DETAIL_MAX 56

#define K_CTRL_C 0xB2
#define K_CTRL_V 0xA2
#define K_SHIFT_TAB 0x96
#define K_HOME 0x97
#define K_END 0x98
/* Alt+英字は 0xD2 + (英字 - 'a')。 */
#define K_ALT_C (0xD2 + ('c' - 'a'))
#define K_ALT_F (0xD2 + ('f' - 'a'))
#define K_ALT_O (0xD2 + ('o' - 'a'))
#define K_ALT_S (0xD2 + ('s' - 'a'))

enum { FOCUS_LIST = 0, FOCUS_FILTER, FOCUS_DETAIL,
       FOCUS_HEX };

static uint8_t file_buf[PCAP_FILE_CAP];
static int file_len;
static int loaded;
static char file_name[NAME_CAP];
static pcap_info info;
static pcap_pkt pkts[MAX_PKTS];
static int npkts;      /* 保持している件数 */
static int total_pkts; /* ファイル内の総件数 */
static pcap_stats stats;

static char filter_text[FILTER_CAP];
static pcap_filter filter;
static int matched_idx[MAX_PKTS];
static int matched;
static int sel;        /* matched 内の位置 */
static int list_scroll;
static int detail_scroll;
static int hex_scroll;
static int show_stats;
static int focus_pane = FOCUS_LIST;

static char detail_lines[DETAIL_MAX][160];
static int detail_count;

static char status[256];
static gui_ime_io ime;
static int ime_panel_x;
static int ime_panel_y;
static int ime_panel_w;
static int ime_panel_rows;

static int picker_open;
static char ent_name[MAX_ENT][NAME_CAP];
static uint32_t ent_size[MAX_ENT];
static int ent_count;
static int ent_total;
static int pick_sel;
static int pick_scroll;
static char pick_filter[FILTER_CAP];
static int filter_editing;

#define BTN_COUNT 5
static int geo_btn_x[BTN_COUNT];
static int geo_btn_w[BTN_COUNT];
static int geo_btn_y;
static int geo_btn_h;
static int geo_filter_x, geo_filter_y, geo_filter_w;
static int geo_filter_h;
static int geo_list_x, geo_list_y, geo_list_w, geo_list_h;
static int geo_list_row_y, geo_list_vis;
static int geo_pick_x, geo_pick_y, geo_pick_w, geo_pick_h;
static int geo_pick_row_y, geo_pick_vis;

#define COL_ERR_FG 0xB03030u
#define COL_WARN_FG 0xC05030u

/* ---- 小物 ---- */

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void app_str(char *dst, size_t cap,
                       const char *src) {
    size_t p = g_strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && p + 1 < cap) {
        dst[p++] = src[i++];
    }
    dst[p] = '\0';
}

static void append_num(char *dst, size_t cap, int64_t v) {
    char rev[24];
    int n = 0;
    if (v < 0) {
        app_str(dst, cap, "-");
        v = -v;
    }
    if (v == 0) {
        app_str(dst, cap, "0");
        return;
    }
    while (v > 0 && n < 23) {
        rev[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    char out[24];
    int i = 0;
    while (n > 0) {
        out[i++] = rev[--n];
    }
    out[i] = '\0';
    app_str(dst, cap, out);
}

static void app_hex(char *dst, size_t cap, uint32_t v,
                       int digits) {
    static const char hexd[] = "0123456789abcdef";
    char out[12];
    int i = 0;
    out[i++] = '0';
    out[i++] = 'x';
    for (int k = digits - 1; k >= 0; k--) {
        out[i++] = hexd[(v >> (k * 4)) & 0xF];
    }
    out[i] = '\0';
    app_str(dst, cap, out);
}

static int str_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

static int app_contains_ci(const char *hay, const char *needle) {
    size_t hn = g_strlen(hay);
    size_t nn = g_strlen(needle);
    if (nn == 0) {
        return 1;
    }
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t j = 0;
        while (j < nn) {
            int a = (uint8_t)hay[i + j];
            int b = (uint8_t)needle[j];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) {
                break;
            }
            j++;
        }
        if (j == nn) {
            return 1;
        }
    }
    return 0;
}

static void set_status(const char *en, const char *ja) {
    copy_str(status, sizeof(status), L(en, ja));
}

static int u8_prev(const char *s, int pos) {
    if (pos <= 0) {
        return 0;
    }
    int p = pos - 1;
    while (p > 0 && ((uint8_t)s[p] & 0xC0) == 0x80) {
        p--;
    }
    return p;
}

/* UI 表示用の保護判定。最終判定はシェル側の
 * ファイル syscall が行う (同じ一覧)。 */
static int name_protected(const char *name) {
    static const char *const names[] = {
        ".account", "settings.txt", "allowlist.txt",
        "audit.log", "remote.conf", "remote.lock",
        "mail.conf", "bio.db", "pqkem.key", "pqsign.key",
        "security.baseline", "fw.txt",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]);
         i++) {
        if (str_eq(name, names[i])) {
            return 1;
        }
    }
    size_t n = g_strlen(name);
    if (n >= 4 && str_eq(name + n - 4, ".key")) {
        return 1;
    }
    return 0;
}

static const pcap_pkt *current_pkt(void) {
    if (!loaded || sel < 0 || sel >= matched) {
        return NULL;
    }
    return &pkts[matched_idx[sel]];
}

/* 時刻を「秒.小数部」で整形する (先頭パケット基準
 * ではなく絶対秒。短く保つため下位だけ出す)。 */
static void format_time(const pcap_pkt *p, char *out,
                        size_t cap) {
    out[0] = '\0';
    append_num(out, cap, (int64_t)p->ts_sec);
    app_str(out, cap, ".");
    uint32_t frac = p->ts_frac;
    if (info.nano) {
        frac /= 1000;
    }
    char part[8];
    part[0] = (char)('0' + (frac / 100000) % 10);
    part[1] = (char)('0' + (frac / 10000) % 10);
    part[2] = (char)('0' + (frac / 1000) % 10);
    part[3] = (char)('0' + (frac / 100) % 10);
    part[4] = (char)('0' + (frac / 10) % 10);
    part[5] = (char)('0' + frac % 10);
    part[6] = '\0';
    app_str(out, cap, part);
}

/* ---- 詳細ツリー ---- */

static void detail_add(const char *line) {
    if (detail_count < DETAIL_MAX) {
        copy_str(detail_lines[detail_count],
                 sizeof(detail_lines[0]), line);
        detail_count++;
    }
}

static void detail_kv(const char *indent, const char *key,
                      const char *val) {
    char line[160];
    line[0] = '\0';
    app_str(line, sizeof(line), indent);
    app_str(line, sizeof(line), key);
    app_str(line, sizeof(line), ": ");
    app_str(line, sizeof(line), val);
    detail_add(line);
}

static void detail_num(const char *indent, const char *key,
                       int64_t v) {
    char val[32];
    val[0] = '\0';
    append_num(val, sizeof(val), v);
    detail_kv(indent, key, val);
}

static const char *cksum_label(int v) {
    if (v < 0) {
        return L("n/a", "対象外");
    }
    return v ? L("correct", "正常") : L("INCORRECT", "不正");
}

static void build_detail(void) {
    detail_count = 0;
    const pcap_pkt *p = current_pkt();
    if (p == NULL) {
        detail_add(L("(no packet selected)",
                     "(パケット未選択)"));
        return;
    }
    char line[160];
    char val[96];
    line[0] = '\0';
    app_str(line, sizeof(line), L("Frame ", "フレーム "));
    append_num(line, sizeof(line), (int64_t)p->index);
    app_str(line, sizeof(line), ": ");
    append_num(line, sizeof(line), (int64_t)p->wirelen);
    app_str(line, sizeof(line), L(" bytes on wire, ",
                                     " バイト (実長), "));
    append_num(line, sizeof(line), (int64_t)p->caplen);
    app_str(line, sizeof(line),
               L(" bytes captured", " バイト記録"));
    detail_add(line);
    format_time(p, val, sizeof(val));
    detail_kv("  ", L("Time", "時刻"), val);
    if (p->truncated) {
        detail_add(L("  [truncated in file]",
                     "  [ファイル内で切り捨て]"));
    }
    if (p->malformed[0] != '\0') {
        line[0] = '\0';
        app_str(line, sizeof(line),
                   L("  [malformed: ", "  [破損: "));
        app_str(line, sizeof(line), p->malformed);
        app_str(line, sizeof(line), "]");
        detail_add(line);
    }
    if (p->has_eth) {
        detail_add(L("Ethernet", "Ethernet"));
        pcap_format_mac(p->eth_dst, val, sizeof(val));
        detail_kv("  ", L("Destination", "宛先"), val);
        pcap_format_mac(p->eth_src, val, sizeof(val));
        detail_kv("  ", L("Source", "送信元"), val);
        if (p->vlan >= 0) {
            detail_num("  ", "VLAN", p->vlan);
        }
        val[0] = '\0';
        app_hex(val, sizeof(val), p->ethertype, 4);
        detail_kv("  ", "EtherType", val);
    }
    if (p->proto == PCAP_PROTO_ARP) {
        detail_add("ARP");
        detail_kv("  ", L("Operation", "操作"),
                  p->arp_op == 1 ? L("request", "要求")
                  : p->arp_op == 2 ? L("reply", "応答")
                                   : "?");
        pcap_format_mac(p->arp_sha, val, sizeof(val));
        detail_kv("  ", L("Sender MAC", "送信者 MAC"), val);
        pcap_format_ipv4(p->arp_spa, val, sizeof(val));
        detail_kv("  ", L("Sender IP", "送信者 IP"), val);
        pcap_format_mac(p->arp_tha, val, sizeof(val));
        detail_kv("  ", L("Target MAC", "対象 MAC"), val);
        pcap_format_ipv4(p->arp_tpa, val, sizeof(val));
        detail_kv("  ", L("Target IP", "対象 IP"), val);
    }
    if (p->ip_ver != 0) {
        detail_add(p->ip_ver == 4 ? "IPv4" : "IPv6");
        detail_kv("  ", L("Source", "送信元"), p->src_str);
        detail_kv("  ", L("Destination", "宛先"), p->dst_str);
        detail_num("  ",
                   p->ip_ver == 4 ? "TTL" : L("Hop limit",
                                              "ホップ上限"),
                   p->ttl);
        detail_num("  ", L("Protocol", "プロトコル番号"),
                   p->ip_proto);
        detail_num("  ", L("Total length", "全長"),
                   (int64_t)p->ip_len);
        if (p->ip_ver == 4) {
            val[0] = '\0';
            app_hex(val, sizeof(val), p->ip_id, 4);
            detail_kv("  ", L("Identification", "識別子"),
                      val);
            detail_kv("  ",
                      L("Header checksum",
                        "ヘッダチェックサム"),
                      cksum_label(p->cksum_ip));
        }
        if (p->frag_off >= 0) {
            detail_num("  ", L("Fragment offset",
                               "断片オフセット"),
                       (int64_t)p->frag_off * 8);
            detail_kv("  ", L("More fragments", "後続断片"),
                      p->more_frag ? L("yes", "あり")
                                   : L("no", "なし"));
        }
    }
    if (p->ip_proto == 6 && p->ip_ver != 0 &&
        p->frag_off <= 0) {
        detail_add("TCP");
        detail_num("  ", L("Source port", "送信元ポート"),
                   p->src_port);
        detail_num("  ", L("Destination port", "宛先ポート"),
                   p->dst_port);
        detail_num("  ", L("Sequence", "順序番号"),
                   (int64_t)p->tcp_seq);
        detail_num("  ", L("Acknowledgment", "確認応答"),
                   (int64_t)p->tcp_ack);
        val[0] = '\0';
        if (p->tcp_flags & 0x02) app_str(val, sizeof(val), "SYN ");
        if (p->tcp_flags & 0x10) app_str(val, sizeof(val), "ACK ");
        if (p->tcp_flags & 0x01) app_str(val, sizeof(val), "FIN ");
        if (p->tcp_flags & 0x04) app_str(val, sizeof(val), "RST ");
        if (p->tcp_flags & 0x08) app_str(val, sizeof(val), "PSH ");
        if (p->tcp_flags & 0x20) app_str(val, sizeof(val), "URG ");
        if (val[0] == '\0') {
            copy_str(val, sizeof(val), "(none)");
        }
        detail_kv("  ", L("Flags", "フラグ"), val);
        detail_num("  ", L("Window", "ウィンドウ"),
                   p->tcp_win);
        detail_kv("  ", L("Checksum", "チェックサム"),
                  cksum_label(p->cksum_l4));
        detail_num("  ", L("Payload", "ペイロード"),
                   (int64_t)p->payload_len);
    }
    if (p->ip_proto == 17 && p->ip_ver != 0 &&
        p->frag_off <= 0) {
        detail_add("UDP");
        detail_num("  ", L("Source port", "送信元ポート"),
                   p->src_port);
        detail_num("  ", L("Destination port", "宛先ポート"),
                   p->dst_port);
        detail_num("  ", L("Length", "長さ"), p->udp_len);
        detail_kv("  ", L("Checksum", "チェックサム"),
                  cksum_label(p->cksum_l4));
        detail_num("  ", L("Payload", "ペイロード"),
                   (int64_t)p->payload_len);
    }
    if ((p->ip_proto == 1 || p->ip_proto == 58) &&
        p->ip_ver != 0) {
        detail_add(p->ip_proto == 58 ? "ICMPv6" : "ICMP");
        line[0] = '\0';
        app_str(line, sizeof(line), "  ");
        app_str(line, sizeof(line),
                   pcap_icmp_name(p->ip_proto == 58,
                                  p->icmp_type));
        detail_add(line);
        detail_num("  ", L("Type", "種別"), p->icmp_type);
        detail_num("  ", L("Code", "コード"), p->icmp_code);
        detail_kv("  ", L("Checksum", "チェックサム"),
                  cksum_label(p->cksum_l4));
    }
    if (p->proto == PCAP_PROTO_DNS) {
        detail_add("DNS");
        val[0] = '\0';
        app_hex(val, sizeof(val), p->dns_id, 4);
        detail_kv("  ", L("Transaction ID", "取引 ID"), val);
        detail_kv("  ", L("Kind", "種別"),
                  p->dns_qr ? L("response", "応答")
                            : L("query", "問い合わせ"));
        detail_kv("  ", L("Name", "名前"), p->dns_qname);
        detail_kv("  ", L("Type", "種別"),
                  pcap_dns_type_name(p->dns_qtype));
        detail_num("  ", L("Questions", "質問数"), p->dns_qd);
        detail_num("  ", L("Answers", "回答数"), p->dns_an);
        detail_num("  ", L("Authority", "権威数"), p->dns_ns);
        detail_num("  ", L("Additional", "追加数"), p->dns_ar);
        if (p->dns_qr) {
            detail_num("  ", L("Response code", "応答コード"),
                       p->dns_rcode);
        }
    }
    if (p->proto == PCAP_PROTO_HTTP) {
        detail_add("HTTP");
        detail_kv("  ",
                  p->http_kind == 1
                      ? L("Request line", "要求行")
                      : L("Status line", "状態行"),
                  p->http_line);
    }
    if (p->proto == PCAP_PROTO_TLS) {
        detail_add("TLS");
        detail_kv("  ", "SNI",
                  p->tls_sni[0] ? p->tls_sni
                                : L("(none)", "(なし)"));
    }
    if (p->proto == PCAP_PROTO_DHCP) {
        detail_add("DHCP");
        detail_num("  ", L("Message type", "種別"),
                   p->dhcp_type);
    }
}

/* ---- 絞り込みと選択 ---- */

static void log_selected(void) {
    const pcap_pkt *p = current_pkt();
    if (p == NULL) {
        return;
    }
    char line[160];
    line[0] = '\0';
    app_str(line, sizeof(line), "pcapview: selected #");
    append_num(line, sizeof(line), (int64_t)p->index);
    app_str(line, sizeof(line), " ");
    app_str(line, sizeof(line), pcap_proto_name(p->proto));
    app_str(line, sizeof(line), " ");
    app_str(line, sizeof(line), p->info);
    gui_log(line);
}

static void apply_filter(int log_it) {
    pcap_filter_parse(filter_text, &filter);
    matched = 0;
    for (int i = 0; i < npkts; i++) {
        const uint8_t *frame = file_buf + pkts[i].data_off;
        if (pcap_filter_match(&filter, &pkts[i], frame)) {
            matched_idx[matched++] = i;
        }
    }
    if (sel >= matched) {
        sel = matched > 0 ? matched - 1 : 0;
    }
    if (sel < 0) {
        sel = 0;
    }
    list_scroll = 0;
    detail_scroll = 0;
    hex_scroll = 0;
    build_detail();
    if (log_it) {
        char line[192];
        line[0] = '\0';
        app_str(line, sizeof(line),
                   "pcapview: filter matched=");
        append_num(line, sizeof(line), matched);
        app_str(line, sizeof(line), " expr=");
        app_str(line, sizeof(line),
                   filter_text[0] ? filter_text : "(none)");
        if (!filter.valid) {
            app_str(line, sizeof(line), " invalid");
        }
        gui_log(line);
    }
}

static void select_at(int pos) {
    if (matched == 0) {
        return;
    }
    if (pos < 0) {
        pos = 0;
    }
    if (pos >= matched) {
        pos = matched - 1;
    }
    sel = pos;
    detail_scroll = 0;
    hex_scroll = 0;
    build_detail();
    log_selected();
}

/* ---- ファイルを開く ---- */

static int parse_loaded(const char *name) {
    int rc = pcap_parse_header(file_buf, (size_t)file_len,
                               &info);
    if (rc != PCAP_OK) {
        loaded = 0;
        return rc;
    }
    npkts = 0;
    total_pkts = 0;
    g_memset(&stats, 0, sizeof(stats));
    size_t pos = 24;
    pcap_pkt p;
    while (pcap_next(file_buf, (size_t)file_len, &info, &pos,
                     &p)) {
        total_pkts++;
        pcap_stats_add(&stats, &p);
        if (npkts < MAX_PKTS) {
            pkts[npkts++] = p;
        }
    }
    copy_str(file_name, sizeof(file_name), name);
    loaded = 1;
    sel = 0;
    char line[256];
    line[0] = '\0';
    app_str(line, sizeof(line), "pcapview: opened ");
    app_str(line, sizeof(line), file_name);
    app_str(line, sizeof(line), " packets=");
    append_num(line, sizeof(line), total_pkts);
    app_str(line, sizeof(line), " kept=");
    append_num(line, sizeof(line), npkts);
    app_str(line, sizeof(line), " bytes=");
    append_num(line, sizeof(line), file_len);
    app_str(line, sizeof(line), " linktype=");
    append_num(line, sizeof(line), (int64_t)info.linktype);
    if (info.truncated_recs > 0) {
        app_str(line, sizeof(line), " truncated_recs=");
        append_num(line, sizeof(line),
                   (int64_t)info.truncated_recs);
    }
    if (info.bad_recs > 0) {
        app_str(line, sizeof(line), " bad_recs=");
        append_num(line, sizeof(line),
                   (int64_t)info.bad_recs);
    }
    gui_log(line);
    apply_filter(0);
    log_selected();
    return PCAP_OK;
}

static void open_named_file(const char *name, int quiet) {
    if (name_protected(name)) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("pcapview: protected file refused");
        return;
    }
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_READ_RAW;
    io.buf = (uint64_t)(uintptr_t)file_buf;
    io.cap = PCAP_FILE_CAP;
    copy_str(io.name, sizeof(io.name), name);
    int rc = gui_files(&io);
    if (rc == -13) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("pcapview: protected file refused");
        return;
    }
    if (rc != 0 || io.result != 0 || io.total == 0) {
        if (!quiet) {
            set_status("Could not read the file",
                       "ファイルを読み取れませんでした");
            gui_log("pcapview: read failed");
        }
        return;
    }
    if (io.total > PCAP_FILE_CAP) {
        set_status("File is over the 262144-byte limit; "
                   "not opened",
                   "上限 262144 バイトを超えるため"
                   "開きませんでした");
        gui_log("pcapview: open refused (too large)");
        return;
    }
    file_len = (int)io.len;
    int prc = parse_loaded(name);
    if (prc != PCAP_OK) {
        if (prc == PCAP_ERR_LINK) {
            set_status("Unsupported link type (only "
                       "Ethernet / raw IP / loopback)",
                       "未対応のリンク種別です "
                       "(Ethernet / 生 IP / "
                       "ループバックのみ)");
            gui_log("pcapview: open refused (linktype)");
        } else {
            set_status("Not a readable pcap file "
                       "(damaged or unsupported format)",
                       "読める pcap ファイルでは"
                       "ありません (破損か未対応形式)");
            char line[128];
            line[0] = '\0';
            app_str(line, sizeof(line),
                       "pcapview: open refused (format) ");
            app_str(line, sizeof(line), name);
            gui_log(line);
        }
        return;
    }
    picker_open = 0;
    status[0] = '\0';
    app_str(status, sizeof(status),
               L("Opened (read-only): ",
                 "開きました (読み取り専用): "));
    app_str(status, sizeof(status), file_name);
}

/* ---- ファイル選択 ---- */

static void refresh_files(void) {
    gui_files_io io;
    g_memset(&io, 0, sizeof(io));
    io.op = GUI_FILES_GET_STATE;
    int count = 0;
    if (gui_files(&io) == 0) {
        count = (int)io.count;
    }
    ent_total = count;
    if (count > MAX_ENT) {
        count = MAX_ENT;
    }
    ent_count = 0;
    for (int i = 0; i < count; i++) {
        gui_files_io e;
        g_memset(&e, 0, sizeof(e));
        e.op = GUI_FILES_GET_ENTRY;
        e.index = (uint32_t)i;
        if (gui_files(&e) != 0 || e.result != 0) {
            continue;
        }
        e.name[sizeof(e.name) - 1] = '\0';
        copy_str(ent_name[ent_count], NAME_CAP, e.name);
        ent_size[ent_count] =
            e.size > 0xFFFFFFFFu ? 0xFFFFFFFFu
                                 : (uint32_t)e.size;
        ent_count++;
    }
    for (int i = 1; i < ent_count; i++) {
        char nm[NAME_CAP];
        copy_str(nm, sizeof(nm), ent_name[i]);
        uint32_t sz = ent_size[i];
        int j = i - 1;
        while (j >= 0) {
            int k = 0;
            while (ent_name[j][k] != '\0' &&
                   ent_name[j][k] == nm[k]) {
                k++;
            }
            if ((uint8_t)ent_name[j][k] <= (uint8_t)nm[k]) {
                break;
            }
            copy_str(ent_name[j + 1], NAME_CAP, ent_name[j]);
            ent_size[j + 1] = ent_size[j];
            j--;
        }
        copy_str(ent_name[j + 1], NAME_CAP, nm);
        ent_size[j + 1] = sz;
    }
    if (pick_sel >= ent_count) {
        pick_sel = ent_count > 0 ? ent_count - 1 : 0;
    }
    char line[64];
    line[0] = '\0';
    app_str(line, sizeof(line), "pcapview: listed ");
    append_num(line, sizeof(line), ent_count);
    gui_log(line);
}

static int pick_visible_count(void) {
    int n = 0;
    for (int i = 0; i < ent_count; i++) {
        if (app_contains_ci(ent_name[i], pick_filter)) {
            n++;
        }
    }
    return n;
}

static int pick_ent_at(int k) {
    int seen = 0;
    for (int i = 0; i < ent_count; i++) {
        if (!app_contains_ci(ent_name[i], pick_filter)) {
            continue;
        }
        if (seen == k) {
            return i;
        }
        seen++;
    }
    return -1;
}

static void open_picker(void) {
    picker_open = 1;
    filter_editing = 0;
    pick_filter[0] = '\0';
    pick_sel = 0;
    pick_scroll = 0;
    refresh_files();
    set_status("Choose a pcap file to open",
               "開く pcap ファイルを選んでください");
}

static void open_selected_file(void) {
    int ei = pick_ent_at(pick_sel);
    if (ei < 0) {
        return;
    }
    if (name_protected(ent_name[ei])) {
        set_status("Protected file: cannot open it here",
                   "保護ファイルは開けません");
        gui_log("pcapview: protected file refused");
        return;
    }
    if (ent_size[ei] > PCAP_FILE_CAP) {
        set_status("File is over the 262144-byte limit; "
                   "not opened",
                   "上限 262144 バイトを超えるため"
                   "開きませんでした");
        gui_log("pcapview: open refused (too large)");
        return;
    }
    open_named_file(ent_name[ei], 0);
}

/* ---- IME ---- */

static void ime_query(void) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_QUERY;
    (void)gui_ime(&ime);
}

static int ime_wanted(void) {
    if (picker_open) {
        return filter_editing;
    }
    return focus_pane == FOCUS_FILTER;
}

static void ime_commit_text(const char *s) {
    if (picker_open) {
        app_str(pick_filter, sizeof(pick_filter), s);
        pick_sel = 0;
        pick_scroll = 0;
    } else if (focus_pane == FOCUS_FILTER) {
        app_str(filter_text, sizeof(filter_text), s);
        apply_filter(1);
    }
}

static int ime_feed_key(int c) {
    g_memset(&ime, 0, sizeof(ime));
    ime.op = GUI_IME_FEED;
    ime.c = c;
    if (gui_ime(&ime) != 0) {
        return 0;
    }
    if (ime.commit[0] != '\0' && ime_wanted()) {
        ime_commit_text(ime.commit);
    }
    return ime.consumed != 0;
}

static int ime_try_feed(int c) {
    if (!ime.on || !ime_wanted()) {
        return 0;
    }
    if (ime.active || (c >= 32 && c <= 126) || c == '\b' ||
        c == 0x7F) {
        return ime_feed_key(c);
    }
    return 0;
}

/* ---- コピー ---- */

static void copy_summary(void) {
    const pcap_pkt *p = current_pkt();
    if (p == NULL) {
        return;
    }
    char line[512];
    char t[32];
    format_time(p, t, sizeof(t));
    line[0] = '\0';
    append_num(line, sizeof(line), (int64_t)p->index);
    app_str(line, sizeof(line), "\t");
    app_str(line, sizeof(line), t);
    app_str(line, sizeof(line), "\t");
    app_str(line, sizeof(line), p->src_str);
    app_str(line, sizeof(line), "\t");
    app_str(line, sizeof(line), p->dst_str);
    app_str(line, sizeof(line), "\t");
    app_str(line, sizeof(line), pcap_proto_name(p->proto));
    app_str(line, sizeof(line), "\t");
    append_num(line, sizeof(line), (int64_t)p->wirelen);
    app_str(line, sizeof(line), "\t");
    app_str(line, sizeof(line), p->info);
    if (gui_textclip_set(line, g_strlen(line), 1) == 0) {
        set_status("Packet summary copied",
                   "パケット要約をコピーしました");
        gui_log("pcapview: summary copied");
    }
}

static void toggle_stats(void) {
    show_stats = !show_stats;
    if (show_stats) {
        char line[128];
        line[0] = '\0';
        app_str(line, sizeof(line),
                   "pcapview: stats total=");
        append_num(line, sizeof(line), (int64_t)stats.total);
        app_str(line, sizeof(line), " bytes=");
        append_num(line, sizeof(line), (int64_t)stats.bytes);
        app_str(line, sizeof(line), " dns=");
        append_num(line, sizeof(line),
                   (int64_t)stats.per_proto[PCAP_PROTO_DNS]);
        app_str(line, sizeof(line), " http=");
        append_num(line, sizeof(line),
                   (int64_t)stats.per_proto[PCAP_PROTO_HTTP]);
        gui_log(line);
    }
}

/* ---- 描画 ---- */

static void draw_box(int x, int y, int w, int h,
                     int focused) {
    gui_fill_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                   (uint32_t)h, 4, g_theme.card);
    gui_stroke_round((uint32_t)x, (uint32_t)y, (uint32_t)w,
                     (uint32_t)h, 4,
                     focused ? g_theme.accent
                             : g_theme.border);
}

static void draw_button(int idx, int x, int y,
                        const char *label, int on) {
    int ch = (int)g_theme.cell_h;
    uint32_t bw = gui_text_aa_w(label, g_theme.aa_body_px) +
                  18;
    geo_btn_x[idx] = x;
    geo_btn_w[idx] = (int)bw;
    uint32_t face = on ? g_theme.accent : g_theme.card;
    if (!on && !picker_open &&
        gui_hover(x, y, (int)bw, ch + 4)) {
        face = g_theme.hover;
    }
    gui_fill_round((uint32_t)x, (uint32_t)y, bw,
                   (uint32_t)(ch + 4), 6, face);
    gui_text_small((uint32_t)(x + 9), (uint32_t)(y + 2),
                   label, on ? 0xFFFFFF : g_theme.text,
                   (int32_t)face);
}

static void draw_clipped(int x, int y, int w, const char *s,
                         uint32_t fg) {
    if (w <= 8) {
        return;
    }
    char buf[512];
    copy_str(buf, sizeof(buf), s);
    if (g_strlen(buf) > 160) {
        int cut = 160;
        while (cut > 0 &&
               ((uint8_t)buf[cut] & 0xC0) == 0x80) {
            cut--;
        }
        buf[cut] = '\0';
        app_str(buf, sizeof(buf), "...");
    }
    if ((int)gui_text_aa_w(buf, g_theme.aa_body_px) <= w) {
        gui_text_small((uint32_t)x, (uint32_t)y, buf, fg,
                       -1);
        return;
    }
    int n = (int)g_strlen(buf);
    while (n > 0) {
        n = u8_prev(buf, n);
        buf[n] = '\0';
        char tmp[520];
        copy_str(tmp, sizeof(tmp), buf);
        app_str(tmp, sizeof(tmp), "...");
        if ((int)gui_text_aa_w(tmp, g_theme.aa_body_px) <=
            w) {
            gui_text_small((uint32_t)x, (uint32_t)y, tmp,
                           fg, -1);
            return;
        }
    }
}

static uint32_t proto_color(int proto) {
    switch (proto) {
    case PCAP_PROTO_ARP: return 0x8A6D3Bu;
    case PCAP_PROTO_DNS: return 0x2E7D32u;
    case PCAP_PROTO_HTTP: return 0x1565C0u;
    case PCAP_PROTO_TLS: return 0x6A1B9Au;
    case PCAP_PROTO_ICMP:
    case PCAP_PROTO_ICMP6: return 0xAD1457u;
    case PCAP_PROTO_TCP: return g_theme.accent;
    default: return g_theme.text;
    }
}

static void draw_list(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    geo_list_x = x;
    geo_list_y = y;
    geo_list_w = w;
    geo_list_h = h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_LIST && !picker_open);
    /* 列: 番号 / 時刻 / 送信元 / 宛先 / 種別 / 長さ /
     * 要約。幅は比率で割る。 */
    int c_no = x + 8;
    int c_time = c_no + 44;
    int c_src = c_time + 150;
    int c_dst = c_src + (w * 18) / 100;
    int c_proto = c_dst + (w * 18) / 100;
    int c_len = c_proto + 76;
    int c_info = c_len + 56;
    gui_text_small((uint32_t)c_no, (uint32_t)(y + 4),
                   L("No.", "番号"), g_theme.accent, -1);
    gui_text_small((uint32_t)c_time, (uint32_t)(y + 4),
                   L("Time", "時刻"), g_theme.accent, -1);
    gui_text_small((uint32_t)c_src, (uint32_t)(y + 4),
                   L("Source", "送信元"), g_theme.accent,
                   -1);
    gui_text_small((uint32_t)c_dst, (uint32_t)(y + 4),
                   L("Destination", "宛先"),
                   g_theme.accent, -1);
    gui_text_small((uint32_t)c_proto, (uint32_t)(y + 4),
                   L("Protocol", "種別"), g_theme.accent,
                   -1);
    gui_text_small((uint32_t)c_len, (uint32_t)(y + 4),
                   L("Len", "長さ"), g_theme.accent, -1);
    gui_text_small((uint32_t)c_info, (uint32_t)(y + 4),
                   L("Info", "要約"), g_theme.accent, -1);
    int row_y = y + 4 + ch + 4;
    geo_list_row_y = row_y;
    int row_h = ch + 4;
    int vis = (y + h - 6 - row_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_list_vis = vis;
    if (sel < list_scroll) {
        list_scroll = sel;
    }
    if (sel >= list_scroll + vis) {
        list_scroll = sel - vis + 1;
    }
    if (!loaded || matched == 0) {
        gui_text_small(
            (uint32_t)(x + 8), (uint32_t)row_y,
            !loaded ? L("(no file open)",
                        "(ファイル未選択)")
                    : L("(no packets match the filter)",
                        "(絞り込みに一致する"
                        "パケットなし)"),
            g_theme.dim, -1);
        return;
    }
    for (int k = list_scroll;
         k < matched && k < list_scroll + vis; k++) {
        const pcap_pkt *p = &pkts[matched_idx[k]];
        int ry = row_y + (k - list_scroll) * row_h;
        if (k == sel) {
            gui_fill_round((uint32_t)(x + 4),
                           (uint32_t)(ry - 2),
                           (uint32_t)(w - 8),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        char num[24];
        num[0] = '\0';
        append_num(num, sizeof(num), (int64_t)p->index);
        gui_text_small((uint32_t)c_no, (uint32_t)ry, num,
                       g_theme.dim, -1);
        char t[32];
        format_time(p, t, sizeof(t));
        draw_clipped(c_time, ry, c_src - c_time - 6, t,
                     g_theme.dim);
        draw_clipped(c_src, ry, c_dst - c_src - 6,
                     p->src_str, g_theme.text);
        draw_clipped(c_dst, ry, c_proto - c_dst - 6,
                     p->dst_str, g_theme.text);
        gui_text_small((uint32_t)c_proto, (uint32_t)ry,
                       pcap_proto_name(p->proto),
                       proto_color(p->proto), -1);
        num[0] = '\0';
        append_num(num, sizeof(num), (int64_t)p->wirelen);
        gui_text_small((uint32_t)c_len, (uint32_t)ry, num,
                       g_theme.dim, -1);
        char info_line[192];
        copy_str(info_line, sizeof(info_line), p->info);
        if (p->truncated) {
            app_str(info_line, sizeof(info_line),
                       L(" [truncated]", " [切り捨て]"));
        }
        if (p->malformed[0] != '\0') {
            app_str(info_line, sizeof(info_line),
                       L(" [malformed]", " [破損]"));
        }
        draw_clipped(c_info, ry, x + w - c_info - 8,
                     info_line,
                     p->malformed[0] ? COL_ERR_FG
                                     : g_theme.text);
    }
}

static void draw_detail(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_DETAIL && !picker_open);
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4),
                   L("Packet detail", "パケット詳細"),
                   g_theme.accent, -1);
    int row_y = y + 4 + ch + 4;
    int vis = (y + h - 6 - row_y) / (ch + 2);
    if (vis < 1) {
        vis = 1;
    }
    if (detail_scroll > detail_count - vis) {
        detail_scroll = detail_count - vis;
    }
    if (detail_scroll < 0) {
        detail_scroll = 0;
    }
    for (int i = 0; i < vis &&
                    detail_scroll + i < detail_count;
         i++) {
        const char *line = detail_lines[detail_scroll + i];
        uint32_t fg = g_theme.text;
        if (line[0] != ' ') {
            fg = g_theme.accent;
        }
        if (app_contains_ci(line, "INCORRECT") ||
            app_contains_ci(line, "malformed") ||
            app_contains_ci(line, "破損")) {
            fg = COL_ERR_FG;
        }
        draw_clipped(x + 8, row_y + i * (ch + 2), w - 16,
                     line, fg);
    }
}

static void draw_hex(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    draw_box(x, y, w, h,
             focus_pane == FOCUS_HEX && !picker_open);
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4),
                   L("Hex dump", "16 進ダンプ"),
                   g_theme.accent, -1);
    const pcap_pkt *p = current_pkt();
    int row_y = y + 4 + ch + 4;
    if (p == NULL) {
        gui_text_small((uint32_t)(x + 8), (uint32_t)row_y,
                       L("(no packet)", "(なし)"),
                       g_theme.dim, -1);
        return;
    }
    const uint8_t *frame = file_buf + p->data_off;
    int rows = (int)((p->caplen + 15) / 16);
    int vis = (y + h - 6 - row_y) / (ch + 2);
    if (vis < 1) {
        vis = 1;
    }
    if (hex_scroll > rows - vis) {
        hex_scroll = rows - vis;
    }
    if (hex_scroll < 0) {
        hex_scroll = 0;
    }
    static const char hexd[] = "0123456789abcdef";
    for (int r = 0; r < vis && hex_scroll + r < rows; r++) {
        int base = (hex_scroll + r) * 16;
        char line[96];
        line[0] = '\0';
        char off[8];
        off[0] = hexd[(base >> 12) & 0xF];
        off[1] = hexd[(base >> 8) & 0xF];
        off[2] = hexd[(base >> 4) & 0xF];
        off[3] = hexd[base & 0xF];
        off[4] = '\0';
        app_str(line, sizeof(line), off);
        app_str(line, sizeof(line), "  ");
        for (int i = 0; i < 16; i++) {
            if (base + i < (int)p->caplen) {
                char part[4];
                uint8_t b = frame[base + i];
                part[0] = hexd[b >> 4];
                part[1] = hexd[b & 0xF];
                part[2] = ' ';
                part[3] = '\0';
                app_str(line, sizeof(line), part);
            } else {
                app_str(line, sizeof(line), "   ");
            }
            if (i == 7) {
                app_str(line, sizeof(line), " ");
            }
        }
        app_str(line, sizeof(line), " ");
        for (int i = 0; i < 16; i++) {
            if (base + i < (int)p->caplen) {
                uint8_t b = frame[base + i];
                char part[2];
                part[0] =
                    (b >= 32 && b < 127) ? (char)b : '.';
                part[1] = '\0';
                app_str(line, sizeof(line), part);
            }
        }
        draw_clipped(x + 8, row_y + r * (ch + 2), w - 16,
                     line, g_theme.text);
    }
}

static void draw_stats(int x, int y, int w, int h) {
    int ch = (int)g_theme.cell_h;
    draw_box(x, y, w, h, 0);
    gui_text_small((uint32_t)(x + 8), (uint32_t)(y + 4),
                   L("Protocol statistics",
                     "プロトコル統計"),
                   g_theme.accent, -1);
    int row_y = y + 4 + ch + 6;
    int col_w = w / 2;
    for (int i = 0; i < PCAP_PROTO_COUNT; i++) {
        if (stats.per_proto[i] == 0) {
            continue;
        }
        int cx = x + 12 + (i % 2) * col_w;
        int cy = row_y + (i / 2) * (ch + 4);
        if (cy + ch > y + h - 4) {
            continue;
        }
        char line[128];
        line[0] = '\0';
        app_str(line, sizeof(line), pcap_proto_name(i));
        app_str(line, sizeof(line), ": ");
        append_num(line, sizeof(line),
                   (int64_t)stats.per_proto[i]);
        app_str(line, sizeof(line),
                   L(" packets, ", " 件, "));
        append_num(line, sizeof(line),
                   (int64_t)stats.bytes_proto[i]);
        app_str(line, sizeof(line), " B");
        if (stats.total > 0) {
            app_str(line, sizeof(line), " (");
            append_num(line, sizeof(line),
                       (int64_t)(stats.per_proto[i] * 100 /
                                 stats.total));
            app_str(line, sizeof(line), "%)");
        }
        draw_clipped(cx, cy, col_w - 16, line,
                     proto_color(i));
    }
    /* 通信先の集計 (保持分から上位を出す)。 */
    struct {
        char addr[48];
        int count;
    } eps[64];
    int nep = 0;
    for (int i = 0; i < npkts; i++) {
        const char *addrs[2] = {pkts[i].src_str,
                                pkts[i].dst_str};
        for (int a = 0; a < 2; a++) {
            if (addrs[a][0] == '\0') {
                continue;
            }
            int found = -1;
            for (int e = 0; e < nep; e++) {
                if (str_eq(eps[e].addr, addrs[a])) {
                    found = e;
                    break;
                }
            }
            if (found >= 0) {
                eps[found].count++;
            } else if (nep < 64) {
                copy_str(eps[nep].addr,
                         sizeof(eps[nep].addr), addrs[a]);
                eps[nep].count = 1;
                nep++;
            }
        }
    }
    for (int i = 1; i < nep; i++) {
        char addr[48];
        copy_str(addr, sizeof(addr), eps[i].addr);
        int count = eps[i].count;
        int j = i - 1;
        while (j >= 0 && eps[j].count < count) {
            copy_str(eps[j + 1].addr, sizeof(eps[j + 1].addr),
                     eps[j].addr);
            eps[j + 1].count = eps[j].count;
            j--;
        }
        copy_str(eps[j + 1].addr, sizeof(eps[j + 1].addr),
                 addr);
        eps[j + 1].count = count;
    }
    int ey = row_y + 7 * (ch + 4) + 6;
    if (ey + ch < y + h - 4) {
        gui_text_small((uint32_t)(x + 8), (uint32_t)ey,
                       L("Top endpoints", "主な通信先"),
                       g_theme.accent, -1);
        ey += ch + 4;
        for (int e = 0; e < nep && e < 8; e++) {
            int cx = x + 12 + (e % 2) * col_w;
            int cy = ey + (e / 2) * (ch + 4);
            if (cy + ch > y + h - 4) {
                break;
            }
            char line[128];
            line[0] = '\0';
            app_str(line, sizeof(line), eps[e].addr);
            app_str(line, sizeof(line), ": ");
            append_num(line, sizeof(line), eps[e].count);
            draw_clipped(cx, cy, col_w - 16, line,
                         g_theme.text);
        }
    }
}

static void draw_picker(int w, int h) {
    int ch = (int)g_theme.cell_h;
    int pw = w * 3 / 4;
    if (pw > 760) {
        pw = 760;
    }
    int ph = h * 3 / 4;
    int px = (w - pw) / 2;
    int py = (h - ph) / 2;
    geo_pick_x = px;
    geo_pick_y = py;
    geo_pick_w = pw;
    geo_pick_h = ph;
    gui_fill_round((uint32_t)px, (uint32_t)py, (uint32_t)pw,
                   (uint32_t)ph, 8, g_theme.title_bg);
    gui_stroke_round((uint32_t)px, (uint32_t)py,
                     (uint32_t)pw, (uint32_t)ph, 8,
                     g_theme.accent);
    gui_text_small((uint32_t)(px + 12), (uint32_t)(py + 8),
                   L("Open pcap file", "pcap ファイルを開く"),
                   g_theme.accent, -1);
    char fline[256];
    fline[0] = '\0';
    app_str(fline, sizeof(fline),
               L("Filter: ", "絞り込み: "));
    app_str(fline, sizeof(fline), pick_filter);
    if (filter_editing) {
        app_str(fline, sizeof(fline), "_");
    }
    app_str(fline, sizeof(fline),
               L("   (Tab: edit filter, Enter: open, "
                 "Esc: close)",
                 "   (Tab: 絞り込み編集、Enter: 開く、"
                 "Esc: 閉じる)"));
    draw_clipped(px + 12, py + 8 + ch + 4, pw - 24, fline,
                 filter_editing ? g_theme.text
                                : g_theme.dim);
    int row_y = py + 8 + (ch + 4) * 2 + 6;
    geo_pick_row_y = row_y;
    int row_h = ch + 6;
    int vis = (py + ph - 28 - row_y) / row_h;
    if (vis < 1) {
        vis = 1;
    }
    geo_pick_vis = vis;
    int count = pick_visible_count();
    if (pick_sel < pick_scroll) {
        pick_scroll = pick_sel;
    }
    if (pick_sel >= pick_scroll + vis) {
        pick_scroll = pick_sel - vis + 1;
    }
    for (int k = pick_scroll;
         k < count && k < pick_scroll + vis; k++) {
        int ei = pick_ent_at(k);
        if (ei < 0) {
            continue;
        }
        int ry = row_y + (k - pick_scroll) * row_h;
        if (k == pick_sel) {
            gui_fill_round((uint32_t)(px + 6),
                           (uint32_t)(ry - 2),
                           (uint32_t)(pw - 12),
                           (uint32_t)(row_h - 2), 6,
                           g_theme.hover);
        }
        int prot = name_protected(ent_name[ei]);
        draw_clipped(px + 14, ry, pw - 180, ent_name[ei],
                     prot ? g_theme.dim : g_theme.text);
        char sz[64];
        sz[0] = '\0';
        append_num(sz, sizeof(sz), (int64_t)ent_size[ei]);
        app_str(sz, sizeof(sz), " B");
        if (prot) {
            app_str(sz, sizeof(sz),
                       L("  (protected: cannot open)",
                         "  (保護: 開けません)"));
        }
        draw_clipped(px + pw - 170, ry, 160, sz,
                     prot ? COL_ERR_FG : g_theme.dim);
    }
    char foot[128];
    foot[0] = '\0';
    append_num(foot, sizeof(foot), count);
    app_str(foot, sizeof(foot), " / ");
    append_num(foot, sizeof(foot), ent_total);
    app_str(foot, sizeof(foot),
               L(" files (list limit 256)",
                 " ファイル (一覧上限 256)"));
    gui_text_small((uint32_t)(px + 12),
                   (uint32_t)(py + ph - 22), foot,
                   g_theme.dim, -1);
}

static void draw_ime_panel(int w, int h) {
    ime_panel_rows = 0;
    if (!ime.on || !ime.active || !ime_wanted()) {
        return;
    }
    int ch = (int)g_theme.cell_h;
    int rows = 1 + (int)ime.cand_count;
    int ph = rows * ch + 10;
    int py = h - ph - 8;
    gui_fill_round(8, (uint32_t)py, (uint32_t)(w - 16),
                   (uint32_t)ph, 6, g_theme.title_bg);
    gui_stroke_round(8, (uint32_t)py, (uint32_t)(w - 16),
                     (uint32_t)ph, 6, g_theme.accent);
    draw_clipped(16, py + 5, w - 32, ime.display,
                 g_theme.text);
    for (uint32_t i = 0; i < ime.cand_count; i++) {
        char line[96];
        line[0] = '\0';
        append_num(line, sizeof(line), (int64_t)i + 1);
        app_str(line, sizeof(line), ". ");
        app_str(line, sizeof(line), ime.cand[i]);
        draw_clipped(16, py + 5 + (int)(i + 1) * ch, w - 32,
                     line,
                     i == ime.cand_index ? g_theme.accent
                                         : g_theme.dim);
    }
    ime_panel_x = 8;
    ime_panel_y = py;
    ime_panel_w = w - 16;
    ime_panel_rows = (int)ime.cand_count;
}

static void draw(void) {
    gui_theme_refresh();
    ime_query();
    int w = (int)g_theme.surf_w;
    int h = (int)g_theme.surf_h;
    int ch = (int)g_theme.cell_h;
    gui_clear(g_theme.window_bg);
    gui_text_small(8, 10,
                   L("Packet Analyzer",
                     "パケット解析ビューアー"),
                   g_theme.accent, -1);
    const char *labels[BTN_COUNT] = {
        L("Open", "開く"),
        show_stats ? L("Detail", "詳細")
                   : L("Statistics", "統計"),
        L("Filter", "絞り込み"),
        L("Clear", "解除"),
        L("Copy", "コピー")};
    int widths[BTN_COUNT];
    int total_w = 0;
    for (int i = 0; i < BTN_COUNT; i++) {
        widths[i] =
            (int)gui_text_aa_w(labels[i],
                               g_theme.aa_body_px) +
            18;
        total_w += widths[i] + 6;
    }
    int bx = w - 8 - total_w + 6;
    geo_btn_y = 6;
    geo_btn_h = ch + 4;
    for (int i = 0; i < BTN_COUNT; i++) {
        draw_button(i, bx, 6, labels[i],
                    i == 1 && show_stats);
        bx += widths[i] + 6;
    }
    int y = 6 + ch + 10;
    char summary[640];
    summary[0] = '\0';
    if (loaded) {
        app_str(summary, sizeof(summary), file_name);
        app_str(summary, sizeof(summary), "  ");
        append_num(summary, sizeof(summary), file_len);
        app_str(summary, sizeof(summary), " B");
        app_str(summary, sizeof(summary),
                   L("  |  packets ", "  |  パケット "));
        append_num(summary, sizeof(summary), total_pkts);
        if (total_pkts > npkts) {
            app_str(summary, sizeof(summary),
                       L(" (kept first 768)",
                         " (先頭 768 件保持)"));
        }
        app_str(summary, sizeof(summary),
                   L("  |  link ", "  |  リンク "));
        app_str(summary, sizeof(summary),
                   info.linktype == PCAP_LINK_ETHERNET
                       ? "Ethernet"
                   : info.linktype == PCAP_LINK_RAW
                       ? L("raw IP", "生 IP")
                       : L("loopback", "ループバック"));
        if (info.truncated_recs > 0 ||
            info.bad_recs > 0) {
            app_str(summary, sizeof(summary),
                       L("  |  broken records ",
                         "  |  壊れたレコード "));
            append_num(summary, sizeof(summary),
                       (int64_t)info.truncated_recs +
                           (int64_t)info.bad_recs);
        }
    } else {
        app_str(summary, sizeof(summary),
                   L("No capture file open",
                     "キャプチャファイル未選択"));
    }
    app_str(summary, sizeof(summary),
               L("  |  read-only file view (no live "
                 "capture), limit 262144 B",
                 "  |  ファイル読み込み専用"
                 " (ライブキャプチャなし)、"
                 "上限 262144 B"));
    draw_clipped(8, y, w - 16, summary, g_theme.text);
    y += ch + 4;
    int filter_h = ch + 10;
    geo_filter_x = 8;
    geo_filter_y = y;
    geo_filter_w = w - 16;
    geo_filter_h = filter_h;
    draw_box(8, y, w - 16, filter_h,
             focus_pane == FOCUS_FILTER && !picker_open);
    char fline[512];
    fline[0] = '\0';
    app_str(fline, sizeof(fline),
               L("Filter: ", "絞り込み: "));
    app_str(fline, sizeof(fline), filter_text);
    if (focus_pane == FOCUS_FILTER) {
        app_str(fline, sizeof(fline), "_");
    }
    if (!filter.valid) {
        app_str(fline, sizeof(fline), "  (");
        app_str(fline, sizeof(fline), filter.err);
        app_str(fline, sizeof(fline), ")");
    }
    app_str(fline, sizeof(fline),
               L("   e.g. tcp / dns / port 80 / "
                 "host 192.168.1.1 / text",
                 "   例: tcp / dns / port 80 / "
                 "host 192.168.1.1 / 文字列"));
    draw_clipped(16, y + 5, w - 32, fline,
                 filter.valid ? g_theme.text : COL_ERR_FG);
    y += filter_h + 8;
    int status_h = 2 * ch + 14;
    int main_h = h - status_h - y - 6;
    if (main_h < 6 * ch) {
        main_h = 6 * ch;
    }
    int list_h = main_h * 46 / 100;
    draw_list(8, y, w - 16, list_h);
    int bottom_y = y + list_h + 8;
    int bottom_h = main_h - list_h - 8;
    if (show_stats) {
        draw_stats(8, bottom_y, w - 16, bottom_h);
    } else {
        int detail_w = (w - 24) * 52 / 100;
        draw_detail(8, bottom_y, detail_w, bottom_h);
        draw_hex(16 + detail_w, bottom_y,
                 w - 24 - detail_w, bottom_h);
    }
    int sy = h - status_h;
    gui_fill(0, (uint32_t)sy, (uint32_t)w,
             (uint32_t)status_h, g_theme.card);
    char line1[640];
    line1[0] = '\0';
    if (status[0] != '\0') {
        app_str(line1, sizeof(line1), status);
        app_str(line1, sizeof(line1), "   ");
    }
    app_str(line1, sizeof(line1),
               L("Shown ", "表示 "));
    append_num(line1, sizeof(line1), matched);
    app_str(line1, sizeof(line1), " / ");
    append_num(line1, sizeof(line1), npkts);
    const pcap_pkt *p = current_pkt();
    if (p != NULL) {
        app_str(line1, sizeof(line1),
                   L("   selected #", "   選択 #"));
        append_num(line1, sizeof(line1), (int64_t)p->index);
        app_str(line1, sizeof(line1), " ");
        app_str(line1, sizeof(line1),
                   pcap_proto_name(p->proto));
    }
    draw_clipped(8, sy + 6, w - 16, line1, g_theme.text);
    draw_clipped(
        8, sy + 6 + ch + 2, w - 16,
        L("Up/Down select, Tab pane, Alt+O open, "
          "Alt+F filter, Alt+S statistics, Alt+C clear, "
          "Ctrl+C copy, F9 IME, Esc terminal",
          "上下で選択、Tab でペイン、Alt+O 開く、"
          "Alt+F 絞り込み、Alt+S 統計、Alt+C 解除、"
          "Ctrl+C コピー、F9 IME、Esc 端末"),
        g_theme.dim);
    if (picker_open) {
        draw_picker(w, h);
    }
    draw_ime_panel(w, h);
}

/* ---- キー ---- */

static void on_key_picker(int c) {
    if (c == 0x1B) {
        picker_open = 0;
        return;
    }
    if (c == '\t') {
        filter_editing = !filter_editing;
        return;
    }
    if (filter_editing) {
        if (ime_try_feed(c)) {
            return;
        }
        if (c == '\b' || c == 0x7F) {
            int n = (int)g_strlen(pick_filter);
            if (n > 0) {
                pick_filter[u8_prev(pick_filter, n)] = '\0';
                pick_sel = 0;
                pick_scroll = 0;
            }
            return;
        }
        if (c == '\n' || c == '\r') {
            filter_editing = 0;
            return;
        }
        if (c >= 32 && c <= 126) {
            char s[2] = {(char)c, '\0'};
            app_str(pick_filter, sizeof(pick_filter), s);
            pick_sel = 0;
            pick_scroll = 0;
        }
        return;
    }
    int count = pick_visible_count();
    switch (c) {
    case KEY_UP:
        if (pick_sel > 0) pick_sel--;
        break;
    case KEY_DOWN:
        if (pick_sel + 1 < count) pick_sel++;
        break;
    case KEY_PGUP:
        pick_sel -= geo_pick_vis > 0 ? geo_pick_vis : 10;
        if (pick_sel < 0) pick_sel = 0;
        break;
    case KEY_PGDN:
        pick_sel += geo_pick_vis > 0 ? geo_pick_vis : 10;
        if (pick_sel >= count) {
            pick_sel = count > 0 ? count - 1 : 0;
        }
        break;
    case K_HOME:
        pick_sel = 0;
        break;
    case K_END:
        pick_sel = count > 0 ? count - 1 : 0;
        break;
    case '\n':
    case '\r':
        open_selected_file();
        break;
    default:
        break;
    }
}

static void on_key_main(int c) {
    int page = geo_list_vis > 0 ? geo_list_vis : 10;
    switch (c) {
    case KEY_UP:
        if (focus_pane == FOCUS_DETAIL) {
            if (detail_scroll > 0) detail_scroll--;
        } else if (focus_pane == FOCUS_HEX) {
            if (hex_scroll > 0) hex_scroll--;
        } else {
            select_at(sel - 1);
        }
        return;
    case KEY_DOWN:
        if (focus_pane == FOCUS_DETAIL) {
            detail_scroll++;
        } else if (focus_pane == FOCUS_HEX) {
            hex_scroll++;
        } else {
            select_at(sel + 1);
        }
        return;
    case KEY_PGUP:
        if (focus_pane == FOCUS_DETAIL) {
            detail_scroll -= 10;
            if (detail_scroll < 0) detail_scroll = 0;
        } else if (focus_pane == FOCUS_HEX) {
            hex_scroll -= 10;
            if (hex_scroll < 0) hex_scroll = 0;
        } else {
            select_at(sel - page);
        }
        return;
    case KEY_PGDN:
        if (focus_pane == FOCUS_DETAIL) {
            detail_scroll += 10;
        } else if (focus_pane == FOCUS_HEX) {
            hex_scroll += 10;
        } else {
            select_at(sel + page);
        }
        return;
    case K_HOME:
        if (focus_pane == FOCUS_DETAIL) {
            detail_scroll = 0;
        } else if (focus_pane == FOCUS_HEX) {
            hex_scroll = 0;
        } else {
            select_at(0);
        }
        return;
    case K_END:
        if (focus_pane == FOCUS_DETAIL) {
            detail_scroll = DETAIL_MAX;
        } else if (focus_pane == FOCUS_HEX) {
            hex_scroll = 100000;
        } else {
            select_at(matched - 1);
        }
        return;
    case '\n':
    case '\r':
        if (focus_pane == FOCUS_LIST) {
            focus_pane = FOCUS_DETAIL;
        } else if (focus_pane == FOCUS_FILTER) {
            focus_pane = FOCUS_LIST;
            apply_filter(1);
        }
        return;
    default:
        break;
    }
    if (focus_pane == FOCUS_FILTER) {
        if (ime_try_feed(c)) {
            return;
        }
        if (c == '\b' || c == 0x7F) {
            int n = (int)g_strlen(filter_text);
            if (n > 0) {
                filter_text[u8_prev(filter_text, n)] = '\0';
                apply_filter(1);
            }
            return;
        }
        if (c >= 32 && c <= 126) {
            char s[2] = {(char)c, '\0'};
            app_str(filter_text, sizeof(filter_text), s);
            apply_filter(1);
        }
    }
}

static void clear_filter(void) {
    filter_text[0] = '\0';
    apply_filter(1);
    set_status("Filter cleared", "絞り込みを解除しました");
}

static void paste_into_filter(void) {
    char buf[256];
    long n = gui_textclip_get(buf, sizeof(buf) - 1);
    if (n <= 0) {
        return;
    }
    buf[n] = '\0';
    for (long i = 0; i < n; i++) {
        if (buf[i] == '\n' || buf[i] == '\r' ||
            buf[i] == '\t') {
            buf[i] = ' ';
        }
    }
    app_str(filter_text, sizeof(filter_text), buf);
    focus_pane = FOCUS_FILTER;
    apply_filter(1);
}

static void on_key(int c) {
    if (c == KEY_F9) {
        g_memset(&ime, 0, sizeof(ime));
        ime.op = GUI_IME_TOGGLE;
        (void)gui_ime(&ime);
        return;
    }
    if (picker_open) {
        on_key_picker(c);
        return;
    }
    switch (c) {
    case K_ALT_O:
        open_picker();
        return;
    case K_ALT_S:
        toggle_stats();
        return;
    case K_ALT_F:
        focus_pane = FOCUS_FILTER;
        return;
    case K_ALT_C:
        clear_filter();
        return;
    case K_CTRL_C:
        copy_summary();
        return;
    case K_CTRL_V:
        paste_into_filter();
        return;
    case '\t':
        focus_pane = (focus_pane + 1) % 4;
        return;
    case K_SHIFT_TAB:
        focus_pane = (focus_pane + 3) % 4;
        return;
    default:
        break;
    }
    on_key_main(c);
}

/* ---- クリック ---- */

static void on_click(int x, int y) {
    int ch = (int)g_theme.cell_h;
    if (ime_panel_rows > 0 && x >= ime_panel_x &&
        x < ime_panel_x + ime_panel_w && y >= ime_panel_y) {
        int row = (y - ime_panel_y - 5) / ch;
        if (row >= 1 && row - 1 < ime_panel_rows) {
            g_memset(&ime, 0, sizeof(ime));
            ime.op = GUI_IME_SELECT;
            ime.index = (uint32_t)(row - 1);
            (void)gui_ime(&ime);
            if (ime.commit[0] != '\0' && ime_wanted()) {
                ime_commit_text(ime.commit);
            }
        }
        return;
    }
    if (picker_open) {
        int row_h = ch + 6;
        if (x >= geo_pick_x && x < geo_pick_x + geo_pick_w &&
            y >= geo_pick_row_y) {
            int k = pick_scroll +
                    (y - geo_pick_row_y) / row_h;
            if (k >= 0 && k < pick_visible_count()) {
                if (k == pick_sel) {
                    open_selected_file();
                } else {
                    pick_sel = k;
                }
            }
        }
        return;
    }
    if (y >= geo_btn_y && y < geo_btn_y + geo_btn_h) {
        for (int i = 0; i < BTN_COUNT; i++) {
            if (x >= geo_btn_x[i] &&
                x < geo_btn_x[i] + geo_btn_w[i]) {
                switch (i) {
                case 0: open_picker(); break;
                case 1: toggle_stats(); break;
                case 2: focus_pane = FOCUS_FILTER; break;
                case 3: clear_filter(); break;
                default: copy_summary(); break;
                }
                return;
            }
        }
    }
    if (x >= geo_filter_x &&
        x < geo_filter_x + geo_filter_w &&
        y >= geo_filter_y &&
        y < geo_filter_y + geo_filter_h) {
        focus_pane = FOCUS_FILTER;
        gui_log("pcapview: focus filter");
        return;
    }
    if (x >= geo_list_x && x < geo_list_x + geo_list_w &&
        y >= geo_list_y && y < geo_list_y + geo_list_h) {
        focus_pane = FOCUS_LIST;
        if (y >= geo_list_row_y) {
            int k = list_scroll +
                    (y - geo_list_row_y) / (ch + 4);
            if (k >= 0 && k < matched) {
                select_at(k);
            }
        }
        return;
    }
}

void app_main(void) {
    gui_log("pcapview: isolated app started");
    pcap_filter_parse("", &filter);
    open_named_file("sample.pcap", 1);
    if (!loaded) {
        set_status("Open a pcap file with Alt+O",
                   "Alt+O で pcap ファイルを開いて"
                   "ください");
    }
    ime_query();
    draw();
    gui_event ev;
    for (;;) {
        gui_wait_event(&ev);
        if (ev.type == GUI_EV_CRASH) {
            gui_log("pcapview: faulting now (on purpose)");
            *(volatile uint8_t *)(uintptr_t)
                 0x0000DEAD00000000ULL = 0x41;
            gui_log("pcapview: fault did NOT happen "
                    "(unexpected)");
        }
        if (ev.type == GUI_EV_KEY) {
            on_key((int)ev.code);
        }
        if (ev.type == GUI_EV_CLICK) {
            on_click((int)ev.x, (int)ev.y);
        }
        draw();
    }
}
