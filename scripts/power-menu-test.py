#!/usr/bin/env python3
"""電源メニュー テスト。

ランチャーの電源項目 (ロック / ユーザー切替 / スリープ /
再起動 / シャットダウン) を QEMU で検証する:

  * ロック: 画面がロックされ、間違った PIN では開かず、
    正しい PIN で解除できる。
  * ユーザー切替: ログイン画面へ戻り、別のユーザーで
    入れる (user whoami で確認)。
  * スリープ: S3 に入り、system_wakeup で復帰する。
  * 再起動: "Rebooting PrismOS..." が出て QEMU が終わる
    (-no-reboot のため再起動は終了として観測される)。
  * シャットダウン: QEMU が終了する。

マウスは desktop-test と同じ閉ループ方式 (スクリーン
ダンプでカーソルを探して寄せる)。
"""

import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


sg = _load("settings_gui_test", "settings-gui-test.py")
wp = _load("wallpaper_test", "wallpaper-test.py")

DISK = os.path.join(ROOT, "build", "test-disk-power.img")
SHOT = os.path.join(ROOT, "build", "power-test.ppm")
sg.DISK = DISK
sg.LOG = os.path.join(ROOT, "build", "boot-power-menu.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-power.sock")
sg.DEBUG_LOG = os.path.join(ROOT, "build", "qemu-debug-power.log")


class PowerMenuTestFailure(Exception):
    pass


def px(raw, w, x, y):
    o = (y * w + x) * 3
    return raw[o], raw[o + 1], raw[o + 2]


def find_cursor(raw, w, h):
    def white(x, y):
        if x < 0 or y < 0 or x >= w or y >= h:
            return False
        r, g, b = px(raw, w, x, y)
        return r > 200 and g > 200 and b > 200

    for y in range(0, h - 6):
        for x in range(0, w - 6):
            if not white(x, y) or white(x + 1, y):
                continue
            ok = True
            for r in range(1, 6):
                for c in range(0, r + 1):
                    if not white(x + c, y + r):
                        ok = False
                        break
                if not ok or white(x + r + 1, y + r):
                    ok = False
                    break
            if ok:
                return (x, y)
    return None


