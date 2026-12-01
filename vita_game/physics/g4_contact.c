/* Fable PX, group G4: closest points of two bounded segments and the contact
 * polygon of two touching convex shapes (STATUS_g4.md).
 *
 *  089B0808 SolveBoundedLinePairParameters
 *  089B0560 ProjectPointToPolygonOrClosestBoundaryEdge
 *  089B01D4 ComputeShapePairGapAndSupportMidplane
 *  089B04DC CommitPrimaryQueryBelowFloatThreshold
 *
 * Vectors are three floats (x, y, z) in guest memory; polygons are arrays of
 * 16-byte vertices. The arithmetic is the MIPS's, operation by operation
 * (batch-036, sho-rea-decomp for the structure). */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_contact.h"

void physics_reference_089B0808(void), physics_reference_089B0560(void);
void physics_reference_089B01D4(void), physics_reference_089B04DC(void);
/* guest callees (other groups) */

/* ---- 089B0808 ------------------------------------------------------------
 * Closest points of two segments P1 + s*D1 (s in [lo1, hi1]) and
 * P2 + t*D2 (t in [lo2, hi2]): writes s, t and w, the length of an overlap
 * (parallel segments: a range of s, else 0). Returns 1 when the segments are
 * not parallel (a unique pair), else 0.
 * 089AF7F0 (g3) clamps num/den into [lo, hi]: returns 1 and stores the bound
 * when it clamps, 0 (nothing stored) when num/den lies inside. */
static uint32_t g4_clamp_ratio(float num, float den, float lo, float hi, uint32_t out, uint32_t return_pc){
    (void)return_pc;
    return g3_violated_endpoint(out, num, den, lo, hi);
}

/* The parameter of a point projected on one segment, clamped to [lo, hi]:
 * lo when proj <= dd*lo, else proj/dd when proj < dd*hi, else hi. */
static float g4_clamp_proj(float proj, float dd, float lo, float hi){
    const float dlo = g4_mul(dd, lo);
    if (proj <= dlo) return lo;
    const float dhi = g4_mul(dd, hi);
    return proj < dhi ? g4_div(proj, dd) : hi;
}

