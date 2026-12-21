#!/usr/bin/env python3
"""model3d test (batch 49)."""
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
                       "test-disk-model3d.img")
sg.LOG = os.path.join(ROOT, "build", "boot-model3d.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-model3d.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-model3d")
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
        open_app(b, 17, 0, "3D Modeler",
                 "model3d: opened")
        b.wait_for("model3d: isolated app started", 30,
                   "guest running")
        import re
        b.wait_for("model3d: ready objects 1 verts 8 "
                   "faces 12", 30, "cube scene ready")
        print("ok: cube scene")
        b.key("2", 0.8)
        b.wait_for("model3d: added objects 2 verts 42 "
                   "faces 76", 30, "sphere added")
        print("ok: sphere added")
        b.key("right", 0.6)
        b.wait_for("model3d: move objects 2", 30, "moved")
        b.key("r", 0.6)
        b.wait_for("model3d: rotate objects 2", 30, "rotated")
        b.key("w", 0.6)
        b.wait_for("model3d: wire objects 2", 30, "wireframe")
        b.key("w", 0.6)
        time.sleep(1.0)
        w, h, raw = b.screendump("model3d-01.ppm")
        b.key("f6", 1.0)
        b.wait_for("model3d: saved objects 2 verts 42 "
                   "faces 76", 30, "OBJ saved")
        time.sleep(2.0)
        m = re.findall(rb"model3d: saved .*checksum (\d+)",
                       bytes(b.buf))
        check(m, "saved checksum logged")
        saved_sum = m[-1]
        print("ok: OBJ saved, checksum", saved_sum)
        b.key("d", 0.6)
        b.wait_for("model3d: deleted objects 1", 30,
                   "one deleted")
        b.key("d", 0.6)
        b.wait_for("model3d: deleted objects 0", 30,
                   "scene empty")
        b.key("o", 1.0)
        b.wait_for("model3d: loaded objects 1 verts 42 "
                   "faces 76", 30, "OBJ loaded")
        time.sleep(2.0)
        m = re.findall(rb"model3d: loaded .*checksum (\d+)",
                       bytes(b.buf))
        check(m and m[-1] == saved_sum,
              "loaded checksum matches saved: %r vs %r"
              % (m[-1:] , saved_sum))
        print("ok: OBJ round trip checksum matches")
        esc_to_terminal(b)
        out = b.cmd_output("echo MODEL3D_DONE")
        check("MODEL3D_DONE" in out, "shell alive")
        print("MODEL3D TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("MODEL3D TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("MODEL3D TEST FAILED:", e)
        sys.exit(1)
