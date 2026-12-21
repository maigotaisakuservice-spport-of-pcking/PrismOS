#!/usr/bin/env python3
"""Code Editor test (110-app program batch 21): the
isolated Code Editor guest creates main.c from the
file picker, types C code (indent is kept across
lines, the closing brace dedents), renders syntax
colours (keyword/string/number pixels plus the
highlight statistics the guest logs on save, which
also covers the multi-line block comment), finds
and replaces text, saves, opens a second tab with
Python code, switches tabs, refuses a protected
file from the picker, and after a reboot reopens
main.c with the replaced content still there.

The app has no default shortcut key (the Ctrl
letters are exhausted), so it is opened from the
launcher with the keyboard: Start button,
Down x7 + Right x2 to the 45th tile, Enter.
Save is F6 (same as the plain text editor).
"""
import importlib.util
import os
import re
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
                       "test-disk-codeedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-codeedit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-codeedit.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-codeedit")


class CodeeditFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise CodeeditFailure(what)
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


def open_codeedit(b):
    # The Start click can be lost under load (the
    # cursor pattern is invisible on the bright
    # button, so mouse_to dead-reckons); retry the
    # click a few times like launcher-scroll-test.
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
        raise CodeeditFailure("launcher did not open")
    for _ in range(7):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Code Editor", 20,
               "launcher picks Code Editor")
    b.wait_for("codeedit: opened", 20,
               "codeedit enter hook")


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
        open_codeedit(b)
        check(b"guisess: session started for "
              b"app-codeedit.elf" in bytes(b.buf) and
              b"codeedit: isolated app started" in
              bytes(b.buf),
              "codeedit session started")
        b.wait_for("codeedit: listed ", 20,
                   "file picker listed")

        # Create main.c and type C code. The editor
        # indents after the opening brace and keeps
        # that indent on the following lines (no
        # leading spaces are typed at all), and the
        # closing brace dedents itself.
        b.key("n", 0.6)
        type_text(b, "main.c")
        b.key("ret", 0.8)
        b.wait_for("codeedit: new main.c", 20,
                   "main.c tab created")
        type_text(b, "// demo\n")
        type_text(b, "int main(void) {\n")
        type_text(b, "int total = 42;\n")
        type_text(b, 'const char *msg = "hello";\n')
        type_text(b, "/* block\n")
        type_text(b, "comment */\n")
        type_text(b, "return total;\n")
        type_text(b, "}")
        time.sleep(1.0)
        w, h, raw = b.screendump("codeedit-01-main.ppm")
        wx, wy, ww, wh = win_rect(w, h)
        # Code area only (below header/tabs, above the
        # status lines) so button/status colours do
        # not count as syntax colours.
        wy, wh = wy + 120, 220
        wx, ww = wx + 60, 640
        # Keyword (const/return), string ("hello") and
        # number (42) colours, light or dark theme.
        kw = ai.count_near(raw, w, h, wx, wy, wx + ww,
                           wy + wh, (0x1D, 0x4E, 0xD8),
                           tol=70)
        kw += ai.count_near(raw, w, h, wx, wy, wx + ww,
                            wy + wh, (0x7A, 0xB8, 0xFF),
                            tol=70)
        st = ai.count_near(raw, w, h, wx, wy, wx + ww,
                           wy + wh, (0x15, 0x80, 0x3D),
                           tol=70)
        st += ai.count_near(raw, w, h, wx, wy, wx + ww,
                            wy + wh, (0x8C, 0xE9, 0x9A),
                            tol=70)
        num = ai.count_near(raw, w, h, wx, wy, wx + ww,
                            wy + wh, (0xB4, 0x53, 0x09),
                            tol=70)
        num += ai.count_near(raw, w, h, wx, wy, wx + ww,
                             wy + wh, (0xFF, 0xB8, 0x6B),
                             tol=70)
        check(kw > 30, "keyword colour rendered (%d px)"
              % kw)
        check(st > 30, "string colour rendered (%d px)"
              % st)
        check(num > 5, "number colour rendered (%d px)"
              % num)

        # Bracket matching: step away from the closing
        # brace and back onto it; the guest logs the
        # matching line.
        b.key("left", 0.4)
        b.key("left", 0.4)
        b.key("right", 0.4)
        b.wait_for("codeedit: bracket match line 2", 20,
                   "closing brace matches line 2")

        # Find both occurrences of "total".
        b.key("ctrl-f", 0.6)
        type_text(b, "total")
        b.key("ret", 0.8)
        b.wait_for("codeedit: find line 3 of 2", 20,
                   "find wraps to first total")
        b.key("ret", 0.8)
        b.wait_for("codeedit: find line 7 of 2", 20,
                   "find next total")
        b.key("ctrl-g", 0.6)

        # Replace all: total -> sum (2 places). The find
        # text is prefilled from the search above.
        b.key("ctrl-h", 0.6)
        b.key("ret", 0.6)
        type_text(b, "sum")
        b.key("ret", 0.8)
        b.wait_for("codeedit: replaced 2", 20,
                   "replaced both occurrences")

        # Save with F6; the guest logs highlight stats
        # (comment chars cover both comment styles,
        # including the multi-line block comment).
        b.key("f6", 0.8)
        b.wait_for("codeedit: saved main.c", 20,
                   "main.c saved")
        b.wait_for("codeedit: highlight kw=", 20,
                   "highlight stats logged")
        b.wait_for("num=", 20, "highlight stats complete")
        time.sleep(0.5)
        ms = re.findall(
            rb"highlight kw=(\d+) str=(\d+) com=(\d+) "
            rb"num=(\d+)", bytes(b.buf))
        m = ms[-1] if ms else None
        check(m is not None,
              "highlight stats parsed: %r" % (ms[-1:],))
        kw_n, str_n, com_n, num_n = (
            int(v) for v in m)
        check(kw_n > 0 and str_n >= 7 and com_n >= 20
              and num_n >= 2,
              "highlight classes present kw=%d str=%d "
              "com=%d num=%d"
              % (kw_n, str_n, com_n, num_n))

        # Second tab: Python file via the picker.
        b.key("ctrl-g", 0.6)
        b.wait_for("codeedit: listed ", 20,
                   "picker again")
        b.key("n", 0.6)
        type_text(b, "app.py")
        b.key("ret", 0.8)
        b.wait_for("codeedit: new app.py", 20,
                   "app.py tab created")
        type_text(b, "def greet(name):\n")
        type_text(b, 'return "hi " + name\n')
        b.key("f6", 0.8)
        b.wait_for("codeedit: saved app.py", 20,
                   "app.py saved")

        # Switch tabs with Alt+1 / Alt+2.
        b.key("alt-1", 0.6)
        b.wait_for("codeedit: tab 1 main.c", 20,
                   "switched to tab 1")
        b.key("alt-2", 0.6)
        b.wait_for("codeedit: tab 2 app.py", 20,
                   "switched to tab 2")

        # Protected files are refused from the picker.
        b.key("ctrl-g", 0.6)
        b.wait_for("codeedit: listed ", 20,
                   "picker for protected check")
        b.key("ctrl-f", 0.6)
        type_text(b, "settings.txt")
        b.key("ret", 0.8)
        b.wait_for("codeedit: filter matches ", 20,
                   "filter applied")
        b.key("ret", 0.8)
        b.wait_for("codeedit: protected file refused",
                   20, "protected file refused")
        # Clear the filter again (Ctrl+F, then Ctrl+G).
        b.key("ctrl-f", 0.6)
        b.key("ctrl-g", 0.6)

        b.key("esc", 1.0)
        out = b.cmd_output("cat main.c")
        check("int sum = 42;" in out
              and "return sum;" in out
              and "total" not in out,
              "main.c has replaced text: %r" % out[:300])
        check("    const char" in out
              and "    comment */" in out
              and "\r}" in out,
              "indent kept and brace dedented: %r"
              % out[:300])
        out = b.cmd_output("cat app.py")
        check("def greet(name):" in out
              and '    return "hi " + name' in out,
              "app.py saved with indent: %r" % out[:200])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot: the saved content must still be there and
    # reopen in the editor.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_codeedit(b)
        b.wait_for("codeedit: listed ", 20,
                   "picker after reboot")
        b.key("ctrl-f", 0.6)
        type_text(b, "main.c")
        b.key("ret", 0.8)
        b.wait_for("codeedit: filter matches 1", 20,
                   "main.c is the only match")
        b.key("ret", 0.8)
        b.wait_for("codeedit: opened main.c", 20,
                   "main.c reopened after reboot")
        b.key("ctrl-f", 0.6)
        type_text(b, "sum")
        b.key("ret", 0.8)
        b.wait_for("codeedit: find line 3 of 2", 20,
                   "replaced text survived reboot")
        b.key("ctrl-g", 0.6)
        time.sleep(0.8)
        b.screendump("codeedit-02-reopened.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo CODEEDIT_ALIVE")
        check("CODEEDIT_ALIVE" in out,
              "shell alive at the end")
        print("CODEEDITOR TEST PASSED")
        return 0
    except (CodeeditFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("CODEEDITOR TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
