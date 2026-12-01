/* Fable PX group G2: the island batches of the constraint solve as Vita C
 * (README.md): 089A193C splits the solver's island records into batches
 * that fit the row capacity and runs the grouped solve 089A1150 on each.
 * Semantics: the desktop reference's generated C (batch-035).
 *
 * The batch descriptor D is a guest structure (in 089A193C's guest frame,
 * as on the PSP): eleven { array, &rows } pairs copied from the world's
 * solver arrays G (+0, +8, +16, +24, .., +80, all sharing the rows record
 * { base, used, capacity } at frame +104). Many guest solver stages take
 * pointers into it, so it stays in guest memory. */
#define PHYS_TU_PRIVATE 1   /* solver data only: no write stamps (phys_common.h) */
#include "g2_phys.h"

#define G2_SOLVE_PHASE_WORD 0x08D8D4E8u   /* 0 / 1: which half of the iteration runs */

/* ---- 089A1150 RunGroupedConstraintSolveAndCorrectBodyVelocities -----------
 * One batch: rows (089C6A18, 089A0AF8), solver parameters (A2 +292.. from
 * the solver s), the row Jacobians (089BD53C); when the batch has rows:
 * the iteration setup (089C67A8, 089C5C88, 089A7510, the solver's row
 * callback), the scaled right-hand side, the two solver passes (callback
 * S2 with phase 0 and 1, 089A0A54 between them), the constraint vectors
 * (089A6F98) and their application (089BCFB4); then the integration
 * (089C296C, 089C2328) and a velocity correction for every separating
 * contact normal: v += n * (target - n.v) with target = +-sqrt(2 dot /
 * mass + (n.v)^2); finally the contact accumulators are cleared. */
