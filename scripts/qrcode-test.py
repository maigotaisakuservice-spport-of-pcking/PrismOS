#!/usr/bin/env python3
"""qrcode test (batch 48, 77/110).

Encodes the default URL, cycles EC level,
saves qr.bmp/qr.png, reads qr.bmp back
and checks the decoded text matches.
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
                       "test-disk-qrcode.img")
sg.LOG = os.path.join(ROOT, "build", "boot-qrcode.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-qrcode.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-qrcode")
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

def open_app(b, downs, rights, name, opened):
    open_launcher(b)
    for _ in range(downs):
        b.key("down", 0.5)
    for _ in range(rights):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: " + name, 20,
               "launcher picks " + name)
    b.wait_for(opened, 20, "enter hook")

def esc_to_terminal(b):
    for _ in range(3):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    # Some apps (Photos) keep Esc for their own list;
    # F1 switches straight to the terminal.
    b.key("f1", 1.0)
    out = b.cmd_output("echo ESC_OK", timeout=15)
    if "ESC_OK" in out:
        return
    raise Failure("Esc did not return to the terminal")

def count_red(raw, w, h):
    n = 0
    for yy in range(h):
        base = yy * w * 3
        for xx in range(w):
            i = base + xx * 3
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
        open_app(b, 16, 4, "QR Code",
                 "qrcode: opened")
        b.wait_for("qrcode: isolated app started", 30,
                   "guest running")
        b.wait_for("qrcode: ready ok 1", 30,
                   "default text encoded")
        print("ok: QR encoded")
        b.key("right", 0.6)
        b.wait_for("qrcode: ec ok 1", 30, "EC level cycle")
        b.wait_for("ec Q", 30, "EC level Q")
        time.sleep(1.0)
        w, h, raw = b.screendump("qrcode-01.ppm")
        dark = 0
        for yy in range(80, min(h, 650)):
            base = yy * w * 3
            for xx in range(80, min(w, 700)):
                j = base + xx * 3
                if raw[j] < 40 and raw[j+1] < 40 and \
                        raw[j+2] < 40:
                    dark += 1
        check(dark > 500,
              "QR modules drawn (%d dark px)" % dark)
        b.key("f6", 1.0)
        b.wait_for("qrcode: saved ok 1", 30, "BMP saved")
        b.key("pgdn", 1.0)
        b.wait_for("qrcode: saved ok 1", 30, "PNG saved")
        print("ok: qr.bmp and qr.png saved")
        b.key("pgup", 1.0)
        b.wait_for("qrcode: decoded", 30, "read back")
        b.wait_for("match 1", 30,
                   "decoded text matches input")
        print("ok: generate -> save -> decode roundtrip")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("qr.bmp" in out_ls, "qr.bmp exists")
        check("qr.png" in out_ls, "qr.png exists")
        out = b.cmd_output("echo QRCODE_DONE")
        check("QRCODE_DONE" in out, "shell alive")
        print("QRCODE TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("QRCODE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("QRCODE TEST FAILED:", e)
        sys.exit(1)
