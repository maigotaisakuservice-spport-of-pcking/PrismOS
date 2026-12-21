#!/usr/bin/env python3
"""Diagram test (110-app program batch 16): the
isolated Diagram guest places all four shape kinds
(rect, round, diamond with a Japanese label typed
through the IME, ellipse), links them with arrows,
moves a shape with the arrow keys and by mouse drag,
deletes a linked shape with confirmation (its link
goes too), and the shapes and links survive a full
reboot on the installed disk (diagram.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 + Right x3 to the
40th tile, Enter.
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-diagram.img")
sg.LOG = os.path.join(ROOT, "build", "boot-diagram.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-diagram.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-diagram")


class DiagramFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DiagramFailure(what)
    print("ok:", what)


def attach_mouse(b):
    """Give the settings-gui Boot the closed-loop mouse
    helpers from the appisolation harness."""
    os.makedirs(SHOT_DIR, exist_ok=True)

    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)

    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)

    def mouse_click():
        b.hmp("mouse_button 1")
        time.sleep(1.2)
        b.hmp("mouse_button 0")
        time.sleep(0.5)

    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)


def open_diagram(b):
    """Open Diagram from the launcher (tile 40)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(6):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("right", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Diagram", 20,
               "launcher picks Diagram")
    b.wait_for("diagram: opened", 20, "diagram enter hook")


def type_text(b, text, delay=0.22):
    for ch in text:
        name = {" ": "spc", "-": "minus"}.get(ch, ch)
        b.key(name, delay)


def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")


