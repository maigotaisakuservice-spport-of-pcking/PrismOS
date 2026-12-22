# PrismOS — Makefile (v0.2 フェーズ8: 3D シューティング・デュアルブート・ARM)
#
#   make            kernel.elf と ISO を作る (build/kernel.elf, build/prismos.iso)
#   make test       ホスト側ユニットテスト (シェル + メモリ管理 + 画面)
#   make run        QEMU で ISO を起動する (要 qemu-system-x86_64)
#   make boot-test  QEMU で起動し、バナーとシェルを自動確認する
#   make boot-test-kbd  上に加え、PS/2 キーボード入力も自動確認する
#   make desktop-test  QEMU の画面を撮って、デスクトップを自動確認する
#   make install-test  QEMU でディスクに書き込み、再起動後も残るか確認する
#   make installer-test  QEMU でインストーラー (標準・最小構成) を自動確認する
#   make login-test    QEMU で PIN を設定し、次回起動でログインを確認する
#   make net-test      QEMU でネットワーク (DHCP/DNS/HTTP) を自動確認する
#   make music-test    QEMU で SB16 再生を録音し、音を確認する
#   make recovery-test QEMU で回復モード (修復・復元・初期化・前の版) を確認する
#   make update-test   QEMU で更新 (確認・適用・差分・巻き戻し・自動) を確認する
#   make kernel-update-test  QEMU でカーネル自体の更新 (適用・再起動後の
#                      `ver`・古い盤での正直な失敗) を確認する
#   make mail-test     QEMU でメール (SMTP 送信・POP3 受信・永続化) を確認する
#   make security-test QEMU でセキュリティ (KDF 移行・監査・許可リスト・
#                      外部メディア制限・ロックアウト・リモート操作) を確認する
#   make compat-test   QEMU で互換レイヤー (ELF ローダー・呼び出しの
#                      橋渡し・実証ゲスト) を確認する
#   make driver-test   QEMU でドライバ (AHCI / virtio-blk / USB 列挙 /
#                      ARM 画面) を確認する
#   make compat-guests 互換レイヤーの実証ゲストを組み立て直す
#   make check-asm  カーネルに SSE/MMX/x87 命令が無いことを確認する
#   make clean      ビルド成果物を消す (Limine は残す)
#   make distclean  Limine のダウンロード物も消す
#
# カーネルのビルド自体はホストの gcc だけでできる (freestanding)。
# ISO 作成には Limine 8.3.2 (下記の固定タグ) と xorriso が必要。

.RECIPEPREFIX = >

# テスト・実行用 QEMU の選択: ~/workspace/qemu11 (11.0.5) があれば
# そちらを PATH の先頭に置いて優先し、無ければ PATH 上の
# qemu-system-x86_64 を使う。CI 環境には qemu11 が無いので、
# そこでは従来どおりシステムの QEMU になる。ARM 用
# (qemu-system-aarch64) は qemu11 に含まれないため対象外で、
# 従来どおり PATH から解決される。
QEMU11_BIN := $(HOME)/workspace/qemu11/bin
ifneq ($(wildcard $(QEMU11_BIN)/qemu-system-x86_64),)
export PATH := $(QEMU11_BIN):$(PATH)
endif

CC      ?= cc
HOST_CC ?= cc

CFLAGS  := -std=c11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
           -MMD -MP \
           -mno-red-zone -mcmodel=kernel -m64 -march=x86-64 \
           -mno-sse -mno-mmx -mno-80387 \
           -Wall -Wextra -O2 -I kernel -I shell
# -mno-sse/-mno-mmx/-mno-80387 は必須: 起動時の CPU は SSE を
# 有効化していない (OSFXSR 未設定) ため、コンパイラが構造体
# コピーなどを SSE 命令に最適化すると #UD で死ぬ (v0.2 フェーズ2
# で memory_init の構造体コピーが movdqu になり発覚)。
# -march=x86-64 の明示も必須: 指定しないとコンパイラのデフォルト
# アーキテクチャに引きずられ、AVX (VEX) や BMI (tzcnt/shlx 等) の
# 命令が混入しうる。これらは起動直後の CPU では未対応で #UD に
# なる (CI の新しい gcc で実際に混入し boot-test が落ちた)。
LDFLAGS := -nostdlib -no-pie -T kernel/linker.ld -z max-page-size=0x1000

# --- Limine (固定バージョン) -------------------------------------------
# 取得方法を固定する: codeload 経由で v8.3.2-binary タグの tarball を
# ダウンロードする。ブランチ (v8.x-binary) は先端が動くので使わない。
# 観測した tarball の SHA-256 (参考値):
#   abe24c940e0ffbd49f6ac72af70422ab1e99e0a9f50e010c44dfbcde27dbb609
# Limine 8 の terminal プロトコルは deprecated のため使わない。
# カーネルはシリアル (COM1) のみで入出力する。
LIMINE_VERSION := 8.3.2
LIMINE_TAG     := v$(LIMINE_VERSION)-binary
LIMINE_URL     := https://codeload.github.com/limine-bootloader/limine/tar.gz/refs/tags/$(LIMINE_TAG)
LIMINE_SHA256  := abe24c940e0ffbd49f6ac72af70422ab1e99e0a9f50e010c44dfbcde27dbb609

BUILD  := build
KERNEL := $(BUILD)/kernel.elf
ISO    := $(BUILD)/prismos.iso

KERNEL_C_SRCS := kernel/main.c kernel/serial.c kernel/string.c \
                 kernel/shell.c kernel/idt.c kernel/pic.c \
                 kernel/keyboard.c kernel/pmm.c kernel/heap.c \
                 kernel/fb.c kernel/rtc.c kernel/settings.c \
                 kernel/desktop.c kernel/ata.c kernel/persist.c \
                 kernel/account.c kernel/pci.c kernel/paging.c kernel/e1000.c \
                 kernel/net.c kernel/netstack.c kernel/mouse.c \
                 kernel/search.c kernel/wallpaper.c kernel/crypto.c \
                 kernel/cards.c kernel/wav.c kernel/speaker.c \
                 kernel/sb16.c kernel/shooter.c kernel/recovery.c \
                 kernel/bootui.c \
                 kernel/video.c kernel/videditcore.c kernel/audeditcore.c kernel/imgcore.c kernel/tageditcore.c kernel/podcastcore.c kernel/medialibcore.c kernel/svgcore.c kernel/pixcore.c kernel/palcore.c kernel/wmcore.c kernel/mosaiccore.c kernel/gifcore.c kernel/qrcore.c kernel/barcore.c kernel/model3dcore.c kernel/pickcore.c kernel/dictcore.c kernel/flashcore.c kernel/srscore.c kernel/graphcore.c kernel/unitcore.c kernel/ptablecore.c kernel/worldcore.c kernel/typingcore.c kernel/progcore.c kernel/bookcore.c kernel/readcore.c kernel/magcore.c kernel/oskcore.c kernel/transcore.c kernel/remapcore.c kernel/cvdcore.c kernel/ptrassistcore.c kernel/braillecore.c kernel/captioncore.c kernel/gestcore.c kernel/kakeibocore.c kernel/healthcore.c kernel/recipecore.c kernel/weathercore.c kernel/offmapcore.c kernel/wclockcore.c kernel/pomodorocore.c kernel/roulettecore.c kernel/epubcore.c kernel/boardcore.c shell/sheet.c shell/install.c \
                 shell/core.c shell/vfs.c shell/diskfs.c shell/update.c \
                 shell/mail.c shell/mime.c kernel/mailproto.c shell/doc.c \
                 shell/charset.c shell/pdf.c shell/png.c shell/js.c \
                 shell/storepkg.c \
                 shell/inflate.c shell/zip.c shell/docx.c \
                 shell/slides.c shell/deflate.c shell/pptx.c shell/xml.c \
                 kernel/security.c kernel/entropy_hw.c \
                 shell/compat.c shell/pe.c shell/macho.c \
                 kernel/compat_run.c \
                 kernel/guisess.c kernel/prismv.c kernel/apicore.c kernel/startcore.c kernel/uninstcore.c kernel/diskcore.c kernel/searchcore.c kernel/dupcore.c kernel/shredcore.c kernel/syscore.c kernel/fontcore.c kernel/schedcore.c kernel/clipcore.c kernel/seccore.c kernel/totpcore.c kernel/certcore.c kernel/fwcore.c kernel/seccheckcore.c kernel/usbkeycore.c kernel/usbkey.c kernel/auditreportcore.c kernel/secnotescore.c kernel/vnccore.c kernel/ftpcore.c kernel/speedcore.c kernel/portscancore.c kernel/dnslookcore.c kernel/wolcore.c kernel/sharecore.c kernel/trafficcore.c kernel/dlcore.c kernel/conncore.c \
                 kernel/gdt.c kernel/sandbox.c \
                 shell/sha3.c shell/mlkem.c shell/mldsa.c shell/kex.c \
                 kernel/ahci.c kernel/virtio_blk.c kernel/virtio_net.c kernel/nvme.c kernel/block.c kernel/smp.c kernel/acpi.c kernel/hda.c kernel/hda_cap.c kernel/sdhci.c kernel/vinput.c kernel/vbe.c kernel/virtio_gpu.c \
                 kernel/uhci.c kernel/ehci.c kernel/xhci.c kernel/uvc.c kernel/fat16.c kernel/jfont.c kernel/bio.c \
                 kernel/wifi.c \
                 kernel/jfont_data.c kernel/tls.c kernel/drvload.c kernel/ime.c kernel/totp.c kernel/users.c kernel/store.c kernel/fde.c \
                 kernel/aafont.c kernel/aafont_data.c \
                 kernel/aafont_blob1.c kernel/aafont_blob2.c kernel/aafont_blob3.c \
                 kernel/aafont_blob4.c kernel/aafont_blob5.c kernel/aafont_blob6.c \
                 kernel/aafont_blob7.c kernel/aafont_blob8.c kernel/aafont_blob9.c
KERNEL_OBJS   := $(KERNEL_C_SRCS:%.c=$(BUILD)/obj/%.o) \
                 $(BUILD)/obj/kernel/entry.o \
                 $(BUILD)/obj/kernel/compat_gate.o \
                 $(BUILD)/obj/kernel/appguard.o \
                 $(BUILD)/obj/kernel/ap_tramp.o \
                 $(BUILD)/obj/kernel/acpi_wake.o $(BUILD)/obj/kernel/acpi_sleep.o \
                 $(BUILD)/obj/kernel/wallpaper-img.o \
                 $(BUILD)/obj/kernel/logo-img.o

.PHONY: all kernel iso test clock-test ping-test run boot-test boot-test-kbd desktop-test virtio-gpu-test settings-gui-test wallpaper-test power-menu-test install-test installer-test login-test fde-test crypto-test net-test nvme-test boot-anim-test smp-test hda-test hda-cap-test sdhci-test tablet-test res-test hub-test music-test video-audio-test recovery-test update-test kernel-update-test mail-test security-test compat-test compat-guests driver-test diskfs-test screenshot-test soak-test disk disk-boot-test live-usb live-usb-test vm-image vm-test kernel32 iso32 boot32-test arm-disk-test arm-users-test arm-net-test dualboot-disk dualboot-test dualboot-iso arm-check arm-kernel arm-boot-test store-test serve-test serve2-test xhci-test tcp6-test arm-totp-test net32-test gui32-test appguard-test users-rewrap-test dock-drop-test admin-destructive-test s3-mouse-test pe-guest check-asm clean distclean limine files-gui-test ime-apps-test undo-test notif-test settings-mouse-test widgets-test admin-gui-test apps-mgmt-test drag-test appisolation-test taskmgr-test auditviewer-test diskmgmt-test devmgr-test perfmon-test security-app-test calculator-test backup-test prismv-test archive-test todo-test timetracker-test gantt-test mindmap-test diagram-test bizcard-test invoice-test pdfviewer-test pdfeditor-test codeeditor-test regex-test jsonxml-test hexeditor-test diffviewer-test encode-test apiclient-test dbbrowser-test gitclient-test pcapview-test startup-test uninstaller-test diskusage-test filesearch-test dupfinder-test shredder-test sysinfo-test fontmgr-test scheduler-test cliphist-test vault-test pwgen-test filecrypt-test totpapp-test certmgr-test firewall-test seccheck-test usbkey-test auditreport-test secnotes-test vnc-test ftp-test speed-test portscan-test dnslook-test wol-test share-test traffic-test download-test connlist-test videdit-test audedit-test screc-test shotedit-test imgconv-test imgshrink-test tagedit-test podcast-test medialib-test svgedit-test pixeledit-test palette-test watermark-test mosaic-test gifanim-test qrcode-test barcode-test model3d-test colorpick-test dict-test flash-test srs-test funcgraph-test unitconv-test ptable-test worldmap-test typing-test proglearn-test books-test reader-test magnify-test oskapp-test transcribe-test keyremap-test cvdsim-test pointer-test braille-test captions-test gesture-test kakeibo-test health-test recipe-test weather-test offmap-test worldclock-test pomodoro-test roulette-test epub-test boardgames-test launcher-scroll-test

