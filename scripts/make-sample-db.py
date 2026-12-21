#!/usr/bin/env python3
"""サンプルデータベースと単体テスト用フィクスチャの生成。

ホストの sqlite3 モジュールで本物の SQLite ファイルを
作り、C のバイト列として書き出す:

  shell/sample_db.h   組み込みファイル sample.db
                      (データベースブラウザーの試用用)
  tests/db_fixture.h  tests/test_dbcore.c 用の検証
                      フィクスチャ (型の多様性、複数
                      ページ、オーバーフロー、
                      WITHOUT ROWID、生成列、UTF-16、
                      空のデータベース)

生成物はリポジトリに置き、ビルドでは再生成しない
(形式の検証は固定バイト列に対して行う)。
"""
import os
import sqlite3
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                    "..")


def build(path, setup):
    if os.path.exists(path):
        os.remove(path)
    conn = sqlite3.connect(path, isolation_level=None)
    try:
        setup(conn)
        conn.commit()
    finally:
        conn.close()
    with open(path, "rb") as f:
        return f.read()


def setup_sample(conn):
    conn.execute("PRAGMA page_size=512")
    conn.execute(
        "CREATE TABLE users ("
        "id INTEGER PRIMARY KEY, name TEXT NOT NULL, "
        "age INTEGER, score REAL, note TEXT, data BLOB)")
    users = [
        (1, "佐藤花", 34, 3.14, "最初の利用者", b"\x01\x02\x03"),
        (2, "鈴木一郎", 28, 1.5, None, None),
        (3, "高橋美咲", None, -0.25, "年齢は未登録", b""),
        (4, "田中健", 41, 100.0, "長いメモ: " + "あ" * 400,
         bytes(range(32))),
        (5, "伊藤葵", 19, 0.0, "", None),
        (6, "渡辺翔", 52, 2.5, "管理者", b"\xff\x00\xfe"),
    ]
    conn.executemany("INSERT INTO users VALUES (?,?,?,?,?,?)",
                     users)
    conn.execute("CREATE INDEX idx_users_name ON users(name)")
    conn.execute(
        "CREATE TABLE items ("
        "code TEXT, title TEXT, price INTEGER, "
        "PRIMARY KEY (code)) WITHOUT ROWID")
    conn.executemany(
        "INSERT INTO items VALUES (?,?,?)",
        [("A-001", "りんご", 150), ("A-002", "みかん", 80),
         ("B-010", "ノート", 320), ("B-011", "鉛筆", 60)])
    conn.execute(
        "CREATE TABLE notes ("
        "id INTEGER PRIMARY KEY, body TEXT)")
    conn.executemany(
        "INSERT INTO notes VALUES (?,?)",
        [(i, "メモ %d 番目の本文です" % i)
         for i in range(1, 61)])
    conn.execute(
        "CREATE VIEW user_names AS "
        "SELECT id, name FROM users")
    conn.execute("PRAGMA user_version=3")
    conn.execute("VACUUM")


