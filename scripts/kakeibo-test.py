#!/usr/bin/env python3
"""Household Ledger test (batch 54, 101/110). Sample monthly totals, memo search, add expense, CSV export rows, saved ledger."""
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
                       "test-disk-kakeibo.img")
sg.LOG = os.path.join(ROOT, "build", "boot-kakeibo.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-kakeibo.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-kakeibo")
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
    for _ in range(4):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Household Ledger", 20,
               "launcher picks Household Ledger")
    b.wait_for("kakeibo: opened", 20, "enter hook")
    b.wait_for("kakeibo: isolated app started", 30,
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
            "kakeibo: ready count 3 month 202612 "
            "income 300000 expense 130000 balance 170000",
            30, "sample ledger totals")
        check(True, "monthly totals are exact")
        bright = bright_px(b, "kakeibo-01.ppm")
        check(bright > 1000,
              "ledger screen renders (%d px)" % bright)
        # Search for rent.
        b.key("slash", 0.8)
        b.wait_for("kakeibo: search mode", 20, "search mode")
        for k in "rent":
            b.key(k, 0.4)
        b.key("ret", 0.8)
        b.wait_for("kakeibo: search count 3", 20,
                   "search done")
        check(True, "memo search works")
        # Clear the search by reopening search empty.
        b.key("slash", 0.8)
        b.key("ret", 0.8)
        # Add an expense of 1000 yen (Food, memo snack).
        b.key("a", 0.8)
        b.wait_for("kakeibo: add mode", 20, "add mode")
        b.key("tab", 0.4)
        b.key("tab", 0.4)
        for k in "1000":
            b.key(k, 0.4)
        b.key("tab", 0.4)
        for k in "snack":
            b.key(k, 0.4)
        b.key("ret", 0.8)
        b.wait_for(
            "kakeibo: added count 4 month 202612 "
            "income 300000 expense 131000 balance 169000",
            20, "expense added, totals updated")
        check(True, "adding an expense updates totals")
        # CSV export.
        b.key("e", 0.8)
        b.wait_for("kakeibo: csv-exported count 4", 20,
                   "csv exported")
        esc_to_terminal(b)
        out = b.cmd_output("cat kakeibo.csv")
        check("date,kind,category,amount,memo" in out,
              "CSV header present")
        check("2026-12-25,income,Salary,300000,salary"
              in out, "CSV income row exact")
        check("expense,Food,1000,snack" in out,
              "CSV new expense row exact")
        out = b.cmd_output("cat kakeibo.txt")
        check("snack" in out, "ledger saved to kakeibo.txt")
        out = b.cmd_output("echo KAKEIBO_DONE")
        check("KAKEIBO_DONE" in out, "shell alive")

        print("KAKEIBO TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("KAKEIBO TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("KAKEIBO TEST FAILED:", e)
        sys.exit(1)
