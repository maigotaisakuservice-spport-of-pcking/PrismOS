/* PrismOS — dbcore tests (110-app program batch 28).
 *
 * Parses real database files generated on the host by
 * scripts/make-sample-db.py (tests/db_fixture.h) plus
 * the built-in sample.db (shell/sample_db.h): header
 * and schema, column parsing, table scans across many
 * pages, overflow pages, WITHOUT ROWID order,
 * generated columns, value formatting for every type
 * (including real numbers from their bit patterns),
 * comparisons and WHERE-style matching, UTF-16 text,
 * an empty database, and refusal of corrupted input
 * (bad magic, truncated file, cyclic page references,
 * out-of-range offsets, reserved serial types).
 */
#include "../kernel/dbcore.h"
#include "../shell/sample_db.h"
#include "db_fixture.h"

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                        \
    do {                                                   \
        checks++;                                          \
        if (!(cond)) {                                     \
            failures++;                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                   #cond);                                 \
        }                                                  \
    } while (0)

static db_info info;
static db_object objects[DB_MAX_OBJECTS];
static int nobjects;
static uint8_t scratch[65536];

static const db_object *find_object(const char *type,
                                    const char *name) {
    for (int i = 0; i < nobjects; i++) {
        if (strcmp(objects[i].type, type) == 0 &&
            strcmp(objects[i].name, name) == 0) {
            return &objects[i];
        }
    }
    return NULL;
}

/* 行を集めるコールバック。payload の写しを arena に
 * 置き、rowid と一緒に覚える。 */
#define MAX_ROWS 400
static uint8_t arena[262144];
static size_t arena_used;
static struct {
    int64_t rowid;
    int has_rowid;
    size_t off;
    size_t len;
} rows[MAX_ROWS];
static int nrows;

static int collect_cb(void *ctx, int64_t rowid,
                      int has_rowid,
                      const uint8_t *payload, size_t len) {
    (void)ctx;
    if (nrows >= MAX_ROWS ||
        arena_used + len > sizeof(arena)) {
        return 0;
    }
    memcpy(arena + arena_used, payload, len);
    rows[nrows].rowid = rowid;
    rows[nrows].has_rowid = has_rowid;
    rows[nrows].off = arena_used;
    rows[nrows].len = len;
    nrows++;
    arena_used += len;
    return 1;
}

static int scan_table(const uint8_t *buf, size_t len,
                      const db_object *obj) {
    db_column cols[DB_MAX_COLS];
    int ncols = 0;
    int wr = 0;
    int virt = 0;
    int trunc = 0;
    CHECK(db_parse_columns(obj->sql, cols, DB_MAX_COLS,
                           &ncols, &wr, &virt,
                           &trunc) == DB_OK);
    nrows = 0;
    arena_used = 0;
    uint32_t got = 0;
    int rc = db_scan(buf, len, &info, obj->rootpage, wr,
                     scratch, sizeof(scratch), collect_cb,
                     NULL, &got);
    CHECK(got == (uint32_t)nrows);
    return rc;
}

static void fmt(int row, int idx, int alias, char *out,
                size_t cap) {
    int type = -1;
    int trunc = 0;
    int rc = db_format_value(
        info.encoding, arena + rows[row].off, rows[row].len,
        idx, rows[row].rowid, alias, out, cap, &type,
        &trunc);
    CHECK(rc >= 0);
}

static void check_fmt(int row, int idx, int alias,
                      const char *want) {
    char buf[8192];
    fmt(row, idx, alias, buf, sizeof(buf));
    checks++;
    if (strcmp(buf, want) != 0) {
        failures++;
        printf("FAIL fmt row=%d idx=%d: got \"%s\" want "
               "\"%s\"\n",
               row, idx, buf, want);
    }
}