def render_check(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    win_w = w * 78 // 100
    win_x = (w - win_w) // 2
    avail = h - 48 - 44
    win_h = avail * 72 // 100
    win_y = (avail - win_h) // 2
    # This app draws mostly in dim/accent colours, so
    # count bright-enough pixels, not near-white only.
    n = 0
    for yy in range(win_y + 40, min(h, win_y + 430)):
        base = yy * w * 3
        for xx in range(win_x + 8, min(w, win_x + 900)):
            i = base + xx * 3
            if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                n += 1
    check(n > 200, "diagram renders (%d px)" % n)


def add_shape(b, key, kind, label):
    b.key(key, 0.6)
    b.wait_for("diagram: added %s" % kind, 20,
               "%s added" % kind)
    type_text(b, label)
    b.key("ret", 0.8)
    b.wait_for("diagram: labeled %s" % label, 20,
               "%s labeled" % kind)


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
        open_diagram(b)
        check(b"guisess: session started for "
              b"app-diagram.elf" in bytes(b.buf) and
              b"diagram: isolated app started"
              in bytes(b.buf),
              "diagram session started")
        b.wait_for("diagram: loaded 0 shapes 0 links", 20,
                   "empty start")
        render_check(b, "diagram-01-open.ppm")

        # All four shape kinds. Adding a shape goes
        # straight into label entry.
        add_shape(b, "1", "rect", "start")
        add_shape(b, "2", "round", "work")

        # Diamond with a Japanese label through the IME.
        b.key("3", 0.6)
        b.wait_for("diagram: added diamond", 20,
                   "diamond added")
        b.key("f9", 0.8)      # IME on
        type_text(b, "neko", delay=0.4)
        b.key("ret", 0.6)     # commit conversion
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.8)      # IME off
        b.key("ret", 0.8)
        b.wait_for("diagram: labeled ", 20,
                   "Japanese label saved")
        check("ねこ".encode() in bytes(b.buf),
              "Japanese label committed")

        add_shape(b, "4", "ellipse", "end")
        render_check(b, "diagram-02-shapes.ppm")

        # Link start -> work -> (Japanese) -> end.
        # Tab wraps the selection from end back to start;
        # c starts link mode with the next shape as the
        # candidate, Enter connects.
        b.key("tab", 0.5)
        b.wait_for("diagram: sel start", 20,
                   "Tab wraps selection to start")
        b.key("c", 0.5)
        b.wait_for("diagram: link from start", 20,
                   "link mode from start")
        b.key("ret", 0.8)
        b.wait_for("diagram: linked start -> work", 20,
                   "start linked to work")
        b.key("c", 0.5)
        b.wait_for("diagram: link from work", 20,
                   "link mode from work")
        b.key("ret", 0.8)
        b.wait_for("diagram: linked work -> ", 20,
                   "work linked to diamond")
        b.key("c", 0.5)
        b.key("ret", 0.8)
        b.wait_for("diagram: linked ", 20,
                   "diamond linked to end")
        check("-> end".encode() in bytes(b.buf),
              "link arrow reaches end")
        render_check(b, "diagram-03-links.ppm")

        # Arrow keys move the selected shape (end).
        b.key("right", 0.6)
        b.wait_for("diagram: moved end 632 20", 20,
                   "Right moves the shape")
        b.key("down", 0.6)
        b.wait_for("diagram: moved end 632 28", 20,
                   "Down moves the shape")

        # Mouse drag: find the blue rect outline of the
        # start shape in the screenshot and drag it.
        w, h, raw = b.screendump("diagram-04-drag.ppm")
        pts = []
        for yy in range(200, min(h, 340)):
            base = yy * w * 3
            for xx in range(150, min(w, 330)):
                i = base + xx * 3
                if (abs(raw[i] - 0x3E) < 24 and
                        abs(raw[i + 1] - 0x7B) < 24 and
                        abs(raw[i + 2] - 0xFA) < 24):
                    pts.append((xx, yy))
        check(len(pts) > 40,
              "start rect outline found (%d px)" % len(pts))
        cx = sum(p[0] for p in pts) // len(pts)
        cy = sum(p[1] for p in pts) // len(pts)
        b.mouse_to(cx, cy)
        b.hmp("mouse_button 1")
        time.sleep(1.0)
        b.mouse_move(24, 16)
        b.mouse_move(24, 16)
        b.hmp("mouse_button 0")
        time.sleep(0.8)
        b.wait_for("diagram: moved start", 20,
                   "mouse drag moves the shape")
        render_check(b, "diagram-05-dragged.ppm")

        # A temp shape linked to start, then deleted
        # with confirmation; its link goes too.
        add_shape(b, "1", "rect", "temp")
        b.key("c", 0.5)
        b.wait_for("diagram: link from temp", 20,
                   "link mode from temp")
        b.key("ret", 0.8)
        b.wait_for("diagram: linked temp -> start", 20,
                   "temp linked to start")
        for _ in range(4):
            b.key("tab", 0.4)
        b.wait_for("diagram: sel temp", 20,
                   "Tab cycles back to temp")
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("diagram: deleted temp (1 links)", 20,
                   "temp deleted with its link")

        b.key("esc", 1.0)
        out = b.cmd_output("cat diagram.txt")
        check("start" in out and "work" in out and
              "end" in out and "ねこ" in out,
              "diagram.txt holds the shapes: %r"
              % out[:300])
        check("temp" not in out,
              "deleted shape gone from file: %r" % out[:300])
        check(out.count("S|") == 4 and out.count("L|") == 3,
              "4 shapes and 3 links in file: %r" % out[:300])
        check("|0|" in out and "|1|" in out and
              "|2|" in out and "|3|" in out,
              "all four shape kinds in file: %r" % out[:300])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot on the same disk: shapes and links return.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_diagram(b)
        b.wait_for("diagram: loaded 4 shapes 3 links", 20,
                   "shapes and links reload after reboot")
        check(True, "diagram survives reboot")
        render_check(b, "diagram-06-reboot.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("cat diagram.txt")
        check("start" in out and "ねこ" in out and
              out.count("L|") == 3,
              "diagram.txt intact after reboot: %r"
              % out[:300])
        out = b.cmd_output("echo DIAGRAM_ALIVE")
        check("DIAGRAM_ALIVE" in out, "shell alive at the end")
        print("DIAGRAM TEST PASSED")
        return 0
    except (DiagramFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("DIAGRAM TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
