/* PrismOS - ファイアウォールの純粋ロジック
 * (fwcore.h 参照)。 */
#include "fwcore.h"

static int str_eq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

void fw_init(fw_state *st) {
    for (size_t i = 0; i < sizeof(*st); i++) {
        ((uint8_t *)st)[i] = 0;
    }
    st->default_in = FW_ALLOW;
    st->default_out = FW_ALLOW;
}

void fw_flush_conns(fw_state *st) {
    for (int i = 0; i < FW_MAX_CONN; i++) {
        st->conns[i].used = 0;
    }
}

static uint32_t prefix_mask(int prefix) {
    if (prefix <= 0) {
        return 0;
    }
    if (prefix >= 32) {
        return 0xFFFFFFFFu;
    }
    return 0xFFFFFFFFu << (32 - prefix);
}

static uint32_t ip4_u32(const uint8_t ip[4]) {
    return ((uint32_t)ip[0] << 24) | ((uint32_t)ip[1] << 16) |
           ((uint32_t)ip[2] << 8) | (uint32_t)ip[3];
}

int fw_rule_validate(fw_rule *r) {
    if (r->dir > FW_DIR_OUT || r->action > FW_DENY) {
        return -1;
    }
    if (r->proto != FW_PROTO_ANY && r->proto != FW_PROTO_ICMP &&
        r->proto != FW_PROTO_TCP && r->proto != FW_PROTO_UDP) {
        return -1;
    }
    if (r->prefix > 32) {
        return -1;
    }
    /* ポート指定は TCP/UDP のときだけ意味がある。 */
    if (r->port != 0 && r->proto != FW_PROTO_TCP &&
        r->proto != FW_PROTO_UDP) {
        return -1;
    }
    uint32_t masked = ip4_u32(r->peer) & prefix_mask(r->prefix);
    r->peer[0] = (uint8_t)(masked >> 24);
    r->peer[1] = (uint8_t)(masked >> 16);
    r->peer[2] = (uint8_t)(masked >> 8);
    r->peer[3] = (uint8_t)masked;
    return 0;
}

static int rule_same(const fw_rule *a, const fw_rule *b) {
    if (a->enabled != b->enabled || a->dir != b->dir ||
        a->action != b->action || a->proto != b->proto ||
        a->prefix != b->prefix || a->port != b->port) {
        return 0;
    }
    for (int i = 0; i < 4; i++) {
        if (a->peer[i] != b->peer[i]) {
            return 0;
        }
    }
    return 1;
}

int fw_add_rule(fw_state *st, const fw_rule *r_in) {
    fw_rule r = *r_in;
    r.hits = 0;
    if (fw_rule_validate(&r) != 0) {
        return -2;
    }
    for (int i = 0; i < st->count; i++) {
        if (rule_same(&st->rules[i], &r)) {
            return -3;
        }
    }
    if (st->count >= FW_MAX_RULES) {
        return -1;
    }
    st->rules[st->count] = r;
    fw_flush_conns(st);
    return st->count++;
}

int fw_delete_rule(fw_state *st, int idx) {
    if (idx < 0 || idx >= st->count) {
        return -1;
    }
    for (int i = idx; i + 1 < st->count; i++) {
        st->rules[i] = st->rules[i + 1];
    }
    st->count--;
    fw_flush_conns(st);
    return 0;
}

int fw_set_enabled(fw_state *st, int idx, int enabled) {
    if (idx < 0 || idx >= st->count) {
        return -1;
    }
    st->rules[idx].enabled = enabled ? 1 : 0;
    fw_flush_conns(st);
    return 0;
}

void fw_clear_rules(fw_state *st) {
    st->count = 0;
    fw_flush_conns(st);
}

int fw_set_default(fw_state *st, int dir, int action) {
    if (action != FW_ALLOW && action != FW_DENY) {
        return -1;
    }
    if (dir == FW_DIR_IN) {
        st->default_in = (uint8_t)action;
    } else if (dir == FW_DIR_OUT) {
        st->default_out = (uint8_t)action;
    } else {
        return -1;
    }
    fw_flush_conns(st);
    return 0;
}

/* ---- 評価 ---- */

