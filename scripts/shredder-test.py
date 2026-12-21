#!/usr/bin/env python3
"""File Shredder test (110-app program batch 36):
the isolated File Shredder guest lists deletable
user files (protected and built-in files excluded
with only a count shown), overwrites the selected
file several times with sync after each pass, and
deletes it after confirmation. The guarantee scope
(file area only; restore-point copies and media
remapping are not erased) is stated on screen.
No default shortcut key, so the app is opened from
the launcher (Down x9, Right x5).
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
                       "test-disk-shredder.img")
sg.LOG = os.path.join(ROOT, "build", "boot-shredder.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-shredder.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-shredder")


class ShredderFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise ShredderFailure(what)
    print("ok:", what)


def attach_mouse(b):
    os.makedirs(SHOT_DIR, exist_ok=True)

    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)

    def mouse_click():
        b.hmp("mouse_button 1")
        time.sleep(1.2)
        b.hmp("mouse_button 0")
        time.sleep(0.5)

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


def open_shredder(b):
    for _ in range(3):
        b.mouse_to(550, 776)
        b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8,
                       "launcher opens")
            break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise ShredderFailure("launcher did not open")
    for _ in range(9):
        b.key("down", 0.6)
    for _ in range(5):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: File Shredder", 20,
               "launcher picks File Shredder")
    b.wait_for("shredder: opened", 20, "enter hook")


def ls_names(b):
    out = b.cmd_output("ls")
    names = []
    for line in out.replace("\r", "").split("\n"):
        name = line.strip()
        if name and not name.startswith("prismos>"):
            names.append(name)
    return names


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
        b.cmd_output("echo top-secret-data > secret.txt")
        before = ls_names(b)
        check("secret.txt" in before,
              "secret.txt exists before shredding")
        open_shredder(b)
        b.wait_for("guisess: session started for "
                   "app-shredder.elf", 30,
                   "shredder session started")
        b.wait_for("shredder: isolated app started", 30,
                   "shredder guest running")
        b.wait_for("shredder: rows=", 20,
                   "list logged")
        time.sleep(1.0)
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("excluded=" in seg and
              "excluded=0" not in seg.split("rows=")[-1],
              "protected/built-in excluded count shown")
        w, h, raw = b.screendump("shredder-01.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "file shredder renders (%d bright px)"
              % bright)
        time.sleep(1.0)
        # Shred the first listed file with confirmation.
        # The list contains only deletable user files, so
        # whichever row is first, exactly one file must
        # disappear and protected files must survive.
        shredded = False
        for _ in range(6):
            b.key("s", 1.0)
            time.sleep(0.5)
            b.key("y", 2.0)
            time.sleep(1.0)
            b._pump()
            seg = b.buf.decode("utf-8", "replace")
            if "shredder: shredded " in seg:
                shredded = True
                break
            b.key("down", 0.8)
        check(shredded, "a file was shredded")
        b.screendump("shredder-02-shredded.ppm")
        b.key("esc", 1.0)
        after = ls_names(b)
        gone = [n for n in before if n not in after]
        check(len(gone) == 1,
              "exactly one file gone: %r" % gone)
        check("settings.txt" in after,
              "protected settings.txt survives")
        out = b.cmd_output("echo SHREDDER_ALIVE")
        check("SHREDDER_ALIVE" in out,
              "shell alive at the end")
        print("SHREDDER TEST PASSED")
        return 0
    except (ShredderFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("SHREDDER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure,
            ShredderFailure) as e:
        print("SHREDDER TEST FAILED:", e)
        sys.exit(1)
