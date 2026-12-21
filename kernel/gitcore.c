/* PrismOS — Git リポジトリ解析・作成の純粋ロジック
 * (110 本プログラム第 29 弾)。設計と上限は gitcore.h
 * の冒頭コメントを参照。 */
#include "gitcore.h"
/* memset/memcpy/strlen はゲスト側ライブラリと
 * ホストの両方にある。宣言だけ置く (システムの
 * ヘッダを引くと下のマクロと衝突するため)。 */
#define memset __builtin_memset
#define memcpy __builtin_memcpy
#define strlen __builtin_strlen
#include "totp.h"
#include "../shell/inflate.h"
#include "../shell/deflate.h"

/* ---- 小物 ---- */
/* 文字列関数 (ゲスト側ライブラリに無いもの)。 */
static int gc_strcmp(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}
static int gc_strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0') {
            return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
        }
    }
    return 0;
}
static char *gc_strcpy(char *dst, const char *src) {
    char *d = dst;
    while ((*d++ = *src++) != '\0') {
    }
    return dst;
}
static char *gc_strcat(char *dst, const char *src) {
    gc_strcpy(dst + strlen(dst), src);
    return dst;
}
static const char *gc_strchr(const char *s, int c) {
    for (;; s++) {
        if (*s == c) {
            return s;
        }
        if (*s == '\0') {
            return NULL;
        }
    }
}
static int gc_memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i]) {
            return (int)x[i] - (int)y[i];
        }
    }
    return 0;
}
#define strcmp gc_strcmp
#define strncmp gc_strncmp
#define strcpy gc_strcpy
#define strcat gc_strcat
#define strchr gc_strchr
#define memcmp gc_memcmp



static uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16le(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}
static uint32_t rd32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static void wr32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static void wr16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void wr32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static int hex_val(int c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

void git_sha_hex(const uint8_t sha[20], char out[41]) {
    static const char hexd[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) {
        out[i * 2] = hexd[sha[i] >> 4];
        out[i * 2 + 1] = hexd[sha[i] & 15];
    }
    out[40] = '\0';
}

int git_parse_hex(const char *s, uint8_t sha_out[20]) {
    for (int i = 0; i < 20; i++) {
        int hi = hex_val((uint8_t)s[i * 2]);
        int lo = hex_val((uint8_t)s[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        sha_out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

static void sha1_of(const uint8_t *data, size_t len,
                    uint8_t out[20]) {
    prism_sha1 c;
    sha1_init(&c);
    sha1_update(&c, data, len);
    sha1_final(&c, out);
}

static uint32_t crc32_of(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^
                  (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t adler32_of(const uint8_t *data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* 文字列を上限つきで写す。 */
static void copy_capped(char *dst, size_t cap, const char *src,
                        size_t len) {
    if (cap == 0) {
        return;
    }
    size_t n = len < cap - 1 ? len : cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* arena から確保する。足りなければ NULL。 */
static uint8_t *arena_alloc(git_repo *repo, size_t len) {
    size_t aligned = (len + 7) & ~(size_t)7;
    if (aligned > repo->arena_cap - repo->arena_used) {
        return NULL;
    }
    uint8_t *p = repo->arena + repo->arena_used;
    repo->arena_used += aligned;
    return p;
}

/* ---- パス・参照名の検査 ---- */

int git_path_safe(const char *path) {
    if (path == NULL || path[0] == '\0' || path[0] == '/') {
        return 0;
    }
    size_t comp = 0;
    for (size_t i = 0;; i++) {
        char c = path[i];
        if (c == '/' || c == '\0') {
            if (comp == 0) {
                return 0; /* 空要素 (連続 / や末尾 /) */
            }
            const char *s = path + i - comp;
            if (comp == 1 && s[0] == '.') {
                return 0;
            }
            if (comp == 2 && s[0] == '.' && s[1] == '.') {
                return 0;
            }
            if (comp == 4 && memcmp(s, ".git", 4) == 0) {
                return 0;
            }
            comp = 0;
            if (c == '\0') {
                break;
            }
            continue;
        }
        if ((uint8_t)c < 0x20 || c == 0x7F) {
            return 0;
        }
        comp++;
    }
    return 1;
}

int git_ref_name_ok(const char *name) {
    if (name == NULL || strncmp(name, "refs/", 5) != 0) {
        return 0;
    }
    size_t n = strlen(name);
    if (n < 6 || n >= GIT_REF_NAME || name[n - 1] == '/' ||
        name[n - 1] == '.') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)name[i];
        if (c < 0x20 || c == 0x7F || c == ' ' || c == '~' ||
            c == '^' || c == ':' || c == '?' || c == '*' ||
            c == '[' || c == '\\') {
            return 0;
        }
        if (c == '.' && name[i + 1] == '.') {
            return 0;
        }
        if (c == '/' && name[i + 1] == '/') {
            return 0;
        }
        if (c == '.' && i > 0 && name[i - 1] == '/') {
            return 0; /* 要素が . で始まる */
        }
    }
    if (n >= 5 && strcmp(name + n - 5, ".lock") == 0) {
        return 0;
    }
    return 1;
}

/* ZIP エントリ名の検査。書き直す ZIP に危険な名前を
 * 含めないため、絶対パス・".." 要素・制御文字・
 * バックスラッシュを拒否する。末尾 / のフォルダ
 * エントリは許す。 */
static int zip_name_ok(const char *name) {
    if (name[0] == '\0' || name[0] == '/') {
        return 0;
    }
    size_t comp = 0;
    for (size_t i = 0;; i++) {
        char c = name[i];
        if (c == '/' || c == '\0') {
            if (comp == 0 && c == '/' && name[i + 1] != '\0') {
                return 0; /* 連続 / */
            }
            if (comp == 2 && name[i - 2] == '.' &&
                name[i - 1] == '.') {
                return 0;
            }
            comp = 0;
            if (c == '\0') {
                break;
            }
            continue;
        }
        if ((uint8_t)c < 0x20 || c == 0x7F || c == '\\') {
            return 0;
        }
        comp++;
    }
    return 1;
}

/* ---- エントリ表 ---- */

git_entry *git_find_entry(git_repo *repo, const char *path) {
    for (int i = 0; i < repo->nentries; i++) {
        git_entry *e = &repo->entries[i];
        if (!e->deleted && strcmp(e->path, path) == 0) {
            return e;
        }
    }
    return NULL;
}

git_entry *git_find_git_entry(git_repo *repo, const char *rel) {
    char path[GIT_MAX_PATH];
    size_t pl = strlen(repo->prefix);
    size_t rl = strlen(rel);
    if (pl + 5 + rl >= sizeof(path)) {
        return NULL;
    }
    memcpy(path, repo->prefix, pl);
    memcpy(path + pl, ".git/", 5);
    memcpy(path + pl + 5, rel, rl + 1);
    return git_find_entry(repo, path);
}

/* エントリを作る/置き換える。中身は arena へ写す。 */
static int set_entry(git_repo *repo, const char *path,
                     const uint8_t *data, size_t len) {
    if (strlen(path) >= GIT_MAX_PATH) {
        return GIT_ERR_LIMIT;
    }
    git_entry *e = git_find_entry(repo, path);
    if (e == NULL) {
        if (repo->nentries >= GIT_MAX_ENTRIES) {
            return GIT_ERR_LIMIT;
        }
        e = &repo->entries[repo->nentries++];
        memset(e, 0, sizeof(*e));
        strcpy(e->path, path);
    }
    uint8_t *copy = arena_alloc(repo, len > 0 ? len : 1);
    if (copy == NULL) {
        return GIT_ERR_LIMIT;
    }
    memcpy(copy, data, len);
    e->data = copy;
    e->size = (uint32_t)len;
    e->deleted = 0;
    return GIT_OK;
}

static int set_git_entry(git_repo *repo, const char *rel,
                         const uint8_t *data, size_t len) {
    char path[GIT_MAX_PATH];
    size_t pl = strlen(repo->prefix);
    size_t rl = strlen(rel);
    if (pl + 5 + rl >= sizeof(path)) {
        return GIT_ERR_LIMIT;
    }
    memcpy(path, repo->prefix, pl);
    memcpy(path + pl, ".git/", 5);
    memcpy(path + pl + 5, rel, rl + 1);
    return set_entry(repo, path, data, len);
}

/* ---- ZIP 読み取り ---- */

/* 中央ディレクトリを読み、全エントリを arena へ展開
 * する。CRC も検証する。 */
static int zip_load(git_repo *repo, const uint8_t *zip,
                    size_t zip_len) {
    if (zip_len < 22) {
        return GIT_ERR_FORMAT;
    }
    /* 終端レコードを探す (コメント最大 64KB)。 */
    size_t scan = zip_len > 65557 ? zip_len - 65557 : 0;
    size_t eocd = 0;
    int found = 0;
    for (size_t i = zip_len - 22 + 1; i-- > scan;) {
        if (rd32le(zip + i) == 0x06054b50u &&
            i + 22 + rd16le(zip + i + 20) == zip_len) {
            eocd = i;
            found = 1;
            break;
        }
    }
    if (!found) {
        return GIT_ERR_FORMAT;
    }
    uint32_t count = rd16le(zip + eocd + 10);
    uint32_t cd_size = rd32le(zip + eocd + 12);
    uint32_t cd_off = rd32le(zip + eocd + 16);
    if (count == 0xFFFFu || cd_size == 0xFFFFFFFFu ||
        cd_off == 0xFFFFFFFFu) {
        return GIT_ERR_UNSUPPORTED; /* ZIP64 */
    }
    if (count > GIT_MAX_ENTRIES) {
        return GIT_ERR_LIMIT;
    }
    if ((uint64_t)cd_off + cd_size > eocd) {
        return GIT_ERR_FORMAT;
    }
    size_t pos = cd_off;
    for (uint32_t i = 0; i < count; i++) {
        if (pos + 46 > zip_len ||
            rd32le(zip + pos) != 0x02014b50u) {
            return GIT_ERR_FORMAT;
        }
        uint16_t flags = rd16le(zip + pos + 8);
        uint16_t method = rd16le(zip + pos + 10);
        uint32_t crc = rd32le(zip + pos + 16);
        uint32_t comp = rd32le(zip + pos + 20);
        uint32_t size = rd32le(zip + pos + 24);
        uint16_t name_len = rd16le(zip + pos + 28);
        uint16_t extra_len = rd16le(zip + pos + 30);
        uint16_t comment_len = rd16le(zip + pos + 32);
        uint32_t local_off = rd32le(zip + pos + 42);
        if (pos + 46 + name_len + extra_len + comment_len >
            zip_len) {
            return GIT_ERR_FORMAT;
        }
        if (flags & 1) {
            return GIT_ERR_UNSUPPORTED; /* 暗号化 */
        }
        if (method != 0 && method != 8) {
            return GIT_ERR_UNSUPPORTED;
        }
        if (comp == 0xFFFFFFFFu || size == 0xFFFFFFFFu ||
            local_off == 0xFFFFFFFFu) {
            return GIT_ERR_UNSUPPORTED; /* ZIP64 */
        }
        char name[GIT_MAX_PATH];
        if (name_len == 0 || name_len >= GIT_MAX_PATH) {
            return GIT_ERR_LIMIT;
        }
        memcpy(name, zip + pos + 46, name_len);
        name[name_len] = '\0';
        if (!zip_name_ok(name)) {
            return GIT_ERR_FORMAT;
        }
        if (git_find_entry(repo, name) != NULL) {
            return GIT_ERR_FORMAT; /* 重複エントリ */
        }
        /* ローカルヘッダからデータ位置を求める。 */
        if ((uint64_t)local_off + 30 > zip_len ||
            rd32le(zip + local_off) != 0x04034b50u) {
            return GIT_ERR_FORMAT;
        }
        uint16_t lname = rd16le(zip + local_off + 26);
        uint16_t lextra = rd16le(zip + local_off + 28);
        size_t data_off = (size_t)local_off + 30 + lname + lextra;
        if (data_off + comp > zip_len) {
            return GIT_ERR_FORMAT;
        }
        /* フォルダエントリ (末尾 /) は中身なしとして
         * 保持し、書き直しのときも残す。 */
        uint8_t *dst = arena_alloc(repo, size > 0 ? size : 1);
        if (dst == NULL) {
            return GIT_ERR_LIMIT;
        }
        if (method == 0) {
            if (comp != size) {
                return GIT_ERR_FORMAT;
            }
            memcpy(dst, zip + data_off, size);
        } else {
            int n = inflate_decompress(zip + data_off, comp,
                                       dst, size);
            if (n < 0 || (uint32_t)n != size) {
                return GIT_ERR_FORMAT;
            }
        }
        if (crc32_of(dst, size) != crc) {
            return GIT_ERR_FORMAT;
        }
        git_entry *e = &repo->entries[repo->nentries++];
        memset(e, 0, sizeof(*e));
        strcpy(e->path, name);
        e->data = dst;
        e->size = size;
        pos += 46 + name_len + extra_len + comment_len;
    }
    return GIT_OK;
}

/* ---- config (user / objectformat だけ) ---- */

static void trim_copy(char *dst, size_t cap, const char *s,
                      size_t len) {
    while (len > 0 && (*s == ' ' || *s == '\t')) {
        s++;
        len--;
    }
    while (len > 0 &&
           (s[len - 1] == ' ' || s[len - 1] == '\t' ||
            s[len - 1] == '\r')) {
        len--;
    }
    copy_capped(dst, cap, s, len);
}

/* 戻り値: SHA-256 形式なら 1。 */
static int parse_config(git_repo *repo) {
    git_entry *e = git_find_git_entry(repo, "config");
    if (e == NULL) {
        return 0;
    }
    char section[32] = "";
    size_t pos = 0;
    int sha256 = 0;
    while (pos < e->size) {
        size_t line_end = pos;
        while (line_end < e->size && e->data[line_end] != '\n') {
            line_end++;
        }
        const char *line = (const char *)e->data + pos;
        size_t len = line_end - pos;
        pos = line_end + 1;
        size_t i = 0;
        while (i < len && (line[i] == ' ' || line[i] == '\t')) {
            i++;
        }
        if (i >= len || line[i] == '#' || line[i] == ';') {
            continue;
        }
        if (line[i] == '[') {
            size_t j = i + 1;
            while (j < len && line[j] != ']' && line[j] != ' ' &&
                   line[j] != '\t') {
                j++;
            }
            trim_copy(section, sizeof(section), line + i + 1,
                      j - i - 1);
            continue;
        }
        size_t eq = i;
        while (eq < len && line[eq] != '=') {
            eq++;
        }
        if (eq >= len) {
            continue;
        }
        char key[32];
        trim_copy(key, sizeof(key), line + i, eq - i);
        const char *val = line + eq + 1;
        size_t vlen = len - eq - 1;
        if (strcmp(section, "user") == 0 &&
            strcmp(key, "name") == 0) {
            trim_copy(repo->user_name, sizeof(repo->user_name),
                      val, vlen);
        } else if (strcmp(section, "user") == 0 &&
                   strcmp(key, "email") == 0) {
            trim_copy(repo->user_email,
                      sizeof(repo->user_email), val, vlen);
        } else if (strcmp(section, "extensions") == 0 &&
                   strcmp(key, "objectformat") == 0) {
            char v[16];
            trim_copy(v, sizeof(v), val, vlen);
            if (strcmp(v, "sha256") == 0) {
                sha256 = 1;
            }
        }
    }
    return sha256;
}

/* ---- 参照 ---- */

static void refs_upsert(git_repo *repo, const char *name,
                        const uint8_t sha[20]) {
    for (int i = 0; i < repo->nrefs; i++) {
        if (strcmp(repo->refs[i].name, name) == 0) {
            memcpy(repo->refs[i].sha, sha, 20);
            return;
        }
    }
    if (repo->nrefs < GIT_MAX_REFS) {
        git_ref *r = &repo->refs[repo->nrefs++];
        memset(r, 0, sizeof(*r));
        copy_capped(r->name, sizeof(r->name), name,
                    strlen(name));
        memcpy(r->sha, sha, 20);
    }
}

int git_lookup_ref(const git_repo *repo, const char *name,
                   uint8_t sha_out[20]) {
    for (int i = 0; i < repo->nrefs; i++) {
        if (strcmp(repo->refs[i].name, name) == 0) {
            memcpy(sha_out, repo->refs[i].sha, 20);
            return GIT_OK;
        }
    }
    return GIT_ERR_NOTFOUND;
}

/* packed-refs を読み、次に loose 参照で上書きする。 */
static void load_refs(git_repo *repo) {
    git_entry *pr = git_find_git_entry(repo, "packed-refs");
    if (pr != NULL) {
        size_t pos = 0;
        while (pos < pr->size) {
            size_t end = pos;
            while (end < pr->size && pr->data[end] != '\n') {
                end++;
            }
            const char *line = (const char *)pr->data + pos;
            size_t len = end - pos;
            pos = end + 1;
            if (len < 42 || line[0] == '#' || line[0] == '^') {
                continue;
            }
            uint8_t sha[20];
            char hex[41];
            memcpy(hex, line, 40);
            hex[40] = '\0';
            if (line[40] != ' ' || git_parse_hex(hex, sha) != 0) {
                continue;
            }
            char name[GIT_REF_NAME];
            size_t nl = len - 41;
            while (nl > 0 && (line[41 + nl - 1] == '\r' ||
                              line[41 + nl - 1] == ' ')) {
                nl--;
            }
            if (nl == 0 || nl >= sizeof(name)) {
                continue;
            }
            memcpy(name, line + 41, nl);
            name[nl] = '\0';
            if (git_ref_name_ok(name)) {
                refs_upsert(repo, name, sha);
            }
        }
    }
    /* loose 参照: prefix + ".git/refs/..." */
    char base[GIT_MAX_PATH];
    size_t pl = strlen(repo->prefix);
    memcpy(base, repo->prefix, pl);
    memcpy(base + pl, ".git/refs/", 10);
    base[pl + 10] = '\0';
    size_t bl = pl + 10;
    for (int i = 0; i < repo->nentries; i++) {
        git_entry *e = &repo->entries[i];
        if (e->deleted || strncmp(e->path, base, bl) != 0) {
            continue;
        }
        const char *rel = e->path + pl + 5; /* refs/... */
        if (!git_ref_name_ok(rel) || e->size < 40) {
            continue;
        }
        char hex[41];
        memcpy(hex, e->data, 40);
        hex[40] = '\0';
        uint8_t sha[20];
        if (git_parse_hex(hex, sha) == 0) {
            refs_upsert(repo, rel, sha);
        }
    }
}

/* pack 一覧を作り、idx と pack のチェックサムを検証
 * する。 */
static int load_packs(git_repo *repo) {
    char base[GIT_MAX_PATH];
    size_t pl = strlen(repo->prefix);
    memcpy(base, repo->prefix, pl);
    memcpy(base + pl, ".git/objects/pack/", 18);
    base[pl + 18] = '\0';
    size_t bl = pl + 18;
    for (int i = 0; i < repo->nentries; i++) {
        git_entry *e = &repo->entries[i];
        if (e->deleted || strncmp(e->path, base, bl) != 0) {
            continue;
        }
        const char *name = e->path + bl;
        size_t nl = strlen(name);
        if (nl < 5 || strcmp(name + nl - 5, ".pack") != 0) {
            continue;
        }
        if (repo->npacks >= GIT_MAX_PACKS) {
            return GIT_ERR_LIMIT;
        }
        char idxpath[GIT_MAX_PATH];
        if (strlen(e->path) + 1 >= sizeof(idxpath)) {
            return GIT_ERR_LIMIT;
        }
        strcpy(idxpath, e->path);
        strcpy(idxpath + strlen(idxpath) - 5, ".idx");
        git_entry *idx = git_find_entry(repo, idxpath);
        if (idx == NULL) {
            return GIT_ERR_FORMAT; /* idx の無い pack */
        }
        /* idx v2: magic, version, fanout[256] */
        if (idx->size < 8 + 256 * 4 + 40 ||
            rd32be(idx->data) != 0xff744f63u ||
            rd32be(idx->data + 4) != 2) {
            return GIT_ERR_UNSUPPORTED;
        }
        uint32_t count = rd32be(idx->data + 8 + 255 * 4);
        uint64_t need = 8ull + 256ull * 4 + (uint64_t)count * 28 +
                        40;
        if (need > idx->size) {
            return GIT_ERR_FORMAT;
        }
        /* idx 末尾: pack の SHA と idx 自身の SHA。 */
        uint8_t sum[20];
        sha1_of(idx->data, idx->size - 20, sum);
        if (memcmp(sum, idx->data + idx->size - 20, 20) != 0) {
            return GIT_ERR_FORMAT;
        }
        if (e->size < 12 + 20 ||
            memcmp(e->data, "PACK", 4) != 0 ||
            rd32be(e->data + 4) != 2) {
            return GIT_ERR_UNSUPPORTED;
        }
        if (rd32be(e->data + 8) != count) {
            return GIT_ERR_FORMAT;
        }
        sha1_of(e->data, e->size - 20, sum);
        if (memcmp(sum, e->data + e->size - 20, 20) != 0 ||
            memcmp(sum, idx->data + idx->size - 40, 20) != 0) {
            return GIT_ERR_FORMAT;
        }
        git_pack *p = &repo->packs[repo->npacks++];
        p->pack = e->data;
        p->pack_size = e->size;
        p->idx = idx->data;
        p->idx_size = idx->size;
        p->count = count;
    }
    return GIT_OK;
}

int git_open(git_repo *repo, const uint8_t *zip, size_t zip_len,
             uint8_t *arena, size_t arena_cap,
             uint8_t *scratch, size_t scratch_cap,
             uint8_t *scratch2, size_t scratch2_cap) {
    if (repo == NULL || zip == NULL || arena == NULL ||
        scratch == NULL || scratch2 == NULL) {
        return GIT_ERR_ARG;
    }
    memset(repo, 0, sizeof(*repo));
    repo->arena = arena;
    repo->arena_cap = arena_cap;
    repo->scratch = scratch;
    repo->scratch_cap = scratch_cap;
    repo->scratch2 = scratch2;
    repo->scratch2_cap = scratch2_cap;
    int rc = zip_load(repo, zip, zip_len);
    if (rc != GIT_OK) {
        return rc;
    }
    /* .git/HEAD を探し、prefix を決める。 */
    int found = 0;
    for (int i = 0; i < repo->nentries; i++) {
        const char *path = repo->entries[i].path;
        size_t n = strlen(path);
        if (n >= 9 && strcmp(path + n - 9, ".git/HEAD") == 0 &&
            (n == 9 || path[n - 10] == '/')) {
            size_t pl = n - 9;
            if (pl >= sizeof(repo->prefix)) {
                return GIT_ERR_LIMIT;
            }
            memcpy(repo->prefix, path, pl);
            repo->prefix[pl] = '\0';
            found = 1;
            break;
        }
    }
    if (!found) {
        return GIT_ERR_FORMAT; /* .git/HEAD が無い */
    }
    if (parse_config(repo)) {
        return GIT_ERR_UNSUPPORTED; /* SHA-256 形式 */
    }
    rc = load_packs(repo);
    if (rc != GIT_OK) {
        return rc;
    }
    load_refs(repo);
    /* HEAD を解決する。 */
    git_entry *head = git_find_git_entry(repo, "HEAD");
    if (head == NULL || head->size == 0) {
        return GIT_ERR_FORMAT;
    }
    char hbuf[128];
    size_t hl = head->size < sizeof(hbuf) - 1
                    ? head->size
                    : sizeof(hbuf) - 1;
    memcpy(hbuf, head->data, hl);
    hbuf[hl] = '\0';
    while (hl > 0 && (hbuf[hl - 1] == '\n' ||
                      hbuf[hl - 1] == '\r' ||
                      hbuf[hl - 1] == ' ')) {
        hbuf[--hl] = '\0';
    }
    if (strncmp(hbuf, "ref:", 4) == 0) {
        const char *ref = hbuf + 4;
        while (*ref == ' ') {
            ref++;
        }
        if (!git_ref_name_ok(ref)) {
            return GIT_ERR_FORMAT;
        }
        copy_capped(repo->head_ref, sizeof(repo->head_ref),
                    ref, strlen(ref));
        if (git_lookup_ref(repo, ref, repo->head_sha) ==
            GIT_OK) {
            repo->head_valid = 1;
        }
        /* 未誕生ブランチ (コミット前) は head_valid=0 で
         * 開ける。 */
    } else {
        if (hl == 64) {
            return GIT_ERR_UNSUPPORTED; /* SHA-256 */
        }
        if (hl != 40 || git_parse_hex(hbuf, repo->head_sha) != 0) {
            return GIT_ERR_FORMAT;
        }
        repo->head_valid = 1;
    }
    return GIT_OK;
}

/* ---- オブジェクト読み取り ---- */

/* zlib ストリームを展開する。exact が真なら入力長が
 * ちょうどストリーム長として Adler-32 も検証する。
 * pack 内では圧縮長が分からないため exact=0 で呼び、
 * 代わりにオブジェクト SHA の検証で担保する。 */
static int zlib_inflate(const uint8_t *src, size_t src_len,
                        uint8_t *out, size_t cap, int exact) {
    if (src_len < 2 + 4) {
        return GIT_ERR_FORMAT;
    }
    uint32_t cmf = src[0], flg = src[1];
    if ((cmf & 15) != 8 || ((cmf << 8) | flg) % 31 != 0 ||
        (flg & 0x20)) {
        return GIT_ERR_FORMAT; /* 方式違い・辞書あり */
    }
    int n = inflate_decompress(src + 2, src_len - 2 - 4, out,
                               cap);
    if (n < 0) {
        return GIT_ERR_FORMAT;
    }
    if (exact) {
        uint32_t want = rd32be(src + src_len - 4);
        if (adler32_of(out, (size_t)n) != want) {
            return GIT_ERR_FORMAT;
        }
    }
    return n;
}

static int type_from_name(const char *s, size_t len) {
    if (len == 6 && memcmp(s, "commit", 6) == 0) {
        return GIT_OBJ_COMMIT;
    }
    if (len == 4 && memcmp(s, "tree", 4) == 0) {
        return GIT_OBJ_TREE;
    }
    if (len == 4 && memcmp(s, "blob", 4) == 0) {
        return GIT_OBJ_BLOB;
    }
    if (len == 3 && memcmp(s, "tag", 3) == 0) {
        return GIT_OBJ_TAG;
    }
    return 0;
}

static const char *type_name(int type) {
    switch (type) {
    case GIT_OBJ_COMMIT: return "commit";
    case GIT_OBJ_TREE: return "tree";
    case GIT_OBJ_BLOB: return "blob";
    case GIT_OBJ_TAG: return "tag";
    default: return "?";
    }
}

/* loose オブジェクト。無ければ GIT_ERR_NOTFOUND。 */
static int read_loose(git_repo *repo, const uint8_t sha[20],
                      int *type_out, uint8_t *buf, size_t cap) {
    char hex[41];
    git_sha_hex(sha, hex);
    char rel[64];
    memcpy(rel, "objects/", 8);
    rel[8] = hex[0];
    rel[9] = hex[1];
    rel[10] = '/';
    memcpy(rel + 11, hex + 2, 39);
    git_entry *e = git_find_git_entry(repo, rel);
    if (e == NULL) {
        /* SHA-256 形式の loose (62 文字) なら未対応。 */
        char rel256[80];
        memcpy(rel256, "objects/", 8);
        rel256[8] = hex[0];
        rel256[9] = hex[1];
        rel256[10] = '/';
        memset(rel256 + 11, 0, sizeof(rel256) - 11);
        /* 前置き一致で探す。 */
        char base[GIT_MAX_PATH];
        size_t pl = strlen(repo->prefix);
        memcpy(base, repo->prefix, pl);
        memcpy(base + pl, ".git/", 5);
        memcpy(base + pl + 5, rel256, 11);
        base[pl + 16] = '\0';
        for (int i = 0; i < repo->nentries; i++) {
            const char *p = repo->entries[i].path;
            if (strncmp(p, base, pl + 16) == 0 &&
                strlen(p) == pl + 16 + 62) {
                return GIT_ERR_UNSUPPORTED;
            }
        }
        return GIT_ERR_NOTFOUND;
    }
    if (repo->scratch_cap < GIT_OBJ_CAP + 64) {
        return GIT_ERR_LIMIT;
    }
    int n = zlib_inflate(e->data, e->size, repo->scratch,
                         GIT_OBJ_CAP + 64, 1);
    if (n < 0) {
        /* 展開上限を超えた可能性も含め形式エラー扱い
         * にはせず、上限として返す。ただし壊れた入力
         * と区別できないため、まず上限を疑う。 */
        return GIT_ERR_LIMIT;
    }
    /* "<type> <size>\0" を解析し SHA を検証する。 */
    uint8_t sum[20];
    sha1_of(repo->scratch, (size_t)n, sum);
    if (memcmp(sum, sha, 20) != 0) {
        return GIT_ERR_FORMAT;
    }
    size_t sp = 0;
    while (sp < (size_t)n && repo->scratch[sp] != ' ') {
        sp++;
    }
    int type = type_from_name((const char *)repo->scratch, sp);
    if (type == 0 || sp >= (size_t)n) {
        return GIT_ERR_FORMAT;
    }
    size_t pos = sp + 1;
    uint64_t size = 0;
    int digits = 0;
    while (pos < (size_t)n && repo->scratch[pos] >= '0' &&
           repo->scratch[pos] <= '9') {
        size = size * 10 + (repo->scratch[pos] - '0');
        if (size > GIT_OBJ_CAP) {
            return GIT_ERR_LIMIT;
        }
        pos++;
        digits++;
    }
    if (!digits || pos >= (size_t)n ||
        repo->scratch[pos] != 0) {
        return GIT_ERR_FORMAT;
    }
    pos++;
    if (size != (uint64_t)(n - (int)pos)) {
        return GIT_ERR_FORMAT;
    }
    if (size > cap) {
        return GIT_ERR_LIMIT;
    }
    memcpy(buf, repo->scratch + pos, (size_t)size);
    *type_out = type;
    return (int)size;
}

/* idx 内で SHA を探し、pack 内オフセットを返す。 */
static int pack_find(const git_pack *p, const uint8_t sha[20],
                     uint32_t *off_out) {
    const uint8_t *fanout = p->idx + 8;
    uint32_t lo = sha[0] > 0 ? rd32be(fanout + (sha[0] - 1) * 4)
                             : 0;
    uint32_t hi = rd32be(fanout + sha[0] * 4);
    const uint8_t *shas = fanout + 256 * 4;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int cmp = memcmp(shas + (size_t)mid * 20, sha, 20);
        if (cmp == 0) {
            const uint8_t *offs =
                shas + (size_t)p->count * 24;
            uint32_t off = rd32be(offs + (size_t)mid * 4);
            if (off & 0x80000000u) {
                const uint8_t *large =
                    offs + (size_t)p->count * 4;
                uint32_t li = off & 0x7FFFFFFFu;
                if ((uint64_t)(large - p->idx) +
                        (uint64_t)li * 8 + 8 >
                    p->idx_size) {
                    return GIT_ERR_FORMAT;
                }
                uint64_t v =
                    ((uint64_t)rd32be(large + (size_t)li * 8)
                     << 32) |
                    rd32be(large + (size_t)li * 8 + 4);
                if (v > 0xFFFFFFFFu) {
                    return GIT_ERR_LIMIT;
                }
                off = (uint32_t)v;
            }
            *off_out = off;
            return GIT_OK;
        }
        if (cmp < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return GIT_ERR_NOTFOUND;
}

/* pack エントリのヘッダを読む。戻り値はデータ開始位置
 * (負はエラー)。 */
static int pack_entry_header(const git_pack *p, uint32_t off,
                             int *type_out, uint64_t *size_out,
                             uint32_t *base_off_out,
                             uint8_t base_sha_out[20]) {
    if (off < 12 || off >= p->pack_size - 20) {
        return GIT_ERR_FORMAT;
    }
    size_t pos = off;
    uint8_t c = p->pack[pos++];
    int type = (c >> 4) & 7;
    uint64_t size = c & 15;
    int shift = 4;
    while (c & 0x80) {
        if (pos >= p->pack_size - 20 || shift > 60) {
            return GIT_ERR_FORMAT;
        }
        c = p->pack[pos++];
        size |= (uint64_t)(c & 0x7F) << shift;
        shift += 7;
    }
    if (size > GIT_OBJ_CAP) {
        return GIT_ERR_LIMIT;
    }
    *type_out = type;
    *size_out = size;
    if (type == 6) { /* OFS_DELTA */
        if (pos >= p->pack_size - 20) {
            return GIT_ERR_FORMAT;
        }
        c = p->pack[pos++];
        uint64_t base = c & 0x7F;
        while (c & 0x80) {
            if (pos >= p->pack_size - 20) {
                return GIT_ERR_FORMAT;
            }
            c = p->pack[pos++];
            base = ((base + 1) << 7) | (c & 0x7F);
            if (base > off) {
                return GIT_ERR_FORMAT;
            }
        }
        if (base == 0 || base >= off) {
            return GIT_ERR_FORMAT;
        }
        *base_off_out = off - (uint32_t)base;
    } else if (type == 7) { /* REF_DELTA */
        if (pos + 20 > p->pack_size - 20) {
            return GIT_ERR_FORMAT;
        }
        memcpy(base_sha_out, p->pack + pos, 20);
        pos += 20;
    } else if (type < 1 || type > 4) {
        return GIT_ERR_FORMAT;
    }
    return (int)pos;
}

/* デルタを適用する。 */
static int apply_delta(const uint8_t *base, size_t base_len,
                       const uint8_t *delta, size_t delta_len,
                       uint8_t *out, size_t cap) {
    size_t pos = 0;
    uint64_t src_size = 0, dst_size = 0;
    int shift = 0;
    for (;;) {
        if (pos >= delta_len || shift > 56) {
            return GIT_ERR_FORMAT;
        }
        uint8_t c = delta[pos++];
        src_size |= (uint64_t)(c & 0x7F) << shift;
        shift += 7;
        if (!(c & 0x80)) {
            break;
        }
    }
    if (src_size != base_len) {
        return GIT_ERR_FORMAT;
    }
    shift = 0;
    for (;;) {
        if (pos >= delta_len || shift > 56) {
            return GIT_ERR_FORMAT;
        }
        uint8_t c = delta[pos++];
        dst_size |= (uint64_t)(c & 0x7F) << shift;
        shift += 7;
        if (!(c & 0x80)) {
            break;
        }
    }
    if (dst_size > cap || dst_size > GIT_OBJ_CAP) {
        return GIT_ERR_LIMIT;
    }
    size_t out_pos = 0;
    while (pos < delta_len) {
        uint8_t op = delta[pos++];
        if (op & 0x80) {
            uint32_t off = 0, len = 0;
            for (int i = 0; i < 4; i++) {
                if (op & (1 << i)) {
                    if (pos >= delta_len) {
                        return GIT_ERR_FORMAT;
                    }
                    off |= (uint32_t)delta[pos++] << (i * 8);
                }
            }
            for (int i = 0; i < 3; i++) {
                if (op & (0x10 << i)) {
                    if (pos >= delta_len) {
                        return GIT_ERR_FORMAT;
                    }
                    len |= (uint32_t)delta[pos++] << (i * 8);
                }
            }
            if (len == 0) {
                len = 0x10000;
            }
            if ((uint64_t)off + len > base_len ||
                out_pos + len > dst_size) {
                return GIT_ERR_FORMAT;
            }
            memcpy(out + out_pos, base + off, len);
            out_pos += len;
        } else if (op != 0) {
            if (pos + op > delta_len ||
                out_pos + op > dst_size) {
                return GIT_ERR_FORMAT;
            }
            memcpy(out + out_pos, delta + pos, op);
            pos += op;
            out_pos += op;
        } else {
            return GIT_ERR_FORMAT;
        }
    }
    if (out_pos != dst_size) {
        return GIT_ERR_FORMAT;
    }
    return (int)out_pos;
}

/* pack 内オフセットのオブジェクトを読む。デルタ連鎖は
 * たどってから基底側へ順に適用する。buf は
 * GIT_OBJ_CAP 以上の作業バッファで、結果もここへ
 * 入る (デルタ適用は scratch2 と交互に使う)。 */
static int read_pack_at(git_repo *repo, const git_pack *p,
                        uint32_t off, int *type_out,
                        uint8_t *buf, size_t cap) {
    uint32_t chain[GIT_MAX_DELTA_DEPTH];
    int depth = 0;
    uint32_t cur = off;
    int type = 0;
    int cur_len = 0;
    for (;;) {
        uint64_t size = 0;
        uint32_t base_off = 0;
        uint8_t base_sha[20];
        int data_pos = pack_entry_header(p, cur, &type, &size,
                                         &base_off, base_sha);
        if (data_pos < 0) {
            return data_pos;
        }
        if (type >= 1 && type <= 4) {
            if (size > cap) {
                return GIT_ERR_LIMIT;
            }
            int n = zlib_inflate(p->pack + data_pos,
                                 p->pack_size - 20 - data_pos,
                                 buf, cap, 0);
            if (n < 0 || (uint64_t)n != size) {
                return GIT_ERR_FORMAT;
            }
            cur_len = n;
            break;
        }
        if (depth >= GIT_MAX_DELTA_DEPTH) {
            return GIT_ERR_LIMIT;
        }
        chain[depth++] = cur;
        if (type == 6) {
            cur = base_off;
            continue;
        }
        /* REF_DELTA: 基底は同じ pack か loose か別 pack。 */
        uint32_t found_off;
        if (pack_find(p, base_sha, &found_off) == GIT_OK) {
            cur = found_off;
            continue;
        }
        int base_type = 0;
        int n = git_read_object(repo, base_sha, &base_type,
                                buf, cap);
        if (n < 0) {
            return n;
        }
        type = base_type;
        cur_len = n;
        break;
    }
    /* chain[depth-1] が基底に最も近いデルタ。結果は
     * buf と scratch2 を交互に使い、最後に buf へ
     * そろえる。 */
    uint8_t *cur_buf = buf;
    size_t cur_cap = cap;
    for (int i = depth - 1; i >= 0; i--) {
        int dtype = 0;
        uint64_t dsize = 0;
        uint32_t base_off = 0;
        uint8_t base_sha[20];
        int data_pos = pack_entry_header(p, chain[i], &dtype,
                                         &dsize, &base_off,
                                         base_sha);
        if (data_pos < 0) {
            return data_pos;
        }
        if (repo->scratch_cap < GIT_OBJ_CAP ||
            repo->scratch2_cap < GIT_OBJ_CAP) {
            return GIT_ERR_LIMIT;
        }
        int dn = zlib_inflate(p->pack + data_pos,
                              p->pack_size - 20 - data_pos,
                              repo->scratch, GIT_OBJ_CAP, 0);
        if (dn < 0 || (uint64_t)dn != dsize) {
            return GIT_ERR_FORMAT;
        }
        uint8_t *dst = cur_buf == buf ? repo->scratch2 : buf;
        size_t dst_cap = cur_buf == buf ? repo->scratch2_cap
                                        : cap;
        int rn = apply_delta(cur_buf, (size_t)cur_len,
                             repo->scratch, (size_t)dn,
                             dst, dst_cap);
        if (rn < 0) {
            return rn;
        }
        cur_buf = dst;
        cur_cap = dst_cap;
        cur_len = rn;
    }
    (void)cur_cap;
    if (cur_buf != buf) {
        memcpy(buf, cur_buf, (size_t)cur_len);
    }
    *type_out = type;
    return cur_len;
}

/* commit / tag / tree の内部読み取り用。呼び出し側の
 * scratch / scratch2 と競合しないよう専用に持つ。 */
static uint8_t gitcore_obj_buf[GIT_OBJ_CAP];

int git_read_object(git_repo *repo, const uint8_t sha[20],
                    int *type_out, uint8_t *buf, size_t cap) {
    if (repo == NULL || sha == NULL || buf == NULL ||
        buf == repo->scratch || buf == repo->scratch2) {
        return GIT_ERR_ARG;
    }
    int type = 0;
    int n = read_loose(repo, sha, &type, buf, cap);
    if (n >= 0) {
        *type_out = type;
        return n;
    }
    if (n != GIT_ERR_NOTFOUND) {
        return n;
    }
    for (int i = 0; i < repo->npacks; i++) {
        uint32_t off;
        if (pack_find(&repo->packs[i], sha, &off) != GIT_OK) {
            continue;
        }
        n = read_pack_at(repo, &repo->packs[i], off, &type,
                         buf, cap);
        if (n < 0) {
            return n;
        }
        /* pack 内オブジェクトも SHA を検証する。 */
        char hdr[32];
        const char *tn = type_name(type);
        size_t tl = strlen(tn);
        memcpy(hdr, tn, tl);
        hdr[tl] = ' ';
        size_t hp = tl + 1;
        char num[16];
        int ni = 0;
        int v = n;
        if (v == 0) {
            num[ni++] = '0';
        }
        char rev[16];
        int ri = 0;
        while (v > 0) {
            rev[ri++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (ri > 0) {
            num[ni++] = rev[--ri];
        }
        memcpy(hdr + hp, num, (size_t)ni);
        hp += (size_t)ni;
        hdr[hp++] = '\0';
        prism_sha1 c;
        sha1_init(&c);
        sha1_update(&c, (const uint8_t *)hdr, hp);
        sha1_update(&c, buf, (size_t)n);
        uint8_t sum[20];
        sha1_final(&c, sum);
        if (memcmp(sum, sha, 20) != 0) {
            return GIT_ERR_FORMAT;
        }
        *type_out = type;
        return n;
    }
    return GIT_ERR_NOTFOUND;
}

int git_peel_to_commit(git_repo *repo, const uint8_t sha[20],
                       uint8_t out[20]) {
    uint8_t cur[20];
    memcpy(cur, sha, 20);
    for (int depth = 0; depth < 8; depth++) {
        int type = 0;
        int n = git_read_object(repo, cur, &type,
                                gitcore_obj_buf,
                                sizeof(gitcore_obj_buf));
        if (n < 0) {
            return n;
        }
        if (type == GIT_OBJ_COMMIT) {
            memcpy(out, cur, 20);
            return GIT_OK;
        }
        if (type != GIT_OBJ_TAG) {
            return GIT_ERR_FORMAT;
        }
        /* "object <hex>\n" を探す。 */
        int found = 0;
        size_t pos = 0;
        while (pos < (size_t)n) {
            size_t end = pos;
            while (end < (size_t)n &&
                   gitcore_obj_buf[end] != '\n') {
                end++;
            }
            if (end - pos == 47 &&
                memcmp(gitcore_obj_buf + pos, "object ", 7) ==
                    0) {
                char hex[41];
                memcpy(hex, gitcore_obj_buf + pos + 7, 40);
                hex[40] = '\0';
                if (git_parse_hex(hex, cur) != 0) {
                    return GIT_ERR_FORMAT;
                }
                found = 1;
                break;
            }
            if (end == pos) {
                break;
            }
            pos = end + 1;
        }
        if (!found) {
            return GIT_ERR_FORMAT;
        }
    }
    return GIT_ERR_LIMIT;
}

/* ---- コミット解析 ---- */

/* "名前 <メール> 時刻 tz" 行から時刻を取り出す。 */
static int64_t parse_ident_time(const char *s, size_t len) {
    /* 末尾の "tz" の前にある数値を探す。 */
    size_t i = len;
    while (i > 0 && s[i - 1] != ' ') {
        i--;
    }
    if (i == 0) {
        return 0;
    }
    size_t end = i - 1;
    size_t start = end;
    while (start > 0 && s[start - 1] >= '0' &&
           s[start - 1] <= '9') {
        start--;
    }
    if (start == end) {
        return 0;
    }
    int64_t v = 0;
    for (size_t k = start; k < end; k++) {
        v = v * 10 + (s[k] - '0');
    }
    return v;
}

int git_read_commit(git_repo *repo, const uint8_t sha[20],
                    git_commit_detail *detail,
                    char *message, size_t message_cap,
                    char *author_line, size_t author_cap,
                    char *committer_line, size_t committer_cap) {
    int type = 0;
    int n = git_read_object(repo, sha, &type, gitcore_obj_buf,
                            sizeof(gitcore_obj_buf));
    if (n < 0) {
        return n;
    }
    if (type != GIT_OBJ_COMMIT) {
        return GIT_ERR_FORMAT;
    }
    memset(detail, 0, sizeof(*detail));
    if (message != NULL && message_cap > 0) {
        message[0] = '\0';
    }
    if (author_line != NULL && author_cap > 0) {
        author_line[0] = '\0';
    }
    if (committer_line != NULL && committer_cap > 0) {
        committer_line[0] = '\0';
    }
    int have_tree = 0;
    size_t pos = 0;
    const uint8_t *data = gitcore_obj_buf;
    while (pos < (size_t)n) {
        size_t end = pos;
        while (end < (size_t)n && data[end] != '\n') {
            end++;
        }
        size_t len = end - pos;
        const char *line = (const char *)data + pos;
        if (len == 0) {
            /* 空行の後ろがメッセージ。 */
            if (message != NULL) {
                size_t mlen = (size_t)n - (end + 1);
                copy_capped(message, message_cap,
                            (const char *)data + end + 1, mlen);
            }
            break;
        }
        if (len == 45 && memcmp(line, "tree ", 5) == 0) {
            char hex[41];
            memcpy(hex, line + 5, 40);
            hex[40] = '\0';
            if (git_parse_hex(hex, detail->tree) != 0) {
                return GIT_ERR_FORMAT;
            }
            have_tree = 1;
        } else if (len == 47 && memcmp(line, "parent ", 7) == 0) {
            char hex[41];
            memcpy(hex, line + 7, 40);
            hex[40] = '\0';
            uint8_t p[20];
            if (git_parse_hex(hex, p) != 0) {
                return GIT_ERR_FORMAT;
            }
            if (detail->nparents < 2) {
                memcpy(detail->parents[detail->nparents], p,
                       20);
            }
            detail->nparents++;
        } else if (len > 7 && memcmp(line, "author ", 7) == 0) {
            detail->author_time =
                parse_ident_time(line + 7, len - 7);
            if (author_line != NULL) {
                copy_capped(author_line, author_cap, line + 7,
                            len - 7);
            }
        } else if (len > 10 &&
                   memcmp(line, "committer ", 10) == 0) {
            detail->commit_time =
                parse_ident_time(line + 10, len - 10);
            if (committer_line != NULL) {
                copy_capped(committer_line, committer_cap,
                            line + 10, len - 10);
            }
        }
        /* 継続行 (gpgsig 等) は読み飛ばす。 */
        pos = end + 1;
    }
    if (!have_tree) {
        return GIT_ERR_FORMAT;
    }
    return GIT_OK;
}

int git_history(git_repo *repo, const uint8_t tip[20],
                git_commit_info *out, int max,
                int *truncated) {
    if (truncated != NULL) {
        *truncated = 0;
    }
    if (max <= 0) {
        return GIT_ERR_ARG;
    }
    /* 候補列 (SHA と時刻)。out 自体を訪問済み集合に
     * 使う。 */
    static uint8_t frontier_sha[GIT_MAX_COMMITS][20];
    static int64_t frontier_time[GIT_MAX_COMMITS];
    int nfrontier = 0;
    memcpy(frontier_sha[0], tip, 20);
    frontier_time[0] = INT64_MAX;
    nfrontier = 1;
    int count = 0;
    char message[512];
    char author[128];
    while (nfrontier > 0) {
        /* 時刻が最も新しい候補を選ぶ。 */
        int best = 0;
        for (int i = 1; i < nfrontier; i++) {
            if (frontier_time[i] > frontier_time[best]) {
                best = i;
            }
        }
        uint8_t sha[20];
        memcpy(sha, frontier_sha[best], 20);
        nfrontier--;
        memcpy(frontier_sha[best], frontier_sha[nfrontier], 20);
        frontier_time[best] = frontier_time[nfrontier];
        int seen = 0;
        for (int i = 0; i < count; i++) {
            if (memcmp(out[i].sha, sha, 20) == 0) {
                seen = 1;
                break;
            }
        }
        if (seen) {
            continue;
        }
        if (count >= max) {
            if (truncated != NULL) {
                *truncated = 1;
            }
            break;
        }
        git_commit_detail detail;
        int rc = git_read_commit(repo, sha, &detail, message,
                                 sizeof(message), author,
                                 sizeof(author), NULL, 0);
        if (rc != GIT_OK) {
            return rc;
        }
        git_commit_info *ci = &out[count++];
        memset(ci, 0, sizeof(*ci));
        memcpy(ci->sha, sha, 20);
        ci->nparents = detail.nparents;
        for (int i = 0; i < 2 && i < detail.nparents; i++) {
            memcpy(ci->parents[i], detail.parents[i], 20);
        }
        ci->time = detail.commit_time;
        /* 件名はメッセージの 1 行目。 */
        size_t sl = 0;
        while (message[sl] != '\0' && message[sl] != '\n') {
            sl++;
        }
        copy_capped(ci->subject, sizeof(ci->subject), message,
                    sl);
        /* 作者名は " <" の前まで。 */
        size_t al = 0;
        while (author[al] != '\0' &&
               !(author[al] == ' ' && author[al + 1] == '<')) {
            al++;
        }
        copy_capped(ci->author, sizeof(ci->author), author, al);
        for (int i = 0; i < 2 && i < detail.nparents; i++) {
            if (nfrontier >= GIT_MAX_COMMITS) {
                if (truncated != NULL) {
                    *truncated = 1;
                }
                break;
            }
            memcpy(frontier_sha[nfrontier], detail.parents[i],
                   20);
            /* 親の時刻は読むまで分からないため、子の
             * 時刻を上限として使う (通常は親の方が
             * 古い)。 */
            frontier_time[nfrontier] = detail.commit_time;
            nfrontier++;
        }
    }
    return count;
}

/* ---- tree 平坦化 ---- */

/* tree の index 番目のエントリを読む。無ければ
 * GIT_ERR_NOTFOUND。tree 本体は内部バッファに読むため、
 * 呼び出し側は名前と SHA を写し取ってから次へ進む。 */
static int tree_entry_at(git_repo *repo, const uint8_t tree[20],
                         int index, char *name, size_t name_cap,
                         uint32_t *mode_out,
                         uint8_t sha_out[20]) {
    int type = 0;
    int n = git_read_object(repo, tree, &type, gitcore_obj_buf,
                            sizeof(gitcore_obj_buf));
    if (n < 0) {
        return n;
    }
    if (type != GIT_OBJ_TREE) {
        return GIT_ERR_FORMAT;
    }
    size_t pos = 0;
    int cur = 0;
    const uint8_t *data = gitcore_obj_buf;
    while (pos < (size_t)n) {
        size_t sp = pos;
        while (sp < (size_t)n && data[sp] != ' ') {
            sp++;
        }
        if (sp >= (size_t)n || sp == pos) {
            return GIT_ERR_FORMAT;
        }
        uint32_t mode = 0;
        for (size_t i = pos; i < sp; i++) {
            if (data[i] < '0' || data[i] > '7') {
                return GIT_ERR_FORMAT;
            }
            mode = mode * 8 + (uint32_t)(data[i] - '0');
        }
        size_t name_start = sp + 1;
        size_t nul = name_start;
        while (nul < (size_t)n && data[nul] != 0) {
            nul++;
        }
        if (nul >= (size_t)n || nul + 21 > (size_t)n ||
            nul == name_start) {
            return GIT_ERR_FORMAT;
        }
        if (cur == index) {
            size_t nl = nul - name_start;
            if (nl >= name_cap) {
                return GIT_ERR_LIMIT;
            }
            memcpy(name, data + name_start, nl);
            name[nl] = '\0';
            *mode_out = mode;
            memcpy(sha_out, data + nul + 1, 20);
            return GIT_OK;
        }
        cur++;
        pos = nul + 21;
    }
    return GIT_ERR_NOTFOUND;
}

int git_flatten_tree(git_repo *repo, const uint8_t tree_sha[20],
                     git_flat *out, int max) {
    /* 明示スタックで深さ優先に辿る。tree 本体は毎回
     * 読み直す (メモリ上なので安い) ことで、大きな
     * 静的バッファを持たずに済む。 */
    struct {
        uint8_t tree[20];
        int next;
        size_t prefix_len;
    } stack[GIT_MAX_TREE_DEPTH + 1];
    char prefix[GIT_FLAT_PATH];
    prefix[0] = '\0';
    int depth = 0;
    int count = 0;
    memcpy(stack[0].tree, tree_sha, 20);
    stack[0].next = 0;
    stack[0].prefix_len = 0;
    while (depth >= 0) {
        char name[GIT_FLAT_PATH];
        uint32_t mode = 0;
        uint8_t sha[20];
        int rc = tree_entry_at(repo, stack[depth].tree,
                               stack[depth].next, name,
                               sizeof(name), &mode, sha);
        if (rc == GIT_ERR_NOTFOUND) {
            depth--;
            if (depth >= 0) {
                prefix[stack[depth].prefix_len] = '\0';
            }
            continue;
        }
        if (rc != GIT_OK) {
            return rc;
        }
        stack[depth].next++;
        size_t plen = stack[depth].prefix_len;
        size_t nl = strlen(name);
        if (plen + nl + 1 >= GIT_FLAT_PATH) {
            return GIT_ERR_LIMIT;
        }
        memcpy(prefix + plen, name, nl + 1);
        if (mode == 0040000) {
            if (depth >= GIT_MAX_TREE_DEPTH) {
                return GIT_ERR_LIMIT;
            }
            prefix[plen + nl] = '/';
            prefix[plen + nl + 1] = '\0';
            depth++;
            memcpy(stack[depth].tree, sha, 20);
            stack[depth].next = 0;
            stack[depth].prefix_len = plen + nl + 1;
        } else {
            if (count >= max) {
                return GIT_ERR_LIMIT;
            }
            git_flat *f = &out[count++];
            memset(f, 0, sizeof(*f));
            strcpy(f->path, prefix);
            f->mode = mode;
            memcpy(f->sha, sha, 20);
        }
    }
    return count;
}

/* ---- index ---- */

int git_read_index(git_repo *repo, git_flat *out, int max) {
    repo->index_conflicts = 0;
    git_entry *e = git_find_git_entry(repo, "index");
    if (e == NULL) {
        return 0;
    }
    if (e->size < 12 + 20 || memcmp(e->data, "DIRC", 4) != 0) {
        return GIT_ERR_FORMAT;
    }
    uint32_t version = rd32be(e->data + 4);
    if (version != 2) {
        return GIT_ERR_UNSUPPORTED;
    }
    uint32_t count = rd32be(e->data + 8);
    uint8_t sum[20];
    sha1_of(e->data, e->size - 20, sum);
    if (memcmp(sum, e->data + e->size - 20, 20) != 0) {
        return GIT_ERR_FORMAT;
    }
    size_t pos = 12;
    int kept = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (pos + 62 > e->size - 20) {
            return GIT_ERR_FORMAT;
        }
        const uint8_t *ent = e->data + pos;
        uint32_t mode = rd32be(ent + 24);
        uint16_t flags = (uint16_t)((ent[60] << 8) | ent[61]);
        int stage = (flags >> 12) & 3;
        size_t name_len = flags & 0x0FFF;
        size_t entry_len;
        if (name_len < 0x0FFF) {
            entry_len = (62 + name_len + 8) & ~(size_t)7;
        } else {
            /* 名前長が上限表記のときは NUL まで数える。 */
            size_t k = pos + 62;
            while (k < e->size - 20 && e->data[k] != 0) {
                k++;
            }
            name_len = k - (pos + 62);
            entry_len = (62 + name_len + 8) & ~(size_t)7;
        }
        if (pos + entry_len > e->size - 20) {
            return GIT_ERR_FORMAT;
        }
        if (stage != 0) {
            repo->index_conflicts++;
        } else {
            if (kept >= max) {
                return GIT_ERR_LIMIT;
            }
            if (name_len >= GIT_FLAT_PATH) {
                return GIT_ERR_LIMIT;
            }
            git_flat *f = &out[kept++];
            memset(f, 0, sizeof(*f));
            memcpy(f->path, ent + 62, name_len);
            f->path[name_len] = '\0';
            f->mode = mode;
            memcpy(f->sha, ent + 40, 20);
        }
        pos += entry_len;
    }
    /* 拡張は読み飛ばす (末尾チェックサムの手前まで)。 */
    return kept;
}

/* ---- 書き込み ---- */

/* 数値を 10 進で追加する。 */
static size_t append_dec(char *dst, size_t pos, uint64_t v) {
    char rev[24];
    int ri = 0;
    if (v == 0) {
        dst[pos++] = '0';
        return pos;
    }
    while (v > 0) {
        rev[ri++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (ri > 0) {
        dst[pos++] = rev[--ri];
    }
    return pos;
}

static size_t append_i64(char *dst, size_t pos, int64_t v) {
    if (v < 0) {
        dst[pos++] = '-';
        return append_dec(dst, pos, (uint64_t)(-v));
    }
    return append_dec(dst, pos, (uint64_t)v);
}

/* オブジェクトを loose 形式で追加する。既に loose か
 * pack にあれば追加しない。 */
static int write_object(git_repo *repo, int type,
                        const uint8_t *data, size_t len,
                        uint8_t sha_out[20]) {
    if (len > GIT_OBJ_CAP) {
        return GIT_ERR_LIMIT;
    }
    char hdr[32];
    const char *tn = type_name(type);
    size_t hp = strlen(tn);
    memcpy(hdr, tn, hp);
    hdr[hp++] = ' ';
    hp = append_dec(hdr, hp, len);
    hdr[hp++] = '\0';
    prism_sha1 c;
    sha1_init(&c);
    sha1_update(&c, (const uint8_t *)hdr, hp);
    sha1_update(&c, data, len);
    sha1_final(&c, sha_out);
    /* 既存なら何もしない (内容は同一のはず)。 */
    char hex[41];
    git_sha_hex(sha_out, hex);
    char rel[64];
    memcpy(rel, "objects/", 8);
    rel[8] = hex[0];
    rel[9] = hex[1];
    rel[10] = '/';
    memcpy(rel + 11, hex + 2, 39);
    if (git_find_git_entry(repo, rel) != NULL) {
        return GIT_OK;
    }
    for (int i = 0; i < repo->npacks; i++) {
        uint32_t off;
        if (pack_find(&repo->packs[i], sha_out, &off) ==
            GIT_OK) {
            return GIT_OK;
        }
    }
    /* zlib 形式に圧縮する: ヘッダ 2 バイト + DEFLATE +
     * Adler-32。作業領域は scratch (平文) と scratch2
     * (圧縮後) を使う。 */
    if (repo->scratch_cap < hp + len ||
        repo->scratch2_cap < hp + len + 64) {
        return GIT_ERR_LIMIT;
    }
    memcpy(repo->scratch, hdr, hp);
    memcpy(repo->scratch + hp, data, len);
    size_t plain_len = hp + len;
    int cn = deflate_compress_fixed(repo->scratch, plain_len,
                                    repo->scratch2 + 2,
                                    repo->scratch2_cap - 6);
    if (cn < 0) {
        return GIT_ERR_LIMIT;
    }
    repo->scratch2[0] = 0x78;
    repo->scratch2[1] = 0x01; /* 32K 窓・辞書なし・検査桁 */
    wr32be(repo->scratch2 + 2 + cn,
           adler32_of(repo->scratch, plain_len));
    return set_git_entry(repo, rel, repo->scratch2,
                         (size_t)cn + 6);
}

int git_write_blob(git_repo *repo, const uint8_t *data,
                   size_t len, uint8_t sha_out[20]) {
    return write_object(repo, GIT_OBJ_BLOB, data, len, sha_out);
}

/* 平坦化リストの [lo, hi) 区間 (共通接頭辞 prefix_len
 * 文字を除いた残り) から tree を作る。リストはパス順
 * であること。 */
static int build_tree_rec(git_repo *repo, const git_flat *flat,
                          int lo, int hi, size_t prefix_len,
                          uint8_t sha_out[20], int depth) {
    if (depth > GIT_MAX_TREE_DEPTH) {
        return GIT_ERR_LIMIT;
    }
    /* 子 tree の結果を先に集める。作業表は arena から
     * 確保する (解放はしない。コミット 1 回分の消費で、
     * arena が尽きたら上限エラーになりファイルは
     * 変わらない)。 */
    struct tree_item {
        char name[GIT_FLAT_PATH];
        uint32_t mode;
        uint8_t sha[20];
        int is_tree;
    };
    struct tree_item *items = (struct tree_item *)arena_alloc(
        repo, sizeof(struct tree_item) * (size_t)(hi - lo > 0
                                                      ? hi - lo
                                                      : 1));
    if (items == NULL) {
        return GIT_ERR_LIMIT;
    }
    int nitems_local = 0;
    int *ni = &nitems_local;
    int i = lo;
    while (i < hi) {
        const char *rest = flat[i].path + prefix_len;
        const char *slash = strchr(rest, '/');
        if (*ni >= hi - lo) {
            return GIT_ERR_LIMIT;
        }
        if (slash == NULL) {
            size_t nl = strlen(rest);
            if (nl == 0 || nl >= GIT_FLAT_PATH) {
                return GIT_ERR_FORMAT;
            }
            memcpy(items[*ni].name, rest, nl + 1);
            items[*ni].mode = flat[i].mode;
            memcpy(items[*ni].sha, flat[i].sha, 20);
            items[*ni].is_tree = 0;
            (*ni)++;
            i++;
        } else {
            size_t dir_len = (size_t)(slash - rest);
            if (dir_len == 0 || dir_len >= GIT_FLAT_PATH) {
                return GIT_ERR_FORMAT;
            }
            int j = i;
            while (j < hi &&
                   strncmp(flat[j].path + prefix_len, rest,
                           dir_len) == 0 &&
                   flat[j].path[prefix_len + dir_len] == '/') {
                j++;
            }
            uint8_t sub_sha[20];
            int rc = build_tree_rec(repo, flat, i, j,
                                    prefix_len + dir_len + 1,
                                    sub_sha, depth + 1);
            if (rc != GIT_OK) {
                return rc;
            }
            memcpy(items[*ni].name, rest, dir_len);
            items[*ni].name[dir_len] = '\0';
            items[*ni].mode = 0040000;
            memcpy(items[*ni].sha, sub_sha, 20);
            items[*ni].is_tree = 1;
            (*ni)++;
            i = j;
        }
    }
    /* Git の tree 並び順: 名前に、tree の場合は末尾 /
     * を付けたものとして比較する。平坦化リストがパス
     * 順でもこの順序とは限らないため、ここで並べ替える
     * (挿入ソート)。 */
    for (int a = 1; a < *ni; a++) {
        for (int b = a; b > 0; b--) {
            char ka[GIT_FLAT_PATH + 2], kb[GIT_FLAT_PATH + 2];
            strcpy(ka, items[b - 1].name);
            if (items[b - 1].is_tree) {
                strcat(ka, "/");
            }
            strcpy(kb, items[b].name);
            if (items[b].is_tree) {
                strcat(kb, "/");
            }
            if (strcmp(ka, kb) <= 0) {
                break;
            }
            /* 交換 (構造体コピー) */
            char tname[GIT_FLAT_PATH];
            uint32_t tmode;
            uint8_t tsha[20];
            int ttree;
            strcpy(tname, items[b - 1].name);
            tmode = items[b - 1].mode;
            memcpy(tsha, items[b - 1].sha, 20);
            ttree = items[b - 1].is_tree;
            strcpy(items[b - 1].name,
                   items[b].name);
            items[b - 1].mode = items[b].mode;
            memcpy(items[b - 1].sha,
                   items[b].sha, 20);
            items[b - 1].is_tree =
                items[b].is_tree;
            strcpy(items[b].name, tname);
            items[b].mode = tmode;
            memcpy(items[b].sha, tsha, 20);
            items[b].is_tree = ttree;
        }
    }
    /* 本体を組み立てる。write_object が scratch を使う
     * ため、本体は scratch2 側へ置く。ただし
     * write_object は圧縮結果も scratch2 へ書くので、
     * 本体を arena へ一時退避する。 */
    size_t cap = 0;
    for (int k = 0; k < *ni; k++) {
        cap += 16 + strlen(items[k].name) + 21;
    }
    uint8_t *body = arena_alloc(repo, cap > 0 ? cap : 1);
    if (body == NULL) {
        return GIT_ERR_LIMIT;
    }
    size_t pos = 0;
    for (int k = 0; k < *ni; k++) {
        /* モードは 8 進 (先行ゼロなし)。 */
        char mrev[16];
        int mi = 0;
        uint32_t m = items[k].mode;
        if (m == 0) {
            body[pos++] = '0';
        }
        while (m > 0) {
            mrev[mi++] = (char)('0' + (m & 7));
            m >>= 3;
        }
        while (mi > 0) {
            body[pos++] = (uint8_t)mrev[--mi];
        }
        body[pos++] = ' ';
        size_t nl = strlen(items[k].name);
        memcpy(body + pos, items[k].name, nl);
        pos += nl;
        body[pos++] = 0;
        memcpy(body + pos, items[k].sha, 20);
        pos += 20;
    }
    return write_object(repo, GIT_OBJ_TREE, body, pos,
                        sha_out);
}

int git_build_tree(git_repo *repo, const git_flat *flat, int n,
                   uint8_t sha_out[20]) {
    /* パス順・重複なし・安全なパスであることを確認。 */
    for (int i = 0; i < n; i++) {
        if (!git_path_safe(flat[i].path)) {
            return GIT_ERR_FORMAT;
        }
        if (i > 0 && strcmp(flat[i - 1].path, flat[i].path) >=
                         0) {
            return GIT_ERR_ARG;
        }
    }
    return build_tree_rec(repo, flat, 0, n, 0, sha_out, 0);
}

int git_write_commit(git_repo *repo, const uint8_t tree[20],
                     const uint8_t (*parents)[20], int nparents,
                     const char *author_name,
                     const char *author_email, int64_t time,
                     const char *tz, const char *message,
                     uint8_t sha_out[20]) {
    /* 本体を arena へ組み立てる (write_object が
     * scratch を使うため)。 */
    size_t cap = 512 + strlen(author_name) * 2 +
                 strlen(author_email) * 2 + strlen(message) +
                 (size_t)nparents * 48;
    uint8_t *body = arena_alloc(repo, cap);
    if (body == NULL) {
        return GIT_ERR_LIMIT;
    }
    size_t pos = 0;
    char hex[41];
    memcpy(body + pos, "tree ", 5);
    pos += 5;
    git_sha_hex(tree, hex);
    memcpy(body + pos, hex, 40);
    pos += 40;
    body[pos++] = '\n';
    for (int i = 0; i < nparents; i++) {
        memcpy(body + pos, "parent ", 7);
        pos += 7;
        git_sha_hex(parents[i], hex);
        memcpy(body + pos, hex, 40);
        pos += 40;
        body[pos++] = '\n';
    }
    const char *roles[2] = {"author ", "committer "};
    for (int r = 0; r < 2; r++) {
        size_t rl = strlen(roles[r]);
        memcpy(body + pos, roles[r], rl);
        pos += rl;
        size_t nl = strlen(author_name);
        memcpy(body + pos, author_name, nl);
        pos += nl;
        memcpy(body + pos, " <", 2);
        pos += 2;
        size_t el = strlen(author_email);
        memcpy(body + pos, author_email, el);
        pos += el;
        memcpy(body + pos, "> ", 2);
        pos += 2;
        pos = append_i64((char *)body, pos, time);
        body[pos++] = ' ';
        size_t tzl = strlen(tz);
        memcpy(body + pos, tz, tzl);
        pos += tzl;
        body[pos++] = '\n';
    }
    body[pos++] = '\n';
    size_t ml = strlen(message);
    memcpy(body + pos, message, ml);
    pos += ml;
    if (ml == 0 || message[ml - 1] != '\n') {
        body[pos++] = '\n';
    }
    return write_object(repo, GIT_OBJ_COMMIT, body, pos,
                        sha_out);
}

/* reflog へ 1 行追記する。無ければ作る。大きすぎる
 * 場合は追記を諦める (本体の更新は止めない)。 */
static void reflog_append(git_repo *repo, const char *rel,
                          const uint8_t old_sha[20],
                          const uint8_t new_sha[20],
                          const char *identity, int64_t time,
                          const char *tz,
                          const char *log_message) {
    char line[512];
    size_t pos = 0;
    char hex[41];
    git_sha_hex(old_sha, hex);
    memcpy(line + pos, hex, 40);
    pos += 40;
    line[pos++] = ' ';
    git_sha_hex(new_sha, hex);
    memcpy(line + pos, hex, 40);
    pos += 40;
    line[pos++] = ' ';
    size_t il = strlen(identity);
    if (pos + il + 64 >= sizeof(line)) {
        return;
    }
    memcpy(line + pos, identity, il);
    pos += il;
    line[pos++] = ' ';
    pos = append_i64(line, pos, time);
    line[pos++] = ' ';
    size_t tzl = strlen(tz);
    memcpy(line + pos, tz, tzl);
    pos += tzl;
    line[pos++] = '\t';
    size_t ml = strlen(log_message);
    if (pos + ml + 2 >= sizeof(line)) {
        ml = sizeof(line) - pos - 2;
    }
    memcpy(line + pos, log_message, ml);
    pos += ml;
    line[pos++] = '\n';
    line[pos] = '\0';

    git_entry *e = git_find_git_entry(repo, rel);
    size_t old_len = e != NULL ? e->size : 0;
    if (old_len + pos > 65536) {
        return;
    }
    uint8_t *buf = arena_alloc(repo, old_len + pos);
    if (buf == NULL) {
        return;
    }
    if (old_len > 0) {
        memcpy(buf, e->data, old_len);
    }
    memcpy(buf + old_len, line, pos);
    (void)set_git_entry(repo, rel, buf, old_len + pos);
}

int git_update_ref(git_repo *repo, const char *name,
                   const uint8_t sha[20], const char *identity,
                   int64_t time, const char *tz,
                   const char *log_message) {
    if (!git_ref_name_ok(name)) {
        return GIT_ERR_ARG;
    }
    uint8_t old_sha[20];
    memset(old_sha, 0, 20);
    (void)git_lookup_ref(repo, name, old_sha);
    char hex[41];
    git_sha_hex(sha, hex);
    char content[42];
    memcpy(content, hex, 40);
    content[40] = '\n';
    content[41] = '\0';
    int rc = set_git_entry(repo, name,
                           (const uint8_t *)content, 41);
    if (rc != GIT_OK) {
        return rc;
    }
    refs_upsert(repo, name, sha);
    char rel[GIT_MAX_PATH];
    memcpy(rel, "logs/", 5);
    strcpy(rel + 5, name);
    reflog_append(repo, rel, old_sha, sha, identity, time, tz,
                  log_message);
    if (strcmp(repo->head_ref, name) == 0) {
        memcpy(repo->head_sha, sha, 20);
        repo->head_valid = 1;
        reflog_append(repo, "logs/HEAD", old_sha, sha,
                      identity, time, tz, log_message);
    }
    return GIT_OK;
}

int git_delete_ref(git_repo *repo, const char *name) {
    if (!git_ref_name_ok(name)) {
        return GIT_ERR_ARG;
    }
    int found = 0;
    git_entry *e = git_find_git_entry(repo, name);
    if (e != NULL) {
        e->deleted = 1;
        found = 1;
    }
    /* packed-refs からも行を除く。 */
    git_entry *pr = git_find_git_entry(repo, "packed-refs");
    if (pr != NULL) {
        uint8_t *buf = arena_alloc(repo, pr->size + 1);
        if (buf == NULL) {
            return GIT_ERR_LIMIT;
        }
        size_t out = 0;
        size_t pos = 0;
        while (pos < pr->size) {
            size_t end = pos;
            while (end < pr->size && pr->data[end] != '\n') {
                end++;
            }
            size_t len = end - pos;
            int drop = 0;
            if (len > 41 && pr->data[pos + 40] == ' ') {
                size_t nl = len - 41;
                while (nl > 0 &&
                       (pr->data[pos + 41 + nl - 1] == '\r' ||
                        pr->data[pos + 41 + nl - 1] == ' ')) {
                    nl--;
                }
                if (nl == strlen(name) &&
                    memcmp(pr->data + pos + 41, name, nl) ==
                        0) {
                    drop = 1;
                    found = 1;
                }
            }
            if (!drop) {
                size_t total = len + (end < pr->size ? 1 : 0);
                memcpy(buf + out, pr->data + pos, total);
                out += total;
            } else if (pos + len + 1 < pr->size &&
                       pr->data[pos + len + 1] == '^') {
                /* peel 行も一緒に落とす。 */
                size_t e2 = pos + len + 1;
                while (e2 < pr->size && pr->data[e2] != '\n') {
                    e2++;
                }
                end = e2;
            }
            pos = end + 1;
        }
        int rc = set_git_entry(repo, "packed-refs", buf, out);
        if (rc != GIT_OK) {
            return rc;
        }
    }
    char rel[GIT_MAX_PATH];
    memcpy(rel, "logs/", 5);
    strcpy(rel + 5, name);
    git_entry *log = git_find_git_entry(repo, rel);
    if (log != NULL) {
        log->deleted = 1;
    }
    for (int i = 0; i < repo->nrefs; i++) {
        if (strcmp(repo->refs[i].name, name) == 0) {
            repo->nrefs--;
            repo->refs[i] = repo->refs[repo->nrefs];
            found = 1;
            break;
        }
    }
    return found ? GIT_OK : GIT_ERR_NOTFOUND;
}

int git_set_head_ref(git_repo *repo, const char *name,
                     const uint8_t old_sha[20],
                     const uint8_t new_sha[20],
                     const char *identity, int64_t time,
                     const char *tz, const char *log_message) {
    if (!git_ref_name_ok(name)) {
        return GIT_ERR_ARG;
    }
    char content[GIT_REF_NAME + 8];
    memcpy(content, "ref: ", 5);
    strcpy(content + 5, name);
    size_t len = strlen(content);
    content[len++] = '\n';
    int rc = set_git_entry(repo, "HEAD",
                           (const uint8_t *)content, len);
    if (rc != GIT_OK) {
        return rc;
    }
    copy_capped(repo->head_ref, sizeof(repo->head_ref), name,
                strlen(name));
    memcpy(repo->head_sha, new_sha, 20);
    repo->head_valid = 1;
    reflog_append(repo, "logs/HEAD", old_sha, new_sha,
                  identity, time, tz, log_message);
    return GIT_OK;
}

int git_write_index(git_repo *repo, const git_flat *flat,
                    int n) {
    size_t cap = 12 + 20;
    for (int i = 0; i < n; i++) {
        cap += (62 + strlen(flat[i].path) + 8) & ~(size_t)7;
    }
    uint8_t *buf = arena_alloc(repo, cap);
    if (buf == NULL) {
        return GIT_ERR_LIMIT;
    }
    memset(buf, 0, cap);
    memcpy(buf, "DIRC", 4);
    wr32be(buf + 4, 2);
    wr32be(buf + 8, (uint32_t)n);
    size_t pos = 12;
    for (int i = 0; i < n; i++) {
        uint8_t *ent = buf + pos;
        /* stat 情報は 0 (Git は内容ハッシュで判定し直す
         * ため正しく動く)。mode と SHA と名前だけ実値。 */
        wr32be(ent + 24, flat[i].mode);
        memcpy(ent + 40, flat[i].sha, 20);
        size_t nl = strlen(flat[i].path);
        uint16_t flags = (uint16_t)(nl < 0x0FFF ? nl : 0x0FFF);
        ent[60] = (uint8_t)(flags >> 8);
        ent[61] = (uint8_t)flags;
        memcpy(ent + 62, flat[i].path, nl);
        pos += (62 + nl + 8) & ~(size_t)7;
    }
    uint8_t sum[20];
    sha1_of(buf, pos, sum);
    memcpy(buf + pos, sum, 20);
    pos += 20;
    return set_git_entry(repo, "index", buf, pos);
}

/* ---- ZIP 書き出し ---- */

int git_serialize(git_repo *repo, uint8_t *out, size_t cap) {
    size_t pos = 0;
    /* 中央ディレクトリは後段で書くため、各エントリの
     * ローカル位置を覚える。 */
    static uint32_t local_off[GIT_MAX_ENTRIES];
    static uint32_t crcs[GIT_MAX_ENTRIES];
    int written = 0;
    for (int i = 0; i < repo->nentries; i++) {
        git_entry *e = &repo->entries[i];
        if (e->deleted) {
            continue;
        }
        size_t nl = strlen(e->path);
        if (pos + 30 + nl + e->size > cap) {
            return GIT_ERR_LIMIT;
        }
        local_off[i] = (uint32_t)pos;
        crcs[i] = crc32_of(e->data, e->size);
        uint8_t *h = out + pos;
        memset(h, 0, 30);
        wr32le(h, 0x04034b50u);
        wr16le(h + 4, 20);      /* 必要バージョン */
        wr16le(h + 8, 0);       /* 格納 */
        wr16le(h + 10, 0);      /* 時刻 */
        wr16le(h + 12, 0x21);   /* 1980-01-01 */
        wr32le(h + 14, crcs[i]);
        wr32le(h + 18, e->size);
        wr32le(h + 22, e->size);
        wr16le(h + 26, (uint16_t)nl);
        memcpy(h + 30, e->path, nl);
        memcpy(h + 30 + nl, e->data, e->size);
        pos += 30 + nl + e->size;
        written++;
    }
    size_t cd_start = pos;
    for (int i = 0; i < repo->nentries; i++) {
        git_entry *e = &repo->entries[i];
        if (e->deleted) {
            continue;
        }
        size_t nl = strlen(e->path);
        if (pos + 46 + nl > cap) {
            return GIT_ERR_LIMIT;
        }
        uint8_t *h = out + pos;
        memset(h, 0, 46);
        wr32le(h, 0x02014b50u);
        wr16le(h + 4, 20);  /* 作成バージョン */
        wr16le(h + 6, 20);  /* 必要バージョン */
        wr16le(h + 12, 0x21);
        wr32le(h + 16, crcs[i]);
        wr32le(h + 20, e->size);
        wr32le(h + 24, e->size);
        wr16le(h + 28, (uint16_t)nl);
        /* 外部属性: 通常ファイル 0644 (上位 16 ビット)。 */
        wr32le(h + 38, 0x81A40000u);
        wr32le(h + 42, local_off[i]);
        memcpy(h + 46, e->path, nl);
        pos += 46 + nl;
    }
    if (pos + 22 > cap) {
        return GIT_ERR_LIMIT;
    }
    uint8_t *h = out + pos;
    memset(h, 0, 22);
    wr32le(h, 0x06054b50u);
    wr16le(h + 8, (uint16_t)written);
    wr16le(h + 10, (uint16_t)written);
    wr32le(h + 12, (uint32_t)(pos - cd_start));
    wr32le(h + 16, (uint32_t)cd_start);
    pos += 22;
    return (int)pos;
}

#undef strcmp
#undef strncmp
#undef strcpy
#undef strcat
#undef strchr
#undef memcmp
#undef memset
#undef memcpy
#undef strlen
