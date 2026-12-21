#!/usr/bin/env python3
"""Calculator test (110-app program batch 8): the
isolated Calculator guest evaluates fixed-point decimal
expressions typed on the keyboard (parentheses,
percent, square root), reports division by zero as an
error instead of a wrong answer, and keeps a history.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x5 + Right to the
32nd tile, Enter.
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


class CalcFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise CalcFailure(what)
    print("ok:", what)


def open_calculator(b):
    """Open Calculator from the launcher (tile 32)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20)
    for _ in range(5):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Calculator", 20)
    # The enter hook logs on every open; the session
    # itself only starts once (later opens resume it).
    b.wait_for("calculator: opened", 20)


# QEMU sendkey names for the characters we type.
KEYS = {
    "+": "shift-equal",
    "*": "shift-8",
    "(": "shift-9",
    ")": "shift-0",
    "%": "shift-5",
    ".": "dot",
    "-": "minus",
    "/": "slash",
    "=": "equal",
}


def type_expr(b, expr):
    for ch in expr:
        b.key(KEYS.get(ch, ch), 0.25)


def main():
    os.chdir(ROOT)
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        w, h, raw = b.screendump("calc-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x
        cy0 = win_y + 32

        open_calculator(b)
        check(b"guisess: session started for "
              b"app-calculator.elf" in bytes(b.buf) and
              b"calculator: isolated app started" in
              bytes(b.buf),
              "calculator session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("calc-01-open.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "calculator renders display and buttons "
              "(%d px)" % n)

        # Fixed-point decimal: 0.1 + 0.2 is exactly 0.3.
        type_expr(b, "0.1+0.2")
        b.key("ret", 0.8)
        b.wait_for("calculator: result 0.3", 20)
        check(True, "0.1+0.2 = 0.3 exactly")

        # Parentheses and precedence. The previous
        # result is replaced when a digit is typed.
        type_expr(b, "(2+3)*4")
        b.key("ret", 0.8)
        b.wait_for("calculator: result 20", 20)
        check(True, "(2+3)*4 = 20")

        # Percent and square root via typed function.
        type_expr(b, "200*10%")
        b.key("ret", 0.8)
        b.wait_for("calculator: result 20", 20)
        check(True, "200*10% = 20")
        type_expr(b, "sqrt(2)")
        b.key("ret", 0.8)
        b.wait_for("calculator: result 1.414214", 20)
        check(True, "sqrt(2) = 1.414214")

        # Division by zero is an error, not a number.
        type_expr(b, "1/0")
        b.key("ret", 0.8)
        b.wait_for("calculator: error -2", 20)
        check(True, "1/0 reported as error")

        # Esc leaves to the terminal; the shell answers.
        b.key("esc", 1.0)
        out = b.cmd_output("echo CALC_ALIVE")
        check("CALC_ALIVE" in out,
              "shell alive after calculator: %r" % out[:120])

        # Reopening resumes the session (history kept).
        open_calculator(b)
        check(True, "calculator reopened")
        b.key("esc", 1.0)
        time.sleep(1.0)
        print("CALCULATOR TEST PASSED")
        return 0
    except (CalcFailure, ai.Failure) as exc:
        print("CALCULATOR TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
