#!/usr/bin/env python3
"""Invoicing test (110-app program batch 18): the
isolated Invoicing guest creates an invoice (client
and subject typed, date/due/tax-rate defaults kept),
adds two items (one Japanese name through the IME),
and proves the money math exactly: subtotal 30999,
tax at 10% rounded down to 3099, total 34098; then
the rate is edited to 8% and the totals become
2479 / 33478. Status cycles draft -> issued -> paid,
text and HTML exports carry the exact amounts, a
second invoice is deleted with confirmation, and
the invoice survives a full reboot on the installed
disk (invoice.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 + Right x5 to the
42nd tile, Enter.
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-invoice.img")
sg.LOG = os.path.join(ROOT, "build", "boot-invoice.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-invoice.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-invoice")


class InvoiceFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise InvoiceFailure(what)
    print("ok:", what)


def attach_mouse(b):
    """Invoicing test (110-app program batch 18): the
isolated Invoicing guest creates an invoice (client
and subject typed, date/due/tax-rate defaults kept),
adds two items (one Japanese name through the IME),
and proves the money math exactly: subtotal 30999,
tax at 10% rounded down to 3099, total 34098; then
the rate is edited to 8% and the totals become
2479 / 33478. Status cycles draft -> issued -> paid,
text and HTML exports carry the exact amounts, a
second invoice is deleted with confirmation, and
the invoice survives a full reboot on the installed
disk (invoice.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 + Right x5 to the
42nd tile, Enter.
"""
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


def open_invoice(b):
    """Invoicing test (110-app program batch 18): the
isolated Invoicing guest creates an invoice (client
and subject typed, date/due/tax-rate defaults kept),
adds two items (one Japanese name through the IME),
and proves the money math exactly: subtotal 30999,
tax at 10% rounded down to 3099, total 34098; then
the rate is edited to 8% and the totals become
2479 / 33478. Status cycles draft -> issued -> paid,
text and HTML exports carry the exact amounts, a
second invoice is deleted with confirmation, and
the invoice survives a full reboot on the installed
disk (invoice.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 + Right x5 to the
42nd tile, Enter.
"""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(6):
        b.key("down", 0.4)
    for _ in range(5):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Invoicing", 20,
               "launcher picks Invoicing")
    b.wait_for("invoice: opened", 20, "invoice enter hook")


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
    check(n > 200, "invoice renders (%d px)" % n)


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
        open_invoice(b)
        check(b"guisess: session started for "
              b"app-invoice.elf" in bytes(b.buf) and
              b"invoice: isolated app started" in
              bytes(b.buf),
              "invoice session started")
        b.wait_for("invoice: loaded 0 invoices", 20,
                   "empty start")
        shot_check(b, "invoice-01-open.ppm")

        # New invoice: client + subject; date, due and
        # the 10% tax rate keep their defaults.
        b.key("n", 0.6)
        type_text(b, "Prism KK")
        b.key("tab", 0.4)
        type_text(b, "Web work")
        b.key("tab", 0.4)   # date (today, prefilled)
        b.key("tab", 0.4)   # due (today + 30, prefilled)
        b.key("tab", 0.4)   # tax rate (10, prefilled)
        b.key("ret", 0.8)
        b.wait_for("invoice: added #1", 20, "invoice added")
        check(True, "invoice created, detail shown")

        # Item 1: Design x2 @ 15000 = 30000.
        b.key("i", 0.6)
        type_text(b, "Design")
        b.key("tab", 0.4)
        b.key("backspace", 0.4)  # qty prefilled "1"
        type_text(b, "2")
        b.key("tab", 0.4)
        type_text(b, "15000")
        b.key("ret", 0.8)
        b.wait_for("invoice: item added #1", 20,
                   "item 1 added")
        b.wait_for("invoice: totals #1 subtotal 30000 "
                   "tax 3000 total 33000", 20,
                   "totals after item 1")
        check(True, "item 1 totals exact")

        # Item 2: Japanese name, 3 @ 333 = 999.
        # Subtotal 30999, tax 10% rounded down = 3099,
        # total 34098.
        b.key("i", 0.6)
        b.key("f9", 0.8)      # IME on
        type_text(b, "neko", delay=0.35)
        b.key("ret", 0.6)     # commit conversion
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.8)      # IME off
        b.key("tab", 0.4)
        b.key("backspace", 0.4)
        type_text(b, "3")
        b.key("tab", 0.4)
        type_text(b, "333")
        b.key("ret", 0.8)
        b.wait_for("invoice: totals #1 subtotal 30999 "
                   "tax 3099 total 34098", 20,
                   "totals with rounded-down tax")
        check(True, "tax rounding (down) exact")
        shot_check(b, "invoice-02-detail.ppm")

        # Export text at 10%.
        b.key("x", 0.8)
        b.wait_for("invoice: exported txt #1", 20,
                   "text export")

        # Status: draft -> issued -> paid.
        b.key("s", 0.6)
        b.wait_for("invoice: status #1 issued", 20,
                   "status issued")
        b.key("s", 0.6)
        b.wait_for("invoice: status #1 paid", 20,
                   "status paid")
        check(True, "status cycles")

        # Edit the tax rate 10 -> 8: tax 2479,
        # total 33478. Re-export text + HTML.
        b.key("e", 0.6)
        for _ in range(4):
            b.key("tab", 0.35)
        b.key("backspace", 0.35)
        b.key("backspace", 0.35)
        type_text(b, "8")
        b.key("ret", 0.8)
        b.wait_for("invoice: edited #1", 20, "rate edited")
        b.key("x", 0.8)
        b.wait_for("invoice: totals #1 subtotal 30999 "
                   "tax 2479 total 33478", 20,
                   "totals at 8 percent")
        b.key("h", 0.8)
        b.wait_for("invoice: exported html #1", 20,
                   "HTML export")
        check(True, "rate edit + exports exact")

        # Second invoice, deleted with confirmation.
        b.key("b", 0.6)       # back to list
        b.key("n", 0.6)
        type_text(b, "Temp")
        b.key("ret", 0.8)
        b.wait_for("invoice: added #2", 20, "temp added")
        b.key("b", 0.6)
        b.key("down", 0.4)
        b.key("down", 0.4)
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("invoice: deleted #2", 20,
                   "temp deleted")
        check(True, "delete needs confirmation, then works")

        b.key("esc", 1.0)
        out = b.cmd_output("cat invoice.txt")
        check("I|1|2|" in out
              and "|8|Prism KK|Web work" in out
              and "L|1|2|15000|Design" in out
              and "L|1|3|333|" in out
              and "\u306d\u3053" in out,
              "invoice.txt rows: %r" % out[:300])
        out = b.cmd_output("cat invoice-1.txt")
        check("Subtotal: 30,999" in out
              and "Tax (8%, rounded down): 2,479" in out
              and "Total: 33,478" in out
              and "Prism KK" in out,
              "invoice-1.txt amounts: %r" % out[:300])
        out = b.cmd_output("cat invoice-1.html")
        check("Total: 33,478" in out
              and "Prism KK" in out
              and "<table>" in out,
              "invoice-1.html amounts: %r" % out[:300])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot on the same disk: the invoice and its
    # exact totals must come back.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_invoice(b)
        b.wait_for("invoice: loaded 1 invoices", 20,
                   "invoice reloads after reboot")
        check(True, "invoice survives reboot")
        b.key("ret", 0.8)     # open detail
        b.wait_for("invoice: totals #1 subtotal 30999 "
                   "tax 2479 total 33478", 20,
                   "totals intact after reboot")
        shot_check(b, "invoice-03-reboot.ppm")
        b.key("b", 0.6)
        b.key("esc", 1.0)
        out = b.cmd_output("cat invoice.txt")
        check("I|1|2|" in out and "Prism KK" in out,
              "invoice.txt intact after reboot: %r"
              % out[:300])
        out = b.cmd_output("echo INVOICE_ALIVE")
        check("INVOICE_ALIVE" in out, "shell alive at the end")
        print("INVOICE TEST PASSED")
        return 0
    except (InvoiceFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("INVOICE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
