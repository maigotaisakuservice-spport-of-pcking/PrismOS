#!/usr/bin/env python3
"""File Search test (110-app program batch 34):
the isolated File Search guest searches real VFS
names by substring with extension and size filters.
Protected files are hidden with only a count shown.
No default shortcut key, so the app is opened from
the launcher (Down x9, Right x3).
"""
import importlib.util
import os
import sys
import time

SCALE = float(os.environ.get("PRISM_TEST_DELAY_SCALE", "1"))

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
                       "test-disk-filesearch.img")
sg.LOG = os.path.join(ROOT, "build", "boot-filesearch.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-filesearch.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-filesearch")


class FileSearchFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise FileSearchFailure(what)
    print("ok:", what)


def attach_mouse(b):
    os.makedirs(SHOT_DIR, exist_ok=True)

    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        if os.path.exists(path):
            os.unlink(path)
        b.hmp("screendump %s" % path)
        # QEMU writes the PPM asynchronously; on a slow
        # runner a fixed sleep can read a half-written
        # file. Poll until the pixel data is whole.
        deadline = time.time() + 15 * SCALE
        while time.time() < deadline:
            try:
                w, h, raw = ai.read_ppm(path)
                if len(raw) >= w * h * 3:
                    return w, h, raw
            except (OSError, ai.Failure):
                pass
            time.sleep(0.2)
        raise FileSearchFailure(
            "screendump never completed")

    def mouse_click():
        b.hmp("mouse_button 1")
        time.sleep(1.2 * SCALE)
        b.hmp("mouse_button 0")
        time.sleep(0.5 * SCALE)

    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5 * SCALE)

    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)


def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")
    # The desktop (and its taskbar) comes up after the
    # welcome line; clicking before that loses the click.
    b.wait_for("desktop: ready", 60, "desktop ready")
    time.sleep(1.0 * SCALE)


def discard_stale_log(b):
    # Drop log already seen so a retry cannot pass on a
    # line an earlier attempt produced.
    for _ in range(3):
        b._pump()
    b.pos = len(b.buf)


def open_filesearch(b):
    # Blind Down/Right navigation: one dropped or extra
    # key on a slow runner picks a neighbouring app and
    # the old code then waited out the full timeout with
    # no way back. Retry the whole open from the
    # terminal instead; the pick is still verified by
    # the same log lines, so a real failure still fails
    # after the last attempt.
    for attempt in range(3):
        discard_stale_log(b)
        for _ in range(5):
            b.mouse_to(550, 776)
            b.mouse_click()
            try:
                b.wait_for("launcher: opened", 8,
                           "launcher opens")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise FileSearchFailure(
                "launcher did not open")
        for _ in range(9):
            b.key("down", 0.6)
        b.key("right", 0.7)
        b.key("right", 0.7)
        b.key("right", 0.7)
        b.key("ret", 1.0)
        try:
            b.wait_for("launcher: File Search", 15,
                       "launcher picks File Search")
            break
        except sg.SettingsGuiTestFailure:
            if attempt == 2:
                raise
            print("retry: launcher pick missed, "
                  "reopening")
            b.key("esc", 1.0)
            b.key("f1", 1.0)
    b.wait_for("filesearch: opened", 20, "enter hook")


def shell_cmd(b, cmd, timeout=30):
    # F1 returns to the terminal, but on a slow runner
    # the serial command can reach the guest before F1
    # takes effect and be swallowed there, so the echo
    # never appears. Re-send F1 and the command until
    # the echo is seen; once echoed, wait for the
    # prompt with the full timeout as before.
    for attempt in range(4):
        b.key("f1", 1.0)
        b.send(cmd)
        try:
            b.wait_for(cmd, 10, "echo of %s" % cmd)
            break
        except sg.SettingsGuiTestFailure:
            if attempt == 3:
                raise
            print("retry: shell echo missed for %r"
                  % cmd)
    start = b.pos
    b.wait_for("prismos> ", timeout,
               "prompt after %s" % cmd)
    return bytes(b.buf[start:b.pos - 9]).decode(
        "utf-8", "replace")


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
        b.cmd_output("echo hello > searchme.txt")
        b.cmd_output("echo hello world > searchme2.txt")
        b.cmd_output("echo pic > searchme.png")
        open_filesearch(b)
        b.wait_for("guisess: session started for "
                   "app-filesearch.elf", 30,
                   "filesearch session started")
        b.wait_for("filesearch: isolated app started", 30,
                   "filesearch guest running")
        b.wait_for("filesearch: scanned=", 20,
                   "initial scan logged")
        # The guest may not have drawn yet when the scan
        # log arrives on a slow runner; poll the screen
        # until it renders, with the same threshold.
        bright = 0
        deadline = time.time() + 30 * SCALE
        while True:
            w, h, raw = b.screendump(
                "filesearch-01.ppm")
            bright = 0
            for yy in range(h):
                base = yy * w * 3
                for xx in range(w):
                    i = base + xx * 3
                    if raw[i] + raw[i + 1] + raw[i + 2] \
                            > 330:
                        bright += 1
            if bright > 200 or time.time() >= deadline:
                break
            time.sleep(1.0 * SCALE)
        check(bright > 200,
              "file search renders (%d bright px)" % bright)
        # Type a query: only the three searchme files match.
        # Each key makes the guest rescan and redraw, which
        # is slow under emulation; a short interval drops
        # keys on a loaded runner and the query never
        # matches, so type slowly.
        for ch in "searchme":
            b.key(ch, 0.6)
        time.sleep(2.0 * SCALE)
        b.screendump("filesearch-02-query.ppm")
        # Tab to extension field, filter to txt.
        b.key("tab", 0.8)
        for ch in "txt":
            b.key(ch, 0.6)
        time.sleep(1.0 * SCALE)
        b.screendump("filesearch-03-ext.ppm")
        # Copy the selected name, then open in Files.
        # A single dropped key must not fail the test:
        # re-send until the guest logs the action (the
        # log line is still required, so a guest that
        # never copies/opens still fails).
        for attempt in range(3):
            b.key("ctrl-c", 0.8)
            try:
                b.wait_for("filesearch: name copied", 15,
                           "name copied")
                break
            except sg.SettingsGuiTestFailure:
                if attempt == 2:
                    raise
                print("retry: ctrl-c not logged")
        for attempt in range(3):
            b.key("ret", 1.0)
            try:
                b.wait_for("filesearch: open searchme",
                           15, "open in Files logged")
                break
            except sg.SettingsGuiTestFailure:
                if attempt == 2:
                    raise
                print("retry: open not logged")
        # Opening in Files must really start the Files
        # session, with no contained fault: the open used
        # to switch modes inside the guest turn, nesting a
        # second session turn and faulting on return.
        b.wait_for("guisess: session started for "
                   "app-files.elf", 30,
                   "files session started")
        b.wait_for("[app] files: isolated app started",
                   30, "files guest running")
        check(b"appguard" not in bytes(b.buf),
              "no contained fault while opening Files")
        time.sleep(1.0 * SCALE)
        b.screendump("filesearch-04-files.ppm")
        out = shell_cmd(b, "echo FILESEARCH_ALIVE")
        check("FILESEARCH_ALIVE" in out,
              "shell alive at the end")
        print("FILESEARCH TEST PASSED")
        return 0
    except (FileSearchFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("FILESEARCH TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure,
            FileSearchFailure) as e:
        print("FILESEARCH TEST FAILED:", e)
        sys.exit(1)
