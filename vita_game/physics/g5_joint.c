/* Fable PX group G5: the joint constraint of the physics solver as Vita C:
 * the relative orientation of the two endpoints (089BE238, 089BE460), the
 * counts of the rows a joint needs (089BE3CC, 089BE834, 089BEA94, 089BEF88)
 * and the row builder (089BF828). Names: sho-rea-decomp
 * and research/rea-native-migration/function-names.csv.
 *
 * A joint record C: +76 the joint description P, +80 and +88 the endpoint
 * references J (word body, u16 part at +4). P: +4 / +32 the endpoint anchors
 * (quaternion at 0, point at 16), +60 the locked axes, +64 / +84 the limit
 * flags of the two sides, +68.. limit values, +140 the drive flags.
 * COP1 arithmetic, the MIPS operand order; the registers the originals leave
 * (v0, v1, f0, f1, odd f21-f31) are recorded in a g5_regs (g5_api.h) and
 * written by the guest entries. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g5_api.h"

void physics_reference_089BE238(void), physics_reference_089BE460(void), physics_reference_089BE834(void);
void physics_reference_089BEA94(void), physics_reference_089BE3CC(void);
void psp_func_08972B04(void), psp_func_089A4998(void);

/* 089BE238 ComputeRelativeQuaternionAndConstraintDerivatives(a, b, r, d):
 * r = conj(a) * b (quaternions x, y, z, w), d = the 4x3 matrix of half
 * products the angular rows use (d row k = 0.5 * the partials of r). */
void g5_joint_relquat(const float a[4], const float b[4], float r[4], float d[12], g5_regs *R) {
    const float xa = a[0], ya = a[1], za = a[2], wa = a[3], xb = b[0], yb = b[1], zb = b[2], wb = b[3];
    const float wawb = g5_mul(wa, wb), waxb = g5_mul(wa, xb), wayb = g5_mul(wa, yb);
    const float xawb = g5_mul(xa, wb), xaxb = g5_mul(xa, xb), xayb = g5_mul(xa, yb);
    const float yawb = g5_mul(ya, wb), yaxb = g5_mul(ya, xb), yayb = g5_mul(ya, yb);
    const float wazb = g5_mul(wa, zb), xazb = g5_mul(xa, zb), zaxb = g5_mul(za, xb), yazb = g5_mul(ya, zb);
    const float zawb = g5_mul(za, wb), zayb = g5_mul(za, yb), zazb = g5_mul(za, zb);
    const float h = 0.5f;
    const float t9 = g5_add(wawb, xaxb), t23 = g5_sub(yaxb, zawb);
    r[1] = g5_add(g5_add(g5_sub(g5_neg(yawb), zaxb), wayb), xazb);
    r[0] = g5_sub(g5_add(g5_sub(waxb, xawb), zayb), yazb);
    r[3] = g5_add(g5_add(t9, yayb), zazb);
    r[2] = g5_add(g5_sub(t23, xayb), wazb);
    const float t23b = g5_sub(t23, wazb), t5 = g5_sub(xazb, wayb);
    d[0] = g5_mul(g5_add(g5_sub(g5_sub(xawb, waxb), yazb), zayb), h);
    d[1] = g5_mul(g5_sub(g5_add(t5, yawb), zaxb), h);
    d[2] = g5_mul(g5_add(g5_add(g5_sub(g5_neg(wazb), xayb), yaxb), zawb), h);
    d[3] = g5_mul(g5_sub(g5_sub(t9, zazb), yayb), h);
    d[5] = g5_mul(g5_sub(g5_add(t5, zaxb), yawb), h);
    d[4] = g5_mul(g5_add(g5_add(g5_add(wazb, xayb), zawb), yaxb), h);
    d[6] = g5_mul(g5_add(t23b, xayb), h);
    const float s16 = g5_add(yazb, zayb), s14 = g5_add(yawb, zaxb), s9 = g5_sub(yayb, zazb), s18 = g5_sub(zazb, yayb);
    d[9] = g5_mul(g5_add(g5_add(s14, xazb), wayb), h);
    d[7] = g5_mul(g5_sub(g5_add(s9, wawb), xaxb), h);
    d[8] = g5_mul(g5_add(g5_add(s16, waxb), xawb), h);
    d[11] = g5_mul(g5_add(g5_sub(s18, xaxb), wawb), h);
    d[10] = g5_mul(g5_sub(g5_sub(s16, xawb), waxb), h);
    G5_F(R, 0, xazb); G5_F(R, 1, xawb); G5_F(R, 21, d[1]); G5_F(R, 23, t23b); G5_F(R, 25, h);
}