all: $(ISO)

kernel: $(KERNEL)

iso: $(ISO)

# --- カーネル ------------------------------------------------------------
$(BUILD)/obj/%.o: %.c
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

# idt.c だけ特別: __attribute__((interrupt)) のハンドラは SSE を
# 使えないため、-mgeneral-regs-only で汎用レジスタだけを使う。
$(BUILD)/obj/kernel/idt.o: kernel/idt.c
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -mgeneral-regs-only -c $< -o $@

$(BUILD)/obj/kernel/entry.o: kernel/entry.S
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

# compat_gate.S: 互換レイヤーの int 0x80 入口 (entry.S と同じ扱い)。
$(BUILD)/obj/kernel/compat_gate.o: kernel/compat_gate.S
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

# appguard.S: 内蔵アプリのフォルト封じ込め (文脈の保存と復帰)。
$(BUILD)/obj/kernel/appguard.o: kernel/appguard.S
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

# ap_tramp.S: SMP の AP 起動トランポリン (.rodata に置く)。
$(BUILD)/obj/kernel/ap_tramp.o: kernel/ap_tramp.S
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/kernel/acpi_wake.o: kernel/acpi_wake.S
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/kernel/acpi_sleep.o: kernel/acpi_sleep.S
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

# wallpaper-img.o: 壁紙 BMP をカーネルに埋め込む (.incbin)。
# kernel/wallpaper.bmp が無いとビルドできない。
$(BUILD)/obj/kernel/wallpaper-img.o: kernel/wallpaper.S kernel/wallpaper.bmp
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

# logo-img.o: 公式ロゴ BMP をカーネルに埋め込む (.incbin)。
# kernel/logo.bmp が無いとビルドできない。
$(BUILD)/obj/kernel/logo-img.o: kernel/logo.S kernel/logo.bmp
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

$(KERNEL): $(KERNEL_OBJS) kernel/linker.ld
> @mkdir -p $(dir $@)
> $(CC) $(LDFLAGS) $(KERNEL_OBJS) -o $@
> @ls -lh $@

# --- ゲストカーネル (デュアルブートのテスト用「もう一つの OS」) ---
# PrismOS とは別の小さなカーネル。デュアルブートのメニューで
# 選んだ側が本当に起動することを確かめるための代役。
GUEST := $(BUILD)/guest.elf
GUEST_OBJS := $(BUILD)/obj/kernel/guest_main.o \
              $(BUILD)/obj/kernel/serial.o \
              $(BUILD)/obj/kernel/string.o \
              $(BUILD)/obj/kernel/entry.o

$(BUILD)/obj/kernel/guest_main.o: kernel/guest_main.c
> @mkdir -p $(dir $@)
> $(CC) $(CFLAGS) -c $< -o $@

guest: $(GUEST)

$(GUEST): $(GUEST_OBJS) kernel/linker.ld
> @mkdir -p $(dir $@)
> $(CC) $(LDFLAGS) $(GUEST_OBJS) -o $@
> @ls -lh $@

# --- Limine --------------------------------------------------------------
$(BUILD)/limine/limine:
> @mkdir -p $(BUILD)/limine
> @if [ ! -f $@ ]; then \
      echo "Downloading Limine $(LIMINE_VERSION) ($(LIMINE_TAG))..."; \
      curl -sSL --fail -o $(BUILD)/limine.tar.gz "$(LIMINE_URL)"; \
      echo "$(LIMINE_SHA256)  $(BUILD)/limine.tar.gz" | sha256sum -c -; \
      tar xzf $(BUILD)/limine.tar.gz -C $(BUILD)/limine --strip-components=1; \
      rm -f $(BUILD)/limine.tar.gz; \
    fi
> $(MAKE) -C $(BUILD)/limine limine

limine: $(BUILD)/limine/limine

# --- ISO -----------------------------------------------------------------
$(ISO): $(KERNEL) $(BUILD)/limine/limine limine.conf scripts/secureboot.py
> @rm -rf $(BUILD)/iso_root
> @mkdir -p $(BUILD)/iso_root/boot $(BUILD)/iso_root/EFI/BOOT
> @cp $(KERNEL) $(BUILD)/iso_root/boot/prismos.elf
> @python3 scripts/secureboot.py prepare --kernel $(KERNEL) \
       --conf-in limine.conf --conf-out $(BUILD)/limine-signed.conf \
       --efi-in $(BUILD)/limine/BOOTX64.EFI \
       --efi-out $(BUILD)/BOOTX64.EFI \
       --limine-bin $(BUILD)/limine/limine
> @cp $(BUILD)/limine-signed.conf $(BUILD)/iso_root/limine.conf
> @cp $(BUILD)/limine/limine-uefi-cd.bin $(BUILD)/limine-uefi-cd-signed.bin
> @mcopy -o -i $(BUILD)/limine-uefi-cd-signed.bin \
       $(BUILD)/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
> @cp $(BUILD)/limine/limine-bios.sys \
       $(BUILD)/limine/limine-bios-cd.bin $(BUILD)/iso_root/boot/
> @cp $(BUILD)/limine-uefi-cd-signed.bin \
       $(BUILD)/iso_root/boot/limine-uefi-cd.bin
> @cp $(BUILD)/BOOTX64.EFI $(BUILD)/iso_root/EFI/BOOT/
> @cp certs/prismos-secureboot.cer $(BUILD)/iso_root/EFI/ 2>/dev/null || true
> @mkdir -p $(BUILD)/iso_root/licenses
> @cp assets/NotoSansCJK-LICENSE.txt $(BUILD)/iso_root/licenses/OFL-1.1-Noto.txt
> @cp $(BUILD)/limine/LICENSE $(BUILD)/iso_root/licenses/BSD-Limine.txt
> @cp NOTICE.txt $(BUILD)/iso_root/NOTICE.txt
> @xorriso -as mkisofs -R -r -J \
      -b boot/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 \
      -boot-info-table -hfsplus -apm-block-size 2048 \
      --efi-boot boot/limine-uefi-cd.bin -efi-boot-part \
      --efi-boot-image --protective-msdos-label \
      $(BUILD)/iso_root -o $@
> @$(BUILD)/limine/limine bios-install $@
> @ls -lh $@

# --- テスト --------------------------------------------------------------
# test_shell: シェルコア + VFS (ホストの malloc/free をアロケータに使う)
# core.c は監査ログ (security.c) を呼ぶため、security.c と
# crypto.c もリンクする。
$(BUILD)/test_shell: tests/test_shell.c shell/core.c shell/core.h \
                     shell/vfs.c shell/vfs.h \
                     kernel/security.c kernel/security.h \
                     kernel/entropy_hw.c kernel/entropy_hw.h \
                     kernel/crypto.c kernel/crypto.h \
                     kernel/settings.c kernel/settings.h \
                     kernel/string.c kernel/string.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_shell.c shell/core.c shell/vfs.c \
      kernel/security.c kernel/crypto.c kernel/settings.c \
      kernel/remapcore.c kernel/gestcore.c kernel/entropy_hw.c kernel/string.c

# test_memory: PMM + ヒープ (カーネルと全く同じソースをホストで動かす)
$(BUILD)/test_memory: tests/test_memory.c kernel/pmm.c kernel/pmm.h \
                      kernel/heap.c kernel/heap.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_memory.c kernel/pmm.c kernel/heap.c

# test_desktop: 画面描画 + 設定 + 時計の変換 (カーネルと同じソース)
$(BUILD)/test_desktop: tests/test_desktop.c kernel/fb.c kernel/fb.h \
                       kernel/font.h kernel/jfont.c kernel/jfont.h \
                       kernel/jfont_data.c kernel/jfont_index.h \
                       kernel/settings.c kernel/settings.h \
                       kernel/rtc.c kernel/rtc.h kernel/string.c \
                       kernel/search.c kernel/search.h \
                       kernel/wallpaper.c kernel/wallpaper.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -DPRISM_FB_NO_SHADOW -I kernel -o $@ \
      tests/test_desktop.c kernel/fb.c kernel/jfont.c \
      kernel/jfont_data.c kernel/settings.c kernel/remapcore.c kernel/gestcore.c \
      kernel/rtc.c kernel/string.c kernel/search.c kernel/wallpaper.c

# test_persist: ディスク形式 + アカウント + 暗号化フック
# (カーネルと同じソース)。account.c は crypto_kdf を使う。
$(BUILD)/test_persist: tests/test_persist.c shell/diskfs.c shell/diskfs.h \
                       kernel/account.c kernel/account.h \
                       kernel/crypto.c kernel/crypto.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_persist.c shell/diskfs.c kernel/account.c kernel/crypto.c

# test_diskfs: diskfs 版5 (大きなファイル、移行、復元ポイント)。
# (カーネルと同じ shell/diskfs.c)
$(BUILD)/test_diskfs: tests/test_diskfs.c shell/diskfs.c shell/diskfs.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_diskfs.c shell/diskfs.c

# test_hda_cap: HD Audio 録音の採取ロジック (BDL・目標・
# 取得量・ピーク)。カーネルと同じ kernel/hda_cap.c。
$(BUILD)/test_hda_cap: tests/test_hda_cap.c kernel/hda_cap.c kernel/hda_cap.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_hda_cap.c kernel/hda_cap.c

# hda-cap-test: 上のホストテストを実行する。
hda-cap-test: $(BUILD)/test_hda_cap $(BUILD)/test_wifi
> ./$(BUILD)/test_hda_cap
> ./$(BUILD)/test_wifi

# test_wifi: Wi-Fi マネージャ (状態機械・保存済み一覧・
# 永続化形式)。カーネルと同じ kernel/wifi.c を、テスト専用
# モックバックエンドで動かす。
$(BUILD)/test_wifi: tests/test_wifi.c kernel/wifi.c kernel/wifi.h \
                    kernel/string.c kernel/string.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_wifi.c kernel/wifi.c kernel/string.c

# wifi-test: 上のホストテストを実行する。
wifi-test: $(BUILD)/test_wifi
> ./$(BUILD)/test_wifi

# diskfs-test: diskfs 版5 のホストテストを実行する。
diskfs-test: $(BUILD)/test_diskfs
> ./$(BUILD)/test_diskfs

# check_shot: QEMU で撮った shot.bmp をディスクイメージから
# 読み、原寸 24 ビット BMP かを検査するホストツール。
$(BUILD)/check_shot: tests/check_shot.c shell/diskfs.c shell/diskfs.h kernel/crypto.c kernel/crypto.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/check_shot.c shell/diskfs.c kernel/crypto.c

# screenshot-test: デスクトップで Ctrl+U を押し、shot.bmp が
# 原寸で保存されることを QEMU + ホスト検査で確かめる。
screenshot-test: $(ISO) $(BUILD)/check_shot
> python3 scripts/screenshot-test.py

# test_security: セキュリティの純粋ロジック (KDF、監査ログ、
# 許可リスト、PIN ポリシー、リモート操作、エントロピー)
# (カーネルと同じソース)
$(BUILD)/test_security: tests/test_security.c kernel/security.c \
                        kernel/security.h kernel/crypto.c kernel/crypto.h \
                        kernel/account.c kernel/account.h \
                        kernel/settings.c kernel/settings.h \
                        kernel/string.c kernel/string.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_security.c kernel/security.c kernel/crypto.c \
      kernel/account.c kernel/settings.c kernel/remapcore.c kernel/gestcore.c \
      kernel/string.c kernel/entropy_hw.c

# test_net: パケット処理 (カーネルと同じ kernel/net.c)
$(BUILD)/test_net: tests/test_net.c kernel/net.c kernel/net.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_net.c kernel/net.c

# test_mouse: PS/2 マウスのパケット解析 (カーネルと同じ kernel/mouse.c)
# ハードウェアに触る部分 (io.h / pic.h / serial.h) はスタブで置き換える。
# mouse.c はエントロピー (security.c) を呼ぶため、それもリンクする。
$(BUILD)/test_mouse: tests/test_mouse.c kernel/mouse.c kernel/mouse.h \
                     tests/stubs/stub_hw.c kernel/security.c \
                     kernel/crypto.c kernel/ptrassistcore.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_mouse.c kernel/mouse.c tests/stubs/stub_hw.c \
      kernel/security.c kernel/crypto.c kernel/entropy_hw.c \
      kernel/ptrassistcore.c

# test_crypto: SHA-256 と AES-256-CTR (カーネルと同じ kernel/crypto.c)
$(BUILD)/test_crypto: tests/test_crypto.c kernel/crypto.c kernel/crypto.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_crypto.c kernel/crypto.c

