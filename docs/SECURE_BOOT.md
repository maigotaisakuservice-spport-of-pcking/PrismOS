# Secure Boot 対応（自前署名）

PrismOS は自前署名で UEFI Secure Boot に対応する。
ベンダー署名の申請は行わない。使う人は、付属の証明書を
実機ファームウェアの db に登録してから Secure Boot を
有効にする。

## 信頼の連鎖

1. ファームウェア db に登録した PrismOS 証明書
   (`certs/prismos-secureboot.cer`)
2. その鍵で署名したブートローダー `BOOTX64.EFI`
   (`sbsign` で署名、`sbverify` で検証)
3. ブートローダー内に埋め込んだ `limine.conf` の
   BLAKE2b ハッシュで設定ファイルを検証
   (`limine enroll-config`)
4. `limine.conf` の `kernel_path` に付けた BLAKE2b
   ハッシュでカーネルを検証

Secure Boot 有効時は、設定ファイルやカーネルを差し替えると
ブートローダーが停止する。カーネルを更新したらイメージを
作り直すこと（ハッシュと署名はビルド時に自動で付く）。

## 証明書

- 主体: `CN=PrismOS Secure Boot`
- SHA-256 指紋:
  `67:1E:A0:20:09:30:A0:5A:48:7E:ED:35:92:09:9C:84:3E:6D:7C:04:C5:C4:75:11:CB:A4:54:89:65:73:43:03`
- 有効期限: 2036-12-18
- 登録用ファイルは各イメージ内の `EFI/prismos-secureboot.cer`
  と、リポジトリの `certs/prismos-secureboot.cer`。
- 秘密鍵 `scripts/secureboot-private-key.pem` は
  リポジトリに入れない（`.gitignore` 済み）。
  鍵が無い環境でビルドすると未署名イメージになり、
  ビルド時に警告が出る。未署名イメージは Secure Boot
  有効時には起動しない。

## 実機への登録手順（例: ThinkPad 系）

機種で画面名は少し違うが、流れは同じ。

1. 証明書ファイル `prismos-secureboot.cer` を FAT32 の
   USB メモリにコピーする（イメージ内 `EFI/` にも入っている）。
2. 電源投入時に F1 キーで UEFI 設定画面に入る。
3. `Security` → `Secure Boot` を開く。
4. 一度 `Secure Boot` を無効にし、`Reset to Setup Mode`
   または `Clear All Secure Boot Keys` でセットアップ
   モードにする（既存キーを消す場合は、他 OS が起動
   しなくなる点に注意。工場出荷キーへ戻す
   `Restore Factory Keys` も同じ画面にある）。
5. `Key Management` → `db`（Authorized Signatures）→
   `Enroll Signature` で USB メモリ上の
   `prismos-secureboot.cer` を選んで登録する。
   同じ証明書を `KEK` と `PK` にも登録すると、
   以後のキー管理もこの証明書で行える。
6. `Secure Boot` を有効に戻して保存・再起動する。
7. PrismOS の USB メモリ / ディスクから起動する。

登録前に指紋が上記と一致するか確認すること。

## ビルドと検証

- 署名は `make iso` / `make live-usb` / `make vm-image`
  に組み込み済み（`scripts/secureboot.py prepare`）。
  前提ツール: `openssl`、`sbsign`/`sbverify`
  （sbsigntool パッケージ）。
- 鍵の新規生成: `python3 scripts/secureboot.py genkey`
  （既存鍵がある場合は上書きしない）。
- 署名確認:
  `python3 scripts/secureboot.py verify build/BOOTX64.EFI`
- 起動テスト: `make secureboot-test`
  OVMF（Secure Boot ビルド）で、証明書登録済み＋
  Secure Boot 有効では起動し、未登録＋有効では
  拒否されることの両方を確認する。
  前提: `qemu-system-x86_64`、OVMF、
  `virt-firmware`（`pip install virt-firmware`）。

## 未対応・注意

- ARM 版ブートローダー（BOOTAA64.EFI）は現行イメージに
  含まれていないため未署名。署名スクリプト自体は
  任意の EFI バイナリに使える。
- 32bit 版はレガシー BIOS 起動が前提で、Secure Boot の
  対象外。
- TPM への測定（measured boot）はブートローダー側の
  機能に依存する。PrismOS 本体に TPM ドライバは無い。
