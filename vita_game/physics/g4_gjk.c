/* Fable PX, group G4: the secondary (GJK) pair query -- separation of two
 * convex shapes by Johnson's distance algorithm on their Minkowski
 * difference (STATUS_g4.md).
 *
 *  089B3914 CommitSecondaryQueryBelowFloatThreshold
 *  089B3380 FindShapePairSeparationAtBThreeThreeEightZero
 *  089B304C ChooseInitialSeparatingAxisAtBThreeZeroFourC
 *  089B2F18 UpdateBestProjectionSeparationAtBTwoFOneEight
 *  089B29D0 IterateSimplexSeparationAtBTwoNineDZero
 *  089B2640 UpdateSimplexSubsetDeterminantsAtBTwoSixFourZero
 *  089B2594 UpdateSimplexGramMatrixAtBTwoFiveNineFour
 *  089B2418 QueryMinkowskiSupportPairAtBTwoFourOneEight
 *  089B23D0 SelectFreeSimplexVertexSlotAtBTwoThreeDZero
 *  089B2310 GetSimplexWitnessPointAtBTwoThreeOneZero
 *  089B219C AverageSelectedSimplexSupportPointsAtBTwoOneNineC
 *
 * The simplex (432 bytes): vertices of 24 bytes at +0 (w = a - b + offset at
 * +0, b at +12), the Gram matrix G[i][j] at +96 (4x4), the subset
 * determinants D[mask][k] at +160 (16 x 4), the used mask +420, the free
 * vertex +424 and its bit +428. Pair = {query record A, B}: +8 shape (+76
 * radius, +92 kind: +0 type), +16 transform. Shape support (0899B774),
 * projected bounds (0899BBC4) and boxes (0899B6BC) are g1's. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g4_common.h"
#include "g4_api.h"

void physics_reference_089B3914(void), physics_reference_089B3380(void), physics_reference_089B304C(void);
void physics_reference_089B2F18(void), physics_reference_089B29D0(void), physics_reference_089B2640(void);
void physics_reference_089B2594(void), physics_reference_089B2418(void), physics_reference_089B23D0(void);
void physics_reference_089B2310(void), physics_reference_089B219C(void);

#define SX_G 96u
#define SX_D 160u
#define SX_USED 420u
#define SX_FREE 424u
#define SX_FREEBIT 428u
#define G4_SUBSETS 0x08CF9028u   /* per used mask: the sub-masks to try, 0-terminated */

/* ---- 089B219C (out, mask, which, S) -----------------------------------------
 * out = the weighted mean of the vertices in mask (w or, which != 0, b),
 * weights D[mask][k] normalised by their sum; returns 1 when no weight is
 * below -1e-5 x the largest. */
uint32_t g4gjk_average(uint32_t out, uint32_t mask, uint32_t which, uint32_t S){
    phys_wf(out + 8u, 0.0f); phys_wf(out + 4u, 0.0f); phys_wf(out, 0.0f);
    float sum = 0.0f, mn = 0.0f, mx = -1.0f;
    if (!((int32_t)mask < 1)) {
        uint32_t bit = 1, w = S + SX_D + 16u * mask, pa = S, pb = S + 12u;
        do {
            if (bit & mask) {
                const float wt = phys_rf(w);
                const float oz = phys_rf(out + 8u), oy = phys_rf(out + 4u), ox = phys_rf(out);
                if (wt < mn) mn = wt;
                if (!(wt <= mx)) mx = wt;
                sum = g4_add(wt, sum);
                const uint32_t p = which ? pb : pa;
                phys_wf(out, g4_add(ox, g4_mul(phys_rf(p), wt)));
                phys_wf(out + 4u, g4_add(oy, g4_mul(phys_rf(p + 4u), wt)));
                phys_wf(out + 8u, g4_add(oz, g4_mul(phys_rf(p + 8u), wt)));
            }
            bit <<= 1; w += 4u; pa += 24u; pb += 24u;
        } while (!((int32_t)mask < (int32_t)bit));
    }
    if (!(sum == 0.0f)) {
        const float inv = g4_div(1.0f, sum);
        const float x = phys_rf(out), y = phys_rf(out + 4u), z = phys_rf(out + 8u);
        phys_wf(out, g4_mul(x, inv)); phys_wf(out + 4u, g4_mul(y, inv)); phys_wf(out + 8u, g4_mul(z, inv));
    }
    return !(mn <= g4_mul(mx, phys_float(0xB727C5ACu)));
}
PHYS_ENTRY(089B219C){ GUEST_PREEMPT_CHECK(0x089B219Cu); psp_cpu.r[2] = g4gjk_average(PA0, PA1, PA2, PA3); }

