#!/usr/bin/env python3
"""PrismOS ドラッグ&ドロップ テスト (バッチ4 項目18)。

Files の一覧で:
  - prism.bmp を docs フォルダ行へドラッグして移動
  - doc.txt を trash フォルダ行へドラッグしてゴミ箱へ
をマウスで実行し、シリアルとシェルの ls で確認する。

使い方: python3 scripts/drag-test.py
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

# Guest Files geometry at 1280x800: window content origin
# (140,137), rows start at content y=8+2*20, row height 28.
ROW_Y0 = 137 + 8 + 2 * 20
ROW_H = 28


class DragFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DragFailure(what)
    print("ok:", what)


def root_rows(b):
    out = b.cmd_output("ls")
    rows = []
    for line in out.replace("\r", "").split("\n"):
        line = line.strip()
        if line and all(c.isalnum() or c in "._-/" for c in line):
            rows.append(line)
    files = sorted(r for r in rows if not r.endswith("/"))
    it = iter(files)
    return [r if r.endswith("/") else next(it) for r in rows]


def row_y(idx):
    # カーソルのホットスポットが数 px 下に出るため、
    # 行の上寄りを狙う。
    return ROW_Y0 + idx * ROW_H + 4


def drag(b, src_idx, dst_idx):
    b.mouse_to(500, row_y(src_idx))
    b.hmp("mouse_button 1")
    time.sleep(0.6)
    b.mouse_to(500, row_y(dst_idx))
    time.sleep(0.4)
    b.hmp("mouse_button 0")
    time.sleep(0.6)


def main():
    os.chdir(os.path.join(HERE, ".."))
    # Self-contained: fresh disk, install, admin PIN
    # 1234, reboot, log in. (Previously this relied on
    # the power-menu test disk left by an earlier run.)
    pm.make_disk()
    b = pm.Gui()
    try:
        b.wait_for("prismos> ", 40, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 40, "install done")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20, "new PIN")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm PIN")
        b.send("1234")
        b.wait_for("Account set.", 20, "PIN set")
        b.cmd_output("sync")
    finally:
        b.stop()
    b = pm.Gui()
    try:
        b.wait_for("PrismOS login", 40, "login screen")
        try:
            b.wait_for("PIN: ", 8, "PIN prompt")
        except Exception:
            b.send("")
            b.wait_for("PIN: ", 20, "PIN prompt")
        b.send("1234")
        b.wait_for("Welcome to PrismOS.", 30, "admin login")
        # Work inside a fresh subfolder: the root list
        # has grown past one screen and protected guests
        # cannot be removed to make room.
        for cmd in ("mkdir dragbox", "mkdir dragbox/docs",
                    "mkdir dragbox/trash",
                    "echo pic > dragbox/prism.bmp",
                    "echo hello > dragbox/doc.txt"):
            b.cmd_output(cmd)
        rows = root_rows(b)
        box = rows.index("dragbox/")
        b.key("f2", 1.2)  # Files
        b.wait_for("guisess: session started for "
                   "app-files.elf", 20, "files session")
        for _ in range(box):
            b.key("down", 0.15)
        b.key("ret", 1.0)
        b.wait_for("files: cd dragbox", 20, "enter dragbox")
        # Inside dragbox: parent row, then docs/, trash/
        # and the two files in VFS order. Read the order
        # back from the shell instead of assuming it.
        b.key("f1", 1.0)
        b.cmd_output("cd dragbox")
        inner = root_rows(b)
        b.cmd_output("cd ..")
        # +1 for the parent ("..") row in the guest.
        bmp = inner.index("prism.bmp") + 1
        docs = inner.index("docs/") + 1
        doc = inner.index("doc.txt") + 1
        trash = inner.index("trash/") + 1
        check(max(bmp, docs, doc, trash) < 16,
              "drag targets on screen (rows %d %d %d %d)"
              % (bmp, docs, doc, trash))
        b.key("f2", 1.2)
        drag(b, bmp, docs)
        b.wait_for("drag: moved dragbox/prism.bmp -> "
                   "dragbox/docs/prism.bmp", 20, "drag move")
        check(True, "dragged prism.bmp into docs/")
        drag(b, doc, trash)
        b.wait_for("drag: moved dragbox/doc.txt -> "
                   "dragbox/trash/doc.txt", 20, "drag trash")
        check(True, "dragged doc.txt onto trash/")
        b.key("f1", 1.0)
        b.cmd_output("cd dragbox/docs")
        out = b.cmd_output("ls")
        check("prism.bmp" in out, "docs/ contains prism.bmp")
        b.cmd_output("cd ..")
        b.cmd_output("cd trash")
        out = b.cmd_output("ls")
        check("doc.txt" in out, "trash/ contains doc.txt")
        b.cmd_output("cd ..")
        b.cmd_output("cd ..")
    finally:
        b.stop()
    print("DRAG TEST PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, DragFailure) as e:
        print("DRAG TEST FAILED:", e)
        sys.exit(1)