static int rule_matches(const fw_rule *r, const fw_packet *pkt) {
    if (!r->enabled) {
        return 0;
    }
    if (r->dir != FW_DIR_BOTH && r->dir != pkt->dir) {
        return 0;
    }
    if (r->proto != FW_PROTO_ANY) {
        if (r->proto == FW_PROTO_ICMP) {
            if (pkt->proto != FW_PROTO_ICMP &&
                pkt->proto != FW_PROTO_ICMP6) {
                return 0;
            }
        } else if (r->proto != pkt->proto) {
            return 0;
        }
    }
    if (pkt->peer_v6) {
        /* IPv6 には相手 any のルールだけが一致する。 */
        if (r->prefix != 0) {
            return 0;
        }
    } else if (r->prefix != 0) {
        uint32_t mask = prefix_mask(r->prefix);
        if ((ip4_u32(pkt->peer) & mask) !=
            (ip4_u32(r->peer) & mask)) {
            return 0;
        }
    }
    if (r->port != 0 && r->port != pkt->dport) {
        return 0;
    }
    return 1;
}

static uint32_t conn_ttl(uint8_t proto) {
    if (proto == FW_PROTO_TCP) {
        return FW_CONN_TTL_TCP;
    }
    if (proto == FW_PROTO_ICMP || proto == FW_PROTO_ICMP6) {
        return FW_CONN_TTL_ICMP;
    }
    return FW_CONN_TTL_UDP;
}

/* 受信パケットが確立済み接続への戻りか。 */
static fw_conn *conn_lookup(fw_state *st, const fw_packet *pkt,
                            uint32_t now) {
    for (int i = 0; i < FW_MAX_CONN; i++) {
        fw_conn *c = &st->conns[i];
        if (!c->used || c->proto != pkt->proto ||
            c->peer_v6 != pkt->peer_v6) {
            continue;
        }
        if ((uint32_t)(now - c->last_seen) >
            conn_ttl(c->proto)) {
            continue;
        }
        int same = 1;
        int n = pkt->peer_v6 ? 16 : 4;
        for (int j = 0; j < n; j++) {
            if (c->peer[j] != pkt->peer[j]) {
                same = 0;
            }
        }
        if (!same) {
            continue;
        }
        if (pkt->proto == FW_PROTO_ICMP ||
            pkt->proto == FW_PROTO_ICMP6) {
            /* エコー応答だけを戻りとみなす。 */
            uint8_t reply = pkt->proto == FW_PROTO_ICMP ? 0 : 129;
            if (pkt->icmp_type != reply ||
                pkt->icmp_id != c->local_port) {
                continue;
            }
        } else {
            if (pkt->sport != c->peer_port ||
                pkt->dport != c->local_port) {
                continue;
            }
        }
        return c;
    }
    return NULL;
}

/* 送信を許可した接続を記録する (戻りを通すため)。 */
static void conn_track(fw_state *st, const fw_packet *pkt,
                       uint32_t now) {
    if (pkt->proto != FW_PROTO_TCP &&
        pkt->proto != FW_PROTO_UDP &&
        pkt->proto != FW_PROTO_ICMP &&
        pkt->proto != FW_PROTO_ICMP6) {
        return;
    }
    if ((pkt->proto == FW_PROTO_ICMP && pkt->icmp_type != 8) ||
        (pkt->proto == FW_PROTO_ICMP6 &&
         pkt->icmp_type != 128)) {
        /* エコー要求以外 (応答など) は記録しない。
         * 応答への「戻り」は存在しないため。 */
        return;
    }
    uint16_t peer_port = pkt->dport;
    uint16_t local_port = pkt->sport;
    if (pkt->proto == FW_PROTO_ICMP ||
        pkt->proto == FW_PROTO_ICMP6) {
        peer_port = 0;
        local_port = pkt->icmp_id;
    }
    fw_conn *slot = NULL;
    fw_conn *oldest = NULL;
    for (int i = 0; i < FW_MAX_CONN; i++) {
        fw_conn *c = &st->conns[i];
        if (!c->used) {
            if (slot == NULL) {
                slot = c;
            }
            continue;
        }
        if (oldest == NULL ||
            (uint32_t)(now - c->last_seen) >
                (uint32_t)(now - oldest->last_seen)) {
            oldest = c;
        }
        if (c->proto == pkt->proto &&
            c->peer_v6 == pkt->peer_v6 &&
            c->peer_port == peer_port &&
            c->local_port == local_port) {
            int same = 1;
            int n = pkt->peer_v6 ? 16 : 4;
            for (int j = 0; j < n; j++) {
                if (c->peer[j] != pkt->peer[j]) {
                    same = 0;
                }
            }
            if (same) {
                c->last_seen = now;
                return;
            }
        }
    }
    if (slot == NULL) {
        slot = oldest; /* 満杯なら最古を追い出す */
    }
    if (slot == NULL) {
        return;
    }
    slot->used = 1;
    slot->proto = pkt->proto;
    slot->peer_v6 = pkt->peer_v6;
    for (int j = 0; j < 16; j++) {
        slot->peer[j] = pkt->peer[j];
    }
    slot->peer_port = peer_port;
    slot->local_port = local_port;
    slot->last_seen = now;
}