/* ---- 089B2310 (out, mask, which, S) -------------------------------------------
 * The witness point of a sub-simplex: mask 0 = the free vertex alone,
 * else 089B219C over mask plus the free vertex. */
uint32_t g4gjk_witness(uint32_t out, uint32_t mask, uint32_t which, uint32_t S){
    if (!mask) {
        const uint32_t v = S + 24u * phys_r32(S + SX_FREE) + (which ? 12u : 0u);
        for (uint32_t k = 0; k < 12u; k += 4u) phys_w32(out + k, phys_r32(v + k));
        return 1;
    }
    return g4gjk_average(out, mask | phys_r32(S + SX_FREEBIT), which, S);
}
PHYS_ENTRY(089B2310){ GUEST_PREEMPT_CHECK(0x089B2310u); psp_cpu.r[2] = g4gjk_witness(PA0, PA1, PA2, PA3); }

/* ---- 089B23D0 (S): the first unused vertex slot (+424 index, +428 bit). */
uint32_t g4gjk_free_slot(uint32_t S){
    phys_w32(S + SX_FREE, 0);
    const uint32_t used = phys_r32(S + SX_USED);
    uint32_t bit = 1, idx = 0;
    phys_w32(S + SX_FREEBIT, 1);
    if (used & 1u) {
        do { bit <<= 1; idx++; } while (bit & used);
        phys_w32(S + SX_FREEBIT, bit); phys_w32(S + SX_FREE, idx);
    }
    return S + 24u * idx;
}
PHYS_ENTRY(089B23D0){ psp_cpu.r[2] = g4gjk_free_slot(PA0); }

/* ---- 089B2418 (vertex, dir, sign, pair, offset) -> f0 ----------------------
 * A Minkowski support vertex: a = A's support along sign*dir, b = B's along
 * -sign*dir (0899B774, g1); vertex = a - b (+ offset), b at +12. Returns
 * vertex . dir. */
float g4gjk_support(uint32_t vert, uint32_t dir, int32_t sign, uint32_t pair, uint32_t off){
    g4_saved keep; g4_save(&keep);
    g4_frame f = g4_frame_open(24, 0x089B2418u);   /* +0 -dir, +12 a */
    for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(&f, k, phys_fneg(phys_rf(dir + k)));
    const uint32_t A = phys_r32(pair), B = phys_r32(pair + 4u);
    g1_query_support(phys_r32(A + 8u), phys_r32(A + 16u), sign > 0 ? dir : f.addr, f.addr + 12u);
    g1_query_support(phys_r32(B + 8u), phys_r32(B + 16u), sign > 0 ? f.addr : dir, vert + 12u);
    float v[3];
    for (uint32_t k = 0; k < 3u; k++) v[k] = g4_sub(g4_fl(&f, 12u + 4u * k), phys_rf(vert + 12u + 4u * k));
    for (uint32_t k = 0; k < 3u; k++) phys_wf(vert + 4u * k, v[k]);
    if (off) for (uint32_t k = 0; k < 3u; k++) { v[k] = g4_add(v[k], phys_rf(off + 4u * k)); phys_wf(vert + 4u * k, v[k]); }
    const float r = g4_add(g4_add(g4_mul(v[0], phys_rf(dir)), g4_mul(v[1], phys_rf(dir + 4u))), g4_mul(v[2], phys_rf(dir + 8u)));
    g4_frame_close(&f);
    g4_restore(&keep, 0x1Fu, 0);   /* s0-s4 */
    return r;
}
PHYS_ENTRY(089B2418){ GUEST_PREEMPT_CHECK(0x089B2418u); psp_cpu.f[0] = g4gjk_support(PA0, PA1, (int32_t)PA2, PA3, PT0); }

