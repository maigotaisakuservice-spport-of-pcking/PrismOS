#!/usr/bin/env python3
"""Encoding Converter test (110-app program batch 26):
the isolated Encoding Converter guest opens with the
sample text converted to Base64, converts the sample
to Shift_JIS and back (swap), to EUC-JP and back,
saves the Shift_JIS result to a file, round-trips
Base64 through copy/paste, refuses invalid Base64
with its position, converts URL percent and hex both
ways, converts newline codes LF/CRLF/CR, takes
Japanese input through the IME bridge, takes mouse
clicks on the panes and a mode chip, then reopens
the saved Shift_JIS file from the picker (a protected
file is refused), converts Shift_JIS to EUC-JP and
back, and overwrites the file after the confirmation
(and cancels once first).

Conversion results are checked through the guest's
serial log line, which carries the mode, direction,
input/output byte counts, the replacement count and
an FNV-1a hash of the output bytes, so a round trip
is proven byte for byte.

The app has no default shortcut key (the Ctrl
letters are exhausted), so it is opened from the
launcher with the keyboard: Start button,
Down x8 + Right to the 50th tile, Enter.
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
                       "test-disk-encode.img")
sg.LOG = os.path.join(ROOT, "build", "boot-encode.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-encode.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-encode")


class EncodeFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise EncodeFailure(what)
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


def open_encode(b):
    # The Start click can be lost under load (the
    # cursor pattern is invisible on the bright
    # button, so mouse_to dead-reckons); retry the
    # click a few times like diffviewer-test.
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
        raise EncodeFailure("launcher did not open")
    for _ in range(8):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Encoding Converter", 20,
               "launcher picks Encoding Converter")
    b.wait_for("encode: opened", 20, "encode enter hook")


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
        open_encode(b)
        check(b"guisess: session started for "
              b"app-encode.elf" in bytes(b.buf) and
              b"encode: isolated app started" in
              bytes(b.buf),
              "encode session started")
        # Sample text (73 B UTF-8) as Base64 (100 B).
        b.wait_for("encode: converted mode=base64 dir=0 "
                   "in=73 out=100 replaced=0 "
                   "hash=07257fc5", 20,
                   "sample converted to Base64")

        time.sleep(1.0)
        w, h, raw = b.screendump("encode-01-sample.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "sample renders (%d bright px)" % bright)

        # UTF-8 -> Shift_JIS (Alt+M x3), then swap the
        # result into the input to convert back.
        for _ in range(3):
            b.key("alt-m", 0.6)
        b.wait_for("encode: converted mode=utf8-sjis "
                   "dir=0 in=73 out=52 replaced=0 "
                   "hash=f61cb136", 20,
                   "sample converted to Shift_JIS")
        b.wait_for("encode: mode utf8-sjis", 20,
                   "mode UTF-8/Shift_JIS")
        time.sleep(0.8)
        b.screendump("encode-02-sjis.ppm")

        # Save the Shift_JIS result to a new file.
        b.key("f6", 0.8)
        b.wait_for("encode: save name asked", 20,
                   "save name prompt")
        type_text(b, "enc-sjis.txt")
        b.key("ret", 0.8)
        b.wait_for("encode: saved enc-sjis.txt bytes=52",
                   20, "Shift_JIS result saved")

        b.key("alt-w", 0.6)
        b.wait_for("encode: converted mode=utf8-sjis "
                   "dir=1 in=52 out=73 replaced=0 "
                   "hash=dc5427fe", 20,
                   "Shift_JIS converted back to UTF-8")
        b.wait_for("encode: swapped output to input", 20,
                   "swap logged")

        # EUC-JP both ways from the sample.
        b.key("alt-s", 0.6)
        b.wait_for("encode: sample", 20, "sample restored")
        for _ in range(4):
            b.key("alt-m", 0.6)
        b.wait_for("encode: converted mode=utf8-euc "
                   "dir=0 in=73 out=52 replaced=0 "
                   "hash=5226fd55", 20,
                   "sample converted to EUC-JP")
        b.wait_for("encode: mode utf8-euc", 20,
                   "mode UTF-8/EUC-JP")
        b.key("alt-w", 0.6)
        b.wait_for("encode: converted mode=utf8-euc "
                   "dir=1 in=52 out=73 replaced=0 "
                   "hash=dc5427fe", 20,
                   "EUC-JP converted back to UTF-8")

        # Base64 round trip through copy/paste.
        b.key("alt-s", 0.6)
        b.wait_for("encode: converted mode=base64 dir=0 "
                   "in=73 out=100", 20, "sample again")
        b.key("tab", 0.6)  # input -> result
        b.key("ctrl-c", 0.6)
        b.wait_for("encode: copied output bytes=100", 20,
                   "Base64 result copied")
        b.key("alt-c", 0.6)
        b.wait_for("encode: cleared", 20, "input cleared")
        b.key("ctrl-v", 0.8)
        b.wait_for("encode: pasted", 20, "paste logged")
        b.key("alt-d", 0.6)
        b.wait_for("encode: converted mode=base64 dir=1 "
                   "in=100 out=73 replaced=0 "
                   "hash=dc5427fe", 20,
                   "pasted Base64 decoded to the sample")

        # Invalid Base64 is refused with its position.
        b.key("alt-c", 0.6)
        b.wait_for("encode: cleared", 20, "cleared again")
        b.key("alt-d", 0.6)  # back to encode direction
        type_text(b, "Zm9v!")
        b.key("alt-d", 0.6)  # decode: '!' is invalid
        b.wait_for("encode: convert error mode=base64 "
                   "dir=1 pos=4", 20,
                   "invalid Base64 refused at byte 4")
        time.sleep(0.8)
        b.screendump("encode-03-error.ppm")

        # URL percent both ways.
        b.key("alt-c", 0.6)
        type_text(b, "a b+c")
        b.key("alt-m", 0.6)  # base64 -> url
        b.wait_for("encode: converted mode=url dir=0 "
                   "in=5 out=9 replaced=0 "
                   "hash=b22026f9", 20,
                   "URL percent-encoded")
        b.key("alt-w", 0.6)
        b.wait_for("encode: converted mode=url dir=1 "
                   "in=9 out=5 replaced=0 "
                   "hash=7f057668", 20,
                   "URL percent-decoded back")

        # Hex both ways.
        b.key("alt-c", 0.6)
        type_text(b, "AB")
        b.key("alt-m", 0.6)  # url -> hex
        b.wait_for("encode: converted mode=hex dir=0 "
                   "in=2 out=4 replaced=0 "
                   "hash=dbfce95c", 20, "bytes to hex")
        b.key("alt-w", 0.6)
        b.wait_for("encode: converted mode=hex dir=1 "
                   "in=4 out=2 replaced=0 "
                   "hash=2cd5218a", 20, "hex back to bytes")

        # Newline codes LF -> CRLF -> CR -> LF.
        b.key("alt-c", 0.6)
        type_text(b, "a\nb\n")
        for _ in range(4):
            b.key("alt-m", 0.6)
        b.wait_for("encode: converted mode=newline "
                   "dir=0 in=4 out=4 replaced=0 "
                   "hash=7a256dee", 20, "newlines as LF")
        b.wait_for("encode: mode newline", 20,
                   "mode newline")
        b.key("alt-d", 0.6)
        b.wait_for("encode: converted mode=newline "
                   "dir=1 in=4 out=6 replaced=0 "
                   "hash=03def838", 20, "newlines as CRLF")
        b.key("alt-d", 0.6)
        b.wait_for("encode: converted mode=newline "
                   "dir=2 in=4 out=4 replaced=0 "
                   "hash=c00554ca", 20, "newlines as CR")
        b.key("alt-d", 0.6)
        b.wait_for("encode: converted mode=newline "
                   "dir=0 in=4 out=4", 20,
                   "newlines back to LF")

        # Japanese input through the IME bridge.
        b.key("alt-c", 0.6)
        b.key("alt-m", 0.6)  # newline -> base64
        b.key("f9", 0.8)
        type_text(b, "neko", delay=0.2)
        b.key("ret", 0.6)
        b.wait_for("ime: commit", 20, "IME commit")
        b.wait_for("encode: converted mode=base64 dir=0 "
                   "in=6 out=8 replaced=0 "
                   "hash=9fe21f05", 20,
                   "IME kana converted to Base64")
        b.key("f9", 0.6)  # IME off again

        # Mouse: result pane, input pane, Base64 chip
        # (already Base64, so pick the URL chip next
        # to it instead: second chip).
        wx, wy, ww, wh = win_rect(w, h)
        b.mouse_to(wx + 200, wy + 32 + 340)
        b.mouse_click()
        b.wait_for("encode: focus output", 20,
                   "mouse click focuses the result")
        b.mouse_to(wx + 200, wy + 32 + 160)
        b.mouse_click()
        b.wait_for("encode: focus input cursor ", 20,
                   "mouse click focuses the input")
        b.mouse_to(wx + 120, wy + 32 + 58)
        b.mouse_click()
        b.wait_for("encode: mode url", 20,
                   "mouse click picks the URL chip")
        time.sleep(0.8)
        b.screendump("encode-04-mouse.ppm")

        # Picker: protected file refused, then the
        # saved Shift_JIS file opened and converted
        # Shift_JIS -> EUC-JP -> Shift_JIS.
        b.key("alt-o", 0.8)
        b.wait_for("encode: listed ", 20, "picker listed")
        b.key("ctrl-f", 0.6)
        type_text(b, "settings.txt")
        b.key("ret", 0.8)
        b.wait_for("encode: filter matches ", 20,
                   "protected filter applied")
        b.key("ret", 0.8)
        b.wait_for("encode: protected file refused", 20,
                   "protected file refused")
        b.key("ctrl-g", 0.6)
        b.wait_for("encode: open cancelled", 20,
                   "picker cancelled")
        b.key("alt-o", 0.8)
        b.wait_for("encode: listed ", 20,
                   "picker listed again")
        b.key("ctrl-f", 0.6)
        type_text(b, "enc-sjis.txt")
        b.key("ret", 0.8)
        b.wait_for("encode: filter matches 1", 20,
                   "saved file filter matches")
        b.key("ret", 0.8)
        b.wait_for("encode: opened enc-sjis.txt bytes=52",
                   20, "saved Shift_JIS file opened")
        # url -> hex -> utf8-sjis -> utf8-euc -> sjis-euc
        for _ in range(4):
            b.key("alt-m", 0.6)
        b.wait_for("encode: converted mode=sjis-euc "
                   "dir=0 in=52 out=52 replaced=0 "
                   "hash=5226fd55", 20,
                   "Shift_JIS converted to EUC-JP")
        b.wait_for("encode: mode sjis-euc", 20,
                   "mode Shift_JIS/EUC-JP")
        b.key("alt-w", 0.6)
        b.wait_for("encode: converted mode=sjis-euc "
                   "dir=1 in=52 out=52 replaced=0 "
                   "hash=f61cb136", 20,
                   "EUC-JP converted back to Shift_JIS")

        # Overwrite: cancel once, then confirm.
        b.key("f6", 0.8)
        b.wait_for("encode: save name asked", 20,
                   "save name prompt again")
        type_text(b, "enc-sjis.txt")
        b.key("ret", 0.8)
        b.wait_for("encode: save confirm asked", 20,
                   "overwrite confirmation asked")
        b.key("n", 0.6)
        b.wait_for("encode: save cancelled", 20,
                   "overwrite cancelled")
        b.key("f6", 0.8)
        b.wait_for("encode: save name asked", 20,
                   "save name prompt third time")
        type_text(b, "enc-sjis.txt")
        b.key("ret", 0.8)
        b.wait_for("encode: save confirm asked", 20,
                   "overwrite confirmation again")
        b.key("y", 0.8)
        b.wait_for("encode: saved enc-sjis.txt bytes=52",
                   20, "overwrite saved after confirmation")

        # The saved bytes are still the Shift_JIS
        # sample: clear, reopen, convert again.
        b.key("alt-c", 0.6)
        b.key("alt-o", 0.8)
        b.wait_for("encode: listed ", 20,
                   "picker listed third time")
        b.key("ctrl-f", 0.6)
        type_text(b, "enc-sjis.txt")
        b.key("ret", 0.8)
        b.wait_for("encode: filter matches 1", 20,
                   "saved file filter matches again")
        b.key("ret", 0.8)
        b.wait_for("encode: opened enc-sjis.txt bytes=52",
                   20, "saved file reopened")
        b.key("alt-d", 0.6)  # dir=1 -> dir=0
        b.wait_for("encode: converted mode=sjis-euc "
                   "dir=0 in=52 out=52 replaced=0 "
                   "hash=5226fd55", 20,
                   "saved bytes convert as before")
        time.sleep(0.8)
        b.screendump("encode-05-saved.ppm")

        b.key("esc", 1.0)
        out = b.cmd_output("echo ENCODE_ALIVE")
        check("ENCODE_ALIVE" in out,
              "shell alive at the end")
        print("ENCODE TEST PASSED")
        return 0
    except (EncodeFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("ENCODE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
