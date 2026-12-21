#!/usr/bin/env python3
"""Packet Analyzer test (110-app program batch 30):
the isolated Packet Analyzer guest opens the built-in
sample.pcap (a real capture generated on the host by
scripts/make-sample-pcap.py: ARP, DNS, a TCP
handshake, HTTP, a TLS ClientHello, ICMP, DHCP, an
IPv6 DNS query and a VLAN frame, all with correct
checksums), lists the packets, selects packets,
applies display filters, shows protocol statistics,
copies a packet summary, refuses a protected file
and a non-capture file in the picker, and reopens
sample.pcap from the picker.

Counts and results are checked through the guest's
serial log lines. The app has no default shortcut
key, so it is opened from the launcher with the
keyboard: Start button, Down x8 + Right x5 to the
54th tile, Enter. Live capture is not implemented
(no raw-frame delegation path to the guest) and the
guest says so on screen.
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
                       "test-disk-pcapview.img")
sg.LOG = os.path.join(ROOT, "build", "boot-pcapview.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-pcapview.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-pcapview")


class PcapviewFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise PcapviewFailure(what)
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


def open_pcapview(b):
    # The Start click can be lost under load (the
    # cursor pattern is invisible on the bright
    # button, so mouse_to dead-reckons); retry the
    # click a few times like dbbrowser-test.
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
        raise PcapviewFailure("launcher did not open")
    for _ in range(8):
        b.key("down", 0.4)
    for _ in range(5):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Packet Analyzer", 20,
               "launcher picks Packet Analyzer")
    b.wait_for("pcapview: opened", 20,
               "pcapview enter hook")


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


def pick_file(b, name, reopen=True):
    # After a refusal the picker stays open; clear the
    # old filter instead of reopening (Esc would leave
    # the app for the terminal).
    if reopen:
        b.key("alt-o", 0.8)
        b.wait_for("pcapview: listed ", 20,
                   "picker listed")
    b.key("tab", 0.5)
    for _ in range(24):
        b.key("backspace", 0.05)
    type_text(b, name)
    b.key("ret", 0.6)
    b.key("ret", 0.8)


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
        open_pcapview(b)
        b.wait_for("guisess: session started for "
                   "app-pcapview.elf", 30,
                   "pcapview session started")
        b.wait_for("pcapview: isolated app started",
                   30, "pcapview guest running")
        # The built-in sample.pcap opens by itself:
        # sixteen packets over Ethernet.
        b.wait_for("pcapview: opened sample.pcap "
                   "packets=16 kept=16", 20,
                   "sample capture opened")
        b.wait_for("pcapview: selected #1 ARP", 20,
                   "first packet selected")

        time.sleep(1.0)
        w, h, raw = b.screendump("pcapview-01-list.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "packet list renders (%d bright px)" % bright)

        # Walk to the DNS query and the HTTP request.
        b.key("down", 0.5)
        b.key("down", 0.5)
        b.wait_for("pcapview: selected #3 DNS", 20,
                   "DNS query selected")
        for _ in range(5):
            b.key("down", 0.4)
        b.wait_for("pcapview: selected #8 HTTP", 20,
                   "HTTP request selected")
        time.sleep(0.8)
        b.screendump("pcapview-02-http.ppm")

        # Display filter: DNS only, then port 80,
        # then clear.
        b.key("alt-f", 0.6)
        type_text(b, "dns")
        b.wait_for("pcapview: filter matched=3 expr=dns",
                   20, "dns filter matches three")
        b.key("alt-c", 0.6)
        b.wait_for("pcapview: filter matched=16 "
                   "expr=(none)", 20, "filter cleared")
        b.key("alt-f", 0.6)
        type_text(b, "port 80")
        b.wait_for("pcapview: filter matched=6 "
                   "expr=port 80", 20,
                   "port filter matches six")
        b.key("alt-c", 0.6)
        b.wait_for("pcapview: filter matched=16",
                   20, "filter cleared again")
        time.sleep(0.8)
        b.screendump("pcapview-03-filter.ppm")

        # Statistics view and summary copy.
        b.key("alt-s", 0.8)
        b.wait_for("pcapview: stats total=16", 20,
                   "statistics shown")
        b.wait_for("dns=3 http=2", 20,
                   "protocol counts in statistics")
        time.sleep(0.8)
        b.screendump("pcapview-04-stats.ppm")
        b.key("alt-s", 0.6)
        b.key("ctrl-c", 0.6)
        b.wait_for("pcapview: summary copied", 20,
                   "summary copied")

        # Picker: protected file refused, a text file
        # refused as not a capture.
        pick_file(b, "settings.txt")
        b.wait_for("pcapview: protected file refused",
                   20, "protected file refused")
        pick_file(b, "README.txt", reopen=False)
        b.wait_for("pcapview: open refused (format)",
                   20, "non-capture file refused")

        # Reopen the sample capture from the picker.
        pick_file(b, "sample.pcap", reopen=False)
        b.wait_for("pcapview: opened sample.pcap "
                   "packets=16", 20,
                   "sample capture reopened")
        time.sleep(0.8)
        b.screendump("pcapview-05-reopened.ppm")

        # Mouse: click a packet row, then the filter
        # row (focus moves; rendering must survive).
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        b.mouse_to(win_x + 200, win_y + 190)
        b.mouse_click()
        b.mouse_to(win_x + 300, win_y + 110)
        b.mouse_click()
        b.wait_for("pcapview: focus filter", 20,
                   "filter focus by mouse")
        time.sleep(0.8)
        b.screendump("pcapview-06-mouse.ppm")

        b.key("esc", 1.0)
        out = b.cmd_output("echo PCAPVIEW_ALIVE")
        check("PCAPVIEW_ALIVE" in out,
              "shell alive at the end")
        print("PCAPVIEW TEST PASSED")
        return 0
    except (PcapviewFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PCAPVIEW TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, PcapviewFailure) as e:
        print("PCAPVIEW TEST FAILED:", e)
        sys.exit(1)
