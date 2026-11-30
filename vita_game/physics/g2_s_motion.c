/* Fable PX group G2: the continuous-motion pass of the physics step (fast
 * instances get swept bounds and a re-integrated orientation) as Vita C
 * (README.md). Semantics: the desktop reference's generated C (batch-035).
 *
 * Instance o (offsets as used): +0 vtable (+28, +32 update methods), +8
 * flags (4: always fast, 8: test), +12 u16 part count, +16 parts (12 bytes:
 * { shape, sub-part P }), +32 u16 object index, +36 owning world, +76
 * margin. A sub-part P = { body set, index k }: the body set's +16 -> {
 * +0 64-byte matrices, +8 32-byte velocity pairs, +16 quaternions }. */
/* street-fix: the rebuilt matrix of a swept part is found once and written
 * through one pointer. 0 restores the walk to it per field. */
#define SHO_FIX_PHYS_PART_MATRIX 1
#include "g2_phys.h"

static inline uint32_t g2_part_matrix(uint32_t p) { return phys_r32(phys_r32(phys_r32(p) + 16u)) + (phys_r32(p + 4u) << 6); }

/* ---- 089A1BEC ComputePartBoundingSphereAroundBodyCenter -------------------
 * Part `part` of instance o: its shape's local sphere (0899B638 into out:
 * centre, radius) is moved to world space by the part's matrix (rows +0,
 * +16, +32, translation +48 of record +8 of the part entry); the radius
 * grows by the distance from the body centre (matrix +48 of P) and the
 * centre becomes that body centre. Returns out, or 0 without a shape. */
uint32_t g2_part_bounding_sphere(uint32_t o, uint32_t part, uint32_t out)
{
    const uint32_t s3 = part * 12u;
    const uint32_t e = phys_r32(o + 16u) + s3;
    const uint32_t s2 = g2_part_matrix(phys_r32(e + 4u)) + 48u;
    g2_frame_enter(32u);
    const uint32_t found = g1_query_point_combined(phys_r32(e), 0, out);
    g2_frame_leave(32u);
    if (!found) return 0;
    float f0, f1, f2, f3, f12, f13, f14, f15, f16, f17, f18, f19;
    g2_win w_out = g2_open(out, 16u);
    const g2_win w_s2 = g2_open(s2, 12u);
    f14 = g2_lf(&w_out, out); f13 = g2_lf(&w_out, out + 4u); f12 = g2_lf(&w_out, out + 8u);
    uint32_t a0 = phys_r32(phys_r32(o + 16u) + s3 + 8u);
    const g2_win w_a0 = g2_open(a0, 60u);
    f15 = g2_lf(&w_a0, a0 + 0u); f16 = g2_lf(&w_a0, a0 + 16u); f17 = g2_lf(&w_a0, a0 + 32u); f15 = phys_fmul(f14, f15);
    f16 = phys_fmul(f13, f16); f18 = g2_lf(&w_a0, a0 + 4u); f19 = g2_lf(&w_a0, a0 + 20u); f17 = phys_fmul(f12, f17);
    f0 = g2_lf(&w_a0, a0 + 8u); f18 = phys_fmul(f14, f18); f2 = g2_lf(&w_a0, a0 + 36u); f19 = phys_fmul(f13, f19);
    f15 = phys_fadd(f15, f16); f1 = g2_lf(&w_a0, a0 + 48u); f0 = phys_fmul(f14, f0); f3 = g2_lf(&w_a0, a0 + 24u);
    f2 = phys_fmul(f12, f2); f13 = phys_fmul(f13, f3); f14 = phys_fadd(f15, f17); f16 = phys_fadd(f18, f19);
    f13 = phys_fadd(f0, f13); f15 = g2_lf(&w_a0, a0 + 40u); f14 = phys_fadd(f14, f1); f16 = phys_fadd(f16, f2);
    f12 = phys_fmul(f12, f15); g2_sf(&w_out, out + 0u, f14);
    a0 = phys_r32(phys_r32(o + 16u) + s3 + 8u);
    f12 = phys_fadd(f13, f12); f13 = g2_lf(&w_a0, a0 + 52u); f13 = phys_fadd(f16, f13); g2_sf(&w_out, out + 4u, f13);
    a0 = phys_r32(phys_r32(o + 16u) + s3 + 8u);
    f15 = g2_lf(&w_a0, a0 + 56u); f12 = phys_fadd(f12, f15); g2_sf(&w_out, out + 8u, f12);
    f15 = g2_lf(&w_s2, s2 + 0u); f16 = g2_lf(&w_s2, s2 + 4u); f14 = phys_fsub(f15, f14); f17 = g2_lf(&w_s2, s2 + 8u);
    f13 = phys_fsub(f16, f13); f12 = phys_fsub(f17, f12); f18 = g2_lf(&w_out, out + 12u); f14 = phys_fmul(f14, f14);
    f13 = phys_fmul(f13, f13); f12 = phys_fmul(f12, f12); f13 = phys_fadd(f14, f13); f12 = phys_fadd(f13, f12);
    f12 = phys_fsqrt(f12); f12 = phys_fadd(f18, f12); g2_sf(&w_out, out + 12u, f12);
    g2_s32(&w_out, out + 0u, g2_l32(&w_s2, s2 + 0u)); g2_s32(&w_out, out + 4u, g2_l32(&w_s2, s2 + 4u)); g2_s32(&w_out, out + 8u, g2_l32(&w_s2, s2 + 8u));
    g2_flush(&w_out);
    return out;
}
PHYS_ENTRY(089A1BEC) { PV0 = g2_part_bounding_sphere(PA0, PA1, PA2); }

