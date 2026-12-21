#!/usr/bin/env python3
"""JSON/XML Viewer test (110-app program batch 23):
the isolated guest opens with a JSON sample shown
formatted with colour-coded keys / strings / numbers,
the tree view collapses and expands, the minified
view renders, the XML sample renders with tag and
attribute colours, a syntax error is reported with
line / column and rendered in red, copy + paste
round-trips through the clipboard, saving writes a
file (with overwrite confirmation on the second
save), and the file dialog reopens it.

The app has no default shortcut key (the Ctrl
letters are exhausted), so it is opened from the
launcher with the keyboard: Start button,
Down x7 + Right x4 to the 47th tile, Enter.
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
                       "test-disk-jsonxml.img")
sg.LOG = os.path.join(ROOT, "build", "boot-jsonxml.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-jsonxml.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-jsonxml")


class JsonXmlFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise JsonXmlFailure(what)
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


def open_jsonxml(b):
    # The Start click can be lost under load; retry
    # the click a few times like regex-test.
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
        raise JsonXmlFailure("launcher did not open")
    for _ in range(7):
        b.key("down", 0.4)
    for _ in range(4):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: JSON/XML Viewer", 20,
               "launcher picks JSON/XML Viewer")
    b.wait_for("jsonxml: opened", 20, "jsonxml enter hook")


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


def right_pane(w, h):
    wx, wy, ww, wh = win_rect(w, h)
    return wx + ww * 48 // 100, wy, wx + ww, wy + wh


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
        open_jsonxml(b)
        check(b"guisess: session started for "
              b"app-jsonxml.elf" in bytes(b.buf) and
              b"jsonxml: isolated app started" in
              bytes(b.buf),
              "jsonxml session started")
        # The JSON sample is parsed and formatted on
        # open.
        b.wait_for("jsonxml: ok json nodes 20", 20,
                   "sample JSON parsed")
        time.sleep(1.0)
        w, h, raw = b.screendump("jsonxml-01-sample.ppm")
        x0, y0, x1, y1 = right_pane(w, h)
        key_blue = ai.count_near(raw, w, h, x0, y0, x1, y1,
                                 (0x2E, 0x86, 0xC1), tol=30)
        str_green = ai.count_near(raw, w, h, x0, y0, x1, y1,
                                  (0x1E, 0x84, 0x49), tol=30)
        num_orange = ai.count_near(raw, w, h, x0, y0, x1,
                                   y1, (0xD3, 0x54, 0x00),
                                   tol=30)
        check(key_blue > 100,
              "JSON keys colour-coded (%d px)" % key_blue)
        check(str_green > 100,
              "JSON strings colour-coded (%d px)"
              % str_green)
        check(num_orange > 30,
              "JSON numbers colour-coded (%d px)"
              % num_orange)

        # Tree view: collapse and expand the root.
        b.key("alt-2", 0.6)
        b.wait_for("jsonxml: view tree", 20, "tree view")
        b.wait_for("jsonxml: tree rows 12", 20,
                   "tree rows for the sample")
        b.key("tab", 0.5)  # focus the output pane
        b.key("ret", 0.6)
        b.wait_for("jsonxml: collapsed rows 1", 20,
                   "tree root collapsed")
        b.key("ret", 0.6)
        b.wait_for("jsonxml: expanded rows 12", 20,
                   "tree root expanded")
        time.sleep(0.8)
        b.screendump("jsonxml-02-tree.ppm")

        # Minified view, then back to pretty.
        b.key("alt-3", 0.6)
        b.wait_for("jsonxml: view minify", 20,
                   "minified view")
        time.sleep(0.8)
        w, h, raw = b.screendump("jsonxml-03-minify.ppm")
        x0, y0, x1, y1 = right_pane(w, h)
        num_orange = ai.count_near(raw, w, h, x0, y0, x1,
                                   y1, (0xD3, 0x54, 0x00),
                                   tol=30)
        check(num_orange > 10,
              "minified view rendered (%d px)" % num_orange)
        b.key("alt-1", 0.6)
        b.wait_for("jsonxml: view pretty", 20,
                   "pretty view again")

        # XML sample with tag / attribute colours.
        b.key("alt-x", 0.6)
        b.wait_for("jsonxml: ok xml nodes 15", 20,
                   "sample XML parsed")
        b.wait_for("jsonxml: sample xml", 20, "XML sample")
        time.sleep(0.8)
        w, h, raw = b.screendump("jsonxml-04-xml.ppm")
        x0, y0, x1, y1 = right_pane(w, h)
        tag_blue = ai.count_near(raw, w, h, x0, y0, x1, y1,
                                 (0x2E, 0x86, 0xC1), tol=30)
        attr_gold = ai.count_near(raw, w, h, x0, y0, x1, y1,
                                  (0xB7, 0x95, 0x0B), tol=30)
        check(tag_blue > 100,
              "XML tags colour-coded (%d px)" % tag_blue)
        check(attr_gold > 20,
              "XML attributes colour-coded (%d px)"
              % attr_gold)

        # Syntax error with line / column, in red.
        b.key("tab", 0.5)  # focus the input pane
        b.key("ctrl-w", 0.6)
        type_text(b, '{"a":}')
        b.wait_for("jsonxml: error line 1 col 6 code 6",
                   20, "syntax error position reported")
        time.sleep(0.8)
        w, h, raw = b.screendump("jsonxml-05-error.ppm")
        wx, wy, ww, wh = win_rect(w, h)
        red = ai.count_near(raw, w, h, wx, wy, wx + ww,
                            wy + wh, (0xC0, 0x39, 0x2B),
                            tol=50)
        check(red > 20,
              "syntax error rendered in red (%d px)" % red)

        # A small valid document; copy it, clear, and
        # paste it back through the clipboard.
        b.key("ctrl-w", 0.6)
        type_text(b, '{"x":1}')
        b.wait_for("jsonxml: ok json nodes 3", 20,
                   "small JSON parsed")
        b.key("ctrl-c", 0.6)
        b.wait_for("jsonxml: copied", 20, "result copied")
        b.key("ctrl-w", 0.6)
        b.wait_for("jsonxml: error line 1 col 1 code 1",
                   20, "cleared input is an empty error")
        b.key("ctrl-v", 0.6)
        b.wait_for("jsonxml: ok json nodes 3", 20,
                   "pasted JSON parsed")
        b.wait_for("jsonxml: pasted", 20, "paste accepted")

        # Save to a file; the second save asks for
        # overwrite confirmation.
        b.key("alt-s", 0.6)
        b.key("ret", 0.8)
        b.wait_for("jsonxml: saved output.json", 20,
                   "saved to output.json")
        b.key("alt-s", 0.6)
        b.key("ret", 0.8)  # overwrite confirmation
        b.key("ret", 0.8)  # confirm
        b.wait_for("jsonxml: saved output.json", 20,
                   "overwrite confirmed and saved")

        # Reopen it through the file dialog.
        b.key("alt-o", 0.8)
        b.wait_for("jsonxml: listed 1", 20,
                   "file dialog lists output.json")
        b.key("ret", 0.8)
        b.wait_for("jsonxml: opened file output.json", 20,
                   "file reopened from the dialog")

        b.key("esc", 1.0)
        out = b.cmd_output("cat output.json")
        check('"x": 1' in out,
              "saved file holds the formatted JSON: %r"
              % out[:120])
        out = b.cmd_output("echo JSONXML_ALIVE")
        check("JSONXML_ALIVE" in out,
              "shell alive at the end")
        print("JSONXML TEST PASSED")
        return 0
    except (JsonXmlFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("JSONXML TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