static void test_main_fixture(void) {
    int rc = db_parse(db_fixture_main, db_fixture_main_len,
                      &info, objects, DB_MAX_OBJECTS,
                      &nobjects);
    CHECK(rc == DB_OK);
    CHECK(info.page_size == 512);
    CHECK(info.page_count ==
          db_fixture_main_len / 512);
    CHECK(info.encoding == 1);
    CHECK(info.user_version == 7);
    CHECK(info.table_count == 7);
    CHECK(info.index_count >= 1);
    CHECK(info.view_count == 1);
    CHECK(info.trigger_count == 1);
    CHECK(info.objects_truncated == 0);

    const db_object *types = find_object("table", "t_types");
    CHECK(types != NULL);
    CHECK(find_object("index", "idx_types_t") != NULL);
    CHECK(find_object("view", "v_types") != NULL);
    CHECK(find_object("trigger", "trg") != NULL);
    if (types == NULL) {
        return;
    }
    db_column cols[DB_MAX_COLS];
    int ncols = 0, wr = -1, virt = -1, trunc = -1;
    CHECK(db_parse_columns(types->sql, cols, DB_MAX_COLS,
                           &ncols, &wr, &virt,
                           &trunc) == DB_OK);
    CHECK(ncols == 6);
    CHECK(wr == 0 && virt == 0 && trunc == 0);
    CHECK(strcmp(cols[0].name, "id") == 0);
    CHECK(cols[0].pk == 1 && cols[0].rowid_alias == 1);
    CHECK(strcmp(cols[1].decl, "INTEGER") == 0);
    CHECK(strcmp(cols[2].decl, "REAL") == 0);
    CHECK(strcmp(cols[3].decl, "TEXT") == 0);
    CHECK(strcmp(cols[4].decl, "BLOB") == 0);

    CHECK(scan_table(db_fixture_main, db_fixture_main_len,
                     types) == DB_OK);
    CHECK(nrows == 8);
    for (int i = 0; i < nrows; i++) {
        CHECK(rows[i].has_rowid == 1);
        CHECK(rows[i].rowid == i + 1);
    }
    /* id は rowid の別名 (レコード内は NULL)。 */
    check_fmt(0, 0, 1, "1");
    check_fmt(0, 1, 0, "0");
    check_fmt(0, 2, 0, "0"); /* REAL 列でも整数で保存される */
    check_fmt(0, 3, 0, "");
    check_fmt(0, 4, 0, "X''");
    check_fmt(0, 5, 0, "NULL");
    check_fmt(1, 2, 0, "1.5");
    check_fmt(1, 3, 0, "hello");
    check_fmt(1, 4, 0, "X'00ff'");
    check_fmt(2, 1, 0, "-1");
    check_fmt(2, 2, 0, "3.14");
    check_fmt(2, 3, 0, "こんにちは世界");
    check_fmt(3, 1, 0, "9223372036854775807");
    check_fmt(3, 2, 0, "1.0e+300");
    check_fmt(4, 1, 0, "-9223372036854775808");
    check_fmt(4, 2, 0, "1.0e-300");
    check_fmt(5, 1, 0, "1234567890123");
    check_fmt(5, 2, 0, "-0.25");
    check_fmt(6, 1, 0, "NULL");
    check_fmt(6, 3, 0, "NULL");
    check_fmt(7, 2, 0, "Inf");

    /* 型判定。 */
    CHECK(db_value_type(arena + rows[0].off, rows[0].len,
                        5, 0) == DB_VAL_NULL);
    CHECK(db_value_type(arena + rows[1].off, rows[1].len,
                        2, 0) == DB_VAL_REAL);
    CHECK(db_value_type(arena + rows[1].off, rows[1].len,
                        4, 0) == DB_VAL_BLOB);
    CHECK(db_value_type(arena + rows[0].off, rows[0].len,
                        99, 0) == DB_VAL_MISSING);

    /* WHERE 相当。 */
    const uint8_t *p1 = arena + rows[1].off;
    size_t l1 = rows[1].len;
    CHECK(db_value_matches(1, p1, l1, 1, 2, 0, DB_OP_EQ,
                           "1") == 1);
    CHECK(db_value_matches(1, p1, l1, 1, 2, 0, DB_OP_EQ,
                           "1.0") == 1);
    CHECK(db_value_matches(1, p1, l1, 1, 2, 0, DB_OP_GT,
                           "0") == 1);
    CHECK(db_value_matches(1, p1, l1, 1, 2, 0, DB_OP_LT,
                           "0") == 0);
    CHECK(db_value_matches(1, p1, l1, 2, 2, 0, DB_OP_EQ,
                           "1.5") == 1);
    CHECK(db_value_matches(1, p1, l1, 2, 2, 0, DB_OP_GE,
                           "1.50") == 1);
    CHECK(db_value_matches(1, p1, l1, 3, 2, 0, DB_OP_EQ,
                           "hello") == 1);
    CHECK(db_value_matches(1, p1, l1, 3, 2, 0,
                           DB_OP_CONTAINS, "ell") == 1);
    CHECK(db_value_matches(1, p1, l1, 3, 2, 0,
                           DB_OP_CONTAINS, "ELL") == 0);
    const uint8_t *p0 = arena + rows[0].off;
    size_t l0 = rows[0].len;
    CHECK(db_value_matches(1, p0, l0, 5, 1, 0,
                           DB_OP_IS_NULL, "") == 1);
    CHECK(db_value_matches(1, p0, l0, 5, 1, 0, DB_OP_EQ,
                           "") == 0);
    CHECK(db_value_matches(1, p0, l0, 5, 1, 0, DB_OP_NE,
                           "x") == 0);
    CHECK(db_value_matches(1, p1, l1, 5, 2, 0,
                           DB_OP_NOT_NULL, "") == 1);

    /* 値同士の比較: NULL < 数値 < テキスト < ブロブ。 */
    CHECK(db_compare_values(1, p0, l0, 5, 1, 0, p1, l1, 1,
                            2, 0) < 0);
    CHECK(db_compare_values(1, p1, l1, 1, 2, 0, p1, l1, 3,
                            2, 0) < 0);
    CHECK(db_compare_values(1, p1, l1, 3, 2, 0, p1, l1, 4,
                            2, 0) < 0);
    /* 整数 1 と実数 1.5。 */
    CHECK(db_compare_values(1, p1, l1, 1, 2, 0, p1, l1, 2,
                            2, 0) < 0);
    CHECK(db_compare_values(1, p1, l1, 3, 2, 0, p1, l1, 3,
                            2, 0) == 0);
}

