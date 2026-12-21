#!/usr/bin/env python3
"""Business Cards test (110-app program batch 17): the
isolated Business Cards guest adds cards (one full
business card, one Japanese name typed through the
IME), searches by substring, edits a field, exports
vCard and CSV, deletes with confirmation, and the
cards survive a full reboot on the installed disk
(bizcard.txt). After the reboot it also proves vCard
import: re-importing the export adds nothing
(duplicates), and after deleting a card the import
brings it back.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 + Right x4 to the
41st tile, Enter.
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-bizcard.img")
sg.LOG = os.path.join(ROOT, "build", "boot-bizcard.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-bizcard.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-bizcard")


class BizcardFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise BizcardFailure(what)
    print("ok:", what)


def attach_mouse(b):
    """Give the settings-gui Boot the closed-loop mouse
    helpers from the appisolation harness."""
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


def open_bizcard(b):
    """Open Business Cards from the launcher (tile 41)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(6):
        b.key("down", 0.4)
    for _ in range(4):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Business Cards", 20,
               "launcher picks Business Cards")
    b.wait_for("bizcard: opened", 20, "bizcard enter hook")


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


def shot_check(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    win_w = w * 78 // 100
    win_x = (w - win_w) // 2
    avail = h - 48 - 44
    win_h = avail * 72 // 100
    win_y = (avail - win_h) // 2
    n = ai.count_whiteish(raw, w, h, win_x + 8,
                          win_y + 40, win_x + 900,
                          win_y + 430)
    check(n > 200, "bizcard renders (%d px)" % n)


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
        open_bizcard(b)
        check(b"guisess: session started for "
              b"app-bizcard.elf" in bytes(b.buf) and
              b"bizcard: isolated app started" in
              bytes(b.buf),
              "bizcard session started")
        b.wait_for("bizcard: loaded 0 cards", 20,
                   "empty start")
        shot_check(b, "bizcard-01-open.ppm")

        # Card 1: full business card.
        b.key("n", 0.6)
        type_text(b, "Yamada Taro")
        b.key("tab", 0.4)
        type_text(b, "Prism KK")
        b.key("tab", 0.4)
        type_text(b, "Sales")
        b.key("tab", 0.4)
        type_text(b, "Manager")
        b.key("tab", 0.4)
        type_text(b, "090-1234-5678")
        b.key("tab", 0.4)
        type_text(b, "yamada@example.com")
        b.key("ret", 0.8)
        b.wait_for("bizcard: added Yamada Taro", 20,
                   "card 1 added")
        check(True, "full card added")

        # Card 2: Japanese name via IME.
        b.key("n", 0.6)
        b.key("f9", 0.8)      # IME on
        type_text(b, "neko", delay=0.35)
        b.key("ret", 0.6)     # commit conversion
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.8)      # IME off
        b.key("tab", 0.4)
        type_text(b, "Neko KK")
        b.key("ret", 0.8)
        b.wait_for("bizcard: added ", 20, "card 2 added")
        check("ねこ".encode() in bytes(b.buf),
              "Japanese card name committed")
        shot_check(b, "bizcard-02-cards.ppm")

        # Search by company substring, then clear.
        b.key("slash", 0.6)
        type_text(b, "Prism")
        b.key("ret", 0.8)
        b.wait_for("bizcard: search Prism (1 shown)", 20,
                   "search narrows to one card")
        b.key("a", 0.8)
        b.wait_for("bizcard: search cleared", 20,
                   "search cleared")
        check(True, "substring search works")

        # Edit card 1's phone (selection is on it).
        b.key("up", 0.4)
        b.key("up", 0.4)
        b.key("ret", 0.6)
        for _ in range(4):
            b.key("tab", 0.35)
        b.key("9", 0.4)
        b.key("ret", 0.8)
        b.wait_for("bizcard: edited Yamada Taro", 20,
                   "edit saved")
        check(True, "phone edit saved")

        # Export vCard + CSV.
        b.key("x", 0.8)
        b.wait_for("bizcard: exported vcf 2 cards", 20,
                   "vCard export")
        b.key("c", 0.8)
        b.wait_for("bizcard: exported csv 2 cards", 20,
                   "CSV export")
        check(True, "vCard and CSV exported")

        # Add + delete with confirmation.
        b.key("n", 0.6)
        type_text(b, "Temp")
        b.key("ret", 0.8)
        b.wait_for("bizcard: added Temp", 20, "temp added")
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("bizcard: deleted Temp", 20,
                   "temp deleted")
        check(True, "delete needs confirmation, then works")

        b.key("esc", 1.0)
        out = b.cmd_output("cat bizcard.txt")
        check("Yamada Taro|Prism KK|Sales|Manager|"
              "090-1234-56789|yamada@example.com" in out
              and "ねこ" in out,
              "bizcard.txt holds both cards: %r" % out[:250])
        out = b.cmd_output("cat bizcard.vcf")
        check("BEGIN:VCARD" in out
              and "FN:Yamada Taro" in out
              and "ORG:Prism KK;Sales" in out
              and "TEL;TYPE=WORK:090-1234-56789" in out,
              "bizcard.vcf is a real vCard: %r" % out[:250])
        out = b.cmd_output("cat bizcard.csv")
        check("name,company,department,title,phone,"
              "email,address,memo" in out
              and '"Yamada Taro","Prism KK"' in out,
              "bizcard.csv rows: %r" % out[:250])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot on the same disk: cards must come back, and
    # vCard import must dedupe, then restore a deleted
    # card.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_bizcard(b)
        b.wait_for("bizcard: loaded 2 cards", 20,
                   "cards reload after reboot")
        check(True, "cards survive reboot")
        shot_check(b, "bizcard-03-reboot.ppm")

        b.key("i", 0.8)
        b.wait_for("bizcard: imported 0 dup 2 full 0", 20,
                   "import dedupes existing cards")
        b.key("up", 0.4)
        b.key("up", 0.4)
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("bizcard: deleted Yamada Taro", 20,
                   "card deleted for import test")
        b.key("i", 0.8)
        b.wait_for("bizcard: imported 1 dup 1 full 0", 20,
                   "import restores the deleted card")
        check(True, "vCard import dedupes and restores")

        b.key("esc", 1.0)
        out = b.cmd_output("cat bizcard.txt")
        check("Yamada Taro" in out and "ねこ" in out,
              "bizcard.txt intact after import: %r"
              % out[:250])
        out = b.cmd_output("echo BIZCARD_ALIVE")
        check("BIZCARD_ALIVE" in out, "shell alive at the end")
        print("BIZCARD TEST PASSED")
        return 0
    except (BizcardFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("BIZCARD TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
