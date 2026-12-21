/* PrismOS - FTP クライアントの純粋ロジック。
 *
 * 応答コード・PASV 応答・LIST 行の解析と、ファイル名
 * の検証だけを持つ。通信とファイル保存はシェル側
 * (desktop.c) が行う。浮動小数点は使わない。
 *
 * SFTP は SSH 基盤が無いため未対応 (画面にも明記)。
 * ここにあるのは平文 FTP (RFC 959) の解析のみ。
 */
#ifndef PRISM_FTPCORE_H
#define PRISM_FTPCORE_H

#include <stddef.h>
#include <stdint.h>

#define FTP_MAX_ROWS 128
#define FTP_NAME_CAP 64

typedef struct {
    char name[FTP_NAME_CAP];
    uint32_t size;
    uint8_t is_dir;
} ftp_row;

/* 応答行の先頭 3 桁コードを返す。不正なら -1。
 * "230 ..." / "230-..." のどちらも受ける。
 * *final_out には最終行 (コードの後が空白) なら 1。 */
int ftp_reply_code(const char *line, int *final_out);

/* PASV 応答 "227 Entering Passive Mode (h1,h2,h3,h4,p1,p2)"
 * から接続先を取り出す。成功 0。 */
int ftp_parse_pasv(const char *line, char *host_out,
                   size_t host_cap, uint16_t *port_out);

/* LIST の 1 行を解析する。Unix 形式
 * (-rw-r--r-- 1 user group 123 Jan  1  2026 name) と
 * DOS 形式 (01-01-26  12:00AM <DIR> name) に対応。
 * "." と ".." は -2 (除外)、解析不能は -1。 */
int ftp_parse_list_line(const char *line, ftp_row *out);

/* リモートへ送る名前として安全か。改行・制御文字・
 * 先頭の '-' (オプション誤認) を拒否する。 */
int ftp_name_ok(const char *name);

/* ローカル保存名として安全か。パス区切りと ".." を
 * 拒否し、VFS の名前上限 (31 文字) に収まること。 */
int ftp_local_name_ok(const char *name);

/* 接続先 "host" / "host:port" の解析 (既定 21)。
 * 成功 0。 */
int ftp_parse_target(const char *text, char *host_out,
                     size_t host_cap, uint16_t *port_out);

#endif