PHYS_ENTRY(089BE238) {
    const uint8_t *ap = phys_map(PA0, 16), *bp = phys_map(PA1, 16); uint8_t *rp = phys_map(PA2, 16), *dp = phys_map(PA3, 48);
    if (!ap || !bp || !rp || !dp) { physics_reference_089BE238(); return; }
    float a[4], b[4], r[4], d[12]; g5_regs R = G5_REGS_INIT;
    memcpy(a, ap, 16); memcpy(b, bp, 16);
    g5_joint_relquat(a, b, r, d, &R);
    memcpy(rp, r, 16); memcpy(dp, d, 48); phys_dirty(PA2, 16); phys_dirty(PA3, 48);
    g5_regs_flush(&R);
}

/* 089BE3CC CountEnabledConstraintAxesAtBEThreeCC(C): locked axes of the
 * joint: one per bit 3, 4, 5 and bit 0 of P+60, plus the switch on bits
 * 1-2 (the jump table at 089ED880, read as the original reads it). */
static uint32_t g5j_count_locked(uint32_t C, g5_regs *R) {
    const uint32_t f = phys_r32(phys_r32(C + 76u) + 60u);
    uint32_t v = 0;
    for (uint32_t i = 0, m = 8; i < 3; i++, m <<= 1) if (f & m) v++;
    if (f & 1u) v++;
    const uint32_t t = phys_r32(0x089ED880u + (f & 6u) * 4u);
    switch (t) {
    case 0x089BE43Cu: break;
    case 0x089BE444u: case 0x089BE44Cu: v += 1; break;
    case 0x089BE454u: v += 2; break;
    default: psp_unimplemented(0x089BE434u, "phys g5: unexpected jump table target"); break;
    }
    G5_V0(R, v);
    return v;
}

PHYS_ENTRY(089BE3CC) { PV0 = g5j_count_locked(PA0, NULL); }

/* 089BE460 ResolveConstraintEndpointTransformAtBEFourSixZero(J, anchor, q,
 * *t, m): the endpoint's frame. Its body orientation comes from the body's
 * part record (J+4 != 0xFFFF and a part: its quaternion and an offset) or
 * from its matrix through 08972B04; q = that orientation times the anchor
 * quaternion, m = q as a matrix with the anchor point (minus the part
 * offset) transformed into the body as translation, *t = the body
 * matrix's translation pointer. v0 = the part record (0: none). */
