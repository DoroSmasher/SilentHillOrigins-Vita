/* Fable PX G6: rigid-body pose integration as Vita C.
 *
 *  089C20AC IntegrateQuaternionWithAxisAngleStep(q, w; f12 dt)
 *  089C221C IntegrateAndNormalizeQuaternionDerivative(q, w; f12 dt) -> v0 q
 *  089C2328 AccumulateScaledIndexedVectorPairs(&D, {S, &list}; f12 h)
 *  089C23EC AdvanceBodyTransformFromVelocities(world, i; f12 dt)
 *  089C2644 IntegrateIndexedBodyPosesFromIndexedVelocities(&M, &Q, {V, &list}, &A, &F; f12 dt)
 *  089C296C IntegrateSelectedBodyRotationsAndTranslations(&M, &Q, &V, {A, &list}, &F; f12 dt)
 *
 * Per body: q (x, y, z, w) a unit quaternion, M a 64-byte pose (3x3 rotation
 * rows at 0/16/32, the word at 12 = 3, translation at 48), V a 32-byte
 * velocity (linear at 0, angular at 16), A a 16-byte axis, F a flags word
 * (bit 0: the body spins freely about A: that part of w is integrated
 * exactly as an axis-angle rotation, the rest by the quaternion derivative).
 * list = { u32 *index, u32 count }.
 *
 * Semantics follow the MIPS (generated batch-036), operand order kept (a + b
 * and b + a differ for two NaNs). Sin and cos are the game's (088F9568,
 * 088F932C, group 1), called as guest functions; after a pose, 08991D14
 * (group 1) derives the body's world data from M. */
#include "g6_common.h"

void PHYS_GUEST(088F9568)(void), PHYS_GUEST(088F932C)(void);

void physics_reference_089C20AC(void), physics_reference_089C221C(void), physics_reference_089C2328(void);
void physics_reference_089C23EC(void), physics_reference_089C2644(void), physics_reference_089C296C(void);

static float *g6_map_f(uint32_t a, uint32_t n, uint32_t at){ return (float *)g6_map(a, n, at); }

/* 089C20AC: rotate q by |w| * dt about w / |w| (no change when |w| < 1e-4):
 * q' = (c q.xyz + (q.w s) a + s (a x q.xyz) ... in the MIPS's terms below). */
void g6_quat_axis_angle_p(uint32_t qa, float *q, const float w[3], float dt){
    const float len = phys_fsqrt(phys_fadd(phys_fadd(phys_fmul(w[0], w[0]), phys_fmul(w[1], w[1])), phys_fmul(w[2], w[2])));
    if (phys_fabs(len) < phys_float(0x38D1B717u)) return;
    const float inv = phys_fdiv(1.0f, len);
    const float half = phys_fmul(phys_fmul(dt, len), 0.5f);
    const float ax = phys_fmul(inv, w[0]), ay = phys_fmul(inv, w[1]), az = phys_fmul(inv, w[2]);
    /* the game's sin and cos (group 1) through their guest entries: they
     * read v0 too (as the original leaves it) */
    PF(12) = half; G6_GCALL(088F9568, 0x089C2148u);
    const float s = PF(0);
    PF(12) = half; G6_GCALL(088F932C, 0x089C2154u);
    const float c = PF(0);
    const float x = q[0], y = q[1], z = q[2], qw = q[3];
    const float dot = phys_fadd(phys_fadd(phys_fmul(ax, x), phys_fmul(ay, y)), phys_fmul(az, z));
    const float ws = phys_fmul(qw, s);
    const float nx = phys_fadd(phys_fadd(phys_fmul(ws, ax), phys_fmul(c, x)), phys_fmul(s, phys_fsub(phys_fmul(ay, z), phys_fmul(az, y))));
    const float nw = phys_fsub(phys_fmul(qw, c), phys_fmul(dot, s));
    const float ny = phys_fadd(phys_fadd(phys_fmul(ws, ay), phys_fmul(c, y)), phys_fmul(s, phys_fsub(phys_fmul(az, x), phys_fmul(ax, z))));
    const float nz = phys_fadd(phys_fadd(phys_fmul(ws, az), phys_fmul(c, z)), phys_fmul(s, phys_fsub(phys_fmul(ax, y), phys_fmul(ay, x))));
    q[0] = nx; q[3] = nw; q[1] = ny; q[2] = nz;
    phys_dirty(qa, 16);
}
void g6_quat_axis_angle(uint32_t qa, const float w[3], float dt){ g6_quat_axis_angle_p(qa, g6_map_f(qa, 16, 0x089C2154u), w, dt); }