# test_pqc: 耐量子暗号 (SHA3/SHAKE、ML-KEM、ML-DSA-44)。
# カーネルと同じ shell/sha3.c、shell/mlkem.c、shell/mldsa.c を使う。
$(BUILD)/test_pqc: tests/test_pqc.c shell/sha3.c shell/sha3.h \
                   shell/mlkem.c shell/mlkem.h shell/mldsa.c \
                   shell/mldsa.h shell/kex.c shell/kex.h \
                   tests/pq_vectors.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I tests -o $@ \
      tests/test_pqc.c shell/sha3.c shell/mlkem.c shell/mldsa.c \
      shell/kex.c

# test_tls: TLS 1.2 クライアントの純粋部分 (GCM/PRF/RSA/
# X.509)。ハンドシェイク自体は mail-test がローカル
# TLS サーバ相手に QEMU で検証する。
$(BUILD)/test_tls: tests/test_tls.c kernel/tls.c kernel/tls.h \
                   kernel/crypto.c kernel/crypto.h \
                   kernel/netstack.h kernel/security.h \
                   kernel/serial.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_tls.c kernel/tls.c kernel/crypto.c

# test_drvload: 後付けドライバローダ。実物のサンプル
# パッケージ (ET_REL) を読み込ませて検証する。
$(BUILD)/sample_hello.o: drivers/sample_hello.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -c -fpie -fno-plt -fno-stack-protector -mno-sse -mno-mmx -mno-80387 -O2 -o $@ $<

$(BUILD)/sample_bad.o: drivers/sample_bad.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -c -fpie -fno-plt -fno-stack-protector -mno-sse -mno-mmx -mno-80387 -O2 -o $@ $<

$(BUILD)/test_drvload: tests/test_drvload.c kernel/drvload.c kernel/drvload.h $(BUILD)/sample_hello.o $(BUILD)/sample_bad.o
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -no-pie -I kernel -o $@ \
      tests/test_drvload.c kernel/drvload.c

# test_ime: 日本語入力 (ローマ字→かな+辞書変換)。
$(BUILD)/test_ime: tests/test_ime.c kernel/ime.c kernel/ime.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_ime.c kernel/ime.c

# test_mime: MIME (base64/QP/multipart/encoded-word)。
$(BUILD)/test_mime: tests/test_mime.c shell/mime.c shell/mime.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_mime.c shell/mime.c shell/charset.c

# test_charset: 文字コード変換 (shell/charset.c)
$(BUILD)/test_charset: tests/test_charset.c shell/charset.c shell/charset.h shell/charset_tables.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_charset.c shell/charset.c kernel/string.c

# test_pdf: PDF 抽出/生成 (shell/pdf.c)。フィクスチャは
# python3 + zlib で生成する。
$(BUILD)/test_pdf: tests/test_pdf.c shell/pdf.c shell/pdf.h shell/inflate.c
> @mkdir -p $(BUILD)
> python3 scripts/make-pdf-fixtures.py
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_pdf.c shell/pdf.c shell/inflate.c kernel/string.c

# test_storepkg: Store パッケージ形式 (shell/storepkg.c)
# test_png: PNG デコーダ (shell/png.c)。フィクスチャは
# python3 で生成する。
$(BUILD)/test_png: tests/test_png.c shell/png.c shell/png.h shell/inflate.c
> @mkdir -p $(BUILD)
> python3 scripts/gen-png-fixtures.py
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_png.c shell/png.c shell/inflate.c kernel/string.c

# test_js: JavaScript サブセット (shell/js.c)
$(BUILD)/test_js: tests/test_js.c shell/js.c shell/js.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_js.c shell/js.c kernel/string.c

# test_fde: FDE 鍵ラップ (kernel/fde.c)
$(BUILD)/test_fde: tests/test_fde.c kernel/fde.c kernel/fde.h kernel/crypto.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_fde.c kernel/fde.c kernel/crypto.c kernel/string.c

$(BUILD)/test_storepkg: tests/test_storepkg.c shell/storepkg.c shell/storepkg.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_storepkg.c shell/storepkg.c kernel/string.c

# test_users: 複数ユーザー (カーネルと同じ kernel/users.c)
$(BUILD)/test_users: tests/test_users.c kernel/users.c kernel/users.h \
                     kernel/account.c kernel/crypto.c kernel/string.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_users.c kernel/users.c kernel/account.c \
      kernel/crypto.c kernel/string.c

# test_totp: TOTP/HOTP (カーネルと同じ kernel/totp.c)
$(BUILD)/test_totp: tests/test_totp.c kernel/totp.c kernel/totp.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_totp.c kernel/totp.c

# test_cards: トランプ (カーネルと同じ kernel/cards.c)
$(BUILD)/test_cards: tests/test_cards.c kernel/cards.c kernel/cards.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_cards.c kernel/cards.c

# test_calc: 電卓 (ゲストと同じ kernel/calc.c)
$(BUILD)/test_calc: tests/test_calc.c kernel/calc.c kernel/calc.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_calc.c kernel/calc.c

# test_pdfview: PDF ビューアー中核 (ゲストと同じ
# kernel/pdfcore.c)。サンプル PDF は生成済みヘッダを使う。
$(BUILD)/test_pdfview: tests/test_pdfview.c kernel/pdfcore.c kernel/pdfcore.h shell/sample_pdf.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_pdfview.c kernel/pdfcore.c shell/inflate.c \
      shell/mldsa.c shell/sha3.c kernel/string.c

# test_pdfedit: PDF 編集ライタ (ゲストと同じ
# kernel/pdfcore.c)。結合・分割・回転・スタンプの
# 出力を再解析して確かめる。
$(BUILD)/test_pdfedit: tests/test_pdfedit.c kernel/pdfcore.c kernel/pdfcore.h shell/sample_pdf.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_pdfedit.c kernel/pdfcore.c shell/inflate.c \
      shell/mldsa.c shell/sha3.c kernel/string.c

# test_regex: 正規表現エンジン (ゲストと同じ
# kernel/regex.c)
$(BUILD)/test_regex: tests/test_regex.c kernel/regex.c kernel/regex.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_regex.c kernel/regex.c

# test_jsonxml: JSON / XML パーサ (ゲストと同じ
# kernel/jsonxml.c)
$(BUILD)/test_jsonxml: tests/test_jsonxml.c kernel/jsonxml.c kernel/jsonxml.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_jsonxml.c kernel/jsonxml.c

# test_diffcore: 行単位差分エンジン (ゲストと同じ
# kernel/diffcore.c)
$(BUILD)/test_diffcore: tests/test_diffcore.c kernel/diffcore.c kernel/diffcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_diffcore.c kernel/diffcore.c

# test_enccore: エンコード変換エンジン (ゲストと同じ
# kernel/enccore.c、変換表は shell/charset_tables.h)
$(BUILD)/test_enccore: tests/test_enccore.c kernel/enccore.c kernel/enccore.h shell/charset_tables.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_enccore.c kernel/enccore.c

# test_apicore: APIクライアント純ロジック (ゲストと
# シェル委譲フックと同じ kernel/apicore.c)
$(BUILD)/test_apicore: tests/test_apicore.c kernel/apicore.c kernel/apicore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_apicore.c kernel/apicore.c

# test_dbcore: データベースファイル解析 (ゲストと同じ
# kernel/dbcore.c、フィクスチャは tests/db_fixture.h と
# shell/sample_db.h)
$(BUILD)/test_dbcore: tests/test_dbcore.c kernel/dbcore.c kernel/dbcore.h tests/db_fixture.h shell/sample_db.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_dbcore.c kernel/dbcore.c

# test_gitcore: Git リポジトリ解析・作成 (ゲストと同じ
# kernel/gitcore.c、フィクスチャは tests/git_fixture.h と
# shell/sample_repo.h)
$(BUILD)/test_gitcore: tests/test_gitcore.c kernel/gitcore.c kernel/gitcore.h tests/git_fixture.h shell/sample_repo.h shell/inflate.c shell/deflate.c kernel/totp.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_gitcore.c kernel/gitcore.c shell/inflate.c \
      shell/deflate.c kernel/totp.c

# test_pcapcore: パケットキャプチャ解析 (ゲストと同じ
# kernel/pcapcore.c、フィクスチャは shell/sample_pcap.h)
$(BUILD)/test_pcapcore: tests/test_pcapcore.c kernel/pcapcore.c kernel/pcapcore.h shell/sample_pcap.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_pcapcore.c kernel/pcapcore.c

# test_startcore: スタートアップ管理の純粋ロジック
$(BUILD)/test_startcore: tests/test_startcore.c kernel/startcore.c kernel/startcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_startcore.c kernel/startcore.c

# test_uninstcore: アンインストーラーの純粋ロジック
$(BUILD)/test_uninstcore: tests/test_uninstcore.c kernel/uninstcore.c kernel/uninstcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_uninstcore.c kernel/uninstcore.c

# test_diskcore: ディスク使用量の純粋ロジック
$(BUILD)/test_diskcore: tests/test_diskcore.c kernel/diskcore.c kernel/diskcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_diskcore.c kernel/diskcore.c

# test_searchcore: 高速ファイル検索の純粋ロジック
$(BUILD)/test_searchcore: tests/test_searchcore.c kernel/searchcore.c kernel/searchcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_searchcore.c kernel/searchcore.c

# test_dupcore: 重複ファイル検索の純粋ロジック
$(BUILD)/test_dupcore: tests/test_dupcore.c kernel/dupcore.c kernel/dupcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_dupcore.c kernel/dupcore.c

# test_shredcore: ファイル完全消去の純粋ロジック
$(BUILD)/test_shredcore: tests/test_shredcore.c kernel/shredcore.c kernel/shredcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_shredcore.c kernel/shredcore.c

# test_syscore: 純粋ロジック
$(BUILD)/test_syscore: tests/test_syscore.c kernel/syscore.c kernel/syscore.h
>	@mkdir -p $(BUILD)
>	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_syscore.c kernel/syscore.c

# test_fontcore: 純粋ロジック
$(BUILD)/test_fontcore: tests/test_fontcore.c kernel/fontcore.c kernel/fontcore.h
>	@mkdir -p $(BUILD)
>	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_fontcore.c kernel/fontcore.c

# test_schedcore: 純粋ロジック
$(BUILD)/test_schedcore: tests/test_schedcore.c kernel/schedcore.c kernel/schedcore.h
>	@mkdir -p $(BUILD)
>	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_schedcore.c kernel/schedcore.c

# test_clipcore: 純粋ロジック
$(BUILD)/test_clipcore: tests/test_clipcore.c kernel/clipcore.c kernel/clipcore.h
>	@mkdir -p $(BUILD)
>	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_clipcore.c kernel/clipcore.c

# test_seccore: 認証付き暗号化コンテナと保管庫の純粋ロジック
$(BUILD)/test_seccore: tests/test_seccore.c kernel/seccore.c kernel/seccore.h kernel/crypto.c kernel/crypto.h
>	@mkdir -p $(BUILD)
>	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_seccore.c kernel/seccore.c kernel/crypto.c

# test_certcore: 証明書マネージャーの純粋ロジック (X.509解析・ピン一覧)
$(BUILD)/test_certcore: tests/test_certcore.c kernel/certcore.c kernel/certcore.h kernel/crypto.c
>	@mkdir -p $(BUILD)
>	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_certcore.c kernel/certcore.c kernel/crypto.c

# test_fwcore: ファイアウォール管理の純粋ロジック (評価順・既定・確立済み・旧形式互換)
$(BUILD)/test_fwcore: tests/test_fwcore.c kernel/fwcore.c kernel/fwcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_fwcore.c kernel/fwcore.c

# test_seccheckcore: セキュリティ診断の純粋ロジック (判定のしきい値・確認できない扱い)
$(BUILD)/test_seccheckcore: tests/test_seccheckcore.c kernel/seccheckcore.c kernel/seccheckcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_seccheckcore.c kernel/seccheckcore.c

# test_usbkeycore: USB認証キーの純粋ロジック (登録簿・検証子・解錠判定)
$(BUILD)/test_usbkeycore: tests/test_usbkeycore.c kernel/usbkeycore.c kernel/usbkeycore.h kernel/crypto.c kernel/string.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_usbkeycore.c kernel/usbkeycore.c kernel/crypto.c kernel/string.c

# test_auditreportcore: 監査レポートの純粋ロジック (集計・整形・
# エスケープ。ログ生成と連鎖検証は security.c の実物を使う)
$(BUILD)/test_auditreportcore: tests/test_auditreportcore.c kernel/auditreportcore.c kernel/auditreportcore.h kernel/security.c kernel/security.h kernel/crypto.c kernel/string.c kernel/entropy_hw.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_auditreportcore.c kernel/auditreportcore.c kernel/security.c kernel/crypto.c kernel/string.c kernel/entropy_hw.c

