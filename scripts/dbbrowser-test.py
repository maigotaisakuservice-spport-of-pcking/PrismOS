#!/usr/bin/env python3
"""Database Browser test (110-app program batch 28):
the isolated Database Browser guest opens the built-in
sample.db (a real SQLite file generated on the host by
scripts/make-sample-db.py), lists its tables and view,
shows rows and the schema, filters with WHERE-style
conditions (numeric comparison and IME-committed
Japanese text), sorts, limits, hides a column, copies
a row, takes mouse clicks, refuses a protected file
and a non-database file in the picker, and reopens
sample.db from the picker.

Row counts and filter/sort/limit results are checked
through the guest's serial log lines. The app has no
default shortcut key, so it is opened from the
launcher with the keyboard: Start button,
Down x8 + Right x3 to the 52nd tile, Enter.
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
                       "test-disk-dbbrowser.img")
sg.LOG = os.path.join(ROOT, "build", "boot-dbbrowser.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-dbbrowser.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-dbbrowser")


class DbbrowserFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DbbrowserFailure(what)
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


def open_dbbrowser(b):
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
        raise DbbrowserFailure("launcher did not open")
    for _ in range(8):
        b.key("down", 0.4)
    for _ in range(3):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Database Browser", 20,
               "launcher picks Database Browser")
    b.wait_for("dbbrowser: opened", 20,
               "dbbrowser enter hook")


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
        open_dbbrowser(b)
        check(b"guisess: session started for "
              b"app-dbbrowser.elf" in bytes(b.buf) and
              b"dbbrowser: isolated app started" in
              bytes(b.buf),
              "dbbrowser session started")
        # The built-in sample.db opens by itself:
        # 3 tables, 1 index, 1 view, 13 pages of 512 B.
        b.wait_for("dbbrowser: opened sample.db "
                   "bytes=6656 tables=3 indexes=1 "
                   "views=1 pages=13 page_size=512", 20,
                   "sample.db opened")
        b.wait_for("dbbrowser: table users rows=6 "
                   "matched=6 cols=6", 20,
                   "users table shown")

        time.sleep(1.0)
        w, h, raw = b.screendump("dbbrowser-01-users.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "users table renders (%d bright px)" % bright)

        # Table list: items (WITHOUT ROWID), notes,
        # the view, then back to users.
        b.key("down", 0.6)
        b.wait_for("dbbrowser: table items rows=4 "
                   "matched=4 cols=3", 20, "items shown")
        b.key("down", 0.6)
        b.wait_for("dbbrowser: table notes rows=60 "
                   "matched=60 cols=2", 20, "notes shown")
        b.key("down", 0.6)
        b.wait_for("dbbrowser: table user_names rows=0 "
                   "cols=0", 20, "view listed, not run")
        for _ in range(3):
            b.key("up", 0.5)
        b.wait_for("dbbrowser: table users rows=6",
                   20, "back to users")

        # Schema view and back.
        b.key("alt-t", 0.6)
        b.wait_for("dbbrowser: schema users", 20,
                   "schema shown")
        time.sleep(0.8)
        b.screendump("dbbrowser-02-schema.ppm")
        b.key("alt-t", 0.6)
        b.wait_for("dbbrowser: rows users", 20,
                   "rows shown again")

        # WHERE: id = 3 (operator contains -> isnull
        # -> notnull -> eq), then age > 30.
        b.key("alt-f", 0.5)
        for _ in range(3):
            b.key("alt-k", 0.5)
        b.wait_for("dbbrowser: operator eq", 20,
                   "operator equals")
        type_text(b, "3")
        b.wait_for("dbbrowser: filter users rows=1 "
                   "matched=1 cols=6 filter=id:eq", 20,
                   "id = 3 matches one row")
        b.key("alt-c", 0.6)
        b.wait_for("dbbrowser: filter users rows=6 "
                   "matched=6", 20, "filter cleared")
        b.key("right", 0.4)
        b.key("right", 0.4)  # id -> name -> age
        for _ in range(4):
            b.key("alt-k", 0.5)  # eq -> ... -> gt
        b.wait_for("dbbrowser: operator gt", 20,
                   "operator greater-than")
        type_text(b, "30")
        b.wait_for("dbbrowser: filter users rows=3 "
                   "matched=3 cols=6 filter=age:gt", 20,
                   "age > 30 matches three rows")
        b.key("alt-c", 0.6)
        b.wait_for("dbbrowser: filter users rows=6 "
                   "matched=6", 20, "filter cleared again")

        # Sort by age: ascending, descending, off.
        b.key("alt-r", 0.6)
        b.wait_for("dbbrowser: sort users rows=6 "
                   "matched=6 cols=6 sort=age:asc", 20,
                   "sorted by age ascending")
        b.key("alt-r", 0.6)
        b.wait_for("sort=age:desc", 20,
                   "sorted by age descending")
        time.sleep(0.8)
        b.screendump("dbbrowser-03-sorted.ppm")
        b.key("alt-r", 0.6)
        b.wait_for("dbbrowser: sort users rows=6 "
                   "matched=6 cols=6", 20, "sort off")

        # Hide and show the age column; copy a row.
        b.key("alt-a", 0.6)
        b.wait_for("dbbrowser: column age hidden", 20,
                   "age column hidden")
        b.key("alt-a", 0.6)
        b.wait_for("dbbrowser: column age shown", 20,
                   "age column shown")
        b.key("ctrl-c", 0.6)
        b.wait_for("dbbrowser: copied row ", 20,
                   "row copied")

        # Japanese filter text through the IME bridge:
        # kana for "neko" matches no age value, so the
        # count drops to zero, proving the commit
        # reached the filter.
        b.key("f9", 0.8)
        type_text(b, "neko", delay=0.2)
        b.key("ret", 0.6)
        b.wait_for("ime: commit", 20, "IME commit")
        b.wait_for("dbbrowser: filter users rows=0 "
                   "matched=0", 20,
                   "IME text applied to the filter")
        b.key("f9", 0.6)
        b.key("alt-c", 0.6)
        b.wait_for("dbbrowser: filter users rows=6 "
                   "matched=6", 20,
                   "filter cleared after IME")

        # Limit on the 60-row notes table.
        b.key("tab", 0.5)  # filter -> tables
        b.key("down", 0.5)
        b.key("down", 0.6)
        b.wait_for("dbbrowser: table notes rows=60",
                   20, "notes again")
        b.key("alt-l", 0.6)
        b.wait_for("dbbrowser: limit notes rows=10 "
                   "matched=60 cols=2 limit=10", 20,
                   "limit 10 applied")
        for _ in range(4):
            b.key("alt-l", 0.5)
        b.wait_for("dbbrowser: limit notes rows=60 "
                   "matched=60 cols=2", 20,
                   "limit removed")

        # Mouse: filter line, then the table list.
        wx, wy, ww, wh = win_rect(w, h)
        b.mouse_to(wx + 300, wy + 32 + 86)
        b.mouse_click()
        b.wait_for("dbbrowser: focus filter", 20,
                   "mouse click focuses the filter")
        b.mouse_to(wx + 80, wy + 32 + 150)
        b.mouse_click()
        b.wait_for("dbbrowser: focus tables", 20,
                   "mouse click focuses the table list")
        time.sleep(0.8)
        b.screendump("dbbrowser-04-mouse.ppm")

        # Picker: protected file refused, a text file
        # refused as not a database, sample.db reopened.
        b.key("alt-o", 0.8)
        b.wait_for("dbbrowser: listed ", 20,
                   "picker listed")
        b.key("ctrl-f", 0.6)
        type_text(b, "settings.txt")
        b.key("ret", 0.8)
        b.wait_for("dbbrowser: filter matches ", 20,
                   "protected filter applied")
        b.key("ret", 0.8)
        b.wait_for("dbbrowser: protected file refused",
                   20, "protected file refused")
        b.key("ctrl-g", 0.6)
        b.wait_for("dbbrowser: open cancelled", 20,
                   "picker cancelled")
        b.key("alt-o", 0.8)
        b.wait_for("dbbrowser: listed ", 20,
                   "picker listed again")
        b.key("ctrl-f", 0.6)
        type_text(b, "README.txt")
        b.key("ret", 0.8)
        b.wait_for("dbbrowser: filter matches 1", 20,
                   "README filter matches")
        b.key("ret", 0.8)
        b.wait_for("dbbrowser: open refused (format) "
                   "README.txt", 20,
                   "non-database file refused")
        b.key("ctrl-g", 0.6)
        b.wait_for("dbbrowser: open cancelled", 20,
                   "picker cancelled after refusal")
        b.key("alt-s", 0.8)
        b.wait_for("dbbrowser: opened sample.db "
                   "bytes=6656", 20, "sample restored")
        b.key("alt-o", 0.8)
        b.wait_for("dbbrowser: listed ", 20,
                   "picker listed third time")
        b.key("ctrl-f", 0.6)
        type_text(b, "sample.db")
        b.key("ret", 0.8)
        b.wait_for("dbbrowser: filter matches 1", 20,
                   "sample filter matches")
        b.key("ret", 0.8)
        b.wait_for("dbbrowser: opened sample.db "
                   "bytes=6656 tables=3", 20,
                   "sample.db reopened from the picker")
        b.wait_for("dbbrowser: table users rows=6",
                   20, "users after reopen")
        time.sleep(0.8)
        b.screendump("dbbrowser-05-reopened.ppm")

        b.key("esc", 1.0)
        out = b.cmd_output("echo DBBROWSER_ALIVE")
        check("DBBROWSER_ALIVE" in out,
              "shell alive at the end")
        print("DBBROWSER TEST PASSED")
        return 0
    except (DbbrowserFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("DBBROWSER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