static int evaluate(fw_state *st, const fw_packet *pkt,
                    uint32_t now, int count) {
    if (pkt->exception) {
        if (count) {
            st->exception_hits++;
        }
        return FW_ALLOW;
    }
    for (int i = 0; i < st->count; i++) {
        if (rule_matches(&st->rules[i], pkt)) {
            if (count) {
                st->rules[i].hits++;
                if (pkt->dir == FW_DIR_OUT &&
                    st->rules[i].action == FW_ALLOW) {
                    conn_track(st, pkt, now);
                }
            }
            return st->rules[i].action;
        }
    }
    if (pkt->dir == FW_DIR_IN) {
        fw_conn *c = conn_lookup(st, pkt, now);
        if (c != NULL) {
            if (count) {
                st->established_hits++;
                c->last_seen = now;
            }
            return FW_ALLOW;
        }
    }
    if (count) {
        if (pkt->dir == FW_DIR_IN) {
            st->default_hits_in++;
        } else {
            st->default_hits_out++;
            if (st->default_out == FW_ALLOW) {
                conn_track(st, pkt, now);
            }
        }
    }
    return pkt->dir == FW_DIR_IN ? st->default_in
                                 : st->default_out;
}

int fw_evaluate(fw_state *st, const fw_packet *pkt,
                uint32_t now) {
    return evaluate(st, pkt, now, 1);
}

int fw_peek(const fw_state *st, const fw_packet *pkt,
            uint32_t now) {
    /* 数えない評価。conn_lookup は書き換えないので
     * const を外して共用する。 */
    return evaluate((fw_state *)st, pkt, now, 0);
}

/* ---- 文字列の読み書き ---- */

static void cat(char *buf, size_t cap, size_t *p,
                const char *s) {
    while (*s != '\0' && *p + 1 < cap) {
        buf[(*p)++] = *s++;
    }
    if (cap > 0) {
        buf[*p] = '\0';
    }
}