# test_secnotescore: 秘密メモの純粋ロジック (直列化・
# 検索・折り返し。封印は seccore の実物を使う)
$(BUILD)/test_secnotescore: tests/test_secnotescore.c kernel/secnotescore.c kernel/secnotescore.h kernel/seccore.c kernel/seccore.h kernel/crypto.c kernel/string.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_secnotescore.c kernel/secnotescore.c kernel/seccore.c kernel/crypto.c kernel/string.c

# test_vnccore: リモートデスクトップの純粋ロジック
# test_ftpcore: FTPクライアントの純粋ロジック
# test_speedcore: ネットワーク速度測定の純粋ロジック
# test_portscancore: ポートスキャナーの純粋ロジック
# test_dnslookcore: DNSルックアップの純粋ロジック
# test_wolcore: Wake-on-LANの純粋ロジック
# test_sharecore: 共有フォルダーの純粋ロジック
$(BUILD)/test_sharecore: tests/test_sharecore.c kernel/sharecore.c kernel/sharecore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_sharecore.c kernel/sharecore.c

# test_trafficcore: 通信量モニターの純粋ロジック
$(BUILD)/test_trafficcore: tests/test_trafficcore.c kernel/trafficcore.c kernel/trafficcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_trafficcore.c kernel/trafficcore.c

# test_dlcore: ダウンロードマネージャーの純粋ロジック
$(BUILD)/test_dlcore: tests/test_dlcore.c kernel/dlcore.c kernel/dlcore.h kernel/apicore.c kernel/apicore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_dlcore.c kernel/dlcore.c kernel/apicore.c

# test_conncore: ネットワーク接続一覧の純粋ロジック
$(BUILD)/test_conncore: tests/test_conncore.c kernel/conncore.c kernel/conncore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_conncore.c kernel/conncore.c

# test_videditcore: 動画編集の純粋ロジック
$(BUILD)/test_videditcore: tests/test_videditcore.c kernel/videditcore.c kernel/videditcore.h kernel/video.c kernel/video.h shell/inflate.c shell/deflate.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_videditcore.c kernel/videditcore.c kernel/video.c shell/inflate.c shell/deflate.c

# test_audeditcore: 音声編集の純粋ロジック
$(BUILD)/test_audeditcore: tests/test_audeditcore.c kernel/audeditcore.c kernel/audeditcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_audeditcore.c kernel/audeditcore.c

# test_imgcore: 画像 (BMP/PNG/PPM・注釈・調整) の純粋ロジック
$(BUILD)/test_imgcore: tests/test_imgcore.c kernel/imgcore.c kernel/imgcore.h shell/inflate.c shell/deflate.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_imgcore.c kernel/imgcore.c shell/inflate.c shell/deflate.c

# test_tageditcore: 純粋ロジック
$(BUILD)/test_tageditcore: tests/test_tageditcore.c kernel/tageditcore.c kernel/tageditcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_tageditcore.c kernel/tageditcore.c

# test_podcastcore: 純粋ロジック
$(BUILD)/test_podcastcore: tests/test_podcastcore.c kernel/podcastcore.c kernel/podcastcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_podcastcore.c kernel/podcastcore.c

# test_medialibcore: 純粋ロジック
$(BUILD)/test_medialibcore: tests/test_medialibcore.c kernel/medialibcore.c kernel/medialibcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_medialibcore.c kernel/medialibcore.c

# test_svgcore: 純粋ロジック
$(BUILD)/test_svgcore: tests/test_svgcore.c kernel/svgcore.c kernel/svgcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_svgcore.c kernel/svgcore.c

# test_pixcore: 純粋ロジック
$(BUILD)/test_pixcore: tests/test_pixcore.c kernel/pixcore.c kernel/pixcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_pixcore.c kernel/pixcore.c

# test_palcore: 純粋ロジック
$(BUILD)/test_palcore: tests/test_palcore.c kernel/palcore.c kernel/palcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_palcore.c kernel/palcore.c

# test_wmcore: 純粋ロジック
$(BUILD)/test_wmcore: tests/test_wmcore.c kernel/wmcore.c kernel/wmcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_wmcore.c kernel/wmcore.c

# test_mosaiccore: 純粋ロジック
$(BUILD)/test_mosaiccore: tests/test_mosaiccore.c kernel/mosaiccore.c kernel/mosaiccore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_mosaiccore.c kernel/mosaiccore.c

# test_gifcore: 純粋ロジック
$(BUILD)/test_gifcore: tests/test_gifcore.c kernel/gifcore.c kernel/gifcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_gifcore.c kernel/gifcore.c

# test_qrcore: 純粋ロジック
$(BUILD)/test_qrcore: tests/test_qrcore.c kernel/qrcore.c kernel/qrcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_qrcore.c kernel/qrcore.c

# test_barcore: 純粋ロジック
$(BUILD)/test_barcore: tests/test_barcore.c kernel/barcore.c kernel/barcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_barcore.c kernel/barcore.c

# test_model3dcore: 純粋ロジック
$(BUILD)/test_model3dcore: tests/test_model3dcore.c kernel/model3dcore.c kernel/model3dcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_model3dcore.c kernel/model3dcore.c

# test_pickcore: 純粋ロジック
$(BUILD)/test_pickcore: tests/test_pickcore.c kernel/pickcore.c kernel/pickcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_pickcore.c kernel/pickcore.c

# test_dictcore: 純粋ロジック
$(BUILD)/test_dictcore: tests/test_dictcore.c kernel/dictcore.c kernel/dictcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_dictcore.c kernel/dictcore.c

# test_flashcore: 純粋ロジック
$(BUILD)/test_flashcore: tests/test_flashcore.c kernel/flashcore.c kernel/flashcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_flashcore.c kernel/flashcore.c

# test_srscore: 純粋ロジック
$(BUILD)/test_srscore: tests/test_srscore.c kernel/srscore.c kernel/srscore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_srscore.c kernel/srscore.c

# test_graphcore: 純粋ロジック
$(BUILD)/test_graphcore: tests/test_graphcore.c kernel/graphcore.c kernel/graphcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_graphcore.c kernel/graphcore.c

# test_unitcore: 純粋ロジック
$(BUILD)/test_unitcore: tests/test_unitcore.c kernel/unitcore.c kernel/unitcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_unitcore.c kernel/unitcore.c

# test_ptablecore: 純粋ロジック
$(BUILD)/test_ptablecore: tests/test_ptablecore.c kernel/ptablecore.c kernel/ptablecore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_ptablecore.c kernel/ptablecore.c

# test_worldcore: 純粋ロジック
$(BUILD)/test_worldcore: tests/test_worldcore.c kernel/worldcore.c kernel/worldcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_worldcore.c kernel/worldcore.c

# test_typingcore: 純粋ロジック
$(BUILD)/test_typingcore: tests/test_typingcore.c kernel/typingcore.c kernel/typingcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_typingcore.c kernel/typingcore.c

# test_progcore: 純粋ロジック
$(BUILD)/test_progcore: tests/test_progcore.c kernel/progcore.c kernel/progcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_progcore.c kernel/progcore.c

# test_bookcore: 純粋ロジック
$(BUILD)/test_bookcore: tests/test_bookcore.c kernel/bookcore.c kernel/bookcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_bookcore.c kernel/bookcore.c

# test_readcore: 純粋ロジック
$(BUILD)/test_readcore: tests/test_readcore.c kernel/readcore.c kernel/readcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_readcore.c kernel/readcore.c

# test_magcore: 純粋ロジック
$(BUILD)/test_magcore: tests/test_magcore.c kernel/magcore.c kernel/magcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_magcore.c kernel/magcore.c

# test_oskcore: 純粋ロジック
$(BUILD)/test_oskcore: tests/test_oskcore.c kernel/oskcore.c kernel/oskcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_oskcore.c kernel/oskcore.c

# test_transcore: 純粋ロジック
$(BUILD)/test_transcore: tests/test_transcore.c kernel/transcore.c kernel/transcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_transcore.c kernel/transcore.c

# test_remapcore: 純粋ロジック
$(BUILD)/test_remapcore: tests/test_remapcore.c kernel/remapcore.c kernel/remapcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_remapcore.c kernel/remapcore.c

# test_cvdcore: 純粋ロジック
$(BUILD)/test_cvdcore: tests/test_cvdcore.c kernel/cvdcore.c kernel/cvdcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_cvdcore.c kernel/cvdcore.c

# test_ptrassistcore: 純粋ロジック
$(BUILD)/test_ptrassistcore: tests/test_ptrassistcore.c kernel/ptrassistcore.c kernel/ptrassistcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_ptrassistcore.c kernel/ptrassistcore.c

# test_braillecore: 純粋ロジック
$(BUILD)/test_braillecore: tests/test_braillecore.c kernel/braillecore.c kernel/braillecore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_braillecore.c kernel/braillecore.c

# test_captioncore: 純粋ロジック
$(BUILD)/test_captioncore: tests/test_captioncore.c kernel/captioncore.c kernel/captioncore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_captioncore.c kernel/captioncore.c

# test_gestcore: 純粋ロジック
$(BUILD)/test_gestcore: tests/test_gestcore.c kernel/gestcore.c kernel/gestcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_gestcore.c kernel/gestcore.c

# test_kakeibocore: 純粋ロジック
$(BUILD)/test_kakeibocore: tests/test_kakeibocore.c kernel/kakeibocore.c kernel/kakeibocore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_kakeibocore.c kernel/kakeibocore.c

# test_healthcore: 純粋ロジック
$(BUILD)/test_healthcore: tests/test_healthcore.c kernel/healthcore.c kernel/healthcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_healthcore.c kernel/healthcore.c

# test_recipecore: 純粋ロジック
$(BUILD)/test_recipecore: tests/test_recipecore.c kernel/recipecore.c kernel/recipecore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_recipecore.c kernel/recipecore.c

# test_weathercore: 純粋ロジック
$(BUILD)/test_weathercore: tests/test_weathercore.c kernel/weathercore.c kernel/weathercore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_weathercore.c kernel/weathercore.c

# test_offmapcore: 純粋ロジック
$(BUILD)/test_offmapcore: tests/test_offmapcore.c kernel/offmapcore.c kernel/offmapcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_offmapcore.c kernel/offmapcore.c

# test_wclockcore: 純粋ロジック
$(BUILD)/test_wclockcore: tests/test_wclockcore.c kernel/wclockcore.c kernel/wclockcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_wclockcore.c kernel/wclockcore.c

# test_pomodorocore: 純粋ロジック
$(BUILD)/test_pomodorocore: tests/test_pomodorocore.c kernel/pomodorocore.c kernel/pomodorocore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_pomodorocore.c kernel/pomodorocore.c

# test_roulettecore: 純粋ロジック
$(BUILD)/test_roulettecore: tests/test_roulettecore.c kernel/roulettecore.c kernel/roulettecore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_roulettecore.c kernel/roulettecore.c

# test_epubcore: 純粋ロジック
$(BUILD)/test_epubcore: tests/test_epubcore.c kernel/epubcore.c kernel/epubcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_epubcore.c kernel/epubcore.c

# test_boardcore: 純粋ロジック
$(BUILD)/test_boardcore: tests/test_boardcore.c kernel/boardcore.c kernel/boardcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_boardcore.c kernel/boardcore.c

$(BUILD)/test_wolcore: tests/test_wolcore.c kernel/wolcore.c kernel/wolcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_wolcore.c kernel/wolcore.c

$(BUILD)/test_dnslookcore: tests/test_dnslookcore.c kernel/dnslookcore.c kernel/dnslookcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_dnslookcore.c kernel/dnslookcore.c

$(BUILD)/test_portscancore: tests/test_portscancore.c kernel/portscancore.c kernel/portscancore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_portscancore.c kernel/portscancore.c

$(BUILD)/test_speedcore: tests/test_speedcore.c kernel/speedcore.c kernel/speedcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_speedcore.c kernel/speedcore.c

$(BUILD)/test_ftpcore: tests/test_ftpcore.c kernel/ftpcore.c kernel/ftpcore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_ftpcore.c kernel/ftpcore.c

$(BUILD)/test_vnccore: tests/test_vnccore.c kernel/vnccore.c kernel/vnccore.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_vnccore.c kernel/vnccore.c

# test_totpcore: 認証アプリの純粋ロジック (RFC 6238・URI解析)
$(BUILD)/test_totpcore: tests/test_totpcore.c kernel/totpcore.c kernel/totpcore.h kernel/totp.c kernel/seccore.c kernel/crypto.c
>	@mkdir -p $(BUILD)
>	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_totpcore.c kernel/totpcore.c kernel/totp.c \
      kernel/seccore.c kernel/crypto.c

# test_prismv: Prism-V エミュレータ (カーネルと同じ
# kernel/prismv.c)
$(BUILD)/test_prismv: tests/test_prismv.c kernel/prismv.c kernel/prismv.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_prismv.c kernel/prismv.c

# test_wav: WAV 解析 (カーネルと同じ kernel/wav.c)
$(BUILD)/test_wav: tests/test_wav.c kernel/wav.c kernel/wav.h shell/sample_wav.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_wav.c kernel/wav.c