/* ---- 089B2594 (S): G[k][j] = G[j][k] = w_k . w_j for the free vertex j. */
void g4gjk_gram(uint32_t S){
    const uint32_t mask = phys_r32(S + SX_USED) | phys_r32(S + SX_FREEBIT);
    if ((int32_t)mask < 1) return;
    uint32_t bit = 1, k = 0;
    do {
        if (bit & mask) {
            const uint32_t j = phys_r32(S + SX_FREE);
            const uint32_t vk = S + 24u * k, vj = S + 24u * j;
            const float d = g4_add(g4_add(g4_mul(phys_rf(vk), phys_rf(vj)), g4_mul(phys_rf(vk + 4u), phys_rf(vj + 4u))),
                                   g4_mul(phys_rf(vk + 8u), phys_rf(vj + 8u)));
            phys_wf(S + SX_G + 16u * k + 4u * j, d);
            phys_wf(S + SX_G + 16u * j + 4u * k, d);
        }
        bit <<= 1; k++;
    } while (!((int32_t)mask < (int32_t)bit));
}
PHYS_ENTRY(089B2594){ g4gjk_gram(PA0); }

/* ---- 089B2640 (S): the determinants of the subsets that contain the free
 * vertex j (bit b), from the smaller ones (Johnson's recursion). */
#define GG(i, k) phys_rf(S + SX_G + 16u * (i) + 4u * (k))
#define DD(m, k) phys_rf(S + SX_D + 16u * (m) + 4u * (k))
#define DSET(m, k, v) phys_wf(S + SX_D + 16u * (m) + 4u * (k), (v))
void g4gjk_determinants(uint32_t S){
    const uint32_t j = phys_r32(S + SX_FREE), b = phys_r32(S + SX_FREEBIT);
    DSET(b, j, 1.0f);
    uint32_t used = phys_r32(S + SX_USED);
    if (!((int32_t)used < 1)) {
        uint32_t si = 1, i = 0;
        do {
            if (si & used) {
                const uint32_t s0 = b | si;
                DSET(s0, j, g4_sub(GG(i, i), GG(i, j)));
                DSET(s0, i, g4_sub(GG(j, j), GG(j, i)));
                used = phys_r32(S + SX_USED);
                if (!((int32_t)used < 1)) {
                    uint32_t sk = 1, k = 0;
                    do {
                        if (sk & used) {
                            if (!((int32_t)sk < (int32_t)si)) break;
                            const uint32_t ik = si | sk, s0k = s0 | sk, bk = b | sk;
                            DSET(s0k, j, g4_add(g4_mul(DD(ik, i), g4_sub(GG(i, k), GG(i, j))), g4_mul(DD(ik, k), g4_sub(GG(k, k), GG(k, j)))));
                            DSET(s0k, i, g4_add(g4_mul(DD(bk, k), g4_sub(GG(k, k), GG(k, i))), g4_mul(DD(bk, j), g4_sub(GG(j, k), GG(j, i)))));
                            DSET(s0k, k, g4_add(g4_mul(DD(s0, j), g4_sub(GG(j, i), GG(j, k))), g4_mul(DD(s0, i), g4_sub(GG(i, i), GG(i, k)))));
                            used = phys_r32(S + SX_USED);
                        }
                        sk <<= 1; k++;
                    } while (!((int32_t)used < (int32_t)sk));
                }
            }
            si <<= 1; i++;
        } while (!((int32_t)used < (int32_t)si));
    }
    if ((b | used) == 15u) {
        DSET(15, 0, g4_add(g4_add(g4_mul(DD(14, 1), g4_sub(GG(1, 1), GG(1, 0))), g4_mul(DD(14, 2), g4_sub(GG(2, 1), GG(2, 0)))),
                           g4_mul(DD(14, 3), g4_sub(GG(3, 1), GG(3, 0)))));
        DSET(15, 1, g4_add(g4_add(g4_mul(DD(13, 0), g4_sub(GG(0, 0), GG(0, 1))), g4_mul(DD(13, 2), g4_sub(GG(2, 0), GG(2, 1)))),
                           g4_mul(DD(13, 3), g4_sub(GG(3, 0), GG(3, 1)))));
        DSET(15, 2, g4_add(g4_add(g4_mul(DD(11, 0), g4_sub(GG(0, 0), GG(0, 2))), g4_mul(DD(11, 1), g4_sub(GG(1, 0), GG(1, 2)))),
                           g4_mul(DD(11, 3), g4_sub(GG(3, 0), GG(3, 2)))));
        DSET(15, 3, g4_add(g4_add(g4_mul(DD(7, 0), g4_sub(GG(0, 0), GG(0, 3))), g4_mul(DD(7, 1), g4_sub(GG(1, 0), GG(1, 3)))),
                           g4_mul(DD(7, 2), g4_sub(GG(2, 0), GG(2, 3)))));
    }
}
PHYS_ENTRY(089B2640){ GUEST_PREEMPT_CHECK(0x089B2640u); g4gjk_determinants(PA0); }

