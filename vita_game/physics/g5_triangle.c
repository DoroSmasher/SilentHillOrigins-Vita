/* Fable PX group G5: triangle shape callbacks of the collision code as Vita
 * C (called through the per-shape function tables, so their v0 / f0 / f1 are
 * left exactly as the originals leave them). Names: sho-rea-decomp and
 * research/rea-native-migration/function-names.csv.
 *
 * A triangle record: vertices at +0, +16, +32 (xyz), the face normal at +48,
 * a scalar at +28. COP1 arithmetic in the MIPS operand order. Vector
 * normalisation is 089A4998 (another group's), a direct C call on guest memory
 * (g2_normalize). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g5_common.h"

void physics_reference_089BA290(void), physics_reference_089BA804(void);

static void g5t_normalize(uint32_t out, uint32_t in, uint32_t ret_pc) {
    (void)ret_pc;
    PF(0) = g2_normalize(out, in);   /* f0 = the length, as the guest entry leaves it */
}
static inline float g5t_dot(const float d[3], float x, float y, float z) {
    return g5_add(g5_add(g5_mul(d[0], x), g5_mul(d[1], y)), g5_mul(d[2], z));
}

/* 089BA290 BuildTriangleSupportFeatureForDirection(tri, flip, dir, feat):
 * the triangle's feature furthest along -dir: with dir nearly parallel to
 * the face normal (|n.dir| > 0.7071) the face (3 vertices, wound by flip and
 * the side), else the edge between the two deepest vertices (2 vertices, its
 * normal the part of dir orthogonal to the edge) when dir is not along it,
 * or the deepest vertex alone. feat: +0 normal, +12 depth, +16.. vertices,
 * +80 pointer to them, +84 u16 count, +86 u16 id (tables at 089ED7B8). */
#define G5_EDGE_IDS 0x089ED7B8u
PHYS_ENTRY(089BA290) {
    const uint32_t tri = PA0, dirp = PA2, feat = PA3;
    uint32_t flip = PA1;
    const uint8_t *T = phys_map(tri, 60), *D = phys_map(dirp, 12);
    uint8_t *F = phys_map(feat, 88);
    if (!T || !D || !F) { physics_reference_089BA290(); return; }
    const float d[3] = { phys_ldf(D, 0), phys_ldf(D, 4), phys_ldf(D, 8) };
    const float nd = g5t_dot(d, phys_ldf(T, 48), phys_ldf(T, 52), phys_ldf(T, 56));
    const float p0 = g5t_dot(d, phys_ldf(T, 0), phys_ldf(T, 4), phys_ldf(T, 8));
    const float p1 = g5t_dot(d, phys_ldf(T, 16), phys_ldf(T, 20), phys_ldf(T, 24));
    const float p2 = g5t_dot(d, phys_ldf(T, 32), phys_ldf(T, 36), phys_ldf(T, 40));
    const float f0_entry = g5_mul(d[2], phys_ldf(T, 8)), f1_out = g5_mul(d[1], phys_ldf(T, 20));
    const float s[3] = { g5_neg(p0), g5_neg(p1), g5_neg(p2) };   /* depth of each vertex */
    const uint32_t code = (uint32_t)!g5_le(s[0], s[1]) << 4 | (uint32_t)!g5_le(s[0], s[2]) << 3 | (uint32_t)!g5_le(s[1], s[2]) << 2;
    const uint32_t i0 = (0x00321312u >> code) & 3u, i1 = (0x12300321u >> code) & 3u, i2 = (0x21312300u >> code) & 3u;
    const float c = phys_float(0x3F350481u);   /* 0.70710677 */
    float depth;
    int face = !g5_le(nd, c) || g5_lt(nd, g5_neg(c));
    if (face) {
        float n[3] = { phys_ldf(T, 48), phys_ldf(T, 52), phys_ldf(T, 56) };
        if (g5_lt(nd, 0.0f)) { for (int i = 0; i < 3; i++) n[i] = g5_neg(n[i]); flip = flip == 0; }
        for (int i = 0; i < 3; i++) phys_stf(F, 4u * (uint32_t)i, n[i]);
        phys_st32(F, 80, feat + 16u);
        const uint32_t second = flip ? 16u : 32u, third = flip ? 32u : 16u;
        memcpy(F + 16, T, 12); memcpy(F + 32, T + second, 12); memcpy(F + 48, T + third, 12);
        depth = g5_neg(s[i2]);
        phys_st16(F, 84, 3); phys_st16(F, 86, 0);
        phys_stf(F, 12, depth);
        phys_dirty(feat, 88);
        PF(0) = f0_entry; PF(1) = f1_out; PV0 = feat;
        return;
    }
    /* edge between the deepest vertex i2 and the next one i1 */
    const uint32_t va = 16u * i2, vb = 16u * i1;
    const uint32_t buf = phys_stack_push(16);
    for (uint32_t k = 0; k < 3; k++) phys_wf(buf + 4u * k, g5_sub(phys_ldf(T, va + 4u * k), phys_ldf(T, vb + 4u * k)));
    g5t_normalize(buf, buf, 0x089BA624u);
    const float e[3] = { phys_rf(buf), phys_rf(buf + 4u), phys_rf(buf + 8u) };
    phys_stack_pop(16);
    const float de = g5_add(g5_add(g5_mul(d[0], e[0]), g5_mul(d[1], e[1])), g5_mul(d[2], e[2]));
    phys_st32(F, 80, feat + 16u);
    memcpy(F + 16, T + va, 12);
    if (g5_lt(de, 0.5f)) {
        memcpy(F + 32, T + vb, 12);
        phys_st16(F, 84, 2);
        for (uint32_t k = 0; k < 3; k++) phys_stf(F, 4u * k, g5_add(d[k], g5_neg(g5_mul(e[k], de))));
        phys_dirty(feat, 88);
        g5t_normalize(feat, feat, 0x089BA73Cu);
        phys_st16(F, 86, phys_r16(G5_EDGE_IDS + 2u * i0));
    } else {
        phys_st16(F, 84, 1);
        memcpy(F, D, 12);
        phys_st16(F, 86, phys_r16(G5_EDGE_IDS + 2u * i2 + 6u));
    }
    phys_stf(F, 12, g5_neg(s[i2]));
    phys_dirty(feat, 88);
    PF(1) = f1_out; PV0 = feat;
}

