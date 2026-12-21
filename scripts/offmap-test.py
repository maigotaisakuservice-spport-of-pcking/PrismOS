#!/usr/bin/env python3
"""Offline Map test (batch 55, 105/110). Bundled simplified outlines and places, zoom, pan, place search and cycling, view reset."""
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
                       "test-disk-offmap.img")
sg.LOG = os.path.join(ROOT, "build", "boot-offmap.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-offmap.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-offmap")
    os.makedirs(shot, exist_ok=True)
    def screendump(name):
        path = os.path.join(shot, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click(btn=1):
        b.hmp("mouse_button %d" % btn); time.sleep(1.2)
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
    for _ in range(8):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Offline Map", 20,
               "launcher picks Offline Map")
    b.wait_for("offmap: opened", 20, "enter hook")
    b.wait_for("offmap: isolated app started", 30,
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

def bright_px(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    bright = 0
    for yy in range(80, min(h, 650)):
        base = yy * w * 3
        for xx in range(80, min(w, 1150)):
            j = base + xx * 3
            if raw[j] + raw[j+1] + raw[j+2] > 330:
                bright += 1
    return bright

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
        b.wait_for(
            "offmap: ready places 10 lines 5 bundled 1 "
            "center 3700,13800 scale 2200 selected Tokyo",
            30, "bundled map ready")
        check(True, "bundled offline map loaded")
        bright = bright_px(b, "offmap-01.ppm")
        check(bright > 1000,
              "map renders (%d px)" % bright)
        # Zoom in twice: 2200 -> 3300 -> 4950.
        b.key("shift-equal", 0.8)
        b.key("shift-equal", 0.8)
        b.wait_for("offmap: zoomed places 10 lines 5 "
                   "bundled 1 center 3700,13800 "
                   "scale 4950 selected Tokyo",
                   20, "zoomed in")
        check(True, "zoom works")
        # Pan east.
        b.key("right", 0.8)
        b.wait_for("offmap: panned", 20, "panned east")
        check(True, "pan works")
        # Search Kyoto: centres on it.
        b.key("s", 0.8)
        b.wait_for("offmap: search mode", 20, "search mode")
        for ch in "kyoto":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for(
            "offmap: searched places 10 lines 5 "
            "bundled 1 center 3501,13577 scale 4950 "
            "selected Kyoto",
            20, "search finds Kyoto")
        check(True, "place search centres the map")
        bright = bright_px(b, "offmap-02.ppm")
        check(bright > 1000,
              "centred map renders (%d px)" % bright)
        # Tab cycles to Osaka.
        b.key("tab", 0.8)
        b.wait_for("center 3469,13550 scale 4950 "
                   "selected Osaka",
                   20, "tab cycles places")
        check(True, "place cycling works")
        # Reset to the whole view.
        b.key("0", 0.8)
        b.wait_for("offmap: reset places 10 lines 5 "
                   "bundled 1 center 3700,13800 "
                   "scale 2200 selected Osaka",
                   20, "view reset")
        check(True, "reset works")
        esc_to_terminal(b)
        out = b.cmd_output("echo OFFMAP_DONE")
        check("OFFMAP_DONE" in out, "shell alive")

        print("OFFMAP TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("OFFMAP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("OFFMAP TEST FAILED:", e)
        sys.exit(1)
