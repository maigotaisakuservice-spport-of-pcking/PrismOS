#!/usr/bin/env python3
"""worldmap test (batch 51)."""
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
                       "test-disk-worldmap.img")
sg.LOG = os.path.join(ROOT, "build", "boot-worldmap.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-worldmap.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-worldmap")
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
    for _ in range(18):
        b.key("down", 0.5)
    for _ in range(2):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: World Map", 20,
               "launcher picks World Map")
    b.wait_for("worldmap: opened", 20, "enter hook")
    b.wait_for("worldmap: isolated app started", 30,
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
        b.wait_for("worldmap: ready Japan Tokyo lat 35.7 "
                   "lon 139.7 zoom 0", 30, "ready")
        print("ok: Japan selected")
        b.key("tab", 0.8)
        b.wait_for("worldmap: selected China Beijing lat 39.9 "
                   "lon 116.4", 30, "tab next")
        print("ok: Tab moves to next country")
        for ch in "france":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for("worldmap: found France Paris lat 48.8 "
                   "lon 2.3", 30, "france search")
        print("ok: name search finds France")
        b.key("shift-equal", 0.8)
        b.wait_for("worldmap: zoom France Paris", 30, "zoom in")
        b.wait_for("zoom 1", 30, "zoom level 1")
        print("ok: zoom in")
        for ch in "brazil":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for("worldmap: found Brazil Brasilia lat -15.7 "
                   "lon -47.9", 30, "brazil search")
        print("ok: southern hemisphere country")
        for ch in "xx":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for("worldmap: notfound xx", 30, "not found")
        print("ok: unknown country rejected")
        time.sleep(1.0)
        w, h, raw = b.screendump("worldmap-01.ppm")
        esc_to_terminal(b)
        out = b.cmd_output("echo WORLDMAP_DONE")
        check("WORLDMAP_DONE" in out, "shell alive")
        print("WORLDMAP TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("WORLDMAP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("WORLDMAP TEST FAILED:", e)
        sys.exit(1)