void g2_solve_group(uint32_t D, uint32_t A1, uint32_t A2, uint32_t A3, uint32_t T0, uint32_t T1, uint32_t T2, uint32_t T3,
                    float F12, uint32_t s, uint32_t S1, uint32_t S2)
{
    const uint32_t G = g2_frame_enter(224u);   /* outgoing stack arguments at +0, a vector at +48 */
    const uint32_t fn_rows = phys_r32(S1), w76 = phys_r32(S1 + 4u);
    g2_win wA2 = g2_open(A2, 348u);
    const g2_win wS = g2_open(s, 108u), wD = g2_open(D, 88u);
    uint32_t total = 0;
    const uint32_t n = phys_r32(T3 + 4u);
    if (n) {
        uint32_t rec = phys_r32(T3 + 16u), i = 0;
        do { if (!(phys_r32(rec + 24u) & 3u)) total += phys_r32(rec + 20u); rec += 40u; } while (++i != n);
    }
    g2_flush(&wA2); g6_clear_pair_state(A2, A3);
    g2_build_constraint_rows(A2, A3 + 60u, A1, D + 88u, D + 48u, D + 32u, D, D + 8u, g2_lf(&wS, s), F12, D + 24u, T3, s + 76u);
    g2_s32(&wA2, A2 + 308u, 0);
    g2_s32(&wA2, A2 + 324u, 0x43480000u);   /* 200.0 */
    g2_sf(&wA2, A2 + 292u, g2_lf(&wS, s));
    g2_s32(&wA2, A2 + 332u, g2_l32(&wS, s + 88u));
    g2_s32(&wA2, A2 + 344u, (g2_l32(&wS, s + 104u) & 4u) != 0);
    g2_flush(&wA2);
    g5_body_rows(D + 48u, A2 + 280u, A2 + 268u, D + 32u, D + 40u, D, D + 8u, D + 24u, g2_lf(&wS, s), NULL);
    if (total) {
        g2_flush(&wA2);
        g6_init_quarter_descriptors(T1, T0, g2_l32(&wA2, A2 + 264u), g2_l32(&wA2, A2 + 244u));
        const float zero = phys_float(0);
        g2_s32(&wA2, A2 + 8u, g2_l32(&wA2, A2 + 244u));
        if (g2_l32(&wA2, A2 + 104u)) {
            g2_win R = g2_open(g2_l32(&wA2, A2 + 100u), (g2_l32(&wA2, A2 + 104u) & 0xFFFFu) * 16u);
            uint32_t j = 0;
            do {
                for (uint32_t k = 0; k < 16u; k += 4u) {
                    const uint32_t a = g2_l32(&wA2, A2 + 100u) + 16u * j + k;
                    const float f = g2_lf(&wS, s + 100u);
                    g2_sf(&R, a, phys_fadd(g2_lf(&R, a), f));
                }
            } while (++j != g2_l32(&wA2, A2 + 104u));
            g2_flush(&R);
        }
        g2_sf(&wA2, A2 + 296u, zero);
        const float inv = phys_fdiv(phys_float(0x3F800000u), g2_lf(&wA2, A2 + 292u));
        phys_w32(G, A2 + 280u);
        g2_flush(&wA2);
        /* 089C5C88 on the arrays the pointer words in A2 name; the stack word G+0 (set above) is its 10th argument */
        if (!g6_rows_normalize(inv, phys_r32(A2), phys_r32(A2 + 52u), phys_r32(A2 + 64u), phys_r32(A2 + 76u), phys_r32(A2 + 88u),
                               phys_r32(A2 + 100u), phys_r32(A2 + 28u), phys_r32(A2 + 40u), phys_r32(A2 + 44u), phys_r32(A2 + 280u))) {
            /* an array could not be mapped: the guest entry (the reference) */
            PA0 = A2; PA1 = A2 + 52u; PA2 = A2 + 64u; PA3 = A2 + 76u; PT0 = A2 + 88u; PT1 = A2 + 100u; PT2 = A2 + 28u; PT3 = A2 + 40u;
            PF(12) = inv;
            phys_call(0x089C5C88u, 0x089A1450u);
        }
        g2_build_endpoint_adjacency(T0, A2, A2 + 220u, A2 + 232u);
        PA0 = T0 + 148u; PA1 = T0; PA2 = A2 + 16u; PA3 = A2 + 28u; PT0 = A2 + 40u; PT1 = A2 + 280u; PT2 = A2 + 268u; PT3 = fn_rows;
        PF(12) = g2_lf(&wA2, A2 + 292u);
        g2_flush(&wA2); phys_call(fn_rows, 0x089A148Cu);
        if (g2_l32(&wA2, A2 + 44u)) {
            const uint32_t rn = (g2_l32(&wA2, A2 + 44u) & 0xFFFFu) * 16u;
            const g2_win W136 = g2_open(g2_l32(&wA2, A2 + 136u), rn), W40 = g2_open(g2_l32(&wA2, A2 + 40u), rn);
            g2_win WT = g2_open(phys_r32(T0 + 136u), rn), W112 = g2_open(g2_l32(&wA2, A2 + 112u), rn), W124 = g2_open(g2_l32(&wA2, A2 + 124u), rn);
            const g2_win wT0 = g2_open(T0, 140u);
            uint32_t j = 0;
            do {
                for (uint32_t k = 0; k < 16u; k += 4u) {
                    const float a = g2_lf(&W136, g2_l32(&wA2, A2 + 136u) + 16u * j + k);
                    const float b = g2_lf(&W40, g2_l32(&wA2, A2 + 40u) + 16u * j + k);
                    g2_sf(&WT, g2_l32(&wT0, T0 + 136u) + 16u * j + k, phys_fmul(a, b));
                }
                for (uint32_t k = 0; k < 16u; k += 4u) g2_sf(&W112, g2_l32(&wA2, A2 + 112u) + 16u * j + k, zero);
                for (uint32_t k = 0; k < 16u; k += 4u) g2_sf(&W124, g2_l32(&wA2, A2 + 124u) + 16u * j + k, zero);
            } while (++j != g2_l32(&wA2, A2 + 44u));
            g2_flush(&WT); g2_flush(&W112); g2_flush(&W124);
        }
        for (int phase = 0; phase < 2; phase++) {
            g2_s32(&wA2, A2 + 312u, g2_l32(&wS, s + (phase ? 8u : 4u)));
            const float f = g2_lf(&wS, s + (phase ? 96u : 92u));
            g2_sf(&wA2, A2 + 320u, f);
            phys_w32(G2_SOLVE_PHASE_WORD, (uint32_t)phase);
            phys_w32(G + 0u, T0 + (phase ? 148u : 136u)); phys_w32(G + 4u, A2 + (phase ? 124u : 112u));
            phys_w32(G + 8u, A2); phys_w32(G + 12u, A2 + 292u); phys_w32(G + 16u, w76);
            PA0 = A3 + (phase ? 12u : 0u); PA1 = A3 + (phase ? 36u : 24u); PA2 = A3 + (phase ? 96u : 84u);
            PA3 = T1; PT0 = T0; PT1 = A2 + 280u; PT2 = A2 + (phase ? 76u : 52u); PT3 = A2 + (phase ? 88u : 64u);
            PF(12) = f;
            g2_flush(&wA2); phys_call(S2, phase ? 0x089A16B8u : 0x089A1644u);
            if (!phase) g2_gather_packed_matrix(T2, A3 + 24u, A1);
        }
        g2_init_accum_constraint_vectors(D + 72u, A3 + 48u, A3 + 60u, A3 + 72u, D + 48u, A2, A2 + 172u, A3 + 12u, A3);
        g2_flush(&wA2);
        g5_inertia_square(D + 64u, A3 + 48u, D + 72u, A2 + 280u, NULL);
    }
    g2_flush(&wA2);
    g6_integrate_selected(D, D + 16u, A3 + 48u, D + 80u, D + 24u, phys_float(0x3F800000u));
    g6_accumulate_pairs(D + 8u, D + 64u, g2_lf(&wS, s));
    uint32_t L = g2_l32(&wD, D + 84u);
    if (phys_r32(L + 4u)) {
        const float neg_tiny = phys_float(0x80800000u), tiny = phys_float(0x00800000u), two = phys_float(0x40000000u);
        const float zero = phys_float(0), one = phys_float(0x3F800000u), minus_one = phys_float(0xBF800000u);
        const uint32_t nb = G + 48u;
        for (uint32_t k = 0; k < phys_r32(L + 4u); k++) {
            const uint32_t idx = phys_r32(phys_r32(L) + 4u * k);
            const uint32_t nrm = g2_l32(&wD, D + 48u) + (idx << 5), v0 = phys_r32(A3 + 48u) + 32u * k;
            float f12 = phys_fmul(phys_rf(nrm), phys_rf(v0));
            const float f14 = phys_fmul(phys_rf(nrm + 4u), phys_rf(v0 + 4u));
            float dot = phys_fmul(phys_rf(nrm + 8u), phys_rf(v0 + 8u));
            dot = phys_fadd(phys_fadd(f12, f14), dot);
            if (!(dot < neg_tiny)) continue;
            g2_normalize(nb, nrm);
            float f20 = phys_fdiv(phys_fmul(dot, two), phys_rf(g2_l32(&wD, D + 32u) + idx * 48u + 12u));
            const uint32_t v = g2_l32(&wD, D + 8u) + (idx << 5);
            const float bx = phys_rf(nb), vx = phys_rf(v), by = phys_rf(nb + 4u), vy = phys_rf(v + 4u);
            const float f18 = phys_fmul(bx, vx);
            const float bz = phys_rf(nb + 8u), vz = phys_rf(v + 8u);
            const float vn = phys_fadd(phys_fadd(f18, phys_fmul(by, vy)), phys_fmul(bz, vz));
            f20 = phys_fadd(f20, phys_fmul(vn, vn));
            if (f20 <= tiny) f20 = zero;
            else { f20 = phys_fsqrt(f20); f20 = vn < zero ? phys_fmul(f20, minus_one) : phys_fmul(f20, one); }
            const float d = phys_fsub(f20, vn);
            phys_wf(v, phys_fadd(vx, phys_fmul(bx, d)));
            uint32_t w = g2_l32(&wD, D + 8u) + (idx << 5);
            f12 = phys_fmul(phys_rf(nb + 4u), d);
            phys_wf(w + 4u, phys_fadd(phys_rf(w + 4u), f12));
            w = g2_l32(&wD, D + 8u) + (idx << 5);
            f12 = phys_fmul(phys_rf(nb + 8u), d);
            phys_wf(w + 8u, phys_fadd(phys_rf(w + 8u), f12));
            L = g2_l32(&wD, D + 84u);
        }
    }
    g2_flush(&wA2);
    g2_clear_indexed_pairs_of_triplets(D + 48u);
    g2_frame_leave(224u);
}
PHYS_ENTRY(089A1150)
{
    const uint32_t sp = PSP_;
    g2_solve_group(PA0, PA1, PA2, PA3, PT0, PT1, PT2, PT3, PF(12), phys_r32(sp), phys_r32(sp + 4u), phys_r32(sp + 8u));
}