/* ---- 089B29D0 (maxd f12, tol f13, pair, offset, S, n_out, depth_out,
 * dist_out) --------------------------------------------------------------------
 * GJK on A - B + offset: support vertices along the current direction until
 * one is beyond maxd (separated: returns 2), the direction stops shrinking
 * (converged: returns 1) or the iteration fails (0); then the separating
 * normal, the witness point's offset along it (+ half the support distance)
 * and the support distance. A simplex that degenerates to a point (closer
 * than tol/1e4): dist = -1, returns 1. */
#define GX_HIST 0u
#define GX_WIT 24u
#define GX_DIR 36u
static uint32_t g4gjk_finish(g4_frame *f, float d2, uint32_t S, uint32_t nout, uint32_t dout, uint32_t gout, uint32_t ret){
    for (uint32_t k = 0; k < 12u; k += 4u) phys_w32(nout + k, g4_wl(f, GX_DIR + k));
    g4gjk_average(f->addr + GX_DIR, phys_r32(S + SX_USED), 1, S);
    const float dot = g4_add(g4_add(g4_add(g4_mul(g4_fl(f, GX_DIR), phys_rf(nout)), g4_mul(g4_fl(f, GX_DIR + 4u), phys_rf(nout + 4u))),
                                    g4_mul(g4_fl(f, GX_DIR + 8u), phys_rf(nout + 8u))), g4_mul(d2, 0.5f));
    phys_wf(dout, dot);
    phys_wf(gout, d2);
    psp_cpu.f[1] = 0.5f; psp_cpu.f[2] = d2;
    return ret;
}
uint32_t g4gjk_iterate(float maxd, float tol, uint32_t pair, uint32_t off, uint32_t S, uint32_t nout, uint32_t dout, uint32_t gout){
    g4_saved keep; g4_save(&keep);
    uint32_t ret;
    g4_frame f = g4_frame_open(48, 0x089B29D0u);
    const float eps = g4_mul(tol, phys_float(0x38D1B717u));
    phys_w32(S + SX_USED, 0);
    g4_fs(&f, GX_DIR, 0.5f); g4_ws(&f, GX_DIR + 4u, 0x3F19999Au); g4_ws(&f, GX_DIR + 8u, 0x3F1FDF38u);
    float len = g4_add(g4_add(g4_mul(eps, phys_float(0x3F8CCCCDu)), 1.0f), maxd);
    float best_d = 0.0f, low = 0.0f;
    uint32_t iter = 1, dups = 0;
    for (;;) {
        if (!((int32_t)phys_r32(S + SX_USED) < 15) || !(eps < len)) { phys_wf(gout, -1.0f); ret = 1; break; }
        const uint32_t slot = g4gjk_free_slot(S);
        const float d2 = g4gjk_support(slot, f.addr + GX_DIR, -1, pair, off);
        if (!(d2 <= maxd)) { ret = g4gjk_finish(&f, d2, S, nout, dout, gout, 2); break; }
        if (!(d2 <= low)) low = d2;
        if (len < g4_mul(low, phys_float(0x3F8147AEu))) { ret = g4gjk_finish(&f, d2, S, nout, dout, gout, 1); break; }
        if (!(len <= 0.0f) && !(d2 <= 0.0f) && (dups != 0 || !((int32_t)iter < 41))) { ret = g4gjk_finish(&f, d2, S, nout, dout, gout, 1); break; }
        iter++;
        if (!((int32_t)iter < 51)) { ret = 0; break; }
        int dup = 0;
        if (!((int32_t)iter < 4)) {
            const float x = phys_rf(slot), y = phys_rf(slot + 4u), z = phys_rf(slot + 8u), e = phys_float(0x358637BDu);
            const float d0 = g4_add(g4_add(phys_fabs(g4_sub(x, g4_fl(&f, 0))), phys_fabs(g4_sub(y, g4_fl(&f, 4)))), phys_fabs(g4_sub(z, g4_fl(&f, 8))));
            if (d0 < e) dup = 1;
            else {
                const float d1 = g4_add(g4_add(phys_fabs(g4_sub(x, g4_fl(&f, 12))), phys_fabs(g4_sub(y, g4_fl(&f, 16)))), phys_fabs(g4_sub(z, g4_fl(&f, 20))));
                if (d1 < e) dup = 1;
            }
        }
        if (dup && !((int32_t)++dups < 6)) { ret = 0; break; }
        for (uint32_t k = 0; k < 12u; k += 4u) g4_ws(&f, GX_HIST + 12u * (iter & 1u) + k, phys_r32(slot + k));
        g4gjk_gram(S);
        g4gjk_determinants(S);
        uint32_t best = 0, k = 0, sub;
        do {
            sub = phys_r32(phys_r32(G4_SUBSETS + 4u * phys_r32(S + SX_USED)) + 4u * k);
            const int skip = k == 0 && !(low <= 0.0f) && (sub | phys_r32(S + SX_FREEBIT)) == 15u;
            if (!skip && g4gjk_witness(f.addr + GX_WIT, sub, 0, S)) {
                const float wx = g4_fl(&f, GX_WIT), wy = g4_fl(&f, GX_WIT + 4u), wz = g4_fl(&f, GX_WIT + 8u);
                const float d = g4_add(g4_add(g4_mul(wx, wx), g4_mul(wy, wy)), g4_mul(wz, wz));
                if (!best || d <= best_d) {
                    best = sub;
                    for (uint32_t c = 0; c < 12u; c += 4u) g4_ws(&f, GX_DIR + c, g4_wl(&f, GX_WIT + c));
                    best_d = d;
                }
            }
            k++;
        } while (sub);
        len = g2_normalize(f.addr + GX_DIR, f.addr + GX_DIR);
        phys_w32(S + SX_USED, best | phys_r32(S + SX_FREEBIT));
    }
    g4_frame_close(&f);
    g4_restore(&keep, G4_S0_S7_FP, G4_F_EVEN);
    return ret;
}
PHYS_ENTRY(089B29D0){
    GUEST_PREEMPT_CHECK(0x089B29D0u);
    psp_cpu.r[2] = g4gjk_iterate(psp_cpu.f[12], psp_cpu.f[13], PA0, PA1, PA2, PA3, PT0, PT1);
}

