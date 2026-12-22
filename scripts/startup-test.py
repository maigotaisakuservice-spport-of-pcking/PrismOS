#!/usr/bin/env python3
"""Startup Manager test (110-app program batch 31):
the isolated Startup Manager guest lists the apps
that can open at login, enables Calculator, the
choice is saved to startup.txt, and after a reboot
and login Calculator really opens by itself. Then
it is disabled again and a further reboot opens
nothing. No default shortcut key, so the app is
opened from the launcher (tile 55: Down x9).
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
                       "test-disk-startup.img")
sg.LOG = os.path.join(ROOT, "build", "boot-startup.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-startup.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-startup")


class StartupFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise StartupFailure(what)
    print("ok:", what)


def attach_mouse(b):
    os.makedirs(SHOT_DIR, exist_ok=True)

    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3 * b._scale)
        return ai.read_ppm(path)

    def mouse_click():
        b.hmp("mouse_button 1")
        time.sleep(1.2 * b._scale)
        b.hmp("mouse_button 0")
        time.sleep(0.5 * b._scale)

    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5 * b._scale)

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


def open_startup(b):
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
        raise StartupFailure("launcher did not open")
    for _ in range(9):
        b.key("down", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Startup Manager", 20,
               "launcher picks Startup Manager")
    b.wait_for("startup: opened", 20, "startup enter hook")


def goto_calculator(b):
    # List index 30 (mode 31 minus the terminal).
    b.key("pgdn", 0.5)
    b.key("pgdn", 0.5)
    b.key("up", 0.4)
    b.key("up", 0.4)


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
        open_startup(b)
        b.wait_for("guisess: session started for "
                   "app-startup.elf", 30,
                   "startup session started")
        b.wait_for("startup: isolated app started", 30,
                   "startup guest running")
        b.wait_for("startup: listed apps=", 20,
                   "startup list logged")
        b.wait_for(" enabled=0", 20, "none enabled")
        time.sleep(1.0 * b._scale)
        w, h, raw = b.screendump("startup-01-list.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "startup list renders (%d bright px)" % bright)
        goto_calculator(b)
        b.key("spc", 0.8)
        b.wait_for("startup: enabled calculator", 20,
                   "shell saved the choice")
        b.wait_for("startup: toggled calculator on", 20,
                   "calculator enabled")
        time.sleep(0.8 * b._scale)
        b.screendump("startup-02-enabled.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("cat startup.txt")
        check("calculator" in out,
              "startup.txt holds calculator: %r" % out[:120])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot: Calculator must open by itself at login.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        b.wait_for("calculator: opened", 30,
                   "calculator really opened")
        b.wait_for("startup: launched calculator", 20,
                   "calculator launched at login")
        b.wait_for("startup: launched count=1", 20,
                   "one startup app launched")
        time.sleep(1.0 * b._scale)
        b.screendump("startup-03-autolaunched.ppm")
        print("ok: enabled app opens at login")
        # Disable it again from the manager.
        open_startup(b)
        b.wait_for("startup: listed apps=", 20,
                   "startup list logged after reboot")
        b.wait_for(" enabled=1", 20,
                   "one enabled after reboot")
        goto_calculator(b)
        b.key("spc", 0.8)
        b.wait_for("startup: toggled calculator off", 20,
                   "calculator disabled")
        b.key("esc", 1.0)
        out = b.cmd_output("cat startup.txt")
        check("#calculator" in out,
              "startup.txt holds disabled entry: %r"
              % out[:120])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot again: nothing must launch.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        b.wait_for("desktop: ready", 30, "desktop ready")
        time.sleep(2.0 * b._scale)
        check(b"startup: launched" not in b.buf,
              "nothing launches after disabling")
        out = b.cmd_output("echo STARTUP_ALIVE")
        check("STARTUP_ALIVE" in out,
              "shell alive at the end")
        print("STARTUP TEST PASSED")
        return 0
    except (StartupFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("STARTUP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, StartupFailure) as e:
        print("STARTUP TEST FAILED:", e)
        sys.exit(1)