class Gui(sg.Boot):
    def dump(self):
        # QEMU writes the PPM asynchronously; on a slow
        # CI runner a fixed sleep can read a half-written
        # file. Poll until the pixel data is whole (the
        # assertions on its contents are unchanged).
        if os.path.exists(SHOT):
            os.unlink(SHOT)
        self.hmp("screendump %s" % SHOT)
        deadline = time.time() + 15 * self._scale
        while time.time() < deadline:
            try:
                w, h, raw = wp.read_ppm(SHOT)
                if len(raw) >= w * h * 3:
                    return w, h, raw
            except (OSError, ValueError, IndexError):
                pass
            time.sleep(0.2)
        raise PowerMenuTestFailure(
            "screendump never completed")

    def mouse_move(self, dx, dy):
        self.hmp("mouse_move %d %d" % (dx, dy))
        # appisolation テストと同じ待ち時間。短いと
        # 負荷時に PS/2 パケットが取りこぼされ、
        # 推定位置と実位置がずれて収束しない。
        time.sleep(0.5 * self._scale)

    def mouse_click(self):
        # 短い押しは CPU スロットリング下でゲストのポーリングに
        # 取りこぼされることがあるので、長めに押す。
        self.hmp("mouse_button 1")
        time.sleep(1.2 * self._scale)
        self.hmp("mouse_button 0")
        time.sleep(0.6 * self._scale)

    def mouse_to(self, x, y):
        # 閉ループで寄せる。ただし UI の文字が大きくなり、
        # スタートラベル等の明るい文字の上にカーソル先端が
        # 重なると白い矢印のパターンが検出できない (None に
        # なる) ことがある。その場合は最後に検出した位置
        # から相対移動量で推定 (デッドレコニング) し、見え
        # るたびに推定を実位置で補正する。クリックの成否は
        # 呼び出し側がシリアル/画面で検証する。
        # まず左上隅へ押し付けて既知の開始点 (0,0) を
        # 作る (appisolation テストと同じ方式)。カーソル
        # が明るい壁紙/文字の上にあって初回検出できない
        # 場合でも、推定位置から寄せ始められる。
        for _ in range(8):
            self.mouse_move(-200, -200)
        est = (0, 0)
        # 負荷が高いとゲスト側の反映が遅れ、ダンプで見える
        # カーソルが指令より 1 手遅れて追随する (実測)。その
        # 状態で大きいステップを送ると推定と実位置がずれて
        # 収束しないことがあるため、1 回の移動は PS/2 の
        # 1 パケットに収まる ±120px 以下に抑える。到達条件
        # (±3px) は変えない。
        # また、到達したように見えても残留モーションが
        # 後から効くことがあるので、±1px の往復で残留を
        # 流してからもう一度ダンプで実位置を確認し、
        # ずれていたら補正を続ける (settled フラグ)。
        settled = 0
        for _ in range(40):
            w, h, raw = self.dump()
            pos = find_cursor(raw, w, h)
            if pos is not None:
                est = pos
            dx = x - est[0]
            dy = y - est[1]
            if abs(dx) <= 3 and abs(dy) <= 3:
                if settled:
                    return
                settled = 1
                self.mouse_move(1, 0)
                self.mouse_move(-1, 0)
                continue
            settled = 0
            mx = max(-120, min(120, dx))
            my = max(-120, min(120, dy))
            self.mouse_move(mx, my)
            est = (max(0, min(w - 1, est[0] + mx)),
                   max(0, min(h - 1, est[1] + my)))
        raise PowerMenuTestFailure("cursor did not reach (%d,%d)"
                                   % (x, y))

    def open_launcher(self):
        # セッション切替などを挟むとゲスト側のボタン押下
        # エッジ検出がずれて初回のクリックが食われることが
        # あるので、開くまで数回クリックする。
        # クリック点 (550, 776): スタートボタンは中央寄せ
        # クラスタの左端で、ボタン数 (ピン留め 3〜4 +
        # 起動中 0〜1) によらず x=515..633 の範囲に必ず
        # 入るため、この x は常にボタンの上になる。
        for _ in range(3):
            self.mouse_to(550, 776)
            self.mouse_click()
            try:
                self.wait_for("launcher: opened", 8, "launcher opens")
                time.sleep(0.8 * self._scale)
                return
            except sg.SettingsGuiTestFailure:
                continue
        raise PowerMenuTestFailure("launcher did not open")

    def launcher_pick_from_end(self, back):
        """電源ボタン+展開メニューから項目を実行する (B8)。
        back: 4=ロック 3=切替 2=スリープ 1=再起動 0=終了。
        下キーを押し続けると最下段から電源ボタンへフォーカスが
        移るので、回数は多めでも決定的にボタンへ届く。"""
        for _ in range(24):
            self.key("down", 0.12)
        self.key("ret", 0.5)  # 電源メニューを開く (先頭=ロック)
        for _ in range(4 - back):
            self.key("down", 0.12)
        time.sleep(0.5 * self._scale)
        self.key("ret", 0.8)


def make_disk():
    with open(DISK, "wb") as f:
        f.truncate(64 * 1024 * 1024)


def login_admin(b):
    b.wait_for("User (blank = admin, or guest): ", 40, "user prompt")
    b.send("")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")
    b.wait_for("desktop: ready", 20, "desktop ready")
    time.sleep(1.5 * b._scale)