static void cat_uint(char *buf, size_t cap, size_t *p,
                     unsigned v) {
    char rev[12];
    int n = 0;
    if (v == 0) {
        rev[n++] = '0';
    }
    while (v > 0) {
        rev[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    char tmp[12];
    int q = 0;
    while (n > 0) {
        tmp[q++] = rev[--n];
    }
    tmp[q] = '\0';
    cat(buf, cap, p, tmp);
}

static void cat_ip(char *buf, size_t cap, size_t *p,
                   const uint8_t ip[4]) {
    for (int i = 0; i < 4; i++) {
        if (i > 0) {
            cat(buf, cap, p, ".");
        }
        cat_uint(buf, cap, p, ip[i]);
    }
}

static const char *dir_name(int dir) {
    return dir == FW_DIR_IN ? "in"
           : dir == FW_DIR_OUT ? "out"
                               : "both";
}

static const char *proto_name(int proto) {
    return proto == FW_PROTO_TCP ? "tcp"
           : proto == FW_PROTO_UDP ? "udp"
           : proto == FW_PROTO_ICMP ? "icmp"
                                    : "any";
}

size_t fw_format_rule(const fw_rule *r, char *buf,
                      size_t cap) {
    size_t p = 0;
    if (cap > 0) {
        buf[0] = '\0';
    }
    cat(buf, cap, &p, r->enabled ? "[on] " : "[off] ");
    cat(buf, cap, &p, r->action == FW_DENY ? "deny " : "allow ");
    cat(buf, cap, &p, dir_name(r->dir));
    cat(buf, cap, &p, " ");
    cat(buf, cap, &p, proto_name(r->proto));
    cat(buf, cap, &p, " peer=");
    if (r->prefix == 0) {
        cat(buf, cap, &p, "any");
    } else {
        cat_ip(buf, cap, &p, r->peer);
        cat(buf, cap, &p, "/");
        cat_uint(buf, cap, &p, r->prefix);
    }
    cat(buf, cap, &p, " port=");
    if (r->port == 0) {
        cat(buf, cap, &p, "any");
    } else {
        cat_uint(buf, cap, &p, r->port);
    }
    cat(buf, cap, &p, " hits=");
    cat_uint(buf, cap, &p, r->hits);
    return p;
}

int fw_parse_peer(const char *s, uint8_t peer[4],
                  uint8_t *prefix) {
    if (s == NULL) {
        return -1;
    }
    if (str_eq(s, "any")) {
        peer[0] = peer[1] = peer[2] = peer[3] = 0;
        *prefix = 0;
        return 0;
    }
    const char *p = s;
    for (int part = 0; part < 4; part++) {
        int v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10 + (*p - '0');
            digits++;
            p++;
            if (v > 255 || digits > 3) {
                return -1;
            }
        }
        if (digits == 0) {
            return -1;
        }
        peer[part] = (uint8_t)v;
        if (part < 3) {
            if (*p != '.') {
                return -1;
            }
            p++;
        }
    }
    int pre = 32;
    if (*p == '/') {
        p++;
        int v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10 + (*p - '0');
            digits++;
            p++;
            if (v > 32 || digits > 2) {
                return -1;
            }
        }
        if (digits == 0) {
            return -1;
        }
        pre = v;
    }
    if (*p != '\0') {
        return -1;
    }
    *prefix = (uint8_t)pre;
    uint32_t masked = ip4_u32(peer) & prefix_mask(pre);
    peer[0] = (uint8_t)(masked >> 24);
    peer[1] = (uint8_t)(masked >> 16);
    peer[2] = (uint8_t)(masked >> 8);
    peer[3] = (uint8_t)masked;
    return 0;
}

size_t fw_serialize(const fw_state *st, char *buf,
                    size_t cap) {
    size_t p = 0;
    if (cap > 0) {
        buf[0] = '\0';
    }
    cat(buf, cap, &p, "# prism fw v2\n");
    cat(buf, cap, &p, "default in ");
    cat(buf, cap, &p,
        st->default_in == FW_DENY ? "deny\n" : "allow\n");
    cat(buf, cap, &p, "default out ");
    cat(buf, cap, &p,
        st->default_out == FW_DENY ? "deny\n" : "allow\n");
    for (int i = 0; i < st->count; i++) {
        const fw_rule *r = &st->rules[i];
        cat(buf, cap, &p, "rule ");
        cat(buf, cap, &p, r->enabled ? "on " : "off ");
        cat(buf, cap, &p, dir_name(r->dir));
        cat(buf, cap, &p, " ");
        cat(buf, cap, &p,
            r->action == FW_DENY ? "deny " : "allow ");
        cat(buf, cap, &p, proto_name(r->proto));
        cat(buf, cap, &p, " ");
        if (r->prefix == 0) {
            cat(buf, cap, &p, "any");
        } else {
            cat_ip(buf, cap, &p, r->peer);
            cat(buf, cap, &p, "/");
            cat_uint(buf, cap, &p, r->prefix);
        }
        cat(buf, cap, &p, " ");
        if (r->port == 0) {
            cat(buf, cap, &p, "any");
        } else {
            cat_uint(buf, cap, &p, r->port);
        }
        cat(buf, cap, &p, "\n");
    }
    /* 途中で切れたら失敗として返す (中途半端な
     * ファイルを書かないため)。最長行で見積もる。 */
    if (p + 64 >= cap) {
        return (size_t)-1;
    }
    return p;
}

/* 1 行を空白で区切って最大 8 語へ。語数は戻り値。
 * line は書き換える。 */
static int split_words(char *line, char *words[8]) {
    int n = 0;
    char *p = line;
    while (*p != '\0' && n < 8) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        words[n++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p != '\0') {
            *p++ = '\0';
        }
    }
    return n;
}

