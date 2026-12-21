#!/usr/bin/env python3
"""World Clock test (batch 55, 106/110). Exact epoch to Tokyo time conversion, December DST offsets for London, New York and Sydney, city addition and saved list."""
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
                       "test-disk-worldclock.img")
sg.LOG = os.path.join(ROOT, "build", "boot-worldclock.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-worldclock.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-worldclock")
    os.makedirs(shot, exist_ok=True)
    def screendump(name):
        path = os.path.join(shot, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click(btn=1):
        b.hmp("mouse_button %d" % btn); time.sleep(1.2)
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

def open_app(b):
    open_launcher(b)
    for _ in range(20):
        b.key("down", 0.5)
    for _ in range(9):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: World Clock", 20,
               "launcher picks World Clock")
    b.wait_for("worldclock: opened", 20, "enter hook")
    b.wait_for("worldclock: isolated app started", 30,
               "guest running")

def esc_to_terminal(b):
    for _ in range(3):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    b.key("f1", 1.0)
    out = b.cmd_output("echo ESC_OK", timeout=15)
    if "ESC_OK" in out:
        return
    raise Failure("Esc did not return to the terminal")

def bright_px(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    bright = 0
    for yy in range(80, min(h, 650)):
        base = yy * w * 3
        for xx in range(80, min(w, 1150)):
            j = base + xx * 3
            if raw[j] + raw[j+1] + raw[j+2] > 330:
                bright += 1
    return bright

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
        open_app(b)
        b.wait_for(
            "worldclock: ready count 4",
            30, "world clock ready")
        b.wait_for("selected Tokyo offset 540 dst 0",
                   20, "Tokyo offset UTC+9")
        check(True, "default cities with Tokyo UTC+9")
        bright = bright_px(b, "worldclock-01.ppm")
        check(bright > 1000,
              "world clock renders (%d px)" % bright)
        # Verify Tokyo time = epoch + 9h from the log.
        import re
        log = open(os.path.join(
            ROOT, "build", "boot-worldclock.log"),
            "rb").read().decode("utf-8", "replace")
        m = re.findall(
            r"epoch (\d+)x100000\+(\d+) selected Tokyo "
            r"offset 540 dst 0 time (\d+):(\d+):(\d+) "
            r"date (\d+)-(\d+)-(\d+)", log)
        check(bool(m), "epoch and Tokyo time logged")
        hi, lo, hh, mm, ss, yy, mo, dd = \
            [int(v) for v in m[-1]]
        epoch = hi * 100000 + lo
        import datetime
        expect = datetime.datetime.fromtimestamp(
            epoch + 9 * 3600, datetime.timezone.utc)
        got = (yy, mo, dd, hh, mm, ss)
        want = (expect.year, expect.month, expect.day,
                expect.hour, expect.minute, expect.second)
        check(got == want,
              "Tokyo time exact: %r == %r" % (got, want))
        # December: London 0, New York -300, Sydney +660 DST.
        b.key("down", 0.8)
        b.wait_for("selected London offset 0 dst 0",
                   20, "London winter offset")
        b.key("down", 0.8)
        b.wait_for("selected New York offset -300 dst 0",
                   20, "New York winter offset")
        b.key("down", 0.8)
        b.wait_for("selected Sydney offset 660 dst 1",
                   20, "Sydney summer DST offset")
        check(True, "DST offsets correct for December")
        # Add Berlin from the catalogue.
        b.key("a", 0.8)
        b.wait_for("worldclock: add mode", 20, "add mode")
        for _ in range(7):
            b.key("down", 0.4)
        b.key("ret", 0.8)
        b.wait_for("worldclock: added count 5",
                   20, "Berlin added")
        b.wait_for("selected Berlin offset 60 dst 0",
                   20, "Berlin winter offset")
        check(True, "city addition works")
        esc_to_terminal(b)
        out = b.cmd_output("cat worldclock.txt")
        check("Berlin" in out and "Tokyo" in out,
              "city list saved")
        out = b.cmd_output("echo WORLDCLOCK_DONE")
        check("WORLDCLOCK_DONE" in out, "shell alive")

        print("WORLDCLOCK TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("WORLDCLOCK TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("WORLDCLOCK TEST FAILED:", e)
        sys.exit(1)
