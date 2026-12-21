#!/usr/bin/env python3
"""Authenticator test (110-app program batch 39).
Opened from the launcher (Down x11, Right x1).

Creates the vault master from the Authenticator, adds an
entry by Base32 and one by otpauth URI, refuses a hotp URI,
copies a code and verifies it against the RFC 6238 value
for the known secret (pasted into Notes, saved, read back),
deletes an entry, locks, refuses a wrong master, and after
a reboot unlocks and finds the entry still stored. The
secret and the master password must never reach the serial
log."""
import base64
import hashlib
import hmac
import importlib.util
import os
import struct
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-totpapp.img")
sg.LOG = os.path.join(ROOT, "build", "boot-totpapp.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-totpapp.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-totpapp")
SECRET_B32 = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)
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
    for _ in range(11):
        b.key("down", 0.6)
    b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Authenticator", 20, "launcher picks Authenticator")
    b.wait_for("totpapp: opened", 20, "enter hook")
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
def expected_codes(at):
    """RFC 6238 SHA-1 6-digit codes for the known secret,
    for the step at `at` and its neighbours (clock skew)."""
    key = base64.b32decode(SECRET_B32)
    out = set()
    # The OS derives UTC as RTC - tz_offset (default
    # +09:00); the sandbox RTC shows UTC wall time, so
    # the OS unix time is 9 hours behind the host's.
    at = at - 540 * 60
    for skew in (-30, 0, 30):
        ctr = (int(at) + skew) // 30
        mac = hmac.new(key, struct.pack(">Q", ctr),
                       hashlib.sha1).digest()
        off = mac[-1] & 0x0F
        val = struct.unpack(">I", mac[off:off + 4])[0] & 0x7FFFFFFF
        out.add("%06d" % (val % 1000000))
    return out
def verify_copied_code(b):
    """Copy the selected code, paste it into Notes, save,
    read note.txt back and compare with the expected code.
    Returns with the terminal focused."""
    copied_at = time.time()
    b.key("c", 1.0)
    b.wait_for("totpapp: copied (no history)", 20, "copy code")
    b.key("esc", 1.0)
    b.key("f5", 1.5)  # Notes
    b.key("ctrl-v", 1.0)
    b.key("f6", 1.0)  # save note.txt
    b.key("f1", 1.0)  # terminal
    out = b.cmd_output("cat note.txt")
    codes = expected_codes(copied_at)
    check(any(c in out for c in codes),
          "copied code matches RFC 6238 value %r in %r"
          % (sorted(codes), out[:120]))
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
        b.wait_for("guisess: session started for app-totpapp.elf", 30, "session started")
        b.wait_for("totpapp: isolated app started", 30, "guest running")
        time.sleep(1.0)
        check(bright_px(b, "totpapp-01.ppm") > 200, "Authenticator renders")
        # Create the master (shared with the Password Manager;
        # input is shell-side).
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("totpapp: created", 60, "master created")
        # Add by Base32: issuer/account/secret, Enter advances.
        b.key("n", 1.0)
        type_text(b, "Example")
        b.key("ret", 0.6)
        b.type_gui("user1")
        b.key("ret", 0.6)
        type_text(b, SECRET_B32)
        b.key("ret", 1.0)
        b.wait_for("totpapp: entry added", 60, "manual entry added")
        # Add by otpauth URI (SHA256, 8 digits).
        b.key("u", 1.0)
        type_text(b, "otpauth://totp/Other:alice?secret="
                     + SECRET_B32
                     + "&algorithm=SHA256&digits=8")
        b.key("ret", 1.0)
        b.wait_for("totpapp: entry added", 60, "URI entry added")
        time.sleep(1.5)
        b.screendump("totpapp-02.ppm")
        # A hotp URI is refused with a reason.
        b.key("u", 1.0)
        type_text(b, "otpauth://hotp/x?secret=" + SECRET_B32)
        b.key("ret", 1.0)
        b.wait_for("totpapp: add refused", 20, "hotp URI refused")
        b.key("esc", 0.4)
        # Copy the first code and verify its value.
        verify_copied_code(b)
        # Back in, delete the second entry.
        open_app(b)
        b.key("down", 0.8)
        b.key("d", 1.0)
        b.key("y", 1.0)
        b.wait_for("totpapp: entry deleted", 60, "entry deleted")
        # Lock, wrong master refused, right one opens.
        b.key("l", 1.0)
        b.wait_for("totpapp: locked", 20, "manual lock")
        b.type_gui("wrongpass9")
        b.key("ret", 1.0)
        b.wait_for("totpapp: unlock refused", 60, "wrong master refused")
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("totpapp: unlocked", 60, "unlock with right master")
        b.screendump("totpapp-03.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo TOTPAPP_ALIVE")
        check("TOTPAPP_ALIVE" in out, "shell alive before reboot")
    finally:
        b.stop()
    # Reboot: the entry must still be stored (encrypted).
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_app(b)
        b.wait_for("totpapp: isolated app started", 30, "guest running after reboot")
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("totpapp: unlocked", 60, "unlock after reboot")
        time.sleep(1.0)
        b.screendump("totpapp-04.ppm")
        verify_copied_code(b)
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check(SECRET_B32 not in seg, "secret never logged")
        check("masterpass1" not in seg, "master password never logged")
        check("otpauth://" not in seg, "URI never logged")
        out = b.cmd_output("echo TOTPAPP_DONE")
        check("TOTPAPP_DONE" in out, "shell alive at the end")
        print("TOTPAPP TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("TOTPAPP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("TOTPAPP TEST FAILED:", e)
        sys.exit(1)
