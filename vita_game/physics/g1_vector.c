/* Fable PX G1: RwV3d helpers of the physics (08995Exx-089962xx).
 *
 *   089961E8 RwV3dLength: f0 = sqrt((x*x + y*y) + z*z).
 *   08996114 RwV3dNormalize(out, in): f0 = 1/len (len when len <= 0, so a
 *            zero vector stays zero), out = in * f0.
 *   08995E38 RwV3dTransformPoints(out, in, n, m): affine, stride 12.
 *   08995EEC RwV3dTransformPoint(out, in, m): one point, affine.
 *   08996020 RwV3dTransformVector(out, in, m): rotation only.
 * Point i: x' = ((x*m0 + y*m16) + z*m32) + m48 (bytes), and so on; every
 * component of a point is read before the first store (in place works). */
#include "g1_common.h"

void physics_reference_08996114(void), physics_reference_08995E38(void), physics_reference_08995EEC(void),
     physics_reference_08996020(void);

float g1_v3d_length(uint32_t v)
{
    const uint8_t *p = phys_map(v, 12);
    const float x = p ? phys_ldf(p, 0) : phys_rf(v), y = p ? phys_ldf(p, 4) : phys_rf(v + 4), z = p ? phys_ldf(p, 8) : phys_rf(v + 8);
    return phys_fsqrt(g1_add(g1_add(g1_mul(x, x), g1_mul(y, y)), g1_mul(z, z)));
}
PHYS_ENTRY(089961E8) { PF(0) = g1_v3d_length(PA0); }

PHYS_ENTRY(08996114)
{
    const uint32_t out = PA0, in = PA1;
    uint8_t *o = phys_map(out, 12); const uint8_t *i = phys_map(in, 12);
    if (!o || !i) { physics_reference_08996114(); return; }
    const float x = phys_ldf(i, 0), y = phys_ldf(i, 4), z = phys_ldf(i, 8);
    float k = phys_fsqrt(g1_add(g1_add(g1_mul(x, x), g1_mul(y, y)), g1_mul(z, z)));
    if (!(k <= 0.0f)) k = g1_div(g1_k(0x3F800000u), k);
    /* in the MIPS's order: y and z are re-read after the previous store */
    phys_stf(o, 0, g1_mul(x, k));
    phys_stf(o, 4, g1_mul(phys_ldf(i, 4), k));
    phys_stf(o, 8, g1_mul(phys_ldf(i, 8), k));
    phys_dirty(out, 12);
    PF(0) = k;
}

PHYS_ENTRY(08995E38)
{
    const uint32_t out = PA0, in = PA1, mat = PA3;
    const int32_t n = (int32_t)PA2;
    if (n <= 0) { PV0 = out; PA2 = (uint32_t)(n - 1); return; }
    const uint32_t bytes = 12u * (uint32_t)n;
    uint8_t *o = (uint32_t)n < 0x00100000u ? phys_map(out, bytes) : NULL;
    const uint8_t *i = o ? phys_map(in, bytes) : NULL, *m = phys_map(mat, 64);
    /* a matrix inside the output would be read after partial stores */
    if (!o || !i || !m || !g1_apart(out, bytes, mat, 64)) { physics_reference_08995E38(); return; }
    G1_PREEMPT(0x08995E38u);
    float z = 0;
    for (int32_t k = 0; k < n; k++) z = g1_affine(o + 12u * (uint32_t)k, i + 12u * (uint32_t)k, m);
    PF(0) = g1_mul(z, phys_ldf(m, 32)); PF(1) = phys_ldf(m, 36);
    phys_dirty(out, bytes);
    PV0 = out; PA0 = out + bytes; PA1 = in + bytes; PA2 = 0xFFFFFFFFu;
}

PHYS_ENTRY(08995EEC)
{
    const uint32_t out = PA0;
    uint8_t *o = phys_map(out, 12); const uint8_t *i = phys_map(PA1, 12), *m = phys_map(PA2, 64);
    if (!o || !i || !m || !g1_apart(out, 12, PA2, 64)) { physics_reference_08995EEC(); return; }
    const float z = g1_affine(o, i, m);
    PF(0) = g1_mul(z, phys_ldf(m, 32)); PF(1) = phys_ldf(m, 36);
    phys_dirty(out, 12);
    PV0 = out;
}

PHYS_ENTRY(08996020)
{
    const uint32_t out = PA0;
    uint8_t *o = phys_map(out, 12); const uint8_t *i = phys_map(PA1, 12), *m = phys_map(PA2, 64);
    if (!o || !i || !m || !g1_apart(out, 12, PA2, 64)) { physics_reference_08996020(); return; }
    const float x = phys_ldf(i, 0), y = phys_ldf(i, 4), z = phys_ldf(i, 8);
    float r[3];
    for (int c = 0; c < 3; c++) {
        const uint32_t k = 4u * (uint32_t)c;
        r[c] = g1_add(g1_mul(z, phys_ldf(m, 32 + k)), g1_add(g1_mul(x, phys_ldf(m, k)), g1_mul(y, phys_ldf(m, 16 + k))));
    }
    phys_stf(o, 0, r[0]); phys_stf(o, 4, r[1]); phys_stf(o, 8, r[2]);
    phys_dirty(out, 12);
    PF(0) = g1_mul(y, phys_ldf(m, 20));
    PV0 = out;
}
