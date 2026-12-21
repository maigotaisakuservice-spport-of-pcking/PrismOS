#!/usr/bin/env python3
"""keyremap test (batch 53).

CapsLock -> Left Ctrl を有効化して保存し、アプリを
閉じた後 CapsLock+O が Ctrl+O として効くこと
(表計算が開く)、再起動後も保存が適用されること、
初期化で元に戻ること (CapsLock+O で表計算が開かず
文字が入る) を確認する。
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
                       "test-disk-keyremap.img")
sg.LOG = os.path.join(ROOT, "build", "boot-keyremap.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-keyremap.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-keyremap")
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
    for _ in range(19):
        b.key("down", 0.5)
    for _ in range(4):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Key Remap", 20,
               "launcher picks Key Remap")
    b.wait_for("keyremap: opened", 20, "enter hook")
    b.wait_for("keyremap: isolated app started", 30,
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

def caps_o_opens_sheet(b, what):
    # CapsLock を押しながら O: リマップが効いていれば
    # Ctrl+O として表計算が開く。
    b.key("caps_lock-o", 1.5)
    b.wait_for("sheet: isolated app started", 30, what)
    print("ok:", what)
    b.key("f1", 1.0)
    out = b.cmd_output("echo BACK_OK", timeout=15)
    check("BACK_OK" in out, "back to terminal")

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
        b.wait_for("keyremap: ready count 0 admin 1", 30,
                   "ready, no mapping, admin")
        # プリセット 1: CapsLock -> Left Ctrl。
        b.key("1", 1.0)
        b.wait_for("keyremap: saved count 1", 30,
                   "preset saved")
        b.wait_for("map 3a:1d", 30, "caps to ctrl map")
        time.sleep(1.0)
        w, h, raw = b.screendump("keyremap-01.ppm")
        esc_to_terminal(b)
        caps_o_opens_sheet(
            b, "CapsLock+O acts as Ctrl+O (Sheet opens)")
    finally:
        b.stop()
    # 再起動: 保存された割り当てがデスクトップ起動時に
    # 適用される。
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        b.wait_for("keyremap: applied 3a:1d", 30,
                   "mapping applied at desktop start")
        caps_o_opens_sheet(
            b, "CapsLock+O still Ctrl+O after reboot")
        # 初期化して元に戻す。
        open_app(b)
        b.wait_for("keyremap: ready count 1 admin 1", 30,
                   "ready with saved mapping")
        b.key("0", 1.0)
        b.wait_for("keyremap: saved count 0", 30,
                   "reset saved")
        b.wait_for("map none", 30, "map cleared")
        esc_to_terminal(b)
        sheet_before = bytes(b.buf).count(
            b"sheet: isolated app started")
        b.key("caps_lock-o", 1.5)
        # 初期化後は CapsLock がトグルし、O が文字として
        # シェル行に入るだけ。表計算は開かない。
        b.key("caps_lock", 0.8)
        b.key("backspace", 0.8)
        out = b.cmd_output("echo RESET_OK", timeout=15)
        check("RESET_OK" in out, "shell alive after reset")
        sheet_after = bytes(b.buf).count(
            b"sheet: isolated app started")
        check(sheet_after == sheet_before,
              "CapsLock+O no longer opens Sheet")
        print("keyremap TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("keyremap TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("keyremap TEST FAILED:", e)
        sys.exit(1)
