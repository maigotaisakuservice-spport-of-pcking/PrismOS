#!/usr/bin/env python3
"""PDF Editor test (110-app program batch 20): the
isolated PDF Editor guest loads the built-in
sample.pdf, merges its pages twice (4 output pages),
rotates and stamps the first page, reorders, deletes
one page, writes edited.pdf (3 pages), asks before
overwriting it, then splits out a single page into
split.pdf. Finally the PDF Viewer opens both outputs
for real: edited.pdf shows 3 pages with the red stamp
border rendered, split.pdf shows 1 page.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x7 + Right to the
44th tile, Enter. The PDF Viewer is tile 43 (Down x7).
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-pdfedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-pdfedit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-pdfedit.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-pdfedit")


class PdfeditFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise PdfeditFailure(what)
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


def open_launcher_tile(b, downs, rights, name, hook):
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(downs):
        b.key("down", 0.4)
    for _ in range(rights):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: " + name, 20,
               "launcher picks " + name)
    b.wait_for(hook, 20, name + " enter hook")


def type_text(b, text, delay=0.22):
    names = {" ": "spc", "-": "minus", ".": "dot",
             "@": "shift-2"}
    for ch in text:
        if ch in names:
            b.key(names[ch], delay)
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
        open_launcher_tile(b, 7, 1, "PDF Editor",
                           "pdfedit: opened")
        check(b"guisess: session started for "
              b"app-pdfedit.elf" in bytes(b.buf) and
              b"pdfedit: isolated app started" in
              bytes(b.buf),
              "pdfedit session started")
        b.wait_for("pdfedit: listed 1", 20,
                   "sample.pdf listed")

        # Load sample.pdf: both pages are added.
        b.key("ret", 1.0)
        b.wait_for("pdfedit: loaded sample.pdf pages=2", 20,
                   "sample loaded with 2 pages")
        b.wait_for("pdfedit: entries 2", 20,
                   "2 output pages after load")

        # Merge: add the same document's pages again.
        b.key("b", 0.6)
        b.key("ret", 1.0)
        b.wait_for("pdfedit: entries 4", 20,
                   "merged to 4 output pages")

        # Rotate + stamp the first page.
        b.key("r", 0.6)
        b.wait_for("pdfedit: rotate 90", 20,
                   "first page rotated 90")
        b.key("t", 0.6)
        type_text(b, "COPY")
        b.key("ret", 0.8)
        b.wait_for("pdfedit: stamp set", 20, "stamp set")

        # Reorder down and back up.
        b.key("d", 0.6)
        b.wait_for("pdfedit: moved page down", 20,
                   "page moved down")
        b.key("u", 0.6)
        b.wait_for("pdfedit: moved page up", 20,
                   "page moved up")

        # Delete the last page: 4 -> 3 pages.
        for _ in range(3):
            b.key("down", 0.4)
        b.key("x", 0.6)
        b.wait_for("pdfedit: deleted page", 20,
                   "page deleted")
        b.wait_for("pdfedit: entries 3", 20,
                   "3 output pages after delete")
        time.sleep(0.8)
        b.screendump("pdfedit-01-pages.ppm")
        check(True, "editor page list shown")

        # Write edited.pdf (default name).
        b.key("w", 0.6)
        b.key("ret", 1.0)
        b.wait_for("pdfedit: wrote edited.pdf pages=3", 20,
                   "edited.pdf written with 3 pages")

        # Overwriting asks first; cancel once, then accept.
        b.key("w", 0.6)
        b.key("ret", 0.8)
        b.wait_for("pdfedit: overwrite confirmation", 20,
                   "overwrite asks for confirmation")
        b.key("n", 0.6)
        b.wait_for("pdfedit: overwrite cancelled", 20,
                   "overwrite cancelled")
        b.key("w", 0.6)
        b.key("ret", 0.8)
        b.wait_for("pdfedit: overwrite confirmation", 20,
                   "overwrite asks again")
        b.key("y", 1.0)
        b.wait_for("pdfedit: wrote edited.pdf pages=3", 20,
                   "edited.pdf overwritten after confirm")

        # Split: keep only page 2, write split.pdf.
        b.key("s", 0.6)
        type_text(b, "2")
        b.key("ret", 0.8)
        b.wait_for("pdfedit: entries 1", 20,
                   "split keeps 1 page")
        b.key("w", 0.6)
        for _ in range(10):
            b.key("backspace", 0.25)
        type_text(b, "split.pdf")
        b.key("ret", 1.0)
        b.wait_for("pdfedit: wrote split.pdf pages=1", 20,
                   "split.pdf written with 1 page")

        b.key("esc", 1.0)
        out = b.cmd_output("ls")
        check("edited.pdf" in out and "split.pdf" in out,
              "outputs exist in VFS: %r" % out[:300])
        b.cmd_output("sync")

        # Verify both outputs in the PDF Viewer.
        open_launcher_tile(b, 7, 0, "PDF Viewer",
                           "pdfview: opened")
        b.wait_for("pdfview: listed 3", 20,
                   "viewer lists 3 PDFs")
        seen = {}
        for i in range(3):
            if i > 0:
                b.key("down", 0.4)
            b.key("ret", 1.0)
            b.wait_for("pdfview: opened ", 20,
                       "viewer opens a document")
            time.sleep(0.5)
            tail = bytes(b.buf[b.pos:b.pos + 80])
            m = re.match(rb"([\w.\-]+) pages=(\d+)", tail)
            check(m is not None,
                  "viewer open line parsed: %r" % tail[:60])
            name = m.group(1).decode()
            seen[name] = int(m.group(2))
            print("ok: viewer opened %s pages=%s"
                  % (name, m.group(2).decode()))
            if name == "edited.pdf":
                time.sleep(1.0)
                w, h, raw = b.screendump(
                    "pdfedit-02-edited.ppm")
                win_x, win_y, win_w, win_h = win_rect(w, h)
                white = ai.count_whiteish(
                    raw, w, h, win_x + 8, win_y + 40,
                    win_x + win_w - 8, win_y + win_h - 60)
                check(white > 20000,
                      "edited.pdf renders white paper "
                      "(%d px)" % white)
                red = ai.count_near(
                    raw, w, h, win_x, win_y,
                    win_x + win_w, win_y + win_h,
                    (217, 38, 38), tol=60)
                check(red > 200,
                      "stamp border rendered red "
                      "(%d px)" % red)
                # Page through all 3 merged pages.
                b.key("n", 0.8)
                b.wait_for("pdfview: page 2", 20,
                           "edited page 2 shown")
                b.key("n", 0.8)
                b.wait_for("pdfview: page 3", 20,
                           "edited page 3 shown")
            b.key("b", 0.6)
        check(seen.get("edited.pdf") == 3,
              "edited.pdf has 3 pages in viewer: %r" % seen)
        check(seen.get("split.pdf") == 1,
              "split.pdf has 1 page in viewer: %r" % seen)
        check(seen.get("sample.pdf") == 2,
              "sample.pdf untouched with 2 pages: %r" % seen)

        b.key("esc", 1.0)
        out = b.cmd_output("echo PDFEDIT_ALIVE")
        check("PDFEDIT_ALIVE" in out, "shell alive at the end")
        print("PDFEDITOR TEST PASSED")
        return 0
    except (PdfeditFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PDFEDITOR TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
