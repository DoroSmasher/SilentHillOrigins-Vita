/* Fable PX group G5: 089BEFE0 BuildNormalAndTwoTangentRowsForPointRecords,
 * the contact constraint rows, as Vita C. For each contact point of a
 * manifold: one normal row (penetration bias, restitution of the closing
 * speed) and, unless the manifold is frictionless, two friction rows along
 * tangents at 45 degrees around the slip direction. Rows go to the
 * workspace through the 089BDB80 helper of g5_rows.c.
 *
 * Manifold CT: +0 normal, +172 point count, +180 / +188 the two body
 * references (word body, u16 part at +184 / +192), +196 friction, +200
 * restitution, +206 u16 flags (bit 0: no friction), +208 stiffness. Point i
 * at CT + 40 i: +12 position, +24 depth, +28 material override, +32 slip
 * velocity. COP1 arithmetic in the MIPS operand order. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g5_api.h"

void physics_reference_089BEFE0(void);
void psp_func_0899DA6C(void);

#define G5CT_COUNT   172u
#define G5CT_BODY_A  180u
#define G5CT_BODY_B  188u
#define G5CT_FRICT   196u
#define G5CT_REST    200u
#define G5CT_FLAGS   206u
#define G5CT_STIFF   208u
#define G5_ZERO3   0x089ED844u   /* (0, 0, 0): the position of no body */
#define G5_STIFF_T 0x089ED850u   /* stiffness scale by point count */
#define G5_AXIS_A  0x089ED864u   /* tangent seed when |n.x| < 0.99 */
#define G5_AXIS_B  0x089ED870u
#define G5F_ROW 27                 /* the row record: 108 bytes */

/* The body's part record (0: none), as 089BE460 finds it. */
/* 0899DA6C (group 1) as a C call; the guest entry's v0 = out and f0 = the
 * body's linear velocity x go to R, where a guest entry will leave them. */
static void g5c_point_velocity(g5_regs *R, uint32_t ref, uint32_t pt, uint32_t out) {
    const uint32_t r = g1_point_velocity(ref, pt, out);
    G5_V0(R, r);
    if (R) G5_F(R, 0, phys_rf(phys_r32(phys_r32(phys_r32(ref) + 16u) + 8u) + (phys_r32(ref + 4u) << 5)));
}
static uint32_t g5c_part(const g5_span *C, uint32_t ref) {
    const uint32_t c = g5_sld16(C, ref + 4u);
    return c == 0xFFFFu ? 0u : phys_r32(phys_r32(g5_sld32(C, ref) + 16u) + c * 12u + 4u);
}
static uint32_t g5c_part_pos(uint32_t part) {
    if (!part) return G5_ZERO3;
    return phys_r32(phys_r32(phys_r32(part) + 16u)) + phys_r32(part + 4u) * 64u + 48u;
}
static void g5c_ld3(uint32_t a, float v[3]) {
    g5_span s; if (!g5_span_map(&s, a, 12)) g5_span_none(&s, a);
    for (uint32_t j = 0; j < 3; j++) v[j] = g5_sldf(&s, 4u * j);
}

/* The manifold CT (G5CT_MAP bytes: its header and the first four points) and
 * each point's material override (G5C_MAT bytes) are mapped once; the
 * original's stack frame too (the row record's initial words, the two point
 * velocities 0899DA6C writes). */
