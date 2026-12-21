#!/usr/bin/env python3
"""PDF Viewer test (110-app program batch 19): the
isolated PDF Viewer guest lists the built-in
sample.pdf, opens it (2 pages), renders page 1 for
real (white page, red rectangle, blue header band
pixels), moves to page 2 and back, zooms, jumps by
page number, follows the outline, shows extracted
text and copies it to the clipboard, adds a sticky
note (saved to the sample.pdn sidecar), and the note
survives a full reboot on the installed disk.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x7 to the 43rd tile,
Enter.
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-pdfview.img")
sg.LOG = os.path.join(ROOT, "build", "boot-pdfview.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-pdfview.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-pdfview")


class PdfviewFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise PdfviewFailure(what)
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


def open_pdfview(b):
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(7):
        b.key("down", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: PDF Viewer", 20,
               "launcher picks PDF Viewer")
    b.wait_for("pdfview: opened", 20, "pdfview enter hook")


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


def shot_check_page1(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    win_x, win_y, win_w, win_h = win_rect(w, h)
    white = ai.count_whiteish(raw, w, h, win_x + 8,
                              win_y + 40, win_x + win_w - 8,
                              win_y + win_h - 60)
    check(white > 20000,
          "page renders white paper (%d px)" % white)
    red = ai.count_near(raw, w, h, win_x, win_y,
                        win_x + win_w, win_y + win_h,
                        (217, 38, 38), tol=40)
    check(red > 500, "red rectangle drawn (%d px)" % red)
    blue = ai.count_near(raw, w, h, win_x, win_y,
                         win_x + win_w, win_y + win_h,
                         (26, 77, 179), tol=40)
    check(blue > 500, "blue header band drawn (%d px)" % blue)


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
        open_pdfview(b)
        check(b"guisess: session started for "
              b"app-pdfview.elf" in bytes(b.buf) and
              b"pdfview: isolated app started" in
              bytes(b.buf),
              "pdfview session started")
        b.wait_for("pdfview: listed 1", 20,
                   "sample.pdf listed")
        b.key("ret", 1.0)
        b.wait_for("pdfview: opened sample.pdf pages=2", 20,
                   "sample opened with 2 pages")
        shot_check_page1(b, "pdfview-01-page1.ppm")

        # Page 2 and back.
        b.key("n", 0.8)
        b.wait_for("pdfview: page 2", 20, "page 2 shown")
        time.sleep(0.8)
        w, h, raw = b.screendump("pdfview-02-page2.ppm")
        win_x, win_y, win_w, win_h = win_rect(w, h)
        white = ai.count_whiteish(raw, w, h, win_x + 8,
                                  win_y + 40,
                                  win_x + win_w - 8,
                                  win_y + win_h - 60)
        check(white > 20000,
              "page 2 renders (%d px)" % white)
        b.key("p", 0.8)
        b.wait_for("pdfview: page 1", 20, "back to page 1")

        # Zoom in and back to fit.
        b.key("shift-equal", 0.8)   # '+'
        b.wait_for("pdfview: zoom 125", 20, "zoom 125")
        b.key("0", 0.8)
        check(True, "zoom works")

        # Outline: jump to the second entry.
        b.key("o", 0.8)
        b.key("down", 0.5)
        b.key("ret", 0.8)
        b.wait_for("pdfview: page 2", 20,
                   "outline jumps to page 2")

        # Page-number jump back to 1.
        b.key("g", 0.6)
        type_text(b, "1")
        b.key("ret", 0.8)
        b.wait_for("pdfview: page 1", 20,
                   "page jump works")

        # Extracted text + clipboard copy.
        b.key("t", 0.8)
        b.wait_for("pdfview: extracted chars", 20,
                   "text extracted")
        b.key("c", 0.8)
        b.wait_for("pdfview: copied text to clipboard", 20,
                   "text copied")
        b.key("t", 0.8)

        # Sticky note on page 1.
        b.key("a", 0.8)
        type_text(b, "check this page")
        b.key("ret", 0.8)
        b.wait_for("pdfview: saved notes 1", 20,
                   "note saved to sidecar")
        shot_check_page1(b, "pdfview-03-note.ppm")

        b.key("b", 0.6)       # back to file list
        b.key("esc", 1.0)
        out = b.cmd_output("cat sample.pdn")
        check("0|check this page" in out,
              "sample.pdn sidecar row: %r" % out[:200])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot: the note must come back from the sidecar.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_pdfview(b)
        b.wait_for("pdfview: listed 1", 20,
                   "sample.pdf listed after reboot")
        b.key("ret", 1.0)
        # The guest logs the note load before the open
        # line, so wait in that order.
        b.wait_for("pdfview: loaded notes 1", 20,
                   "note reloads after reboot")
        b.wait_for("pdfview: opened sample.pdf pages=2", 20,
                   "sample reopens after reboot")
        check(True, "note survives reboot")
        shot_check_page1(b, "pdfview-04-reboot.ppm")
        b.key("b", 0.6)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PDFVIEW_ALIVE")
        check("PDFVIEW_ALIVE" in out, "shell alive at the end")
        print("PDFVIEWER TEST PASSED")
        return 0
    except (PdfviewFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PDFVIEWER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
