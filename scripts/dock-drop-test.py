#!/usr/bin/env python3
"""PrismOS Dock ドロップ テスト (項目7g)。

Files で BMP をドラッグし、Dock の Photos アイコンへ
落とすと、そのファイルが Photos で開くこと (シリアルに
"drag: opened aaa.bmp") を確認する。BMP は名前順の
先頭付近に来る aaa.bmp へ改名してから掴む (ルートは
内蔵アプリのゲストで約250行あり、prism.bmp の行は
画面外にあってマウスでは掴めない)。
Dock は既定で非表示なので、テスト冒頭で設定 (外観ページ
の 'k') から表示し、settings.txt の dock=show で確認して
から進める。Dock のボタン位置は、設定 (settings.txt の
hidden_apps / dock_size など) と実画面サイズから
desktop.c の dock_layout / dock_gap / dock_btn_w と
同じ式で計算する (横置きタスクバー + 下 Dock 以外は
失敗として報告する)。

ディスクは自前で作ってインストールする (他テストの
残したディスク前提だと、単独実行・CI の分離実行で
ログインできない)。

使い方: python3 scripts/dock-drop-test.py
  (終了コード 0 = 合格。標準ライブラリのみ)
"""

import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


sg = _load("settings_gui_test", "settings-gui-test.py")
pm = _load("power_menu_test", "power-menu-test.py")
dt = _load("drag_test", "drag-test.py")

# desktop.c の DESK_APP_COUNT と、標準アプリ並びでの
# Photos の位置。Dock には表示中の全アプリが並ぶ
# (ボタン幅は画面に収まるよう縮む)。
APP_COUNT = 134
PHOTOS = 6


class DockFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DockFailure(what)
    print("ok:", what)


def install():
    pm.make_disk()
    b = pm.Gui()
    try:
        b.wait_for("prismos> ", 60, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 60, "install done")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20, "new PIN")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm PIN")
        b.send("1234")
        b.wait_for("Account set.", 20, "account set")
        b.cmd_output("sync")
        print("ok: installed with admin PIN")
    finally:
        b.stop()


def main():
    os.chdir(os.path.join(HERE, ".."))
    install()
    b = pm.Gui()
    try:
        b.wait_for("PrismOS login", 60, "login screen")
        try:
            b.wait_for("PIN: ", 8, "PIN prompt")
        except Exception:
            b.send("")
            b.wait_for("PIN: ", 30, "PIN prompt")
        b.send("1234")
        b.wait_for("Welcome to PrismOS.", 60, "admin login")
        # 名前順で先頭付近に来る名前へ改名して掴める
        # 行にする (中身は同じ BMP)。
        b.cmd_output("mv prism.bmp aaa.bmp")

        # Dock は既定で非表示。設定の外観ページ (初回は
        # ページ0) で 'k' を押して表示する。
        b.key("f3", 1.0)  # Settings
        b.key("k", 0.8)   # Dock 表示トグル
        b.key("f1", 1.0)  # Terminal へ戻る

        # 設定を読んで Dock の形状を決める。
        st = {}
        for line in b.cmd_output("cat settings.txt").split("\n"):
            if "=" in line:
                k, v = line.strip().split("=", 1)
                st[k] = v
        def iget(k, d=0):
            try:
                return int(st.get(k, d))
            except ValueError:
                return d
        check(iget("dock_pos") == 0 and iget("taskbar_side") == 0
              and iget("taskbar_top") == 0
              and iget("dock_autohide") == 0,
              "dock layout is the default bottom strip")
        check(st.get("dock") == "show",
              "dock enabled in Settings (dock=show): %r"
              % st.get("dock"))
        # hidden_apps は 64bit 語 x2 ("下位,上位" 形式も
        # あり)。先頭3つは隠せない。
        words = [0, 0]
        for i, part in enumerate(
                st.get("hidden_apps", "0").split(",")[:2]):
            try:
                words[i] = int(part)
            except ValueError:
                words[i] = 0
        def is_hidden(i):
            # 128 件目以降は hidden_apps の範囲外で
            # 隠せない (settings.c の上限)。
            return (3 <= i < 128
                    and (words[i // 64] >> (i % 64)) & 1)
        visible = [i for i in range(APP_COUNT)
                   if not is_hidden(i)]
        count = len(visible)
        vi = visible.index(PHOTOS)
        dock_size = iget("dock_size")
        bw_want = 92 if dock_size else 76
        bh = 40 if dock_size else 32
        strip_h = 56 if dock_size else 44

        w, h, _raw = b.dump()
        # desktop.c dock_gap / dock_btn_w と同じ式。
        if count > 98:
            gap = 0
        elif count > 63:
            gap = 1
        elif count * 24 + (count - 1) * 4 > w - 16:
            gap = 2
        else:
            gap = 4
        fit = (w - 16 - (count - 1) * gap) // count
        bw = bw_want if fit >= bw_want else max(fit, 8)
        total = count * bw + (count - 1) * gap
        start_x = (w - total) // 2
        dock_y = h - 48 - 44
        cx = start_x + vi * (bw + gap) + bw // 2
        cy = dock_y + (strip_h - bh) // 2 + bh // 2
        print("dock: screen %dx%d count=%d photos idx=%d "
              "btn=%dx%d gap=%d center=(%d,%d)"
              % (w, h, count, vi, bw, bh, gap, cx, cy))

        rows = dt.root_rows(b)
        bmp = rows.index("aaa.bmp")
        check(bmp < 14,
              "aaa.bmp row is on screen (row %d)" % bmp)
        # Files の行位置 (desktop.c: ウィンドウは作業領域
        # の 72% 高で中央、text_y = win_y + 32 + 8、行は
        # text_y + 2*CELL_H から FILES_ROW_H=CELL_H+8
        # 間隔。text_scale=1 で CELL_H=20)。x は
        # サイドバー右の files_x (= text_x + 15*CELL_W)
        # より右で掴む。
        check(iget("text_scale", 1) == 1,
              "text_scale is the default 1")
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        row_top = win_y + 32 + 8 + 2 * 20
        row_cy = row_top + bmp * 28 + 14
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        grab_x = win_x + 8 + 15 * 12 + 60
        print("files: aaa.bmp row %d grab=(%d,%d)"
              % (bmp, grab_x, row_cy))
        b.key("f2", 1.2)  # Files
        b.mouse_to(grab_x, row_cy)
        b.hmp("mouse_button 1")
        time.sleep(0.6 * b._scale)
        b.mouse_to(cx, cy)
        b.wait_for("drag: started aaa.bmp", 20,
                   "drag started on aaa.bmp")
        time.sleep(0.4 * b._scale)
        b.hmp("mouse_button 0")
        time.sleep(0.6 * b._scale)
        b.wait_for("drag: opened aaa.bmp", 30,
                   "dock drop opens")
        check(True, "dropped aaa.bmp on the Dock Photos "
                    "icon and it opened in Photos")
    finally:
        b.stop()
    print("DOCK DROP TEST PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, DockFailure,
            dt.DragFailure, pm.PowerMenuTestFailure) as e:
        print("DOCK DROP TEST FAILED:", e)
        sys.exit(1)
