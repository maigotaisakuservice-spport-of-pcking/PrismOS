#!/usr/bin/env python3
"""Regex Tester test (110-app program batch 22): the
isolated Regex Tester guest opens with a sample
pattern and text (3 matches, highlighted on screen,
replace preview shown), the pattern is changed and
the match count follows, the replace string is
changed and the preview follows, the i flag toggles
case-insensitive matching, the sample is restored,
a syntax error and an unsupported construct are
reported with their position, and the text field
accepts a new line that then matches.

The app has no default shortcut key (the Ctrl
letters are exhausted), so it is opened from the
launcher with the keyboard: Start button,
Down x7 + Right x3 to the 46th tile, Enter.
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
                       "test-disk-regex.img")
sg.LOG = os.path.join(ROOT, "build", "boot-regex.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-regex.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-regex")


class RegexFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise RegexFailure(what)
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


def open_regex(b):
    # The Start click can be lost under load; retry
    # the click a few times like codeeditor-test.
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
        raise RegexFailure("launcher did not open")
    for _ in range(7):
        b.key("down", 0.4)
    for _ in range(3):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Regex Tester", 20,
               "launcher picks Regex Tester")
    b.wait_for("regex: opened", 20, "regex enter hook")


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
        open_regex(b)
        check(b"guisess: session started for "
              b"app-regex.elf" in bytes(b.buf) and
              b"regex: isolated app started" in
              bytes(b.buf),
              "regex session started")
        # The sample is evaluated on open.
        b.wait_for("regex: matches 3", 20,
                   "sample matches 3")
        b.wait_for("regex: preview alice at example", 20,
                   "sample replace preview")
        time.sleep(1.0)
        w, h, raw = b.screendump("regex-01-sample.ppm")
        wx, wy, ww, wh = win_rect(w, h)
        amber = ai.count_near(raw, w, h, wx, wy,
                              wx + ww, wy + wh,
                              (0xF2, 0xC1, 0x4E), tol=40)
        orange = ai.count_near(raw, w, h, wx, wy,
                               wx + ww, wy + wh,
                               (0xE6, 0x7E, 0x22), tol=40)
        check(amber > 500,
              "match highlight rendered (%d px)" % amber)
        check(orange > 100,
              "selected match highlight rendered (%d px)"
              % orange)

        # Change the pattern: the match count follows.
        b.key("ctrl-w", 0.6)
        b.wait_for("regex: matches 61", 20,
                   "empty pattern matches everywhere")
        type_text(b, "bob")
        b.wait_for("regex: matches 1", 20,
                   "pattern bob matches once")

        # Restore a capturing pattern.
        b.key("ctrl-w", 0.6)
        type_text(b, "(\\w+)@(\\w+)\\.com")
        b.wait_for("regex: matches 3", 20,
                   "capturing pattern matches 3")

        # Change the replace string (Tab x2 to the
        # replace field); the preview follows.
        b.key("tab", 0.5)
        b.key("tab", 0.5)
        b.key("ctrl-w", 0.6)
        type_text(b, "[$2]")
        b.wait_for("regex: preview [example]", 20,
                   "replace preview uses group 2")

        # The i flag: ALICE only matches with it on.
        b.key("tab", 0.5)
        b.key("ctrl-w", 0.6)
        type_text(b, "ALICE")
        b.wait_for("regex: matches 0", 20,
                   "ALICE does not match case-sensitively")
        b.key("alt-i", 0.6)
        b.wait_for("regex: flags i=1 m=0", 20,
                   "i flag on")
        b.wait_for("regex: matches 1", 20,
                   "ALICE matches with i flag")
        b.key("alt-i", 0.6)
        b.wait_for("regex: flags i=0 m=0", 20,
                   "i flag off")
        b.wait_for("regex: matches 0", 20,
                   "ALICE stops matching")

        # Sample restore.
        b.key("alt-r", 0.6)
        b.wait_for("regex: matches 3", 20,
                   "sample restored")
        b.wait_for("regex: preview alice at example", 20,
                   "sample preview restored")

        # Syntax error with position, rendered in red.
        b.key("ctrl-w", 0.6)
        type_text(b, "(abc")
        b.wait_for("regex: error at 0 code 1", 20,
                   "unbalanced paren reported")
        time.sleep(0.8)
        w, h, raw = b.screendump("regex-02-error.ppm")
        wx, wy, ww, wh = win_rect(w, h)
        red = ai.count_near(raw, w, h, wx, wy,
                            wx + ww, wy + wh,
                            (0xC0, 0x39, 0x2B), tol=50)
        check(red > 20,
              "syntax error rendered in red (%d px)" % red)

        # Unsupported construct is an error, not
        # silently ignored.
        b.key("ctrl-w", 0.6)
        type_text(b, "a(?=b)")
        b.wait_for("regex: error at 1 code 4", 20,
                   "lookahead reported as unsupported")

        # Text field editing: a new first line that
        # then matches the pattern.
        b.key("ctrl-w", 0.6)
        type_text(b, "dave")
        b.wait_for("regex: matches 0", 20,
                   "dave not in text yet")
        b.key("tab", 0.5)
        type_text(b, "dave@x.com\n")
        b.wait_for("regex: matches 1", 20,
                   "new text line matches")
        time.sleep(0.8)
        b.screendump("regex-03-text.ppm")

        b.key("esc", 1.0)
        out = b.cmd_output("echo REGEX_ALIVE")
        check("REGEX_ALIVE" in out,
              "shell alive at the end")
        print("REGEX TEST PASSED")
        return 0
    except (RegexFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("REGEX TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
