#!/usr/bin/env python3
"""Watermark test (batch 47, 74/110).

Opens the first image, checks the text watermark
changes pixels, opacity 0 changes none, image
mode also composites, saves watermarked.bmp and
verifies it exists and opens in Photos.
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
                       "test-disk-watermark.img")
sg.LOG = os.path.join(ROOT, "build", "boot-watermark.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-watermark.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-watermark")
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
        open_app(b, 16, 1, "Watermark",
                 "watermark: opened")
        b.wait_for("watermark: isolated app started", 30,
                   "guest running")
        b.wait_for("watermark: ready loaded 1", 30,
                   "image auto-opened")
        import re
        def last_state(tag):
            for _ in range(30):
                log = open(os.path.join(
                    ROOT, "build", "boot-watermark.log"),
                    "rb").read().decode("utf-8", "replace")
                m = re.findall(
                    r"watermark: " + tag +
                    r" loaded 1 size (\d+)x(\d+) mode (\d+) "
                    r"opacity (\d+) changed (\d+) mean (\d+)",
                    log)
                if m:
                    return tuple(int(v) for v in m[-1])
                time.sleep(1.0)
            raise Failure("no state for " + tag)
        w0, h0, mode0, op0, changed0, mean0 = \
            last_state("ready")
        check(mode0 == 0 and op0 == 60,
              "text mode at 60%% opacity")
        check(changed0 > 0,
              "text watermark changes pixels (%d)"
              % changed0)
        # Opacity to 0: nothing changes.
        for _ in range(6):
            b.key("left", 0.5)
        b.wait_for("opacity 0 changed 0", 30,
                   "zero opacity")
        print("ok: opacity 0 changes no pixels")
        for _ in range(10):
            b.key("right", 0.4)
        b.wait_for("opacity 100", 30, "full opacity")
        _, _, _, _, changed_full, _ = last_state("opacity")
        check(changed_full >= changed0,
              "full opacity changes at least as much "
              "(%d >= %d)" % (changed_full, changed0))
        # Position, size, text, color cycles.
        b.key("p", 0.5)
        b.key("z", 0.5)
        b.key("e", 0.5)
        b.key("c", 0.5)
        b.wait_for("watermark: color", 30, "color cycle")
        # Image watermark mode.
        b.key("m", 0.8)
        b.wait_for("watermark: mode loaded 1", 30,
                   "image mode")
        _, _, mode1, _, changed_img, _ = last_state("mode")
        check(mode1 == 1 and changed_img > 0,
              "image watermark composites (%d px)"
              % changed_img)
        b.key("m", 0.6)
        time.sleep(1.0)
        w, h, raw = b.screendump("watermark-01.ppm")
        b.key("s", 1.0)
        b.wait_for("watermark: saved", 30, "saved")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("watermarked.bmp" in out_ls,
              "watermarked.bmp exists")
        open_app(b, 1, 0, "Photos",
                 "photos: isolated app started")
        time.sleep(1.5)
        b.key("ret", 1.0)
        found = 0
        for _ in range(12):
            time.sleep(0.8)
            w, h, raw = b.screendump("watermark-02.ppm")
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
              "watermarked image opens in Photos (%d px)"
              % found)
        esc_to_terminal(b)
        out = b.cmd_output("echo WATERMARK_DONE")
        check("WATERMARK_DONE" in out, "shell alive")
        print("WATERMARK TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("WATERMARK TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("WATERMARK TEST FAILED:", e)
        sys.exit(1)
