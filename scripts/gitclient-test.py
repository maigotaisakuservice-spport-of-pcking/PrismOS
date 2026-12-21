#!/usr/bin/env python3
"""Git Client test (110-app program batch 33):
the isolated Git Client guest opens the built-in
sample-repo.zip (a real repository generated on the
host by scripts/make-sample-repo.py, packed objects
plus one loose commit, packed-refs, an annotated
tag, a merge and one staged change), shows the
history, a commit detail and its diff, the status,
commits the staged change, creates a branch and a
tag, saves the repository ZIP back, refuses a
protected file and a non-repository file in the
picker, reopens the saved repository, and finds the
new commit again after a reboot.

Counts and results are checked through the guest's
serial log lines. The app has no default shortcut
key, so it is opened from the launcher with the
keyboard: Start button, Down x8 + Right x4 to the
53rd tile, Enter. Remote operations are not
implemented (credentials never reach the guest) and
the guest says so on screen.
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
                       "test-disk-gitclient.img")
sg.LOG = os.path.join(ROOT, "build", "boot-gitclient.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-gitclient.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-gitclient")


class GitclientFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise GitclientFailure(what)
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


def open_gitclient(b):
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
        raise GitclientFailure("launcher did not open")
    for _ in range(8):
        b.key("down", 0.4)
    for _ in range(4):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Git Client", 20,
               "launcher picks Git Client")
    b.wait_for("gitclient: opened", 20,
               "gitclient enter hook")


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
    # After a refusal the picker stays open with the
    # old filter; clear it instead of reopening (Esc
    # would leave the app for the terminal).
    if reopen:
        b.key("alt-o", 0.8)
        b.wait_for("gitclient: listed ", 20,
                   "picker listed")
    b.key("f", 0.5)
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
        open_gitclient(b)
        b.wait_for("guisess: session started for "
                   "app-gitclient.elf", 30,
                   "gitclient session started")
        b.wait_for("gitclient: isolated app started",
                   30, "gitclient guest running")
        # The built-in sample-repo.zip opens by
        # itself: main + feature + v1.0 + merged,
        # one pack, six commits on main.
        b.wait_for("gitclient: opened sample-repo.zip "
                   "branch=refs/heads/main refs=4 "
                   "packs=1", 20, "sample repo opened")
        b.wait_for("gitclient: history commits=6 "
                   "ref=refs/heads/main", 20,
                   "history shown")

        time.sleep(1.0)
        w, h, raw = b.screendump("gitclient-01-history.ppm")
        bright = 0
        for yy in range(h):
            base = yy * w * 3
            for xx in range(w):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "history renders (%d bright px)" % bright)

        # Newest commit detail (one changed file),
        # then its diff (one line added).
        b.key("ret", 0.8)
        b.wait_for("gitclient: commit ", 20,
                   "commit detail shown")
        b.wait_for("files=1", 20, "one changed file")
        time.sleep(0.8)
        b.screendump("gitclient-02-commit.ppm")
        b.key("ret", 0.8)
        b.wait_for("gitclient: diff src/main.txt "
                   "added=1 deleted=0", 20,
                   "diff shown")
        time.sleep(0.8)
        b.screendump("gitclient-03-diff.ppm")
        # Esc would leave the app for the terminal, so
        # go straight to the status view with Alt+S.

        # Status: one staged change (the guide), four
        # tracked files. The worktree side reads
        # through the VFS name lookup, so the exact
        # unstaged count is not asserted here.
        b.key("alt-s", 0.8)
        b.wait_for("gitclient: status staged=1 ", 20,
                   "status shown")
        b.wait_for("files=4", 20, "four tracked files")
        time.sleep(0.8)
        b.screendump("gitclient-04-status.ppm")

        # Commit the staged change.
        b.key("alt-c", 0.6)
        type_text(b, "Commit staged guide")
        b.key("ret", 0.8)
        b.wait_for("gitclient: committed ", 20,
                   "commit created")
        b.wait_for("gitclient: history commits=7",
                   20, "history grew to seven")
        b.wait_for("gitclient: status staged=0",
                   20, "nothing staged after commit")

        # Branch and tag creation.
        b.key("alt-b", 0.6)
        type_text(b, "topic")
        b.key("ret", 0.8)
        b.wait_for("gitclient: branch refs/heads/topic",
                   20, "branch created")
        b.key("alt-t", 0.6)
        type_text(b, "v2")
        b.key("ret", 0.8)
        b.wait_for("gitclient: tag refs/tags/v2", 20,
                   "tag created")

        # Save the repository ZIP back (confirmation).
        b.key("shift-s", 0.8)
        b.key("y", 0.8)
        b.wait_for("gitclient: saved bytes=", 20,
                   "repository saved")

        # Picker: protected file refused, a text file
        # refused as not a repository.
        pick_file(b, "settings.txt")
        b.wait_for("gitclient: protected file refused",
                   20, "protected file refused")
        pick_file(b, "README.txt", reopen=False)
        b.wait_for("gitclient: open refused (format)",
                   20, "non-repository file refused")

        # Reopen the saved repository: the new commit,
        # branch and tag are in the ZIP.
        pick_file(b, "sample-repo.zip", reopen=False)
        b.wait_for("gitclient: opened sample-repo.zip "
                   "branch=refs/heads/main refs=6",
                   20, "saved repository reopened")
        b.wait_for("gitclient: history commits=7", 20,
                   "seven commits after reopen")
        time.sleep(0.8)
        b.screendump("gitclient-05-reopened.ppm")

        # Mouse: click the refs pane, then the main
        # pane (focus moves; rendering must survive).
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        b.mouse_to(win_x + 80, win_y + 150)
        b.mouse_click()
        b.mouse_to(win_x + 500, win_y + 150)
        b.mouse_click()
        time.sleep(0.8)
        b.screendump("gitclient-06-mouse.ppm")

        b.key("esc", 1.0)
        out = b.cmd_output("echo GITCLIENT_ALIVE")
        check("GITCLIENT_ALIVE" in out,
              "shell alive before reboot")
    finally:
        b.stop()

    # Reboot: the saved ZIP is on disk, so the new
    # commit is still there.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_gitclient(b)
        b.wait_for("gitclient: opened sample-repo.zip "
                   "branch=refs/heads/main refs=6",
                   20, "repository after reboot")
        b.wait_for("gitclient: history commits=7", 20,
                   "seven commits after reboot")
        b.key("esc", 1.0)
        out = b.cmd_output("echo GITCLIENT_ALIVE")
        check("GITCLIENT_ALIVE" in out,
              "shell alive at the end")
        print("GITCLIENT TEST PASSED")
        return 0
    except (GitclientFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("GITCLIENT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
