#!/usr/bin/env python3
"""Screenshot Editor test (batch 45, 64/110).

Captures the screen through the delegated syscall (320x200), draws arrow/rectangle/ellipse/line/text/mosaic annotations, saves annotated.bmp, and verifies the red annotations render when opened in the Photos app.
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
                       "test-disk-shotedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-shotedit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-shotedit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-shotedit")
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
        open_app(b, 14, 3, "Screenshot Editor",
                 "shotedit: opened")
        b.wait_for("shotedit: isolated app started", 30,
                   "guest running")
        # Capture the screen (delegated, scaled 320x200).
        b.key("c", 1.5)
        b.wait_for("shotedit: captured shot-src.bmp", 30,
                   "shell captures")
        b.wait_for("shotedit: state loaded 1 size 320x200",
                   30, "capture loaded in guest")
        print("ok: screen captured at 320x200")
        time.sleep(1.0)
        w, h, raw = b.screendump("shotedit-01.ppm")
        # Arrow: Space, move, Space.
        b.key("1", 0.5)
        b.key("spc", 0.5)
        for _ in range(12):
            b.key("right", 0.3)
        for _ in range(6):
            b.key("down", 0.3)
        b.key("spc", 0.8)
        b.wait_for("shotedit: drew", 20, "arrow drawn")
        # Rectangle.
        b.key("2", 0.5)
        b.key("spc", 0.5)
        for _ in range(10):
            b.key("right", 0.3)
        for _ in range(8):
            b.key("down", 0.3)
        b.key("spc", 0.8)
        # Ellipse.
        b.key("3", 0.5)
        b.key("spc", 0.5)
        for _ in range(8):
            b.key("left", 0.3)
        for _ in range(5):
            b.key("up", 0.3)
        b.key("spc", 0.8)
        # Line.
        b.key("4", 0.5)
        b.key("spc", 0.5)
        for _ in range(15):
            b.key("right", 0.3)
        b.key("spc", 0.8)
        # Text annotation.
        b.key("5", 0.5)
        b.key("o", 0.4)
        b.key("k", 0.4)
        b.key("ret", 0.8)
        b.wait_for("shotedit: drew text", 20, "text stamped")
        # Mosaic over a region.
        b.key("6", 0.5)
        b.key("spc", 0.5)
        for _ in range(6):
            b.key("right", 0.3)
        for _ in range(4):
            b.key("down", 0.3)
        b.key("spc", 0.8)
        print("ok: arrow/rect/ellipse/line/text/mosaic drawn")
        # Save and verify the file exists.
        b.key("s", 1.0)
        b.wait_for("shotedit: saved annotated.bmp", 30,
                   "annotated saved")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("annotated.bmp" in out_ls and
              "shot-src.bmp" in out_ls,
              "annotated.bmp and shot-src.bmp exist")
        # Open the result in Photos and look for the red
        # annotations in the rendered pixels.
        open_app(b, 1, 0, "Photos", "photos: isolated app started")
        time.sleep(1.5)
        b.key("ret", 1.0)
        # Order: prism.bmp, shot-src.bmp, annotated.bmp.
        b.key("right", 0.8)
        b.key("right", 0.8)
        time.sleep(1.0)
        w, h, raw = b.screendump("shotedit-02-photos.ppm")
        red = count_red(raw, w, h)
        check(1000 < red < 80000,
              "annotated image opens in Photos with red "
              "annotations (%d red px)" % red)
        esc_to_terminal(b)
        out = b.cmd_output("echo SHOTEDIT_DONE")
        check("SHOTEDIT_DONE" in out, "shell alive at the end")
        print("SHOTEDIT TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("SHOTEDIT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("SHOTEDIT TEST FAILED:", e)
        sys.exit(1)
