/* Fable PX G3 (2026-11-01): box/box separating-axis selection and the small
 * geometric helpers of the contact generator, as Vita C.
 *
 *  089AFDB0 SelectBestAxisFromFaceAndCrossCandidates: the two bodies' face
 *    planes and edges (their shapes' fill callbacks), then the face axes of
 *    body 1 (089AF8F4) and body 0 (089AF9EC) and the edge-cross axes
 *    (089AF840): keeps the axis of the largest separation; without
 *    candidates, the stabilised centre difference (089AFAE4 + 089AF840).
 *  089AF840 ChooseProjectedSeparationAndOrientAxis, 089AF8F4 / 089AF9EC
 *    SelectSeparationAxisAgainstSecond/FirstObject: the separation of the two
 *    bodies' projections (0899BBC4, group G1, guest) on one axis, the axis
 *    flipped to point from body 0 to body 1.
 *  089AFAE4 BuildStableTangentFromPointDifference: p - q made orthogonal to
 *    n and normalised (089A4998, G2), or a perpendicular of n (089A4A1C, G2)
 *    when p - q is (nearly) parallel to n.
 *  089AFBEC AppendProjectedPointUnlessDuplicateOrClosed, 089AF70C
 *    ProjectPointOntoBoundedLineParameter, 089AF7F0
 *    SelectViolatedScaledIntervalEndpoint: polygon clipping leaves of G4.
 *
 * The five axis functions use s0-s7 and f20-f26 as scratch without saving
 * them (their caller 089B0428 saves); a ported caller keeps those as C
 * values (g3_saved) and the entry writes them once, as the MIPS leaves them.
 * Exact semantics: lean-batch-036. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g3.h"
#include "g3_api.h"
#include "g1_api.h"
#include "g2_api.h"

void physics_reference_089AF70C(void), physics_reference_089AF7F0(void), physics_reference_089AF840(void),
     physics_reference_089AF8F4(void), physics_reference_089AF9EC(void), physics_reference_089AFAE4(void),
     physics_reference_089AFBEC(void), physics_reference_089AFDB0(void);

/* Saved-register outputs, only for the guest entries (r == NULL on the C path). */
#define G3R(r, f, v) do { if (r) (r)->f = (v); } while (0)
static void g3_saved_load(g3_saved *r){
    for (int i = 0; i < 8; i++) r->s[i] = psp_cpu.r[16 + i];
    G3R(r, f20, PF(20)); G3R(r, f22, PF(22)); G3R(r, f24, PF(24)); G3R(r, f26, PF(26));
}
static void g3_saved_store(const g3_saved *r){
    for (int i = 0; i < 8; i++) psp_cpu.r[16 + i] = r->s[i];
    PF(20) = r->f20; PF(22) = r->f22; PF(24) = r->f24; PF(26) = r->f26;
}
/* 0899BBC4(shape, transform, axis, &lo, &hi): a body's extent along axis. */
static void g3_extent(uint32_t obj, uint32_t axis, uint32_t lo, uint32_t hi, uint32_t ret){
    (void)ret;
    g1_projected_bounds(phys_r32(obj + 8), phys_r32(obj + 16), axis, lo, hi);
}
static void g3_copy3w(uint32_t dst, uint32_t src){
    const uint32_t x = phys_r32(src), y = phys_r32(src + 4), z = phys_r32(src + 8);
    phys_w32(dst, x); phys_w32(dst + 4, y); phys_w32(dst + 8, z);
}
/* x0*y0 + x1*y1 + x2*y2 in the MIPS's order */
static float g3_dot3(float x0, float y0, float x1, float y1, float x2, float y2){
    return phys_fadd(phys_fadd(phys_fmul(x0, y0), phys_fmul(x1, y1)), phys_fmul(x2, y2));
}

/* ---- 089AF840 ---------------------------------------------------------- */
/* sep = max over the two orders of (lo of one - hi of the other); out = the
 * offset, axis negated when body 0 lies above. */