/* 089C221C: q += dt * 0.5 * (w, 0) * q, then q /= |q|. */
void g6_quat_derivative_p(uint32_t qa, float *q, const float w[3], float dt){
    const float x = q[0], y = q[1], z = q[2], qw = q[3], wx = w[0], wy = w[1], wz = w[2];
    const float dx = phys_fmul(phys_fsub(phys_fadd(phys_fmul(qw, wx), phys_fmul(z, wy)), phys_fmul(y, wz)), 0.5f);
    const float dw = phys_fmul(phys_fsub(phys_fsub(phys_fneg(phys_fmul(x, wx)), phys_fmul(y, wy)), phys_fmul(z, wz)), 0.5f);
    const float dy = phys_fmul(phys_fadd(phys_fsub(phys_fmul(qw, wy), phys_fmul(z, wx)), phys_fmul(x, wz)), 0.5f);
    const float dz = phys_fmul(phys_fadd(phys_fsub(phys_fmul(y, wx), phys_fmul(x, wy)), phys_fmul(qw, wz)), 0.5f);
    const float nx = phys_fadd(x, phys_fmul(dt, dx)), ny = phys_fadd(y, phys_fmul(dt, dy));
    const float nw = phys_fadd(qw, phys_fmul(dt, dw)), nz = phys_fadd(z, phys_fmul(dt, dz));
    const float n2 = phys_fadd(phys_fadd(phys_fadd(phys_fmul(nx, nx), phys_fmul(ny, ny)), phys_fmul(nz, nz)), phys_fmul(nw, nw));
    const float inv = phys_fdiv(1.0f, phys_fsqrt(n2));
    q[3] = phys_fmul(nw, inv); q[0] = phys_fmul(nx, inv); q[1] = phys_fmul(ny, inv); q[2] = phys_fmul(nz, inv);
    phys_dirty(qa, 16);
}
void g6_quat_derivative(uint32_t qa, const float w[3], float dt){ g6_quat_derivative_p(qa, g6_map_f(qa, 16, 0x089C221Cu), w, dt); }

/* The rotation of a quaternion into M's 3x3 rows (s = 2 / |q|^2) and the
 * word at 12 = 3. */
static void g6_quat_to_rows(uint8_t *m, const float *q){
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float n2 = phys_fadd(phys_fadd(phys_fadd(phys_fmul(x, x), phys_fmul(y, y)), phys_fmul(z, z)), phys_fmul(w, w));
    const float s = phys_fdiv(2.0f, n2);
    const float xs = phys_fmul(x, s), ys = phys_fmul(y, s), zs = phys_fmul(z, s);
    const float wx = phys_fmul(xs, w), wy = phys_fmul(ys, w), wz = phys_fmul(zs, w);
    const float xx = phys_fmul(x, xs), yy = phys_fmul(y, ys), zz = phys_fmul(z, zs);
    const float xy = phys_fmul(x, ys), xz = phys_fmul(z, xs), yz = phys_fmul(y, zs);
    phys_stf(m, 8, phys_fsub(xz, wy));
    phys_stf(m, 4, phys_fadd(xy, wz));
    phys_stf(m, 0, phys_fsub(1.0f, phys_fadd(yy, zz)));
    phys_stf(m, 16, phys_fsub(xy, wz));
    phys_stf(m, 20, phys_fsub(1.0f, phys_fadd(zz, xx)));
    phys_stf(m, 24, phys_fadd(yz, wx));
    phys_stf(m, 32, phys_fadd(xz, wy));
    phys_stf(m, 36, phys_fsub(yz, wx));
    phys_stf(m, 40, phys_fsub(1.0f, phys_fadd(xx, yy)));
    phys_st32(m, 12, 3);
}

