#!/usr/bin/env python3
"""Hex Editor test (110-app program batch 24): the
isolated Hex Editor guest refuses a protected file
from the picker, creates hex.bin, types bytes in the
hex pane ("Hello") and the ASCII pane ("!"), inserts
and deletes a byte and undoes the delete, finds a
hex byte sequence and a text string, jumps by hex
and decimal offsets (and refuses an out-of-range
jump), moves the cursor with the mouse, saves with
the overwrite confirmation (cancelled once, then
confirmed, then confirmed again for an existing
file), and after a reboot reopens hex.bin with the
content still there.

The app has no default shortcut key (the Ctrl
letters are exhausted), so it is opened from the
launcher with the keyboard: Start button,
Down x7 + Right x5 to the 48th tile, Enter.
Save is F6 (same as the plain text editor).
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
                       "test-disk-hexedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-hexedit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-hexedit.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-hexedit")


class HexeditFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise HexeditFailure(what)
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


def open_hexedit(b):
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
        raise HexeditFailure("launcher did not open")
    for _ in range(7):
        b.key("down", 0.4)
    for _ in range(5):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Hex Editor", 20,
               "launcher picks Hex Editor")
    b.wait_for("hexedit: opened", 20,
               "hexedit enter hook")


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


def clear_input(b, n):
    for _ in range(n):
        b.key("backspace", 0.25)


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
        open_hexedit(b)
        check(b"guisess: session started for "
              b"app-hexedit.elf" in bytes(b.buf) and
              b"hexedit: isolated app started" in
              bytes(b.buf),
              "hexedit session started")
        b.wait_for("hexedit: listed ", 20,
                   "file picker listed")

        # Protected files are refused from the picker.
        b.key("ctrl-f", 0.6)
        type_text(b, "settings.txt")
        b.key("ret", 0.8)
        b.wait_for("hexedit: filter matches ", 20,
                   "filter applied")
        b.key("ret", 0.8)
        b.wait_for("hexedit: protected file refused",
                   20, "protected file refused")
        # Clear the filter again (Ctrl+F, then Ctrl+G).
        b.key("ctrl-f", 0.6)
        b.key("ctrl-g", 0.6)

        # Create hex.bin and type "Hello" as hex bytes.
        b.key("n", 0.6)
        type_text(b, "hex.bin")
        b.key("ret", 0.8)
        b.wait_for("hexedit: new hex.bin", 20,
                   "hex.bin created")
        type_text(b, "48656c6c6f")
        b.wait_for("hexedit: edit offset 0x00000004 "
                   "byte 0x6F", 20,
                   "hex digits wrote Hello")
        # ASCII pane: "!" at offset 5.
        b.key("tab", 0.6)
        b.wait_for("hexedit: pane ascii", 20,
                   "ASCII pane")
        type_text(b, "!")
        b.wait_for("hexedit: edit offset 0x00000005 "
                   "byte 0x21", 20,
                   "ASCII pane wrote !")
        b.key("tab", 0.6)
        b.wait_for("hexedit: pane hex", 20, "hex pane")

        # Insert a 00 byte at the end, edit it to 'Z',
        # delete it, then undo the delete.
        b.key("alt-i", 0.6)
        b.wait_for("hexedit: inserted byte at "
                   "0x00000006", 20, "inserted byte")
        type_text(b, "5a")
        b.wait_for("hexedit: edit offset 0x00000006 "
                   "byte 0x5A", 20, "inserted byte edited")
        b.key("left", 0.4)
        b.key("alt-d", 0.6)
        b.wait_for("hexedit: deleted byte at "
                   "0x00000006", 20, "deleted byte")
        b.key("ctrl-z", 0.6)
        b.wait_for("hexedit: undo", 20, "undo delete")

        time.sleep(1.0)
        w, h, raw = b.screendump("hexedit-01-grid.ppm")
        wx, wy, ww, wh = win_rect(w, h)
        bright = 0
        for yy in range(wy + 60, min(h, wy + 300)):
            base = yy * w * 3
            for xx in range(wx + 8, min(w, wx + 900)):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "hex grid renders (%d px)" % bright)

        # Hex search: 6C 6C ("ll") at offset 2.
        b.key("ctrl-f", 0.6)
        type_text(b, "6c 6c")
        b.key("ret", 0.8)
        b.wait_for("hexedit: found hex at 0x00000002 "
                   "count 1", 20, "hex search found ll")
        b.key("ctrl-g", 0.6)
        # Odd digit count is refused with a reason.
        b.key("ctrl-f", 0.6)
        clear_input(b, 5)
        type_text(b, "abc")
        b.key("ret", 0.8)
        b.wait_for("hexedit: search refused "
                   "(odd digits)", 20,
                   "odd hex digits refused")
        b.key("ctrl-g", 0.6)

        # Text search: "Hello" at offset 0.
        b.key("alt-t", 0.6)
        type_text(b, "Hello")
        b.key("ret", 0.8)
        b.wait_for("hexedit: found text at 0x00000000 "
                   "count 1", 20, "text search found")
        b.key("ctrl-g", 0.6)

        # Offset jump: hex, then decimal, then an
        # out-of-range refusal.
        b.key("alt-g", 0.6)
        type_text(b, "0x5")
        b.key("ret", 0.8)
        b.wait_for("hexedit: goto 0x00000005", 20,
                   "hex offset jump")
        b.key("alt-g", 0.6)
        clear_input(b, 3)
        type_text(b, "3")
        b.key("ret", 0.8)
        b.wait_for("hexedit: goto 0x00000003", 20,
                   "decimal offset jump")
        b.key("alt-g", 0.6)
        clear_input(b, 1)
        type_text(b, "999")
        b.key("ret", 0.8)
        b.wait_for("hexedit: goto refused "
                   "(out of range)", 20,
                   "out-of-range jump refused")
        b.key("ctrl-g", 0.6)

        # Mouse: click in the first grid row moves the
        # cursor (the guest logs the new offset).
        b.mouse_to(wx + 200, wy + 32 + 58 + 11)
        b.mouse_click()
        b.wait_for("hexedit: cursor 0x", 20,
                   "mouse click moved cursor")

        # Save with confirmation: cancel once, then
        # confirm the create.
        b.key("f6", 0.8)
        b.wait_for("hexedit: save confirm asked", 20,
                   "save confirmation asked")
        b.key("n", 0.6)
        b.wait_for("hexedit: save cancelled", 20,
                   "save cancelled")
        b.key("f6", 0.8)
        b.wait_for("hexedit: save confirm asked", 20,
                   "save confirmation asked again")
        b.key("y", 0.8)
        b.wait_for("hexedit: saved hex.bin bytes=7", 20,
                   "hex.bin saved")

        # Overwrite an existing file: edit byte 0 to
        # 'J', confirm the overwrite, then put 'H'
        # back and save again.
        b.key("alt-g", 0.6)
        clear_input(b, 3)
        type_text(b, "0")
        b.key("ret", 0.8)
        b.wait_for("hexedit: goto 0x00000000", 20,
                   "jump back to start")
        type_text(b, "4a")
        b.wait_for("hexedit: edit offset 0x00000000 "
                   "byte 0x4A", 20, "byte 0 edited to J")
        b.key("f6", 0.8)
        b.wait_for("hexedit: save confirm asked", 20,
                   "overwrite confirmation asked")
        b.key("y", 0.8)
        b.wait_for("hexedit: saved hex.bin bytes=7", 20,
                   "overwrite saved")
        b.key("left", 0.4)
        type_text(b, "48")
        b.wait_for("hexedit: edit offset 0x00000000 "
                   "byte 0x48", 20, "byte 0 back to H")
        b.key("f6", 0.8)
        b.key("y", 0.8)
        b.wait_for("hexedit: saved hex.bin bytes=7", 20,
                   "restored content saved")

        b.key("esc", 1.0)
        out = b.cmd_output("cat hex.bin")
        check("Hello!Z" in out,
              "hex.bin holds Hello!Z: %r" % out[:200])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot: the saved bytes must still be there and
    # reopen in the editor.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_hexedit(b)
        b.wait_for("hexedit: listed ", 20,
                   "picker after reboot")
        b.key("ctrl-f", 0.6)
        type_text(b, "hex.bin")
        b.key("ret", 0.8)
        b.wait_for("hexedit: filter matches 1", 20,
                   "hex.bin is the only match")
        b.key("ret", 0.8)
        b.wait_for("hexedit: opened hex.bin bytes=7", 20,
                   "hex.bin reopened after reboot")
        b.key("alt-t", 0.6)
        type_text(b, "Hello!Z")
        b.key("ret", 0.8)
        b.wait_for("hexedit: found text at 0x00000000 "
                   "count 1", 20,
                   "content survived reboot")
        b.key("ctrl-g", 0.6)
        time.sleep(0.8)
        b.screendump("hexedit-02-reopened.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo HEXEDIT_ALIVE")
        check("HEXEDIT_ALIVE" in out,
              "shell alive at the end")
        print("HEXEDITOR TEST PASSED")
        return 0
    except (HexeditFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("HEXEDITOR TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