/* ---- 089B2F18 (pair, axis, best_axis, best) ---------------------------------
 * The two shapes' extents along axis (0899BBC4, g1: min/max); when their
 * gap (either side) is at least *best, it becomes *best and the axis
 * (pointing from B to A) the best axis. Returns 1 then. (s0-s3: the MIPS
 * leaves pair-related values there; its caller saves them.) */
uint32_t g4gjk_axis(uint32_t pair, uint32_t axis, uint32_t bout, uint32_t best){
    g4_frame f = g4_frame_open(16, 0x089B2F18u);   /* +0 minA, +4 minB, +8 maxA, +12 maxB */
    const uint32_t A = phys_r32(pair), B = phys_r32(pair + 4u);
    uint32_t r = 0;
    if (!g1_projected_bounds(phys_r32(A + 8u), phys_r32(A + 16u), axis, f.addr, f.addr + 8u)) goto out;
    if (!g1_projected_bounds(phys_r32(B + 8u), phys_r32(B + 16u), axis, f.addr + 4u, f.addr + 12u)) goto out;
    {
        const float ga = g4_sub(g4_fl(&f, 0), g4_fl(&f, 12)), gb = g4_sub(g4_fl(&f, 4), g4_fl(&f, 8));
        const float cur = phys_rf(best);
        if (ga <= gb) {
            if (gb < cur) { r = 0; goto out; }
            phys_wf(best, gb);
            for (uint32_t k = 0; k < 12u; k += 4u) phys_wf(bout + k, phys_fneg(phys_rf(axis + k)));
        } else {
            if (ga < cur) { r = 0; goto out; }
            phys_wf(best, ga);
            for (uint32_t k = 0; k < 12u; k += 4u) phys_w32(bout + k, phys_r32(axis + k));
        }
        r = 1;
    }
out:
    g4_frame_close(&f);
    return r;
}
PHYS_ENTRY(089B2F18){
    GUEST_PREEMPT_CHECK(0x089B2F18u);
    const uint32_t pair = PA0, axis = PA1, bout = PA2, best = PA3;
    psp_cpu.r[2] = g4gjk_axis(pair, axis, bout, best);
    psp_cpu.r[16] = best; psp_cpu.r[17] = bout; psp_cpu.r[18] = axis; psp_cpu.r[19] = pair;
}