#define G5CT_MAP 212u
#define G5C_MAT   52u
void g5_contact_rows(uint32_t Wa, uint32_t CT, float dt, g5_regs *R) {
    uint8_t *W = phys_map(Wa, G5W_SIZE);
    g5_span C;
    if (!W || !g5_span_map(&C, CT, G5CT_MAP)) { g5_regs_flush(R); PA0 = Wa; PA1 = CT; PF(12) = dt; physics_reference_089BEFE0(); return; }
    /* The original's frame: its row record starts out as whatever the stack
     * holds (a body-less side of a row is never written, the word at +104
     * never), and the callees see the same sp. */
    const uint32_t frame = phys_stack_push(304);
    g5_span Fr; if (!g5_span_map(&Fr, frame, 304)) g5_span_none(&Fr, frame);
    uint32_t rowv[G5F_ROW];
    for (uint32_t i = 0; i < G5F_ROW; i++) rowv[i] = g5_sld32(&Fr, 4u * i);
    float *row = (float *)(void *)rowv;
    const uint32_t k = g5_sld32(&C, G5CT_COUNT);
    const float stiff = g5_mul(g5_sldf(&C, G5CT_STIFF), phys_rf(G5_STIFF_T + 4u * k));
    const uint32_t A = g5c_part(&C, G5CT_BODY_A), B = g5c_part(&C, G5CT_BODY_B);
    float posA[3], posB[3];
    g5c_ld3(g5c_part_pos(A), posA); g5c_ld3(g5c_part_pos(B), posB);
    g5r_begin_pair(W, Wa, A, B);
    const float zero = 0.0f, eps = phys_float(0x38D1B717u), big = phys_float(0x7F7FFFFFu);
    const float r99 = phys_float(0x3F7D70A4u), rh = phys_float(0x3F3504F3u);
    const float thr = g5_mul(dt, phys_float(0xBA83126Fu));
    for (uint32_t i = 0; i < g5_sld32(&C, G5CT_COUNT); i++) {
        const uint32_t P = 40u * i;   /* offset in CT */
        const uint32_t vA = 156u, vB = 168u;   /* offsets in the frame */
        for (uint32_t j = 0; j < 6; j++) g5_sstf(&Fr, vA + 4u * j, zero);
        const uint32_t s0 = g5_sld32(&C, P + 28u);
        g5_span M; if (!s0 || !g5_span_map(&M, s0, G5C_MAT)) g5_span_none(&M, s0);
        const uint32_t mf = s0 ? g5_sld32(&M, 32u) : 0u;
        if (s0 && (mf & 8u)) continue;
        const float p[3] = { g5_sldf(&C, P + 12u), g5_sldf(&C, P + 16u), g5_sldf(&C, P + 20u) };
        float rA[3], rB[3];
        for (uint32_t j = 0; j < 3; j++) rA[j] = g5_sub(p[j], posA[j]);
        for (uint32_t j = 0; j < 3; j++) rB[j] = g5_sub(p[j], posB[j]);
        g5_span_flush(&Fr);
        if (A) g5c_point_velocity(R, A, CT + P + 12u, frame + vA);
        if (B) g5c_point_velocity(R, B, CT + P + 12u, frame + vB);
        const float g[3] = { g5_sldf(&C, P + 32u), g5_sldf(&C, P + 36u), g5_sldf(&C, P + 40u) };
        const float g2 = g5_add(g5_add(g5_mul(g[0], g[0]), g5_mul(g[1], g[1])), g5_mul(g[2], g[2]));
        float u[3];
        if (g5_lt(g2, eps)) for (uint32_t j = 0; j < 3; j++) u[j] = g5_sub(g5_sldf(&Fr, vA + 4u * j), g5_sldf(&Fr, vB + 4u * j));
        else for (uint32_t j = 0; j < 3; j++) u[j] = g5_neg(g[j]);
        const float n[3] = { g5_sldf(&C, 0), g5_sldf(&C, 4), g5_sldf(&C, 8) };
        /* the normal row */
        g5r_pair_jacobian((uint8_t *)row, n, rA, rB, A != 0, B != 0);
        float depth = g5_sldf(&C, P + 24u);
        if (!g5_le(depth, zero)) depth = zero;
        row[16] = depth;
        float e;
        if (s0 && (mf & 4u)) { row[18] = g5_sldf(&M, 0); row[24] = g5_sldf(&M, 8u); row[19] = g5_sldf(&M, 4u); }
        else { row[18] = zero; row[19] = zero; row[24] = phys_float(0x3F4CCCCDu); }
        e = (s0 && (mf & 0x20u)) ? g5_sldf(&M, 24u) : g5_sldf(&C, G5CT_REST);
        const float vn = g5_add(g5_add(g5_mul(u[0], n[0]), g5_mul(u[1], n[1])), g5_mul(u[2], n[2]));
        row[23] = big; row[22] = zero; row[21] = big; row[20] = zero;
        row[17] = g5_lt(vn, thr) ? g5_neg(g5_mul(e, vn)) : zero;
        g5r_append_row(W, Wa, (const uint8_t *)row, R);
        G5_F(R, 0, u[0]); G5_F(R, 1, u[2]);
        if (g5_sld16(&C, G5CT_FLAGS) & 1u) continue;
        /* the friction rows */
        row[16] = zero; row[24] = zero; row[17] = zero; row[19] = zero; row[21] = zero; row[20] = zero;
        float t1[3], t2[3];
        if (s0 && (mf & 1u)) {
            for (uint32_t j = 0; j < 3; j++) t1[j] = g5_sldf(&M, 12u + 4u * j);
            t2[0] = g5_sub(g5_mul(t1[1], n[2]), g5_mul(t1[2], n[1]));
            t2[1] = g5_sub(g5_mul(t1[2], n[0]), g5_mul(t1[0], n[2]));
            t2[2] = g5_sub(g5_mul(t1[0], n[1]), g5_mul(t1[1], n[0]));
        } else {
            float c[3];
            c[0] = g5_sub(g5_mul(n[1], u[2]), g5_mul(n[2], u[1]));
            c[1] = g5_sub(g5_mul(n[2], u[0]), g5_mul(n[0], u[2]));
            c[2] = g5_sub(g5_mul(n[0], u[1]), g5_mul(n[1], u[0]));
            const float c2 = g5_add(g5_add(g5_mul(c[0], c[0]), g5_mul(c[1], c[1])), g5_mul(c[2], c[2]));
            if (g5_lt(c2, eps)) {   /* no slip: n x a fixed axis */
                float ax[3]; g5c_ld3(g5_lt(phys_fabs(n[0]), r99) ? G5_AXIS_A : G5_AXIS_B, ax);
                c[0] = g5_sub(g5_mul(n[1], ax[2]), g5_mul(n[2], ax[1]));
                c[1] = g5_sub(g5_mul(n[2], ax[0]), g5_mul(n[0], ax[2]));
                c[2] = g5_sub(g5_mul(n[0], ax[1]), g5_mul(n[1], ax[0]));
            }
            const float inv = g5_div(1.0f, phys_fsqrt(g5_add(g5_add(g5_mul(c[0], c[0]), g5_mul(c[1], c[1])), g5_mul(c[2], c[2]))));
            const float t[3] = { g5_mul(inv, c[0]), g5_mul(inv, c[1]), g5_mul(inv, c[2]) };
            const float b[3] = { g5_sub(g5_mul(t[1], n[2]), g5_mul(t[2], n[1])),
                                 g5_sub(g5_mul(t[2], n[0]), g5_mul(t[0], n[2])),
                                 g5_sub(g5_mul(t[0], n[1]), g5_mul(t[1], n[0])) };
            for (uint32_t j = 0; j < 3; j++) { t1[j] = g5_mul(g5_add(t[j], b[j]), rh); t2[j] = g5_mul(g5_sub(t[j], b[j]), rh); }
        }
        if (s0 && (mf & 2u)) { row[18] = g5_sldf(&M, 40u); row[23] = g5_sldf(&M, 36u); }
        else { row[18] = zero; row[23] = g5_mul(g5_mul(g5_sldf(&C, G5CT_FRICT), stiff), rh); }
        if (s0 && (mf & 0x10u)) row[23] = g5_mul(g5_mul(g5_sldf(&M, 28u), stiff), rh);
        row[22] = g5_neg(row[23]);
        if (!g5_le(g2, eps)) row[17] = g5_add(g5_add(g5_mul(u[0], t1[0]), g5_mul(u[1], t1[1])), g5_mul(u[2], t1[2]));
        g5r_pair_jacobian((uint8_t *)row, t1, rA, rB, A != 0, B != 0);
        g5r_append_row(W, Wa, (const uint8_t *)row, R);
        if (s0 && (mf & 2u)) { row[18] = g5_sldf(&M, 48u); row[23] = g5_sldf(&M, 44u); row[22] = g5_neg(row[23]); }
        if (!g5_le(g2, eps)) row[17] = g5_add(g5_add(g5_mul(u[0], t2[0]), g5_mul(u[1], t2[1])), g5_mul(u[2], t2[2]));
        g5r_pair_jacobian((uint8_t *)row, t2, rA, rB, A != 0, B != 0);
        g5r_append_row(W, Wa, (const uint8_t *)row, R);
    }
    g5_span_flush(&Fr);
    g5r_close_pair(W, Wa, R);
    phys_stack_pop(304);
}

PHYS_ENTRY(089BEFE0) {
    g5_regs R = G5_REGS_INIT;
    g5_contact_rows(PA0, PA1, PF(12), &R);
    g5_regs_flush(&R);
}
