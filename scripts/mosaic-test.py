#!/usr/bin/env python3
"""Mosaic / Blur test (batch 48, 75/110).

Opens the first image, checks mosaic and blur
change pixels inside the region only (outside
count stays 0), saves mosaic.bmp and verifies
it exists and opens in Photos.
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
                       "test-disk-mosaic.img")
sg.LOG = os.path.join(ROOT, "build", "boot-mosaic.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-mosaic.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-mosaic")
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
        open_app(b, 16, 2, "Mosaic / Blur",
                 "mosaic: opened")
        b.wait_for("mosaic: isolated app started", 30,
                   "guest running")
        b.wait_for("mosaic: ready loaded 1", 30,
                   "image auto-opened")
        import re
        def last_state(tag):
            for _ in range(30):
                log = open(os.path.join(
                    ROOT, "build", "boot-mosaic.log"),
                    "rb").read().decode("utf-8", "replace")
                m = re.findall(
                    r"mosaic: " + tag +
                    r" loaded 1 size (\d+)x(\d+) blur (\d+) "
                    r"region (\d+) strength (\d+) "
                    r"changed (\d+) outside (\d+)",
                    log)
                if m:
                    return tuple(int(v) for v in m[-1])
                time.sleep(1.0)
            raise Failure("no state for " + tag)
        w0, h0, blur0, reg0, str0, changed0, out0 = \
            last_state("ready")
        check(blur0 == 0 and changed0 > 0,
              "mosaic changes pixels (%d)" % changed0)
        check(out0 == 0,
              "mosaic leaves outside untouched")
        # Stronger mosaic changes at least as much area
        # is not guaranteed; just check it still applies
        # and outside stays clean.
        for _ in range(4):
            b.key("right", 0.4)
        b.wait_for("strength 12", 30, "strength up")
        _, _, _, _, _, changed8, out8 = last_state("strength")
        check(changed8 > 0 and out8 == 0,
              "strong mosaic ok (%d px)" % changed8)
        # Region cycle.
        b.key("p", 0.6)
        b.wait_for("mosaic: region", 30, "region cycle")
        _, _, _, reg1, _, changed_r, out_r = \
            last_state("region")
        check(reg1 == 1 and out_r == 0,
              "region cycle ok, outside clean")
        # Blur mode.
        b.key("m", 0.8)
        b.wait_for("mosaic: mode", 30, "blur mode")
        _, _, blur1, _, _, changed_b, out_b = \
            last_state("mode")
        check(blur1 == 1 and changed_b > 0 and out_b == 0,
              "blur changes inside only (%d px)" % changed_b)
        time.sleep(1.0)
        w, h, raw = b.screendump("mosaic-01.ppm")
        b.key("s", 1.0)
        b.wait_for("mosaic: saved", 30, "saved")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("mosaic.bmp" in out_ls, "mosaic.bmp exists")
        open_app(b, 1, 0, "Photos",
                 "photos: isolated app started")
        time.sleep(1.5)
        b.key("ret", 1.0)
        found = 0
        for _ in range(12):
            time.sleep(0.8)
            w, h, raw = b.screendump("mosaic-02.ppm")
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
              "mosaic image opens in Photos (%d px)" % found)
        esc_to_terminal(b)
        out = b.cmd_output("echo MOSAIC_DONE")
        check("MOSAIC_DONE" in out, "shell alive")
        print("MOSAIC TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("MOSAIC TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("MOSAIC TEST FAILED:", e)
        sys.exit(1)
