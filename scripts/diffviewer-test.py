#!/usr/bin/env python3
"""Diff Viewer test (110-app program batch 25): the
isolated Diff Viewer guest opens with the sample diff
(added / deleted / changed / hunks counted, green /
red / amber rows rendered), jumps to the next and
previous difference with wrap-around, switches
between side-by-side and unified views, swaps the
sides, edits the left text and sees the counts move,
copies the left text and pastes it into the cleared
right side so the diff becomes empty, copies the
unified diff, toggles ignore-whitespace, takes mouse
clicks in the diff and edit panes, then opens two
files from the picker (a protected file is refused)
and finally the same file on both sides for an empty
diff again.

The app has no default shortcut key (the Ctrl
letters are exhausted), so it is opened from the
launcher with the keyboard: Start button,
Down x8 to the 49th tile, Enter.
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
                       "test-disk-diffview.img")
sg.LOG = os.path.join(ROOT, "build", "boot-diffview.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-diffview.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-diffview")


class DiffviewFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DiffviewFailure(what)
    print("ok:", what)


def attach_mouse(b):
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


def open_diffview(b):
    # The Start click can be lost under load (the
    # cursor pattern is invisible on the bright
    # button, so mouse_to dead-reckons); retry the
    # click a few times like hexeditor-test.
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
        raise DiffviewFailure("launcher did not open")
    for _ in range(8):
        b.key("down", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Diff Viewer", 20,
               "launcher picks Diff Viewer")
    b.wait_for("diffview: opened", 20,
               "diffview enter hook")


_KEYMAP = {
    " ": "spc", "-": "minus", ".": "dot", ",": "comma",
    ";": "semicolon", ":": "shift-semicolon",
    "(": "shift-9", ")": "shift-0", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "[": "bracket_left",
    "]": "bracket_right", "=": "equal", "+": "shift-equal",
    "*": "shift-8", "/": "slash", '"': "shift-apostrophe",
    "'": "apostrophe", "_": "shift-minus",
    "<": "shift-comma", ">": "shift-dot",
    "#": "shift-3", "!": "shift-1", "%": "shift-5",
    "&": "shift-7", "|": "shift-backslash",
    "\\": "backslash", "?": "shift-slash",
    "@": "shift-2", "$": "shift-4", "^": "shift-6",
    "`": "grave_accent", "~": "shift-grave_accent",
}


def type_text(b, text, delay=0.14):
    for ch in text:
        if ch == "\n":
            b.key("ret", 0.35)
        elif ch in _KEYMAP:
            b.key(_KEYMAP[ch], delay)
        elif ch.isupper():
            b.key("shift-" + ch.lower(), delay)
        else:
            b.key(ch, delay)


def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")


def win_rect(w, h):
    win_w = w * 78 // 100
    win_x = (w - win_w) // 2
    avail = h - 48 - 44
    win_h = avail * 72 // 100
    win_y = (avail - win_h) // 2
    return win_x, win_y, win_w, win_h


def count_color(raw, w, h, rgb):
    n = 0
    for yy in range(h):
        base = yy * w * 3
        for xx in range(w):
            i = base + xx * 3
            if (abs(raw[i] - rgb[0]) < 12 and
                    abs(raw[i + 1] - rgb[1]) < 12 and
                    abs(raw[i + 2] - rgb[2]) < 12):
                n += 1
    return n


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
        open_diffview(b)
        check(b"guisess: session started for "
              b"app-diffview.elf" in bytes(b.buf) and
              b"diffview: isolated app started" in
              bytes(b.buf),
              "diffview session started")
        b.wait_for("diffview: diff added=3 deleted=2 "
                   "changed=2 hunks=2", 20,
                   "sample diff counted")

        time.sleep(1.0)
        w, h, raw = b.screendump("diffview-01-sample.ppm")
        green = count_color(raw, w, h, (0xCD, 0xEA, 0xC0))
        red = count_color(raw, w, h, (0xF6, 0xCF, 0xCF))
        amber = count_color(raw, w, h, (0xF7, 0xE3, 0xB0))
        check(green > 200 and amber > 200,
              "added (green %d) and changed (amber %d) "
              "rows render" % (green, amber))
        # The sample pairs every deletion into a changed
        # row, so pure-red rows are checked below in the
        # unified view and with the right side cleared.
        print("ok: sample red tint pixels %d" % red)

        # Jump to the next / previous difference, with
        # wrap-around at both ends.
        b.key("alt-n", 0.6)
        b.wait_for("diffview: jump hunk 1/2 row 1", 20,
                   "jump to first difference")
        b.key("alt-n", 0.6)
        b.wait_for("diffview: jump hunk 2/2 row 5", 20,
                   "jump to second difference")
        b.key("alt-n", 0.6)
        b.wait_for("diffview: jump hunk 1/2 row 1", 20,
                   "jump wraps to the first")
        b.key("alt-p", 0.6)
        b.wait_for("diffview: jump hunk 2/2 row 5", 20,
                   "previous jump wraps to the last")

        # Unified view and back.
        b.key("alt-v", 0.6)
        b.wait_for("diffview: view unified", 20,
                   "unified view")
        time.sleep(0.8)
        w, h, raw = b.screendump("diffview-02-unified.ppm")
        ured = count_color(raw, w, h, (0xF6, 0xCF, 0xCF))
        ugreen = count_color(raw, w, h, (0xCD, 0xEA, 0xC0))
        check(ured > 200 and ugreen > 200,
              "unified deleted (red %d) and added "
              "(green %d) rows render" % (ured, ugreen))
        b.key("alt-v", 0.6)
        b.wait_for("diffview: view side", 20,
                   "side-by-side view")

        # Swap the sides: added and deleted trade places.
        b.key("alt-w", 0.6)
        b.wait_for("diffview: diff added=2 deleted=3 "
                   "changed=2 hunks=2", 20,
                   "swapped counts")
        b.wait_for("diffview: swapped", 20, "swap logged")
        b.key("alt-w", 0.6)
        b.wait_for("diffview: diff added=3 deleted=2 "
                   "changed=2 hunks=2", 20,
                   "swapped back counts")
        b.wait_for("diffview: swapped", 20,
                   "swap back logged")

        # Edit the left text: one more changed line.
        b.key("tab", 0.6)  # diff -> left
        type_text(b, "X")
        b.wait_for("diffview: diff added=4 deleted=3 "
                   "changed=3 hunks=2", 20,
                   "typing changes the counts")
        b.key("backspace", 0.6)
        b.wait_for("diffview: diff added=3 deleted=2 "
                   "changed=2 hunks=2", 20,
                   "backspace restores the counts")

        # Copy the left text, clear the right side and
        # paste: both sides equal, the diff is empty.
        b.key("ctrl-c", 0.6)
        b.wait_for("diffview: copied left bytes=89", 20,
                   "left text copied")
        b.key("tab", 0.6)  # left -> right
        b.key("alt-c", 0.6)
        b.wait_for("diffview: cleared right", 20,
                   "right side cleared")
        time.sleep(0.8)
        w, h, raw = b.screendump("diffview-02b-deleted.ppm")
        dred = count_color(raw, w, h, (0xF6, 0xCF, 0xCF))
        check(dred > 200,
              "side-by-side deleted (red %d) rows render"
              % dred)
        b.key("ctrl-v", 0.8)
        b.wait_for("diffview: diff added=0 deleted=0 "
                   "changed=0 hunks=0", 20,
                   "pasted copy makes an empty diff")
        b.wait_for("diffview: pasted right", 20,
                   "paste logged")
        b.key("alt-n", 0.6)
        b.wait_for("diffview: jump none", 20,
                   "no difference to jump to")

        # Back to the sample; copy the unified diff.
        b.key("alt-s", 0.6)
        b.wait_for("diffview: diff added=3 deleted=2 "
                   "changed=2 hunks=2", 20,
                   "sample restored")
        b.wait_for("diffview: sample", 20, "sample logged")
        b.key("tab", 0.6)  # right -> diff
        b.key("ctrl-c", 0.6)
        b.wait_for("diffview: copied diff bytes=182", 20,
                   "unified diff copied")

        # Ignore whitespace: two leading spaces on the
        # left stop counting, then count again.
        b.key("tab", 0.6)  # diff -> left
        type_text(b, "  ")
        b.wait_for("diffview: diff added=4 deleted=3 "
                   "changed=3 hunks=2", 20,
                   "leading spaces count as a change")
        b.key("alt-i", 0.6)
        b.wait_for("diffview: diff added=3 deleted=2 "
                   "changed=2 hunks=2", 20,
                   "ignore whitespace drops the change")
        b.wait_for("diffview: ignore whitespace on", 20,
                   "ignore whitespace on")
        b.key("alt-i", 0.6)
        b.wait_for("diffview: diff added=4 deleted=3 "
                   "changed=3 hunks=2", 20,
                   "whitespace counts again")
        b.wait_for("diffview: ignore whitespace off", 20,
                   "ignore whitespace off")
        b.key("backspace", 0.4)
        b.key("backspace", 0.6)
        b.wait_for("diffview: diff added=3 deleted=2 "
                   "changed=2 hunks=2", 20,
                   "spaces removed again")

        # Mouse: click the diff pane, then the left pane.
        wx, wy, ww, wh = win_rect(w, h)
        b.mouse_to(wx + 200, wy + 32 + 260)
        b.mouse_click()
        b.wait_for("diffview: selected row ", 20,
                   "mouse click selects a diff row")
        b.mouse_to(wx + 120, wy + 32 + 110)
        b.mouse_click()
        b.wait_for("diffview: focus left cursor ", 20,
                   "mouse click focuses the left text")

        # Two files from the picker.
        b.key("esc", 1.0)
        out = b.cmd_output("echo hello prism > diff-a.txt")
        check("diff-a.txt" in out,
              "diff-a.txt written: %r" % out[:120])
        out = b.cmd_output(
            "echo hello prism os > diff-b.txt")
        check("diff-b.txt" in out,
              "diff-b.txt written: %r" % out[:120])
        open_diffview(b)

        b.key("alt-l", 0.8)
        b.wait_for("diffview: listed ", 20,
                   "left picker listed")
        b.key("ctrl-f", 0.6)
        type_text(b, "diff-a.txt")
        b.key("ret", 0.8)
        b.wait_for("diffview: filter matches 1", 20,
                   "left filter matches one file")
        b.key("ret", 0.8)
        b.wait_for("diffview: opened left diff-a.txt "
                   "bytes=12 lines=1", 20,
                   "diff-a.txt opened on the left")

        b.key("alt-r", 0.8)
        b.wait_for("diffview: listed ", 20,
                   "right picker listed")
        b.key("ctrl-f", 0.6)
        type_text(b, "diff-b.txt")
        b.key("ret", 0.8)
        b.wait_for("diffview: filter matches 1", 20,
                   "right filter matches one file")
        b.key("ret", 0.8)
        b.wait_for("diffview: diff added=1 deleted=1 "
                   "changed=1 hunks=1", 20,
                   "two files differ in one line")
        b.wait_for("diffview: opened right diff-b.txt "
                   "bytes=15 lines=1", 20,
                   "diff-b.txt opened on the right")
        time.sleep(0.8)
        b.screendump("diffview-03-files.ppm")

        # A protected file is refused from the picker.
        b.key("alt-l", 0.8)
        b.wait_for("diffview: listed ", 20,
                   "picker listed again")
        b.key("ctrl-f", 0.6)
        type_text(b, "settings.txt")
        b.key("ret", 0.8)
        b.wait_for("diffview: filter matches ", 20,
                   "protected filter applied")
        b.key("ret", 0.8)
        b.wait_for("diffview: protected file refused",
                   20, "protected file refused")
        b.key("ctrl-g", 0.6)
        b.wait_for("diffview: open cancelled", 20,
                   "picker cancelled")

        # The same file on both sides: no differences.
        b.key("alt-r", 0.8)
        b.wait_for("diffview: listed ", 20,
                   "right picker listed again")
        b.key("ctrl-f", 0.6)
        type_text(b, "diff-a.txt")
        b.key("ret", 0.8)
        b.wait_for("diffview: filter matches 1", 20,
                   "same-file filter matches")
        b.key("ret", 0.8)
        b.wait_for("diffview: diff added=0 deleted=0 "
                   "changed=0 hunks=0", 20,
                   "same file on both sides is identical")
        b.wait_for("diffview: opened right diff-a.txt",
                   20, "diff-a.txt opened on the right too")
        time.sleep(0.8)
        b.screendump("diffview-04-identical.ppm")

        b.key("esc", 1.0)
        out = b.cmd_output("echo DIFFVIEW_ALIVE")
        check("DIFFVIEW_ALIVE" in out,
              "shell alive at the end")
        print("DIFFVIEWER TEST PASSED")
        return 0
    except (DiffviewFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("DIFFVIEWER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
