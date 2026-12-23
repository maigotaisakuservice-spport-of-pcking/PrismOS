#!/usr/bin/env python3
"""PrismOS S3 復帰後のマウス テスト (項目7a)。

S3 復帰でファームウェアが 8259 PIC を既定状態に戻す
ため、再初期化しないと IRQ12 (マウス) がベクタ 44 に
届かず、復帰後にマウスのパケットが来なくなる既知の
問題の回帰テスト。スリープ前にカーソルを動かせること、
S3 に入って system_wakeup で復帰した後にもカーソルが
目標位置まで動くこと (mouse_to がスクリーンダンプで
到達を確認する) を見る。

専用ディスクを作って install + passwd までこの
スクリプト内で行う (自己完結)。以前は電源メニュー
テストの残したディスク (インストール済み・PIN 設定
済み) に依存していたため、そのテストが先に走らない
環境 (CI のフレッシュなジョブ等) ではディスク自体が
無く QEMU が即終了し、モニタソケット待ちで落ちて
いた。

使い方: python3 scripts/s3-mouse-test.py
  (終了コード 0 = 合格。標準ライブラリのみ)
"""

import importlib.util
import os
import sys
import time

SCALE = float(os.environ.get("PRISM_TEST_DELAY_SCALE", "1"))

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


pm = _load("power_menu_test", "power-menu-test.py")
# pm が内部で読み込んだ settings-gui-test の実体を使う
# (別に読み込むと DISK 等の差し替えが効かず、例外の
# 型も別物になって捕捉できない)。
sg = pm.sg

DISK = os.path.join(ROOT, "build", "test-disk-s3mouse.img")
pm.DISK = DISK
pm.SHOT = os.path.join(ROOT, "build", "s3-mouse-test.ppm")
sg.DISK = DISK
sg.LOG = os.path.join(ROOT, "build", "boot-s3-mouse.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-s3mouse.sock")
sg.DEBUG_LOG = os.path.join(ROOT, "build",
                            "qemu-debug-s3mouse.log")


class S3MouseFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise S3MouseFailure(what)
    print("ok:", what)


def main():
    os.chdir(ROOT)
    # 専用ディスクへ install + PIN 設定 (1 回目の起動)。
    pm.make_disk()
    b = pm.Gui()
    try:
        b.wait_for("prismos> ", 60, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 60, "install")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20,
                   "new PIN prompt")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm prompt")
        b.send("1234")
        b.wait_for("Account set.", 20, "account set")
        b.cmd_output("sync")
        print("ok: installed, admin PIN ready")
    finally:
        b.stop()

    b = pm.Gui()
    try:
        b.wait_for("PrismOS login", 60, "login screen")
        try:
            b.wait_for("PIN: ", 8, "PIN prompt")
        except Exception:
            b.send("")
            b.wait_for("PIN: ", 30, "PIN prompt")
        b.send("1234")
        b.wait_for("Welcome to PrismOS.", 60, "admin login")
        # デスクトップが入力を受け付ける前にマウス移動を
        # 送ると、カーソルが目標へ収束しないことがある
        # (実測: ready 前に送ると 40 回寄せても届かず、
        # ready 後に送ると数回で届く)。power-menu の
        # login_admin と同じく ready を待ってから動かす。
        b.wait_for("desktop: ready", 60, "desktop ready")
        time.sleep(1.5 * SCALE)
        # 基準: スリープ前はマウスが動く。
        b.mouse_to(700, 200)
        check(True, "mouse moves before sleep")
        # シェルの sleep で S3 に入り、モニタから起こす。
        b.send("sleep")
        b.wait_for("power: entering S3", 30, "S3 entry")
        time.sleep(2 * SCALE)
        b.hmp("system_wakeup")
        b.wait_for("power: resumed from S3", 30, "S3 resume")
        check(True, "resumed from S3")
        time.sleep(1 * SCALE)
        # 復帰後もマウスのパケットが届くこと。
        b.mouse_to(300, 500)
        check(True, "mouse still moves after S3 resume "
                    "(IRQ12 packets arrive)")
        out = b.cmd_output("ver")
        check("27H1" in out, "shell alive after resume")
    finally:
        b.stop()
    print("S3 MOUSE TEST PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, pm.PowerMenuTestFailure,
            S3MouseFailure) as e:
        print("S3 MOUSE TEST FAILED:", e)
        sys.exit(1)
