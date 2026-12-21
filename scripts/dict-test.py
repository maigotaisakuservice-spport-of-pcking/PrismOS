#!/usr/bin/env python3
"""dict test (batch 49)."""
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
                       "test-disk-dict.img")
sg.LOG = os.path.join(ROOT, "build", "boot-dict.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-dict.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-dict")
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
        open_app(b, 17, 2, "Dictionary",
                 "dict: opened")
        b.wait_for("dict: isolated app started", 30,
                   "guest running")
        b.wait_for("dict: ready query - mode 0 "
                   "results 306 first apple", 30,
                   "306 words ready")
        print("ok: dictionary ready")
        for ch in "cat":
            b.key(ch, 0.5)
        b.wait_for("dict: search query cat mode 0",
                   30, "cat search")
        b.wait_for("first cat", 30, "cat first")
        print("ok: cat found")
        b.key("ret", 0.8)
        b.wait_for("dict: recorded", 30, "history recorded")
        b.wait_for("hist 1", 30, "history count")
        b.key("f6", 0.8)
        b.wait_for("dict: fav-on", 30, "favorite on")
        b.wait_for("fav 1", 30, "favorite count")
        print("ok: history and favorite recorded")
        b.key("tab", 0.6)
        b.wait_for("dict: mode query cat mode 1", 30,
                   "english mode")
        b.key("tab", 0.6)
        b.wait_for("dict: mode query cat mode 2", 30,
                   "japanese mode")
        b.wait_for("results 0", 30,
                   "no japanese match for cat")
        print("ok: search target switching")
        time.sleep(1.0)
        w, h, raw = b.screendump("dict-01.ppm")
        esc_to_terminal(b)
        out = b.cmd_output("echo DICT_DONE")
        check("DICT_DONE" in out, "shell alive")
        print("DICT TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("DICT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("DICT TEST FAILED:", e)
        sys.exit(1)