static void test_many_and_overflow(void) {
    const db_object *many = find_object("table", "t_many");
    CHECK(many != NULL);
    if (many != NULL) {
        CHECK(scan_table(db_fixture_main,
                         db_fixture_main_len,
                         many) == DB_OK);
        CHECK(nrows == 300);
        int ordered = 1;
        for (int i = 0; i < nrows; i++) {
            if (rows[i].rowid != i + 1) {
                ordered = 0;
            }
        }
        CHECK(ordered);
        check_fmt(0, 1, 0, "value-0001");
        check_fmt(299, 1, 0, "value-0300");
    }
    const db_object *ovf =
        find_object("table", "t_overflow");
    CHECK(ovf != NULL);
    if (ovf != NULL) {
        CHECK(scan_table(db_fixture_main,
                         db_fixture_main_len,
                         ovf) == DB_OK);
        CHECK(nrows == 2);
        char buf[8192];
        fmt(0, 1, 0, buf, sizeof(buf));
        CHECK(strlen(buf) == 5000);
        int pattern_ok = 1;
        for (int i = 0; i < 5000; i++) {
            if (buf[i] != (char)('0' + i % 10)) {
                pattern_ok = 0;
            }
        }
        CHECK(pattern_ok);
        check_fmt(0, 2, 0, "TAIL");
        check_fmt(1, 1, 0, "short");
    }
}

static void test_without_rowid(void) {
    const db_object *wr = find_object("table", "t_wr");
    CHECK(wr != NULL);
    if (wr == NULL) {
        return;
    }
    db_column cols[DB_MAX_COLS];
    int ncols = 0, is_wr = 0, virt = 0, trunc = 0;
    CHECK(db_parse_columns(wr->sql, cols, DB_MAX_COLS,
                           &ncols, &is_wr, &virt,
                           &trunc) == DB_OK);
    CHECK(ncols == 3);
    CHECK(is_wr == 1);
    /* PRIMARY KEY (b, a): b が 1 番、a が 2 番。 */
    CHECK(cols[1].pk == 1);
    CHECK(cols[0].pk == 2);
    CHECK(cols[2].pk == 0);
    /* レコード内では主キー列が先に並ぶ。 */
    CHECK(db_record_index(cols, ncols, 1, 1) == 0);
    CHECK(db_record_index(cols, ncols, 0, 1) == 1);
    CHECK(db_record_index(cols, ncols, 2, 1) == 2);
    CHECK(scan_table(db_fixture_main, db_fixture_main_len,
                     wr) == DB_OK);
    CHECK(nrows == 3);
    CHECK(rows[0].has_rowid == 0);
    /* 主キー順 (b=1,2,3)。 */
    check_fmt(0, db_record_index(cols, ncols, 0, 1), 0,
              "y");
    check_fmt(0, db_record_index(cols, ncols, 1, 1), 0,
              "1");
    check_fmt(0, db_record_index(cols, ncols, 2, 1), 0,
              "world");
    check_fmt(1, db_record_index(cols, ncols, 0, 1), 0,
              "x");
    check_fmt(1, db_record_index(cols, ncols, 2, 1), 0,
              "hello");
    char buf[4096];
    fmt(2, db_record_index(cols, ncols, 2, 1), 0, buf,
        sizeof(buf));
    CHECK(strlen(buf) == 2005);
    CHECK(strncmp(buf, "long:", 5) == 0);
}

