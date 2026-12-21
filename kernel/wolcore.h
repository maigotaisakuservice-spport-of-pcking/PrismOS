/* PrismOS - Wake-on-LAN の純粋ロジック。
 *
 * MAC アドレスの解析とマジックパケットの組み立て、
 * 登録機器一覧の行形式だけを持つ。送信はシェル側が
 * 既存の UDP 経路で行う。対象機器が実際に起きるかは
 * その機器の設定 (実機) に依存する。 */
#ifndef PRISM_WOLCORE_H
#define PRISM_WOLCORE_H

#include <stddef.h>
#include <stdint.h>

#define WOL_PACKET_LEN 102
#define WOL_MAX_DEVICES 16

/* "aa:bb:cc:dd:ee:ff" / "aa-bb-..." / "aabbccddeeff"
 * を解析する。成功 0、失敗 -1。 */
int wol_parse_mac(const char *text, uint8_t mac[6]);
void wol_format_mac(const uint8_t mac[6], char *out,
                    size_t cap);

/* マジックパケット (0xFF x6 + MAC x16) を作る。 */
void wol_build_packet(const uint8_t mac[6],
                      uint8_t out[WOL_PACKET_LEN]);

/* 機器名として使えるか (空白・タブ・改行なし 1〜31)。 */
int wol_name_ok(const char *name);

#endif