static uint32_t g4_segment_pair_core(uint8_t *S, uint8_t *T, uint8_t *W, float lo1, float hi1, float lo2, float hi2, uint32_t p1a, uint32_t d1a,
                         uint32_t p2a, uint32_t d2a, uint32_t sa, uint32_t ta, uint32_t wa){
    const uint8_t *P1 = g4_map(p1a, 12, 0x089B0808u), *D1 = g4_map(d1a, 12, 0x089B0808u);
    const uint8_t *P2 = g4_map(p2a, 12, 0x089B0808u), *D2 = g4_map(d2a, 12, 0x089B0808u);
    const float dd1 = g4_add(g4_add(g4_mul(phys_ldf(D1, 0), phys_ldf(D1, 0)), g4_mul(phys_ldf(D1, 4), phys_ldf(D1, 4))),
                             g4_mul(phys_ldf(D1, 8), phys_ldf(D1, 8)));
    const float dd2 = g4_add(g4_add(g4_mul(phys_ldf(D2, 0), phys_ldf(D2, 0)), g4_mul(phys_ldf(D2, 4), phys_ldf(D2, 4))),
                             g4_mul(phys_ldf(D2, 8), phys_ldf(D2, 8)));
    /* r = P2 - P1 */
    const float rx = g4_sub(phys_ldf(P2, 0), phys_ldf(P1, 0)), ry = g4_sub(phys_ldf(P2, 4), phys_ldf(P1, 4)),
                rz = g4_sub(phys_ldf(P2, 8), phys_ldf(P1, 8));
    if (dd1 == 0.0f) {                       /* segment 1 is a point */
        phys_stf(S, 0, lo1);
        phys_stf(W, 0, 0.0f);
        if (dd2 == 0.0f) { phys_stf(T, 0, lo2); return 0; }
        const float proj = phys_fneg(g4_add(g4_add(g4_mul(phys_ldf(D2, 0), rx), g4_mul(phys_ldf(D2, 4), ry)),
                                            g4_mul(phys_ldf(D2, 8), rz)));
        phys_stf(T, 0, g4_clamp_proj(proj, dd2, lo2, hi2));
        return 0;
    }
    if (dd2 == 0.0f) {                       /* segment 2 is a point */
        phys_stf(T, 0, lo2);
        phys_stf(W, 0, 0.0f);
        const float proj = g4_add(g4_add(g4_mul(phys_ldf(D1, 0), rx), g4_mul(phys_ldf(D1, 4), ry)), g4_mul(phys_ldf(D1, 8), rz));
        phys_stf(S, 0, g4_clamp_proj(proj, dd1, lo1, hi1));
        return 0;
    }
    const float d1x = phys_ldf(D1, 0), d1y = phys_ldf(D1, 4), d1z = phys_ldf(D1, 8);
    const float d2x = phys_ldf(D2, 0), d2y = phys_ldf(D2, 4), d2z = phys_ldf(D2, 8);
    const float d12 = g4_add(g4_add(g4_mul(d1x, d2x), g4_mul(d1y, d2y)), g4_mul(d1z, d2z));
    const float e1 = g4_add(g4_add(g4_mul(d1x, rx), g4_mul(d1y, ry)), g4_mul(d1z, rz));     /* D1.r */
    const float e2 = g4_add(g4_add(g4_mul(d2x, rx), g4_mul(d2y, ry)), g4_mul(d2z, rz));     /* D2.r */
    const float prod = g4_mul(dd1, dd2);
    const float denom = g4_sub(prod, g4_mul(d12, d12));
    if (!(denom <= g4_mul(prod, phys_float(0x38D1B717u)))) {   /* 1e-4: not parallel */
        const float num_s = g4_sub(g4_mul(e1, dd2), g4_mul(d12, e2));
        if (g4_clamp_ratio(num_s, denom, lo1, hi1, sa, 0x089B0A40u)) {
            /* s clamped: t from s, then s again from t */
            const float num_t = g4_sub(g4_mul(phys_ldf(S, 0), d12), e2);
            if (!g4_clamp_ratio(num_t, dd2, lo2, hi2, ta, 0x089B0A6Cu)) {
                phys_stf(T, 0, g4_div(num_t, dd2));
            } else {
                const float num_s2 = g4_add(g4_mul(phys_ldf(T, 0), d12), e1);
                if (!g4_clamp_ratio(num_s2, dd1, lo1, hi1, sa, 0x089B0A98u)) phys_stf(S, 0, g4_div(num_s2, dd1));
            }
        } else {
            const float num_t = g4_sub(g4_mul(d12, e1), g4_mul(dd1, e2));
            if (!g4_clamp_ratio(num_t, denom, lo2, hi2, ta, 0x089B0AE0u)) {
                const float inv = g4_div(1.0f, denom);
                phys_stf(S, 0, g4_mul(inv, num_s));
                phys_stf(T, 0, g4_mul(inv, num_t));
            } else {
                const float num_s2 = g4_add(g4_mul(phys_ldf(T, 0), d12), e1);
                if (!g4_clamp_ratio(num_s2, dd1, lo1, hi1, sa, 0x089B0B0Cu)) phys_stf(S, 0, g4_div(num_s2, dd1));
            }
        }
        phys_stf(W, 0, 0.0f);
        return 1;
    }
    /* parallel: the range of s where the projections of segment 2 overlap */
    const float inv = g4_div(1.0f, prod);
    const float k0 = g4_mul(dd2, inv);
    const float k = g4_mul(d12, k0);           /* ds/dt */
    const float base = g4_mul(e1, k0);
    float t_a = hi2, t_b = lo2;                /* f0, f19 */
    if (!(k <= 0.0f)) { t_a = lo2; t_b = hi2; }
    const float s_b = g4_add(base, g4_mul(k, t_b));   /* f1 */
    const float s_a = g4_add(base, g4_mul(k, t_a));   /* f13 */
    if (s_b <= lo1) { phys_stf(S, 0, lo1); phys_stf(W, 0, 0.0f); phys_stf(T, 0, t_b); return 0; }
    if (hi1 <= s_a) { phys_stf(S, 0, hi1); phys_stf(W, 0, 0.0f); phys_stf(T, 0, t_a); return 0; }
    phys_stf(S, 0, !(lo1 <= s_a) ? lo1 : s_a);
    const float s_hi = hi1 < s_b ? hi1 : s_b;
    const float s0 = phys_ldf(S, 0);
    const float scale = g4_mul(dd1, inv);
    phys_stf(W, 0, g4_sub(s_hi, s0));
    phys_stf(T, 0, g4_mul(g4_sub(g4_mul(phys_ldf(S, 0), d12), e2), scale));
    return 0;
}