static void test_generated_and_alter(void) {
    const db_object *gen = find_object("table", "t_gen");
    CHECK(gen != NULL);
    if (gen != NULL) {
        db_column cols[DB_MAX_COLS];
        int ncols = 0, wr = 0, virt = 0, trunc = 0;
        CHECK(db_parse_columns(gen->sql, cols, DB_MAX_COLS,
                               &ncols, &wr, &virt,
                               &trunc) == DB_OK);
        CHECK(ncols == 4);
        CHECK(cols[2].generated == 1);
        CHECK(cols[3].generated == 2);
        CHECK(db_record_index(cols, ncols, 2, 0) == -1);
        CHECK(db_record_index(cols, ncols, 3, 0) == 2);
        CHECK(scan_table(db_fixture_main,
                         db_fixture_main_len,
                         gen) == DB_OK);
        CHECK(nrows == 2);
        check_fmt(0, 1, 0, "10");
        check_fmt(0, 2, 0, "11"); /* STORED 生成列 */
        check_fmt(1, 2, 0, "21");
    }
    const db_object *alt = find_object("table", "t_alter");
    CHECK(alt != NULL);
    if (alt != NULL) {
        CHECK(scan_table(db_fixture_main,
                         db_fixture_main_len,
                         alt) == DB_OK);
        CHECK(nrows == 2);
        /* 追加前の行には extra が保存されていない。 */
        check_fmt(0, 2, 0, "(default)");
        check_fmt(1, 2, 0, "given");
    }
    const db_object *odd = find_object("table", "odd name");
    CHECK(odd != NULL);
    if (odd != NULL) {
        db_column cols[DB_MAX_COLS];
        int ncols = 0, wr = 0, virt = 0, trunc = 0;
        CHECK(db_parse_columns(odd->sql, cols, DB_MAX_COLS,
                               &ncols, &wr, &virt,
                               &trunc) == DB_OK);
        CHECK(ncols == 2);
        CHECK(strcmp(cols[0].name, "select") == 0);
        CHECK(strcmp(cols[1].name, "a b") == 0);
        CHECK(scan_table(db_fixture_main,
                         db_fixture_main_len,
                         odd) == DB_OK);
        CHECK(nrows == 1);
        check_fmt(0, 0, 0, "q");
        check_fmt(0, 1, 0, "7");
    }
}

static void test_utf16_and_empty(void) {
    CHECK(db_parse(db_fixture_utf16, db_fixture_utf16_len,
                   &info, objects, DB_MAX_OBJECTS,
                   &nobjects) == DB_OK);
    CHECK(info.encoding == 2);
    const db_object *t = find_object("table", "t");
    CHECK(t != NULL);
    if (t != NULL) {
        CHECK(scan_table(db_fixture_utf16,
                         db_fixture_utf16_len, t) == DB_OK);
        CHECK(nrows == 2);
        check_fmt(0, 1, 0, "こんにちは");
        check_fmt(1, 1, 0, "世界");
        const uint8_t *p = arena + rows[0].off;
        CHECK(db_value_matches(2, p, rows[0].len, 1, 1, 0,
                               DB_OP_CONTAINS,
                               "にち") == 1);
    }
    CHECK(db_parse(db_fixture_empty, db_fixture_empty_len,
                   &info, objects, DB_MAX_OBJECTS,
                   &nobjects) == DB_OK);
    CHECK(info.table_count == 0);
    CHECK(nobjects == 0);
}

static void test_sample(void) {
    CHECK(db_parse(prism_sample_db, prism_sample_db_len,
                   &info, objects, DB_MAX_OBJECTS,
                   &nobjects) == DB_OK);
    CHECK(info.page_size == 512);
    CHECK(info.user_version == 3);
    CHECK(info.table_count == 3);
    CHECK(info.view_count == 1);
    const db_object *users = find_object("table", "users");
    CHECK(users != NULL);
    if (users != NULL) {
        CHECK(scan_table(prism_sample_db,
                         prism_sample_db_len,
                         users) == DB_OK);
        CHECK(nrows == 6);
        check_fmt(0, 1, 0, "佐藤花");
        check_fmt(0, 3, 0, "3.14");
        check_fmt(1, 4, 0, "NULL");
        char buf[4096];
        fmt(3, 4, 0, buf, sizeof(buf));
        CHECK(strlen(buf) > 1000); /* オーバーフロー行 */
    }
    const db_object *items = find_object("table", "items");
    CHECK(items != NULL);
    if (items != NULL) {
        CHECK(scan_table(prism_sample_db,
                         prism_sample_db_len,
                         items) == DB_OK);
        CHECK(nrows == 4);
    }
    const db_object *notes = find_object("table", "notes");
    CHECK(notes != NULL);
    if (notes != NULL) {
        CHECK(scan_table(prism_sample_db,
                         prism_sample_db_len,
                         notes) == DB_OK);
        CHECK(nrows == 60);
    }
}