def setup_fixture(conn):
    conn.execute("PRAGMA page_size=512")
    conn.execute(
        "CREATE TABLE t_types ("
        "id INTEGER PRIMARY KEY, i INTEGER, r REAL, "
        "t TEXT, b BLOB, n TEXT)")
    rows = [
        (1, 0, 0.0, "", b"", None),
        (2, 1, 1.5, "hello", b"\x00\xff", "x"),
        (3, -1, 3.14, "こんにちは世界", b"\x01\x02", None),
        (4, 9223372036854775807, 1e300, "big",
         bytes(range(64)), "y"),
        (5, -9223372036854775808, 1e-300, "small", None,
         None),
        (6, 1234567890123, -0.25, "quote'and\"d", b"blob",
         "z"),
        (7, None, None, None, None, None),
        (8, 42, float("inf"), "inf row", b"", "w"),
    ]
    conn.executemany(
        "INSERT INTO t_types VALUES (?,?,?,?,?,?)", rows)
    conn.execute(
        "CREATE TABLE t_many ("
        "id INTEGER PRIMARY KEY, v TEXT)")
    conn.executemany(
        "INSERT INTO t_many VALUES (?,?)",
        [(i, "value-%04d" % i) for i in range(1, 301)])
    conn.execute(
        "CREATE TABLE t_overflow ("
        "id INTEGER PRIMARY KEY, body TEXT, tail TEXT)")
    conn.execute(
        "INSERT INTO t_overflow VALUES (1, ?, 'TAIL')",
        ("0123456789" * 500,))
    conn.execute(
        "INSERT INTO t_overflow VALUES (2, 'short', 'end')")
    conn.execute(
        "CREATE TABLE t_wr ("
        "a TEXT, b INTEGER, c TEXT, "
        "PRIMARY KEY (b, a)) WITHOUT ROWID")
    conn.executemany(
        "INSERT INTO t_wr VALUES (?,?,?)",
        [("x", 2, "hello"), ("y", 1, "world"),
         ("z", 3, "long:" + "w" * 2000)])
    conn.execute(
        "CREATE TABLE t_gen ("
        "id INTEGER PRIMARY KEY, x INTEGER, "
        "y INTEGER GENERATED ALWAYS AS (x * 2) VIRTUAL, "
        "z INTEGER GENERATED ALWAYS AS (x + 1) STORED)")
    conn.executemany("INSERT INTO t_gen (id, x) VALUES (?,?)",
                     [(1, 10), (2, 20)])
    conn.execute(
        "CREATE TABLE t_alter (id INTEGER PRIMARY KEY, "
        "a TEXT)")
    conn.execute("INSERT INTO t_alter VALUES (1, 'one')")
    conn.execute(
        "ALTER TABLE t_alter ADD COLUMN extra TEXT "
        "DEFAULT 'dflt'")
    conn.execute(
        "INSERT INTO t_alter VALUES (2, 'two', 'given')")
    conn.execute(
        'CREATE TABLE "odd name" ('
        '"select" TEXT, [a b] INTEGER)')
    conn.execute(
        'INSERT INTO "odd name" VALUES (?, ?)', ("q", 7))
    conn.execute(
        "CREATE INDEX idx_types_t ON t_types(t)")
    conn.execute(
        "CREATE VIEW v_types AS SELECT id, t FROM t_types")
    conn.execute(
        "CREATE TRIGGER trg AFTER INSERT ON t_many "
        "BEGIN SELECT 1; END")
    conn.execute("PRAGMA user_version=7")
    conn.execute("VACUUM")


def setup_utf16(conn):
    conn.execute("PRAGMA encoding='UTF-16le'")
    conn.execute("PRAGMA page_size=512")
    conn.execute(
        "CREATE TABLE t (id INTEGER PRIMARY KEY, "
        "name TEXT)")
    conn.executemany("INSERT INTO t VALUES (?,?)",
                     [(1, "こんにちは"), (2, "世界")])
    conn.execute("VACUUM")


def setup_empty(conn):
    conn.execute("PRAGMA page_size=512")
    conn.execute("CREATE TABLE t (a INTEGER)")
    conn.execute("DROP TABLE t")
    conn.execute("VACUUM")


def emit_header(path, guard, arrays):
    lines = [
        "/* Generated by scripts/make-sample-db.py. "
        "Do not edit by hand; regenerate. */",
        "#ifndef %s" % guard,
        "#define %s" % guard,
        "",
        "#include <stddef.h>",
        "",
    ]
    for name, data in arrays:
        lines.append("static const unsigned char %s[] = {"
                     % name)
        for i in range(0, len(data), 12):
            chunk = data[i:i + 12]
            lines.append(
                "    " + " ".join("0x%02x," % b
                                  for b in chunk))
        lines.append("};")
        lines.append(
            "static const size_t %s_len = sizeof(%s);"
            % (name, name))
        lines.append("")
    lines.append("#endif /* %s */" % guard)
    lines.append("")
    with open(path, "w") as f:
        f.write("\n".join(lines))
    print("wrote %s (%s)" % (path, ", ".join(
        "%s=%dB" % (n, len(d)) for n, d in arrays)))


def main():
    tmp = tempfile.mkdtemp(prefix="prism-db-")
    sample = build(os.path.join(tmp, "sample.db"),
                   setup_sample)
    emit_header(os.path.join(ROOT, "shell", "sample_db.h"),
                "PRISM_SAMPLE_DB_H",
                [("prism_sample_db", sample)])
    fixture = build(os.path.join(tmp, "fixture.db"),
                    setup_fixture)
    utf16 = build(os.path.join(tmp, "utf16.db"), setup_utf16)
    empty = build(os.path.join(tmp, "empty.db"), setup_empty)
    emit_header(os.path.join(ROOT, "tests", "db_fixture.h"),
                "PRISM_DB_FIXTURE_H",
                [("db_fixture_main", fixture),
                 ("db_fixture_utf16", utf16),
                 ("db_fixture_empty", empty)])


if __name__ == "__main__":
    main()