float g3_axis_pair(uint32_t pair, uint32_t axis, uint32_t out, g3_saved *r){
    const uint32_t f = phys_stack_push(32);
    g3_extent(phys_r32(pair), axis, f, f + 4, 0x089AF870u);
    g3_extent(phys_r32(pair + 4), axis, f + 8, f + 12, 0x089AF88Cu);
    const float lo0 = phys_rf(f), hi1 = phys_rf(f + 12), lo1 = phys_rf(f + 8), hi0 = phys_rf(f + 4);
    const float a = phys_fsub(lo0, hi1);
    float f0 = phys_fsub(lo1, hi0);
    if (a <= f0) {
        const float x = phys_rf(axis), y = phys_rf(axis + 4), z = phys_rf(axis + 8);
        phys_wf(axis, phys_fneg(x)); phys_wf(axis + 4, phys_fneg(y)); phys_wf(axis + 8, phys_fneg(z));
        phys_wf(out, phys_fneg(lo1));
    } else {
        phys_wf(out, hi1);
        f0 = a;
    }
    phys_stack_pop(32);
    G3R(r, s[0], out); G3R(r, s[1], axis); G3R(r, s[2], pair);
    return f0;
}
PHYS_ENTRY(089AF840){
    GUEST_PREEMPT_CHECK(0x089AF840u);
    g3_saved r; g3_saved_load(&r);
    const float f0 = g3_axis_pair(PA0, PA1, PA2, &r);
    g3_saved_store(&r); PF(0) = f0;
}

/* ---- 089AF8F4 ---------------------------------------------------------- */
/* face = {n (3), d0, d1}: the plane of a face of body 0 (in its frame);
 * against body 1's extent along the world normal. */
float g3_axis_face_b(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist, g3_saved *r){
    const uint32_t f = phys_stack_push(16);
    const uint32_t xf = phys_r32(phys_r32(pair) + 16);
    const float p = g3_dot3(phys_rf(face), phys_rf(xf + 48), phys_rf(face + 4), phys_rf(xf + 52), phys_rf(face + 8), phys_rf(xf + 56));
    const float top = phys_fadd(p, phys_rf(face + 12)), bot = phys_fadd(p, phys_rf(face + 16));
    g3_extent(phys_r32(pair + 4), face, f, f + 4, 0x089AF968u);
    const float hi = phys_rf(f + 4), lo = phys_rf(f);
    const float a = phys_fsub(top, hi);
    float f0 = phys_fsub(lo, bot);
    if (a <= f0) {
        phys_wf(axis, phys_fneg(phys_rf(face)));
        phys_wf(axis + 4, phys_fneg(phys_rf(face + 4)));
        phys_wf(axis + 8, phys_fneg(phys_rf(face + 8)));
        phys_wf(dist, phys_fneg(lo));
    } else {
        phys_wf(dist, hi);
        f0 = a;
        g3_copy3w(axis, face);
    }
    phys_stack_pop(16);
    G3R(r, s[0], dist); G3R(r, s[1], axis); G3R(r, s[2], face); G3R(r, f20, top); G3R(r, f22, bot);
    return f0;
}
PHYS_ENTRY(089AF8F4){
    GUEST_PREEMPT_CHECK(0x089AF8F4u);
    g3_saved r; g3_saved_load(&r);
    const float f0 = g3_axis_face_b(PA0, PA1, PA2, PA3, &r);
    g3_saved_store(&r); PF(0) = f0;
}

/* ---- 089AF9EC ---------------------------------------------------------- */
/* face of body 1 against body 0's extent. */
float g3_axis_face_a(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist, g3_saved *r){
    const uint32_t f = phys_stack_push(16);
    g3_extent(phys_r32(pair), face, f, f + 4, 0x089AFA20u);
    const float n0 = phys_rf(face);
    const uint32_t xf = phys_r32(phys_r32(pair + 4) + 16);
    const float p = g3_dot3(n0, phys_rf(xf + 48), phys_rf(face + 4), phys_rf(xf + 52), phys_rf(face + 8), phys_rf(xf + 56));
    const float top = phys_fadd(p, phys_rf(face + 12)), bot = phys_fadd(p, phys_rf(face + 16));
    const float lo = phys_rf(f), hi = phys_rf(f + 4);
    float f0 = phys_fsub(top, hi);
    const float b = phys_fsub(lo, bot);
    if (b <= f0) {
        phys_wf(axis, phys_fneg(n0));
        phys_wf(axis + 4, phys_fneg(phys_rf(face + 4)));
        phys_wf(axis + 8, phys_fneg(phys_rf(face + 8)));
        phys_wf(dist, phys_fneg(top));
    } else {
        phys_wf(dist, bot);
        f0 = b;
        g3_copy3w(axis, face);
    }
    phys_stack_pop(16);
    G3R(r, s[0], dist); G3R(r, s[1], axis); G3R(r, s[2], face); G3R(r, s[3], pair);
    return f0;
}
PHYS_ENTRY(089AF9EC){
    GUEST_PREEMPT_CHECK(0x089AF9ECu);
    g3_saved r; g3_saved_load(&r);
    const float f0 = g3_axis_face_a(PA0, PA1, PA2, PA3, &r);
    g3_saved_store(&r); PF(0) = f0;
}

