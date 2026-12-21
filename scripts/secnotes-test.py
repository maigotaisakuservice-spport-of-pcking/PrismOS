#!/usr/bin/env python3
"""Secret Notes test (110-app program batch 40, 50/110).
Opened from the launcher (Down x12, Right x1).

Creates the shared master from Secret Notes, adds two
notes (one with a multi-line body) and one with a
Japanese title through the IME (F9), searches by a
body-only word, copies the body through the no-history
clipboard path and verifies the pasted text, edits a
note, deletes one, locks, refuses a wrong master, and
after a reboot unlocks and finds the notes still stored.
The master password, titles and bodies must never reach
the serial log, and the stored file must not contain the
plaintext."""
import importlib.util
import os
import sys
import time
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, HERE)
def _load(name, fname):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod
ai = _load("appisolation_test", "appisolation-test.py")
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build", "test-disk-secnotes.img")
sg.LOG = os.path.join(ROOT, "build", "boot-secnotes.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-secnotes.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-secnotes")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)
_KEYMAP = {
    " ": "spc", "-": "minus", ".": "dot", ",": "comma",
    "/": "slash", "_": "shift-minus",
}
def type_text(b, text, delay=0.14):
    for ch in text:
        if ch in _KEYMAP:
            b.key(_KEYMAP[ch], delay)
        elif ch.isupper():
            b.key("shift-" + ch.lower(), delay)
        else:
            b.key(ch, delay)
def attach_mouse(b):
    os.makedirs(SHOT_DIR, exist_ok=True)
    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click():
        b.hmp("mouse_button 1"); time.sleep(1.2)
        b.hmp("mouse_button 0"); time.sleep(0.5)
    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy)); time.sleep(0.5)
    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)
def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")
def open_app(b):
    for _ in range(3):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8, "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")
    for _ in range(12):
        b.key("down", 0.6)
    b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Secret Notes", 20, "launcher picks Secret Notes")
    b.wait_for("secnotes: opened", 20, "enter hook")
def bright_px(b, name):
    w, h, raw = b.screendump(name)
    n = 0
    for yy in range(h):
        base = yy * w * 3
        for xx in range(w):
            i = base + xx * 3
            if raw[i] + raw[i+1] + raw[i+2] > 330:
                n += 1
    return n
def add_note(b, title, body_lines):
    b.key("n", 1.0)
    type_text(b, title)
    b.key("ret", 0.6)
    for i, line in enumerate(body_lines):
        if i:
            b.key("ret", 0.4)
        type_text(b, line)
    b.key("ctrl-s", 1.0)
    b.wait_for("secnotes: note added", 60, "note added")
def verify_copied_body(b, needle):
    """Copy the selected note body, paste it into Notes,
    save, read note.txt back. Returns at the terminal.
    The caller must be in the list with the note selected."""
    b.key("c", 1.0)
    b.wait_for("secnotes: copied (no history)", 20, "copy body")
    b.key("esc", 1.0)
    b.key("f5", 1.5)  # Notes
    b.key("ctrl-v", 1.0)
    b.key("f6", 1.0)  # save note.txt
    b.key("f1", 1.0)  # terminal
    out = b.cmd_output("cat note.txt")
    check(needle in out, "copied body %r in %r" % (needle, out[:160]))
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
        b.wait_for("guisess: session started for app-secnotes.elf", 30, "session started")
        b.wait_for("secnotes: isolated app started", 30, "guest running")
        time.sleep(1.0)
        check(bright_px(b, "secnotes-01.ppm") > 200, "Secret Notes renders")
        # Create the master (shared with the Password Manager;
        # input is shell-side).
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("secnotes: created", 60, "master created")
        # Two notes; the first body has two lines.
        add_note(b, "Alpha note",
                 ["secret body xyzzy", "second line here"])
        add_note(b, "Beta note", ["another secret body"])
        # A Japanese title through the IME (F9): romaji
        # "neko" commits as kana on Enter, a second Enter
        # moves to the body.
        b.key("n", 1.0)
        b.key("f9", 0.8)
        type_text(b, "neko", 0.22)
        b.key("ret", 0.8)
        b.wait_for("ime: commit", 20, "IME commit in title")
        b.key("f9", 0.8)
        b.key("ret", 0.6)
        type_text(b, "ime note body")
        b.key("ctrl-s", 1.0)
        b.wait_for("secnotes: note added", 60, "IME note added")
        time.sleep(1.0)
        b.screendump("secnotes-02.ppm")
        # Nothing secret may have reached the serial log.
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("masterpass1" not in seg, "master never logged")
        check("xyzzy" not in seg, "body never logged")
        check("Alpha note" not in seg, "title never logged")
        # Search by a body-only word, view, copy, verify.
        b.key("slash", 1.0)
        type_text(b, "xyzzy")
        b.key("ret", 0.8)   # end search, keep the filter
        b.key("ret", 1.0)   # view the matching note
        time.sleep(1.0)
        b.screendump("secnotes-03.ppm")
        b.key("esc", 1.0)   # back to the list
        verify_copied_body(b, "secret body xyzzy")
        # Back in (still unlocked), clear the search, edit
        # the first note's body, delete the second note.
        open_app(b)
        b.key("x", 0.8)
        b.key("e", 1.0)
        b.key("tab", 0.6)   # title -> body
        type_text(b, " edited")
        b.key("ctrl-s", 1.0)
        b.wait_for("secnotes: note edited", 60, "note edited")
        b.key("down", 0.8)
        b.key("d", 1.0)
        b.key("y", 1.0)
        b.wait_for("secnotes: note deleted", 60, "note deleted")
        # Lock, wrong master refused, right one opens.
        b.key("l", 1.0)
        b.wait_for("secnotes: locked", 20, "manual lock")
        b.type_gui("wrongpass9")
        b.key("ret", 1.0)
        b.wait_for("secnotes: unlock refused", 60, "wrong master refused")
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("secnotes: unlocked", 60, "unlock with right master")
        b.screendump("secnotes-04.ppm")
        b.key("esc", 1.0)
        # The stored file must not contain the plaintext.
        out = b.cmd_output("cat secnotes.dat")
        check("xyzzy" not in out, "no plaintext body on disk")
        check("Alpha" not in out, "no plaintext title on disk")
        check("PRSMNOTE" in out, "sealed container on disk")
        out = b.cmd_output("echo SECNOTES_ALIVE")
        check("SECNOTES_ALIVE" in out, "shell alive before reboot")
    finally:
        b.stop()
    # Reboot: the notes must still be stored (encrypted),
    # the deleted one gone, the edit kept.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_app(b)
        b.wait_for("secnotes: isolated app started", 30, "guest running after reboot")
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("secnotes: unlocked", 60, "unlock after reboot")
        time.sleep(1.0)
        b.screendump("secnotes-05.ppm")
        verify_copied_body(b, "second line here edited")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("masterpass1" not in seg, "master never logged after reboot")
        check("Alpha note" not in seg, "title never logged after reboot")
        out = b.cmd_output("echo SECNOTES_DONE")
        check("SECNOTES_DONE" in out, "shell alive at the end")
        print("SECNOTES TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("SECNOTES TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("SECNOTES TEST FAILED:", e)
        sys.exit(1)
