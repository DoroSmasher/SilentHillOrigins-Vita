/* Fable PX G1: the axial (capsule-like) collision shape's callbacks and two
 * world bit helpers.
 *
 * Axial shape: half-length along local z at +64, radius at +76.
 *   089996FC GetBoundingSphere(shape, out): centre 0, out[3] = len + r.
 *   089997E4 ComputeBounds(shape, m, _, box): world AABB, max at box+0,
 *            min at box+16; with m the extent along each axis is
 *            |at_k| * len + r around pos, without m (r, r, len + r).
 *   089998EC BuildSegmentSupportFeature(shape, _, dir, out): the support
 *            feature for dir: out+80 = out+16 (point list), u16 out+84 =
 *            count; one end point (0,0,+-len) with normal dir, or both ends
 *            with the normal dir projected off z and renormalised; out[3] =
 *            normal . first point.
 *   08999AAC CopyThirdMatrixAxis(_, m, _, out): out = m.at, v0 = 1.
 *   08999ADC ShapeMetric: f0 = 0.
 *   08999AE4 ProjectExtent(shape, dir, lo, hi): *hi = |dir.z| * len,
 *            *lo = -*hi, v0 = 1.
 *   0899D008 v0 = word(a0+4) (the world's second child).
 *   0899E5BC SetObjectIndexedMembershipBit(world, obj, on): bit u16(obj+32)
 *            of the bit array word(world+92). */
#include "g1_common.h"

void physics_reference_089997E4(void), physics_reference_089998EC(void);

#define G1_AX_LEN 64u
#define G1_AX_RADIUS 76u

/* len, radius of an axial shape */
static inline void g1_axial_dims(uint32_t s, float *len, float *r)
{
    const uint8_t *p = phys_map(s + G1_AX_LEN, 16);
    if (p) { *len = phys_ldf(p, 0); *r = phys_ldf(p, 12); }
    else { *len = phys_rf(s + G1_AX_LEN); *r = phys_rf(s + G1_AX_RADIUS); }
}

uint32_t g1_axial_sphere(uint32_t s, uint32_t o)
{
    float len, r;
    g1_axial_dims(s, &len, &r);
    uint8_t *q = phys_map(o, 16);
    const float rad = g1_add(r, len);
    if (q) { phys_st32(q, 8, 0); phys_st32(q, 4, 0); phys_st32(q, 0, 0); phys_stf(q, 12, rad); phys_dirty(o, 16); }
    else { phys_w32(o + 8, 0); phys_w32(o + 4, 0); phys_w32(o, 0); phys_wf(o + 12, rad); }
    return o;
}
PHYS_ENTRY(089996FC) { PV0 = g1_axial_sphere(PA0, PA1); }

uint32_t g1_axial_bounds(uint32_t s, uint32_t mat, uint32_t box)
{
    uint8_t *b = phys_map(box, 28);
    const uint8_t *m = mat ? phys_map(mat, 64) : NULL;
    if (!b || (mat && (!m || !g1_apart(box, 28, mat, 64))) || !g1_apart(box, 28, s + G1_AX_LEN, 16)) {
        PA0 = s; PA1 = mat; PA3 = box; physics_reference_089997E4(); return PV0;
    }
    float len, r;
    g1_axial_dims(s, &len, &r);
    if (mat) {
        float e[3];
        for (int k = 0; k < 3; k++) e[k] = g1_add(g1_mul(phys_fabs(phys_ldf(m, 32 + 4u * (uint32_t)k)), len), r);
        for (int k = 0; k < 3; k++) phys_stf(b, 4u * (uint32_t)k, g1_add(phys_ldf(m, 48 + 4u * (uint32_t)k), e[k]));
        for (int k = 0; k < 3; k++) phys_stf(b, 16 + 4u * (uint32_t)k, g1_sub(phys_ldf(m, 48 + 4u * (uint32_t)k), e[k]));
    } else {
        const float z = g1_add(len, r), nr = phys_fneg(r);
        phys_stf(b, 0, r); phys_stf(b, 4, r); phys_stf(b, 16, nr); phys_stf(b, 20, nr);
        phys_stf(b, 8, z); phys_stf(b, 24, phys_fneg(z));
    }
    phys_dirty(box, 28);
    return box;
}
PHYS_ENTRY(089997E4) { PV0 = g1_axial_bounds(PA0, PA1, PA3); }

