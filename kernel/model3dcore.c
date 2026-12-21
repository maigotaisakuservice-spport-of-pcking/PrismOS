/* PrismOS — 簡易3Dモデリングの純粋ロジック実装。
 * 整数演算のみ (固定小数点 256=1.0)。 */
#include "model3dcore.h"

/* sin(22.5度 * i) * 256 の表。 */
static const int32_t SIN16[16] = {
    0, 98, 181, 237, 256, 237, 181, 98,
    0, -98, -181, -237, -256, -237, -181, -98
};
static int32_t sin16(int i) { return SIN16[i & 15]; }
static int32_t cos16(int i) { return SIN16[(i + 4) & 15]; }

static int add_v(m3_vec *v, int cap, int *n, int32_t x,
                 int32_t y, int32_t z) {
    if (*n >= cap) {
        return -1;
    }
    v[*n].x = x;
    v[*n].y = y;
    v[*n].z = z;
    return (*n)++;
}
static int add_f(m3_face *f, int cap, int *n, int a, int b,
                 int c) {
    if (*n >= cap) {
        return -1;
    }
    f[*n].a = (uint16_t)a;
    f[*n].b = (uint16_t)b;
    f[*n].c = (uint16_t)c;
    f[*n].obj = 0;
    (*n)++;
    return 0;
}

int m3_prim(int type, m3_vec *verts, int vcap, int *nv,
            m3_face *faces, int fcap, int *nf) {
    *nv = 0;
    *nf = 0;
    if (type == M3_CUBE) {
        static const int32_t c[8][3] = {
            {-128, -128, -128}, {128, -128, -128},
            {128, 128, -128},   {-128, 128, -128},
            {-128, -128, 128},  {128, -128, 128},
            {128, 128, 128},    {-128, 128, 128}};
        static const uint8_t q[6][4] = {
            {0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7},
            {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}};
        for (int i = 0; i < 8; i++) {
            if (add_v(verts, vcap, nv, c[i][0], c[i][1],
                      c[i][2]) < 0) {
                return -1;
            }
        }
        for (int i = 0; i < 6; i++) {
            if (add_f(faces, fcap, nf, q[i][0], q[i][1],
                      q[i][2]) != 0 ||
                add_f(faces, fcap, nf, q[i][0], q[i][2],
                      q[i][3]) != 0) {
                return -1;
            }
        }
        return 0;
    }
    if (type == M3_PYRAMID) {
        static const int32_t c[5][3] = {
            {-128, -128, -128}, {128, -128, -128},
            {128, -128, 128},   {-128, -128, 128},
            {0, 160, 0}};
        for (int i = 0; i < 5; i++) {
            if (add_v(verts, vcap, nv, c[i][0], c[i][1],
                      c[i][2]) < 0) {
                return -1;
            }
        }
        for (int i = 0; i < 4; i++) {
            if (add_f(faces, fcap, nf, i, (i + 1) & 3, 4) != 0) {
                return -1;
            }
        }
        if (add_f(faces, fcap, nf, 0, 2, 1) != 0 ||
            add_f(faces, fcap, nf, 0, 3, 2) != 0) {
            return -1;
        }
        return 0;
    }
    if (type == M3_SPHERE) {
        /* 極 2 点 + 緯度 4 段 x 経度 8 分割。半径 144。 */
        int top = add_v(verts, vcap, nv, 0, 144, 0);
        if (top < 0) {
            return -1;
        }
        int ring[4];
        for (int r = 0; r < 4; r++) {
            int lat = 2 + r * 3; /* 22.5度刻みの段 */
            int32_t y = 144 * cos16(lat) / 256;
            int32_t rad = 144 * sin16(lat) / 256;
            ring[r] = *nv;
            for (int s = 0; s < 8; s++) {
                int32_t x = rad * sin16(s * 2) / 256;
                int32_t z = rad * cos16(s * 2) / 256;
                if (add_v(verts, vcap, nv, x, y, z) < 0) {
                    return -1;
                }
            }
        }
        int bot = add_v(verts, vcap, nv, 0, -144, 0);
        if (bot < 0) {
            return -1;
        }
        for (int s = 0; s < 8; s++) {
            int s2 = (s + 1) & 7;
            if (add_f(faces, fcap, nf, top, ring[0] + s,
                      ring[0] + s2) != 0) {
                return -1;
            }
            if (add_f(faces, fcap, nf, bot, ring[3] + s2,
                      ring[3] + s) != 0) {
                return -1;
            }
            for (int r = 0; r < 3; r++) {
                int a = ring[r] + s, b = ring[r] + s2;
                int c = ring[r + 1] + s2, d = ring[r + 1] + s;
                if (add_f(faces, fcap, nf, a, d, c) != 0 ||
                    add_f(faces, fcap, nf, a, c, b) != 0) {
                    return -1;
                }
            }
        }
        return 0;
    }
    if (type == M3_CYLINDER || type == M3_CONE) {
        /* 45度刻みの 8 分割 (22.5度表で正確に表せる)。 */
        int seg = 8;
        int ring0 = *nv;
        for (int s = 0; s < seg; s++) {
            int32_t x = 128 * sin16(s * 2) / 256;
            int32_t z = 128 * cos16(s * 2) / 256;
            if (add_v(verts, vcap, nv, x, -128, z) < 0) {
                return -1;
            }
        }
        int center = add_v(verts, vcap, nv, 0, -128, 0);
        if (center < 0) {
            return -1;
        }
        if (type == M3_CONE) {
            int apex = add_v(verts, vcap, nv, 0, 160, 0);
            if (apex < 0) {
                return -1;
            }
            for (int s = 0; s < seg; s++) {
                int s2 = (s + 1) & 7;
                if (add_f(faces, fcap, nf, ring0 + s,
                          ring0 + s2, apex) != 0 ||
                    add_f(faces, fcap, nf, center, ring0 + s2,
                          ring0 + s) != 0) {
                    return -1;
                }
            }
            return 0;
        }
        int ring1 = *nv;
        for (int s = 0; s < seg; s++) {
            int32_t x = 128 * sin16(s * 2) / 256;
            int32_t z = 128 * cos16(s * 2) / 256;
            if (add_v(verts, vcap, nv, x, 128, z) < 0) {
                return -1;
            }
        }
        int center1 = add_v(verts, vcap, nv, 0, 128, 0);
        if (center1 < 0) {
            return -1;
        }
        for (int s = 0; s < seg; s++) {
            int s2 = (s + 1) & 7;
            if (add_f(faces, fcap, nf, ring0 + s, ring0 + s2,
                      ring1 + s2) != 0 ||
                add_f(faces, fcap, nf, ring0 + s, ring1 + s2,
                      ring1 + s) != 0 ||
                add_f(faces, fcap, nf, center, ring0 + s2,
                      ring0 + s) != 0 ||
                add_f(faces, fcap, nf, center1, ring1 + s,
                      ring1 + s2) != 0) {
                return -1;
            }
        }
        return 0;
    }
    return -1;
}