# test_shooter: 3D シューティングゲーム (カーネルと同じ kernel/shooter.c)
$(BUILD)/test_shooter: tests/test_shooter.c kernel/shooter.c kernel/shooter.h kernel/shooter_sin.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_shooter.c kernel/shooter.c

# test_snapshot: 復元ポイント (カーネルと同じ shell/diskfs.c)
$(BUILD)/test_snapshot: tests/test_snapshot.c shell/diskfs.c shell/diskfs.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_snapshot.c shell/diskfs.c

# test_update: 更新マニフェストの解析とバージョン比較
# (カーネルと同じ shell/update.c と kernel/crypto.c)
# 署名検証のため shell/mldsa.c と shell/sha3.c も使う。
$(BUILD)/test_update: tests/test_update.c shell/update.c shell/update.h kernel/crypto.c kernel/crypto.h shell/mldsa.c shell/mldsa.h shell/sha3.c shell/sha3.h shell/pq_key.h tests/pq_update_sig.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -I tests -o $@ \
      tests/test_update.c shell/update.c kernel/crypto.c shell/mldsa.c shell/sha3.c

# test_sheet: 表計算 (カーネルと同じ shell/sheet.c)
$(BUILD)/test_sheet: tests/test_sheet.c shell/sheet.c shell/sheet.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_sheet.c shell/sheet.c

# test_install: installer logic (MBR parse, profiles, step flow)
# (kernel and host share shell/install.c)
$(BUILD)/test_install: tests/test_install.c shell/install.c shell/install.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_install.c shell/install.c

# test_video: 動画プレイヤー (カーネルと同じ kernel/video.c。
# PV1 の復号には shell/inflate.c を使い、テスト用の圧縮には
# shell/deflate.c を使う)
$(BUILD)/test_video: tests/test_video.c kernel/video.c kernel/video.h shell/inflate.c shell/inflate.h shell/deflate.c shell/deflate.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_video.c kernel/video.c shell/inflate.c shell/deflate.c

# test_mail: メール (カーネルと同じ shell/mail.c)
$(BUILD)/test_mail: tests/test_mail.c shell/mail.c shell/mime.c shell/mail.h shell/mime.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_mail.c shell/mail.c shell/mime.c shell/charset.c

# test_doc: 文書モデル (カーネルと同じ shell/doc.c)
$(BUILD)/test_doc: tests/test_doc.c shell/doc.c shell/doc.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_doc.c shell/doc.c

# test_inflate: DEFLATE 展開 (カーネルと同じ shell/inflate.c)
$(BUILD)/test_inflate: tests/test_inflate.c shell/inflate.c shell/inflate.h tests/inflate_vectors.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I tests -o $@ \
      tests/test_inflate.c shell/inflate.c

# test_deflate: DEFLATE 圧縮 (カーネルと同じ shell/deflate.c)
$(BUILD)/test_deflate: tests/test_deflate.c shell/deflate.c shell/deflate.h shell/inflate.c shell/inflate.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_deflate.c shell/deflate.c shell/inflate.c

# test_zip: ZIP 読み書き (カーネルと同じ shell/zip.c)
$(BUILD)/test_zip: tests/test_zip.c shell/zip.c shell/zip.h shell/inflate.c shell/inflate.h shell/deflate.c shell/deflate.h tests/zip_deflated_bin.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I tests -o $@ \
      tests/test_zip.c shell/zip.c shell/inflate.c shell/deflate.c

# test_docx: .docx 読み書き (カーネルと同じ shell/docx.c)
$(BUILD)/test_docx: tests/test_docx.c shell/docx.c shell/docx.h shell/doc.c shell/doc.h shell/zip.c shell/zip.h shell/inflate.c shell/inflate.h shell/deflate.c shell/deflate.h shell/xml.c shell/xml.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I tests -o $@ \
      tests/test_docx.c shell/docx.c shell/doc.c shell/zip.c shell/inflate.c shell/deflate.c shell/xml.c

# test_slides: スライドモデル (カーネルと同じ shell/slides.c)
$(BUILD)/test_slides: tests/test_slides.c shell/slides.c shell/slides.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_slides.c shell/slides.c

# test_pptx: .pptx 読み書き (カーネルと同じ shell/pptx.c)
$(BUILD)/test_pptx: tests/test_pptx.c shell/pptx.c shell/pptx.h shell/slides.c shell/slides.h shell/zip.c shell/zip.h shell/inflate.c shell/inflate.h shell/deflate.c shell/deflate.h shell/xml.c shell/xml.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_pptx.c shell/pptx.c shell/slides.c shell/zip.c shell/inflate.c shell/deflate.c shell/xml.c

# test_compat: 互換レイヤーの純粋ロジック (ELF 解析・呼び出しの
# 対応表・呼び出しの振り分け)。カーネルと同じ shell/compat.c
# と shell/vfs.c をホストで動かす。シリアルはスタブ。
$(BUILD)/test_compat: tests/test_compat.c shell/compat.c shell/compat.h \
                      shell/pe.c shell/pe.h \
                      shell/vfs.c shell/vfs.h tests/stubs/stub_hw.c \
                      shell/sample_compat.h shell/sample_pe.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_compat.c shell/compat.c shell/pe.c shell/vfs.c \
      tests/stubs/stub_hw.c

# test_pe: PE パーサーと Win32 サブセットの振り分け。
# カーネルと同じ shell/pe.c をホストで動かす。
$(BUILD)/test_pe: tests/test_pe.c shell/pe.c shell/pe.h \
                  shell/compat.c shell/compat.h shell/vfs.c \
                  shell/vfs.h tests/stubs/stub_hw.c \
                  shell/sample_pe.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -I kernel -o $@ \
      tests/test_pe.c shell/pe.c shell/compat.c shell/vfs.c \
      tests/stubs/stub_hw.c

# test_macho: Mach-O パーサー。カーネルと同じ shell/macho.c
# をホストで動かす。生成ゲストも読み込む。
$(BUILD)/test_macho: tests/test_macho.c shell/macho.c shell/macho.h \
                     shell/sample_macho.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I shell -o $@ \
      tests/test_macho.c shell/macho.c

# test_uvc: UVC の記述子解析・Probe/Commit・フレーム組立。
# カーネルと同じ kernel/uvc.c をホストで動かす。
$(BUILD)/test_uvc: tests/test_uvc.c kernel/uvc.c kernel/uvc.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_uvc.c kernel/uvc.c

# test_drivers: ドライバの純粋ロジック (AHCI FIS・PRDT・IDENTIFY
# 解析、virtio-blk ヘッダ・キュー配置・記述子、UHCI 設定パケット・
# TD トークン・機器記述子解析)。カーネルと同じソースをホストで
# 動かす。シリアルや PIT はスタブ。
$(BUILD)/test_drivers: tests/test_drivers.c kernel/ahci.c kernel/ahci.h \
                      kernel/virtio_blk.c kernel/virtio_blk.h \
                      kernel/uhci.c kernel/uhci.h kernel/ehci.c \
                      kernel/ehci.h kernel/xhci.c kernel/xhci.h \
                      kernel/uvc.c kernel/uvc.h \
                      tests/stubs/stub_hw.c \
                      tests/stubs/stub_drivers.c
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -I shell -o $@ \
      tests/test_drivers.c kernel/ahci.c kernel/virtio_blk.c \
      kernel/uhci.c kernel/ehci.c kernel/xhci.c kernel/uvc.c \
      tests/stubs/stub_hw.c \
      tests/stubs/stub_drivers.c

# test_fat16: FAT16 ライタ (カーネル更新用)。カーネルと同じ
# kernel/fat16.c をホストで動かす (ディスクはメモリ上のイメージ)。
$(BUILD)/test_fat16: tests/test_fat16.c kernel/fat16.c kernel/fat16.h \
                     kernel/string.c kernel/string.h
> @mkdir -p $(BUILD)
> $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I kernel -o $@ \
      tests/test_fat16.c kernel/fat16.c kernel/string.c

