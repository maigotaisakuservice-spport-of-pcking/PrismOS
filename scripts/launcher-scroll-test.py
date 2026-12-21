#!/usr/bin/env python3
"""PrismOS ランチャーのスクロール テスト。

ランチャーの全行 (138 項目 / 23 行) は既定の 1280x800
でも画面に収まらないため、パネルが頭打ちになって
スクロールするはず。1280x600 ではさらに表示行数が
減る。その状態で次を確認する:

  * スクロールバーが表示され、つまみ位置が現在位置を示す
  * PgDn / PgUp で選択と表示範囲が追随する
  * スクロールバーのつまみドラッグとトラッククリック
    (ページ送り) でスクロールできる
  * スクロールしないと見えない下の行のアプリを
    クリックで起動できる
  * 既定の 1280x800 では 6 行表示で PgDn スクロール後
    にアプリをクリック起動できる

ホイールは HMP から注入できないため、パケット解析は
ホストテスト (test_mouse) で、ドライバのホイール検出は
起動ログで確認する。

使い方: python3 scripts/launcher-scroll-test.py
  (終了コード 0 = 合格。標準ライブラリのみ)
"""

import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


pm = _load("power_menu_test", "power-menu-test.py")
# pm が内部で読み込んだ settings-gui-test の実体を使う
# (別に読み込むと DISK 等の差し替えが効かない)。
sg = pm.sg

DISK = os.path.join(ROOT, "build", "test-disk-launcher.img")
pm.DISK = DISK
pm.SHOT = os.path.join(ROOT, "build", "launcher-scroll-test.ppm")
sg.DISK = DISK
sg.LOG = os.path.join(ROOT, "build", "boot-launcher-scroll.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-launcher.sock")
sg.DEBUG_LOG = os.path.join(ROOT, "build",
                            "qemu-debug-launcher.log")


class ScrollFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise ScrollFailure(what)
    print("ok:", what)


def px(raw, w, x, y):
    o = (y * w + x) * 3
    return raw[o], raw[o + 1], raw[o + 2]


def open_launcher_at(b, x, y):
    for _ in range(3):
        b.mouse_to(x, y)
        b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8, "launcher opens")
            time.sleep(0.8)
            return
        except sg.SettingsGuiTestFailure:
            continue
    raise ScrollFailure("launcher did not open")