int m3_build(const m3_object *objs, int nobj,
             const m3_vec *custom_v, int custom_nv,
             const m3_face *custom_f, int custom_nf,
             m3_vec *verts, int vcap, int *nv,
             m3_face *faces, int fcap, int *nf) {
    *nv = 0;
    *nf = 0;
    for (int o = 0; o < nobj; o++) {
        m3_vec pv[M3_MAX_VERTS];
        m3_face pf[M3_MAX_FACES];
        int pnv = 0, pnf = 0;
        if (objs[o].type == M3_CUSTOM) {
            if (custom_v == NULL || custom_nv <= 0) {
                return -1;
            }
            for (int i = 0; i < custom_nv; i++) {
                pv[i] = custom_v[i];
            }
            for (int i = 0; i < custom_nf; i++) {
                pf[i] = custom_f[i];
            }
            pnv = custom_nv;
            pnf = custom_nf;
        } else if (m3_prim(objs[o].type, pv, M3_MAX_VERTS,
                           &pnv, pf, M3_MAX_FACES, &pnf) != 0) {
            return -1;
        }
        if (*nv + pnv > vcap || *nf + pnf > fcap) {
            return -1;
        }
        int base = *nv;
        int32_t sn = sin16(objs[o].rot);
        int32_t cs = cos16(objs[o].rot);
        for (int i = 0; i < pnv; i++) {
            int32_t x = pv[i].x * objs[o].scale / 256;
            int32_t y = pv[i].y * objs[o].scale / 256;
            int32_t z = pv[i].z * objs[o].scale / 256;
            int32_t rx = (x * cs + z * sn) / 256;
            int32_t rz = (z * cs - x * sn) / 256;
            verts[*nv].x = rx + objs[o].x;
            verts[*nv].y = y + objs[o].y;
            verts[*nv].z = rz + objs[o].z;
            (*nv)++;
        }
        for (int i = 0; i < pnf; i++) {
            faces[*nf].a = (uint16_t)(base + pf[i].a);
            faces[*nf].b = (uint16_t)(base + pf[i].b);
            faces[*nf].c = (uint16_t)(base + pf[i].c);
            faces[*nf].obj = (uint8_t)o;
            (*nf)++;
        }
    }
    return 0;
}