static int parse_port(const char *s, uint16_t *out) {
    if (str_eq(s, "any")) {
        *out = 0;
        return 0;
    }
    long v = 0;
    int digits = 0;
    for (const char *p = s; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            return -1;
        }
        v = v * 10 + (*p - '0');
        digits++;
        if (v > 65535) {
            return -1;
        }
    }
    if (digits == 0 || v == 0) {
        return -1;
    }
    *out = (uint16_t)v;
    return 0;
}

int fw_parse(const char *text, size_t len, fw_state *st,
             int *bad_lines) {
    fw_init(st);
    int bad = 0;
    size_t off = 0;
    while (off < len) {
        char line[128];
        size_t n = 0;
        int over = 0;
        while (off < len && text[off] != '\n') {
            if (n + 1 < sizeof(line)) {
                line[n++] = text[off];
            } else {
                over = 1;
            }
            off++;
        }
        if (off < len) {
            off++;
        }
        if (n > 0 && line[n - 1] == '\r') {
            n--;
        }
        line[n] = '\0';
        if (over) {
            bad++;
            continue;
        }
        char *words[8];
        int wn = split_words(line, words);
        if (wn == 0 || words[0][0] == '#') {
            continue;
        }
        if (str_eq(words[0], "default") && wn == 3) {
            int dir = str_eq(words[1], "in") ? FW_DIR_IN
                      : str_eq(words[1], "out") ? FW_DIR_OUT
                                                : -1;
            int act = str_eq(words[2], "allow") ? FW_ALLOW
                      : str_eq(words[2], "deny") ? FW_DENY
                                                 : -1;
            if (dir < 0 || act < 0 ||
                fw_set_default(st, dir, act) != 0) {
                bad++;
            }
            continue;
        }
        if (str_eq(words[0], "rule") && wn == 7) {
            fw_rule r;
            for (size_t i = 0; i < sizeof(r); i++) {
                ((uint8_t *)&r)[i] = 0;
            }
            int ok = 1;
            if (str_eq(words[1], "on")) {
                r.enabled = 1;
            } else if (!str_eq(words[1], "off")) {
                ok = 0;
            }
            if (str_eq(words[2], "in")) {
                r.dir = FW_DIR_IN;
            } else if (str_eq(words[2], "out")) {
                r.dir = FW_DIR_OUT;
            } else if (str_eq(words[2], "both")) {
                r.dir = FW_DIR_BOTH;
            } else {
                ok = 0;
            }
            if (str_eq(words[3], "allow")) {
                r.action = FW_ALLOW;
            } else if (str_eq(words[3], "deny")) {
                r.action = FW_DENY;
            } else {
                ok = 0;
            }
            if (str_eq(words[4], "any")) {
                r.proto = FW_PROTO_ANY;
            } else if (str_eq(words[4], "tcp")) {
                r.proto = FW_PROTO_TCP;
            } else if (str_eq(words[4], "udp")) {
                r.proto = FW_PROTO_UDP;
            } else if (str_eq(words[4], "icmp")) {
                r.proto = FW_PROTO_ICMP;
            } else {
                ok = 0;
            }
            if (fw_parse_peer(words[5], r.peer, &r.prefix) !=
                0) {
                ok = 0;
            }
            if (parse_port(words[6], &r.port) != 0) {
                ok = 0;
            }
            int rc = ok ? fw_add_rule(st, &r) : -2;
            if (rc == -1 || rc == -2) {
                bad++;
            }
            /* -3 (重複) は旧形式の読み込みと同じく
             * 黙って 1 件にまとめる。 */
            continue;
        }
        if (wn == 1) {
            /* 旧形式: 1 行 1 IPv4 = 両方向・全プロトコル
             * 遮断。 */
            fw_rule r;
            for (size_t i = 0; i < sizeof(r); i++) {
                ((uint8_t *)&r)[i] = 0;
            }
            r.enabled = 1;
            r.dir = FW_DIR_BOTH;
            r.action = FW_DENY;
            r.proto = FW_PROTO_ANY;
            if (fw_parse_peer(words[0], r.peer, &r.prefix) ==
                    0 &&
                r.prefix == 32) {
                int rc = fw_add_rule(st, &r);
                if (rc == -1 || rc == -2) {
                    bad++;
                }
                continue;
            }
        }
        bad++;
    }
    if (bad_lines != NULL) {
        *bad_lines = bad;
    }
    return st->count;
}