test: $(BUILD)/test_shell $(BUILD)/test_memory $(BUILD)/test_desktop $(BUILD)/test_persist $(BUILD)/test_diskfs $(BUILD)/test_net $(BUILD)/test_mouse $(BUILD)/test_crypto $(BUILD)/test_cards $(BUILD)/test_wav $(BUILD)/test_shooter $(BUILD)/test_snapshot $(BUILD)/test_update $(BUILD)/test_sheet $(BUILD)/test_video $(BUILD)/test_install $(BUILD)/test_mail $(BUILD)/test_doc $(BUILD)/test_inflate $(BUILD)/test_deflate $(BUILD)/test_zip $(BUILD)/test_docx $(BUILD)/test_slides $(BUILD)/test_pptx $(BUILD)/test_security $(BUILD)/test_compat $(BUILD)/test_pe $(BUILD)/test_macho $(BUILD)/test_uvc $(BUILD)/test_pqc $(BUILD)/test_drivers $(BUILD)/test_fat16 $(BUILD)/test_tls $(BUILD)/test_drvload $(BUILD)/test_ime $(BUILD)/test_mime $(BUILD)/test_totp $(BUILD)/test_users $(BUILD)/test_storepkg $(BUILD)/test_charset $(BUILD)/test_pdf $(BUILD)/test_png $(BUILD)/test_js $(BUILD)/test_fde $(BUILD)/test_hda_cap $(BUILD)/test_wifi $(BUILD)/test_calc $(BUILD)/test_prismv $(BUILD)/test_pdfview $(BUILD)/test_pdfedit $(BUILD)/test_regex $(BUILD)/test_jsonxml $(BUILD)/test_diffcore $(BUILD)/test_enccore $(BUILD)/test_apicore $(BUILD)/test_dbcore $(BUILD)/test_gitcore $(BUILD)/test_pcapcore $(BUILD)/test_startcore $(BUILD)/test_uninstcore $(BUILD)/test_diskcore $(BUILD)/test_searchcore $(BUILD)/test_dupcore $(BUILD)/test_shredcore $(BUILD)/test_syscore $(BUILD)/test_fontcore $(BUILD)/test_schedcore $(BUILD)/test_clipcore $(BUILD)/test_seccore $(BUILD)/test_totpcore $(BUILD)/test_certcore $(BUILD)/test_fwcore $(BUILD)/test_seccheckcore $(BUILD)/test_usbkeycore $(BUILD)/test_auditreportcore $(BUILD)/test_secnotescore $(BUILD)/test_vnccore $(BUILD)/test_ftpcore $(BUILD)/test_speedcore $(BUILD)/test_portscancore $(BUILD)/test_dnslookcore $(BUILD)/test_wolcore $(BUILD)/test_sharecore $(BUILD)/test_trafficcore $(BUILD)/test_dlcore $(BUILD)/test_conncore $(BUILD)/test_videditcore $(BUILD)/test_audeditcore $(BUILD)/test_imgcore $(BUILD)/test_tageditcore $(BUILD)/test_podcastcore $(BUILD)/test_medialibcore $(BUILD)/test_svgcore $(BUILD)/test_pixcore $(BUILD)/test_palcore $(BUILD)/test_wmcore $(BUILD)/test_mosaiccore $(BUILD)/test_gifcore $(BUILD)/test_qrcore $(BUILD)/test_barcore $(BUILD)/test_model3dcore $(BUILD)/test_pickcore $(BUILD)/test_dictcore $(BUILD)/test_flashcore $(BUILD)/test_srscore $(BUILD)/test_graphcore $(BUILD)/test_unitcore $(BUILD)/test_ptablecore $(BUILD)/test_worldcore $(BUILD)/test_typingcore $(BUILD)/test_progcore $(BUILD)/test_bookcore $(BUILD)/test_readcore $(BUILD)/test_magcore $(BUILD)/test_oskcore $(BUILD)/test_transcore $(BUILD)/test_remapcore $(BUILD)/test_cvdcore $(BUILD)/test_ptrassistcore $(BUILD)/test_braillecore $(BUILD)/test_captioncore $(BUILD)/test_gestcore $(BUILD)/test_kakeibocore $(BUILD)/test_healthcore $(BUILD)/test_recipecore $(BUILD)/test_weathercore $(BUILD)/test_offmapcore $(BUILD)/test_wclockcore $(BUILD)/test_pomodorocore $(BUILD)/test_roulettecore $(BUILD)/test_epubcore $(BUILD)/test_boardcore
> ./$(BUILD)/test_shell
> ./$(BUILD)/test_memory
> ./$(BUILD)/test_desktop
> ./$(BUILD)/test_persist
> ./$(BUILD)/test_diskfs
> ./$(BUILD)/test_net
> ./$(BUILD)/test_mouse
> ./$(BUILD)/test_crypto
> ./$(BUILD)/test_cards
> ./$(BUILD)/test_wav
> ./$(BUILD)/test_shooter
> ./$(BUILD)/test_snapshot
> ./$(BUILD)/test_update
> ./$(BUILD)/test_sheet
> ./$(BUILD)/test_video
> ./$(BUILD)/test_install
> ./$(BUILD)/test_mail
> ./$(BUILD)/test_doc
> ./$(BUILD)/test_inflate
> ./$(BUILD)/test_deflate
> ./$(BUILD)/test_zip
> ./$(BUILD)/test_docx
> ./$(BUILD)/test_slides
> ./$(BUILD)/test_pptx
> ./$(BUILD)/test_security
> ./$(BUILD)/test_compat
> ./$(BUILD)/test_uvc
> ./$(BUILD)/test_pe
> ./$(BUILD)/test_macho
> ./$(BUILD)/test_pqc
> ./$(BUILD)/test_drivers
> ./$(BUILD)/test_fat16
> ./$(BUILD)/test_tls
> ./$(BUILD)/test_drvload
> ./$(BUILD)/test_ime
> ./$(BUILD)/test_mime
> ./$(BUILD)/test_totp
> ./$(BUILD)/test_users
> ./$(BUILD)/test_storepkg
> ./$(BUILD)/test_charset
> ./$(BUILD)/test_pdf
> ./$(BUILD)/test_png
> ./$(BUILD)/test_js
> ./$(BUILD)/test_fde
> ./$(BUILD)/test_hda_cap
> ./$(BUILD)/test_wifi
> ./$(BUILD)/test_calc
> ./$(BUILD)/test_prismv
> ./$(BUILD)/test_pdfview
> ./$(BUILD)/test_pdfedit
> ./$(BUILD)/test_regex
> ./$(BUILD)/test_jsonxml
> ./$(BUILD)/test_diffcore
> ./$(BUILD)/test_enccore
> ./$(BUILD)/test_apicore
> ./$(BUILD)/test_dbcore
> ./$(BUILD)/test_gitcore
> ./$(BUILD)/test_pcapcore
> ./$(BUILD)/test_startcore
> ./$(BUILD)/test_uninstcore
> ./$(BUILD)/test_diskcore
> ./$(BUILD)/test_searchcore
> ./$(BUILD)/test_dupcore
> ./$(BUILD)/test_shredcore
> ./$(BUILD)/test_syscore
> ./$(BUILD)/test_fontcore
> ./$(BUILD)/test_schedcore
> ./$(BUILD)/test_clipcore
> ./$(BUILD)/test_seccore
> ./$(BUILD)/test_totpcore
> ./$(BUILD)/test_certcore
> ./$(BUILD)/test_fwcore
> ./$(BUILD)/test_seccheckcore
> ./$(BUILD)/test_usbkeycore
> ./$(BUILD)/test_auditreportcore
> ./$(BUILD)/test_secnotescore
> ./$(BUILD)/test_vnccore
> ./$(BUILD)/test_ftpcore
> ./$(BUILD)/test_speedcore
> ./$(BUILD)/test_portscancore
> ./$(BUILD)/test_dnslookcore
> ./$(BUILD)/test_wolcore
> ./$(BUILD)/test_sharecore
> ./$(BUILD)/test_trafficcore
> ./$(BUILD)/test_dlcore
> ./$(BUILD)/test_conncore
> ./$(BUILD)/test_videditcore
> ./$(BUILD)/test_audeditcore
> ./$(BUILD)/test_imgcore
> ./$(BUILD)/test_tageditcore
> ./$(BUILD)/test_podcastcore
> ./$(BUILD)/test_medialibcore
> ./$(BUILD)/test_svgcore
> ./$(BUILD)/test_pixcore
> ./$(BUILD)/test_palcore
> ./$(BUILD)/test_wmcore
> ./$(BUILD)/test_mosaiccore
> ./$(BUILD)/test_gifcore
> ./$(BUILD)/test_qrcore
> ./$(BUILD)/test_barcore
> ./$(BUILD)/test_model3dcore
> ./$(BUILD)/test_pickcore
> ./$(BUILD)/test_dictcore
> ./$(BUILD)/test_flashcore
> ./$(BUILD)/test_srscore
> ./$(BUILD)/test_graphcore
> ./$(BUILD)/test_unitcore
> ./$(BUILD)/test_ptablecore
> ./$(BUILD)/test_worldcore
> ./$(BUILD)/test_typingcore
> ./$(BUILD)/test_progcore
> ./$(BUILD)/test_bookcore
> ./$(BUILD)/test_readcore
> ./$(BUILD)/test_magcore
> ./$(BUILD)/test_oskcore
> ./$(BUILD)/test_transcore
> ./$(BUILD)/test_remapcore
> ./$(BUILD)/test_cvdcore
> ./$(BUILD)/test_ptrassistcore
> ./$(BUILD)/test_braillecore
> ./$(BUILD)/test_captioncore
> ./$(BUILD)/test_gestcore
> ./$(BUILD)/test_kakeibocore
> ./$(BUILD)/test_healthcore
> ./$(BUILD)/test_recipecore
> ./$(BUILD)/test_weathercore
> ./$(BUILD)/test_offmapcore
> ./$(BUILD)/test_wclockcore
> ./$(BUILD)/test_pomodorocore
> ./$(BUILD)/test_roulettecore
> ./$(BUILD)/test_epubcore
> ./$(BUILD)/test_boardcore

# カーネルに SSE/MMX/x87 命令が無いことを確認する。起動時の CPU は
# SSE を有効化していないため、1 つでもあると #UD で死ぬ。
check-asm: $(KERNEL)
> @echo "checking kernel for SSE/MMX/x87/AVX/BMI instructions..."
> @objdump -d $(KERNEL) | awk -F'\t' 'NF > 2 {print $$3}' | grep -E "^(movs[sd]|movap[sd]|movup[sd]|movdqu|movdqa|pxor|xorps|padd|psub|pmul|addss|addsd|addps|addpd|subss|subsd|subps|subpd|mulss|mulsd|mulps|mulpd|divss|divsd|divps|divpd|minss|minsd|maxss|maxsd|sqrtss|sqrtsd|cvtss|cvtsd|cvtps|cvtpd|fld|fstp?|fild|fistp?|faddp?|fmulp?|fsubp?|fdivp?|emms|movq %mm|v[a-z]|tzcnt|lzcnt|shlx|shrx|sarx|xsave|xrstor|ldmxcsr|stmxcsr|popcnt)" > $(BUILD)/sse-hits.txt; if [ -s $(BUILD)/sse-hits.txt ]; then echo "FAIL: SSE/MMX/x87/AVX/BMI instructions found:"; head -10 $(BUILD)/sse-hits.txt; exit 1; else echo "ok: no SSE/MMX/x87/AVX/BMI instructions"; fi

# --- QEMU ----------------------------------------------------------------
# sh 経由で呼ぶ: GitHub API 経由のプッシュではスクリプトの実行権限が
# 落ちることがあるため、実行権限に依存しない。
run: $(ISO)
> sh scripts/run-qemu.sh

boot-test: $(ISO)
> python3 scripts/boot-test.py

secureboot-test: $(ISO)
> python3 scripts/secureboot-test.py

boot-test-kbd: $(ISO)
> python3 scripts/boot-test.py --keyboard

desktop-test: $(ISO)
> python3 scripts/desktop-test.py

# virtio-gpu 表示テスト。QEMU 11 (~/workspace/qemu11) が必要。
virtio-gpu-test: $(ISO)
> python3 scripts/virtio-gpu-test.py

settings-gui-test: $(ISO)
> python3 scripts/settings-gui-test.py

wifi-gui-test: $(ISO)
> python3 scripts/wifi-gui-test.py

files-gui-test: $(ISO)
> python3 scripts/files-gui-test.py

ime-apps-test: $(ISO)
> python3 scripts/ime-apps-test.py

mail-setup-test: $(ISO)
> python3 scripts/mail-setup-test.py

policy-test: $(ISO)
> python3 scripts/policy-test.py

taskmgr-test: $(ISO)
> python3 scripts/taskmgr-test.py

auditviewer-test: $(ISO)
> python3 scripts/auditviewer-test.py

diskmgmt-test: $(ISO)
> python3 scripts/diskmgmt-test.py

devmgr-test: $(ISO)
> python3 scripts/devmgr-test.py

perfmon-test: $(ISO)
> python3 scripts/perfmon-test.py

security-app-test: $(ISO)
> python3 scripts/security-app-test.py

calculator-test: $(ISO)
> python3 scripts/calculator-test.py

backup-test: $(ISO)
> python3 scripts/backup-test.py

prismv-test: $(ISO)
> python3 scripts/prismv-test.py

archive-test: $(ISO)
> python3 scripts/archive-test.py

todo-test: $(ISO)
> python3 scripts/todo-test.py

timetracker-test: $(ISO)
> python3 scripts/timetracker-test.py

gantt-test: $(ISO)
> python3 scripts/gantt-test.py

mindmap-test: $(ISO)
> python3 scripts/mindmap-test.py

diagram-test: $(ISO)
> python3 scripts/diagram-test.py

bizcard-test: $(ISO)
> python3 scripts/bizcard-test.py

invoice-test: $(ISO)
> python3 scripts/invoice-test.py

pdfviewer-test: $(ISO)
> python3 scripts/pdfviewer-test.py

pdfeditor-test: $(ISO)
> python3 scripts/pdfeditor-test.py

codeeditor-test: $(ISO)
> python3 scripts/codeeditor-test.py

regex-test: $(ISO)
> python3 scripts/regex-test.py

jsonxml-test: $(ISO)
> python3 scripts/jsonxml-test.py

hexeditor-test: $(ISO)
> python3 scripts/hexeditor-test.py

diffviewer-test: $(ISO)
> python3 scripts/diffviewer-test.py

encode-test: $(ISO)
> python3 scripts/encode-test.py

apiclient-test: $(ISO)
> python3 scripts/apiclient-test.py

dbbrowser-test: $(ISO)
> python3 scripts/dbbrowser-test.py

gitclient-test: $(ISO)
> python3 scripts/gitclient-test.py

pcapview-test: $(ISO)
> python3 scripts/pcapview-test.py

startup-test: $(ISO)
> python3 scripts/startup-test.py

uninstaller-test: $(ISO)
> python3 scripts/uninstaller-test.py

diskusage-test: $(ISO)
> python3 scripts/diskusage-test.py

filesearch-test: $(ISO)
> python3 scripts/filesearch-test.py

dupfinder-test: $(ISO)
> python3 scripts/dupfinder-test.py

shredder-test: $(ISO)
> python3 scripts/shredder-test.py

sysinfo-test: $(ISO)
> python3 scripts/sysinfo-test.py

fontmgr-test: $(ISO)
> python3 scripts/fontmgr-test.py

scheduler-test: $(ISO)
> python3 scripts/scheduler-test.py

cliphist-test: $(ISO)
> python3 scripts/cliphist-test.py

vault-test: $(ISO)
> python3 scripts/vault-test.py

pwgen-test: $(ISO)
> python3 scripts/pwgen-test.py

filecrypt-test: $(ISO)
> python3 scripts/filecrypt-test.py

totpapp-test: $(ISO)
> python3 scripts/totpapp-test.py

certmgr-test: $(ISO)
> python3 scripts/certmgr-test.py

firewall-test: $(ISO)
> python3 scripts/firewall-test.py

seccheck-test: $(ISO)
> python3 scripts/seccheck-test.py

usbkey-test: $(ISO)
> python3 scripts/usbkey-test.py

auditreport-test: $(ISO)
> python3 scripts/auditreport-test.py

secnotes-test: $(ISO)
> python3 scripts/secnotes-test.py

vnc-test: $(ISO)
> python3 scripts/vnc-test.py

ftp-test: $(ISO)
> python3 scripts/ftp-test.py

speed-test: $(ISO)
> python3 scripts/speed-test.py

portscan-test: $(ISO)
> python3 scripts/portscan-test.py

dnslook-test: $(ISO)
> python3 scripts/dnslook-test.py

wol-test: $(ISO)
> python3 scripts/wol-test.py

share-test: $(ISO)
> python3 scripts/share-test.py

traffic-test: $(ISO)
> python3 scripts/traffic-test.py

download-test: $(ISO)
> python3 scripts/download-test.py

connlist-test: $(ISO)
> python3 scripts/connlist-test.py

videdit-test: $(ISO)
> python3 scripts/videdit-test.py

audedit-test: $(ISO)
> python3 scripts/audedit-test.py

screc-test: $(ISO)
> python3 scripts/screc-test.py

shotedit-test: $(ISO)
> python3 scripts/shotedit-test.py

imgconv-test: $(ISO)
> python3 scripts/imgconv-test.py

imgshrink-test: $(ISO)
> python3 scripts/imgshrink-test.py

photoedit-test: $(ISO)
> python3 scripts/photoedit-test.py

tagedit-test: $(ISO)
> python3 scripts/tagedit-test.py

podcast-test: $(ISO)
> python3 scripts/podcast-test.py

