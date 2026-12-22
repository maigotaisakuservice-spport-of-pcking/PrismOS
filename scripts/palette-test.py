#!/usr/bin/env python3
"""Color Palette test (batch 47, 73/110).

Enters #FF8000 by hex, checks the complement (hue rotated 180) is
#0080FF, adds colors, saves palette.txt, changes
the color, reloads and picks the saved color back,
and copies the color code.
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
                       "test-disk-palette.img")
sg.LOG = os.path.join(ROOT, "build", "boot-palette.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-palette.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-palette")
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
            if raw[i] > 180 and raw[i + 1] < 90 and \
                    raw[i + 2] < 90:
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
        open_app(b, 16, 0, "Color Palette",
                 "palette: opened")
        b.wait_for("palette: isolated app started", 30,
                   "guest running")
        b.wait_for("palette: ready color #0090FF", 30,
                   "default color")
        # Hex entry: FF8000 (orange), complement 0080FF (hue rotated 180).
        b.key("h", 0.6)
        for ch in "FF8000":
            b.key(ch.lower(), 0.4)
        b.key("ret", 0.8)
        b.wait_for("palette: hex color #FF8000", 30,
                   "hex color set")
        b.wait_for("complement #0080FF", 30,
                   "complement computed")
        print("ok: complement of #FF8000 is #0080FF")
        # HSV mode + adjust hue.
        b.key("m", 0.6)
        b.wait_for("palette: mode color #FF8000 hsv 30,255,255",
                   30, "hsv mode")
        b.key("right", 0.6)
        b.wait_for("palette: adjust", 30, "hue adjusted")
        b.key("m", 0.6)
        # Back to exact orange, add two colors, save.
        b.key("h", 0.6)
        for ch in "FF8000":
            b.key(ch.lower(), 0.4)
        b.key("ret", 0.8)
        b.wait_for("palette: hex color #FF8000", 30,
                   "orange again")
        b.key("a", 0.6)
        b.wait_for("palette: added color #FF8000", 30,
                   "added orange")
        b.wait_for("pal 1", 30, "palette has 1")
        b.key("h", 0.6)
        for ch in "0090FF":
            b.key(ch.lower(), 0.4)
        b.key("ret", 0.8)
        b.key("a", 0.6)
        b.wait_for("pal 2", 30, "palette has 2")
        time.sleep(1.0)
        w, h, raw = b.screendump("palette-01.ppm")
        b.key("s", 1.0)
        b.wait_for("palette: saved", 30, "palette saved")
        # Change color, reload, pick first saved color.
        b.key("h", 0.6)
        for ch in "000000":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for("palette: hex color #000000", 30,
                   "black set")
        b.key("o", 1.0)
        b.wait_for("palette: loaded", 30, "palette loaded")
        b.wait_for("pal 2", 30, "two colors loaded")
        b.key("ret", 0.8)
        b.wait_for("palette: picked color #FF8000", 30,
                   "picked saved orange")
        b.key("y", 0.8)
        b.wait_for("palette: copied color #FF8000", 30,
                   "color code copied")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("palette.txt" in out_ls, "palette.txt exists")
        out = b.cmd_output("echo PALETTE_DONE")
        check("PALETTE_DONE" in out, "shell alive")
        print("PALETTE TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PALETTE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("PALETTE TEST FAILED:", e)
        sys.exit(1)