/* 089BA804 BuildTransformedTriangleEdgeDirections(tri, xf, out, edges): the
 * triangle in world space (xf a 3x3 + translation, or none: xf null or the
 * triangle itself), out = its normal (+0) and the scalar at +28 twice (+12,
 * +16), edges = the three unit edge directions v1 - v0, v2 - v0, v2 - v1.
 * v0 = 1. */
PHYS_ENTRY(089BA804) {
    const uint32_t tri = PA0, xf = PA1, out = PA2, edges = PA3;
    const uint8_t *T = phys_map(tri, 60), *X = (xf && xf != tri) ? phys_map(xf, 60) : NULL;
    uint8_t *O = phys_map(out, 20), *E = phys_map(edges, 36);
    if (!T || !O || !E || (xf && xf != tri && !X)) { physics_reference_089BA804(); return; }
    float v[4][3];
    if (X) {
        const float m[12] = { phys_ldf(X, 0), phys_ldf(X, 4), phys_ldf(X, 8), phys_ldf(X, 16), phys_ldf(X, 20), phys_ldf(X, 24),
                              phys_ldf(X, 32), phys_ldf(X, 36), phys_ldf(X, 40), phys_ldf(X, 48), phys_ldf(X, 52), phys_ldf(X, 56) };
        for (int i = 0; i < 3; i++) {
            const float x = phys_ldf(T, 16u * (uint32_t)i), y = phys_ldf(T, 16u * (uint32_t)i + 4u), z = phys_ldf(T, 16u * (uint32_t)i + 8u);
            for (int c = 0; c < 3; c++) v[i][c] = g5_add(g5_add(g5_add(g5_mul(x, m[c]), g5_mul(y, m[3 + c])), g5_mul(z, m[6 + c])), m[9 + c]);
            if (i == 2) PF(1) = x;
        }
        const float x = phys_ldf(T, 48), y = phys_ldf(T, 52), z = phys_ldf(T, 56);
        for (int c = 0; c < 3; c++) v[3][c] = g5_add(g5_add(g5_mul(x, m[c]), g5_mul(y, m[3 + c])), g5_mul(z, m[6 + c]));
    } else {
        for (int i = 0; i < 4; i++) for (int c = 0; c < 3; c++) v[i][c] = phys_ldf(T, 16u * (uint32_t)i + 4u * (uint32_t)c);
    }
    for (int c = 0; c < 3; c++) phys_stf(O, 4u * (uint32_t)c, v[3][c]);
    const float s = phys_ldf(T, 28);
    phys_stf(O, 16, s); phys_stf(O, 12, s);
    phys_dirty(out, 20);
    for (int c = 0; c < 3; c++) {
        phys_stf(E, 4u * (uint32_t)c, g5_sub(v[1][c], v[0][c]));
        phys_stf(E, 12u + 4u * (uint32_t)c, g5_sub(v[2][c], v[0][c]));
        phys_stf(E, 24u + 4u * (uint32_t)c, g5_sub(v[2][c], v[1][c]));
    }
    phys_dirty(edges, 36);
    g5t_normalize(edges, edges, 0x089BAB30u);
    g5t_normalize(edges + 12u, edges + 12u, 0x089BAB3Cu);
    g5t_normalize(edges + 24u, edges + 24u, 0x089BAB48u);
    PV0 = 1;
}