/* ---- 089A1D98 TestInstanceMotionAgainstShapeThreshold ---------------------
 * Should instance o (solver s) take the continuous-motion pass? Flag 4:
 * yes; no flag 8: no. Else for each part with a shape sphere: travel =
 * dt * (|v| + |w| * extent), extent = |offset| + radius (or 0 for a single
 * part of shape kind 2 whose offset is under half the radius); yes when
 * the travel exceeds both half of (the shape's size, a virtual method of
 * its type, + 2 * margin) and radius * s +28.
 * Like 089A050C it leaves s0-s7, f20-f28 as it used them (not restored);
 * its guest entry reproduces them. */
typedef struct { uint32_t s[8]; float f20, f22; int n, fl; } g2_motion_regs;
static uint32_t g2_motion_test(uint32_t s, uint32_t o, g2_motion_regs *r)
{
    r->s[0] = s; r->s[1] = o; r->n = 2;
    const uint32_t flags = phys_r32(o + 8u);
    if (flags & 4u) return 1;
    if (!(flags & 8u)) return 0;
    const uint32_t np = phys_r16(o + 12u);
    r->s[3] = np; r->s[4] = 0; r->n = 5;
    if (!np) return 0;
    const float zero = phys_float(0), half = phys_float(0x3F000000u), two = phys_float(0x40000000u);
    r->s[2] = 1; r->n = 8; r->fl = 1;
    const uint32_t buf = g2_frame_enter(32u);   /* the shape sphere at frame +0 */
    uint32_t result = 0;
    for (uint32_t k = 0, off = 0; k < np; k++, off += 12u) {
        r->s[4] = k; r->s[5] = off;
        const uint32_t e = phys_r32(o + 16u) + off;
        const uint32_t shape = phys_r32(e), sub = phys_r32(e + 4u);
        r->s[6] = shape; r->s[7] = sub;
        if (!g1_query_point_combined(shape, 0, buf)) continue;
        const uint32_t vel = phys_r32(phys_r32(phys_r32(sub) + 16u) + 8u) + (phys_r32(sub + 4u) << 5);
        float f20 = g1_v3d_length(vel);
        const float f22 = g1_v3d_length(phys_r32(phys_r32(phys_r32(sub) + 16u) + 8u) + (phys_r32(sub + 4u) << 5) + 16u);
        const float len_off = g1_v3d_length(sub + 8u);
        const uint32_t kind = phys_r32(shape + 92u);
        r->s[7] = kind;
        float f12 = len_off;
        const float f13 = phys_rf(buf + 12u);
        if (np == 1u && phys_r16(kind) == 2u && f12 < phys_fmul(f13, half)) f12 = zero;
        else f12 = phys_fadd(f12, f13);
        f12 = phys_fmul(f12, f22);
        const float dt = phys_rf(s);
        f20 = phys_fadd(f20, f12);
        f20 = phys_fmul(dt, f20);
        r->f20 = f20; r->f22 = f22;
        PA0 = shape; PF(12) = f12; PF(13) = dt;
        phys_call(phys_r32(kind + 36u), 0x089A1EE0u);
        const float lim = phys_fmul(phys_fadd(PF(0), phys_fmul(phys_rf(shape + 76u), two)), half);
        const float lim2 = phys_fmul(phys_rf(buf + 12u), phys_rf(s + 28u));
        if (!(f20 <= lim) && !(f20 <= lim2)) { result = 1; break; }
    }
    if (!result) { r->s[4] = np; r->s[5] = np * 12u; }
    g2_frame_leave(32u);
    return result;
}
uint32_t g2_instance_needs_sweep(uint32_t s, uint32_t o) { g2_motion_regs r; return g2_motion_test(s, o, &r); }
PHYS_ENTRY(089A1D98)
{
    g2_motion_regs r; memset(&r, 0, sizeof r);
    const uint32_t f20 = phys_bits(PF(20)), f22 = phys_bits(PF(22));
    r.f20 = phys_float(f20); r.f22 = phys_float(f22);
    PV0 = g2_motion_test(PA0, PA1, &r);
    for (int i = 0; i < r.n; i++) PR(16 + i) = r.s[i];
    if (r.fl) {
        PF(20) = r.f20; PF(22) = r.f22;
        PF(24) = phys_float(0x3F000000u); PF(26) = phys_float(0); PF(28) = phys_float(0x40000000u);
    }
}

