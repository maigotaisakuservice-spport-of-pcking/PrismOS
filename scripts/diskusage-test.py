#!/usr/bin/env python3
"""Disk Usage test (110-app program batch 33):
the isolated Disk Usage guest aggregates real VFS
names and sizes into category totals with usage
bars and a largest-files list. Protected files are
counted in totals but their names are not shown.
No default shortcut key, so the app is opened from
the launcher (tile 57: Down x9, Right x2).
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
                       "test-disk-diskusage.img")
sg.LOG = os.path.join(ROOT, "build", "boot-diskusage.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-diskusage.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-diskusage")


class DiskUsageFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DiskUsageFailure(what)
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


def open_diskusage(b):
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
        raise DiskUsageFailure("launcher did not open")
    for _ in range(9):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Disk Usage", 20,
               "launcher picks Disk Usage")
    b.wait_for("diskusage: opened", 20, "enter hook")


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
        b.cmd_output("echo hello > myphoto.png")
        b.cmd_output("echo hello world > mynote.txt")
        open_diskusage(b)
        b.wait_for("guisess: session started for "
                   "app-diskusage.elf", 30,
                   "diskusage session started")
        b.wait_for("diskusage: isolated app started", 30,
                   "diskusage guest running")
        b.wait_for("diskusage: files=", 20,
                   "totals logged")
        b.wait_for("diskusage: largest ", 20,
                   "largest file logged")
        time.sleep(1.0)
        seg = b.buf.decode("utf-8", "replace")
        check("largest=12" in seg,
              "12 largest files listed")
        check("largest settings.txt" not in seg and
              "largest .account" not in seg,
              "protected names not in largest list")
        w, h, raw = b.screendump("diskusage-01.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "disk usage renders (%d bright px)" % bright)
        b.key("r", 0.8)
        time.sleep(0.8)
        b.screendump("diskusage-02-refresh.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo DISKUSAGE_ALIVE")
        check("DISKUSAGE_ALIVE" in out,
              "shell alive at the end")
        print("DISKUSAGE TEST PASSED")
        return 0
    except (DiskUsageFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("UNINSTALLER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure,
            DiskUsageFailure) as e:
        print("UNINSTALLER TEST FAILED:", e)
        sys.exit(1)