static void test_real_format(void) {
    /* ビット列を直接渡す (浮動小数点リテラルは
     * テスト側でも使わない)。 */
    static const struct {
        uint64_t bits;
        const char *want;
    } cases[] = {
        {0x0000000000000000ULL, "0.0"},
        {0x8000000000000000ULL, "0.0"},
        {0x3FF8000000000000ULL, "1.5"},
        {0x40091EB851EB851FULL, "3.14"},
        {0x3FD0000000000000ULL, "0.25"},
        {0x4059000000000000ULL, "100.0"},
        {0x3E70000000000000ULL, "5.96046447753906e-08"},
        {0x7FF0000000000000ULL, "Inf"},
        {0xFFF0000000000000ULL, "-Inf"},
        {0x7FF8000000000000ULL, "NaN"},
        {0x0000000000000001ULL, "4.94065645841247e-324"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]);
         i++) {
        char buf[128];
        int rc = db_format_real_bits(cases[i].bits, buf,
                                     sizeof(buf));
        CHECK(rc >= 0);
        checks++;
        if (strcmp(buf, cases[i].want) != 0) {
            failures++;
            printf("FAIL real %llx: got \"%s\" want \"%s\"\n",
                   (unsigned long long)cases[i].bits, buf,
                   cases[i].want);
        }
    }
}

static uint8_t mut[262144];

static int parse_mut(size_t len) {
    return db_parse(mut, len, &info, objects,
                    DB_MAX_OBJECTS, &nobjects);
}