/* the three outputs mapped once, stamped once */
uint32_t g4_segment_pair(float lo1, float hi1, float lo2, float hi2, uint32_t p1a, uint32_t d1a,
                         uint32_t p2a, uint32_t d2a, uint32_t sa, uint32_t ta, uint32_t wa){
    uint8_t *S = g4_map(sa, 4, 0x089B0808u), *T = g4_map(ta, 4, 0x089B0808u), *W = g4_map(wa, 4, 0x089B0808u);
    const uint32_t r = g4_segment_pair_core(S, T, W, lo1, hi1, lo2, hi2, p1a, d1a, p2a, d2a, sa, ta, wa);
    g4_dirty(sa, 4); g4_dirty(ta, 4); g4_dirty(wa, 4);
    return r;
}

PHYS_ENTRY(089B0808){
    GUEST_PREEMPT_CHECK(0x089B0808u);
    psp_cpu.r[2] = g4_segment_pair(psp_cpu.f[12], psp_cpu.f[13], psp_cpu.f[14], psp_cpu.f[15],
                                   PA0, PA1, PA2, PA3, PT0, PT1, PT2);
}

/* ---- 089B0560 ------------------------------------------------------------
 * The point Q (q) against a convex polygon of n vertices (16-byte stride)
 * with normal N: the boundary edge Q is most outside of (largest signed
 * distance c^2/|e|^2, c = e . (N x (Q - v))) or none. Inside all edges:
 * writes the projection of Q on the polygon's plane, index n, returns 2.
 * Else the closest point of that edge (089AF70C, g3, the bounded line
 * projection: returns 1 when it clamped to an end) and its index. */
uint32_t g4_point_polygon(uint32_t va, uint32_t n, uint32_t na, uint32_t qa, uint32_t outa, uint32_t idxa){
    const uint8_t *V = g4_map(va, n ? n * 16u : 16u, 0x089B0560u);
    const uint8_t *N = g4_map(na, 12, 0x089B0560u), *Q = g4_map(qa, 12, 0x089B0560u);
    phys_w32(idxa, n);
    float best_c2 = phys_float(0xD0FD87B5u), best_len2 = 1.0f;   /* -3.4e10, 1 */
    for (uint32_t k = 0; k < n; k++) {
        const uint8_t *a = V + 16u * k, *b = V + 16u * g4_next(k, n);
        const float ex = g4_sub(phys_ldf(b, 0), phys_ldf(a, 0)), ey = g4_sub(phys_ldf(b, 4), phys_ldf(a, 4)),
                    ez = g4_sub(phys_ldf(b, 8), phys_ldf(a, 8));
        const float qx = g4_sub(phys_ldf(Q, 0), phys_ldf(a, 0)), qy = g4_sub(phys_ldf(Q, 4), phys_ldf(a, 4)),
                    qz = g4_sub(phys_ldf(Q, 8), phys_ldf(a, 8));
        const float nx = phys_ldf(N, 0), ny = phys_ldf(N, 4), nz = phys_ldf(N, 8);
        const float c = g4_add(g4_add(g4_mul(ex, g4_sub(g4_mul(ny, qz), g4_mul(nz, qy))),
                                      g4_mul(ey, g4_sub(g4_mul(nz, qx), g4_mul(nx, qz)))),
                               g4_mul(ez, g4_sub(g4_mul(nx, qy), g4_mul(ny, qx))));
        if (c < 0.0f) continue;
        const float len2 = g4_add(g4_add(g4_mul(ex, ex), g4_mul(ey, ey)), g4_mul(ez, ez));
        const float c2 = g4_mul(c, c);
        if (g4_mul(best_len2, c2) <= g4_mul(len2, best_c2)) continue;
        best_c2 = c2; phys_w32(idxa, k); best_len2 = len2;
    }
    if (phys_r32(idxa) == n) {
        /* out = Q + N * ((v0 - Q) . N), lane by lane as the MIPS reloads */
        const float dx = g4_sub(phys_ldf(V, 0), phys_ldf(Q, 0)), dy = g4_sub(phys_ldf(V, 4), phys_ldf(Q, 4)),
                    dz = g4_sub(phys_ldf(V, 8), phys_ldf(Q, 8));
        for (int i = 0; i < 3; i++) {
            const float dot = g4_add(g4_add(g4_mul(dx, phys_ldf(N, 0)), g4_mul(dy, phys_ldf(N, 4))), g4_mul(dz, phys_ldf(N, 8)));
            phys_wf(outa + 4u * i, g4_add(phys_ldf(Q, 4u * i), g4_mul(phys_ldf(N, 4u * i), dot)));
        }
        return 2;
    }
    const uint32_t k = phys_r32(idxa);
    const uint8_t *a = V + 16u * k, *b = V + 16u * g4_next(k, n);
    g4_frame f = g4_frame_open(16, 0x089B0560u);
    g4_fs(&f, 0, g4_sub(phys_ldf(b, 0), phys_ldf(a, 0)));
    g4_fs(&f, 4, g4_sub(phys_ldf(b, 4), phys_ldf(a, 4)));
    g4_fs(&f, 8, g4_sub(phys_ldf(b, 8), phys_ldf(a, 8)));
    float pf0, pf1;
    const uint32_t inside = g3_project_on_segment(0.0f, 1.0f, va + 16u * k, f.addr, qa, outa, &pf0, &pf1);
    g4_frame_close(&f);
    return inside;
}

