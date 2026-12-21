/* model3dcore の単体テスト。 */
#include <stdio.h>
#include <string.h>

#include "model3dcore.h"

static int checks, failures;
#define check(cond, msg)                                       \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            printf("FAIL: %s\n", msg);                         \
        }                                                      \
    } while (0)

static m3_vec verts[M3_MAX_VERTS];
static m3_face faces[M3_MAX_FACES];
static m3_vec verts2[M3_MAX_VERTS];
static m3_face faces2[M3_MAX_FACES];
static char buf[65536];

int main(void) {
    int nv, nf;
    check(m3_prim(M3_CUBE, verts, M3_MAX_VERTS, &nv, faces,
                  M3_MAX_FACES, &nf) == 0 && nv == 8 && nf == 12,
          "cube 8v 12f");
    check(m3_prim(M3_SPHERE, verts, M3_MAX_VERTS, &nv, faces,
                  M3_MAX_FACES, &nf) == 0 && nv == 34 && nf == 64,
          "sphere 34v 64f");
    check(m3_prim(M3_CYLINDER, verts, M3_MAX_VERTS, &nv, faces,
                  M3_MAX_FACES, &nf) == 0 && nv == 18 && nf == 32,
          "cylinder 18v 32f");
    check(m3_prim(M3_CONE, verts, M3_MAX_VERTS, &nv, faces,
                  M3_MAX_FACES, &nf) == 0 && nv == 10 && nf == 16,
          "cone 10v 16f");
    check(m3_prim(M3_PYRAMID, verts, M3_MAX_VERTS, &nv, faces,
                  M3_MAX_FACES, &nf) == 0 && nv == 5 && nf == 6,
          "pyramid 5v 6f");
    check(m3_prim(99, verts, M3_MAX_VERTS, &nv, faces,
                  M3_MAX_FACES, &nf) == -1,
          "unknown type refused");
    check(m3_prim(M3_CUBE, verts, 4, &nv, faces, M3_MAX_FACES,
                  &nf) == -1,
          "small vertex buffer refused");

    /* シーン構築: 移動・拡大・回転。 */
    m3_object objs[2] = {
        {M3_CUBE, 256, 0, 0, 256, 0, 0xFF0000},
        {M3_SPHERE, -256, 128, 64, 512, 4, 0x00FF00}};
    check(m3_build(objs, 2, NULL, 0, NULL, 0, verts,
                   M3_MAX_VERTS, &nv, faces, M3_MAX_FACES,
                   &nf) == 0 && nv == 42 && nf == 76,
          "scene build counts");
    check(verts[0].x == 256 - 128 && verts[0].y == -128,
          "cube translated");
    /* 球の頂点 (0,144,0) は拡大2倍で y=128+288。 */
    check(verts[8].y == 128 + 288, "sphere scaled");
    check(faces[12].obj == 1, "face owner recorded");

    /* 回転 4 段 = 90 度: x 軸が z 軸へ移る。 */
    m3_object rot[1] = {{M3_CUBE, 0, 0, 0, 256, 4, 0}};
    check(m3_build(rot, 1, NULL, 0, NULL, 0, verts2,
                   M3_MAX_VERTS, &nv, faces2, M3_MAX_FACES,
                   &nf) == 0,
          "rotated build");
    check(verts2[1].x == -128 && verts2[1].z == -128,
          "90 degree rotation maps axes");

    /* 投影: 原点は中心、+x は右、+y は上、遠いほど小さい。 */
    m3_vec pv[3] = {{0, 0, 0}, {256, 256, 0}, {256, 0, 512}};
    int32_t xy[3][2];
    int32_t zz[3];
    m3_project(pv, 3, 400, 300, 90, xy, zz);
    check(xy[0][0] == 400 && xy[0][1] == 300, "origin centered");
    check(xy[1][0] == 490 && xy[1][1] == 210, "x right y up");
    check(xy[2][0] > 400 && xy[2][0] < 490, "farther is smaller");
    check(zz[2] == 512, "depth reported");

    /* OBJ 往復: 検査和が一致する。 */
    check(m3_build(objs, 2, NULL, 0, NULL, 0, verts,
                   M3_MAX_VERTS, &nv, faces, M3_MAX_FACES,
                   &nf) == 0,
          "rebuild for obj");
    uint32_t sum = m3_checksum(verts, nv, faces, nf);
    int n = m3_obj_write(verts, nv, faces, nf, buf, sizeof(buf));
    check(n > 0, "obj written");
    int nv2, nf2, ignored;
    check(m3_obj_parse(buf, (size_t)n, verts2, M3_MAX_VERTS,
                       &nv2, faces2, M3_MAX_FACES, &nf2,
                       &ignored) == 0,
          "obj parsed");
    check(nv2 == nv && nf2 == nf, "obj counts round trip");
    check(m3_checksum(verts2, nv2, faces2, nf2) == sum,
          "obj checksum round trip");
    check(ignored == 0, "no ignored lines in own obj");

    /* 外部 OBJ: 四角形・a/b/c 形式・負添字・未知行。 */
    const char *ext =
        "mtllib x.mtl\n"
        "v 0 0 0\nv 1.5 0 0\nv 1.5 1 0\nv 0 1 0\n"
        "vn 0 0 1\nvt 0 0\n"
        "f 1/1/1 2/1/1 3/1/1 4/1/1\n"
        "f -4 -2 -1\n"
        "usemtl foo\n";
    check(m3_obj_parse(ext, strlen(ext), verts2, M3_MAX_VERTS,
                       &nv2, faces2, M3_MAX_FACES, &nf2,
                       &ignored) == 0,
          "external obj parsed");
    check(nv2 == 4 && nf2 == 3, "quad split and negative index");
    check(verts2[1].x == 384, "1.5 parsed to fixed point");
    check(ignored == 4, "unknown lines counted");
    check(m3_obj_parse("v a b c\n", 8, verts2, M3_MAX_VERTS,
                       &nv2, faces2, M3_MAX_FACES, &nf2,
                       &ignored) == -1,
          "broken vertex refused");
    check(m3_obj_parse("f 1 2 3\n", 8, verts2, M3_MAX_VERTS,
                       &nv2, faces2, M3_MAX_FACES, &nf2,
                       &ignored) == -1,
          "face without vertices refused");
    check(m3_obj_write(verts, nv, faces, nf, buf, 16) == -1,
          "small obj buffer refused");

    printf("test_model3dcore: %d checks, %d failures\n", checks,
           failures);
    return failures ? 1 : 0;
}