/* ---- 089B304C (pair, axis_out) -> f0 ----------------------------------------
 * The best separating axis among: a type-4 shape's own axis (+48, 089B9604),
 * else the box centres' direction; the world axes; each body's transform
 * rows. Returns the best separation (-FLT_MAX if none). */
float g4gjk_initial_axis(uint32_t pair, uint32_t aout){
    g4_saved keep; g4_save(&keep);
    g4_frame f = g4_frame_open(64, 0x089B304Cu);   /* +0 box, +32 dir, +44 axis, +56 best */
    const uint32_t A = phys_r32(pair), shA = phys_r32(A + 8u);
    if (phys_ld16(g4_map(phys_r32(shA + 92u), 2, 0x089B304Cu), 0) == 4u) {
        for (uint32_t k = 0; k < 12u; k += 4u) g4_ws(&f, 44u + k, phys_r32(shA + 48u + k));
    } else {
        const uint32_t shB = phys_r32(phys_r32(pair + 4u) + 8u);
        if (phys_ld16(g4_map(phys_r32(shB + 92u), 2, 0x089B304Cu), 0) == 4u) {
            for (uint32_t k = 0; k < 12u; k += 4u) g4_ws(&f, 44u + k, phys_r32(shB + 48u + k));
        } else {
            g1_shape_bounds_slot(shA, phys_r32(A + 16u), 0, f.addr);
            for (uint32_t k = 0; k < 12u; k += 4u)
                g4_fs(&f, 32u + k, g4_add(g4_fl(&f, 16u + k), g4_mul(g4_sub(g4_fl(&f, k), g4_fl(&f, 16u + k)), 0.5f)));
            const uint32_t B = phys_r32(pair + 4u);
            g1_shape_bounds_slot(phys_r32(B + 8u), phys_r32(B + 16u), 0, f.addr);
            for (uint32_t k = 0; k < 12u; k += 4u) {
                const float c = g4_add(g4_fl(&f, 16u + k), g4_mul(g4_sub(g4_fl(&f, k), g4_fl(&f, 16u + k)), 0.5f));
                g4_fs(&f, 44u + k, c);
                g4_fs(&f, 32u + k, g4_sub(g4_fl(&f, 32u + k), c));
            }
            g2_normalize(f.addr + 44u, f.addr + 32u);
        }
    }
    g4_fs(&f, 56, phys_float(0xFF7FFFFFu));
    const uint32_t axis = f.addr + 44u, best = f.addr + 56u;
    g4gjk_axis(pair, axis, aout, best);
    static const float e[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    for (int a = 0; a < 3; a++) {
        for (uint32_t k = 0; k < 3u; k++) g4_fs(&f, 44u + 4u * k, e[a][k]);
        g4gjk_axis(pair, axis, aout, best);
    }
    for (uint32_t s = 0; s < 2u; s++)
        for (uint32_t r = 0; r < 3u; r++) g4gjk_axis(pair, phys_r32(phys_r32(pair + 4u * s) + 16u) + 16u * r, aout, best);
    const float res = g4_fl(&f, 56);
    g4_frame_close(&f);
    g4_restore(&keep, 0xFFu, 0x5u);   /* s0-s7, f20 f22 */
    return res;
}
PHYS_ENTRY(089B304C){
    GUEST_PREEMPT_CHECK(0x089B304Cu);
    psp_cpu.f[0] = g4gjk_initial_axis(PA0, PA1);
}

/* ---- 089B3380 (threshold f12, tol f13, -, pair, n_out, mid_out, gap_out) ----
 * The pair's separating normal, midplane offset and gap (minus both radii):
 * against a type-1 shape (half-space along its transform's z) directly from
 * the other's support; else GJK (089B29D0) on A - B shifted along the best
 * initial axis (089B304C) by a bisected offset until the shapes are
 * separated, up to 4 tries. Returns 1 when found. */
uint32_t g4gjk_separation(float thr, float tol, uint32_t pair, uint32_t nout, uint32_t mid, uint32_t gap){
    g4_saved keep; g4_save(&keep);
    uint32_t ret = 0;
    const uint32_t A = phys_r32(pair), B = phys_r32(pair + 4u);
    const float rA = phys_rf(phys_r32(A + 8u) + 76u), rB = phys_rf(phys_r32(B + 8u) + 76u);
    g4_frame f = g4_frame_open(480, 0x089B3380u);   /* +0 axis, +12 support/offset, +24 n, +36 depth, +40 dist, +44 simplex */
    const int a_half = phys_ld16(g4_map(phys_r32(phys_r32(A + 8u) + 92u), 2, 0x089B3380u), 0) == 1u;
    if (a_half || phys_ld16(g4_map(phys_r32(phys_r32(B + 8u) + 92u), 2, 0x089B3380u), 0) == 1u) {
        /* A (or B) is a half-space: its normal, the other's support along it */
        const uint32_t P = a_half ? A : B, O = a_half ? B : A;
        for (uint32_t k = 0; k < 12u; k += 4u) {
            const float c = phys_rf(phys_r32(P + 16u) + 32u + k);
            phys_wf(nout + k, a_half ? phys_fneg(c) : c);
        }
        g1_query_support(phys_r32(O + 8u), phys_r32(O + 16u), nout, f.addr + 12u);
        const float so = g4_add(g4_add(g4_add(g4_mul(g4_fl(&f, 12), phys_rf(nout)), g4_mul(g4_fl(&f, 16), phys_rf(nout + 4u))),
                                       g4_mul(g4_fl(&f, 20), phys_rf(nout + 8u))), a_half ? rB : rA);
        const uint32_t px = phys_r32(P + 16u);
        const float sp = g4_sub(g4_add(g4_add(g4_mul(phys_rf(px + 48u), phys_rf(nout)), g4_mul(phys_rf(px + 52u), phys_rf(nout + 4u))),
                                       g4_mul(phys_rf(px + 56u), phys_rf(nout + 8u))), a_half ? rA : rB);
        phys_wf(mid, g4_mul(g4_add(so, sp), 0.5f));
        phys_wf(gap, g4_sub(sp, so));
        ret = 1; goto out;
    }
    {
        const float best = g4gjk_initial_axis(pair, f.addr);
        float lo = g4_mul(tol, phys_float(0x3C23D70Au));          /* f22 */
        const float rsum = g4_add(rA, rB);
        if (lo < best) lo = g4_add(lo, best);
        float hi = 0.0f, t = 0.0f;                                /* f24, f20 */
        const float reach = g4_add(rsum, thr);
        uint32_t found = 0;
        for (uint32_t tries = 0; ; ) {
            for (uint32_t k = 0; k < 12u; k += 4u) g4_fs(&f, 12u + k, g4_mul(g4_fl(&f, k), t));
            const uint32_t r = g4gjk_iterate(g4_add(reach, t), tol, pair, f.addr + 12u, f.addr + 44u, f.addr + 24u, f.addr + 36u, f.addr + 40u);
            if (r && !(g4_fl(&f, 40) <= 0.0f)) {
                for (uint32_t k = 0; k < 12u; k += 4u) phys_w32(nout + k, g4_wl(&f, 24u + k));
                lo = t;
                const float dist = g4_fl(&f, 40);
                phys_wf(mid, g4_fl(&f, 36)); phys_wf(gap, dist);
                found = 1;
                if (lo == 0.0f || !(thr <= dist)) break;
                const float c = g4_add(g4_add(g4_mul(phys_rf(nout), g4_fl(&f, 0)), g4_mul(phys_rf(nout + 4u), g4_fl(&f, 4))),
                                       g4_mul(phys_rf(nout + 8u), g4_fl(&f, 8)));
                tries++;
                if (!(c <= phys_float(0x00800000u))) {
                    float q = g4_div(dist, c);
                    if (q < t) t = g4_sub(t, g4_mul(q, phys_float(0x3F733333u)));
                    else t = g4_add(g4_mul(hi, phys_float(0x3F733333u)), g4_mul(t, phys_float(0x3D4CCCCDu)));
                    if (t < hi) hi = t;
                }
            } else {
                hi = t;
                tries++;
                if (found) t = g4_mul(g4_add(lo, t), 0.5f);
                else { if (t == lo) lo = g4_add(tol, lo); t = lo; }
            }
            if (!(tries < 4u)) break;
        }
        if (!found) goto out;
        float m = phys_rf(mid);
        if (!(lo == 0.0f)) {
            const float c = g4_mul(g4_add(g4_add(g4_mul(phys_rf(nout), g4_fl(&f, 0)), g4_mul(phys_rf(nout + 4u), g4_fl(&f, 4))),
                                          g4_mul(phys_rf(nout + 8u), g4_fl(&f, 8))), lo);
            phys_wf(mid, g4_sub(m, g4_mul(c, 0.5f)));
            phys_wf(gap, g4_sub(phys_rf(gap), c));
            m = phys_rf(mid);
        }
        phys_wf(mid, g4_sub(m, g4_mul(g4_sub(rA, rB), 0.5f)));
        phys_wf(gap, g4_sub(phys_rf(gap), rsum));
        ret = 1;
    }
out:
    g4_frame_close(&f);
    g4_restore(&keep, G4_S0_S7_FP, G4_F_EVEN);
    return ret;
}
PHYS_ENTRY(089B3380){
    GUEST_PREEMPT_CHECK(0x089B3380u);
    psp_cpu.r[2] = g4gjk_separation(psp_cpu.f[12], psp_cpu.f[13], PA1, PA2, PA3, PT0);
}

/* ---- 089B3914 (threshold f12, -, pair, rec; tol f13) ------------------------
 * The pair's separation into the query record (+256 normal, +268 midplane,
 * +272 gap); within the threshold the pair is committed (089AA878, g3).
 * Returns 1 when committed. */
uint32_t g4gjk_commit(float thr, float tol, uint32_t pair, uint32_t rec){
    g4_saved keep; g4_save(&keep);
    uint32_t hit = 0;
    if (g4gjk_separation(thr, tol, pair, rec + 256u, rec + 268u, rec + 272u) && phys_rf(rec + 272u) < thr) {
        hit = 1;
        g3_pair_support(pair, rec);
    }
    g4_restore(&keep, 0x7u, 0x1u);   /* s0-s2, f20 */
    return hit;
}
PHYS_ENTRY(089B3914){
    GUEST_PREEMPT_CHECK(0x089B3914u);
    psp_cpu.r[2] = g4gjk_commit(psp_cpu.f[12], psp_cpu.f[13], PA1, PA2);
}