static void test_corrupt(void) {
    size_t len = db_fixture_main_len;
    CHECK(len <= sizeof(mut));
    /* 壊れたマジック。 */
    memcpy(mut, db_fixture_main, len);
    mut[0] = 'X';
    CHECK(parse_mut(len) == DB_ERR_FORMAT);
    /* 短すぎる。 */
    CHECK(parse_mut(100) == DB_ERR_FORMAT);
    /* 切り捨て (ページ境界でない / 申告より短い)。 */
    memcpy(mut, db_fixture_main, len);
    CHECK(parse_mut(len - 256) == DB_ERR_FORMAT);
    CHECK(parse_mut(len - 512) == DB_ERR_FORMAT);
    /* ページサイズが 2 の冪でない。 */
    memcpy(mut, db_fixture_main, len);
    mut[16] = 0x03;
    mut[17] = 0x00;
    CHECK(parse_mut(len) == DB_ERR_FORMAT);
    /* 文字コードが不正。 */
    memcpy(mut, db_fixture_main, len);
    mut[59] = 9;
    CHECK(parse_mut(len) == DB_ERR_FORMAT);
    /* スキーマページの型が不正。 */
    memcpy(mut, db_fixture_main, len);
    mut[100] = 0x7F;
    CHECK(parse_mut(len) == DB_ERR_FORMAT);
    /* セル数がページに収まらない。 */
    memcpy(mut, db_fixture_main, len);
    mut[103] = 0xFF;
    mut[104] = 0xFF;
    CHECK(parse_mut(len) == DB_ERR_FORMAT);
    /* セル位置が範囲外。 */
    memcpy(mut, db_fixture_main, len);
    mut[108] = 0xFF;
    mut[109] = 0xFF;
    CHECK(parse_mut(len) == DB_ERR_FORMAT);

    /* 表走査側の破損: ルートページを自分自身へ
     * 向ける循環と、範囲外ページ。 */
    CHECK(db_parse(db_fixture_main, len, &info, objects,
                   DB_MAX_OBJECTS, &nobjects) == DB_OK);
    const db_object *many = find_object("table", "t_many");
    CHECK(many != NULL);
    if (many != NULL) {
        uint32_t got = 0;
        nrows = 0;
        arena_used = 0;
        CHECK(db_scan(db_fixture_main, len, &info,
                      info.page_count + 5, 0, scratch,
                      sizeof(scratch), collect_cb, NULL,
                      &got) == DB_ERR_FORMAT);
        CHECK(db_scan(db_fixture_main, len, &info, 0, 0,
                      scratch, sizeof(scratch), collect_cb,
                      NULL, &got) == DB_ERR_ARG);
        /* 内部ページの子をルート自身へ書き換える。 */
        memcpy(mut, db_fixture_main, len);
        size_t root_off =
            (size_t)(many->rootpage - 1) * 512;
        CHECK(mut[root_off] == 5); /* 内部ページのはず */
        uint32_t cell0 =
            (uint32_t)((mut[root_off + 12] << 8) |
                       mut[root_off + 13]);
        mut[root_off + cell0 + 0] = 0;
        mut[root_off + cell0 + 1] = 0;
        mut[root_off + cell0 + 2] = 0;
        mut[root_off + cell0 + 3] =
            (uint8_t)many->rootpage;
        nrows = 0;
        arena_used = 0;
        CHECK(db_scan(mut, len, &info, many->rootpage, 0,
                      scratch, sizeof(scratch), collect_cb,
                      NULL, &got) == DB_ERR_FORMAT);
        /* payload 長を巨大にする。 */
        memcpy(mut, db_fixture_main, len);
        const db_object *types =
            find_object("table", "t_types");
        CHECK(types != NULL);
        if (types != NULL) {
            size_t off = (size_t)(types->rootpage - 1) * 512;
            uint32_t c0 =
                (uint32_t)((mut[off + 8] << 8) |
                           mut[off + 9]);
            /* varint を 0xFF 0xFF 0x7F (巨大) にする。
             * 元のセル先頭を上書きするだけの破損。 */
            mut[off + c0] = 0xFF;
            mut[off + c0 + 1] = 0xFF;
            mut[off + c0 + 2] = 0x7F;
            nrows = 0;
            arena_used = 0;
            int rc = db_scan(mut, len, &info,
                             types->rootpage, 0, scratch,
                             sizeof(scratch), collect_cb,
                             NULL, &got);
            CHECK(rc == DB_ERR_LIMIT ||
                  rc == DB_ERR_FORMAT);
        }
    }
    /* 予約済みシリアル型 10 のレコード。 */
    {
        uint8_t rec[4] = {2, 10, 0, 0};
        CHECK(db_value_type(rec, sizeof(rec), 0, 0) ==
              DB_VAL_MISSING);
        char buf[32];
        int type = 0, trunc = 0;
        CHECK(db_format_value(1, rec, sizeof(rec), 0, 0, 0,
                              buf, sizeof(buf), &type,
                              &trunc) == DB_ERR_FORMAT);
    }
    /* 列解析の単体: 仮想表・AS SELECT・型名の括弧。 */
    {
        db_column cols[DB_MAX_COLS];
        int ncols = -1, wr = -1, virt = -1, trunc = -1;
        CHECK(db_parse_columns(
                  "CREATE VIRTUAL TABLE f USING fts5(x)",
                  cols, DB_MAX_COLS, &ncols, &wr, &virt,
                  &trunc) == DB_OK);
        CHECK(virt == 1 && ncols == 0);
        CHECK(db_parse_columns(
                  "CREATE TABLE t AS SELECT 1", cols,
                  DB_MAX_COLS, &ncols, &wr, &virt,
                  &trunc) == DB_OK);
        CHECK(ncols == 0);
        CHECK(db_parse_columns(
                  "CREATE TABLE t (a VARCHAR(10) NOT NULL, "
                  "b DECIMAL(10,2), c INTEGER PRIMARY KEY "
                  "DESC)",
                  cols, DB_MAX_COLS, &ncols, &wr, &virt,
                  &trunc) == DB_OK);
        CHECK(ncols == 3);
        CHECK(strcmp(cols[0].decl, "VARCHAR(10)") == 0);
        CHECK(cols[0].notnull == 1);
        CHECK(strcmp(cols[1].decl, "DECIMAL(10,2)") == 0);
        CHECK(cols[2].pk == 1);
        CHECK(cols[2].rowid_alias == 0); /* DESC の癖 */
    }
}

int main(void) {
    test_main_fixture();
    test_many_and_overflow();
    test_without_rowid();
    test_generated_and_alter();
    test_utf16_and_empty();
    test_sample();
    test_real_format();
    test_corrupt();
    printf("test_dbcore: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