void m3_project(const m3_vec *verts, int nv, int cx, int cy,
                int zoom, int32_t (*out_xy)[2],
                int32_t *out_z) {
    for (int i = 0; i < nv; i++) {
        int32_t denom = 1024 + verts[i].z;
        if (denom < 256) {
            denom = 256;
        }
        out_xy[i][0] =
            cx + verts[i].x * zoom * 4 / denom;
        out_xy[i][1] =
            cy - verts[i].y * zoom * 4 / denom;
        out_z[i] = verts[i].z;
    }
}

uint32_t m3_checksum(const m3_vec *verts, int nv,
                     const m3_face *faces, int nf) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < nv; i++) {
        h = (h ^ (uint32_t)verts[i].x) * 16777619u;
        h = (h ^ (uint32_t)verts[i].y) * 16777619u;
        h = (h ^ (uint32_t)verts[i].z) * 16777619u;
    }
    for (int i = 0; i < nf; i++) {
        h = (h ^ faces[i].a) * 16777619u;
        h = (h ^ faces[i].b) * 16777619u;
        h = (h ^ faces[i].c) * 16777619u;
    }
    return h;
}

/* ---- OBJ ---- */
static int put_s(char *buf, size_t cap, size_t *pos,
                 const char *s) {
    while (*s != '\0') {
        if (*pos + 1 >= cap) {
            return -1;
        }
        buf[(*pos)++] = *s++;
    }
    return 0;
}
static int put_u(char *buf, size_t cap, size_t *pos,
                 uint32_t v) {
    char tmp[12];
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    while (n > 0) {
        if (*pos + 1 >= cap) {
            return -1;
        }
        buf[(*pos)++] = tmp[--n];
    }
    return 0;
}
/* 固定小数点 (256=1.0) を小数 4 桁で書く。 */
static int put_fixed(char *buf, size_t cap, size_t *pos,
                     int32_t v) {
    if (v < 0) {
        if (put_s(buf, cap, pos, "-") != 0) {
            return -1;
        }
        v = -v;
    }
    /* v/256 を 10000 倍して四捨五入。 */
    int32_t scaled = (v * 10000 + 128) / 256;
    if (put_u(buf, cap, pos, (uint32_t)(scaled / 10000)) != 0 ||
        put_s(buf, cap, pos, ".") != 0) {
        return -1;
    }
    int32_t frac = scaled % 10000;
    char f[5];
    f[0] = (char)('0' + frac / 1000);
    f[1] = (char)('0' + (frac / 100) % 10);
    f[2] = (char)('0' + (frac / 10) % 10);
    f[3] = (char)('0' + frac % 10);
    f[4] = '\0';
    return put_s(buf, cap, pos, f);
}