/* The free-spin part: d = w . a; rotate q about a by d dt; w -= a d
 * (minus_as_add: the MIPS of 089C23EC adds the negated product). a is read
 * again after the rotation, as the MIPS does. */
static void g6_spin_part(uint32_t qa, float *q, const float *a, float w[3], float dt, int minus_as_add){
    const float d = phys_fadd(phys_fadd(phys_fmul(w[0], a[0]), phys_fmul(w[1], a[1])), phys_fmul(w[2], a[2]));
    const float ax[3] = { a[0], a[1], a[2] };
    g6_quat_axis_angle_p(qa, q, ax, phys_fmul(d, dt));
    for (int k = 0; k < 3; k++)
        w[k] = minus_as_add ? phys_fadd(w[k], phys_fneg(phys_fmul(a[k], d))) : phys_fsub(w[k], phys_fmul(a[k], d));
}

/* One body of 089C2644 / 089C296C: va is the velocity record; each record
 * (velocity, quaternion, pose, axis) is mapped once. */
static void g6_integrate_body(uint32_t M, uint32_t Q, uint32_t va, uint32_t A, uint32_t F, uint32_t idx, float dt){
    const float *v = g6_map_f(va, 28, 0x089C26F0u);
    float w[3] = { v[4], v[5], v[6] };
    const uint32_t qa = Q + 16u * idx, ma = M + 64u * idx;
    PHYS_CHECK_NOTE(ma, va);
    float *q = g6_map_f(qa, 16, 0x089C2778u);
    if (phys_r32(F + 4u * idx) & 1u) g6_spin_part(qa, q, g6_map_f(A + 16u * idx, 12, 0x089C2748u), w, dt, 0);
    g6_quat_derivative_p(qa, q, w, dt);
    uint8_t *m = (uint8_t *)g6_map_f(ma, 64, 0x089C27D4u);
    const float p[3] = { phys_ldf(m, 48), phys_ldf(m, 52), phys_ldf(m, 56) };
    float qq[4]; memcpy(qq, q, 16);
    g6_quat_to_rows(m, qq);
    phys_stf(m, 48, 0.0f); phys_stf(m, 52, 0.0f); phys_stf(m, 56, 0.0f);
    for (int k = 0; k < 3; k++) phys_stf(m, 48 + 4u * (uint32_t)k, phys_fmul(v[k], dt));
    for (int k = 0; k < 3; k++) phys_stf(m, 48 + 4u * (uint32_t)k, phys_fadd(phys_ldf(m, 48 + 4u * (uint32_t)k), p[k]));
    phys_dirty(ma, 64);
    PV0 = g1_matrix_update(ma);
}

/* by_index: V indexed by the body number (089C2644) or by the list position
 * (089C296C). The count is re-read after every body. */
static void g6_integrate_list(uint32_t M, uint32_t Q, uint32_t V, int by_index, uint32_t A, uint32_t F, uint32_t list, float dt){
    if (!phys_r32(list + 4)) return;
    uint32_t i = 0;
    do {
        const uint32_t idx = phys_r32(phys_r32(list) + 4u * i);
        g6_integrate_body(M, Q, V + 32u * (by_index ? idx : i), A, F, idx, dt);
    } while (++i != phys_r32(list + 4));
}
void g6_integrate_indexed(uint32_t pM, uint32_t pQ, uint32_t pVlist, uint32_t pA, uint32_t pF, float dt){
    const uint32_t M = phys_r32(pM), Q = phys_r32(pQ), V = phys_r32(pVlist), list = phys_r32(pVlist + 4);
    const uint32_t A = phys_r32(pA), F = phys_r32(pF);
    g6_integrate_list(M, Q, V, 1, A, F, list, dt);
}
void g6_integrate_selected(uint32_t pM, uint32_t pQ, uint32_t pV, uint32_t pAlist, uint32_t pF, float dt){
    const uint32_t M = phys_r32(pM), Q = phys_r32(pQ), V = phys_r32(pV), A = phys_r32(pAlist), list = phys_r32(pAlist + 4);
    const uint32_t F = phys_r32(pF);
    g6_integrate_list(M, Q, V, 0, A, F, list, dt);
}