PHYS_ENTRY(089B0560){
    GUEST_PREEMPT_CHECK(0x089B0560u);
    const uint32_t r = g4_point_polygon(PA0, PA1, PA2, PA3, PT0, PT1);
    psp_cpu.r[2] = r;
}

/* ---- 089B01D4 ------------------------------------------------------------
 * pair = {body A, body B}; body+8 shape (shape+76 radius, shape+92 -> kind
 * record +56: byte 0 kind, byte 1 "not a sphere" flag), body+16 transform
 * (+32 axis, +48 position). Writes the separating axis (n_out), the gap
 * along it minus both radii (gap_out) and, when gap <= threshold, the
 * midplane's offset along the axis (mid_out). Two spheres: the axis is the
 * normalised centre difference (089A4998, g2). Else 089AF8F4 / 089AF9EC (A
 * resp. B kind 2, given that body's axis) or 089AFDB0 (g3) find it.
 * Returns 1. */
#define G4_BODY_SHAPE 8u
#define G4_BODY_XFORM 16u
#define G4_SHAPE_RADIUS 76u
#define G4_SHAPE_KIND 92u
#define G4_XFORM_AXIS 32u
#define G4_XFORM_POS 48u
uint32_t g4_pair_gap(float threshold, uint32_t pair, uint32_t na, uint32_t mida, uint32_t gapa){
    g4_saved keep; g4_save(&keep);
    const uint32_t A = phys_r32(pair), B = phys_r32(pair + 4u);
    const uint32_t kA = phys_r32(phys_r32(A + G4_BODY_SHAPE) + G4_SHAPE_KIND) + 56u;
    const uint32_t kB = phys_r32(phys_r32(B + G4_BODY_SHAPE) + G4_SHAPE_KIND) + 56u;
    const uint8_t *KA = g4_map(kA, 2, 0x089B01D4u), *KB = g4_map(kB, 2, 0x089B01D4u);
    g4_frame f = g4_frame_open(24, 0x089B01D4u);   /* +0 offset out, +4 axis, +16 -FLT_MAX, +20 0 */
    float dist, mid;
    if ((uint32_t)phys_ld8(KA, 1) + phys_ld8(KB, 1) == 0u) {
        const uint8_t *PA = g4_map(phys_r32(A + G4_BODY_XFORM) + G4_XFORM_POS, 12, 0x089B01D4u);
        const uint8_t *PB = g4_map(phys_r32(B + G4_BODY_XFORM) + G4_XFORM_POS, 12, 0x089B01D4u);
        phys_wf(na, g4_sub(phys_ldf(PA, 0), phys_ldf(PB, 0)));
        phys_wf(na + 4u, g4_sub(phys_ldf(PA, 4), phys_ldf(PB, 4)));
        phys_wf(na + 8u, g4_sub(phys_ldf(PA, 8), phys_ldf(PB, 8)));
        dist = g2_normalize(na, na);
        const uint8_t *N = g4_map(na, 12, 0x089B01D4u);
        const uint8_t *PB2 = g4_map(phys_r32(B + G4_BODY_XFORM) + G4_XFORM_POS, 12, 0x089B01D4u);
        mid = g4_add(g4_add(g4_mul(phys_ldf(N, 0), phys_ldf(PB2, 0)), g4_mul(phys_ldf(N, 4), phys_ldf(PB2, 4))),
                     g4_mul(phys_ldf(N, 8), phys_ldf(PB2, 8)));
    } else {
        int which = phys_ld8(KA, 0) == 2u ? 1 : phys_ld8(KB, 0) == 2u ? 2 : 0;
        if (which) {
            const uint8_t *X = g4_map(phys_r32((which == 1 ? A : B) + G4_BODY_XFORM) + G4_XFORM_AXIS, 12, 0x089B01D4u);
            const uint32_t x = phys_ld32(X, 0), y = phys_ld32(X, 4), z = phys_ld32(X, 8);
            g4_ws(&f, 4, x); g4_ws(&f, 8, y); g4_ws(&f, 12, z);
            g4_ws(&f, 16, 0xFF7FFFFFu); g4_ws(&f, 20, 0u);
            dist = which == 1 ? g3_axis_face_b_c(pair, f.addr + 4u, na, f.addr) : g3_axis_face_a_c(pair, f.addr + 4u, na, f.addr);
        } else {
            dist = g3_best_axis_c(pair, na, f.addr);
        }
        mid = g4_fl(&f, 0);
    }
    const float rA = phys_rf(phys_r32(phys_r32(pair) + G4_BODY_SHAPE) + G4_SHAPE_RADIUS);
    const float rB = phys_rf(phys_r32(phys_r32(pair + 4u) + G4_BODY_SHAPE) + G4_SHAPE_RADIUS);
    const float gap = g4_sub(g4_sub(dist, rA), rB);
    phys_wf(gapa, gap);
    if (gap <= threshold) phys_wf(mida, g4_add(mid, g4_mul(g4_add(g4_sub(rB, rA), dist), 0.5f)));
    g4_frame_close(&f);
    g4_restore(&keep, G4_S0_S7_FP, 0x155u);   /* the prologue saves s0-s7, fp, f20-f28 even */
    return 1;
}

PHYS_ENTRY(089B01D4){
    GUEST_PREEMPT_CHECK(0x089B01D4u);
    psp_cpu.r[2] = g4_pair_gap(psp_cpu.f[12], PA1, PA2, PA3, PT0);
}

/* ---- 089B04DC ------------------------------------------------------------
 * The pair's gap and axis into the query record (+256 axis, +268 midplane
 * offset, +272 gap); below the threshold the pair is committed
 * (089AA878, g3, builds its support features). Returns 1 when committed. */
uint32_t g4_commit_primary(float threshold, uint32_t pair, uint32_t rec){
    g4_saved keep; g4_save(&keep);
    uint32_t hit = 0;
    if (g4_pair_gap(threshold, pair, rec + 256u, rec + 268u, rec + 272u) && phys_rf(rec + 272u) < threshold) {
        hit = 1;
        g3_pair_support(pair, rec);
    }
    g4_restore(&keep, 0x7u, 0x1u);   /* s0-s2, f20 */
    return hit;
}

PHYS_ENTRY(089B04DC){
    GUEST_PREEMPT_CHECK(0x089B04DCu);
    psp_cpu.r[2] = g4_commit_primary(psp_cpu.f[12], PA1, PA2);
}