def main():
    os.chdir(ROOT)
    pm.make_disk()
    b = pm.Gui()
    try:
        b.wait_for("prismos> ", 60, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 60, "install")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20, "new PIN prompt")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm prompt")
        b.send("1234")
        b.wait_for("Account set.", 20, "account set")
        b.cmd_output("sync")
    finally:
        b.stop()

    b = pm.Gui()
    try:
        b.wait_for("PrismOS login", 40, "login screen")
        b.wait_for("PIN: ", 20, "PIN prompt")
        b.send("1234")
        b.wait_for("Welcome to PrismOS.", 30, "admin login")
        b.wait_for("desktop: ready", 20, "desktop ready")
        time.sleep(1.5)
        check(b"wheel enabled" in b.buf,
              "PS/2 wheel mouse detected at boot")

        # まず既定の 1280x800: 全 8 行のうち 6 行表示。
        # PgDn で選択が項目 36 へ進み先頭行が 1 へ
        # スクロールする。その状態で Audit Log Viewer
        # (項目 26、col 2 row 4) のタイル中心は
        # (559, 444) になり、クリックで起動できる。
        b.open_launcher()
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 1", 20,
                   "pgdn scroll at 1280x800")
        b.mouse_to(559, 444)
        b.mouse_click()
        b.wait_for("launcher: Audit Log Viewer", 20,
                   "app launch after scroll at 1280x800")
        check(True, "launcher scrolls at 1280x800")

        # 縦 600px では 16 行が収まらず 4 行表示になる。
        b.key("f1", 1.0)
        b.send("res 1280 600")
        b.wait_for("res: 1280x600", 20, "resolution change")
        time.sleep(1.0)
        open_launcher_at(b, 550, 576)
        check(True, "launcher opened at 1280x600")

        # スクロールバー: つまみ (上端) とトラック (下部) と
        # パネル地の色が互いに違うこと。
        w, h, raw = b.dump()
        check((w, h) == (1280, 600), "framebuffer is 1280x600")
        thumb = px(raw, w, 1134, 120)
        track = px(raw, w, 1134, 460)
        panel = px(raw, w, 145, 56)
        check(thumb != track and thumb != panel,
              "scrollbar thumb visible at top: %r vs %r/%r"
              % (thumb, track, panel))

        # PgDn 6 回で最下段 (先頭行 19) までスクロール。
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 1", 20, "pgdn scroll 1")
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 5", 20, "pgdn scroll 5")
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 9", 20, "pgdn scroll 9")
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 13", 20, "pgdn scroll 13")
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 17", 20, "pgdn scroll 17")
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 19", 20, "pgdn scroll 19")
        check(True, "PgDn scrolls the launcher")
        w, h, raw = b.dump()
        check(px(raw, w, 1134, 120) == track and
              px(raw, w, 1134, 460) == thumb,
              "scrollbar thumb moved to the bottom")

        # PgUp 6 回で先頭へ戻る (途中は先頭行 18, 14, 10, 6, 2)。
        b.key("pgup", 0.8)
        b.wait_for("launcher: scroll row 18", 20, "pgup scroll 18")
        b.key("pgup", 0.8)
        b.wait_for("launcher: scroll row 14", 20, "pgup scroll 14")
        b.key("pgup", 0.8)
        b.wait_for("launcher: scroll row 10", 20, "pgup scroll 10")
        b.key("pgup", 0.8)
        b.wait_for("launcher: scroll row 6", 20, "pgup scroll 6")
        b.key("pgup", 0.8)
        b.wait_for("launcher: scroll row 2", 20, "pgup scroll 2")
        b.key("pgup", 0.8)
        b.wait_for("launcher: scroll row 0", 20, "pgup scroll 0")
        check(True, "PgUp scrolls back to the top")

        # つまみドラッグで最下段へ。
        b.mouse_to(1134, 150)
        b.hmp("mouse_button 1")
        time.sleep(0.6)
        b.mouse_move(0, 120)
        b.mouse_move(0, 120)
        b.mouse_move(0, 60)
        b.wait_for("launcher: scroll row 19", 20, "drag scroll")
        b.hmp("mouse_button 0")
        time.sleep(0.6)
        check(True, "scrollbar thumb drag scrolls")

        # トラッククリック (つまみより上) でページ送りして
        # 戻る (表示 4 行ぶんずつ: 17 -> 13 -> 9 -> 5 -> 1 -> 0)。
        b.mouse_to(1134, 120)
        b.mouse_click()
        b.wait_for("launcher: scroll row 15", 20, "track page up")
        b.mouse_click()
        b.wait_for("launcher: scroll row 11", 20, "track page up 2")
        b.mouse_click()
        b.wait_for("launcher: scroll row 7", 20, "track page up 3")
        b.mouse_click()
        b.wait_for("launcher: scroll row 3", 20, "track page up 4")
        b.mouse_click()
        b.wait_for("launcher: scroll row 0", 20, "track page up 5")
        check(True, "scrollbar track click pages up")

        # 下の行 (Backup、項目 32) をクリック起動。
        # 先頭行 5 では row 5 が表示先頭行になり、タイル
        # 中心は (559, 150)。
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 1", 20, "pgdn again 1")
        b.key("pgdn", 0.8)
        b.wait_for("launcher: scroll row 5", 20, "pgdn again 5")
        b.mouse_to(559, 150)
        b.mouse_click()
        b.wait_for("launcher: Backup", 20,
                   "below-fold app launch")
        check(True, "below-fold app launched by click")
    finally:
        b.stop()
    print("LAUNCHER SCROLL TEST PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, ScrollFailure) as e:
        print("LAUNCHER SCROLL TEST FAILED:", e)
        sys.exit(1)
