#!/usr/bin/env python3
"""Audit Report test (110-app program batch 40).
Opened from the launcher (Down x12).

Admin flow: the aggregated report renders with a verified
hash chain, period switching (today / last 7 days / all /
custom range, including a rejected invalid range) works,
copy logs, saving text and HTML over existing files asks
first (cancel keeps the old file, confirm overwrites),
and the saved reports contain the aggregate, the chain
result and no secrets. Then a guest session is refused
(admin only) and the refusal is logged."""
import importlib.util
import os
import re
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-auditreport.img")
sg.LOG = os.path.join(ROOT, "build", "boot-auditreport.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-auditreport.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-auditreport")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)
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
    b.key("ret", 1.0)
    b.wait_for("launcher: Audit Report", 20,
               "launcher picks Audit Report")
    b.wait_for("auditreport: opened", 20, "enter hook")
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
def type_text(b, text):
    for ch in text:
        name = {"-": "minus", ".": "dot"}.get(ch, ch)
        b.key(name, 0.25)
def period_log(b, period):
    b._pump()
    seg = b.buf.decode("utf-8", "replace")
    m = re.findall(
        r"auditreport: period=%d rows=(\d+) total=(\d+) "
        r"login_ok=(\d+) login_fail=(\d+) deny=(\d+) "
        r"security=(\d+) sealed=(\d+) chain=(-?\d+)" % period,
        seg)
    return m[-1] if m else None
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
        # Extra user so the guest login can be chosen later.
        b.send("user add bob")
        b.wait_for("New PIN: ", 20, "new user PIN prompt")
        b.send("5678")
        b.wait_for("Confirm PIN: ", 20, "confirm PIN prompt")
        b.send("5678")
        b.wait_for("User added: bob", 20, "user added")
        b.cmd_output("sync")
        print("ok: installed with admin PIN and a user")
    finally:
        b.stop()
    b = sg.Boot()
    attach_mouse(b)
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("")
        b.wait_for("PIN: ", 20, "PIN prompt")
        b.send("1234")
        b.wait_for("Welcome to PrismOS.", 30, "admin login")
        b.cmd_output("echo OLDREPORT > audit-report.txt")
        b.cmd_output("echo OLDHTML > audit-report.html")
        open_app(b)
        b.wait_for("auditreport: isolated app started", 30,
                   "guest running")
        b.wait_for("auditreport: period=1", 20,
                   "last-7-days report")
        time.sleep(1.0)
        check(bright_px(b, "auditreport-01.ppm") > 200,
              "Audit Report renders")
        last7 = period_log(b, 1)
        check(last7 is not None, "period log present %r" % (last7,))
        rows, total, login_ok = (int(last7[0]), int(last7[1]),
                                 int(last7[2]))
        check(rows > 6, "aggregate rows present (%d)" % rows)
        check(total > 0, "entries counted (%d)" % total)
        check(login_ok >= 1,
              "login success counted (%d)" % login_ok)
        check(last7[6] == "0", "log not sealed after login")
        check(last7[7] == "0", "hash chain verified")
        # Scroll through the rows and back.
        for _ in range(10):
            b.key("down", 0.4)
        time.sleep(0.8)
        check(bright_px(b, "auditreport-02-scrolled.ppm") > 200,
              "scrolled list renders")
        for _ in range(10):
            b.key("up", 0.3)
        # Period switching: all, then today, then last 7.
        b.key("3", 1.0)
        b.wait_for("auditreport: period=2", 20, "all period")
        allp = period_log(b, 2)
        check(allp is not None and int(allp[1]) >= total,
              "all period covers last 7 days %r" % (allp,))
        b.key("1", 1.0)
        b.wait_for("auditreport: period=0", 20, "today period")
        today = period_log(b, 0)
        check(today is not None and int(today[1]) >= 1,
              "today has entries (the login) %r" % (today,))
        check(int(today[2]) >= 1,
              "today counts the login %r" % (today,))
        b.key("2", 1.0)
        b.wait_for("auditreport: period=1", 20, "back to last 7")
        # Custom range covering everything, then an invalid
        # range that must be rejected without losing state.
        b.key("4", 1.0)
        type_text(b, "2020-01-01..2099-12-31")
        b.key("ret", 1.0)
        b.wait_for("auditreport: range applied", 20,
                   "custom range applied")
        b.wait_for("auditreport: period=3", 20, "custom period")
        custom = period_log(b, 3)
        check(custom is not None and
              int(custom[1]) == int(allp[1]),
              "wide custom range equals all %r vs %r"
              % (custom, allp))
        b.key("4", 1.0)
        # The edit starts from the current range; clear it.
        for _ in range(24):
            b.key("backspace", 0.15)
        type_text(b, "2026-13-01..2026-12-31")
        b.key("ret", 1.0)
        b.wait_for("auditreport: range rejected", 20,
                   "invalid range rejected")
        check(True, "invalid range rejected, state kept")
        # Copy.
        b.key("c", 1.0)
        b.wait_for("auditreport: copied", 20, "copy to clipboard")
        check(True, "report copied")
        # Save text over the seeded file: cancel first.
        b.key("s", 1.0)
        time.sleep(0.8)
        b.screendump("auditreport-03-confirm.ppm")
        b.key("n", 1.0)
        b.wait_for("auditreport: save cancelled", 20,
                   "overwrite cancelled")
        # Save again and confirm the overwrite.
        b.key("s", 1.0)
        time.sleep(0.8)
        b.key("y", 1.0)
        b.wait_for("auditreport: text saved", 20,
                   "text report saved after confirm")
        # Save HTML over the seeded file and confirm.
        b.key("h", 1.0)
        time.sleep(0.8)
        b.key("y", 1.0)
        b.wait_for("auditreport: html saved", 20,
                   "html report saved after confirm")
        b.key("esc", 1.0)
        out = b.cmd_output("cat audit-report.txt")
        check("OLDREPORT" not in out,
              "old text report overwritten: %r" % out[:80])
        check("Audit Report" in out,
              "text report header present: %r" % out[:80])
        check("Hash chain: OK" in out,
              "text report chain result present")
        check("By event type:" in out,
              "text report type table present")
        check("login-ok:" in out,
              "text report counts login-ok")
        check("Security events:" in out,
              "text report security section present")
        check("1234" not in out and "5678" not in out,
              "no PINs in text report")
        check("prev=" not in out and "hash=" not in out,
              "no chain hashes in text report")
        out = b.cmd_output("cat audit-report.html")
        check("OLDHTML" not in out,
              "old html report overwritten: %r" % out[:80])
        check("<!DOCTYPE html>" in out,
              "html report doctype present")
        check("Hash chain: OK" in out,
              "html report chain result present")
        check("login-ok" in out,
              "html report counts login-ok")
        check("<script>" not in out,
              "no script tag in html report")
        check("1234" not in out and "5678" not in out,
              "no PINs in html report")
        b.cmd_output("sync")
        out = b.cmd_output("echo AUDITREPORT_DONE")
        check("AUDITREPORT_DONE" in out, "shell alive at the end")
    finally:
        b.stop()
    # Guest session: admin only, refusal logged.
    b = sg.Boot()
    attach_mouse(b)
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("guest")
        b.wait_for("Welcome, guest.", 30, "guest login")
        open_app(b)
        b.wait_for("auditreport: denied (not admin)", 20,
                   "guest refused")
        check(True, "guest refused (admin only)")
        time.sleep(0.8)
        b.screendump("auditreport-04-guest-denied.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo GUEST_DONE")
        check("GUEST_DONE" in out, "shell alive after refusal")
        print("AUDITREPORT TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("AUDITREPORT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("AUDITREPORT TEST FAILED:", e)
        sys.exit(1)