/* ---- 089AFAE4 ---------------------------------------------------------- */
void g3_stable_tangent(uint32_t p, uint32_t q, uint32_t n, uint32_t out, g3_saved *r){
    phys_stack_push(16);
    const float d0 = phys_fsub(phys_rf(p), phys_rf(q)); phys_wf(out, d0);
    const float d1 = phys_fsub(phys_rf(p + 4), phys_rf(q + 4)); phys_wf(out + 4, d1);
    const float d2 = phys_fsub(phys_rf(p + 8), phys_rf(q + 8)); phys_wf(out + 8, d2);
    const float n0 = phys_rf(n), n1 = phys_rf(n + 4), n2 = phys_rf(n + 8);
    const float k = phys_fneg(g3_dot3(d0, n0, d1, n1, d2, n2));
    phys_wf(out, phys_fadd(d0, phys_fmul(n0, k)));
    phys_wf(out + 4, phys_fadd(d1, phys_fmul(phys_rf(n + 4), k)));
    phys_wf(out + 8, phys_fadd(d2, phys_fmul(phys_rf(n + 8), k)));
    const float len = g2_normalize(out, out), ak = phys_fabs(k);
    if (ak <= phys_float(0x00800000u) || phys_fdiv(len, ak) <= phys_float(0x3A83126Fu)) {
        g2_perpendicular(out, n);
        g2_normalize(out, out);
    }
    phys_stack_pop(16);
    G3R(r, s[0], out); G3R(r, s[1], n); G3R(r, f20, k);
}
PHYS_ENTRY(089AFAE4){
    GUEST_PREEMPT_CHECK(0x089AFAE4u);
    g3_saved r; g3_saved_load(&r);
    g3_stable_tangent(PA0, PA1, PA2, PA3, &r);
    g3_saved_store(&r);
}

/* ---- 089AFDB0 ---------------------------------------------------------- */
typedef struct { const uint8_t *p; uint32_t base; } g3_frame;
static inline float g3_frame_f(g3_frame h, uint32_t addr) { return h.p ? phys_ldf(h.p, addr - h.base) : phys_rf(addr); }
/* Frame of the MIPS (the shapes' callbacks and 0899BBC4 write into it):
 * +0 axis scratch, +12 cross axis, +24 offset scratch, +28 faces of body 0
 * (20 bytes each), +108 faces of body 1, +188 edges of body 0 (12 bytes),
 * +236 edges of body 1. A shape descriptor (+92) has the counts at +58
 * (edges) and +60 (faces) and the fill callback at +28. */
