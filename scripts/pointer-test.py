#!/usr/bin/env python3
"""pointer test (batch 53, 97/110).

ポインター支援アプリで (1) カーソルサイズ変更が
描画に反映されること (screendump のカーソル周辺の
白画素数が増える)、(2) 滞留クリック有効化後に
カーソルをテストボタン上に静止させるだけで、
物理クリックなしに発火すること (シリアルログと
ゲストのクリック数)、再発火しないこと、
(3) 速度・加速度・滞留・大きさが settings.txt へ
保存され、再起動時に適用されることを確認する。
"""
import importlib.util
import os
import sys
import time
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, HERE)
def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod
ai = _load("appisolation_test", "appisolation-test.py")
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build",
                       "test-disk-pointer.img")
sg.LOG = os.path.join(ROOT, "build", "boot-pointer.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-pointer.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-pointer")
    os.makedirs(shot, exist_ok=True)
    def screendump(name):
        path = os.path.join(shot, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click():
        b.hmp("mouse_button 1"); time.sleep(1.2)
        b.hmp("mouse_button 0"); time.sleep(0.5)
    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)
    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)

def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")

def open_launcher(b):
    for _ in range(3):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8,
                       "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")

def open_app(b):
    open_launcher(b)
    for _ in range(20):
        b.key("down", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Pointer Assist", 20,
               "launcher picks Pointer Assist")
    b.wait_for("pointer: opened", 20, "enter hook")
    b.wait_for("pointer: isolated app started", 30,
               "guest running")

def esc_to_terminal(b):
    for _ in range(3):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    b.key("f1", 1.0)
    out = b.cmd_output("echo ESC_OK", timeout=15)
    if "ESC_OK" in out:
        return
    raise Failure("Esc did not return to the terminal")

def count_white(raw, w, h, x0, y0, x1, y1):
    n = 0
    for y in range(max(0, y0), min(h, y1)):
        base = y * w * 3
        for x in range(max(0, x0), min(w, x1)):
            i = base + x * 3
            if raw[i] > 240 and raw[i + 1] > 240 \
                    and raw[i + 2] > 240:
                n += 1
    return n

def main():
    os.chdir(ROOT)
    sg.make_disk()
    b = sg.Boot()
    try:
        b.wait_for("prismos> ", 60, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 60, "install done")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20, "new PIN")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm PIN")
        b.send("1234")
        b.wait_for("Account set.", 20, "PIN set")
        b.cmd_output("sync")
        print("ok: installed with admin PIN")
    finally:
        b.stop()
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_app(b)
        b.wait_for("pointer: ready speed 100 accel 0 "
                   "dwell 0 cursor 1 admin 1", 30,
                   "ready with defaults, admin")
        time.sleep(1.0)
        # テストボタン中心へカーソルを置く (ゲスト座標
        # (206, 298)、内容原点はカーネルと同じ計算)。
        w, h, raw = b.screendump("pointer-00.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        btn_x = win_x + 206
        btn_y = win_y + 32 + 298
        b.mouse_to(btn_x, btn_y)
        time.sleep(0.5)
        w, h, raw = b.screendump("pointer-01-size1.ppm")
        pos = b.find_cursor(raw, w, h)
        check(pos is not None, "cursor found at size 1")
        cx, cy = pos
        n1 = count_white(raw, w, h, cx - 2, cy - 2,
                         cx + 42, cy + 54)
        print("cursor white px size1:", n1)
        check(40 < n1 < 140,
              "size 1 cursor is the small arrow")
        # カーソルを 3 倍へ (c キー 2 回)。
        b.key("c", 0.8)
        b.wait_for("pointer: saved speed 100 accel 0 "
                   "dwell 0 cursor 2", 20, "cursor 2 saved")
        b.key("c", 0.8)
        b.wait_for("pointer: saved speed 100 accel 0 "
                   "dwell 0 cursor 3", 20, "cursor 3 saved")
        time.sleep(0.8)
        w, h, raw = b.screendump("pointer-02-size3.ppm")
        n3 = count_white(raw, w, h, cx - 2, cy - 2,
                         cx + 42, cy + 54)
        print("cursor white px size3:", n3)
        check(n3 > n1 * 4,
              "cursor size 3 drawn much larger (%d > %d)"
              % (n3, n1))
        # 速度と加速度を変更して保存。
        b.key("shift-equal", 0.8)
        b.wait_for("pointer: saved speed 125 accel 0 "
                   "dwell 0 cursor 3", 20, "speed 125 saved")
        b.key("a", 0.8)
        b.wait_for("pointer: saved speed 125 accel 1 "
                   "dwell 0 cursor 3", 20, "accel on saved")
        # 滞留クリック有効化 (500ms)。カーソルは
        # テストボタン上で静止したまま。物理クリック
        # なしで発火するはず。
        b.key("d", 0.5)
        b.wait_for("pointer: saved speed 125 accel 1 "
                   "dwell 500 cursor 3", 20,
                   "dwell 500 saved")
        b.wait_for("pointer: dwell click", 20,
                   "dwell click fired without a press")
        b.wait_for("pointer: test button count 1", 20,
                   "test button received the dwell click")
        print("ok: dwell click fired on the test button")
        # その場に留まっても再発火しない。
        time.sleep(2.5)
        dwell_n = bytes(b.buf).count(b"pointer: dwell click")
        check(dwell_n == 1,
              "no repeated dwell click while staying (%d)"
              % dwell_n)
        check(b"pointer: test button count 2"
              not in bytes(b.buf),
              "test button clicked exactly once")
        w, h, raw = b.screendump("pointer-03-dwell.ppm")
        esc_to_terminal(b)
        out = b.cmd_output("type settings.txt")
        check("mouse_speed=125" in out,
              "mouse_speed saved to settings.txt")
        check("pointer_accel=on" in out,
              "pointer_accel saved to settings.txt")
        check("pointer_dwell_ms=500" in out,
              "pointer_dwell_ms saved to settings.txt")
        check("cursor_size=3" in out,
              "cursor_size saved to settings.txt")
        b.cmd_output("sync")
    finally:
        b.stop()
    # 再起動: 保存値がデスクトップ開始時に適用される。
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        b.wait_for("pointer: applied speed 125 accel 1 "
                   "dwell 500 cursor 3", 60,
                   "settings applied at desktop start")
        print("ok: pointer settings applied after reboot")
        out = b.cmd_output("echo PERSIST_OK", timeout=20)
        check("PERSIST_OK" in out, "shell alive after reboot")
        print("pointer TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("pointer TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("pointer TEST FAILED:", e)
        sys.exit(1)