int m3_obj_write(const m3_vec *verts, int nv,
                 const m3_face *faces, int nf, char *buf,
                 size_t cap) {
    size_t pos = 0;
    if (put_s(buf, cap, &pos,
              "# PrismOS 3D Modeler\n") != 0) {
        return -1;
    }
    for (int i = 0; i < nv; i++) {
        if (put_s(buf, cap, &pos, "v ") != 0 ||
            put_fixed(buf, cap, &pos, verts[i].x) != 0 ||
            put_s(buf, cap, &pos, " ") != 0 ||
            put_fixed(buf, cap, &pos, verts[i].y) != 0 ||
            put_s(buf, cap, &pos, " ") != 0 ||
            put_fixed(buf, cap, &pos, verts[i].z) != 0 ||
            put_s(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
    }
    for (int i = 0; i < nf; i++) {
        if (put_s(buf, cap, &pos, "f ") != 0 ||
            put_u(buf, cap, &pos, (uint32_t)faces[i].a + 1) != 0 ||
            put_s(buf, cap, &pos, " ") != 0 ||
            put_u(buf, cap, &pos, (uint32_t)faces[i].b + 1) != 0 ||
            put_s(buf, cap, &pos, " ") != 0 ||
            put_u(buf, cap, &pos, (uint32_t)faces[i].c + 1) != 0 ||
            put_s(buf, cap, &pos, "\n") != 0) {
            return -1;
        }
    }
    if (pos >= cap) {
        return -1;
    }
    buf[pos] = '\0';
    return (int)pos;
}

/* 小数文字列を固定小数点へ。読めたら 1。 */
static int parse_fixed(const char **pp, const char *end,
                       int32_t *out) {
    const char *p = *pp;
    int neg = 0;
    if (p < end && (*p == '-' || *p == '+')) {
        neg = *p == '-';
        p++;
    }
    int64_t whole = 0;
    int digits = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        whole = whole * 10 + (*p - '0');
        if (whole > 100000) {
            return 0;
        }
        p++;
        digits++;
    }
    int64_t frac = 0;
    int fdigits = 0;
    if (p < end && *p == '.') {
        p++;
        while (p < end && *p >= '0' && *p <= '9' &&
               fdigits < 6) {
            frac = frac * 10 + (*p - '0');
            p++;
            fdigits++;
        }
        while (p < end && *p >= '0' && *p <= '9') {
            p++; /* 余分な桁は切り捨て */
        }
    }
    if (digits == 0 && fdigits == 0) {
        return 0;
    }
    int64_t scale = 1;
    for (int i = 0; i < fdigits; i++) {
        scale *= 10;
    }
    int64_t v = whole * 256 +
                (frac * 256 + scale / 2) / scale;
    *out = (int32_t)(neg ? -v : v);
    *pp = p;
    return 1;
}
static void skip_sp(const char **pp, const char *end) {
    while (*pp < end && (**pp == ' ' || **pp == '\t')) {
        (*pp)++;
    }
}

int m3_obj_parse(const char *text, size_t len, m3_vec *verts,
                 int vcap, int *nv, m3_face *faces, int fcap,
                 int *nf, int *ignored) {
    *nv = 0;
    *nf = 0;
    *ignored = 0;
    const char *p = text;
    const char *end = text + len;
    while (p < end) {
        const char *line = p;
        while (p < end && *p != '\n') {
            p++;
        }
        const char *lend = p;
        if (p < end) {
            p++;
        }
        const char *q = line;
        skip_sp(&q, lend);
        if (q >= lend || *q == '#') {
            continue;
        }
        if (*q == 'v' && q + 1 < lend &&
            (q[1] == ' ' || q[1] == '\t')) {
            q += 2;
            int32_t c[3];
            int ok = 1;
            for (int i = 0; i < 3; i++) {
                skip_sp(&q, lend);
                if (!parse_fixed(&q, lend, &c[i])) {
                    ok = 0;
                    break;
                }
            }
            if (!ok || add_v(verts, vcap, nv, c[0], c[1],
                             c[2]) < 0) {
                return -1;
            }
        } else if (*q == 'f' && q + 1 < lend &&
                   (q[1] == ' ' || q[1] == '\t')) {
            q += 2;
            int idx[8];
            int ni = 0;
            for (;;) {
                skip_sp(&q, lend);
                if (q >= lend || *q == '#') {
                    break;
                }
                int neg = 0;
                if (*q == '-') {
                    neg = 1;
                    q++;
                }
                long v = 0;
                int digits = 0;
                while (q < lend && *q >= '0' && *q <= '9') {
                    v = v * 10 + (*q - '0');
                    q++;
                    digits++;
                }
                if (digits == 0 || ni >= 8) {
                    return -1;
                }
                /* a/b/c 形式の後半は読み飛ばす。 */
                while (q < lend && *q != ' ' && *q != '\t') {
                    q++;
                }
                int id = neg ? *nv - (int)v : (int)v - 1;
                if (id < 0 || id >= *nv) {
                    return -1;
                }
                idx[ni++] = id;
            }
            if (ni < 3) {
                return -1;
            }
            for (int i = 1; i + 1 < ni; i++) {
                if (add_f(faces, fcap, nf, idx[0], idx[i],
                          idx[i + 1]) != 0) {
                    return -1;
                }
            }
        } else {
            (*ignored)++;
        }
    }
    if (*nv == 0) {
        return -1;
    }
    return 0;
}
