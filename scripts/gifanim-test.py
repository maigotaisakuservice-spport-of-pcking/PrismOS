#!/usr/bin/env python3
"""gifanim test (batch 48, 76/110).

Builds 3 frames (first image plus two
variant frames), sets delay, plays, saves
anim.gif, then loads it back and checks
3 frames decode.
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
                       "test-disk-gifanim.img")
sg.LOG = os.path.join(ROOT, "build", "boot-gifanim.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-gifanim.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-gifanim")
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
        open_app(b, 16, 3, "GIF Animator",
                 "gifanim: opened")
        b.wait_for("gifanim: isolated app started", 30,
                   "guest running")
        b.wait_for("gifanim: ready frames 1", 30,
                   "first frame auto-added")
        print("ok: first frame present")
        b.key("v", 0.6)
        b.wait_for("gifanim: variant frames 2", 30,
                   "variant frame 2")
        b.key("v", 0.6)
        b.wait_for("gifanim: variant frames 3", 30,
                   "variant frame 3")
        print("ok: 3 frames built")
        b.key("right", 0.5)
        b.wait_for("delay 60", 30, "delay up")
        b.key("n", 0.5)
        b.wait_for("gifanim: next frames 3 cur 0", 30,
                   "next wraps to first")
        b.key("p", 0.5)
        b.wait_for("gifanim: play", 30, "playing")
        time.sleep(2.5)
        w, h, raw = b.screendump("gifanim-01.ppm")
        b.key("p", 0.5)
        b.key("s", 1.0)
        b.wait_for("gifanim: saved frames 3", 30, "saved")
        print("ok: anim.gif saved")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("anim.gif" in out_ls, "anim.gif exists")
        open_app(b, 16, 3, "GIF Animator",
                 "gifanim: opened")
        # 再開時はセッション再開のため起動ログは出ない。
        time.sleep(2.0)
        b.key("l", 1.0)
        b.wait_for("gifanim: loaded frames 3", 30,
                   "gif loaded back")
        b.wait_for("loaded 3", 30, "3 frames decoded")
        print("ok: saved GIF decodes to 3 frames")
        esc_to_terminal(b)
        out = b.cmd_output("echo GIFANIM_DONE")
        check("GIFANIM_DONE" in out, "shell alive")
        print("GIFANIM TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("GIFANIM TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("GIFANIM TEST FAILED:", e)
        sys.exit(1)
