#!/usr/bin/env python3
"""Recipe Manager test (batch 55, 103/110). Exact fraction serving scaling, ingredient search, recipe and ingredient registration, saved recipes.txt."""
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
                       "test-disk-recipe.img")
sg.LOG = os.path.join(ROOT, "build", "boot-recipe.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-recipe.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-recipe")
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
    for _ in range(6):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Recipe Manager", 20,
               "launcher picks Recipe Manager")
    b.wait_for("recipe: opened", 20, "enter hook")
    b.wait_for("recipe: isolated app started", 30,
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
            "recipe: ready count 2 hits 2 "
            "selected Curry Rice servings 2 target 2 "
            "ing0 Rice 300/1 g x100 30000",
            30, "sample recipes ready")
        check(True, "sample recipes loaded")
        bright = bright_px(b, "recipe-01.ppm")
        check(bright > 1000,
              "recipe screen renders (%d px)" % bright)
        # Scale 2 -> 4 servings: rice 300g -> 600g.
        b.key("shift-equal", 0.8)
        b.key("shift-equal", 0.8)
        b.wait_for(
            "recipe: scaled count 2 hits 2 "
            "selected Curry Rice servings 2 target 4 "
            "ing0 Rice 600/1 g x100 60000",
            20, "scaled to 4 servings")
        check(True, "serving scaling exact (300g to 600g)")
        # Scale down to 3: 450g.
        b.key("minus", 0.8)
        b.wait_for("target 3 ing0 Rice 450/1 g x100 45000",
                   20, "scaled to 3 servings")
        check(True, "serving scaling exact (450g)")
        # Search by ingredient name.
        b.key("s", 0.8)
        b.wait_for("recipe: search mode", 20, "search mode")
        for ch in "miso":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for(
            "recipe: searched count 2 hits 1 "
            "selected Miso Soup servings 4 target 4 "
            "ing0 Miso 4/1 tbsp x100 400",
            20, "search finds Miso Soup")
        check(True, "ingredient search works")
        # Clear the search, add a recipe with an ingredient.
        b.key("s", 0.8)
        b.key("ret", 0.8)
        b.key("a", 0.8)
        b.wait_for("recipe: add mode", 20, "add mode")
        b.key("shift-s", 0.4)
        for ch in "alad":
            b.key(ch, 0.4)
        b.key("tab", 0.4)
        b.key("2", 0.4)
        b.key("tab", 0.4)
        for ch in "Cut;Mix":
            if ch == ";":
                b.key("semicolon", 0.4)
            elif ch.isupper():
                b.key("shift-" + ch.lower(), 0.4)
            else:
                b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for(
            "recipe: added count 3 hits 3 "
            "selected Salad servings 2 target 2",
            20, "recipe added")
        b.key("i", 0.8)
        b.wait_for("recipe: ingredient mode", 20,
                   "ingredient mode")
        b.key("shift-t", 0.4)
        for ch in "omato":
            b.key(ch, 0.4)
        b.key("tab", 0.4)
        for k in ["3", "slash", "2"]:
            b.key(k, 0.4)
        b.key("tab", 0.4)
        for ch in "pc":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for(
            "recipe: ing-added count 3 hits 3 "
            "selected Salad servings 2 target 2 "
            "ing0 Tomato 3/2 pc x100 150",
            20, "ingredient added as fraction")
        check(True, "recipe and ingredient registration")
        esc_to_terminal(b)
        out = b.cmd_output("cat recipes.txt")
        check("R\tSalad\t2\tCut;Mix" in out,
              "recipe saved in recipes.txt")
        check("I\tTomato\t3\t2\tpc" in out,
              "ingredient fraction saved")
        check("I\tWater\t3\t2\tcup" in out,
              "sample ingredient saved")
        out = b.cmd_output("echo RECIPE_DONE")
        check("RECIPE_DONE" in out, "shell alive")

        print("RECIPE TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("RECIPE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("RECIPE TEST FAILED:", e)
        sys.exit(1)