/* ---- 089A193C ProcessSolverIslandsInCapacityBatches ------------------------
 * Builds the batch descriptor in its guest frame from the world's solver
 * arrays G, then runs 089A1150 on consecutive runs of island records whose
 * row counts (+28) fit the capacity s +72, advancing G +92 by the rows each
 * batch used. Returns s, or 0 when one island alone does not fit. */
uint32_t g2_island_batches(uint32_t s)
{
    const uint32_t F = g2_frame_enter(192u);
    const uint32_t G = phys_r32(phys_r32(phys_r32(s + 112u)) + 16u);
    phys_w32(G + 92u, 0);
    static const uint32_t pairs[11][2] = {
        { 16, 0 }, { 24, 8 }, { 32, 16 }, { 80, 64 }, { 96, 80 }, { 40, 24 }, { 48, 32 }, { 56, 40 }, { 64, 48 }, { 88, 72 }, { 0, 0 } };
    for (int i = 0; i < 10; i++) {
        phys_w32(F + pairs[i][0], phys_r32(G + pairs[i][1]));
        phys_w32(F + pairs[i][0] + 4u, F + 104u);
    }
    uint32_t result = s;
    if (phys_r32(s + 200u)) {
        uint32_t start = 0;
        do {
            uint32_t sum = 0, cnt = 0, e = start;
            const uint32_t nrec = phys_r32(s + 200u);
            while (e != nrec) {
                sum += phys_r32(phys_r32(s + 212u) + 40u * e + 28u);
                if (phys_r32(s + 72u) < sum) break;
                cnt++; e++;
            }
            if (!cnt) { result = 0; break; }
            phys_w32(F + 132u, phys_r32(s + 212u) + 40u * start);
            phys_w32(F + 120u, cnt);
            phys_w32(F + 116u, phys_r32(s + 196u));
            phys_w32(F + 104u, phys_r32(G + 88u) + (phys_r32(G + 92u) << 2));
            phys_w32(F + 112u, phys_r32(G + 96u) - phys_r32(G + 92u));
            const uint32_t fn = phys_r32(s + 1028u);
            const float f12 = phys_rf(phys_r32(phys_r32(s + 112u)) + 12u);
            phys_w32(F + 0u, s); phys_w32(F + 4u, s + 244u); phys_w32(F + 8u, fn); phys_w32(F + 12u, s + 1032u);
            g2_solve_group(F + 16u, s + 156u, s + 360u, s + 252u, s + 708u, s + 868u, s + 168u, F + 116u, f12, s, s + 244u, fn);
            phys_w32(G + 92u, phys_r32(G + 92u) + phys_r32(F + 108u));
            start = e;
        } while (start != phys_r32(s + 200u));
    }
    g2_frame_leave(192u);
    return result;
}
PHYS_ENTRY(089A193C) { PV0 = g2_island_batches(PA0); }
