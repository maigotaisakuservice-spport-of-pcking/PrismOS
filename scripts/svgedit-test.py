#!/usr/bin/env python3
"""SVG Editor test (batch 47, 71/110).

Adds/moves/recolors shapes, saves drawing.svg,
deletes a shape, reloads the SVG and checks the
raster checksum returns to the saved value, then
exports PNG/BMP and verifies the BMP opens with
colored pixels in the Photos app.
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
                       "test-disk-svgedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-svgedit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-svgedit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-svgedit")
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
        open_app(b, 15, 4, "SVG Editor", "svgedit: opened")
        b.wait_for("svgedit: isolated app started", 30,
                   "guest running")
        b.wait_for("svgedit: ready shapes 3", 30,
                   "default scene")
        import re
        def last_sum(tag):
            for _ in range(30):
                log = open(os.path.join(
                    ROOT, "build", "boot-svgedit.log"),
                    "rb").read().decode("utf-8", "replace")
                m = re.findall(r"svgedit: " + tag +
                               r" shapes (\d+) sel \d+ "
                               r"sum (-?\d+)", log)
                if m:
                    return int(m[-1][0]), int(m[-1][1])
                time.sleep(1.0)
            raise Failure("no state for " + tag)
        # Add a rectangle, move it, recolor it.
        b.key("a", 0.8)
        b.wait_for("svgedit: added shapes 4", 30, "shape added")
        b.key("right", 0.5)
        b.key("down", 0.5)
        b.key("c", 0.8)
        b.wait_for("svgedit: color shapes 4", 30, "recolored")
        b.key("tab", 0.5)
        b.key("]", 0.5)
        time.sleep(1.0)
        w, h, raw = b.screendump("svgedit-01.ppm")
        b.key("s", 1.0)
        b.wait_for("svgedit: saved svg shapes 4", 30,
                   "svg saved")
        saved_shapes, saved_sum = last_sum("saved svg")
        check(saved_shapes == 4, "saved with 4 shapes")
        # Delete one shape: checksum must change.
        b.key("d", 0.8)
        b.wait_for("svgedit: deleted shapes 3", 30, "deleted")
        _, del_sum = last_sum("deleted")
        check(del_sum != saved_sum,
              "checksum changed after delete")
        # Reload: same shapes and same raster.
        b.key("o", 1.0)
        b.wait_for("svgedit: loaded svg shapes 4", 30,
                   "svg reloaded")
        load_shapes, load_sum = last_sum("loaded svg")
        check(load_shapes == 4 and load_sum == saved_sum,
              "reload restores raster (sum %d == %d)"
              % (load_sum, saved_sum))
        b.key("p", 1.0)
        b.wait_for("svgedit: exported png", 30, "png export")
        b.key("b", 1.0)
        b.wait_for("svgedit: exported bmp", 30, "bmp export")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        for name in ("drawing.svg", "drawing.png",
                     "drawing.bmp"):
            check(name in out_ls, name + " exists")
        open_app(b, 1, 0, "Photos",
                 "photos: isolated app started")
        time.sleep(1.5)
        b.key("ret", 1.0)
        # Step through images until drawing.bmp shows:
        # it is mostly white with strong colors.
        found = 0
        for _ in range(12):
            time.sleep(0.8)
            w, h, raw = b.screendump("svgedit-02-photos.ppm")
            colored = 0
            for yy in range(80, min(h, 650)):
                base = yy * w * 3
                for xx in range(80, min(w, 1150)):
                    j = base + xx * 3
                    if max(raw[j], raw[j+1], raw[j+2]) - \
                            min(raw[j], raw[j+1],
                                raw[j+2]) > 90:
                        colored += 1
            found = max(found, colored)
            if colored > 3000:
                break
            b.key("right", 0.8)
        check(found > 3000,
              "exported BMP opens colored in Photos "
              "(%d px)" % found)
        esc_to_terminal(b)
        out = b.cmd_output("echo SVGEDIT_DONE")
        check("SVGEDIT_DONE" in out, "shell alive at the end")
        print("SVGEDIT TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("SVGEDIT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("SVGEDIT TEST FAILED:", e)
        sys.exit(1)