/* A small record: mapped once, checked loads past it. */
static void g5j_ldf(uint32_t a, uint32_t n, float *v) {
    g5_span s; if (!g5_span_map(&s, a, 4u * n)) g5_span_none(&s, a);
    for (uint32_t i = 0; i < n; i++) v[i] = g5_sldf(&s, 4u * i);
}
uint32_t g5_joint_endpoint(uint32_t J, uint32_t anchor, float q[4], uint32_t *tptr, float m[16], g5_regs *Rg) {
    const uint32_t c = phys_r16(J + 4u);
    uint32_t s4 = 0, s5;
    float ox = 0.0f, oy = 0.0f, oz = 0.0f, x, y, z, w;
    if (c != 0xFFFFu) s4 = phys_r32(phys_r32(phys_r32(J) + 16u) + c * 12u + 4u);
    if (s4) {
        g5_span S; if (!g5_span_map(&S, s4, 20)) g5_span_none(&S, s4);
        const uint32_t R = phys_r32(g5_sld32(&S, 0) + 16u), i = g5_sld32(&S, 4);
        ox = g5_sldf(&S, 8); oy = g5_sldf(&S, 12); oz = g5_sldf(&S, 16);
        s5 = phys_r32(R) + i * 64u;
        float qv[4]; g5j_ldf(phys_r32(R + 16u) + i * 16u, 4, qv);
        x = qv[0]; y = qv[1]; z = qv[2]; w = qv[3];
    } else {
        const uint32_t J0 = phys_r32(J);
        if (c != 0xFFFFu) s5 = phys_r32(phys_r32(J0 + 16u) + c * 12u + 8u);
        else s5 = (phys_r32(phys_r32(J0 + 92u) + 64u) & 2u) ? 0u : J0;
        const uint32_t tmp = phys_stack_push(16);
        G5_V0(Rg, g1_matrix_to_quat(tmp, s5));
        float qv[4]; g5j_ldf(tmp, 4, qv);
        x = qv[0]; y = qv[1]; z = qv[2]; w = qv[3];
        phys_stack_pop(16);
    }
    *tptr = s5 + 48u;
    float an[7]; g5j_ldf(anchor, 7, an);
    const float ax = an[0], ay = an[1], az = an[2], aw = an[3];
    q[3] = g5_sub(g5_mul(w, aw), g5_add(g5_add(g5_mul(x, ax), g5_mul(y, ay)), g5_mul(z, az)));
    q[0] = g5_add(g5_add(g5_sub(g5_mul(y, az), g5_mul(z, ay)), g5_mul(ax, w)), g5_mul(x, aw));
    q[1] = g5_add(g5_add(g5_sub(g5_mul(z, ax), g5_mul(x, az)), g5_mul(ay, w)), g5_mul(y, aw));
    q[2] = g5_add(g5_add(g5_sub(g5_mul(x, ay), g5_mul(y, ax)), g5_mul(az, w)), g5_mul(z, aw));
    {
        const float X = q[0], Y = q[1], Z = q[2], W = q[3], two = 2.0f, one = 1.0f;
        const float XX = g5_mul(X, X), YY = g5_mul(Y, Y), ZZ = g5_mul(Z, Z), YZ = g5_mul(Y, Z), XZ = g5_mul(X, Z), XY = g5_mul(X, Y);
        const float WZ = g5_mul(W, Z), WX = g5_mul(W, X), WY = g5_mul(W, Y);
        m[0] = g5_sub(one, g5_mul(g5_add(YY, ZZ), two));
        m[1] = g5_mul(g5_add(XY, WZ), two);
        m[2] = g5_mul(g5_sub(XZ, WY), two);
        m[4] = g5_mul(g5_sub(XY, WZ), two);
        m[5] = g5_sub(one, g5_mul(g5_add(XX, ZZ), two));
        m[6] = g5_mul(g5_add(YZ, WX), two);
        m[8] = g5_mul(g5_add(XZ, WY), two);
        m[9] = g5_mul(g5_sub(YZ, WX), two);
        m[10] = g5_sub(one, g5_mul(g5_add(XX, YY), two));
        m[3] = phys_float(3u);
    }
    g5_span B;
    if (!g5_span_map(&B, s5, 60)) g5_span_none(&B, s5);
    const float d0 = g5_sub(an[4], ox), d1 = g5_sub(an[5], oy), d2 = g5_sub(an[6], oz);
    m[12] = g5_add(g5r3(d0, g5_sldf(&B, 0), d1, g5_sldf(&B, 16), d2, g5_sldf(&B, 32)), g5_sldf(&B, 48));
    m[13] = g5_add(g5r3(d0, g5_sldf(&B, 4), d1, g5_sldf(&B, 20), d2, g5_sldf(&B, 36)), g5_sldf(&B, 52));
    m[14] = g5_add(g5r3(d0, g5_sldf(&B, 8), d1, g5_sldf(&B, 24), d2, g5_sldf(&B, 40)), g5_sldf(&B, 56));
    G5_F(Rg, 0, g5_mul(d0, g5_sldf(&B, 8))); G5_F(Rg, 1, g5_sldf(&B, 40));
    G5_V0(Rg, s4);
    return s4;
}

PHYS_ENTRY(089BE460) {
    float q[4], m[16]; uint32_t t;
    const uint32_t qa = PA2, ta = PA3, ma = PT0;
    if (!phys_map(qa, 16) || !phys_map(ma, 60)) { physics_reference_089BE460(); return; }
    g5_regs R = G5_REGS_INIT;
    g5_joint_endpoint(PA0, PA1, q, &t, m, &R);
    phys_w32(ta, t);
    uint8_t *qp = phys_map(qa, 16), *mp = phys_map(ma, 60);
    memcpy(qp, q, 16); phys_dirty(qa, 16);
    for (int i = 0; i < 15; i++) if (i != 7 && i != 11) phys_stf(mp, 4u * (uint32_t)i, m[i]);
    phys_dirty(ma, 60);
    g5_regs_flush(&R);
}

/* 089BE834 CountAdditionalEnabledConstraintRowsAtBEEightThreeFour(C): the
 * drive rows of the joint (P+140 flags) that its locks and limits leave
 * free. */