float g3_best_axis(uint32_t pair, uint32_t axis, uint32_t dist, g3_saved *r){
    const uint32_t f = phys_stack_push(320);
    const uint32_t o0 = phys_r32(pair), sh0 = phys_r32(o0 + 8), sh1 = phys_r32(phys_r32(pair + 4) + 8);
    const uint32_t desc0 = phys_r32(sh0 + 92), D0 = desc0 + 56, D1 = phys_r32(sh1 + 92) + 56;
    G3R(r, s[3], pair); G3R(r, s[2], axis); G3R(r, s[4], dist);
    psp_mult(g3_r16(D0 + 2), g3_r16(D1 + 2));
    const uint32_t xf0 = phys_r32(o0 + 16);
    const uint32_t total = g3_r16(D0 + 4) + g3_r16(D1 + 4) + psp_cpu.lo;
    G3R(r, s[1], total); G3R(r, s[0], f + 188);
    PA0 = sh0; PA1 = xf0; PA2 = f + 28; PA3 = f + 188;
    phys_call(phys_r32(desc0 + 28), 0x089AFE30u);
    {
        const uint32_t o1 = phys_r32(pair + 4), s1 = phys_r32(o1 + 8), x1 = phys_r32(o1 + 16);
        const uint32_t cb = phys_r32(phys_r32(s1 + 92) + 28);
        G3R(r, s[5], f + 236);
        PA0 = s1; PA1 = x1; PA2 = f + 108; PA3 = f + 236;
        phys_call(cb, 0x089AFE5Cu);
    }
    float f0;
    if (total == 0) {
        const uint32_t ne0 = g3_r16(D0 + 2);
        const uint32_t pos0 = phys_r32(phys_r32(pair) + 16) + 48u, pos1 = phys_r32(phys_r32(pair + 4) + 16) + 48u;
        if (ne0) g3_stable_tangent(pos1, pos0, f + 188, axis, r);
        else g3_stable_tangent(pos0, pos1, f + 236, axis, r);
        f0 = g3_axis_pair(pair, axis, dist, r);
    } else {
        phys_wf(dist, 0.0f);
        const float floor = phys_float(0xFF7FFFFFu);
        float best = floor;
        G3R(r, f24, floor); G3R(r, s[4], 0);
        if (0u < g3_r16(D0 + 4)) {
            G3R(r, s[6], axis); G3R(r, s[5], f + 24); G3R(r, s[7], dist);
            uint32_t k = 0, face = f + 28;
            G3R(r, s[3], face);
            do {
                const float v = g3_axis_face_b(pair, face, f, f + 24, r);
                if (best < v) { best = v; phys_wf(dist, phys_rf(f + 24)); g3_copy3w(axis, f); }
                k++; face += 20;
                G3R(r, s[4], k); G3R(r, s[3], face);
            } while (k < g3_r16(D0 + 4));
        }
        G3R(r, s[5], 0); G3R(r, s[6], f + 24);
        if (0u < g3_r16(D1 + 4)) {
            G3R(r, s[7], pair);
            uint32_t k = 0, face = f + 108;
            G3R(r, s[4], face);
            do {
                const float v = g3_axis_face_a(pair, face, f, f + 24, r);
                if (best < v) { best = v; phys_wf(dist, phys_rf(f + 24)); g3_copy3w(axis, f); }
                k++; face += 20;
                G3R(r, s[5], k); G3R(r, s[4], face);
            } while (k < g3_r16(D1 + 4));
        }
        if (0u < g3_r16(D0 + 2)) {
            const float eps = phys_float(0x358637BDu), one = 1.0f;
            /* the edge lists, read through the mapped frame */
            g3_frame fh = { phys_map(f, 320), f };
            G3R(r, f20, eps); G3R(r, s[6], f + 12); G3R(r, s[7], f + 24); G3R(r, f22, one);
            uint32_t ne1 = g3_r16(D1 + 2), ne0, i = 0, e0 = f;
            G3R(r, s[5], e0);
            do {
                uint32_t e1 = f;
                G3R(r, s[4], 0); G3R(r, s[3], e1);
                if (0u < ne1) {
                    uint32_t j = 0;
                    do {
                        const float A0 = g3_frame_f(fh, e0 + 188), A1 = g3_frame_f(fh, e0 + 192), A2 = g3_frame_f(fh, e0 + 196);
                        const float B0 = g3_frame_f(fh, e1 + 236), B1 = g3_frame_f(fh, e1 + 240), B2 = g3_frame_f(fh, e1 + 244);
                        float c0 = phys_fsub(phys_fmul(A1, B2), phys_fmul(A2, B1));
                        float c1 = phys_fsub(phys_fmul(A2, B0), phys_fmul(A0, B2));
                        float c2 = phys_fsub(phys_fmul(A0, B1), phys_fmul(A1, B0));
                        phys_wf(f + 12, c0); phys_wf(f + 16, c1); phys_wf(f + 20, c2);
                        const float len2 = phys_fadd(phys_fadd(phys_fmul(c0, c0), phys_fmul(c1, c1)), phys_fmul(c2, c2));
                        if (!(len2 <= eps)) {
                            const float inv = phys_fdiv(one, phys_fsqrt(len2));
                            c0 = phys_fmul(c0, inv); c1 = phys_fmul(c1, inv); c2 = phys_fmul(c2, inv);
                            phys_wf(f + 12, c0); phys_wf(f + 16, c1); phys_wf(f + 20, c2);
                            const float v = g3_axis_pair(pair, f + 12, f + 24, r);
                            if (best < v) { best = v; phys_wf(dist, phys_rf(f + 24)); g3_copy3w(axis, f + 12); }
                        }
                        ne1 = g3_r16(D1 + 2);
                        j++; e1 += 12;
                        G3R(r, s[4], j); G3R(r, s[3], e1);
                    } while (j < ne1);
                }
                ne0 = g3_r16(D0 + 2);
                i++; e0 += 12;
                G3R(r, s[5], e0);
            } while (i < ne0);
        }
        G3R(r, f26, best);
        if (best <= floor) {
            G3R(r, s[2], pair);
            const uint32_t pos0 = phys_r32(phys_r32(pair) + 16) + 48u, pos1 = phys_r32(phys_r32(pair + 4) + 16) + 48u;
            G3R(r, s[3], axis);
            g3_stable_tangent(pos0, pos1, f + 236, axis, r);
            f0 = g3_axis_pair(pair, axis, dist, r);
        } else f0 = best;
    }
    phys_stack_pop(320);
    return f0;
}
PHYS_ENTRY(089AFDB0){
    GUEST_PREEMPT_CHECK(0x089AFDB0u);
    g3_saved r; g3_saved_load(&r);
    const float f0 = g3_best_axis(PA0, PA1, PA2, &r);
    g3_saved_store(&r); PF(0) = f0;
}

