#!/usr/bin/env python3
"""Uninstaller test (110-app program batch 32):
the isolated Uninstaller guest lists Store-installed
apps first and built-in apps after. A seeded Store
record plus payload file (the signed install path
itself is covered by store-test) is really removed
through the GUI: record and file both gone. A
record pointing at a protected file is refused and
the protected file survives. A built-in app cannot
be removed and is not hidden either. No default
shortcut key, so the app is opened from the
launcher (tile 56: Down x9, Right x1).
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
                       "test-disk-uninstaller.img")
sg.LOG = os.path.join(ROOT, "build", "boot-uninstaller.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-uninstaller.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-uninstaller")


class UninstallerFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise UninstallerFailure(what)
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


def open_uninstaller(b):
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
        raise UninstallerFailure("launcher did not open")
    for _ in range(9):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Uninstaller", 20,
               "launcher picks Uninstaller")
    b.wait_for("uninstaller: opened", 20, "enter hook")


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
        # Seed one removable Store app and one record
        # pointing at a protected file.
        b.cmd_output("echo PAYLOADBYTES > demoapp.elf")
        b.cmd_output(
            "echo demoapp 1.0 demoapp.elf > "
            "store-installed.txt")
        out = b.cmd_output("cat store-installed.txt")
        check("demoapp" in out,
              "seeded record: %r" % out[:160])
        open_uninstaller(b)
        b.wait_for("guisess: session started for "
                   "app-uninstaller.elf", 30,
                   "uninstaller session started")
        b.wait_for("uninstaller: isolated app started", 30,
                   "uninstaller guest running")
        b.wait_for("uninstaller: listed store=1 builtin=134",
                   20, "1 store + 57 built-in listed")
        time.sleep(1.0)
        w, h, raw = b.screendump("uninstaller-01-list.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "uninstaller list renders (%d bright px)"
              % bright)
        # Remove demoapp (first entry) with confirmation.
        b.key("ret", 0.8)
        b.key("y", 0.8)
        b.wait_for("uninstaller: removed demoapp", 20,
                   "demoapp removed by the shell")
        b.screendump("uninstaller-02-removed.ppm")
        # A record pointing at a protected file must
        # be refused (seeded now, then reopened).
        b.key("esc", 1.0)
        b.cmd_output(
            "echo evilapp 9.9 settings.txt > "
            "store-installed.txt")
        open_uninstaller(b)
        time.sleep(1.0)
        b.key("ret", 0.8)
        b.wait_for("uninstaller: refused evilapp", 20,
                   "protected-file record refused")
        # Built-in entry (after the store entries):
        # PgDn lands inside the built-in range.
        b.key("pgdn", 0.8)
        b.key("ret", 0.8)
        b.wait_for("uninstaller: refused", 20,
                   "built-in removal refused")
        b.key("esc", 1.0)
        out = b.cmd_output("cat store-installed.txt")
        check("demoapp" not in out and "evilapp" in out,
              "record removed, refused one kept: %r"
              % out[:160])
        out = b.cmd_output("cat demoapp.elf")
        check("PAYLOADBYTES" not in out,
              "payload file gone: %r" % out[:120])
        out = b.cmd_output("cat settings.txt")
        check(len(out) > 0,
              "protected file survives: %r" % out[:120])
        out = b.cmd_output("echo UNINSTALLER_ALIVE")
        check("UNINSTALLER_ALIVE" in out,
              "shell alive at the end")
        print("UNINSTALLER TEST PASSED")
        return 0
    except (UninstallerFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("UNINSTALLER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure,
            UninstallerFailure) as e:
        print("UNINSTALLER TEST FAILED:", e)
        sys.exit(1)
