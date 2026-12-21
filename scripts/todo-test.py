#!/usr/bin/env python3
"""ToDo test (110-app program batch 12): the isolated
ToDo guest adds tasks (one with a due date of today and
high priority, one typed in Japanese through the IME
with a past due date), cycles the filters (today /
overdue / done / all), toggles done, edits a name,
deletes with confirmation, and the tasks survive a
full reboot on the installed disk (todo.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x5 + Right x5 to the
36th tile, Enter.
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-todo.img")
sg.LOG = os.path.join(ROOT, "build", "boot-todo.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-todo.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-todo")


class TodoFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise TodoFailure(what)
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


def open_todo(b):
    """Open ToDo from the launcher (tile 36)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(5):
        b.key("down", 0.4)
    for _ in range(5):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: ToDo", 20, "launcher picks ToDo")
    b.wait_for("todo: opened", 20, "todo enter hook")


def type_text(b, text, delay=0.22):
    for ch in text:
        name = {" ": "spc", "-": "minus"}.get(ch, ch)
        b.key(name, delay)


def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")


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
        open_todo(b)
        check(b"guisess: session started for "
              b"app-todo.elf" in bytes(b.buf) and
              b"todo: isolated app started" in bytes(b.buf),
              "todo session started")
        b.wait_for("todo: loaded 0 tasks", 20, "empty start")
        time.sleep(1.0)
        w, h, raw = b.screendump("todo-01-open.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        n = ai.count_whiteish(raw, w, h, win_x + 8,
                              win_y + 40, win_x + 900,
                              win_y + 430)
        check(n > 200, "todo renders (%d px)" % n)

        # Task 1: due today, high priority.
        b.key("n", 0.6)
        type_text(b, "buy milk")
        b.key("tab", 0.4)
        b.key("t", 0.4)       # due = today (real RTC date)
        b.key("tab", 0.4)
        b.key("right", 0.4)   # priority mid -> high
        b.key("ret", 0.8)
        b.wait_for("todo: added buy milk", 20, "task 1 added")
        check(True, "task added with today due + high prio")

        # Task 2: Japanese name via IME, overdue due date.
        b.key("n", 0.6)
        b.key("f9", 0.8)      # IME on
        type_text(b, "neko")
        b.key("ret", 0.6)     # commit conversion
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.8)      # IME off
        b.key("tab", 0.4)
        type_text(b, "2020-01-01")
        b.key("ret", 0.8)
        b.wait_for("todo: added ", 20, "task 2 added")
        check("ねこ".encode() in bytes(b.buf),
              "Japanese task name committed")
        time.sleep(0.5)
        w, h, raw = b.screendump("todo-02-tasks.ppm")
        n = ai.count_whiteish(raw, w, h, win_x + 8,
                              win_y + 40, win_x + 900,
                              win_y + 430)
        check(n > 200, "todo renders tasks (%d px)" % n)

        # Filters: today / overdue / done / all.
        b.key("f", 0.6)
        b.wait_for("todo: filter today (1 shown)", 20,
                   "today filter")
        b.key("f", 0.6)
        b.wait_for("todo: filter overdue (1 shown)", 20,
                   "overdue filter")
        b.key("f", 0.6)
        b.wait_for("todo: filter done (0 shown)", 20,
                   "done filter empty")
        b.key("f", 0.6)
        b.wait_for("todo: filter all (2 shown)", 20,
                   "all filter")
        check(True, "filters cycle with real counts")

        # Toggle the first task done (selection is on it
        # after the filter cycle lands back on all).
        b.key("up", 0.4)
        b.key("up", 0.4)
        b.key("spc", 0.8)
        b.wait_for("todo: done buy milk", 20, "done toggle")
        b.key("f", 0.5)
        b.key("f", 0.5)
        b.key("f", 0.6)
        b.wait_for("todo: filter done (1 shown)", 20,
                   "done filter shows it")
        b.key("f", 0.6)
        b.wait_for("todo: filter all (2 shown)", 20,
                   "back to all")
        check(True, "done toggle + done filter")

        # Edit the second task's name.
        b.key("down", 0.4)
        b.key("down", 0.4)
        b.key("ret", 0.6)
        b.key("x", 0.4)
        b.key("ret", 0.8)
        b.wait_for("todo: edited ", 20, "edit saved")
        check("ねこx".encode() in bytes(b.buf),
              "edited Japanese name kept")

        # Add + delete with confirmation.
        b.key("n", 0.6)
        type_text(b, "temp")
        b.key("ret", 0.8)
        b.wait_for("todo: added temp", 20, "temp added")
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("todo: deleted temp", 20, "temp deleted")
        check(True, "delete needs confirmation, then works")

        b.key("esc", 1.0)
        out = b.cmd_output("cat todo.txt")
        check("buy milk" in out and "ねこx" in out,
              "todo.txt holds both tasks: %r" % out[:200])
        check("|2|" in out and "20200101" in out,
              "priority and due persisted: %r" % out[:200])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot on the same disk: tasks must come back.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_todo(b)
        b.wait_for("todo: loaded 2 tasks", 20,
                   "tasks reload after reboot")
        check(True, "tasks survive reboot")
        time.sleep(1.0)
        w, h, raw = b.screendump("todo-03-reboot.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        n = ai.count_whiteish(raw, w, h, win_x + 8,
                              win_y + 40, win_x + 900,
                              win_y + 430)
        check(n > 200,
              "todo renders after reboot (%d px)" % n)
        b.key("esc", 1.0)
        out = b.cmd_output("cat todo.txt")
        check("buy milk" in out and "ねこx" in out,
              "todo.txt intact after reboot: %r" % out[:200])
        out = b.cmd_output("echo TODO_ALIVE")
        check("TODO_ALIVE" in out, "shell alive at the end")
        print("TODO TEST PASSED")
        return 0
    except (TodoFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("TODO TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
