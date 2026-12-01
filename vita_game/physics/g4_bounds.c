/* Fable PX, group G4: per-triangle callbacks of the triangle shape (called
 * through the shape's function table, STATUS_g4.md).
 *
 *  089B9DFC BuildTransformedTriangleUpperLowerBounds
 *  089B9968 ProjectThreeStridedVerticesAndSelectExtrema
 *
 * Both sort three values with the same network: bits = (v0 > v1) << 4 |
 * (v0 > v2) << 3 | (v1 > v2) << 2 (as !(a <= b)), then the 2-bit fields of
 * three constant words at that shift give the indices of the smallest /
 * middle / largest. With a NaN the network can give index 3, past the three
 * values: 089B9968 then reads its own frame (reproduced below), 089B9DFC an
 * uninitialised frame slot (left to the reference). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_api.h"

void physics_reference_089B9DFC(void), physics_reference_089B9968(void);

#define G4_SORT_LO 0x00321312u  /* index of the smallest */
#define G4_SORT_HI 0x21312300u  /* index of the largest */
static inline uint32_t g4_sort_bits(float a, float b, float c){
    return (uint32_t)!(a <= b) << 4 | (uint32_t)!(a <= c) << 3 | (uint32_t)!(b <= c) << 2;
}
static inline uint32_t g4_sort_pick(uint32_t table, uint32_t bits){ return table >> (bits & 31u) & 3u; }

/* 089B9DFC (tri, m, -, out): tri = three vertices at +0/+16/+32, margin at
 * +76; m = an optional 4x4 row matrix (translation at +48) applied to them
 * unless null or tri itself. out+0 = per-axis minimum + margin, out+16 =
 * per-axis maximum - margin (margin > 0). Returns out. */
#define G4_TRI_MARGIN 76u
static int g4_tri_bounds_native(uint32_t tri, uint32_t m, uint32_t out){
    const uint8_t *T = g4_try_map(tri, 80);
    uint8_t *O = g4_try_map(out, 28);
    const uint8_t *M = (m && m != tri) ? g4_try_map(m, 64) : NULL;
    const int overlap = out < tri + 80u && tri < out + 28u;
    if (!T || !O || ((m && m != tri) && !M) || overlap || (M && out < m + 64u && m < out + 28u)) return 0;
    float v[3][3];
    for (int i = 0; i < 3; i++) {
        const uint8_t *p = T + 16 * i;
        if (M) {
            const float x = phys_ldf(p, 0), y = phys_ldf(p, 4), z = phys_ldf(p, 8);
            for (int c = 0; c < 3; c++)
                v[i][c] = g4_add(g4_add(g4_add(g4_mul(x, phys_ldf(M, 4 * c)), g4_mul(y, phys_ldf(M, 16 + 4 * c))),
                                        g4_mul(z, phys_ldf(M, 32 + 4 * c))), phys_ldf(M, 48 + 4 * c));
        } else for (int c = 0; c < 3; c++) v[i][c] = phys_ldf(p, 4 * c);
    }
    uint32_t lo[3], hi[3];
    for (int c = 0; c < 3; c++) {
        const uint32_t bits = g4_sort_bits(v[0][c], v[1][c], v[2][c]);
        lo[c] = g4_sort_pick(G4_SORT_LO, bits); hi[c] = g4_sort_pick(G4_SORT_HI, bits);
        if (lo[c] == 3u || hi[c] == 3u) return 0;
    }
    float mn[3], mx[3];
    for (int c = 0; c < 3; c++) { mx[c] = v[hi[c]][c]; mn[c] = v[lo[c]][c]; }
    const float margin = phys_ldf(T, G4_TRI_MARGIN);
    if (!(margin <= 0.0f))
        for (int c = 0; c < 3; c++) { mn[c] = g4_add(mn[c], margin); mx[c] = g4_sub(mx[c], margin); }
    for (int c = 0; c < 3; c++) { phys_stf(O, 4 * c, mn[c]); phys_stf(O, 16 + 4 * c, mx[c]); }
    g4_dirty(out, 28);
    return 1;
}
/* C interface: the reference where the native cannot be exact (see top). */
uint32_t g4_triangle_bounds(uint32_t tri, uint32_t m, uint32_t out){
    if (g4_tri_bounds_native(tri, m, out)) return out;
    PA0 = tri; PA1 = m; PA3 = out;
    const uint32_t ra = psp_cpu.r[31];
    physics_reference_089B9DFC();
    psp_cpu.r[31] = ra;
    return out;
}
PHYS_ENTRY(089B9DFC){
    GUEST_PREEMPT_CHECK(0x089B9DFCu);
    const uint32_t tri = PA0, m = PA1, out = PA3;
    if (!g4_tri_bounds_native(tri, m, out)) { physics_reference_089B9DFC(); return; }
    psp_cpu.r[2] = out;
}

/* 089B9968 (tri, dir, max_out, min_out): the three vertices (+0/+16/+32)
 * projected on dir; the largest to *max_out, the smallest to *min_out.
 * Returns 1. */
uint32_t g4_triangle_extrema(uint32_t tri, uint32_t dir, uint32_t max_out, uint32_t min_out){
    const uint8_t *T = g4_try_map(tri, 44), *D = g4_try_map(dir, 12);
    if (!T || !D) {
        PA0 = tri; PA1 = dir; PA2 = max_out; PA3 = min_out;
        const uint32_t ra = psp_cpu.r[31];
        physics_reference_089B9968();
        psp_cpu.r[31] = ra;
        return psp_cpu.r[2];
    }
    const float dx = phys_ldf(D, 0), dy = phys_ldf(D, 4), dz = phys_ldf(D, 8);
    uint32_t s[4];   /* the MIPS frame: three dots, then the sort word */
    for (int i = 0; i < 3; i++) {
        const uint8_t *p = T + 16 * i;
        s[i] = phys_bits(g4_add(g4_add(g4_mul(dx, phys_ldf(p, 0)), g4_mul(dy, phys_ldf(p, 4))), g4_mul(dz, phys_ldf(p, 8))));
    }
    const uint32_t bits = g4_sort_bits(phys_float(s[0]), phys_float(s[1]), phys_float(s[2]));
    const uint32_t hi = g4_sort_pick(G4_SORT_HI, bits), lo = g4_sort_pick(G4_SORT_LO, bits);
    s[3] = bits;
    phys_w32(max_out, s[hi]);
    s[3] = hi;
    phys_w32(min_out, s[lo]);
    return 1;
}
PHYS_ENTRY(089B9968){
    GUEST_PREEMPT_CHECK(0x089B9968u);
    psp_cpu.r[2] = g4_triangle_extrema(PA0, PA1, PA2, PA3);
}
