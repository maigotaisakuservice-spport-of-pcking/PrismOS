#!/usr/bin/env python3
"""Color Vision Simulator test (batch 53, 96/110).

Opens the sample color bands, checks the serial
log conversion values against independently
computed matrix results for protanopia and
deuteranopia, saves BMP/PNG, captures the screen,
and verifies the saved image opens in Photos.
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
                       "test-disk-cvdsim.img")
sg.LOG = os.path.join(ROOT, "build", "boot-cvdsim.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-cvdsim.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-cvdsim")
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
        open_app(b, 19, 5, "Color Vision Simulator",
                 "cvdsim: opened")
        b.wait_for("cvdsim: isolated app started", 30,
                   "guest running")
        # Sample bands, protanopia: red/green/blue probe
        # values computed independently from the matrix.
        b.wait_for(
            "cvdsim: ready type 0 protanopia size 320x200 "
            "changed 48000 red 255 0 0 -> 145 142 0 "
            "green 0 255 0 -> 110 113 62 "
            "blue 0 0 255 -> 0 0 193 "
            "white 255 255 255 -> 255 255 255",
            30, "protanopia sample conversion exact")
        check(True, "protanopia values exact, white unchanged")
        time.sleep(1.0)
        w, h, raw = b.screendump("cvdsim-01.ppm")
        # T twice: protanomaly, then deuteranopia.
        b.key("t", 0.8)
        b.wait_for(
            "cvdsim: type type 1 protanomaly",
            30, "protanomaly selected")
        b.key("t", 0.8)
        b.wait_for(
            "cvdsim: type type 2 deuteranopia size 320x200 "
            "changed 48000 red 255 0 0 -> 159 179 0 "
            "green 0 255 0 -> 96 77 77 "
            "blue 0 0 255 -> 0 0 179",
            30, "deuteranopia conversion exact")
        check(True, "deuteranopia values exact")
        # View toggle (simulated only, then original).
        b.key("v", 0.6)
        b.wait_for("cvdsim: view type 2", 30, "view toggle")
        b.key("v", 0.6)
        b.key("v", 0.6)
        # Save BMP and PNG.
        b.key("s", 1.0)
        b.wait_for("cvdsim: saved type 2", 30, "BMP saved")
        b.key("p", 1.0)
        b.wait_for("cvdsim: saved type 2", 30, "PNG saved")
        # Screen capture through the shotedit delegation.
        b.key("c", 1.0)
        b.wait_for("cvdsim: captured type 2", 30,
                   "screen captured")
        check(True, "capture via delegation ok")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("cvdsim.bmp" in out_ls, "cvdsim.bmp exists")
        check("cvdsim.png" in out_ls, "cvdsim.png exists")
        open_app(b, 1, 0, "Photos",
                 "photos: isolated app started")
        time.sleep(1.5)
        b.key("ret", 1.0)
        found = 0
        for _ in range(12):
            time.sleep(0.8)
            w, h, raw = b.screendump("cvdsim-02.ppm")
            bright = 0
            for yy in range(80, min(h, 650)):
                base = yy * w * 3
                for xx in range(80, min(w, 1150)):
                    j = base + xx * 3
                    if raw[j] + raw[j+1] + raw[j+2] > 330:
                        bright += 1
            found = max(found, bright)
            if bright > 1000:
                break
            b.key("right", 0.8)
        check(found > 1000,
              "saved image opens in Photos (%d px)" % found)
        esc_to_terminal(b)
        out = b.cmd_output("echo CVDSIM_DONE")
        check("CVDSIM_DONE" in out, "shell alive")
        print("CVDSIM TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("CVDSIM TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("CVDSIM TEST FAILED:", e)
        sys.exit(1)