/* ---- 089A2A18 ProcessSelectedFastPhysicsInstances --------------------------
 * 1. clear the slot table (s +64, u16 per object index), give every body
 *    of an active instance record that needs the sweep (089A1D98) a run of
 *    slots (while they fit in s +32) and list the woken objects that got
 *    one (s +44); snapshot their part positions (s +48, 12 bytes), orient-
 *    ations (s +52, 16 bytes) and the time step (s +60, per slot);
 * 2. integrate the world (089C2644) and run every awake body's two update
 *    methods;
 * 3. for each listed object: per part, its swept box (089A4338 from the old
 *    position to the new sphere, into s +56, 32 bytes per slot), its matrix
 *    rebuilt from the normalised quaternion at the old position and the
 *    old orientation put back; the merged box goes to 0899EFA4;
 * 4. continuous collision (0899ED58 -> s +132, 089B9308, 089AF28C), then the
 *    parts are re-integrated (089C23EC) and the update methods run again. */
/* The object's two update methods after its body moved (vtable +32, then
 * +28): the game's side of the step (089A2A18 step 2; the native character
 * step of g7_native.c calls it too). */
void pn_object_moved(uint32_t o);   /* pn_dispatch.c */
void pn_part_matrix_from_body(uint32_t o), pn_part_bounds_to_broadphase(uint32_t o);
/* mc round 2: one of the object's update methods (+32 part matrix, +28 bounds) as C for the
 * physics object class 08CF8FD8 (the only one the game has) */