medialib-test: $(ISO)
> python3 scripts/medialib-test.py

svgedit-test: $(ISO)
> python3 scripts/svgedit-test.py

pixeledit-test: $(ISO)
> python3 scripts/pixeledit-test.py

palette-test: $(ISO)
> python3 scripts/palette-test.py

watermark-test: $(ISO)
> python3 scripts/watermark-test.py

mosaic-test: $(ISO)
> python3 scripts/mosaic-test.py

gifanim-test: $(ISO)
> python3 scripts/gifanim-test.py

qrcode-test: $(ISO)
> python3 scripts/qrcode-test.py

barcode-test: $(ISO)
> python3 scripts/barcode-test.py

model3d-test: $(ISO)
> python3 scripts/model3d-test.py

colorpick-test: $(ISO)
> python3 scripts/colorpick-test.py

dict-test: $(ISO)
> python3 scripts/dict-test.py

flash-test: $(ISO)
> python3 scripts/flashcard-test.py

srs-test: $(ISO)
> python3 scripts/srs-test.py

funcgraph-test: $(ISO)
> python3 scripts/funcgraph-test.py

unitconv-test: $(ISO)
> python3 scripts/unitconv-test.py

ptable-test: $(ISO)
> python3 scripts/ptable-test.py

worldmap-test: $(ISO)
> python3 scripts/worldmap-test.py

typing-test: $(ISO)
> python3 scripts/typing-test.py

proglearn-test: $(ISO)
> python3 scripts/proglearn-test.py

books-test: $(ISO)
> python3 scripts/books-test.py

reader-test: $(ISO)
> python3 scripts/reader-test.py

magnify-test: $(ISO)
> python3 scripts/magnify-test.py

oskapp-test: $(ISO)
> python3 scripts/oskapp-test.py

transcribe-test: $(ISO)
> python3 scripts/transcribe-test.py

keyremap-test: $(ISO)
> python3 scripts/keyremap-test.py

cvdsim-test: $(ISO)
> python3 scripts/cvdsim-test.py

pointer-test: $(ISO)
> python3 scripts/pointer-test.py

braille-test: $(ISO)
> python3 scripts/braille-test.py

captions-test: $(ISO)
> python3 scripts/captions-test.py

gesture-test: $(ISO)
> python3 scripts/gesture-test.py

kakeibo-test: $(ISO)
> python3 scripts/kakeibo-test.py

health-test: $(ISO)
> python3 scripts/health-test.py

recipe-test: $(ISO)
> python3 scripts/recipe-test.py

weather-test: $(ISO)
> python3 scripts/weather-test.py

offmap-test: $(ISO)
> python3 scripts/offmap-test.py

worldclock-test: $(ISO)
> python3 scripts/worldclock-test.py

pomodoro-test: $(ISO)
> python3 scripts/pomodoro-test.py

roulette-test: $(ISO)
> python3 scripts/roulette-test.py

epub-test: $(ISO)
> python3 scripts/epub-test.py

boardgames-test: $(ISO)
> python3 scripts/boardgames-test.py

launcher-scroll-test: $(ISO)
> python3 scripts/launcher-scroll-test.py

clock-gui-test: $(ISO)
> python3 scripts/clock-gui-test.py

undo-test: $(ISO)
> python3 scripts/undo-test.py

notif-test: $(ISO)
> python3 scripts/notif-test.py

widgets-test: $(ISO)
> python3 scripts/widgets-test.py

admin-gui-test: $(ISO)
> python3 scripts/admin-gui-test.py

apps-mgmt-test: $(ISO)
> python3 scripts/apps-mgmt-test.py

drag-test: $(ISO)
> python3 scripts/drag-test.py

settings-mouse-test: $(ISO)
> python3 scripts/settings-mouse-test.py

wallpaper-test: $(ISO)
> python3 scripts/wallpaper-test.py

power-menu-test: $(ISO)
> python3 scripts/power-menu-test.py

music-test: $(ISO)
> python3 scripts/music-test.py

video-audio-test: $(ISO)
> python3 scripts/video-audio-test.py

recovery-test: $(ISO)
> python3 scripts/recovery-test.py

update-test: $(ISO)
> python3 scripts/update-test.py

kernel-update-test: $(ISO)
> python3 scripts/kernel-update-test.py

clock-test: $(ISO)
> python3 scripts/clock-test.py
ping-test: $(ISO)
> python3 scripts/ping-test.py

ping6-test: $(ISO)
> python3 scripts/ping6-test.py

tcp6-test: $(ISO)
> python3 scripts/tcp6-test.py

# 内蔵アプリのフォルト封じ込めの検証。
appguard-test: $(ISO)
> python3 scripts/appguard-test.py

appisolation-test: $(ISO) $(BUILD)/compat/hello.elf
> python3 scripts/appisolation-test.py

users-rewrap-test: $(ISO)
> python3 scripts/users-rewrap-test.py

dock-drop-test: $(ISO)
> python3 scripts/dock-drop-test.py

admin-destructive-test: $(ISO)
> python3 scripts/admin-destructive-test.py

s3-mouse-test: $(ISO)
> python3 scripts/s3-mouse-test.py

store-test: $(ISO) $(BUILD)/compat/hello.elf
> python3 scripts/store-test.py

serve-test: $(ISO)
> python3 scripts/serve-test.py

serve2-test: $(ISO)
> python3 scripts/serve2-test.py

mail-test: $(ISO)
> python3 scripts/mail-test.py

security-test: $(ISO)
> python3 scripts/security-test.py

compat-test: $(ISO) $(BUILD)/compat/hello.elf
> python3 scripts/compat-test.py

pq-test: $(ISO)
> python3 scripts/pq-test.py

bio-test: $(ISO)
> python3 scripts/bio-test.py

driver-test: $(ISO) $(ARM_KERNEL)
> python3 scripts/driver-test.py

driver-install-test: $(ISO)
> python3 scripts/driver-install-test.py

arm-input-test: $(ARM_KERNEL)
> python3 scripts/arm-input-test.py

soak-test: $(ISO)
> python3 -u scripts/soak-test.py --minutes 30

# 互換レイヤーの実証ゲストを組み立て直す (shell/sample_compat.h
# を作り直す)。カーネルのビルドはこのヘッダを使う。
compat-guests:
> python3 scripts/build-compat-guests.py

# build/compat/hello.elf: appisolation/store/compat tests read it
# directly; build it on demand instead of assuming a prior run.
$(BUILD)/compat/hello.elf: compat/hello.s scripts/build-compat-guests.py
> python3 scripts/build-compat-guests.py

pe-guest:
> python3 scripts/build-pe-guest.py
> python3 scripts/build-pe2-guest.py
> python3 scripts/build-guipe-guest.py
> python3 scripts/build-evilgui-guest.py
> python3 scripts/build-gui2pe-guest.py
> python3 scripts/build-evilgui2-guest.py
> python3 scripts/build-gui3pe-guest.py
> python3 scripts/build-evilgui3-guest.py

install-test: $(ISO)
> python3 scripts/install-test.py

installer-test: $(ISO)
> python3 scripts/installer-test.py

login-test: $(ISO)
> python3 scripts/login-test.py

fde-test: $(ISO)
> python3 scripts/fde-test.py

crypto-test: $(ISO)
> python3 scripts/crypto-test.py

net-test: $(ISO)
> python3 scripts/net-test.py

nvme-test: $(ISO)
> python3 scripts/nvme-test.py

ehci-test: $(ISO)
> python3 scripts/ehci-test.py

xhci-test: $(ISO)
> python3 scripts/xhci-test.py

a11y-test: $(ISO)
> python3 scripts/a11y-test.py

boot-anim-test: $(ISO)
> python3 scripts/boot-anim-test.py

smp-test: $(ISO)
> python3 scripts/smp-test.py

hda-test: $(ISO)
> python3 scripts/hda-test.py

hda-record-test: $(ISO)
> python3 scripts/hda-record-test.py

sdhci-test: $(ISO)
> python3 scripts/sdhci-test.py

.PHONY: power-test
power-test: $(ISO) scripts/power-test.py
> python3 scripts/power-test.py

.PHONY: browser-test
browser-test: $(ISO) scripts/browser-test.py
> python3 scripts/browser-test.py

tablet-test: $(ISO)
> python3 scripts/tablet-test.py

res-test: $(ISO)
> python3 scripts/res-test.py

hub-test: $(ISO)
> python3 scripts/hub-test.py

disk: $(ISO)
> python3 scripts/make-disk.py

disk-boot-test: disk
> python3 scripts/disk-boot-test.py

# --- Live ブート (USB) 版 -------------------------------------------
# USB メモリへそのまま書き込めるディスクイメージ。CD 用 ISO の
# コピーではなく、USB をハードディスクとして起動する実機向けに
# 組んだ専用イメージ (scripts/make-live-usb.py):
#   - MBR のブートコード (limine bios-install) でレガシー BIOS
#     から起動でき、同じ FAT ブートパーティション内の
#     EFI/BOOT/BOOTX64.EFI で UEFI からも起動できる。
#   - パーティションは MBR 形式。GPT の protective MBR には
#     実ブートコードが無く、レガシー経路では原理的に起動
#     できない (旧レシピ = ISO コピーの欠陥)。UEFI は MBR 上の
#     FAT からでもフォールバック起動できるため両立する。
#   - P2 には空の PRISMFS を置く (インストール済みディスクと
#     同じ配置。HDD として接続した場合はカーネルがデータ用に
#     使う。USB ストレージ経由の起動ではカーネルはスティックを
#     ディスクとして扱わず、Live セッションは RAM 上で動く)。
# CD 用 ISO (make iso) の経路は一切変更しない。起動確認は
# live-usb-test (USB ストレージ経由) で行う。
LIVE_USB := $(BUILD)/prismos-live-usb.img

live-usb: $(LIVE_USB)

$(LIVE_USB): $(KERNEL) $(BUILD)/limine/limine limine.conf \
             scripts/make-live-usb.py
> python3 scripts/make-live-usb.py
> @ls -lh $@

live-usb-test: $(LIVE_USB)
> python3 scripts/live-usb-test.py

# --- 仮想環境版 -------------------------------------------------------
# PrismOS インストール済みの VM 用ディスクイメージ (qcow2)。
# make-disk.py の起動可能ディスク (CD なしで起動できる) を
# qcow2 に変換したもの。vm-test で CD なし起動・デスクトップ・
# ファイルの永続化を確認する。
VM_IMG := $(BUILD)/prismos-vm.qcow2

vm-image: $(VM_IMG)

$(VM_IMG): $(KERNEL) $(BUILD)/limine/limine limine.conf
> python3 scripts/make-disk.py
> qemu-img convert -f raw -O qcow2 $(BUILD)/prism-disk-boot.img $@
> @ls -lh $@

vm-test: $(VM_IMG)
> python3 scripts/vm-test.py

# --- デュアルブート (第2の ISO / ディスク) ---
# メニュー設定はここで1回だけ作り、ディスクと ISO で共有する。
$(BUILD)/dualboot-limine.conf:
> @mkdir -p $(dir $@)
> @printf '%s\n' '# Dual-boot menu: PrismOS and the guest system.' 'timeout: 5' 'default_entry: 1' '' '/PrismOS' '    protocol: limine' '    kernel_path: boot():/boot/prismos.elf' '' '/Guest system' '    protocol: limine' '    kernel_path: boot():/boot/guest.elf' > $@

dualboot-disk: $(KERNEL) guest $(BUILD)/dualboot-limine.conf
> python3 scripts/make-dualboot-disk.py

dualboot-test: dualboot-disk
> python3 scripts/dualboot-test.py

# 第2の ISO: ブートメニュー付き (PrismOS / Guest system)。
# build/prismos-dualboot.iso
DUALBOOT_ISO := $(BUILD)/prismos-dualboot.iso

$(DUALBOOT_ISO): $(KERNEL) $(GUEST) $(BUILD)/limine/limine $(BUILD)/dualboot-limine.conf
> @rm -rf $(BUILD)/iso_root_dualboot
> @mkdir -p $(BUILD)/iso_root_dualboot/boot $(BUILD)/iso_root_dualboot/EFI/BOOT
> @cp $(KERNEL) $(BUILD)/iso_root_dualboot/boot/prismos.elf
> @cp $(GUEST) $(BUILD)/iso_root_dualboot/boot/guest.elf
> @cp $(BUILD)/dualboot-limine.conf $(BUILD)/iso_root_dualboot/limine.conf
> @cp $(BUILD)/limine/limine-bios.sys \
       $(BUILD)/limine/limine-bios-cd.bin \
       $(BUILD)/limine/limine-uefi-cd.bin $(BUILD)/iso_root_dualboot/boot/