#define G5J_P_SIZE 180u
static uint32_t g5j_count_drives(uint32_t C, g5_regs *R) {
    const uint32_t P = phys_r32(C + 76u);
    if (!phys_r32(P + 140u)) { G5_V0(R, 0); return 0; }
    float q1[4], q2[4], m[16], r[4], d[12]; uint32_t t;
    g5_joint_endpoint(C + 80u, P + 4u, q1, &t, m, R);
    g5_joint_endpoint(C + 88u, phys_r32(C + 76u) + 32u, q2, &t, m, R);
    g5_joint_relquat(q1, q2, r, d, R);
    g5_span S; const uint32_t P2 = phys_r32(C + 76u);
    if (!g5_span_map(&S, P2, G5J_P_SIZE)) g5_span_none(&S, P2);
    const uint32_t en = g5_sld32(&S, 140), lock = g5_sld32(&S, 60);
    const float zero = 0.0f, two = 2.0f, one = 1.0f;
    float c = g5_sub(one, g5_mul(g5_add(g5_mul(r[1], r[1]), g5_mul(r[2], r[2])), two));
    uint32_t v = 0;
    for (uint32_t i = 0, b = 8; i < 3; i++, b <<= 1)
        if (!(lock & b) && (en & (b + (b << 8))) && !g5_le(g5_add(g5_sldf(&S, 144), g5_sldf(&S, 148)), zero)) v++;
    if (!(en & 0x707u)) { G5_V0(R, v); return v; }
    if (!(lock & 7u) && (en & 0x07000000u)) {
        if (!g5_le(g5_add(g5_sldf(&S, 168), g5_sldf(&S, 172)), zero)) v += 3;
        { G5_V0(R, v); return v; }
    }
    if (!(lock & 1u) && (en & 0x101u) && !g5_le(g5_add(g5_sldf(&S, 156), g5_sldf(&S, 160)), zero)) v++;
    const uint32_t free = ~lock | 0xFFFFFFF9u;
    if (!free || !(en & 0x606u)) { G5_V0(R, v); return v; }
    c = g5_mul(g5_add(c, one), two);
    const float eps = phys_float(0x3C23D70Au);   /* 0.01 */
    if ((free & 2u) && !g5_le(c, eps) && !g5_le(g5_add(g5_sldf(&S, 168), g5_sldf(&S, 172)), zero)) v++;
    if ((free & 4u) && !g5_le(c, eps) && !g5_le(g5_add(g5_sldf(&S, 168), g5_sldf(&S, 172)), zero)) v++;
    { G5_V0(R, v); return v; }
}

PHYS_ENTRY(089BE834) {
    g5_regs R = G5_REGS_INIT;
    g5j_count_drives(PA0, &R);
    g5_regs_flush(&R);
}

/* 089BEA94 CountViolatedConstraintLimitGroupsAtBEANineFour(C, all): with
 * all != 0 the limit groups present (linear 0x38, twist 1, swing 6 of either
 * side); else the groups whose limit is currently violated: the endpoints'
 * distance past the linear limit, the twist past its cone, the swing past
 * the elliptic cone. */
