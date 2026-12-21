/* PrismOS — 簡易3Dモデリングの純粋ロジック
 * (110 本プログラム第 49 弾、79/110)。
 *
 * 座標は固定小数点 (256 = 1.0) の整数のみで扱う。
 * プリミティブ (立方体・球・円柱・円錐・四角錐) の
 * 生成、拡大縮小・Y軸回転・平行移動、透視投影、
 * OBJ 形式の書き出しと読み込み (v / f のみ、他は
 * 数えて無視) を行う。描画そのものはゲスト側。
 */
#ifndef PRISM_MODEL3DCORE_H
#define PRISM_MODEL3DCORE_H

#include <stddef.h>
#include <stdint.h>

#define M3_MAX_OBJECTS 8
#define M3_MAX_VERTS 512
#define M3_MAX_FACES 1024

enum {
    M3_CUBE = 0,
    M3_SPHERE,
    M3_CYLINDER,
    M3_CONE,
    M3_PYRAMID,
    M3_CUSTOM /* OBJ 読み込み結果 */
};

typedef struct {
    int32_t x, y, z; /* 固定小数点 256=1.0 */
} m3_vec;

typedef struct {
    uint16_t a, b, c;
    uint8_t obj; /* 由来オブジェクト番号 */
} m3_face;

typedef struct {
    uint8_t type;    /* M3_* */
    int32_t x, y, z; /* 位置 (固定小数点) */
    int32_t scale;   /* 256=等倍 */
    int32_t rot;     /* Y軸回転 0..15 (1段=22.5度) */
    uint32_t color;  /* 0xRRGGBB */
} m3_object;

/* プリミティブ単体の頂点・面を作る (単位サイズ、
 * 中心原点)。戻り値は 0、容量不足や未知の型は -1。 */
int m3_prim(int type, m3_vec *verts, int vcap, int *nv,
            m3_face *faces, int fcap, int *nf);

/* シーン全体のメッシュを組み立てる。custom が非 NULL
 * なら M3_CUSTOM オブジェクトの元メッシュとして使う。
 * 戻り値は 0、容量不足は -1。 */
int m3_build(const m3_object *objs, int nobj,
             const m3_vec *custom_v, int custom_nv,
             const m3_face *custom_f, int custom_nf,
             m3_vec *verts, int vcap, int *nv,
             m3_face *faces, int fcap, int *nf);

/* 透視投影。out_xy は頂点ごとの画面座標、out_z は
 * 奥行き (大きいほど遠い)。zoom は 1 単位あたりの
 * 画素数 (奥行き 0 のとき)。 */
void m3_project(const m3_vec *verts, int nv, int cx, int cy,
                int zoom, int32_t (*out_xy)[2],
                int32_t *out_z);

/* メッシュの検査和 (往復確認用)。 */
uint32_t m3_checksum(const m3_vec *verts, int nv,
                     const m3_face *faces, int nf);

/* OBJ 書き出し。書いたバイト数、容量不足は -1。
 * 座標は小数 4 桁で、固定小数点へ正確に戻る。 */
int m3_obj_write(const m3_vec *verts, int nv,
                 const m3_face *faces, int nf, char *buf,
                 size_t cap);

/* OBJ 読み込み。v と f (三角形・四角形は三角形分割、
 * a/b/c 形式と負の相対添字に対応) だけを解釈し、
 * 他の行は ignored へ数える。戻り値は 0、壊れている
 * 場合は -1。 */
int m3_obj_parse(const char *text, size_t len, m3_vec *verts,
                 int vcap, int *nv, m3_face *faces, int fcap,
                 int *nf, int *ignored);

#endif /* PRISM_MODEL3DCORE_H */