static void g2_object_method(uint32_t o, uint32_t slot, uint32_t ret)
{
#if !defined(PHYS_SHADOW)
    if (phys_r32(o) == 0x08CF8FD8u) { if (slot == 32u) pn_part_matrix_from_body(o); else pn_part_bounds_to_broadphase(o); return; }
#endif
    PA0 = o; phys_call(phys_r32(phys_r32(o) + slot), ret);
}
void g2_object_moved(uint32_t o)
{
#if defined(PHYS_SHADOW)
    PA0 = o; phys_call(phys_r32(phys_r32(o) + 32u), 0x089A2E4Cu);
    PA0 = o; phys_call(phys_r32(phys_r32(o) + 28u), 0x089A2E5Cu);
#else
    pn_object_moved(o);   /* mc round 2: the two methods as C */
#endif
}
uint32_t g2_fast_instances(uint32_t s)
{
    const uint32_t fr = g2_frame_enter(208u);   /* merged box at +0, sphere / box at +32 */
    const uint32_t sp32 = fr + 32u;
    const g2_win S_ = g2_open(s, 216u);
    const g2_win RC_ = g2_open(g2_l32(&S_, s + 212u), (g2_l32(&S_, s + 200u) & 0xFFFFu) * 40u);
    const uint32_t W = phys_r32(g2_l32(&S_, s + 112u));
    const uint32_t slots = g2_l32(&S_, s + 64u);
    PA0 = slots; PA1 = 0; PA2 = phys_r32(W + 68u) * 2u; phys_call(0x088FDBECu, 0x089A2A90u);
    uint32_t count = 0, next_slot = 1;
    uint32_t list = g2_l32(&S_, s + 116u);
    uint32_t pos = 0, quat = 0, box = 0, dts = 0;
    for (uint32_t i = 0; i < g2_l32(&S_, s + 200u); i++) {
        const uint32_t rec = g2_l32(&S_, s + 212u) + 40u * i;
        if (g2_l32(&RC_, rec + 24u) & 3u) continue;
        list = g2_l32(&RC_, rec);
        for (uint32_t b = 0; b < g2_l32(&RC_, g2_l32(&S_, s + 212u) + 40u * i + 12u); b++, list += 4u) {
            if (!g2_instance_needs_sweep(s, phys_r32(list))) continue;
            const uint32_t o = phys_r32(list);
            const uint32_t end = phys_r16(o + 12u) + next_slot;
            if (g2_l32(&S_, s + 32u) < end - 1u) continue;
            phys_w16(slots + 2u * phys_r16(o + 32u), (uint16_t)next_slot);
            count++;
            next_slot = end;
        }
    }
    if (count) {
        list = g2_l32(&S_, s + 44u); pos = g2_l32(&S_, s + 48u); quat = g2_l32(&S_, s + 52u); box = g2_l32(&S_, s + 56u); dts = g2_l32(&S_, s + 60u);
        uint32_t m = 0;
        for (uint32_t k = 0; k < g2_l32(&S_, s + 120u); k++) {
            const uint32_t o = phys_r32(g2_l32(&S_, s + 116u) + 4u * k);
            if (phys_r16(slots + 2u * phys_r16(o + 32u))) phys_w32(list + 4u * m++, o);
        }
        for (uint32_t j = 0; j < count; j++) {
            const uint32_t o = phys_r32(list + 4u * j);
            const uint32_t np = phys_r16(o + 12u), slot = phys_r16(slots + 2u * phys_r16(o + 32u));
            for (uint32_t p = 0; p < np; p++) {
                const uint32_t P = phys_r32(phys_r32(o + 16u) + 12u * p + 4u);
                const uint32_t t = g2_part_matrix(P) + 48u, d = pos + 12u * (slot + p);
                phys_w32(d, phys_r32(t)); phys_w32(d + 4u, phys_r32(t + 4u)); phys_w32(d + 8u, phys_r32(t + 8u));
                const uint32_t q = phys_r32(phys_r32(phys_r32(P) + 16u) + 16u) + (phys_r32(P + 4u) << 4), dq = quat + 16u * (slot + p);
                const uint32_t q0 = phys_r32(q), q1 = phys_r32(q + 4u), q2 = phys_r32(q + 8u), q3 = phys_r32(q + 12u);
                phys_w32(dq, q0); phys_w32(dq + 4u, q1); phys_w32(dq + 8u, q2); phys_w32(dq + 12u, q3);
                phys_w32(dts + 4u * (slot + p), g2_l32(&S_, s));
            }
        }
    }
    {
        const uint32_t G = phys_r32(phys_r32(g2_l32(&S_, s + 112u)) + 16u);
        g6_integrate_indexed(G, G + 16u, G + 8u, G + 80u, G + 24u, g2_lf(&S_, s));
    }
    g7_engine_integrated();   /* vrw160: the check of the native step compares with this state (the update methods below are the game's, they run after the native step too) */
    for (uint32_t i = 0; i < g2_l32(&S_, s + 200u); i++) {
        if (g2_l32(&RC_, g2_l32(&S_, s + 212u) + 40u * i + 24u) & 1u) continue;
        for (uint32_t b = 0; b < g2_l32(&RC_, g2_l32(&S_, s + 212u) + 40u * i + 12u); b++)
            g2_object_moved(phys_r32(g2_l32(&RC_, g2_l32(&S_, s + 212u) + 40u * i) + 4u * b));
    }
    PHYS_COUNT(PHYS_CN_SWEEP, count);
    if (!count) { g2_frame_leave(208u); return s; }
    const float two = phys_float(0x40000000u), one = phys_float(0x3F800000u), zero = phys_float(0);
    (void)zero;
    for (uint32_t j = 0; j < count; j++) {
        const uint32_t o = phys_r32(list + 4u * j);
        const uint32_t np = phys_r16(o + 12u), slot = phys_r16(slots + 2u * phys_r16(o + 32u));
        uint32_t merged = 0;
        for (uint32_t p = 0; p < np; p++) {
            const uint32_t ps = pos + 12u * (slot + p), qs = quat + 16u * (slot + p), bs = box + 32u * (slot + p);
            if (!g2_part_bounding_sphere(o, p, sp32)) continue;
            g2_margin_segment_box(bs, ps, sp32, phys_rf(fr + 44u));
            const uint32_t P = phys_r32(phys_r32(o + 16u) + 12u * p + 4u);
            float f0, f1, f2, f3, f4, f12, f13, f14, f15, f16, f17, f18, f19;
            f12 = phys_rf(qs + 0u); f13 = phys_rf(qs + 4u); f14 = phys_rf(qs + 8u); f15 = phys_fmul(f12, f12);
            f0 = phys_rf(qs + 12u); f16 = phys_fmul(f13, f13); f17 = phys_fmul(f14, f14); f18 = phys_fmul(f0, f0);
            f15 = phys_fadd(f15, f16); f15 = phys_fadd(f15, f17); f15 = phys_fadd(f15, f18); f17 = phys_fdiv(two, f15);
            f15 = phys_fmul(f12, f17); f16 = phys_fmul(f13, f17); f18 = phys_fmul(f15, f0); f17 = phys_fmul(f14, f17);
            f19 = phys_fmul(f16, f0); f0 = phys_fmul(f17, f0); f2 = phys_fmul(f13, f16); f1 = phys_fmul(f14, f17);
            f3 = phys_fadd(f2, f1); f16 = phys_fmul(f12, f16); f14 = phys_fmul(f14, f15); f3 = phys_fsub(one, f3);
            f4 = phys_fadd(f16, f0);
#if SHO_FIX_PHYS_PART_MATRIX
            {
                /* the stores keep their order; a matrix that does not map takes the checked accessors */
                const uint32_t ma = g2_part_matrix(P);
                g2_win M = g2_open(ma, 64u);
                g2_sf(&M, ma + 0u, f3);
                f3 = phys_fsub(f14, f19); f12 = phys_fmul(f12, f15); g2_sf(&M, ma + 4u, f4);
                f13 = phys_fmul(f13, f17); f15 = phys_fsub(f16, f0); g2_sf(&M, ma + 8u, f3);
                f17 = phys_fadd(f1, f12); f16 = phys_fsub(one, f17); g2_sf(&M, ma + 16u, f15);
                f15 = phys_fadd(f13, f18); f14 = phys_fadd(f14, f19); g2_sf(&M, ma + 20u, f16);
                f13 = phys_fsub(f13, f18); g2_sf(&M, ma + 24u, f15);
                f12 = phys_fadd(f12, f2); g2_sf(&M, ma + 32u, f14);
                f12 = phys_fsub(one, f12); g2_sf(&M, ma + 36u, f13);
                g2_sf(&M, ma + 40u, f12);
                g2_s32(&M, ma + 12u, 3u);
                const uint32_t x = phys_r32(ps), y = phys_r32(ps + 4u), z = phys_r32(ps + 8u);
                g2_s32(&M, ma + 48u, x); g2_s32(&M, ma + 52u, y); g2_s32(&M, ma + 56u, z);
                g2_flush(&M);
            }
#else
            phys_wf(g2_part_matrix(P) + 0u, f3);
            f3 = phys_fsub(f14, f19); f12 = phys_fmul(f12, f15); phys_wf(g2_part_matrix(P) + 4u, f4);
            f13 = phys_fmul(f13, f17); f15 = phys_fsub(f16, f0); phys_wf(g2_part_matrix(P) + 8u, f3);
            f17 = phys_fadd(f1, f12); f16 = phys_fsub(one, f17); phys_wf(g2_part_matrix(P) + 16u, f15);
            f15 = phys_fadd(f13, f18); f14 = phys_fadd(f14, f19); phys_wf(g2_part_matrix(P) + 20u, f16);
            f13 = phys_fsub(f13, f18); phys_wf(g2_part_matrix(P) + 24u, f15);
            f12 = phys_fadd(f12, f2); phys_wf(g2_part_matrix(P) + 32u, f14);
            f12 = phys_fsub(one, f12); phys_wf(g2_part_matrix(P) + 36u, f13);
            phys_wf(g2_part_matrix(P) + 40u, f12);
            phys_wf(g2_part_matrix(P) + 48u, zero); phys_wf(g2_part_matrix(P) + 52u, zero); phys_wf(g2_part_matrix(P) + 56u, zero);
            phys_w32(g2_part_matrix(P) + 12u, 3u);
            {
                const uint32_t m = g2_part_matrix(P) + 48u;
                const uint32_t x = phys_r32(ps), y = phys_r32(ps + 4u), z = phys_r32(ps + 8u);
                phys_w32(m, x); phys_w32(m + 4u, y); phys_w32(m + 8u, z);
            }
#endif
            {
                const uint32_t q = phys_r32(phys_r32(phys_r32(P) + 16u) + 16u) + (phys_r32(P + 4u) << 4);
                const uint32_t q0 = phys_r32(qs), q1 = phys_r32(qs + 4u), q2 = phys_r32(qs + 8u), q3 = phys_r32(qs + 12u);
                phys_w32(q, q0); phys_w32(q + 4u, q1); phys_w32(q + 8u, q2); phys_w32(q + 12u, q3);
            }
            if (merged++) g2_merge_box(fr, fr, bs);
            else for (uint32_t w = 0; w < 32u; w += 4u) phys_w32(fr + w, phys_r32(bs + w));
            (void)f1; (void)f4;
        }
        g2_object_method(o, 32u, 0x089A3284u);
        g1_broadphase_replace_bounds(phys_r32(phys_r32(list + 4u * j) + 36u), phys_r32(list + 4u * j), fr);
    }
    {
        const uint32_t made = g1_collect_broadphase_pairs(phys_r32(g2_l32(&S_, s + 112u)), list, count, g2_l32(&S_, s + 128u),
                                                          g2_l32(&S_, s + 136u), 15u);
        const uint32_t pairs = g2_l32(&S_, s + 128u);
        phys_w32(s + 132u, made);
        g4_moving_pairs(s, pairs, made, slots, box, dts, next_slot);
        g3_collect_and_process(s, list, count, slots, box, dts, next_slot);
    }
    for (uint32_t j = 0; j < count; j++) {
        const uint32_t o = phys_r32(list + 4u * j);
        const uint32_t np = phys_r16(o + 12u), slot = phys_r16(slots + 2u * phys_r16(o + 32u));
        const uint32_t dt_at = dts + 4u * slot;
        for (uint32_t p = 0; p < np; p++) {
            const uint32_t P = phys_r32(phys_r32(phys_r32(list + 4u * j) + 16u) + 12u * p + 4u);
            const uint32_t G = phys_r32(phys_r32(g2_l32(&S_, s + 112u)) + 16u);
            g6_advance_body(G, phys_r32(P + 4u), phys_rf(dt_at));
        }
        uint32_t oo = phys_r32(list + 4u * j);
        g2_object_method(oo, 32u, 0x089A33CCu);
        oo = phys_r32(list + 4u * j);
        g2_object_method(oo, 28u, 0x089A33E0u);
    }
    g2_frame_leave(208u);
    return s;
}
PHYS_ENTRY(089A2A18) { PV0 = g2_fast_instances(PA0); }
