#!/usr/bin/env python3
"""books test (batch 51)."""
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
                       "test-disk-books.img")
sg.LOG = os.path.join(ROOT, "build", "boot-books.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-books.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-books")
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

def open_app(b):
    open_launcher(b)
    for _ in range(18):
        b.key("down", 0.5)
    for _ in range(5):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Reading Log", 20,
               "launcher picks Reading Log")
    b.wait_for("books: opened", 20, "enter hook")
    b.wait_for("books: isolated app started", 30,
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
        b.wait_for("books: ready count 2 selected "
                   "Kokoro read 0/300 rating 0",
                   30, "seed books")
        print("ok: seed books loaded")
        b.key("shift-equal", 0.8)
        b.wait_for("books: progress count 2 selected "
                   "Kokoro read 10/300 rating 0",
                   30, "progress +10")
        b.key("5", 0.8)
        b.wait_for("books: rated count 2 selected "
                   "Kokoro read 10/300 rating 5",
                   30, "rating 5")
        print("ok: progress and rating updated")
        b.key("a", 0.8)
        b.wait_for("books: add mode", 30, "add mode")
        for ch in "Dune":
            b.key(("shift-" + ch.lower()) if ch.isupper()
                  else ch, 0.35)
        b.key("tab", 0.6)
        for ch in "Herbert":
            b.key(("shift-" + ch.lower()) if ch.isupper()
                  else ch, 0.35)
        b.key("tab", 0.6)
        for ch in "400":
            b.key(ch, 0.35)
        b.key("tab", 0.6)
        for ch in "classic":
            b.key(ch, 0.35)
        b.key("ret", 1.0)
        b.wait_for("books: added count 3 selected "
                   "Dune read 0/400 rating 0",
                   30, "book added")
        print("ok: book registered")
        b.key("slash", 0.8)
        b.wait_for("books: search mode", 30, "search")
        for ch in "kok":
            b.key(ch, 0.35)
        b.key("ret", 0.8)
        b.wait_for("books: search count 3 selected "
                   "Kokoro read 10/300 rating 5",
                   30, "search hit")
        print("ok: search found Kokoro with saved data")
        b.key("s", 0.8)
        b.wait_for("books: sorted count 3", 30, "sort")
        b.key("d", 0.8)
        b.wait_for("books: deleted count 2 selected", 30,
                   "deleted")
        print("ok: sort and delete")
        time.sleep(1.0)
        w, h, raw = b.screendump("books-01.ppm")
        esc_to_terminal(b)
        out = b.cmd_output("echo BOOKS_DONE")
        check("BOOKS_DONE" in out, "shell alive")
        print("BOOKS TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("BOOKS TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("BOOKS TEST FAILED:", e)
        sys.exit(1)