static uint32_t g5j_count_limits(uint32_t C, uint32_t all, g5_regs *R) {
    const uint32_t P = phys_r32(C + 76u);
    if (!phys_r32(P + 64u) && !phys_r32(P + 84u)) { G5_V0(R, 0); return 0; }
    uint32_t n = 0;
    if (all) {
        const uint32_t f = phys_r32(P + 64u) | phys_r32(P + 84u);
        if (f & 0x38u) n++;
        if (f & 1u) n++;
        if (f & 6u) n++;
        G5_V0(R, n);
        return n;
    }
    float q1[4], q2[4], m1[16], m2[16], r[4], d[12]; uint32_t t;
    g5_joint_endpoint(C + 80u, P + 4u, q1, &t, m1, R);
    g5_joint_endpoint(C + 88u, phys_r32(C + 76u) + 32u, q2, &t, m2, R);
    const float vx = g5_sub(m1[12], m2[12]), vy = g5_sub(m1[13], m2[13]), vz = g5_sub(m1[14], m2[14]);
    g5_joint_relquat(q1, q2, r, d, R);
    const float two = 2.0f, zero = 0.0f, one = 1.0f;
    float sw = g5_mul(g5_sub(g5_mul(r[0], r[1]), g5_mul(r[3], r[2])), two);   /* f20 */
    float sv = g5_mul(g5_add(g5_mul(r[0], r[2]), g5_mul(r[3], r[1])), two);   /* f22 */
    const uint32_t buf = phys_stack_push(32);
    uint8_t *bp = phys_map(buf, 12);
    if (bp) { phys_stf(bp, 0, vx); phys_stf(bp, 4, vy); phys_stf(bp, 8, vz); phys_dirty(buf, 12); }
    else { phys_wf(buf, vx); phys_wf(buf + 4u, vy); phys_wf(buf + 8u, vz); }
    const float len = g2_normalize(buf + 12u, buf);   /* 089A4998's result (the guest entry's f0) */
    G5_F(R, 0, len);
    phys_stack_pop(32);
    g5_span S; const uint32_t Pl = phys_r32(C + 76u);
    if (!g5_span_map(&S, Pl, G5J_P_SIZE)) g5_span_none(&S, Pl);
    uint32_t hit = 0;
    if ((g5_sld32(&S, 64) & 0x38u) && !g5_le(g5_sub(len, g5_sldf(&S, 68)), zero)) hit = 2;
    else if ((g5_sld32(&S, 84) & 0x38u) && !g5_le(g5_sub(len, g5_sldf(&S, 88)), zero)) hit = 1;
    if (hit) n++;
    if ((g5_sld32(&S, 64) & 1u) || (g5_sld32(&S, 84) & 1u)) {
        const float a2 = g5_mul(g5_sldf(&S, 72), g5_sldf(&S, 72)), b2 = g5_mul(g5_sldf(&S, 92), g5_sldf(&S, 92));
        const float ca = g5_sub(one, a2), cb = g5_sub(one, b2);
        hit = 0;
        if ((g5_sld32(&S, 64) & 1u) && !g5_le(g5_sub(g5_mul(g5_mul(a2, r[0]), r[0]), g5_mul(g5_mul(ca, r[3]), r[3])), zero)) hit = 2;
        else if ((g5_sld32(&S, 84) & 1u) && !g5_le(g5_sub(g5_mul(g5_mul(b2, r[0]), r[0]), g5_mul(g5_mul(cb, r[3]), r[3])), zero)) hit = 1;
        if (hit) n++;
    }
    if ((g5_sld32(&S, 64) & 6u) || (g5_sld32(&S, 84) & 6u)) {
        const float cap = phys_float(0x3F7FFFEFu);   /* 0.999999 */
        float c0 = g5_sldf(&S, 96), c1 = g5_sldf(&S, 100), c2 = g5_sldf(&S, 76), c3 = g5_sldf(&S, 80);
        if (!g5_lt(c0, cap)) c0 = cap;
        if (!g5_lt(c1, cap)) c1 = cap;
        if (!g5_lt(c2, cap)) c2 = cap;
        if (!g5_lt(c3, cap)) c3 = cap;
        const float e2 = g5_div(g5_mul(sw, g5_add(c2, one)), g5_sub(one, c2));
        const float e0n = g5_mul(sw, g5_add(c0, one));
        const float e0 = g5_div(e0n, g5_sub(one, c0));
        const float e3 = g5_div(g5_mul(sv, g5_add(c3, one)), g5_sub(one, c3));
        const float e1 = g5_div(g5_mul(sv, g5_add(c1, one)), g5_sub(one, c1));
        const float s = phys_fsqrt(g5_add(g5_mul(r[3], r[3]), g5_mul(r[0], r[0])));
        const float lima = g5_add(g5_mul(sw, e2), g5_mul(sv, e3));
        const float limb = g5_add(g5_mul(sw, e0), g5_mul(sv, e1));
        const float k = g5_mul(g5_mul(s, two), g5_add(s, one));
        const float k2 = g5_mul(k, k);
        (void)e0n;
        hit = 0;
        if ((g5_sld32(&S, 64) & 6u) && g5_lt(k2, lima)) hit = 2;
        else if ((g5_sld32(&S, 84) & 6u) && g5_lt(k2, limb)) hit = 1;
        if (hit) n++;
        G5_F(R, 0, two);
    }
    G5_V0(R, n);
    return n;
}

PHYS_ENTRY(089BEA94) {
    g5_regs R = G5_REGS_INIT;
    g5j_count_limits(PA0, PA1, &R);
    g5_regs_flush(&R);
}

/* 089BEF88 SumThreeOrderedQueryResults(C, all): the rows a joint needs. */
uint32_t g5_joint_row_count(uint32_t C, uint32_t all, g5_regs *R) {
    uint32_t n = g5j_count_locked(C, R);
    n += g5j_count_drives(C, R);
    n += g5j_count_limits(C, all, R);
    G5_V0(R, n);
    return n;
}
PHYS_ENTRY(089BEF88) {
    g5_regs R = G5_REGS_INIT;
    g5_joint_row_count(PA0, PA1, &R);
    g5_regs_flush(&R);
}
