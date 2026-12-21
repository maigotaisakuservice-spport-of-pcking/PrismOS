#!/usr/bin/env python3
"""Gesture Settings test (batch 54, 100/110). Default bindings, action cycling, add DU pattern bound to Files, right-drag trace executes it, plain right click menu, settings.txt persistence."""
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
                       "test-disk-gesture.img")
sg.LOG = os.path.join(ROOT, "build", "boot-gesture.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-gesture.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-gesture")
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
    for _ in range(3):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Gesture Settings", 20,
               "launcher picks Gesture Settings")
    b.wait_for("gesture: opened", 20, "enter hook")
    b.wait_for("gesture: isolated app started", 30,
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
            "gesture: ready binds 5 admin 1 table "
            "U=1,D=2,L=3,R=5,UD=4 selected U action 1",
            30, "default bindings ready")
        check(True, "default gesture bindings loaded")
        bright = bright_px(b, "gesture-01.ppm")
        check(bright > 1000,
              "gesture screen renders (%d px)" % bright)
        # Cycle the U action and back.
        b.key("right", 0.8)
        b.wait_for(
            "gesture: action-changed binds 5 admin 1 "
            "table U=2,D=2,L=3,R=5,UD=4",
            20, "action cycled")
        b.key("left", 0.8)
        b.wait_for("table U=1,D=2,L=3,R=5,UD=4",
                   20, "action cycled back")
        check(True, "action cycling saves")
        # Add pattern DU, set its action to Files (3).
        b.key("a", 0.8)
        b.wait_for("gesture: pattern-input", 20,
                   "pattern input")
        b.key("down", 0.5)
        b.key("up", 0.5)
        b.key("ret", 0.8)
        b.wait_for(
            "gesture: added binds 6 admin 1 table "
            "U=1,D=2,L=3,R=5,UD=4,DU=1 selected DU "
            "action 1",
            20, "DU pattern added")
        b.key("right", 0.8)
        b.key("right", 0.8)
        b.wait_for("DU=3 selected DU action 3", 20,
                   "DU action set to Files")
        check(True, "new pattern bound to Files")
        esc_to_terminal(b)
        # Trace DU with the right button held: the
        # gesture must execute (Files opens).
        b.mouse_to(640, 400)
        b.hmp("mouse_button 2")
        time.sleep(0.6)
        b.mouse_move(0, 40)
        b.mouse_move(0, 40)
        b.mouse_move(0, -60)
        b.mouse_move(0, -60)
        b.hmp("mouse_button 0")
        b.wait_for("gesture: pattern DU action 3", 20,
                   "DU gesture executed")
        check(True, "right-drag gesture recognized and run")
        time.sleep(1.0)
        # Plain right click still opens the menu.
        b.key("f1", 1.0)
        time.sleep(0.5)
        b.mouse_to(1100, 200)
        b.hmp("mouse_button 2")
        time.sleep(0.6)
        b.hmp("mouse_button 0")
        b.wait_for("menu: desktop", 20,
                   "plain right click menu")
        check(True, "plain right click menu still works")
        b.hmp("mouse_button 2")
        time.sleep(0.6)
        b.hmp("mouse_button 0")
        time.sleep(0.8)
        # Settings file carries the binding.
        out = b.cmd_output("cat settings.txt")
        check("gesture=U=1,D=2,L=3,R=5,UD=4,DU=3" in out,
              "gesture table saved in settings.txt")
        out = b.cmd_output("echo GESTURE_DONE")
        check("GESTURE_DONE" in out, "shell alive")

        print("GESTURE TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("GESTURE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("GESTURE TEST FAILED:", e)
        sys.exit(1)
