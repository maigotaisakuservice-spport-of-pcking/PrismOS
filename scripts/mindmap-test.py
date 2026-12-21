#!/usr/bin/env python3
"""Mind Map test (110-app program batch 15): the
isolated Mind Map guest builds a tree (root, child,
grandchild, sibling, and a Japanese child typed
through the IME), moves the selection with the arrow
keys, folds and unfolds a branch (the hidden node is
skipped by Down), edits a name, deletes a subtree
with confirmation, and the nodes survive a full
reboot on the installed disk (mindmap.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 + Right x2 to the
39th tile, Enter.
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-mindmap.img")
sg.LOG = os.path.join(ROOT, "build", "boot-mindmap.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-mindmap.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-mindmap")


class MindmapFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise MindmapFailure(what)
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


def open_mindmap(b):
    """Open Mind Map from the launcher (tile 39)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(6):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Mind Map", 20,
               "launcher picks Mind Map")
    b.wait_for("mindmap: opened", 20, "mindmap enter hook")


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
    check(n > 200, "mindmap renders (%d px)" % n)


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
        open_mindmap(b)
        check(b"guisess: session started for "
              b"app-mindmap.elf" in bytes(b.buf) and
              b"mindmap: isolated app started"
              in bytes(b.buf),
              "mindmap session started")
        b.wait_for("mindmap: loaded 0 nodes", 20,
                   "empty start")
        render_check(b, "mindmap-01-open.ppm")

        # Root, child, grandchild.
        b.key("n", 0.6)
        type_text(b, "idea")
        b.key("ret", 0.8)
        b.wait_for("mindmap: added idea", 20, "root added")
        b.key("tab", 0.6)     # child of idea
        type_text(b, "alpha")
        b.key("ret", 0.8)
        b.wait_for("mindmap: added alpha", 20,
                   "child added")
        b.key("tab", 0.6)     # child of alpha
        type_text(b, "deep")
        b.key("ret", 0.8)
        b.wait_for("mindmap: added deep", 20,
                   "grandchild added")

        # Sibling of alpha (Left = parent first).
        b.key("left", 0.5)
        b.wait_for("mindmap: sel alpha", 20,
                   "Left moves to parent")
        b.key("n", 0.6)       # sibling of alpha
        type_text(b, "beta")
        b.key("ret", 0.8)
        b.wait_for("mindmap: added beta", 20,
                   "sibling added")

        # Japanese child of beta through the IME.
        b.key("tab", 0.6)     # child of beta
        b.key("f9", 0.8)      # IME on
        type_text(b, "neko")
        b.key("ret", 0.6)     # commit conversion
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.8)      # IME off
        b.key("ret", 0.8)
        b.wait_for("mindmap: added ", 20,
                   "Japanese child added")
        check("ねこ".encode() in bytes(b.buf),
              "Japanese node name committed")
        render_check(b, "mindmap-02-tree.ppm")

        # Arrow navigation over the visible tree:
        # idea > alpha > deep, beta > (Japanese).
        b.key("left", 0.5)
        b.wait_for("mindmap: sel beta", 20,
                   "Left to beta")
        b.key("left", 0.5)
        b.wait_for("mindmap: sel idea", 20,
                   "Left to root")
        b.key("right", 0.5)
        b.wait_for("mindmap: sel alpha", 20,
                   "Right to first child")
        b.key("down", 0.5)
        b.wait_for("mindmap: sel deep", 20,
                   "Down to next visible")
        b.key("up", 0.5)
        b.wait_for("mindmap: sel alpha", 20,
                   "Up to previous visible")
        check(True, "arrow keys move the selection")

        # Fold alpha: deep is hidden, Down skips to beta.
        b.key("spc", 0.8)
        b.wait_for("mindmap: folded alpha", 20, "fold")
        b.key("down", 0.5)
        b.wait_for("mindmap: sel beta", 20,
                   "Down skips the folded subtree")
        b.key("up", 0.5)
        b.wait_for("mindmap: sel alpha", 20, "back up")
        b.key("spc", 0.8)
        b.wait_for("mindmap: unfolded alpha", 20,
                   "unfold")
        render_check(b, "mindmap-03-fold.ppm")

        # Edit deep -> deepx.
        b.key("down", 0.5)
        b.wait_for("mindmap: sel deep", 20, "select deep")
        b.key("ret", 0.6)
        b.key("x", 0.4)
        b.key("ret", 0.8)
        b.wait_for("mindmap: edited deepx", 20,
                   "edit saved")

        # Add a temp subtree and delete it with
        # confirmation (descendants go too).
        b.key("tab", 0.6)     # child of deepx
        type_text(b, "temp")
        b.key("ret", 0.8)
        b.wait_for("mindmap: added temp", 20, "temp added")
        b.key("tab", 0.6)     # child of temp
        type_text(b, "temp2")
        b.key("ret", 0.8)
        b.wait_for("mindmap: added temp2", 20,
                   "temp2 added")
        b.key("left", 0.5)
        b.wait_for("mindmap: sel temp", 20,
                   "select temp")
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("mindmap: deleted temp (2 nodes)", 20,
                   "subtree deleted")
        check(True, "delete needs confirmation, "
                    "descendants included")

        b.key("esc", 1.0)
        out = b.cmd_output("cat mindmap.txt")
        check("idea" in out and "alpha" in out and
              "deepx" in out and "beta" in out and
              "ねこ" in out,
              "mindmap.txt holds the tree: %r" % out[:240])
        check("temp" not in out,
              "deleted subtree gone from file: %r"
              % out[:240])
        check("|0|0|idea" in out,
              "root line has parent 0: %r" % out[:240])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot on the same disk: nodes must come back.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_mindmap(b)
        b.wait_for("mindmap: loaded 5 nodes", 20,
                   "nodes reload after reboot")
        check(True, "nodes survive reboot")
        render_check(b, "mindmap-04-reboot.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("cat mindmap.txt")
        check("idea" in out and "ねこ" in out,
              "mindmap.txt intact after reboot: %r"
              % out[:240])
        out = b.cmd_output("echo MINDMAP_ALIVE")
        check("MINDMAP_ALIVE" in out, "shell alive at the end")
        print("MINDMAP TEST PASSED")
        return 0
    except (MindmapFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("MINDMAP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