/* ---- 089AFBEC ---------------------------------------------------------- */
/* a0 -> count, a1 = points (16 bytes each), a2 = point, a3 = plane normal,
 * f12 = plane offset: the point projected onto the plane is appended unless
 * it repeats the last point (returns 0) or closes the polygon on the first
 * (returns 1). The MIPS leaves f0/f1 of the last distance test. */
static int g3_close_to(g3_view P, uint32_t at, float x, float y, float z, float n0, float n1, float n2, float *f0, float *f1){
    float d0 = phys_fsub(x, g3_lf(P, at)), d1 = phys_fsub(y, g3_lf(P, at + 4)), d2 = phys_fsub(z, g3_lf(P, at + 8));
    const float k = phys_fneg(g3_dot3(d0, n0, d1, n1, d2, n2));
    d0 = phys_fadd(d0, phys_fmul(n0, k));
    d1 = phys_fadd(d1, phys_fmul(n1, k));
    *f1 = phys_fmul(n2, k);
    d2 = phys_fadd(d2, *f1);
    *f0 = phys_fmul(d1, d1);
    const float dd = phys_fadd(phys_fadd(phys_fmul(d0, d0), *f0), phys_fmul(d2, d2));
    return dd < phys_float(0x358637BDu);
}
/* a lane of point c (the count as reloaded; it is n unless the count lives
 * inside the array) */
static void g3_point_lane(g3_view P, uint32_t pts, uint32_t n, uint32_t c, uint32_t lane, float v){
    if (c == n) g3_sf(P, (n << 4) + lane, v); else phys_wf(pts + (c << 4) + lane, v);
}
/* The C form (for G4's 089B0C3C): returns v0; f0, f1 get the MIPS's f0/f1
 * (unchanged when no distance test ran). */
uint32_t g3_append_point(uint32_t cnt, uint32_t pts, uint32_t pt, uint32_t nrm, float d, float *f0, float *f1){
    const g3_view C = g3_v(cnt, 4), Pt = g3_v(pt, 12), N = g3_v(nrm, 12);
    const uint32_t n = g3_l32(C, 0);
    g3_view P = g3_v(pts, 16); if (n < 0x00FFFFFFu) P = g3_v(pts, (n + 1u) * 16u); else P.p = NULL;
    const float x = g3_lf(Pt, 0), y = g3_lf(Pt, 4), z = g3_lf(Pt, 8);
    const float n0 = g3_lf(N, 0), n1 = g3_lf(N, 4), n2 = g3_lf(N, 8);
    if (n != 0 && g3_close_to(P, (n - 1u) << 4, x, y, z, n0, n1, n2, f0, f1)) return 0;
    if (!(n < 2u) && g3_close_to(P, 0, x, y, z, n0, n1, n2, f0, f1)) return 1;
    const float t = phys_fsub(d, phys_fadd(phys_fadd(phys_fmul(x, n0), phys_fmul(y, n1)), phys_fmul(z, n2)));
    /* the MIPS reloads the normal, the point and the count after each store */
    g3_sf(P, n << 4, phys_fadd(x, phys_fmul(n0, t)));
    const float m1 = g3_lf(N, 4), p1 = g3_lf(Pt, 4);
    g3_point_lane(P, pts, n, g3_l32(C, 0), 4, phys_fadd(p1, phys_fmul(m1, t)));
    const float m2 = g3_lf(N, 8), p2 = g3_lf(Pt, 8);
    g3_point_lane(P, pts, n, g3_l32(C, 0), 8, phys_fadd(p2, phys_fmul(m2, t)));
    g3_vdirty(P, (n + 1u) * 16u);
    g3_s32(C, 0, g3_l32(C, 0) + 1u); g3_vdirty(C, 4);
    return 0;
}
PHYS_ENTRY(089AFBEC){
    GUEST_PREEMPT_CHECK(0x089AFBECu);
    float f0 = PF(0), f1 = PF(1);
    PV0 = g3_append_point(PA0, PA1, PA2, PA3, PF(12), &f0, &f1);
    PF(0) = f0; PF(1) = f1;
}

