#!/usr/bin/env python3
"""proglearn test (batch 51)."""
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
                       "test-disk-proglearn.img")
sg.LOG = os.path.join(ROOT, "build", "boot-proglearn.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-proglearn.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-proglearn")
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
    for _ in range(4):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Programming Lessons", 20,
               "launcher picks Programming Lessons")
    b.wait_for("proglearn: opened", 20, "enter hook")
    b.wait_for("proglearn: isolated app started", 30,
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
        b.wait_for("proglearn: ready lesson 1 Hello cleared 0",
                   30, "lesson 1 ready")
        b.key("f6", 1.0)
        b.wait_for("proglearn: run lesson 1 correct output "
                   "hello/ cleared 1", 30, "lesson 1 correct")
        print("ok: lesson 1 run and judged correct")
        b.key("tab", 0.8)
        b.wait_for("proglearn: ready lesson 2 Variables",
                   30, "lesson 2")
        b.key("f6", 1.0)
        b.wait_for("proglearn: run lesson 2 wrong output 7/",
                   30, "starter is wrong")
        print("ok: starter judged wrong")
        # Fix: remove trailing newline, append " + 5".
        b.key("backspace", 0.5)
        for ch in " + 5":
            b.key("spc" if ch == " " else
                  "shift-equal" if ch == "+" else ch, 0.4)
        b.key("f6", 1.0)
        b.wait_for("proglearn: run lesson 2 correct output "
                   "12/ cleared 2", 30, "fixed lesson 2")
        print("ok: edited code judged correct")
        b.key("tab", 0.8)
        b.wait_for("proglearn: ready lesson 3 Arithmetic",
                   30, "lesson 3")
        b.key("tab", 0.8)
        b.wait_for("proglearn: ready lesson 4 Repeat",
                   30, "lesson 4")
        b.key("f6", 1.0)
        b.wait_for("proglearn: run lesson 4 correct output "
                   "1/2/3/ cleared 3", 30, "repeat lesson")
        print("ok: repeat loop output 1 2 3, progress saved")
        time.sleep(1.0)
        w, h, raw = b.screendump("proglearn-01.ppm")
        esc_to_terminal(b)
        out = b.cmd_output("echo PROGLEARN_DONE")
        check("PROGLEARN_DONE" in out, "shell alive")
        print("PROGLEARN TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PROGLEARN TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("PROGLEARN TEST FAILED:", e)
        sys.exit(1)