/* the support feature for dir (read before any store) into out */
uint32_t g1_axial_support(uint32_t s, const float d[3], uint32_t out)
{
    uint8_t *o = phys_map(out, 88);
    float len, r;
    g1_axial_dims(s, &len, &r);
    if (!o) psp_unimplemented(0x089998ECu, "g1: support output does not map");
    const float dz = d[2], zero = g1_k(0);
    phys_st32(o, 80, out + 16u);
    float *p = g1_fp(o, 16);   /* point list */
    float n[3];
    if (dz < g1_k(0x3F000000u) && !(dz <= g1_k(0xBF000000u)) && !(len <= zero)) {
        /* both ends; the normal is dir without its z, renormalised */
        const float k = g1_div(g1_k(0x3F800000u), phys_fsqrt(g1_sub(g1_k(0x3F800000u), g1_mul(dz, dz))));
        phys_stf(p, 0, zero); phys_stf(p, 4, zero); phys_stf(p, 8, phys_fneg(len));
        phys_stf(p, 16, zero); phys_stf(p, 20, zero); phys_stf(p, 24, len);
        phys_st16(o, 84, 2);
        n[0] = g1_mul(k, d[0]); n[1] = g1_mul(k, d[1]); n[2] = zero;
    } else {
        phys_stf(p, 0, zero); phys_stf(p, 4, zero); phys_stf(p, 8, dz < g1_k(0x3F000000u) ? phys_fneg(len) : len);
        phys_st16(o, 84, 1);
        n[0] = d[0]; n[1] = d[1]; n[2] = d[2];
    }
    phys_stf(o, 0, n[0]); phys_stf(o, 4, n[1]); phys_stf(o, 8, n[2]);
    phys_stf(o, 12, g1_add(g1_add(g1_mul(phys_ldf(p, 0), n[0]), g1_mul(phys_ldf(p, 4), n[1])), g1_mul(phys_ldf(p, 8), n[2])));
    phys_dirty(out, 88);
    return out;
}
PHYS_ENTRY(089998EC)
{
    const uint32_t s = PA0, dir = PA2, out = PA3;
    const uint8_t *dp = phys_map(dir, 12);
    if (!dp || !phys_map(out, 88) || !g1_apart(out, 88, dir, 12) || !g1_apart(out, 88, s + G1_AX_LEN, 4)) { physics_reference_089998EC(); return; }
    const float d[3] = { phys_ldf(dp, 0), phys_ldf(dp, 4), phys_ldf(dp, 8) };
    PV0 = g1_axial_support(s, d, out);
}

PHYS_ENTRY(08999AAC)
{
    const uint32_t at = PA1 + 32u, out = PA3;
    const uint8_t *a = phys_map(at, 12); uint8_t *o = phys_map(out, 12);
    if (a && o) { for (uint32_t k = 0; k < 12; k += 4) phys_st32(o, k, phys_ld32(a, k)); phys_dirty(out, 12); }
    else { phys_w32(out, phys_r32(at)); phys_w32(out + 4, phys_r32(at + 4)); phys_w32(out + 8, phys_r32(at + 8)); }
    PV0 = 1;
}

PHYS_ENTRY(08999ADC) { PF(0) = g1_k(0); }

/* extent along dir: hi = |dir.z| * len, lo = -hi */
void g1_axial_extent(uint32_t s, float dz, uint32_t lo, uint32_t hi)
{
    float len, r;
    g1_axial_dims(s, &len, &r);
    const float h = g1_mul(phys_fabs(dz), len);
    phys_wf(hi, h);
    phys_wf(lo, phys_fneg(h));
}
PHYS_ENTRY(08999AE4) { g1_axial_extent(PA0, phys_rf(PA1 + 8), PA2, PA3); PV0 = 1; }

uint32_t g1_world_child(uint32_t w) { return phys_r32(w + 4); }
PHYS_ENTRY(0899D008) { PV0 = g1_world_child(PA0); }

uint32_t g1_set_membership(uint32_t world, uint32_t obj, uint32_t on)
{
    const uint32_t idx = phys_r16(obj + 32);
    const uint32_t w = phys_r32(world + 92) + (idx >> 5) * 4u, bit = 1u << (idx & 31u);
    const uint32_t v = on ? phys_r32(w) | bit : phys_r32(w) & ~bit;
    phys_w32(w, v);
    return world;
}
PHYS_ENTRY(0899E5BC) { PV0 = g1_set_membership(PA0, PA1, PA2); }