/* ---- 089AF70C ---------------------------------------------------------- */
/* p + t*d with t = clamp(((q - p).d) / (d.d), tmin, tmax): writes out,
 * returns 1 when t lies strictly inside (the division ran). */
uint32_t g3_project_on_segment(float tmin, float tmax, uint32_t p, uint32_t d, uint32_t q, uint32_t out, float *f0, float *f1){
    const float d0 = phys_rf(d), d1 = phys_rf(d + 4), q0 = phys_rf(q), p0 = phys_rf(p), d2 = phys_rf(d + 8);
    const float e1 = phys_fsub(phys_rf(q + 4), phys_rf(p + 4)), e0 = phys_fsub(q0, p0), e2 = phys_fsub(phys_rf(q + 8), phys_rf(p + 8));
    const float dd = phys_fadd(phys_fadd(phys_fmul(d0, d0), phys_fmul(d1, d1)), phys_fmul(d2, d2));
    const float s = phys_fadd(phys_fadd(phys_fmul(d0, e0), phys_fmul(d1, e1)), phys_fmul(d2, e2));
    const float lo = phys_fmul(dd, tmin);
    float t; uint32_t inside = 0;
    if (s <= lo) t = tmin;
    else if (s < phys_fmul(dd, tmax)) { t = phys_fdiv(s, dd); inside = 1; }
    else t = tmax;
    phys_wf(out, phys_fadd(p0, phys_fmul(d0, t)));
    { const float dy = phys_rf(d + 4), py = phys_rf(p + 4); phys_wf(out + 4, phys_fadd(py, phys_fmul(dy, t))); }
    { const float dz = phys_rf(d + 8), pz = phys_rf(p + 8); phys_wf(out + 8, phys_fadd(pz, phys_fmul(dz, t))); }
    *f0 = d2; *f1 = lo;
    return inside;
}
PHYS_ENTRY(089AF70C){
    GUEST_PREEMPT_CHECK(0x089AF70Cu);
    float f0, f1;
    PV0 = g3_project_on_segment(PF(12), PF(13), PA0, PA1, PA2, PA3, &f0, &f1);
    PF(0) = f0; PF(1) = f1;
}

/* ---- 089AF7F0 ---------------------------------------------------------- */
/* a0 = out, f12 = v, f13 = scale, f14 = lo, f15 = hi: *out = the endpoint v
 * violates (v < scale*lo: lo; v > scale*hi: hi), returns whether one was. */
/* f16 = s*lo always, f13 = s*hi when the first test fails: the entry's
 * outputs (the C form computes the same). */
uint32_t g3_violated_endpoint(uint32_t out, float v, float s, float lo, float hi){
    if (v < phys_fmul(s, lo)) { phys_wf(out, lo); return 1; }
    if (v <= phys_fmul(s, hi)) return 0;
    phys_wf(out, hi); return 1;
}
PHYS_ENTRY(089AF7F0){
    GUEST_PREEMPT_CHECK(0x089AF7F0u);
    const float v = PF(12), s = PF(13), lo = PF(14), hi = PF(15);
    PF(16) = phys_fmul(s, lo);
    if (!(v < PF(16))) PF(13) = phys_fmul(s, hi);
    PV0 = g3_violated_endpoint(PA0, v, s, lo, hi);
}

/* ---- the C forms of g3_api.h ---------------------------------------------- */
float g3_axis_face_b_c(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist){ return g3_axis_face_b(pair, face, axis, dist, NULL); }
float g3_axis_face_a_c(uint32_t pair, uint32_t face, uint32_t axis, uint32_t dist){ return g3_axis_face_a(pair, face, axis, dist, NULL); }
float g3_best_axis_c(uint32_t pair, uint32_t axis, uint32_t dist){ return g3_best_axis(pair, axis, dist, NULL); }