def main():
    if not os.path.exists(sg.ISO):
        print("MISSING: ISO not found: %s" % sg.ISO)
        return 1
    make_disk()

    b = Gui()
    try:
        b.wait_for("PrismOS 27H1", 40, "boot banner")
        b.wait_for("prismos> ", 40, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 40, "install done")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20, "new PIN prompt")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm prompt")
        b.send("1234")
        b.wait_for("Account set.", 20, "PIN set")
        # ロック画面の試行制限 (監査 M3) を確認するため、
        # ロックアウトを 2 回 / 300 秒に設定しておく。
        b.send("security lockout 2 300")
        b.wait_for("Admin PIN: ", 20, "admin PIN prompt")
        b.send("1234")
        b.wait_for("Lockout updated.", 20, "lockout updated")
        print("ok: lockout policy set to 2 attempts / 300 s")
        b.send("user add alice")
        b.wait_for("New PIN", 20, "alice PIN prompt")
        b.send("5678")
        b.wait_for("Confirm PIN", 20, "alice confirm")
        b.send("5678")
        b.wait_for("User added: alice", 20, "alice added")
        print("ok: installed, admin PIN and alice ready")
    finally:
        b.stop()

    # ロック -> 間違った PIN -> 正しい PIN で解除。
    b = Gui()
    try:
        login_admin(b)
        b.open_launcher()
        b.launcher_pick_from_end(4)  # ロック
        b.wait_for("desktop: locked", 20, "screen locked")
        print("ok: locked from the launcher")
        b.type_gui("0000")
        b.key("ret", 0.8)
        b.wait_for("desktop: unlock failed", 20, "wrong PIN refused")
        print("ok: wrong PIN refused on the lock screen")
        b.type_gui("1234")
        b.key("ret", 0.8)
        b.wait_for("desktop: unlocked", 20, "unlocked")
        print("ok: unlocked with the right PIN")

        # ロックアウト (監査 M3): 2 回連続で間違えると
        # ロックアウトし、正しい PIN でも待ち時間中は
        # 照合自体を拒否する。この後このブートはロック
        # されたまま終わる (待ち時間 300 秒)。
        b.open_launcher()
        b.launcher_pick_from_end(4)  # ロック
        b.wait_for("desktop: locked", 20, "screen locked again")
        b.type_gui("0000")
        b.key("ret", 0.8)
        b.wait_for("desktop: unlock failed", 20, "wrong PIN 1")
        b.type_gui("0000")
        b.key("ret", 0.8)
        b.wait_for("desktop: lock screen locked out", 20,
                   "lockout after 2 failures")
        print("ok: lock screen locks out after 2 wrong PINs")
        b.type_gui("1234")
        b.key("ret", 0.8)
        b.wait_for("desktop: unlock refused (lockout)", 20,
                   "correct PIN refused during lockout")
        print("ok: correct PIN refused during lockout")
    finally:
        b.stop()

    # ユーザー切替とスリープ (別ブート)。
    b = Gui()
    try:
        login_admin(b)
        # ユーザー切替 -> alice でログイン。
        b.open_launcher()
        b.launcher_pick_from_end(3)  # ユーザー切替
        b.wait_for("desktop: switch user", 20, "switch requested")
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "back at the login screen")
        print("ok: back at the login screen")
        b.send("alice")
        b.wait_for("PIN: ", 20, "alice PIN prompt")
        b.send("5678")
        b.wait_for("Welcome to PrismOS.", 30, "alice login")
        print("ok: alice logged in after switch")
        out = b.cmd_output("user whoami")
        if "alice" not in out:
            raise PowerMenuTestFailure("whoami not alice: %r" % out)
        print("ok: session user is alice")

        # スリープ -> wakeup で復帰。復帰後はキーボードで
        # シェルが生きていることを確かめる (復帰後のマウス
        # パケット不達は既知の別課題なので、ここではマウスを
        # 使わない)。
        b.open_launcher()
        b.launcher_pick_from_end(2)  # スリープ
        b.wait_for("desktop: entering S3 sleep", 30, "S3 entry")
        time.sleep(2 * b._scale)
        b.hmp("system_wakeup")
        b.wait_for("desktop: resumed from S3", 30, "S3 resume")
        print("ok: slept and resumed from the launcher")
        out = b.cmd_output("ver")
        if "27H1" not in out:
            raise PowerMenuTestFailure("shell dead after resume")
        print("ok: shell alive after resume")
    finally:
        b.stop()

    # 再起動 (-no-reboot なので QEMU 終了として観測)。
    b = Gui()
    try:
        login_admin(b)
        b.open_launcher()
        b.launcher_pick_from_end(1)  # 再起動
        b.wait_for("Rebooting PrismOS...", 20, "reboot started")
        deadline = time.time() + 20 * b._scale
        while time.time() < deadline and b.proc.poll() is None:
            time.sleep(0.5)
        if b.proc.poll() is None:
            raise PowerMenuTestFailure("QEMU did not exit on reboot")
        print("ok: reboot from the launcher (QEMU exited)")
    finally:
        b.stop()

    # シャットダウン。
    b = Gui()
    try:
        login_admin(b)
        b.open_launcher()
        b.launcher_pick_from_end(0)  # シャットダウン
        b.wait_for("desktop: shutdown", 20, "shutdown started")
        deadline = time.time() + 20 * b._scale
        while time.time() < deadline and b.proc.poll() is None:
            time.sleep(0.5)
        if b.proc.poll() is None:
            raise PowerMenuTestFailure("QEMU did not exit on shutdown")
        print("ok: shutdown from the launcher (QEMU exited)")
    finally:
        b.stop()

    print("POWER MENU TEST PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (PowerMenuTestFailure, sg.SettingsGuiTestFailure) as e:
        print(str(e))
        print("POWER MENU TEST FAILED")
        sys.exit(1)