PHYS_ENTRY(089C20AC){
    const float *w = g6_map_f(PA1, 12, 0x089C20ACu);
    const float ax[3] = { w[0], w[1], w[2] };
    g6_quat_axis_angle(PA0, ax, PF(12));
}
PHYS_ENTRY(089C221C){
    const float *w = g6_map_f(PA1, 12, 0x089C221Cu);
    const float wv[3] = { w[0], w[1], w[2] };
    g6_quat_derivative(PA0, wv, PF(12));
    PV0 = PA0;
}
/* 089C2328: D[idx] += h * S[idx] (linear and angular), each load after the
 * previous store as the MIPS orders them. */
void g6_accumulate_pairs(uint32_t pD, uint32_t pSlist, float h){
    const uint32_t D = phys_r32(pD), S = phys_r32(pSlist), list = phys_r32(pSlist + 4);
    if (!phys_r32(list + 4)) return;
    uint32_t i = 0;
    do {
        const uint32_t idx = phys_r32(phys_r32(list) + 4u * i);
        float *d = g6_map_f(D + 32u * idx, 28, 0x089C2358u);
        const float *s = g6_map_f(S + 32u * idx, 28, 0x089C2358u);
        float t = phys_fmul(h, s[0]);
        const float d0 = d[0], d1 = d[1], d2 = d[2];
        d[0] = phys_fadd(d0, t);
        t = phys_fmul(h, s[1]); const float d4 = d[4]; d[1] = phys_fadd(d1, t);
        t = phys_fmul(h, s[2]); const float d5 = d[5]; d[2] = phys_fadd(d2, t);
        t = phys_fmul(h, s[4]); const float d6 = d[6]; d[4] = phys_fadd(d4, t);
        t = phys_fmul(h, s[5]); d[5] = phys_fadd(d5, t);
        t = phys_fmul(h, s[6]); d[6] = phys_fadd(d6, t);
        phys_dirty(D + 32u * idx, 28);
    } while (++i != phys_r32(list + 4));
}
PHYS_ENTRY(089C2328){ g6_accumulate_pairs(PA0, PA1, PF(12)); }
/* 089C23EC: one body of the world record (M at +0, V at +8, Q at +16, F at
 * +24, A at +80); the translation is M.t + v dt here. */
void g6_advance_body(uint32_t wd, uint32_t i, float dt){
    const uint8_t *wr = g6_map(wd, 84, 0x089C23F4u);
    const uint32_t ma = phys_ld32(wr, 0) + 64u * i, v = phys_ld32(wr, 8) + 32u * i, qa = phys_ld32(wr, 16) + 16u * i;
    PHYS_CHECK_NOTE(ma, v);
    const float *vl = g6_map_f(v, 28, 0x089C242Cu);
    float *q = g6_map_f(qa, 16, 0x089C24B0u);
    float w[3] = { vl[4], vl[5], vl[6] };
    if (phys_r32(phys_ld32(wr, 24) + 4u * i) & 1u) g6_spin_part(qa, q, g6_map_f(phys_ld32(wr, 80) + 16u * i, 12, 0x089C2478u), w, dt, 1);
    g6_quat_derivative_p(qa, q, w, dt);
    uint8_t *m = (uint8_t *)g6_map_f(ma, 64, 0x089C2510u);
    const float t0 = phys_fadd(phys_ldf(m, 48), phys_fmul(vl[0], dt));
    const float t1 = phys_fadd(phys_ldf(m, 52), phys_fmul(vl[1], dt));
    const float t2 = phys_fadd(phys_ldf(m, 56), phys_fmul(vl[2], dt));
    float qq[4]; memcpy(qq, q, 16);
    g6_quat_to_rows(m, qq);
    phys_stf(m, 48, t0); phys_stf(m, 52, t1); phys_stf(m, 56, t2);
    phys_dirty(ma, 64);
    PV0 = g1_matrix_update(ma);
}
PHYS_ENTRY(089C23EC){ g6_advance_body(PA0, PA1, PF(12)); }
PHYS_ENTRY(089C2644){ g6_integrate_indexed(PA0, PA1, PA2, PA3, PT0, PF(12)); }
PHYS_ENTRY(089C296C){ g6_integrate_selected(PA0, PA1, PA2, PA3, PT0, PF(12)); }
