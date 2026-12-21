#!/usr/bin/env python3
"""Duplicate Finder test (110-app program batch 35):
the isolated Duplicate Finder guest groups files
with equal size and content hash, shows wasted
space, and deletes a copy after confirmation.
Protected files are excluded. No default shortcut
key, so the app is opened from the launcher
(Down x9, Right x4).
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
                       "test-disk-dupfinder.img")
sg.LOG = os.path.join(ROOT, "build", "boot-dupfinder.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-dupfinder.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-dupfinder")


class DupFinderFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DupFinderFailure(what)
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


def open_dupfinder(b):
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
        raise DupFinderFailure("launcher did not open")
    for _ in range(9):
        b.key("down", 0.6)
    b.key("right", 0.7)
    b.key("right", 0.7)
    b.key("right", 0.7)
    b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Duplicate Finder", 20,
               "launcher picks Duplicate Finder")
    b.wait_for("dupfinder: opened", 20, "enter hook")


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
        b.cmd_output("echo same-content-here > dup-a.txt")
        b.cmd_output("echo same-content-here > dup-b.txt")
        b.cmd_output("echo different-content! > dup-c.txt")
        open_dupfinder(b)
        b.wait_for("guisess: session started for "
                   "app-dupfinder.elf", 30,
                   "dupfinder session started")
        b.wait_for("dupfinder: isolated app started", 30,
                   "dupfinder guest running")
        b.wait_for("dupfinder: scanned=", 20,
                   "scan logged")
        time.sleep(1.0)
        seg = b.buf.decode("utf-8", "replace")
        check("groups=" in seg and "waste=" in seg,
              "groups and waste logged")
        w, h, raw = b.screendump("dupfinder-01.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "duplicate finder renders (%d bright px)"
              % bright)
        time.sleep(2.0)
        # Move to the first file row of the first group
        # and delete it with confirmation. Groups are
        # sorted by size descending, so the dup-a/dup-b
        # group (18 bytes) may not be first; instead
        # walk rows until a delete succeeds and then
        # verify one of the dup files is gone.
        deleted = False
        for _ in range(12):
            b.key("down", 1.0)
            b.key("d", 1.0)
            time.sleep(0.5)
            b.key("y", 1.5)
            time.sleep(0.5)
            b._pump()
            seg = b.buf.decode("utf-8", "replace")
            if "dupfinder: deleted dup-" in seg:
                deleted = True
                break
        check(deleted, "a duplicate copy was deleted")
        b.screendump("dupfinder-02-deleted.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("ls")
        check(("dup-a.txt" in out) != ("dup-b.txt" in out),
              "exactly one copy remains: %r" % out[:200])
        out = b.cmd_output("echo DUPFINDER_ALIVE")
        check("DUPFINDER_ALIVE" in out,
              "shell alive at the end")
        print("DUPFINDER TEST PASSED")
        return 0
    except (DupFinderFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("DUPFINDER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure,
            DupFinderFailure) as e:
        print("DUPFINDER TEST FAILED:", e)
        sys.exit(1)