> @cp $(BUILD)/limine/BOOTX64.EFI $(BUILD)/iso_root_dualboot/EFI/BOOT/
> @xorriso -as mkisofs -R -r -J \
      -b boot/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 \
      -boot-info-table -hfsplus -apm-block-size 2048 \
      --efi-boot boot/limine-uefi-cd.bin -efi-boot-part \
      --efi-boot-image --protective-msdos-label \
      $(BUILD)/iso_root_dualboot -o $@

dualboot-iso: $(DUALBOOT_ISO)

# --- 32bit 版 ---------------------------------------------------------
# long mode を持たない CPU 向けの別カーネル (kernel32/)。
# Limine の Multiboot1 プロトコルで 32bit プロテクトモードの
# まま起動し、64bit 版と同じシェルコア (shell/core.c) と
# VFS を動かす。画面・ディスク・ネットワークは載せていない。
# v86 のような 32bit 専用エミュレータでも起動できる形。
KERNEL32 := $(BUILD)/kernel32.elf
ISO32 := $(BUILD)/prismos-32.iso
K32_CFLAGS := -std=c11 -ffreestanding -fno-stack-protector -fno-pic \
           -MMD -MP \
              -fno-pie -m32 -march=i686 \
              -mno-sse -mno-sse2 -mno-mmx -mno-80387 \
              -fno-asynchronous-unwind-tables -fno-unwind-tables \
              -Wall -Wextra -O2 -I kernel -I shell -I kernel32
K32_SRCS := kernel32/entry32.S kernel32/main32.c kernel32/alloc.c \
            kernel32/div64.c kernel32/entropy32.c kernel32/ata32.c \
            kernel32/platform32.c kernel32/desktop32.c \
            shell/core.c shell/vfs.c shell/diskfs.c \
            kernel/string.c kernel/security.c kernel/crypto.c \
            kernel/settings.c kernel/remapcore.c kernel/gestcore.c kernel/rtc.c kernel/fb.c \
            kernel/jfont.c kernel/jfont_data.c kernel/net.c \
            kernel/netstack.c kernel/fwcore.c kernel/trafficcore.c kernel/conncore.c kernel/e1000.c kernel/pci.c \
            kernel/tls.c
K32_OBJS := $(K32_SRCS:%=$(BUILD)/obj32/%.o)

kernel32: $(KERNEL32)

$(BUILD)/obj32/%.o: %
> @mkdir -p $(dir $@)
> $(CC) $(K32_CFLAGS) -c $< -o $@

$(KERNEL32): $(K32_OBJS) kernel32/linker32.ld
> @mkdir -p $(dir $@)
> $(CC) -m32 -nostdlib -no-pie -z max-page-size=0x1000 \
      -Wl,--build-id=none \
      -T kernel32/linker32.ld $(K32_OBJS) -o $@
> @ls -lh $@

iso32: $(ISO32)

$(ISO32): $(KERNEL32) $(BUILD)/limine/limine limine32.conf
> @rm -rf $(BUILD)/iso_root32
> @mkdir -p $(BUILD)/iso_root32/boot $(BUILD)/iso_root32/EFI/BOOT
> @cp $(KERNEL32) $(BUILD)/iso_root32/boot/prismos32.elf
> @cp limine32.conf $(BUILD)/iso_root32/limine.conf
> @cp $(BUILD)/limine/limine-bios.sys \
       $(BUILD)/limine/limine-bios-cd.bin \
       $(BUILD)/limine/limine-uefi-cd.bin $(BUILD)/iso_root32/boot/
> @cp $(BUILD)/limine/BOOTX64.EFI $(BUILD)/iso_root32/EFI/BOOT/
> @xorriso -as mkisofs -R -r -J \
      -b boot/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 \
      -boot-info-table -hfsplus -apm-block-size 2048 \
      --efi-boot boot/limine-uefi-cd.bin -efi-boot-part \
      --efi-boot-image --protective-msdos-label \
      $(BUILD)/iso_root32 -o $@
> @$(BUILD)/limine/limine bios-install $@
> @ls -lh $@

boot32-test: $(ISO32)
> python3 scripts/boot32-test.py

net32-test: $(ISO32)
> python3 scripts/net32-test.py

gui32-test: $(ISO32)
> python3 scripts/gui32-test.py

disk32-test: $(ISO32)
> python3 scripts/disk32-test.py

# --- ARM 版のカーネル (本物で起動する AArch64 カーネル) -----------
# kernel/arm/ にある AArch64 の入口・例外ベクタ・PL011 UART・
# GIC・汎用タイマ・ページ表と、移植可能な中核ロジック
# (string / pmm / heap / crypto / security / shell コア / VFS)
# をリンクする。起動は AArch64 カーネルイメージ形式の
# raw バイナリ (kernel-arm.bin) を QEMU の virt 構成で
# -kernel から行う (起動規約で DTB が x0 に渡る)。
# RAM の量は DTB から読む (テストは既定 256MB、
# PRISM_ARM_MEM_MB で変更可)。
ARM_KERNEL := $(BUILD)/kernel-arm.elf
ARM_IMAGE := $(BUILD)/kernel-arm.bin
ARM_OBJCOPY ?= $(shell ls /usr/bin/aarch64-*-objcopy 2>/dev/null | head -n 1)
ARM_SRCS := kernel/arm/entry.S kernel/arm/vectors.S \
    kernel/arm/uart.c kernel/arm/gic.c kernel/arm/timer.c \
    kernel/arm/mmu.c kernel/arm/main.c kernel/arm/ramfb.c \
    kernel/arm/fdt.c kernel/arm/virtio.c kernel/arm/virtio_blk.c \
    kernel/arm/virtio_net.c kernel/arm/virtio_input.c \
    kernel/arm/serial_stub.c kernel/arm/entropy_stub.c \
    kernel/arm/pl031.c kernel/netstack.c kernel/fwcore.c kernel/trafficcore.c kernel/conncore.c kernel/net.c \
    kernel/string.c kernel/pmm.c kernel/heap.c kernel/crypto.c \
    kernel/account.c kernel/users.c \
    kernel/security.c kernel/fb.c kernel/jfont.c kernel/totp.c \
    kernel/jfont_data.c kernel/settings.c kernel/remapcore.c kernel/gestcore.c \
    kernel/tls.c shell/core.c \
    shell/vfs.c shell/diskfs.c

arm-kernel: $(ARM_IMAGE)

$(ARM_IMAGE): $(ARM_KERNEL)
> $(ARM_OBJCOPY) -O binary $< $@
> @ls -lh $@

$(ARM_KERNEL): $(ARM_SRCS) kernel/arm/linker.ld \
      $(wildcard kernel/*.h shell/*.h kernel/arm/*.h)
> @if [ -z "$(ARM_CC)" ] || ! command -v $(ARM_CC) >/dev/null 2>&1; then \
      echo "MISSING: AArch64 cross compiler がありません"; \
      exit 1; \
    fi
> @mkdir -p $(dir $@)
> $(ARM_CC) -std=c11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
      -no-pie -mgeneral-regs-only -march=armv8-a -Wall -Wextra -O2 \
      -I kernel -I shell -I kernel/arm \
      -T kernel/arm/linker.ld -nostdlib -Wl,-N \
      $(ARM_SRCS) -o $@
> @ls -lh $@

arm-boot-test: $(ARM_IMAGE)
> python3 scripts/arm-boot-test.py

# --- ARM 版のディスク永続化テスト (virtio-blk、2 回起動) ---
arm-disk-test: $(ARM_IMAGE)
> python3 scripts/arm-disk-test.py

arm-users-test: $(ARM_IMAGE)
> python3 scripts/arm-users-test.py

arm-totp-test: $(ARM_IMAGE)
> python3 scripts/arm-totp-test.py

# --- ARM 版のネットワークテスト (virtio-net、DHCP + HTTP) ---
arm-net-test: $(ARM_IMAGE)
> python3 scripts/arm-net-test.py

# --- ARM 版の画面テスト (ramfb の壁紙・タスクバーを画素で確認) ---
arm-screen-test: $(ARM_IMAGE)
> python3 scripts/arm-screen-test.py

# --- ARM 版の確認 (クロスコンパイル・チェックのみ) ---
# 移植可能なソース (x86 のアセンブリや x86 専用ヘッダを
# 使わないもの) を AArch64 向けにコンパイルするだけの
# チェック。起動する ARM カーネルそのものは `make arm-kernel`
# と `make arm-boot-test` で作って確かめる (フェーズ17で追加)。
# x86 専用の部分 (entry.S、IDT/PIC、PS/2、ATA、SB16、PIT、
# CR3 ページング) は ARM 版には AArch64 の同等品
# (例外レベル、GIC、PL011 UART、汎用タイマ) が要る。
# 通るのは中核のロジック 30 ファイル。main.c は x86 の
# sti/hlt を使うため通らない。
# コンパイラ名は glob で探す (名前そのものをファイルに
# 書かないため)。
ARM_CC ?= $(shell ls /usr/bin/aarch64-*-gcc 2>/dev/null | head -n 1)
ARM_PORTABLE_SRCS := shell/core.c shell/vfs.c shell/diskfs.c \
    kernel/crypto.c kernel/cards.c kernel/wav.c kernel/search.c \
    kernel/settings.c kernel/remapcore.c kernel/gestcore.c kernel/ptrassistcore.c kernel/shooter.c \
    kernel/string.c kernel/pmm.c \
    kernel/heap.c kernel/net.c kernel/desktop.c kernel/fb.c \
    kernel/wallpaper.c shell/sheet.c kernel/video.c kernel/videditcore.c kernel/audeditcore.c kernel/imgcore.c shell/install.c \
    shell/mail.c shell/doc.c shell/inflate.c shell/zip.c shell/docx.c \
    shell/slides.c shell/deflate.c shell/pptx.c shell/xml.c \
    kernel/security.c shell/compat.c \
    shell/sha3.c shell/mlkem.c shell/mldsa.c shell/kex.c

arm-check:
> @if [ -z "$(ARM_CC)" ] || ! command -v $(ARM_CC) >/dev/null 2>&1; then \
      echo "MISSING: AArch64 cross compiler がありません"; \
      exit 1; \
    fi
> @mkdir -p $(BUILD)/arm-check
> @fail=0; \
    for f in $(ARM_PORTABLE_SRCS); do \
      if $(ARM_CC) -std=c11 -ffreestanding -fno-stack-protector \
          -Wall -Wextra -Werror -I kernel -I shell -c "$$f" \
          -o $(BUILD)/arm-check/$$(basename $$f .c).o 2>$(BUILD)/arm-check/$$(basename $$f .c).log; then \
        echo "arm ok: $$f"; \
      else \
        echo "arm FAIL: $$f"; fail=1; \
      fi; \
    done; \
    if [ "$$fail" = 1 ]; then \
      echo "MISSING: ARM クロスコンパイルに失敗したファイルがあります"; \
      exit 1; \
    fi
> @echo "ARM CHECK PASSED: $(words $(ARM_PORTABLE_SRCS)) portable sources compile for AArch64"

# --- 掃除 ----------------------------------------------------------------
clean:
> @rm -rf $(BUILD)/obj $(BUILD)/obj32 $(BUILD)/obj-arm \
      $(BUILD)/kernel.elf $(BUILD)/kernel32.elf \
      $(BUILD)/kernel-arm.elf $(BUILD)/kernel-arm.bin \
      $(BUILD)/iso_root $(BUILD)/iso_root32 \
      $(BUILD)/iso_root_dualboot \
      $(BUILD)/prismos.iso $(BUILD)/prismos.iso.sha256 \
      $(BUILD)/prismos.iso.sig $(BUILD)/prismos32.iso \
      $(BUILD)/prismos-dualboot.iso $(BUILD)/prism-live.img \
      $(BUILD)/prism-vm.qcow2 $(BUILD)/test_* \
      $(BUILD)/guest_hello $(BUILD)/pq-kat512 \
      $(BUILD)/arm-check $(BUILD)/boot.log

distclean: clean
> @rm -rf $(BUILD)/limine $(BUILD)/limine.tar.gz

# --- ISO チェックサムと署名 / 受入チェックリスト ---------------------------
# ISO には SHA-256 チェックサムと ML-DSA-44 署名を付ける (仕様書 §6)。
# 署名は更新マニフェストと同じテスト用鍵 (scripts/pq-sign.py)。
iso-sign: $(ISO)
> @sha256sum $(ISO) > $(BUILD)/prismos.iso.sha256
> @python3 scripts/pq-sign.py $(ISO) $(BUILD)/prismos.iso.sig
> @ls -lh $(BUILD)/prismos.iso.sha256 $(BUILD)/prismos.iso.sig

# 受入チェックリスト (仕様書 §6 の 13 項目を本当に測定・確認する)。
checklist: iso-sign
> @python3 scripts/checklist-test.py

# ヘッダ依存 (-MMD で生成した .d を取り込む)
-include $(shell find $(BUILD)/obj $(BUILD)/obj32 $(BUILD)/obj-arm -name '*.d' 2>/dev/null)
